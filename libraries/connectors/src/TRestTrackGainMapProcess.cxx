/// \class TRestTrackGainMapProcess
/// Corrects the energy of each hit of a TRestTrackEvent for the gain of the readout at its position, with a
/// gain map measured on the data (a dataset processed by TRestDataSetGainMap). The gain of a Micromegas
/// changes from region to region, and the correction of the energy of an event at a single position (the
/// columns of TRestDataSetGainMap) is wrong for the tracks that cross regions of different gain, such as the
/// alphas. Placed after TRestDetectorHitsToTrackProcess, the following processes (linearization, line
/// analysis) get the corrected energies, also the energy profile that gives the direction of a track.
///
/// Each hit is multiplied by slope(x, y) / fullSlope of the gain map: the calibration of its segment relative
/// to that of the whole readout (energy = slope * observable). The energy keeps the units and the scale of
/// the whole readout (e.g. ADC, comparable with a simulation of uniform gain), and a segment of larger gain
/// (smaller slope) is scaled down. The intercepts are ignored: the map should be fitted through zero
/// (zeroPoint, or a single peak). The hits of a segment not calibrated (NaN slope) or with a slope <= 0 are
/// not corrected; the rejected segments have the calibration of the whole readout (factor 1), or of their
/// neighbours with fillRejected. The map is in the X and Y of the hits: its spatial observables must be
/// positions in that frame (e.g. the origin, end or their mean of TRestTrackLineAnalysisProcess).
///
/// Position of the hits:
/// * Without `projections`: the hits that define X and Y (e.g. XYZ hits) at their position; the others are
///   not corrected.
/// * With `projections`, two hit types that together define X and Y (e.g. [XZ, YZ] for strips, each hit
///   defining only X or Y): the missing coordinate of a hit comes from the main track (the most energetic
///   one) of the other projection, taken as a straight line, as an alpha. Each main track is fitted to a
///   line (TRestHitsAnalysis::GetLine) oriented by its Bragg peak: the end is the extreme on the half with
///   more energy (a hit at the centre shared by both), as in TRestTrackLineAnalysisProcess, and a track with
///   no preferred direction (equal halves) is oriented along Z as the other one. Each hit gets its
///   fractional position s along the line of its track (its projection on it, 0 at the origin and 1 at the
///   end), and the missing coordinate is that of the line of the other projection at the same s. It holds
///   for any orientation, also for the tracks parallel to the readout (no common Z extent). The hits of the
///   other tracks, and of the events without a track in one of the projections (counted and reported at the
///   end), are not corrected.
///
/// The tracks keep their IDs, parent IDs and the position, time, type and sigma of their hits. Events without
/// tracks are rejected.
///
/// ### Parameters
/// * gainMap: dataset processed by a TRestDataSetGainMap (required).
/// * gainMapName: the TRestDataSetGainMap in the dataset; empty (default): the first one.
/// * projections: two hit types (X, Y, Z, XY, XZ, YZ, XYZ) that together define X and Y, neither of them
///   both (e.g. [XZ, YZ]); empty by default. Other values throw at configuration.
///
/// ### Observables
/// * CorrectedEnergyFraction: energy fraction of the event (before the correction) in the hits corrected.
/// * MeanCorrection: energy weighted mean of the factors of the hits corrected (1 if none).
///
/// Example (strips, after hitsToTrack):
///
///    trackGainMap:
///      class: "TRestTrackGainMapProcess"
///      gainMap: "Dataset_Run76_GainMap.root"
///      projections: ["XZ", "YZ"]
///      observables:
///        - "all"
///
/// New in rest-for-physics-toolkit (legacy: the gain map corrected the energy of the event at its position,
/// TRestDataSetGainMap).

#include "TRestTrackGainMapProcess.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <stdexcept>
#include <utility>

#include "TRestDataSetGainMap.h"
#include "TRestHitsAnalysis.h"
#include "TRestTools.h"
#include "TRestTrack.h"
#include "TRestTrackEvent.h"

static const bool TRestTrackGainMapProcess_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    using P = TRestTrackGainMapProcess;
    reg.RegisterField<P>("gainMap", &P::fGainMap);
    reg.RegisterField<P>("gainMapName", &P::fGainMapName);
    reg.RegisterField<P>("projections", &P::fProjections);
    return true;
}();

namespace {
using XYZVector = ROOT::Math::XYZVector;

const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestTrackGainMapProcess", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestTrackGainMapProcess>(instanceName, params);
        });
    return true;
}();

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

/// Coordinate 0, 1, 2 (X, Y, Z) of a vector
double Coordinate(const XYZVector& v, int axis) { return axis == 0 ? v.X() : axis == 1 ? v.Y() : v.Z(); }

/// True for two hit types that together define X and Y, neither of them both (e.g. XZ and YZ)
bool AreComplementaryProjections(const std::vector<int>& types) {
    if (types.size() != 2 || types[0] == types[1]) return false;
    for (int axis : {0, 1}) {
        const bool first = TRestHitsData::IsDefined(types[0], axis);
        const bool second = TRestHitsData::IsDefined(types[1], axis);
        if (first == second) return false;  // both (one of them defines X and Y) or none
    }
    return true;
}

