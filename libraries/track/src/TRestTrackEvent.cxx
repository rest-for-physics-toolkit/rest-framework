/// \class TRestTrackEvent
/// Event holding a collection of particle tracks. Each track is a
/// contiguous run of volume hits (position + energy + time + type + sigma)
/// inside the shared `fData` storage; no per-track object is allocated.
///
/// An event holds the tracks of one processing stage only: a track process writes its tracks to a new
/// event instead of adding them as children of the input tracks. Each track is self-contained (it stores
/// its own representation of the hits, e.g. the reduced nodes), so it does not need the hits or the
/// tracks of the previous stages to be stored. The parent ID is the ID of the track it comes from in the
/// input event of the stage (0 if none), for reference only.
///
/// The tracks are addressed by their index in the event (0 to GetNumberOfTracks() - 1) or by their ID
/// (GetTrackById); the hits of a track by their index inside the track. TRestTrack is a view of one track.
/// The type of a track is the type of its hits (TRestHitsData::REST_HitType, e.g. XZ and YZ for strip
/// readouts, XYZ for 3D readouts); the coordinates a hit does not define are NaN.
///
/// Tree branches: fHitX, fHitY, fHitZ, fHitTime, fHitEnergy, fHitType, fSigmaX, fSigmaY, fSigmaZ (one
/// entry per hit, the tracks back-to-back), fTrackID, fParentID and fTrackNHits (one entry per track).
///
/// Building an event, hit by hit or from a TRestHits:
/// \code
/// int index = event.AddTrack(trackID, parentID);
/// event.AddHitToTrack(position, energy, time, type, sigma);  // repeat for every hit, in order
/// event.AddTrack(trackID2, parentID2, hits, sigmas);
/// \endcode
///
/// Some getters take a projection `option`, kept from legacy for strip readouts, with the same meaning in
/// all of them: "X" selects only the XZ tracks, "Y" only the YZ tracks and "XYZ" only the XYZ (3D) tracks;
/// any other option selects no track. The empty option "" is the XYZ tracks in GetMaxEnergyTrack and the
/// methods based on it, and all the tracks in GetNumberOfTracks and GetEnergy (as without option).

#include "TRestTrackEvent.h"

#include <algorithm>
#include <limits>
#include <numeric>

#include "TGraph.h"
#include "TH1F.h"
#include "TH3F.h"
#include "TMarker.h"
#include "TPolyLine3D.h"
#include "TPolyMarker3D.h"
#include "TRestHitsAnalysis.h"
#include "TRestLogManager.h"
#include "TRestTools.h"
#include "TRestTrack.h"

namespace {
const bool kRegistered = []() {
    EventRegistry::Instance().Register("TRestTrackEvent",
                                       []() { return std::make_unique<TRestTrackEvent>(); });
    return true;
}();

}  // namespace

int TRestTrackEvent::GetTrackStartIndex(int n) const {
    // From the views, rebuilt at every change of the layout (a hit added to the last track does not move
    // the start of any track); summed only if they are not built
    if (fTrackStart.size() == fData.trackNHits.size()) return fTrackStart[n];
    int start = 0;
    for (int i = 0; i < n; i++) start += fData.trackNHits[i];
    return start;
}

int TRestTrackEvent::FindTrackIndexById(int id) const {
    for (size_t i = 0; i < fData.trackID.size(); i++)
        if (fData.trackID[i] == id) return (int)i;
    return -1;
}

int TRestTrackEvent::AddTrack(int trackID, int parentID) {
    fData.trackID.push_back(trackID);
    fData.parentID.push_back(parentID);
    fData.trackNHits.push_back(0);
    RebuildTrackViews();
    return (int)fData.trackID.size() - 1;
}

int TRestTrackEvent::AddTrack(int trackID, int parentID, const TRestHits& hits,
                              const std::vector<XYZVector>& sigmas) {
    int index = AddTrack(trackID, parentID);

    const size_t n = hits.GetNumberOfHits();
    for (size_t i = 0; i < n; i++) {
        XYZVector sigma = (i < sigmas.size()) ? sigmas[i] : XYZVector(0, 0, 0);
        AddHitToTrack(hits.GetPosition((int)i), hits.GetEnergy((int)i), hits.GetTime((int)i),
                      hits.GetType((int)i), sigma);
    }
    return index;
}

