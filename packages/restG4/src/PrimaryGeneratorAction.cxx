#include "PrimaryGeneratorAction.h"

#include <TRestGeant4BiasingVolume.h>
#include <TRestGeant4Metadata.h>
#include <TRestGeant4PrimaryGeneratorInfo.h>

#include <G4Event.hh>
#include <G4IonTable.hh>
#include <G4LogicalVolume.hh>
#include <G4Navigator.hh>
#include <G4ParticleDefinition.hh>
#include <G4ParticleTable.hh>
#include <G4PhysicalConstants.hh>
#include <G4RunManager.hh>
#include <G4SystemOfUnits.hh>
#include <G4TransportationManager.hh>
#include <G4VPhysicalVolume.hh>
#include <G4VSolid.hh>
#include <chrono>
#include <cmath>
#include <sstream>
#include <stdexcept>
#include <string>

#include "DetectorConstruction.h"
#include "SimulationManager.h"

using namespace std;

namespace {

/// The positions in GDML volumes, from the Geant4 solid of the generator volume
class Geant4PrimaryGenerator : public TRestGeant4PrimaryGenerator {
    /// Points of the bounding box tried for a position in the generator volume
    static constexpr int kMaxAttempts = 10000000;

   public:
    using TRestGeant4PrimaryGenerator::TRestGeant4PrimaryGenerator;

   protected:
    ROOT::Math::XYZVector SampleGdmlPosition() override {
        const auto* detector = static_cast<const DetectorConstruction*>(
            G4RunManager::GetRunManager()->GetUserDetectorConstruction());
        G4ThreeVector position;
        if (GetInfo().IsGdmlSurface()) {
            // Uniform for the CSG solids and the Boolean ones (G4BooleanSolid chooses a constituent by its
            // area and keeps the points on the surface of the result); G4MultiUnion chooses its constituents
            // with the same probability, uniform only if they have the same area
            position = detector->GetGeneratorSolid()->GetPointOnSurface();
        } else {
            // Points of the bounding box inside the solid and outside its daughters, at most kMaxAttempts
            // (as spatialDensityFunction): an error if the daughters fill the volume
            auto& random = GetRandom();
            bool found = false;
            for (int attempt = 0; attempt < kMaxAttempts && !found; attempt++) {
                position = {random.Uniform(detector->GetBoundBoxXMin(), detector->GetBoundBoxXMax()),
                            random.Uniform(detector->GetBoundBoxYMin(), detector->GetBoundBoxYMax()),
                            random.Uniform(detector->GetBoundBoxZMin(), detector->GetBoundBoxZMax())};
                found = detector->GetGeneratorSolid()->Inside(position) == kInside &&
                        !detector->IsPointInsideAnyDaughterVolume(detector->GetGeneratorLogicalVolume(),
                                                                  position);
            }
            if (!found) {
                throw runtime_error("no position inside the generator volume " +
                                    detector->GetGeneratorLogicalVolume()->GetName() +
                                    " and outside its daughters in " + to_string(kMaxAttempts) +
                                    " points of its bounding box (do the daughters fill it?)");
            }
        }
        // The solid has no placement, rotate and translate it as its physical volume
        position = detector->GetGeneratorRotation() * position + detector->GetGeneratorTranslation();
        return {position.x(), position.y(), position.z()};
    }
};

/// The solid of the world volume (placed at the origin, not rotated)
const G4VSolid* GetWorldSolid() {
    return G4TransportationManager::GetTransportationManager()
        ->GetNavigatorForTracking()
        ->GetWorldVolume()
        ->GetLogicalVolume()
        ->GetSolid();
}

/// The speed of a particle of a kinetic energy (c for a massless one)
G4double GetSpeed(const G4ParticleDefinition* definition, G4double kineticEnergy) {
    const G4double mass = definition->GetPDGMass();
    if (mass <= 0) return c_light;
    const G4double gamma = 1 + kineticEnergy / mass;
    return c_light * std::sqrt(1 - 1 / (gamma * gamma));
}

}  // namespace

PrimaryGeneratorAction::PrimaryGeneratorAction(SimulationManager* simulationManager)
    : G4VUserPrimaryGeneratorAction(), fSimulationManager(simulationManager) {}

PrimaryGeneratorAction::~PrimaryGeneratorAction() = default;

G4ParticleDefinition* PrimaryGeneratorAction::FindGeant4Particle(const string& name, double excitation) {
    G4ParticleDefinition* definition = nullptr;
    if (excitation == 0) definition = G4ParticleTable::GetParticleTable()->FindParticle(name);
    if (!definition) {
        // An ion by its name, e.g. Pb210
        auto* ionTable = G4IonTable::GetIonTable();
        for (int Z = 1; Z <= 110 && !definition; Z++) {
            for (int A = 2 * Z - 1; A <= 3 * Z && !definition; A++) {
                if (name == ionTable->GetIonName(Z, A)) definition = ionTable->GetIon(Z, A, excitation * keV);
            }
        }
    }
    return definition;
}

G4ParticleDefinition* PrimaryGeneratorAction::FindParticle(const TRestGeant4ParticleState& particle) {
    const string name = particle.GetParticleName();
    const double excitation = particle.GetExcitationLevel();
    const auto key = make_pair(name, excitation);
    const auto cached = fParticles.find(key);
    if (cached != fParticles.end()) return cached->second;

    G4ParticleDefinition* definition = FindGeant4Particle(name, excitation);
    if (!definition) {
        ostringstream message;
        message << "Primary particle '" << name << "' not found";
        G4Exception("PrimaryGeneratorAction::FindParticle", "REST_G4_PARTICLE_SOURCE", FatalException,
                    message.str().c_str());
    }
    fParticles[key] = definition;
    return definition;
}

