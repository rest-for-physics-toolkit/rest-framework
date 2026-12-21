

#include "TrackingAction.h"

#include <G4EventManager.hh>
#include <G4SteppingManager.hh>
#include <G4TrackingManager.hh>

#include "SimulationManager.h"

using namespace std;

TrackingAction::TrackingAction(SimulationManager* simulationManager)
    : G4UserTrackingAction(), fSimulationManager(simulationManager) {}

TrackingAction::~TrackingAction() {}

void TrackingAction::PreUserTrackingAction(const G4Track* track) {
    // The initial step of the track (its point "Init"), then the track: G4TrackingManager::ProcessOneTrack
    // calls G4SteppingManager::SetInitialStep, which initialises the step of the stepping manager with the
    // track, just before this action
    auto* outputManager = fSimulationManager->GetOutputManager();
    outputManager->RecordStep(
        G4EventManager::GetEventManager()->GetTrackingManager()->GetSteppingManager()->GetStep());
    outputManager->RecordTrack(track);
}

void TrackingAction::PostUserTrackingAction(const G4Track* track) {
    fSimulationManager->GetOutputManager()->UpdateTrack(track);
}
