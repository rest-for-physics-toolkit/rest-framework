/// The data model of restG4: the TRestGeant4Event filled from Geant4 (EventBuilder) and the tracks removed
/// from it before it is stored (OutputManager)

#include <TRestGeant4Event.h>
#include <TRestGeant4Metadata.h>
#include <TRestGeant4PhysicsInfo.h>

#include <G4Event.hh>
#include <G4HadronicProcess.hh>
#include <G4Nucleus.hh>

#include "EventBuilder.h"
#include "SimulationManager.h"

using namespace std;

void EventBuilder::Reset() {
    fHasPendingInitialStep = false;
    fPendingInitialStepIndex = 0;
}

void EventBuilder::UpdatePrimaryData(TRestGeant4Event& event, const G4Event* g4Event,
                                     const G4ThreeVector& primaryPosition) const {
    if (!g4Event) return;

    auto& d = event.fEventData;
    d.primaryParticleIDs.clear();
    d.primaryEnergies.clear();
    d.primaryDirectionX.clear();
    d.primaryDirectionY.clear();
    d.primaryDirectionZ.clear();

    // The primary generator gives a vertex per particle (each with its own origin): the particles of all
    // the vertices are stored, the primary position is the origin generated of the first one (its vertex
    // is where it enters the world if it was generated outside)
    if (!g4Event->GetPrimaryVertex()) return;

    d.primaryPositionX = primaryPosition.x() / CLHEP::mm;
    d.primaryPositionY = primaryPosition.y() / CLHEP::mm;
    d.primaryPositionZ = primaryPosition.z() / CLHEP::mm;

    const auto* metadata = event.GetGeant4Metadata();
    for (int v = 0; v < g4Event->GetNumberOfPrimaryVertex(); ++v) {
        const auto* primaryVertex = g4Event->GetPrimaryVertex(v);
        if (!primaryVertex) continue;

        for (int i = 0; i < primaryVertex->GetNumberOfParticle(); ++i) {
            const auto* primaryParticle = primaryVertex->GetPrimary(i);

            if (!primaryParticle || !primaryParticle->GetParticleDefinition()) continue;

            const auto* definition = primaryParticle->GetParticleDefinition();
            d.primaryParticleIDs.push_back(definition->GetPDGEncoding());
            if (metadata) {
                metadata->fGeant4PhysicsInfo.InsertParticleName(definition->GetPDGEncoding(),
                                                                definition->GetParticleName());
            }

            d.primaryEnergies.emplace_back(primaryParticle->GetKineticEnergy() / CLHEP::keV);

            const auto& direction = primaryParticle->GetMomentumDirection();
            d.primaryDirectionX.push_back(direction.x());
            d.primaryDirectionY.push_back(direction.y());
            d.primaryDirectionZ.push_back(direction.z());
        }
    }
}