void TRestTrackEvent::AddHitToTrack(const XYZVector& position, double energy, double time, REST_HitType type,
                                    const XYZVector& sigma) {
    fData.hits.push_back(position.X(), position.Y(), position.Z(), time, energy, (int)type);

    fData.sigmaX.push_back((float)sigma.X());
    fData.sigmaY.push_back((float)sigma.Y());
    fData.sigmaZ.push_back((float)sigma.Z());

    fData.trackNHits.back()++;
    // The hit goes to the last track: only its view changes
    if (fTrackHits.size() == fData.trackNHits.size()) {
        const int nHits = fData.trackNHits.back();
        fTrackHits.back() = TRestHits(&fData.hits, (int)fData.hits.x.size() - nHits, nHits);
    } else {
        RebuildTrackViews();
    }
}

void TRestTrackEvent::RemoveTrack(int n) {
    int start = GetTrackStartIndex(n);
    int count = fData.trackNHits[n];

    fData.hits.x.erase(fData.hits.x.begin() + start, fData.hits.x.begin() + start + count);
    fData.hits.y.erase(fData.hits.y.begin() + start, fData.hits.y.begin() + start + count);
    fData.hits.z.erase(fData.hits.z.begin() + start, fData.hits.z.begin() + start + count);
    fData.hits.time.erase(fData.hits.time.begin() + start, fData.hits.time.begin() + start + count);
    fData.hits.energy.erase(fData.hits.energy.begin() + start, fData.hits.energy.begin() + start + count);
    fData.hits.type.erase(fData.hits.type.begin() + start, fData.hits.type.begin() + start + count);
    fData.sigmaX.erase(fData.sigmaX.begin() + start, fData.sigmaX.begin() + start + count);
    fData.sigmaY.erase(fData.sigmaY.begin() + start, fData.sigmaY.begin() + start + count);
    fData.sigmaZ.erase(fData.sigmaZ.begin() + start, fData.sigmaZ.begin() + start + count);

    fData.trackID.erase(fData.trackID.begin() + n);
    fData.parentID.erase(fData.parentID.begin() + n);
    fData.trackNHits.erase(fData.trackNHits.begin() + n);

    RebuildTrackViews();
}

bool TRestTrackEvent::MatchesOption(int n, const std::string& option) const {
    // The type of the hits of the track together, as the track analysis processes
    const int type = fTrackHits[n].GetType();
    if (option == "X") return type == TRestHitsData::XZ;
    if (option == "Y") return type == TRestHitsData::YZ;
    if (option == "" || option == "XYZ") return type == TRestHitsData::XYZ;
    return false;
}

int TRestTrackEvent::GetNumberOfTracks(const std::string& option) const {
    if (option.empty()) return GetNumberOfTracks();  // All the tracks
    int nT = 0;
    for (int n = 0; n < (int)fTrackHits.size(); n++)
        if (MatchesOption(n, option)) nT++;
    return nT;
}

TRestTrack TRestTrackEvent::GetTrack(std::size_t n) { return TRestTrack(this, n); }

TRestTrack TRestTrackEvent::GetTrack(std::size_t n) const {
    return TRestTrack(const_cast<TRestTrackEvent*>(this), n);
}

TRestTrack TRestTrackEvent::GetTrackById(int id) {
    int idx = FindTrackIndexById(id);
    if (idx < 0) return TRestTrack();
    return TRestTrack(this, idx);
}

TRestTrack TRestTrackEvent::GetTrackById(int id) const {
    int idx = FindTrackIndexById(id);
    if (idx < 0) return TRestTrack();
    return TRestTrack(const_cast<TRestTrackEvent*>(this), idx);
}

TRestTrack TRestTrackEvent::GetMaxEnergyTrackInX() { return GetMaxEnergyTrack("X"); }

TRestTrack TRestTrackEvent::GetMaxEnergyTrackInY() { return GetMaxEnergyTrack("Y"); }