/// Straight line of a track, from its origin to its end (the Bragg peak)
struct TrackLine {
    XYZVector origin, end;
    double asymmetry = 0;  ///< Energy asymmetry of the halves, 0: no preferred direction
    bool valid = false;

    /// Fractional position of a point along the line (its projection), in [0, 1]; 0.5 for a line of length 0
    double Fraction(const XYZVector& point) const {
        const XYZVector direction = end - origin;
        const double length2 = direction.Mag2();
        if (length2 <= 0) return 0.5;
        return std::clamp((point - origin).Dot(direction) / length2, 0., 1.);
    }
    /// Coordinate `axis` of the line at the fractional position s
    double At(double s, int axis) const {
        return Coordinate(origin, axis) + s * (Coordinate(end, axis) - Coordinate(origin, axis));
    }
};

/// Line fitted to the hits of a track (the undefined coordinates are 0 in GetPoints, the line stays in the
/// projection), oriented towards the half with more energy
TrackLine FitTrackLine(const TRestHits& hits) {
    TrackLine line;
    const auto points = hits.GetPoints();
    const auto energies = hits.GetEnergies();
    if (!TRestHitsAnalysis::GetLine(points, energies, line.origin, line.end)) return line;
    line.valid = true;
    double first = 0, second = 0;
    for (size_t n = 0; n < points.size(); n++) {
        const double fraction = line.Fraction(points[n]);
        // A hit at the centre (within the rounding of the fit) is shared by the halves, as in
        // TRestHitsAnalysis::GetTrackEnds: a symmetric track has no preferred direction
        if (std::abs(fraction - 0.5) < 1e-6) {
            first += energies[n] / 2.;
            second += energies[n] / 2.;
        } else {
            (fraction < 0.5 ? first : second) += energies[n];
        }
    }
    if (first + second > 0) line.asymmetry = std::abs(second - first) / (first + second);
    if (first > second) std::swap(line.origin, line.end);
    return line;
}
}  // namespace

TRestTrackGainMapProcess::TRestTrackGainMapProcess() : TRestEventProcess() {
    fName = "TRestTrackGainMapProcess";
}

TRestTrackGainMapProcess::TRestTrackGainMapProcess(const std::string& instanceName, const YAML::Node& node)
    : TRestEventProcess(instanceName, node) {
    LoadConfig();
}

TRestTrackGainMapProcess::TRestTrackGainMapProcess(const std::string& fileName,
                                                   const std::string& sectionName)
    : TRestEventProcess(fileName, sectionName) {
    LoadConfig();
}

void TRestTrackGainMapProcess::LoadConfig() {
    TRestEventProcess::LoadConfig();

    if (!fNode || fNode.IsNull()) {
        RESTError << "TRestTrackGainMapProcess::LoadConfig - YAML node is missing" << RESTendl;
        return;
    }

    UpdateParamsFromYAML<TRestTrackGainMapProcess>(fNode);

    // Two hit types defining X and Y together, neither of them both
    fProjectionTypes.clear();
    if (!fProjections.empty()) {
        for (auto& name : fProjections) {
            name = TRestTools::NormalizeOption("projections", name, TRestHitsData::kTypeNames);
            fProjectionTypes.push_back(TRestHitsData::TypeFromName(name));
        }
        if (!AreComplementaryProjections(fProjectionTypes)) {
            throw std::runtime_error(
                "TRestTrackGainMapProcess: projections must be two hit types that together define X and Y, "
                "neither of them both (e.g. [XZ, YZ])");
        }
    }

    UpdateYAMLFromParams<TRestTrackGainMapProcess>(fNode);
}

void TRestTrackGainMapProcess::InitProcess() {
    if (fGainMap.empty()) throw std::runtime_error("TRestTrackGainMapProcess: no gainMap");
    auto map = std::make_shared<TRestDataSetGainMap>();
    map->ReadFromFile(fGainMap, fGainMapName);
    const double fullSlope = map->fFullSlope;
    if (!std::isfinite(fullSlope) || fullSlope <= 0) {
        throw std::runtime_error("TRestTrackGainMapProcess: the gain map '" + map->GetName() + "' of " +
                                 fGainMap + " has no calibration of the whole readout");
    }
    fRelativeGain = [map, fullSlope](double x, double y) {
        const double slope = map->GetSlope(x, y);
        return std::isfinite(slope) && slope > 0 ? slope / fullSlope : kNaN;
    };
    RESTInfo << "TRestTrackGainMapProcess: gain map '" << map->GetName() << "' of " << fGainMap << " ("
             << map->GetNumberOfSegmentsX() << " x " << map->GetNumberOfSegmentsY() << " segments)"
             << RESTendl;

    fNNotPaired = 0;
    fNEvents = 0;
    RegisterObservable("CorrectedEnergyFraction", fCorrectedEnergyFraction);
    RegisterObservable("MeanCorrection", fMeanCorrection);
}