bool EventBuilder::InsertTrack(TRestGeant4Event& event, const G4Track* track) {
    if (!track) return false;

    if (!fHasPendingInitialStep) {
        G4Exception("EventBuilder::InsertTrack", "REST_G4_MISSING_INITIAL_STEP", FatalException,
                    "Track without its initial step (recorded by TrackingAction::PreUserTrackingAction)");
    }

    auto& d = event.fEventData;
    const bool isTracksEmpty = d.trackIDs.empty();

    if ((isTracksEmpty && event.IsSubEvent()) ||
        (isTracksEmpty && !event.IsSubEvent() && event.GetGeant4Metadata()->GetNumberOfSources() == 1)) {
        d.subEventParticleID = track->GetParticleDefinition()->GetPDGEncoding();

        d.subEventEnergy = track->GetKineticEnergy() / CLHEP::keV;

        const auto& position = track->GetPosition();
        d.subEventPositionX = position.x() / CLHEP::mm;
        d.subEventPositionY = position.y() / CLHEP::mm;
        d.subEventPositionZ = position.z() / CLHEP::mm;

        const auto& momentum = track->GetMomentumDirection();
        d.subEventDirectionX = momentum.x();
        d.subEventDirectionY = momentum.y();
        d.subEventDirectionZ = momentum.z();
    }

    const std::size_t currentTrackIndex = d.trackIDs.size();

    if (currentTrackIndex == 0 && event.GetSubID() == 0) fGlobalTimeOffset = 0;

    event.fTrackIDToTrackIndex[track->GetTrackID()] = static_cast<int>(currentTrackIndex);

    const std::size_t startHitIdx = fPendingInitialStepIndex;

    d.trackIDs.push_back(track->GetTrackID());
    d.parentIDs.push_back(track->GetParentID());

    // The particle (inserted by the initial step) and the creator process, inserted here: it may be a
    // process of a step that was not stored (parent outside the active volumes)
    d.trackParticleIDs.push_back(track->GetParticleDefinition()->GetPDGEncoding());

    const auto* creator = track->GetCreatorProcess();
    const int creatorID =
        creator ? GetProcessID(creator) : TRestGeant4PhysicsInfo::kPrimaryGeneratorProcessID;
    const auto* metadata = event.GetGeant4Metadata();
    if (metadata && fOutputManager.IsNewProcessID(creatorID)) {
        if (creator) {
            metadata->fGeant4PhysicsInfo.InsertProcessName(
                creatorID, creator->GetProcessName(),
                G4VProcess::GetProcessTypeName(creator->GetProcessType()));
        } else {
            metadata->fGeant4PhysicsInfo.InsertProcessName(creatorID, "PrimaryGenerator", "REST-for-physics");
        }
    }
    d.trackCreatorProcessIDs.push_back(creatorID);

    d.trackDepositedEnergy.push_back(0.0);

    d.trackInitialEnergies.push_back(track->GetKineticEnergy() / CLHEP::keV);

    d.trackStartIndices.push_back(startHitIdx);
    d.trackNHits.push_back(1);

    d.trackGlobalTimestamps.push_back(track->GetGlobalTime() / CLHEP::microsecond);

    d.trackTimeOffsets.push_back(fGlobalTimeOffset);
    d.trackTimeLengths.push_back(0.0);
    d.trackLengths.push_back(0.0);
    d.trackWeights.push_back(track->GetWeight());

    const G4ThreeVector& trackOrigin = track->GetPosition();

    d.trackInitialPositionX.push_back(trackOrigin.x() / CLHEP::mm);
    d.trackInitialPositionY.push_back(trackOrigin.y() / CLHEP::mm);
    d.trackInitialPositionZ.push_back(trackOrigin.z() / CLHEP::mm);

    // Filled by RebuildSecondaries when the event is submitted: the children of a track are not
    // consecutive while simulating (Geant4 stack order)
    d.trackSecondariesIndices.push_back(0);
    d.trackSecondariesOffsets.push_back(0);

    Reset();

    return true;
}

void EventBuilder::UpdateTrack(TRestGeant4Event& event, const G4Track* track) {
    auto& d = event.fEventData;
    if (!track || d.trackIDs.empty()) return;

    const std::size_t index = d.trackIDs.size() - 1;

    if (track->GetTrackID() != d.trackIDs.at(index)) {
        G4Exception("EventBuilder::UpdateTrack", "REST_G4_TRACK_ID_MISMATCH", FatalException,
                    "Mistmatch of trackID while updating track");
    }

    d.trackLengths[index] = track->GetTrackLength() / CLHEP::mm;

    d.trackTimeLengths[index] = track->GetLocalTime() / CLHEP::microsecond;

    const auto* metadata = event.GetGeant4Metadata();

    if (!metadata || !metadata->isGlobalTimeReset()) return;

    d.trackTimeOffsets[index] = fGlobalTimeOffset;

    // In us, as the times stored
    const double precision = metadata->GetResetTimePrecision();

    const double globalTime = track->GetGlobalTime() / CLHEP::microsecond;

    const auto* step = track->GetStep();

    if (!step || !step->GetPostStepPoint()) return;

    const auto* process = step->GetPostStepPoint()->GetProcessDefinedStep();

    if (!process) return;

    if (process->GetProcessName() == "RadioactiveDecay" && globalTime + precision == globalTime) {
        // Only the products of the decay (the last step of the track): the secondaries created before it
        // (e.g. delta electrons of the ion in flight) keep their time
        const auto* secondaries = step->GetSecondaryInCurrentStep();

        fGlobalTimeOffset += globalTime;

        if (secondaries != nullptr) {
            for (const auto* secondary : *secondaries) {
                if (secondary) const_cast<G4Track*>(secondary)->SetGlobalTime(0.);
            }
        }
    }
}