TRestTrack TRestTrackEvent::GetMaxEnergyTrack(const std::string& option) {
    // The first candidate is taken whatever its energy (also <= 0)
    int track = -1;
    double maxEnergy = 0;
    for (int tck = 0; tck < (int)fTrackHits.size(); tck++) {
        if (!MatchesOption(tck, option)) continue;
        const double en = GetTrackEnergy(tck);
        if (track == -1 || en > maxEnergy) {
            maxEnergy = en;
            track = tck;
        }
    }
    return track == -1 ? TRestTrack() : TRestTrack(this, track);
}

TRestTrack TRestTrackEvent::GetSecondMaxEnergyTrack(const std::string& option) {
    TRestTrack first = GetMaxEnergyTrack(option);
    if (first.GetEvent() == nullptr) return TRestTrack();  // No first track, so no second one

    const int id = GetTrackID((int)first.GetIndex());

    int track = -1;
    double maxEnergy = 0;
    for (int tck = 0; tck < (int)fTrackHits.size(); tck++) {
        if (GetTrackID(tck) == id || !MatchesOption(tck, option)) continue;
        const double en = GetTrackEnergy(tck);
        if (track == -1 || en > maxEnergy) {
            maxEnergy = en;
            track = tck;
        }
    }
    return track == -1 ? TRestTrack() : TRestTrack(this, track);
}

double TRestTrackEvent::GetMaxEnergyTrackVolume(const std::string& option) {
    TRestTrack t = GetMaxEnergyTrack(option);
    return t.GetEvent() != nullptr ? t.GetVolume() : 0;
}

double TRestTrackEvent::GetMaxEnergyTrackLength(const std::string& option) {
    TRestTrack t = GetMaxEnergyTrack(option);
    return t.GetEvent() != nullptr ? t.GetLength() : 0;
}

double TRestTrackEvent::GetEnergy() const {
    double en = 0;
    for (int tck = 0; tck < (int)fTrackHits.size(); tck++) en += GetTrackEnergy(tck);
    return en;
}

double TRestTrackEvent::GetEnergy(const std::string& option) const {
    if (option.empty()) return GetEnergy();  // All the tracks
    double en = 0;
    for (int tck = 0; tck < (int)fTrackHits.size(); tck++)
        if (MatchesOption(tck, option)) en += GetTrackEnergy(tck);
    return en;
}

bool TRestTrackEvent::isXYZ() const {
    for (int tck = 0; tck < (int)fTrackHits.size(); tck++)
        if (!isXYZ(tck)) return false;
    return true;
}

int TRestTrackEvent::GetTotalHits() const {
    int totHits = 0;
    for (const auto& track : fTrackHits) totHits += (int)track.GetNumberOfHits();
    return totHits;
}

void TRestTrackEvent::SortTrackHits(int n, std::function<bool(int, int)> compareCondition) {
    const int start = GetTrackStartIndex(n);
    const int count = fData.trackNHits[n];
    if (count < 2) return;

    auto order = TRestHitsUtils::BuildSortOrder(count, compareCondition, [this, start](int a, int b) {
        return fData.hits.z[start + a] < fData.hits.z[start + b];
    });

    TRestHitsUtils::ApplyPermutation(order, start, fData.hits.x, fData.hits.y, fData.hits.z, fData.hits.time,
                                     fData.hits.energy, fData.hits.type, fData.sigmaX, fData.sigmaY,
                                     fData.sigmaZ);
}

void TRestTrackEvent::RemoveTrackHit(int n, int hitIdx) {
    const int idx = GetTrackStartIndex(n) + hitIdx;

    fData.hits.x.erase(fData.hits.x.begin() + idx);
    fData.hits.y.erase(fData.hits.y.begin() + idx);
    fData.hits.z.erase(fData.hits.z.begin() + idx);
    fData.hits.time.erase(fData.hits.time.begin() + idx);
    fData.hits.energy.erase(fData.hits.energy.begin() + idx);
    fData.hits.type.erase(fData.hits.type.begin() + idx);
    fData.sigmaX.erase(fData.sigmaX.begin() + idx);
    fData.sigmaY.erase(fData.sigmaY.begin() + idx);
    fData.sigmaZ.erase(fData.sigmaZ.begin() + idx);

    fData.trackNHits[n]--;
    RebuildTrackViews();
}

