#include "TRestGeant4QuenchingProcess.h"

#include <algorithm>
#include <cmath>

#include "TRestGeant4Event.h"
#include "TRestGeant4Metadata.h"
#include "TRestGeant4Track.h"
#include "TRestParticles.h"
#include "TRestRun.h"
#include "TRestTools.h"

using namespace std;
using TRestTools::ToLower;

static const bool TRestGeant4QuenchingInfo_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestGeant4QuenchingInfo>("name", &TRestGeant4QuenchingInfo::fVolume);
    reg.RegisterField<TRestGeant4QuenchingInfo>("model", &TRestGeant4QuenchingInfo::fModel);
    reg.RegisterField<TRestGeant4QuenchingInfo>("birksConstant", &TRestGeant4QuenchingInfo::fBirksConstant);
    reg.RegisterField<TRestGeant4QuenchingInfo>("birksFallbackStepLength",
                                                &TRestGeant4QuenchingInfo::fBirksFallbackStepLength);
    return true;
}();

TRestGeant4QuenchingInfo::TRestGeant4QuenchingInfo() : TRestMetadata() { fName = "TRestGeant4QuenchingInfo"; }

TRestGeant4QuenchingInfo::TRestGeant4QuenchingInfo(const std::string& name, const YAML::Node& node)
    : TRestMetadata(name, node) {
    LoadConfig();
}

void TRestGeant4QuenchingInfo::LoadConfig() {
    UpdateParamsFromYAML<TRestGeant4QuenchingInfo>(fNode);
    if (fModel.empty())
        throw std::invalid_argument("TRestGeant4QuenchingProcess: the volume '" + fVolume +
                                    "' has no model (lindhard or birks)");
    fModel = TRestTools::NormalizeOption("model", fModel, {"lindhard", "birks"});
    UpdateYAMLFromParams<TRestGeant4QuenchingInfo>(fNode);
}

static const bool TRestGeant4QuenchingProcess_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestGeant4QuenchingProcess>("applyToHitEnergies",
                                                   &TRestGeant4QuenchingProcess::fApplyToHitEnergies);
    reg.RegisterField<TRestGeant4QuenchingProcess>("volume", &TRestGeant4QuenchingProcess::fUserVolumes);
    reg.RegisterField<TRestGeant4QuenchingProcess>("model", &TRestGeant4QuenchingProcess::fModel);
    reg.RegisterField<TRestGeant4QuenchingProcess>("birksConstant",
                                                   &TRestGeant4QuenchingProcess::fBirksConstant);
    reg.RegisterField<TRestGeant4QuenchingProcess>("birksFallbackStepLength",
                                                   &TRestGeant4QuenchingProcess::fBirksFallbackStepLength);

    return true;
}();

namespace {
// Registration in MetadataClassRegistry
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestGeant4QuenchingProcess", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestGeant4QuenchingProcess>(instanceName, params);
        });
    return true;
}();

}  // namespace