void EventBuilder::InsertStep(TRestGeant4Event& event, const G4Step* step) {
    if (!step || !step->GetTrack()) return;

    const G4Track* track = step->GetTrack();
    const bool isInitialStep = track->GetCurrentStepNumber() == 0;

    const TRestGeant4Metadata* metadata = event.GetGeant4Metadata();

    if (!metadata) {
        G4Exception("EventBuilder::InsertStep", "REST_G4_MISSING_METADATA", FatalException,
                    "Missing Geant4 metadata while inserting a step.");
        return;
    }

    const auto* physicalVolume = step->GetPreStepPoint()->GetPhysicalVolume();

    if (!physicalVolume) return;

    auto& d = event.fEventData;

    // The volume ID, kill and active flags of the Geant4 physical volume (its name, as the active, kill and
    // sensitive volumes and the volume IDs: also for nested volumes and the volumes of assemblies,
    // av_<n>_impr_<n>_<logical>_pv_<n>), cached by the thread at its first step
    const auto& volume = fOutputManager.GetVolumeInfo(physicalVolume);

    // A kill volume does not need to be active: the track is killed, its hits are not stored
    const bool kill = volume.kill;

    // An active volume whose hits are not stored in this event (its chance) is as a non active one
    const bool stored = fOutputManager.IsActiveVolumeStoredInEvent(volume.activeIndex);
    if (!stored && !isInitialStep) {
        if (kill) const_cast<G4Track*>(track)->SetTrackStatus(fStopAndKill);
        return;
    }

    const auto* particle = track->GetDefinition();

    if (!particle) return;

    const auto particleID = particle->GetPDGEncoding();

    auto energy = step->GetTotalEnergyDeposit() / CLHEP::keV;

    // The names of the IDs are inserted in the physics information (shared, with a lock) the first time
    // the thread sees them
    if (fOutputManager.IsNewParticleID(particleID)) {
        metadata->fGeant4PhysicsInfo.InsertParticleName(particleID, particle->GetParticleName());
    }

    const auto* process = step->GetPostStepPoint()->GetProcessDefinedStep();

    // "Init" for the initial step
    const bool init = isInitialStep || process == nullptr;
    int processID = init ? 0 : GetProcessID(process);

    if (kill) {
        processID = TRestGeant4PhysicsInfo::kKillProcessID;
        energy = 0;

        const_cast<G4Track*>(track)->SetTrackStatus(fStopAndKill);
    }

    if (fOutputManager.IsNewProcessID(processID)) {
        auto& physicsInfo = metadata->fGeant4PhysicsInfo;
        if (kill) {
            physicsInfo.InsertProcessName(processID, "REST-for-physics-kill", "REST-for-physics");
        } else if (init) {
            physicsInfo.InsertProcessName(processID, "Init", "Init");
        } else {
            physicsInfo.InsertProcessName(processID, process->GetProcessName(),
                                          G4VProcess::GetProcessTypeName(process->GetProcessType()));
        }
    }

    const G4ThreeVector& position = track->GetPosition();

    const double x = position.x() / CLHEP::mm;
    const double y = position.y() / CLHEP::mm;
    const double z = position.z() / CLHEP::mm;

    const double hitGlobalTime = track->GetGlobalTime() / CLHEP::microsecond;

    const G4ThreeVector& momentum = track->GetMomentumDirection();

    const int volumeID = volume.id;

    d.hitsStorage.x.push_back(x);
    d.hitsStorage.y.push_back(y);
    d.hitsStorage.z.push_back(z);
    d.hitsStorage.time.push_back(hitGlobalTime);
    d.hitsStorage.energy.push_back(energy);
    d.hitsStorage.type.push_back(TRestHitsData::REST_HitType::XYZ);

    d.hitProcessID.push_back(processID);
    d.hitVolumeID.push_back(volumeID);

    d.hitKineticEnergy.push_back(track->GetKineticEnergy() / CLHEP::keV);

    d.hitMomentumDirectionX.push_back(momentum.x());
    d.hitMomentumDirectionY.push_back(momentum.y());
    d.hitMomentumDirectionZ.push_back(momentum.z());

    if (metadata->GetStoreHadronicTargetInfo()) {
        int atomicNumber = 0;
        int atomicMassNumber = 0;

        if (!isInitialStep && process != nullptr && process->GetProcessType() == G4ProcessType::fHadronic) {
            auto* hadronicProcess = dynamic_cast<const G4HadronicProcess*>(process);

            auto* targetNucleus =
                hadronicProcess ? const_cast<G4Nucleus*>(hadronicProcess->GetTargetNucleus()) : nullptr;

            if (targetNucleus != nullptr) {
                auto isotope = targetNucleus->GetIsotope();

                if (isotope) {
                    atomicNumber = isotope->GetZ();
                    atomicMassNumber = isotope->GetN();
                }
            }
        }

        d.hitHadronicTargetIsotopeZ.push_back(atomicNumber);

        d.hitHadronicTargetIsotopeA.push_back(atomicMassNumber);
    }

    if (isInitialStep) {
        fHasPendingInitialStep = true;
        fPendingInitialStepIndex = d.hitsStorage.x.size() - 1;
    } else {
        if (!d.trackNHits.empty()) {
            const std::size_t activeTrackIndex = d.trackNHits.size() - 1;

            d.trackNHits[activeTrackIndex]++;

            d.trackDepositedEnergy[activeTrackIndex] += energy;
        }
    }

    fOutputManager.AddEnergyToVolumeForParticleForProcess(energy, volumeID, particleID, processID);
}