void TRestTrackEvent::MergeTrackHits(int n, int i, int j) {
    const int start = GetTrackStartIndex(n);
    const int gi = start + i, gj = start + j;

    const double enI = fData.hits.energy[gi];
    const double enJ = fData.hits.energy[gj];
    const double totalEnergy = enI + enJ;

    if (totalEnergy > 0) {
        fData.hits.x[gi] = (fData.hits.x[gi] * enI + fData.hits.x[gj] * enJ) / totalEnergy;
        fData.hits.y[gi] = (fData.hits.y[gi] * enI + fData.hits.y[gj] * enJ) / totalEnergy;
        fData.hits.z[gi] = (fData.hits.z[gi] * enI + fData.hits.z[gj] * enJ) / totalEnergy;
        fData.hits.time[gi] = (fData.hits.time[gi] * enI + fData.hits.time[gj] * enJ) / totalEnergy;

        fData.sigmaX[gi] = (fData.sigmaX[gi] * enI + fData.sigmaX[gj] * enJ) / totalEnergy;
        fData.sigmaY[gi] = (fData.sigmaY[gi] * enI + fData.sigmaY[gj] * enJ) / totalEnergy;
        fData.sigmaZ[gi] = (fData.sigmaZ[gi] * enI + fData.sigmaZ[gj] * enJ) / totalEnergy;

        fData.hits.energy[gi] = (float)totalEnergy;
    }

    RemoveTrackHit(n, j);
}

void TRestTrackEvent::PrintOnlyTracks() const {
    std::cout << "TrackEvent " << GetID() << std::endl;
    std::cout << "-----------------------" << std::endl;
    for (int i = 0; i < (int)fTrackHits.size(); i++) {
        std::cout << "Track " << i << " id : " << GetTrackID(i) << " parent : " << GetParentID(i)
                  << std::endl;
    }
    std::cout << "-----------------------" << std::endl;
}

void TRestTrackEvent::PrintTrackEvent(bool fullInfo) const {
    TRestEvent::PrintEvent();

    std::cout << "Number of tracks : " << GetNumberOfTracks() << std::endl;
    std::cout << "Number of tracks XYZ " << GetNumberOfTracks("XYZ") << std::endl;
    std::cout << "Number of tracks XZ " << GetNumberOfTracks("X") << std::endl;
    std::cout << "Number of tracks YZ " << GetNumberOfTracks("Y") << std::endl;
    std::cout << "+++++++++++++++++++++++++++++++++++" << std::endl;
    for (int i = 0; i < (int)fTrackHits.size(); i++) PrintTrack(i, fullInfo);
}

void TRestTrackEvent::PrintTrack(int n, bool fullInfo) const {
    XYZVector mean = fTrackHits[n].GetMeanPosition();

    std::cout << "Track ID : " << GetTrackID(n) << " Parent ID : " << GetParentID(n);

    if (isXY(n)) std::cout << " is XY " << std::endl;
    if (isXZ(n)) std::cout << " is XZ " << std::endl;
    if (isYZ(n)) std::cout << " is YZ " << std::endl;
    if (isXYZ(n)) std::cout << " is XYZ " << std::endl;
    std::cout << "Energy : " << GetTrackEnergy(n) << std::endl;
    std::cout << "Length : " << GetTrackLength(n) << std::endl;
    std::cout << "Mean position : ( " << mean.X() << " , " << mean.Y() << " , " << mean.Z() << " ) "
              << std::endl;
    std::cout << "Number of track hits : " << GetNumberOfHits(n) << std::endl;
    std::cout << "----------------------------------------" << std::endl;

    if (fullInfo) {
        fTrackHits[n].PrintHits();
        std::cout << "----------------------------------------" << std::endl;
    }
}