namespace {
double Clamp01(double value) {
    if (value < 0) {
        return 0;
    }
    if (value > 1) {
        return 1;
    }
    return value;
}

/// Lindhard factor of a nuclear recoil of kinetic energy recoilEnergy (keV), mass number A and atomic
/// number Z
double LindhardQuenchingFactor(double recoilEnergy, int A, int Z) {
    if (recoilEnergy <= 0 || A <= 0 || Z <= 0) {
        return 1.0;
    }

    const double gamma = 11.5 * recoilEnergy * TMath::Power(Z, -7.0 / 3.0);
    const double g = 3 * TMath::Power(gamma, 0.15) + 0.7 * TMath::Power(gamma, 0.6) + gamma;
    const double k = 0.133 * TMath::Power(Z, 2.0 / 3.0) * TMath::Power(A, -1.0 / 2.0);
    return Clamp01(k * g / (1 + k * g));
}

/// Lindhard factor of a track: the one of its initial kinetic energy for a nucleus (A and Z from its PDG
/// encoding 10LZZZAAAI) or a proton (A = Z = 1), 1 for any other particle
double TrackLindhardFactor(const TRestGeant4Track& track) {
    const int particleID = track.GetParticleID();
    if (REST_Particles::IsIon(particleID)) {
        return LindhardQuenchingFactor(track.GetInitialKineticEnergy(), REST_Particles::GetIonA(particleID),
                                       REST_Particles::GetIonZ(particleID));
    }
    if (particleID == 2212) return LindhardQuenchingFactor(track.GetInitialKineticEnergy(), 1, 1);
    return 1.0;
}

bool IsNeutralParticleWithoutBirksQuenching(const string& particleName) {
    const auto name = ToLower(particleName);
    return name == "gamma" || name == "opticalphoton" || name == "geantino" || name == "chargedgeantino" ||
           name.find("neutrino") != string::npos;
}

/// The length of the Geant4 step of a hit: the energy of a hit is deposited along the step ending at it,
/// which starts at the previous hit of the track (in the same volume). The fallback length for the first hit
/// of the track, or if the previous hit is in another volume (the steps in between are not stored)
double EstimateStepLength(const TRestGeant4Track& track, int hitIndex, double fallbackStepLength) {
    if (hitIndex <= 0 || hitIndex >= static_cast<int>(track.GetNumberOfHits())) {
        return fallbackStepLength;
    }

    if (track.GetHitVolumeID(hitIndex - 1) != track.GetHitVolumeID(hitIndex)) {
        return fallbackStepLength;
    }

    const double stepLength = (track.GetHitPosition(hitIndex) - track.GetHitPosition(hitIndex - 1)).R();

    if (!std::isfinite(stepLength) || stepLength <= 0) {
        return fallbackStepLength;
    }

    return stepLength;
}

double BirksQuenchingFactor(double energy, double stepLength, double birksConstant) {
    if (energy <= 0 || stepLength <= 0 || birksConstant <= 0) {
        return 1.0;
    }

    const double dEdx = energy / stepLength;
    return Clamp01(1.0 / (1.0 + birksConstant * dEdx));
}

}  // namespace

/// \brief Default constructor for raw signal analysis processing.
TRestGeant4QuenchingProcess::TRestGeant4QuenchingProcess() : TRestEventProcess() {
    fName = "TRestGeant4QuenchingProcess";
}

/// \brief Constructor from an in-memory YAML node.
TRestGeant4QuenchingProcess::TRestGeant4QuenchingProcess(const std::string& instanceName,
                                                         const YAML::Node& node)
    : TRestEventProcess(instanceName, node) {
    LoadConfig();
}

/// \brief Constructor from a file and YAML section name.
TRestGeant4QuenchingProcess::TRestGeant4QuenchingProcess(const std::string& fileName,
                                                         const std::string& sectionName)
    : TRestEventProcess(fileName, sectionName) {
    LoadConfig();
}

/// \brief Loads process parameters and synchronizes resolved values back to YAML.
void TRestGeant4QuenchingProcess::LoadConfig() {
    TRestEventProcess::LoadConfig();

    if (!fNode || fNode.IsNull()) {
        RESTError << "TRestGeant4QuenchingProcess::LoadConfig YAML node is missing" << RESTendl;
        return;
    }

    UpdateParamsFromYAML<TRestGeant4QuenchingProcess>(fNode);
    if (!fModel.empty()) fModel = TRestTools::NormalizeOption("model", fModel, {"lindhard", "birks"});

    for (auto& userVolume : fUserVolumes) {
        if (userVolume.fBirksConstant == 0) userVolume.fBirksConstant = fBirksConstant;
        if (userVolume.fBirksFallbackStepLength == 0)
            userVolume.fBirksFallbackStepLength = fBirksFallbackStepLength;
        // userVolume.UpdateYAML();
    }

    // Sync resolved parameters to the node
    UpdateYAMLFromParams<TRestGeant4QuenchingProcess>(fNode);
}

