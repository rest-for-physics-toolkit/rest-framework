/// \class TRestDetectorAvalancheProcess
/// Applies the avalanche gain of the amplification gap to the electrons drifted by
/// TRestDetectorHitsDriftProcess. The amplification field is E = amplificationVoltage / gap (uniform,
/// parallel plates); the mean gain G and the Polya parameter theta at E come from the gain table of
/// the TRestDetectorMedium with that gap at the pressure and temperature of the medium (`table`, its key,
/// only if there are several; a field out of the range of the table is an error), with the transparency T
/// of the table, the fraction of the electrons whose avalanche reaches the anode (G and theta are those of
/// these avalanches). The gain of one electron follows a Polya distribution; a hit with energy E_hit
/// carries n = E_hit / W electrons (more than one with maxHits in hitsDrift); with T < 1, Binomial(m, T)
/// of its m electrons (n rounded, at least 1) are amplified, n' = n times that fraction (a hit with none is
/// removed), with T = 1 all of them, n' = n. Their total gain, a sum of n' Polya, is drawn from a Gamma(n'
/// (theta + 1), G / (theta + 1)). The energy of the hit is multiplied by the total gain over n, as legacy
/// multiplied it by the gain. G, theta and T used are written to the metadata of the process.
///
/// In a field map (special simulations, after TRestDetectorHitsDriftProcess with a drift response),
/// `responseFile` is an amplification response computed by restGarfield in the field map of a unit cell
/// (TRestDetectorAmplificationResponse, the `amplification` key of a TRestDetectorTransportManager) instead
/// of amplificationVoltage and gap: of the n = E_hit / W electrons of a hit (rounded, at least 1), each one
/// is amplified with the transparency of the response (the others are lost on the mesh or a dielectric) and
/// its gain is sampled from the histogram of the avalanche size; the energy of the hit is multiplied by the
/// total gain over n, and its time is delayed by a time sampled from the response (the time from the start
/// plane of the response, the end of the drift, to the anode). A hit with no electron amplified is
/// removed. The mean gain, theta and transparency of the response are written to the metadata.
/// With the map of the cell in the response (cellBins), the transparency and the gain depend on where the
/// hit is in the cell: the cell is the pixel of the readout containing the hit
/// (TRestDetectorReadout::GetPixelPosition, whatever the rotations of the readout and of its pixels), its
/// position in the pixel, as fractions of the pixel size along the local x and y of the pixel, gives the bin
/// of the cell, and the electrons of the hit pass with the transparency of the bin and their gains are
/// scaled by the mean size of the bin over the mean of all. The cell must be centred on the pixel with its
/// size (a warning if they differ by more than 5 %). A hit out of the pixels (e.g. between two readout
/// planes) gets the response averaged over the cell.
/// Charge sharing: the electrons at the anode on the pad of another cell, counted by restGarfield, crossed
/// the cell edge by diffusion below the start plane; each amplified hit is moved in the plane of the readout
/// (normal TRestDetectorReadout::GetReadoutNormal) by a Gaussian along each axis of the plane, of the sigma
/// giving that fraction (TRestDetectorAmplificationResponse::GetSharingSigma, ~20 um, written as
/// sharingSigma), after its bin in the cell is taken. With maxHits in hitsDrift, the electrons of a hit share
/// its position and its displacement. A response with charge sharing, as one with the map of the cell,
/// needs the readout.
///
/// Differences with legacy: the gain comes from the avalanche simulations of restGarfield at the voltage,
/// with Polya fluctuations, instead of a fixed detectorGain with a gaussian resolution
/// (energyReference, resolutionReference: that is TRestDetectorHitsSmearingProcess, not to be used with
/// this process).
///
/// gain, theta and transparency: not given (negative, theta -1), those of the gain table at the field;
/// given, used instead (gain and theta given: no table, amplificationVoltage and gap not needed, e.g. a gain
/// measured in the data, with transparency 1 if not given). With responseFile, transparency and
/// sharingSigma (mm): not given (negative), those of the response; given, used instead (transparency not
/// with the map of the cell); gain and theta are those of the response. All written with the values used.
///
/// Parameters: amplificationVoltage and gap, or responseFile; medium (empty: the only one with `charge`),
/// table (""), readout (with a response with the map of the cell; empty: the data readout), seed (0:
/// random seed; otherwise the generator is re-seeded at each event from the seed, the process name and the
/// event and subevent IDs, TRestEvent::EventSeed, so the result does not depend on the number of threads).
///
/// Example:
///
///    avalanche:
///      class: "TRestDetectorAvalancheProcess"
///      amplificationVoltage: 330 V
///      gap: 128 um
///
/// In a field map:
///
///    avalanche:
///      class: "TRestDetectorAvalancheProcess"
///      responseFile: "amplification_320V.root"

