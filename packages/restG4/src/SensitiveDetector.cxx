
#include "SensitiveDetector.h"

#include <TRestGeant4Metadata.h>

#include <G4Geantino.hh>
#include <G4PhysicalVolumeStore.hh>
#include <G4Step.hh>
#include <G4SystemOfUnits.hh>
#include <G4Track.hh>
#include <set>
#include <string>

#include "SimulationManager.h"

using namespace std;

SensitiveDetector::SensitiveDetector(SimulationManager* simulationManager, const G4String& name)
    : G4VSensitiveDetector(name), fSimulationManager(simulationManager) {
    // The Geant4 physical volume name identifies it (the names are unique, DetectorConstruction checks it),
    // as the sensitive volumes (the physical volumes matching them): also for nested volumes and assemblies
    const auto& sensitiveVolumes = fSimulationManager->GetRestMetadata()->GetSensitiveVolumes();
    const std::set<std::string> names(sensitiveVolumes.begin(), sensitiveVolumes.end());
    for (const auto* volume : *G4PhysicalVolumeStore::GetInstance()) {
        if (volume && names.count(volume->GetName()) > 0) fSensitivePhysicalVolumes.insert(volume);
    }
}

G4bool SensitiveDetector::ProcessHits(G4Step* step, G4TouchableHistory*) {
    // return value will always be ignored, its present for backwards compatibility (I guess)

    /* Sensitive detector are assigned to logical volumes, but several physical volumes
    can share the same logical volume. Now we get the physical volume where the pre-step
    is located and filter if it is one of the declared sensitive volumes by the user*/
    if (fSensitivePhysicalVolumes.count(step->GetPreStepPoint()->GetPhysicalVolume()) == 0) {
        return false;
    }

    const bool isGeantino = step->GetTrack()->GetParticleDefinition() == G4Geantino::Definition();

    if (isGeantino) {
        // Since geantinos don't deposit energy, the length traveled inside the volumes is stored as energy
        // (mm as keV)
        const auto length = step->GetStepLength() / CLHEP::mm;
        fSimulationManager->GetOutputManager()->AddSensitiveEnergy(length);
        return true;
    } else {
        auto energy = step->GetTotalEnergyDeposit() / keV;

        if (energy <= 0) {
            return true;
        }
        fSimulationManager->GetOutputManager()->AddSensitiveEnergy(energy);
        return true;
    }
}