/// \brief Registers all event observables produced by this process.
void TRestGeant4QuenchingProcess::InitProcess() {
    // The metadata of the run or, without one (e.g. no input file), the one given
    auto* runMetadata =
        fRunInfo ? dynamic_cast<TRestGeant4Metadata*>(fRunInfo->GetMetadataClass("TRestGeant4Metadata"))
                 : nullptr;
    if (runMetadata) fGeant4Metadata = runMetadata;
    if (!fGeant4Metadata) {
        throw std::runtime_error("TRestGeant4QuenchingProcess: no TRestGeant4Metadata found");
    }
    const auto& geometryInfo = fGeant4Metadata->GetGeant4GeometryInfo();

    fVolumes.clear();
    fVolumeModels.clear();
    fVolumeBirksConstants.clear();
    fVolumeBirksFallbackStepLengths.clear();

    RegisterObservable("sensitiveQuenched", fObs.sensitiveQuenched);
    RegisterObservable("sensitiveVolumeEnergyBefore", fObs.sensitiveVolumeEnergyBefore);
    RegisterObservable("sensitiveVolumeEnergyAfter", fObs.sensitiveVolumeEnergyAfter);

    // check all the user volume expressions are valid and correspond to at least a volume
    for (auto& userVolume : fUserVolumes) {
        // physical volumes matching the expression or, if none, those of the matching logical volumes
        const auto volumeNames = geometryInfo.GetVolumesMatchingExpression(userVolume.fVolume);

        if (volumeNames.empty()) {
            throw std::runtime_error("TRestGeant4QuenchingProcess '" + fName + "': no volume matches '" +
                                     userVolume.fVolume + "'");
        }

        for (const auto& volumeNameString : volumeNames) {
            RESTDebug << "Volume: " << volumeNameString << RESTendl;
            fVolumes.insert(volumeNameString);
            fVolumeModels[volumeNameString] = userVolume.fModel;
            fVolumeBirksConstants[volumeNameString] = userVolume.fBirksConstant;
            fVolumeBirksFallbackStepLengths[volumeNameString] = userVolume.fBirksFallbackStepLength;
        }
    }

    // `model`: all the other volumes of the geometry, with the Birks parameters of the process
    if (!fModel.empty()) {
        for (const auto& volumeName : geometryInfo.GetAllPhysicalVolumes()) {
            if (fVolumes.count(volumeName)) continue;
            fVolumes.insert(volumeName);
            fVolumeModels[volumeName] = fModel;
            fVolumeBirksConstants[volumeName] = fBirksConstant;
            fVolumeBirksFallbackStepLengths[volumeName] = fBirksFallbackStepLength;
        }
    }

    // The event energies are recomputed from the hits: without tracks they would all become 0
    if (!fGeant4Metadata->GetStoreTracks()) {
        throw std::runtime_error(
            "TRestGeant4QuenchingProcess: the simulation was made with storeTracks: false (no hits to "
            "quench); simulate with storeTracks: true");
    }

    RESTDebug << "TRestGeant4QuenchingProcess initialized with volumes" << RESTendl;
    for (const auto& volume : fVolumes) {
        RESTDebug << " " << volume << " (" << fVolumeModels[volume] << ")" << RESTendl;
    }
}