void PrimaryGeneratorAction::GeneratePrimaries(G4Event* event) {
    const auto start = chrono::high_resolution_clock::now();
    auto outputManager = SimulationManager::GetOutputManager();
    outputManager->SetEventTimeStart(start);

    const auto* metadata = fSimulationManager->GetRestMetadata();

    // Volume biasing, after the first stage: the event replays a particle stored by the previous stage
    if (fSimulationManager->GetBiasingStage() > 0) {
        const auto& particle = fSimulationManager->GetBiasingReplayParticle(event->GetEventID());
        fParticleGun.SetParticleDefinition(const_cast<G4ParticleDefinition*>(particle.definition));
        fParticleGun.SetParticleCharge(particle.charge);  // after the definition, which sets its charge
        fParticleGun.SetParticleEnergy(particle.energy);
        fParticleGun.SetParticleMomentumDirection(particle.direction);
        fParticleGun.SetParticlePolarization(particle.polarization);
        fParticleGun.SetParticlePosition(particle.position);
        fParticleGun.SetParticleTime(particle.time);
        fParticleGun.GeneratePrimaryVertex(event);

        const chrono::duration<double> elapsed = chrono::high_resolution_clock::now() - start;
        outputManager->SetEventTimeWallPrimaryGeneration(elapsed.count());
        outputManager->SetGeneratedPrimaryPosition(particle.position);
        outputManager->UpdatePrimaryData(event);
        fSimulationManager->SetLastEventGenerated();
        return;
    }

    if (!fGenerator) {
        const auto seed = static_cast<unsigned int>(metadata->GetSeed());
        fGenerator = make_unique<Geant4PrimaryGenerator>(metadata->GetGeant4PrimaryGeneratorInfo(), seed);
    }

    vector<TRestGeant4ParticleState> particles;
    try {
        // The primaries of an event from the seed and its ID, whatever the thread
        fGenerator->SeedEvent(event->GetEventID());
        particles = fGenerator->Generate();
    } catch (const exception& error) {
        G4Exception("PrimaryGeneratorAction::GeneratePrimaries", "REST_G4_GENERATOR", FatalException,
                    error.what());
    }

    // cry generator: its maxExposureTime was reached
    if (particles.empty() && metadata->GetGeant4PrimaryGeneratorInfo().IsCRY()) {
        if (!fSimulationManager->GetAbortFlag()) {
            G4cout << "Stopping Run! The maxExposureTime of CRY was reached" << G4endl;
            fSimulationManager->SetGeneratorExhausted();
            fSimulationManager->StopSimulation();
        }
        event->SetEventAborted();
        return;
    }

    // Volume biasing: a primary inside the outermost volume is never stopped by it (a warning at the end)
    const auto* outermostVolume = fSimulationManager->GetStoppingBiasingVolume();
    const G4VSolid* worldSolid = GetWorldSolid();
    outputManager->ClearPrimariesNotTracked();

    for (const auto& particle : particles) {
        if (outermostVolume != nullptr) {
            const auto& origin = particle.GetOrigin();
            if (outermostVolume->isInside(origin.X(), origin.Y(), origin.Z())) {
                fSimulationManager->CountBiasingPrimaryInside();
            }
        }
        auto* definition = FindParticle(particle);
        fParticleGun.SetParticleDefinition(definition);
        if (definition->GetParticleType() == "nucleus") {
            fParticleGun.SetParticleCharge(particle.GetParticleCharge() * eplus);
        }
        fParticleGun.SetParticleEnergy(particle.GetEnergy() * keV);
        const auto& direction = particle.GetDirection();
        const G4ThreeVector momentumDirection(direction.X(), direction.Y(), direction.Z());
        fParticleGun.SetParticleMomentumDirection(momentumDirection);
        const auto& origin = particle.GetOrigin();
        G4ThreeVector position = G4ThreeVector(origin.X(), origin.Y(), origin.Z()) * mm;
        G4double time = particle.GetTime() * microsecond;
        // A primary outside the world (the cosmic generator, on the sphere around the world, or a generator
        // larger than the world) starts where its line enters the world, later by its time of flight; one
        // whose line does not cross the world is not tracked (StackingAction). Geant4 aborts the run for a
        // primary vertex outside the world (11.5; 11.0 did not detect it)
        bool tracked = true;
        if (worldSolid->Inside(position) == kOutside) {
            const G4double distance = worldSolid->DistanceToIn(position, momentumDirection);
            const G4double speed = GetSpeed(definition, particle.GetEnergy() * keV);
            if (distance == kInfinity || speed <= 0) {
                tracked = false;
            } else {
                position += distance * momentumDirection;
                time += distance / speed;
            }
        }
        fParticleGun.SetParticlePosition(position);
        fParticleGun.SetParticleTime(time);
        fParticleGun.GeneratePrimaryVertex(event);
        if (!tracked) {
            outputManager->SetPrimaryNotTracked(
                event->GetPrimaryVertex(event->GetNumberOfPrimaryVertex() - 1)->GetPrimary());
        }
    }

    const chrono::duration<double> elapsed = chrono::high_resolution_clock::now() - start;
    outputManager->SetEventTimeWallPrimaryGeneration(elapsed.count());
    // The origin generated, also for a primary moved to the world
    G4ThreeVector primaryPosition;
    if (!particles.empty()) {
        const auto& origin = particles.front().GetOrigin();
        primaryPosition = G4ThreeVector(origin.X(), origin.Y(), origin.Z()) * mm;
    }
    outputManager->SetGeneratedPrimaryPosition(primaryPosition);
    outputManager->UpdatePrimaryData(event);
    fSimulationManager->SetLastEventGenerated();
}