#include "TRestDetectorAvalancheProcess.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "TFile.h"
#include "TRestDetectorHitsEvent.h"
#include "TRestDetectorMedium.h"
#include "TRestDetectorReadoutManager.h"
#include "TRestDetectorTransportManager.h"
#include "TRestManager.h"

namespace {
/// Gamma(shape, scale) drawn from a TRandom (Marsaglia and Tsang). Not std::gamma_distribution, whose
/// algorithm depends on the standard library (the same seed would give other numbers on another platform)
double Gamma(TRandom& random, double shape, double scale) {
    if (!(shape > 0) || !(scale > 0)) return 0;
    if (shape < 1) {
        // Gamma(shape + 1) U^(1 / shape)
        const double gamma = Gamma(random, shape + 1, scale);
        return gamma * std::pow(random.Rndm(), 1 / shape);
    }
    const double d = shape - 1. / 3;
    const double c = 1 / std::sqrt(9 * d);
    while (true) {
        const double x = random.Gaus(0, 1);
        double v = 1 + c * x;
        if (v <= 0) continue;
        v = v * v * v;
        const double u = random.Rndm();
        if (u < 1 - 0.0331 * x * x * x * x || std::log(u) < 0.5 * x * x + d * (1 - v + std::log(v))) {
            return d * v * scale;
        }
    }
}
}  // namespace

static const bool TRestDetectorAvalancheProcess_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    using P = TRestDetectorAvalancheProcess;
    reg.RegisterField<P>("amplificationVoltage", &P::fAmplificationVoltage);
    reg.RegisterField<P>("gap", &P::fGap);
    reg.RegisterField<P>("medium", &P::fMediumName);
    reg.RegisterField<P>("table", &P::fTable);
    reg.RegisterField<P>("responseFile", &P::fResponseFile);
    reg.RegisterField<P>("readout", &P::fReadoutName);
    reg.RegisterField<P>("seed", &P::fSeed);
    reg.RegisterField<P>("gain", &P::fGain);
    reg.RegisterField<P>("theta", &P::fTheta);
    reg.RegisterField<P>("transparency", &P::fTransparency);
    reg.RegisterField<P>("sharingSigma", &P::fSharingSigma);
    return true;
}();

namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestDetectorAvalancheProcess", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestDetectorAvalancheProcess>(instanceName, params);
        });
    return true;
}();
}  // namespace

TRestDetectorAvalancheProcess::TRestDetectorAvalancheProcess() : TRestEventProcess() {
    fName = "TRestDetectorAvalancheProcess";
}

TRestDetectorAvalancheProcess::TRestDetectorAvalancheProcess(const std::string& instanceName,
                                                             const YAML::Node& node)
    : TRestEventProcess(instanceName, node) {
    LoadConfig();
}

TRestDetectorAvalancheProcess::TRestDetectorAvalancheProcess(const std::string& fileName,
                                                             const std::string& sectionName)
    : TRestEventProcess(fileName, sectionName) {
    LoadConfig();
}

void TRestDetectorAvalancheProcess::LoadConfig() {
    TRestEventProcess::LoadConfig();
    if (!fNode || fNode.IsNull()) {
        RESTError << "TRestDetectorAvalancheProcess::LoadConfig - YAML node is missing" << RESTendl;
        return;
    }
    UpdateParamsFromYAML<TRestDetectorAvalancheProcess>(fNode);
    UpdateYAMLFromParams<TRestDetectorAvalancheProcess>(fNode);
}