/// \brief Computes per-signal and event-level pulse-shape observables for one event.
bool TRestGeant4QuenchingProcess::ProcessEvent(const TRestEvent& input, TRestEvent& output) {
    output.CopyFrom(&input);

    auto* g4Event = dynamic_cast<TRestGeant4Event*>(&output);
    if (!g4Event) {
        throw std::runtime_error("TRestGeant4QuenchingProcess: output is not a TRestGeant4Event");
    }
    g4Event->SetGeant4Metadata(fGeant4Metadata);

    fObs.clear();
    fObs.sensitiveVolumeEnergyBefore = 0.0;
    fObs.sensitiveVolumeEnergyAfter = 0.0;

    const auto sensitiveVolumes = fGeant4Metadata->GetSensitiveVolumes();
    for (const auto& sensitiveVolumeName : sensitiveVolumes) {
        fObs.sensitiveVolumeEnergyBefore += g4Event->GetEnergyInVolume(sensitiveVolumeName);
    }

    // The deposited energies (total, per volume and per volume, particle and process) are recomputed
    // from the visible energy of the hits, as legacy
    auto& eventData = g4Event->fEventData;
    eventData.totalDepositedEnergy = 0.0;
    std::fill(eventData.volumeDepositedEnergy.begin(), eventData.volumeDepositedEnergy.end(), 0.0);
    eventData.crossVolumeIDs.clear();
    eventData.crossParticleIDs.clear();
    eventData.crossProcessIDs.clear();
    eventData.crossDepositedEnergies.clear();
    g4Event->RebuildCrossIndex();

    g4Event->ClearCache();

    for (int trackIndex = 0; trackIndex < static_cast<int>(g4Event->GetNumberOfTracks()); ++trackIndex) {
        auto track = g4Event->GetTrack(trackIndex);

        const std::string particleName = track.GetParticleName();
        // Lindhard: one factor per nuclear recoil track, applied to all its hits in the lindhard volumes
        const double lindhardFactor = TrackLindhardFactor(track);

        const size_t nHits = track.GetNumberOfHits();

        double trackNewDepositedEnergy = 0.0;

        for (size_t hitIndex = 0; hitIndex < nHits; ++hitIndex) {
            const std::string physicalVolumeName = track.GetHitVolumeName(hitIndex);

            std::string cleanVolumeName =
                fGeant4Metadata->GetGeant4GeometryInfo().GetGeant4NameFiltered(physicalVolumeName);

            const double depositedEnergy = track.GetHitEnergy(hitIndex);

            double quenchingFactor = 1.0;

            if ((fVolumes.count(cleanVolumeName) || fVolumes.count(physicalVolumeName)) &&
                depositedEnergy > 0) {
                const std::string targetVol =
                    fVolumes.count(cleanVolumeName) ? cleanVolumeName : physicalVolumeName;

                const auto model =
                    fVolumeModels.count(targetVol) ? fVolumeModels[targetVol] : std::string("lindhard");

                if (model == "birks") {
                    if (!IsNeutralParticleWithoutBirksQuenching(particleName)) {
                        const double stepLength = EstimateStepLength(
                            track, static_cast<int>(hitIndex), fVolumeBirksFallbackStepLengths[targetVol]);

                        quenchingFactor = BirksQuenchingFactor(depositedEnergy, stepLength,
                                                               fVolumeBirksConstants[targetVol]);
                    }

                } else if (model == "lindhard") {
                    quenchingFactor = lindhardFactor;
                }
            }

            const auto visibleEnergy = depositedEnergy * quenchingFactor;

            if (fApplyToHitEnergies) {
                track.SetHitEnergy(hitIndex, visibleEnergy);
            }

            if (visibleEnergy > 0) {
                trackNewDepositedEnergy += visibleEnergy;

                g4Event->AddEnergyInVolumeForParticleForProcess(visibleEnergy, track.GetHitVolumeID(hitIndex),
                                                                track.GetParticleID(),
                                                                track.GetHitProcess(hitIndex));
            }
        }

        g4Event->fEventData.trackDepositedEnergy[trackIndex] = trackNewDepositedEnergy;
    }

    g4Event->ClearCache();
    g4Event->RefreshViews();

    for (const auto& sensitiveVolumeName : sensitiveVolumes) {
        fObs.sensitiveVolumeEnergyAfter += g4Event->GetEnergyInVolume(sensitiveVolumeName);
    }
    g4Event->fEventData.sensitiveVolumeEnergy = fObs.sensitiveVolumeEnergyAfter;

    fObs.sensitiveQuenched =
        TMath::Abs(fObs.sensitiveVolumeEnergyAfter - fObs.sensitiveVolumeEnergyBefore) > 1e-2;
    RESTDebug << fObs.sensitiveVolumeEnergyBefore << " " << fObs.sensitiveVolumeEnergyAfter << " "
              << fObs.sensitiveQuenched << RESTendl;

    return true;
}

/// \brief Finalization hook for the analysis process.
void TRestGeant4QuenchingProcess::EndProcess() {}