namespace {
/// Marker size of a hit, growing with its energy (as legacy TRestTrackEvent::DrawEvent for top level tracks)
double GetHitMarkerSize(const TRestHits& hits, int n) {
    const double minSize = 0.4, maxSize = 2.;
    if (hits.GetNumberOfHits() == 1) return 2;
    if (hits.GetNumberOfHits() > 100) return 0.8;

    const double maxEnergy = hits.GetMaximumHitEnergy(), meanEnergy = hits.GetMeanHitEnergy();
    if (maxEnergy <= meanEnergy) return maxSize;
    const double slope = maxSize / (maxEnergy - meanEnergy);
    return std::max(0.1, slope * (hits.GetEnergy(n) - meanEnergy) + maxSize - minSize);
}

/// Tracks with less hits are drawn with a line joining them (as legacy)
const size_t kMaxHitsForLines = 100;

}  // namespace

TPad* TRestTrackEvent::DrawEvent(const std::string& option) const {
    std::vector<std::string> options;
    for (const auto& opt : TRestTools::Split(option, ':')) {
        if (opt == "print") {
            PrintEvent();
        } else if (!opt.empty()) {
            options.push_back(opt);
        }
    }
    if (options.empty()) options.push_back("tracks");

    if (GetNumberOfTracks() == 0) {
        std::cout << "Empty event " << std::endl;
        return nullptr;
    }

    TVirtualPad* safePad = gPad;

    delete fPad;
    fPad = new TPad(Form("pad_track_event_%d", GetID()), "REST Track Viewer", 0, 0, 1, 1);
    fPad->Divide(1, options.size());
    fPad->Draw();

    for (size_t i = 0; i < options.size(); i++) {
        // name(rootOption)[pitch]
        const auto [name, histOption, pitch] = ParseDrawOption(options[i]);

        TVirtualPad* optionPad = fPad->cd(i + 1);
        if (name == "tracks") {
            DrawTracks(optionPad);
        } else if (name == "hits") {
            // View over the hits of all the tracks; DrawHistograms does not modify them
            TRestHits(const_cast<TRestHitsData*>(&fData.hits), 0, (int)fData.hits.x.size())
                .DrawHistograms(optionPad, histOption, pitch);
        } else {
            std::cout << "TRestTrackEvent::DrawEvent: unknown option '" << options[i] << "'" << std::endl;
        }
    }

    fPad->Modified();
    if (safePad) safePad->cd();
    return fPad;
}