void TRestDetectorAvalancheProcess::InitProcess() {
    const std::string user = "TRestDetectorAvalancheProcess";
    // Given values (the defaults are negative, theta -1): used instead of the table or the response
    const bool gainGiven = fGain >= 0, thetaGiven = fTheta > -1;
    const bool transparencyGiven = fTransparency >= 0, sharingGiven = fSharingSigma >= 0;
    const bool tableNeeded = fResponseFile.empty() && !(gainGiven && thetaGiven);
    if (!fResponseFile.empty() && (fAmplificationVoltage != 0 || fGap != 0)) {
        throw std::runtime_error(user + ": responseFile or amplificationVoltage and gap, not both");
    }
    if (tableNeeded && (fAmplificationVoltage <= 0 || fGap <= 0)) {
        throw std::runtime_error(user + ": amplificationVoltage and gap must be > 0 (or responseFile, or " +
                                 "gain and theta)");
    }
    if (gainGiven && fGain == 0) throw std::runtime_error(user + ": gain must be > 0");
    if (transparencyGiven && fTransparency > 1)
        throw std::runtime_error(user + ": transparency must be <= 1");
    // Without a response the value used is 0 (also accepted, e.g. a configuration written)
    if (fResponseFile.empty() && sharingGiven && fSharingSigma != 0) {
        throw std::runtime_error(user + ": sharingSigma is only used with responseFile");
    }
    const auto* medium = &TRestDetectorMedium::FindCharge(fManager, fMediumName, user);
    fCharge = &medium->GetChargeResponse(user);

    // Seed 0: random seed. Otherwise re-seeded at each event in ProcessEvent
    InitRandom();
    fMediumName = medium->GetName();

    if (!fResponseFile.empty()) {
        // The amplification in a field map: the response instead of the gain table
        std::unique_ptr<TFile> file(TFile::Open(fResponseFile.c_str(), "READ"));
        if (!file || file->IsZombie()) throw std::runtime_error(user + ": cannot open " + fResponseFile);
        fResponse = std::make_shared<const TRestDetectorAmplificationResponse>(
            TRestDetectorAmplificationResponse::Read(file.get()));
        if (fResponse->fCollected <= 0) {
            throw std::runtime_error(user + ": the amplification response of " + fResponseFile +
                                     " has no avalanche at the anode");
        }
        if (!fResponse->fMedium.empty() && fResponse->fMedium != fMediumName) {
            RESTWarning << user << ": the amplification response of " << fResponseFile
                        << " is for the medium '" << fResponse->fMedium << "', not '" << fMediumName << "'"
                        << RESTendl;
        }
        // The gain and theta of the response (those written are accepted, e.g. a configuration written)
        const auto differs = [](double given, double used) {
            return std::abs(given - used) > 1e-9 * std::max(1.0, std::abs(used));
        };
        if ((gainGiven && differs(fGain, fResponse->fMeanSize)) ||
            (thetaGiven && differs(fTheta, fResponse->GetTheta()))) {
            throw std::runtime_error(user + ": gain and theta cannot be given with responseFile (the " +
                                     "avalanche sizes of the response)");
        }
        if (transparencyGiven && fResponse->HasCellMap() &&
            differs(fTransparency, fResponse->GetTransparency())) {
            throw std::runtime_error(user + ": transparency cannot be given with the map of the cell of " +
                                     fResponseFile + " (a transparency per bin of the cell)");
        }
        fGain = fResponse->fMeanSize;
        fTheta = fResponse->GetTheta();
        if (!transparencyGiven) fTransparency = fResponse->GetTransparency();
        if (!sharingGiven) fSharingSigma = fResponse->GetSharingSigma();
        fReadout = nullptr;
        fCellChecked = fNormalWarned = false;
        if (fResponse->HasCellMap() || fSharingSigma > 0) {
            // The hits located in the pixels of the readout, displaced in its plane
            fReadout =
                TRestDetectorReadoutManager::FindReadout(fManager, fReadoutName, user,
                                                         " (the amplification response of " + fResponseFile +
                                                             " has the map of the cell or charge sharing)");
        }
        UpdateYAMLFromParams<TRestDetectorAvalancheProcess>(fNode);
        return;
    }
    fResponse.reset();
    fReadout = nullptr;
    fSharingSigma = 0;
    if (!transparencyGiven) fTransparency = 1;

    if (tableNeeded) {
        const auto& table = fCharge->GetGainTable(fGap, fTable);
        const double field = fAmplificationVoltage / fGap;  // V/mm
        if (!gainGiven) fGain = table.GetGain(field);
        if (!thetaGiven) fTheta = table.GetTheta(field);
        if (!transparencyGiven) fTransparency = table.GetTransparency(field);
        if (fGain <= 0 || fTheta <= -1 || fTransparency <= 0) {
            throw std::runtime_error(user + ": table " + table.GetKey() + " gives gain " +
                                     std::to_string(fGain) + ", theta " + std::to_string(fTheta) +
                                     " and transparency " + std::to_string(fTransparency) +
                                     " (gain > 0, theta > -1 and transparency > 0 needed)");
        }
        fTable = table.GetKey();
    }
    // The stored metadata keeps the medium, the table and the gain used
    UpdateYAMLFromParams<TRestDetectorAvalancheProcess>(fNode);
}

void TRestDetectorAvalancheProcess::CheckCell(const TRestDetectorReadout::PixelPosition& pixel) {
    if (fCellChecked) return;
    fCellChecked = true;
    const double cellX = fResponse->fCellHigh[0] - fResponse->fCellLow[0];
    const double cellY = fResponse->fCellHigh[1] - fResponse->fCellLow[1];
    const double pixelX = 2 * pixel.halfSize.X(), pixelY = 2 * pixel.halfSize.Y();
    if (std::abs(cellX / pixelX - 1) > 0.05 || std::abs(cellY / pixelY - 1) > 0.05) {
        RESTWarning << "TRestDetectorAvalancheProcess: the cell of the amplification response of "
                    << fResponseFile << " (" << cellX << " x " << cellY
                    << " mm) is not the size of the pixel "
                    << "of the readout (" << pixelX << " x " << pixelY << " mm): the map of the cell is "
                    << "stretched to the pixel" << RESTendl;
    }
}

