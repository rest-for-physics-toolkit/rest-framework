
#include "StackingAction.h"

#include <TRestGeant4Metadata.h>

#include <G4ParticleTable.hh>
#include <G4Track.hh>
#include <G4VProcess.hh>

#include "SimulationManager.h"

using namespace std;

StackingAction::StackingAction(SimulationManager* simulationManager) : fSimulationManager(simulationManager) {
    fMaxAllowedLifetime = fSimulationManager->GetRestMetadata()->GetSubEventTimeDelay() * CLHEP::microsecond;

    // Neutrinos, looked up and not defined: built for each worker thread, defining them (physics lists
    // without leptons, as for geantinos) would insert them in the shared particle table from several
    // threads at once (fatal G4Exception PART122). Not defined, they are never produced
    for (const char* name : {"nu_e", "anti_nu_e", "nu_mu", "anti_nu_mu", "nu_tau", "anti_nu_tau"}) {
        if (const auto* particle = G4ParticleTable::GetParticleTable()->FindParticle(name)) {
            fParticlesToIgnore.insert(particle);
        }
    }
}

G4ClassificationOfNewTrack StackingAction::ClassifyNewTrack(const G4Track* track) {
    const bool isFullChain = fSimulationManager->GetRestMetadata()->isFullChainActivated();
    const G4ClassificationOfNewTrack decayClassification = isFullChain ? fWaiting : fKill;
    // Volume biasing: a secondary created after the crossing point of a biasing volume, replayed by the
    // next stage
    if (SimulationManager::GetOutputManager()->TakeBiasingKilledSecondary(track)) {
        return fKill;
    }
    if (track->GetParentID() <= 0) {
        // A primary whose line does not cross the world (PrimaryGeneratorAction) is not tracked
        if (SimulationManager::GetOutputManager()->IsPrimaryNotTracked(track)) return fKill;
        return fUrgent;
    }

    auto particle = track->GetParticleDefinition();
    if (fParticlesToIgnore.find(particle) != fParticlesToIgnore.end()) {
        // ignore this track
        return fKill;
    }

    if (isFullChain) {
        // the particle may be an excited state of an isotope we want to remove: the excitation energy of a
        // Geant4 ion name is at its end, inside "[]" (e.g. Pa234[73.920])
        const G4String& particleName = particle->GetParticleName();
        const std::string isotope = particleName.substr(0, particleName.find('['));
        if (fSimulationManager->GetRestMetadata()->IsIsotopeFullChainStop(isotope)) {
            return fKill;
        }
    }

    if (track->GetCreatorProcess()->GetProcessType() != G4ProcessType::fDecay) {
        return fUrgent;
    }

    if (particle->GetParticleType() == "nucleus" && !particle->GetPDGStable()) {
        // unstable nucleus
        if (particle->GetPDGLifeTime() > fMaxAllowedLifetime) {
            return decayClassification;
        }
    }

    return fUrgent;
}

void StackingAction::NewStage() {
    /*
     * Called after processing all Urgent tracks
     * Close event and start a new sub event if there are waiting tracks
     */

    const auto outputManager = SimulationManager::GetOutputManager();

    const int subEventID = outputManager->fEvent->GetSubID();
    outputManager->FinishAndSubmitEvent();
    outputManager->fEvent->SetSubID(subEventID + 1);
}

StackingAction::~StackingAction() = default;