void TRestTrackEvent::DrawTracks(TVirtualPad* pad) const {
    std::vector<int> tracks(GetNumberOfTracks());
    std::iota(tracks.begin(), tracks.end(), 0);

    std::vector<double> values[3];
    double maxEnergy = 0;
    bool has3D = false;
    for (int t : tracks) {
        const auto& hits = fTrackHits[t];
        for (size_t n = 0; n < hits.GetNumberOfHits(); n++) {
            for (int a = 0; a < 3; a++) {
                if (TRestHitsData::IsDefined(hits.GetType(n), a))
                    values[a].push_back(hits.GetCoordinate(n, a));
            }
            maxEnergy = std::max(maxEnergy, hits.GetEnergy(n));
            if (hits.GetType(n) % REST_HitType::XYZ == 0) has3D = true;
        }
    }

    // Ranges as TRestDetectorHitsEvent (margin around the hits)
    double min[3], max[3];
    for (int a = 0; a < 3; a++) {
        const TRestHits::Binning binning = TRestHits::GetBinning(values[a]);
        min[a] = binning.min;
        max[a] = binning.max;
    }

    // {u, v} coordinates of each view: the projections with hits defining both or, if there are none
    // (1D hits), each coordinate against the energy (v = -1)
    auto definesBoth = [](int type, int u, int v) {
        return TRestHitsData::IsDefined(type, u) && (v < 0 || TRestHitsData::IsDefined(type, v));
    };
    std::vector<std::pair<int, int>> views;
    for (const auto& plane : TRestHitsData::kPlanes) {
        bool hasHits = false;
        for (int t : tracks) {
            for (size_t n = 0; n < fTrackHits[t].GetNumberOfHits() && !hasHits; n++) {
                hasHits = definesBoth(fTrackHits[t].GetType(n), plane[0], plane[1]);
            }
        }
        if (hasHits) views.emplace_back(plane[0], plane[1]);
    }
    if (views.empty()) {
        for (int a = 0; a < 3; a++) {
            if (!values[a].empty()) views.emplace_back(a, -1);
        }
    }

    const int nPads = views.size() + (has3D ? 1 : 0);
    if (nPads == 0) return;
    pad->Divide(nPads, 1);

    // A colour per track: ROOT colours 2 (red, the first one in legacy) to 9
    std::vector<Color_t> colors;
    for (int t : tracks) colors.push_back(2 + t % 8);

    const std::string title = Form("Event ID %d", GetID());
    for (size_t i = 0; i < views.size(); i++) {
        const auto [u, v] = views[i];
        pad->cd(i + 1);
        SetPadMargins(gPad);

        auto* frame = new TH1F("frame", title.c_str(), 1, min[u], max[u]);
        frame->SetMinimum(v >= 0 ? min[v] : 0);
        frame->SetMaximum(v >= 0 ? max[v] : 1.1 * maxEnergy);
        DrawOwned(frame, "AXIS", TRestHitsData::kAxisTitles[u],
                  v >= 0 ? TRestHitsData::kAxisTitles[v] : "Energy");

        // First the hits of every track, then the track lines over them (as legacy)
        std::vector<TGraph*> lines;
        for (size_t k = 0; k < tracks.size(); k++) {
            const int t = tracks[k];
            const auto& hits = fTrackHits[t];

            std::vector<double> us, vs;
            for (size_t n = 0; n < hits.GetNumberOfHits(); n++) {
                if (!definesBoth(hits.GetType(n), u, v)) continue;
                us.push_back(hits.GetCoordinate(n, u));
                vs.push_back(v >= 0 ? hits.GetCoordinate(n, v) : hits.GetEnergy(n));

                auto* marker = new TMarker(us.back(), vs.back(), 20);
                marker->SetMarkerColor(colors[k]);
                marker->SetMarkerSize(GetHitMarkerSize(hits, n));
                marker->SetBit(TObject::kCanDelete);
                marker->Draw();
            }

            if (us.size() > 1 && us.size() < kMaxHitsForLines)
                lines.push_back(new TGraph(us.size(), us.data(), vs.data()));
        }
        for (auto* line : lines) {
            line->SetLineWidth(2);
            line->SetBit(TObject::kCanDelete);
            line->Draw("L");
        }
    }

    if (!has3D) return;

    pad->cd(nPads);
    auto* frame =
        new TH3F("XYZframe", title.c_str(), 1, min[0], max[0], 1, min[1], max[1], 1, min[2], max[2]);
    DrawOwned(frame, "", TRestHitsData::kAxisTitles[0], TRestHitsData::kAxisTitles[1],
              TRestHitsData::kAxisTitles[2]);

    std::vector<TPolyLine3D*> lines;
    for (size_t k = 0; k < tracks.size(); k++) {
        const int t = tracks[k];
        const auto& hits = fTrackHits[t];

        auto* line = new TPolyLine3D();
        for (size_t n = 0; n < hits.GetNumberOfHits(); n++) {
            if (hits.GetType(n) % REST_HitType::XYZ != 0) continue;
            line->SetNextPoint(hits.GetX(n), hits.GetY(n), hits.GetZ(n));

            auto* marker = new TPolyMarker3D(1, 20);
            marker->SetPoint(0, hits.GetX(n), hits.GetY(n), hits.GetZ(n));
            marker->SetMarkerColor(colors[k]);
            marker->SetMarkerSize(GetHitMarkerSize(hits, n));
            marker->SetBit(TObject::kCanDelete);
            marker->Draw();
        }

        // Size: points set (GetN is the allocated size)
        if (line->Size() > 1 && line->Size() < (int)kMaxHitsForLines) {
            lines.push_back(line);
        } else {
            delete line;
        }
    }
    // Over the hits of every track
    for (auto* line : lines) {
        line->SetLineWidth(2);
        line->SetBit(TObject::kCanDelete);
        line->Draw();
    }
}