ROOT::Math::XYZVector TRestDetectorAvalancheProcess::Share(const ROOT::Math::XYZVector& position) {
    using V = ROOT::Math::XYZVector;
    const V normal = fReadout->GetReadoutNormal(position);
    if (!(normal.R() > 0)) {
        if (!fNormalWarned) {
            fNormalWarned = true;
            RESTWarning << "TRestDetectorAvalancheProcess: the readout has no normal at (" << position.X()
                        << ", " << position.Y() << ", " << position.Z()
                        << ") mm: no charge sharing for the hits there" << RESTendl;
        }
        return position;
    }
    // Two orthogonal axes of the plane (the Gaussian is the same along any axis of it)
    const V axis = std::abs(normal.X()) < 0.9 ? V(1, 0, 0) : V(0, 1, 0);
    const V first = axis.Cross(normal).Unit();
    const V second = normal.Cross(first);
    const double along = fRandom.Gaus(0, fSharingSigma);
    const double across = fRandom.Gaus(0, fSharingSigma);
    return position + along * first + across * second;
}

bool TRestDetectorAvalancheProcess::ProcessEvent(const TRestEvent& input, TRestEvent& output) {
    const auto* inputEvent = dynamic_cast<const TRestDetectorHitsEvent*>(&input);
    auto* outputEvent = dynamic_cast<TRestDetectorHitsEvent*>(&output);
    if (!inputEvent || !outputEvent) {
        throw std::runtime_error(
            "TRestDetectorAvalancheProcess: input/output is not a TRestDetectorHitsEvent");
    }

    outputEvent->Initialize();
    outputEvent->SetEventInfo(inputEvent);
    SeedRandom(*inputEvent);

    const double wValue = fCharge->GetWValue();
    for (size_t n = 0; n < inputEvent->GetNumberOfHits(); n++) {
        const double energy = inputEvent->GetEnergy(n);
        if (energy <= 0) continue;
        const double electrons = energy / wValue;
        if (fResponse) {
            // Each electron amplified with the transparency, its gain and the time of the hit from the
            // response; with the map, those of the bin of the hit in the cell, its pixel
            double transparency = fTransparency, factor = 1;
            TRestDetectorReadout::PixelPosition pixel;
            if (fReadout && fReadout->GetPixelPosition(inputEvent->GetPosition(n), pixel) &&
                pixel.halfSize.X() > 0 && pixel.halfSize.Y() > 0) {
                CheckCell(pixel);
                const int bin = fResponse->GetCellBin(0.5 + pixel.local.X() / (2 * pixel.halfSize.X()),
                                                      0.5 + pixel.local.Y() / (2 * pixel.halfSize.Y()));
                transparency = fResponse->GetCellTransparency(bin);
                factor = fResponse->GetCellGainFactor(bin);
            }
            const long count = std::max(1L, std::lround(electrons));
            double gain = 0;
            for (long e = 0; e < count; e++) {
                if (fRandom.Uniform() < transparency) gain += factor * fResponse->SampleSize(fRandom);
            }
            if (!(gain > 0)) continue;
            const double time = inputEvent->GetTime(n) + fResponse->SampleTime(fRandom);
            // Charge sharing: the diffusion below the start plane, after the bin of the hit in the cell
            const auto position =
                fSharingSigma > 0 ? Share(inputEvent->GetPosition(n)) : inputEvent->GetPosition(n);
            outputEvent->AddHit(position, energy * gain / count, time, inputEvent->GetType(n),
                                inputEvent->GetParticleID(n));
            continue;
        }
        // The electrons that reach the anode (each one with the transparency) and the sum of their Polya
        // gains
        double amplified = electrons;
        if (fTransparency < 1) {
            const long count = std::max(1L, std::lround(electrons));
            const int passed = fRandom.Binomial(static_cast<int>(count), fTransparency);
            if (passed == 0) continue;
            amplified = electrons * passed / count;
        }
        const double gain = Gamma(fRandom, amplified * (fTheta + 1), fGain / (fTheta + 1));
        outputEvent->AddHit(inputEvent->GetPosition(n), energy * gain / electrons, inputEvent->GetTime(n),
                            inputEvent->GetType(n), inputEvent->GetParticleID(n));
    }

    return outputEvent->GetNumberOfHits() > 0;
}
