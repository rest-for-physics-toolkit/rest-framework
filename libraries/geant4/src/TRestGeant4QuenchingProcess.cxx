#include "TRestGeant4QuenchingProcess.h"

#include <TMath.h>

#include <algorithm>
#include <cmath>

#include "TRestGeant4Event.h"
#include "TRestGeant4Metadata.h"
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

/// Lindhard factor of a track: the one of its initial kinetic energy (keV) for a nucleus (A and Z from its
/// PDG encoding 10LZZZAAAI) or a proton (A = Z = 1), 1 for any other particle
double TrackLindhardFactor(int particleID, double initialKineticEnergy) {
    if (REST_Particles::IsIon(particleID)) {
        return LindhardQuenchingFactor(initialKineticEnergy, REST_Particles::GetIonA(particleID),
                                       REST_Particles::GetIonZ(particleID));
    }
    if (particleID == 2212) return LindhardQuenchingFactor(initialKineticEnergy, 1, 1);
    return 1.0;
}

bool IsNeutralParticleWithoutBirksQuenching(const string& particleName) {
    const auto name = ToLower(particleName);
    return name == "gamma" || name == "opticalphoton" || name == "geantino" || name == "chargedgeantino" ||
           name.find("neutrino") != string::npos;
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
    fVolumeQuenching.clear();

    // The sensitive volumes by ID, as TRestGeant4AnalysisProcess (their names or, inside an assembly, their
    // logical volumes; the energy by name finds only the Geant4 names)
    const auto& sensitiveVolumes = fGeant4Metadata->GetSensitiveVolumes();
    fSensitiveVolumeIDs =
        geometryInfo.GetVolumeIDsFromNames({sensitiveVolumes.begin(), sensitiveVolumes.end()});

    RegisterObservable("sensitiveQuenched", fObs.sensitiveQuenched);
    RegisterObservable("sensitiveVolumeEnergyBefore", fObs.sensitiveVolumeEnergyBefore);
    RegisterObservable("sensitiveVolumeEnergyAfter", fObs.sensitiveVolumeEnergyAfter);

    // The quenching of each volume ID of the hits: the volumes matching the expressions, as
    // TRestGeant4AnalysisProcess (physical volumes or, if none, those of the matching logical volumes,
    // and the volumes of an assembly whose logical volume matches); a later entry overrides an earlier one
    const auto volumeIDs = geometryInfo.GetVolumeIDs();
    if (!volumeIDs.empty() && volumeIDs.back() >= 0) fVolumeQuenching.resize(volumeIDs.back() + 1);
    auto setQuenching = [this](int id, const std::string& model, double birksConstant, double fallback) {
        if (id < 0 || id >= static_cast<int>(fVolumeQuenching.size())) return;
        auto& quenching = fVolumeQuenching[id];
        quenching.model = model == "birks" ? VolumeQuenching::kBirks : VolumeQuenching::kLindhard;
        quenching.birksConstant = birksConstant;
        quenching.birksFallbackStepLength = fallback;
    };
    for (const auto& userVolume : fUserVolumes) {
        const auto ids = geometryInfo.GetVolumeIDsMatchingExpression(userVolume.fVolume);
        if (ids.empty()) {
            throw std::runtime_error("TRestGeant4QuenchingProcess '" + fName + "': no volume matches '" +
                                     userVolume.fVolume + "'");
        }
        for (const int id : ids) {
            setQuenching(id, userVolume.fModel, userVolume.fBirksConstant,
                         userVolume.fBirksFallbackStepLength);
        }
    }

    // `model`: all the other volumes of the geometry, with the Birks parameters of the process
    if (!fModel.empty()) {
        for (const int id : volumeIDs) {
            if (id >= 0 && fVolumeQuenching[id].model != VolumeQuenching::kNone) continue;
            setQuenching(id, fModel, fBirksConstant, fBirksFallbackStepLength);
        }
    }

    for (const int id : volumeIDs) {
        if (GetVolumeQuenching(id).model == VolumeQuenching::kNone) continue;
        fVolumes.insert(geometryInfo.GetVolumeFromID(id));
    }

    // The event energies are recomputed from the hits: without tracks they would all become 0
    if (!fGeant4Metadata->GetStoreTracks()) {
        throw std::runtime_error(
            "TRestGeant4QuenchingProcess: the simulation was made with storeTracks: false (no hits to "
            "quench); simulate with storeTracks: true");
    }

    RESTDebug << "TRestGeant4QuenchingProcess initialized with volumes" << RESTendl;
    for (const int id : volumeIDs) {
        const auto model = GetVolumeQuenching(id).model;
        if (model == VolumeQuenching::kNone) continue;
        RESTDebug << " " << geometryInfo.GetVolumeFromID(id) << " ("
                  << (model == VolumeQuenching::kBirks ? "birks" : "lindhard") << ")" << RESTendl;
    }
}