int EventBuilder::GetProcessID(const G4VProcess* process) {
    if (!process) return 0;

    return process->GetProcessType() * 1000 + process->GetProcessSubType();
}

void OutputManager::RemoveUnwantedTracks() {
    const auto& metadata = fSimulationManager->GetRestMetadata();
    auto& eventData = fEvent->fEventData;

    std::set<int> trackIDsToKeep;

    const auto tracks = fEvent->GetTracks();

    for (const auto& track : tracks) {
        if (trackIDsToKeep.count(track.GetTrackID()) > 0) continue;

        const auto hits = track.GetHits();

        for (std::size_t i = 0; i < track.GetNumberOfHits(); ++i) {
            if (!metadata->GetRemoveUnwantedTracksKeepZeroEnergyTracks() &&
                hits.GetEnergy(static_cast<int>(i)) <= 0) {
                continue;
            }

            const auto volume = metadata->GetGeant4GeometryInfo().GetVolumeFromID(track.GetHitVolumeID(i));

            if (!metadata->IsKeepTracksVolume(volume)) continue;

            trackIDsToKeep.insert(track.GetTrackID());

            int parentID = track.GetParentID();

            while (parentID >= 0) {
                const auto parentTrackIt = fEvent->GetTrackIDToTrackIndex().find(parentID);

                if (parentTrackIt == fEvent->GetTrackIDToTrackIndex().end()) {
                    break;
                }

                trackIDsToKeep.insert(parentID);

                parentID = tracks[parentTrackIt->second].GetParentID();
            }

            break;
        }
    }

    if (metadata->GetVerboseLevel() >= TRestLogManager::REST_Verbose_Level::REST_Debug) {
        cout << "Event " << fEvent->GetID() << " tracks to keep " << trackIDsToKeep.size() << "/"
             << fEvent->GetNumberOfTracks() << endl;
    }

    fEvent->KeepTracks(trackIDsToKeep);

    // A track whose parent was removed hangs from the primary generator
    for (std::size_t k = 0; k < eventData.trackIDs.size(); ++k) {
        const int parentID = eventData.parentIDs[k];

        if (parentID > 0 &&
            fEvent->GetTrackIDToTrackIndex().find(parentID) == fEvent->GetTrackIDToTrackIndex().end()) {
            eventData.parentIDs[k] = 0;
        }
    }
}

void OutputManager::RemoveEmptyTracks() {
    std::set<int> trackIDsToKeep;
    for (const auto& track : fEvent->GetTracks()) {
        // The hits after the initial one are only stored in the volumes stored in this event
        bool empty = track.GetNumberOfHits() <= 1;
        if (empty && track.GetNumberOfHits() == 1) empty = !IsVolumeIDStoredInEvent(track.GetHitVolumeID(0));
        if (!empty) trackIDsToKeep.insert(track.GetTrackID());
    }
    if (trackIDsToKeep.size() == fEvent->GetNumberOfTracks()) return;

    fEvent->KeepTracks(trackIDsToKeep);
}