void TRestTrackGainMapProcess::EndProcess() {
    if (!fProjectionTypes.empty() && fNNotPaired > 0) {
        RESTInfo << "TRestTrackGainMapProcess: " << fNNotPaired << " of " << fNEvents
                 << " events without a track in one of the projections, not corrected" << RESTendl;
    }
}

bool TRestTrackGainMapProcess::ProcessEvent(const TRestEvent& input, TRestEvent& output) {
    const auto* inputEvent = dynamic_cast<const TRestTrackEvent*>(&input);
    auto* outputEvent = dynamic_cast<TRestTrackEvent*>(&output);
    if (!inputEvent || !outputEvent) {
        throw std::runtime_error("TRestTrackGainMapProcess: input/output is not a TRestTrackEvent");
    }

    outputEvent->Initialize();
    outputEvent->SetEventInfo(inputEvent);
    const int nTracks = inputEvent->GetNumberOfTracks();
    if (nTracks == 0) return false;
    fNEvents++;

    // Factor of each hit of each track, NaN: not corrected
    std::vector<std::vector<double>> factors(nTracks);
    for (int t = 0; t < nTracks; t++) factors[t].assign(inputEvent->GetNumberOfHits(t), kNaN);

    if (fProjectionTypes.empty()) {
        for (int t = 0; t < nTracks; t++) {
            const TRestHits hits = inputEvent->GetTrack(t).GetHits();
            for (size_t n = 0; n < hits.GetNumberOfHits(); n++) {
                if (std::isfinite(hits.GetX(n)) && std::isfinite(hits.GetY(n)))
                    factors[t][n] = fRelativeGain(hits.GetX(n), hits.GetY(n));
            }
        }
    } else {
        // Main track of each projection: the most energetic one of its type
        std::array<int, 2> main = {-1, -1};
        std::array<double, 2> mainEnergy = {0, 0};
        for (int t = 0; t < nTracks; t++) {
            if (inputEvent->GetNumberOfHits(t) == 0) continue;
            const int type = inputEvent->GetTrack(t).GetHits().GetType();
            const double energy = inputEvent->GetTrackEnergy(t);
            for (int p = 0; p < 2; p++) {
                if (type != fProjectionTypes[p]) continue;
                if (main[p] < 0 || energy > mainEnergy[p]) {
                    main[p] = t;
                    mainEnergy[p] = energy;
                }
            }
        }
        std::array<TrackLine, 2> lines;
        for (int p = 0; p < 2; p++)
            if (main[p] >= 0) lines[p] = FitTrackLine(inputEvent->GetTrack(main[p]).GetHits());
        if (lines[0].valid && lines[1].valid) {
            // A line without preferred direction along Z as the other one (if it has one)
            for (int p = 0; p < 2; p++) {
                const TrackLine& other = lines[1 - p];
                if (lines[p].asymmetry > 0 || other.asymmetry == 0) continue;
                const double dz = lines[p].end.Z() - lines[p].origin.Z();
                const double otherDz = other.end.Z() - other.origin.Z();
                if (dz * otherDz < 0) std::swap(lines[p].origin, lines[p].end);
            }
            for (int p = 0; p < 2; p++) {
                const TRestHits hits = inputEvent->GetTrack(main[p]).GetHits();
                const auto points = hits.GetPoints();
                for (size_t n = 0; n < hits.GetNumberOfHits(); n++) {
                    const double s = lines[p].Fraction(points[n]);
                    std::array<double, 2> xy;
                    for (int axis : {0, 1}) {
                        xy[axis] = TRestHitsData::IsDefined(fProjectionTypes[p], axis)
                                       ? (axis == 0 ? hits.GetX(n) : hits.GetY(n))
                                       : lines[1 - p].At(s, axis);
                    }
                    factors[main[p]][n] = fRelativeGain(xy[0], xy[1]);
                }
            }
        } else {
            fNNotPaired++;
        }
    }

    // The tracks with the corrected energies
    double total = 0, corrected = 0, weighted = 0;
    for (int t = 0; t < nTracks; t++) {
        const TRestTrack track = inputEvent->GetTrack(t);
        const TRestHits hits = track.GetHits();
        outputEvent->AddTrack(inputEvent->GetTrackID(t), inputEvent->GetParentID(t));
        for (size_t n = 0; n < hits.GetNumberOfHits(); n++) {
            const double energy = hits.GetEnergy(n);
            const double factor = factors[t][n];
            total += energy;
            if (std::isfinite(factor)) {
                corrected += energy;
                weighted += energy * factor;
            }
            outputEvent->AddHitToTrack(XYZVector(hits.GetX(n), hits.GetY(n), hits.GetZ(n)),
                                       std::isfinite(factor) ? energy * factor : energy, hits.GetTime(n),
                                       hits.GetType(n),
                                       XYZVector(track.GetSigmaX(n), track.GetSigmaY(n), track.GetSigmaZ(n)));
        }
    }
    fCorrectedEnergyFraction = total > 0 ? corrected / total : 0;
    fMeanCorrection = corrected > 0 ? weighted / corrected : 1;

    RESTDebug << "TRestTrackGainMapProcess: corrected energy fraction " << fCorrectedEnergyFraction
              << ", mean correction " << fMeanCorrection << RESTendl;
    return true;
}