const TRestGeant4QuenchingProcess::VolumeQuenching& TRestGeant4QuenchingProcess::GetVolumeQuenching(
    int volumeID) const {
    static const VolumeQuenching kNotQuenched;
    if (volumeID < 0 || volumeID >= static_cast<int>(fVolumeQuenching.size())) return kNotQuenched;
    return fVolumeQuenching[volumeID];
}

/// \brief Quenches the hits of the event in the selected volumes and recomputes its energies.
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

    for (const int id : fSensitiveVolumeIDs) {
        fObs.sensitiveVolumeEnergyBefore += g4Event->GetEnergyInVolume(id);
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

    // The hits of each track in the flat arrays of the event (one lookup of the volume ID per hit)
    auto& hits = eventData.hitsStorage;
    for (size_t trackIndex = 0; trackIndex < eventData.trackIDs.size(); ++trackIndex) {
        const int particleID = eventData.trackParticleIDs[trackIndex];
        // Lindhard: one factor per nuclear recoil track, applied to all its hits in the lindhard volumes
        const double lindhardFactor =
            TrackLindhardFactor(particleID, eventData.trackInitialEnergies[trackIndex]);
        const bool birksQuenched =
            !IsNeutralParticleWithoutBirksQuenching(g4Event->GetParticleName(particleID));

        const size_t start = static_cast<size_t>(eventData.trackStartIndices[trackIndex]);
        const size_t nHits = static_cast<size_t>(eventData.trackNHits[trackIndex]);

        double trackNewDepositedEnergy = 0.0;

        for (size_t hit = start; hit < start + nHits; ++hit) {
            const int volumeID = eventData.hitVolumeID[hit];
            const double depositedEnergy = hits.energy[hit];

            double quenchingFactor = 1.0;

            const auto& quenching = GetVolumeQuenching(volumeID);
            if (depositedEnergy > 0) {
                if (quenching.model == VolumeQuenching::kBirks && birksQuenched) {
                    // The step ends at the hit and starts at the previous hit of the track in the same volume
                    double stepLength = quenching.birksFallbackStepLength;
                    if (hit > start && eventData.hitVolumeID[hit - 1] == volumeID) {
                        using ROOT::Math::XYZVector;
                        const double length = (XYZVector(hits.x[hit], hits.y[hit], hits.z[hit]) -
                                               XYZVector(hits.x[hit - 1], hits.y[hit - 1], hits.z[hit - 1]))
                                                  .R();
                        if (std::isfinite(length) && length > 0) stepLength = length;
                    }
                    quenchingFactor =
                        BirksQuenchingFactor(depositedEnergy, stepLength, quenching.birksConstant);
                } else if (quenching.model == VolumeQuenching::kLindhard) {
                    quenchingFactor = lindhardFactor;
                }
            }

            const auto visibleEnergy = depositedEnergy * quenchingFactor;

            if (fApplyToHitEnergies) hits.energy[hit] = static_cast<float>(visibleEnergy);

            if (visibleEnergy > 0) {
                trackNewDepositedEnergy += visibleEnergy;

                g4Event->AddEnergyInVolumeForParticleForProcess(visibleEnergy, volumeID, particleID,
                                                                eventData.hitProcessID[hit]);
            }
        }

        eventData.trackDepositedEnergy[trackIndex] = trackNewDepositedEnergy;
    }

    g4Event->ClearCache();
    g4Event->RefreshViews();

    for (const int id : fSensitiveVolumeIDs) {
        fObs.sensitiveVolumeEnergyAfter += g4Event->GetEnergyInVolume(id);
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
