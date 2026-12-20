
#include "PhysicsList.h"

#include <TRestGeant4Metadata.h>
#include <TRestGeant4PhysicsLists.h>

#include <G4DecayPhysics.hh>
#include <G4EmExtraPhysics.hh>
#include <G4EmLivermorePhysics.hh>
#include <G4EmPenelopePhysics.hh>
#include <G4EmStandardPhysics_option3.hh>
#include <G4EmStandardPhysics_option4.hh>
#include <G4HadronElasticPhysicsHP.hh>
#include <G4HadronPhysicsQGSP_BIC_HP.hh>
#include <G4IonBinaryCascadePhysics.hh>
#include <G4LossTableManager.hh>
#include <G4NeutronTrackingCut.hh>
#include <G4ParticleHPManager.hh>
#include <G4ParticleTable.hh>
#include <G4ProcessManager.hh>
#include <G4RadioactiveDecay.hh>
#include <G4RadioactiveDecayPhysics.hh>
#include <G4StepLimiter.hh>
#include <G4SystemOfUnits.hh>
#include <G4Triton.hh>
#include <G4UImanager.hh>
#include <G4UnitsTable.hh>
#include <G4Version.hh>
#include <cstdlib>
#include <set>
#include <stdexcept>

#include "SimulationManager.h"
#include "TRestTools.h"

using namespace std;

namespace {
std::string GetParticleHPOptionValue(const TRestGeant4PhysicsLists* physicsLists, const std::string& option,
                                     const std::string& defaultValue = "NotDefined") {
    const vector<std::string> hpPhysicsLists = {"G4HadronPhysicsQGSP_BIC_HP", "G4HadronElasticPhysicsHP"};
    for (const auto& physicsListName : hpPhysicsLists) {
        const auto value = physicsLists->GetPhysicsListOptionValue(physicsListName, option, "NotDefined");
        if (value != "NotDefined") {
            return value;
        }
    }
    return defaultValue;
}

using ParticleHPBoolSetter = void (G4ParticleHPManager::*)(G4bool);

void ApplyParticleHPBooleanOption(const TRestGeant4PhysicsLists* physicsLists, const std::string& option,
                                  const string& geant4Option, ParticleHPBoolSetter setter) {
    const auto value = GetParticleHPOptionValue(physicsLists, option);
    if (value == "NotDefined") {
        return;
    }

    const G4bool boolValue = TRestTools::StringToBool(value);
    G4cout << "Setting ParticleHP option '" << geant4Option << "' to '" << (boolValue ? "true" : "false")
           << "'" << G4endl;
    auto* manager = G4ParticleHPManager::GetInstance();
    (manager->*setter)(boolValue);
}
}  // namespace

PhysicsList::PhysicsList(SimulationManager* simulationManager, TRestGeant4PhysicsLists* physicsLists)
    : G4VModularPhysicsList(), fSimulationManager(simulationManager) {
    // add new units for radioActive decays
    const G4double G4minute = 60 * second;
    const G4double G4hour = 60 * G4minute;
    const G4double G4day = 24 * G4hour;
    const G4double G4year = 365 * G4day;
    new G4UnitDefinition("minute", "min", "Time", G4minute);
    new G4UnitDefinition("hour", "h", "Time", G4hour);
    new G4UnitDefinition("day", "d", "Time", G4day);
    new G4UnitDefinition("year", "y", "Time", G4year);

    defaultCutValue = 0.1 * mm;

    fRestPhysicsLists = physicsLists;
    G4LossTableManager::Instance();
    // fix lower limit for cut
    G4ProductionCutsTable::GetProductionCutsTable()->SetEnergyRange(
        fRestPhysicsLists->GetMinimumEnergyProductionCuts() * keV,
        fRestPhysicsLists->GetMaximumEnergyProductionCuts() * keV);

    InitializePhysicsLists();
}

PhysicsList::~PhysicsList() {
    delete fEmPhysicsList;
    delete fDecPhysicsList;
    delete fRadDecPhysicsList;
    for (auto& hadronicPhysicsList : fHadronPhys) {
        delete hadronicPhysicsList;
    }
}

void PhysicsList::InitializePhysicsLists() {
    // Decay physics and all particles
    if (fRestPhysicsLists->FindPhysicsList("G4DecayPhysics") >= 0) {
        fDecPhysicsList = new G4DecayPhysics();
    } else if (fRestPhysicsLists->GetVerboseLevel() >= TRestLogManager::REST_Verbose_Level::REST_Debug) {
        G4cout << "restG4. PhysicsList. G4DecayPhysics is not enabled!!" << G4endl;
    }

    // RadioactiveDecay physicsList
    if (fRestPhysicsLists->FindPhysicsList("G4RadioactiveDecayPhysics") >= 0) {
        fRadDecPhysicsList = new G4RadioactiveDecayPhysics();
    } else if (fRestPhysicsLists->GetVerboseLevel() >= TRestLogManager::REST_Verbose_Level::REST_Debug) {
        G4cout << "restG4. PhysicsList. G4RadioactiveDecayPhysics is not enabled!!" << G4endl;
    }

    // Electromagnetic physicsList
    int emCounter = 0;
    auto emPhysicsListName = "G4EmLivermorePhysics";
    if (fRestPhysicsLists->FindPhysicsList(emPhysicsListName) >= 0) {
        if (fEmPhysicsList == nullptr) {
            fEmPhysicsList = new G4EmLivermorePhysics();
            fEmPhysicsListName = emPhysicsListName;
        }
        emCounter++;
    }

    emPhysicsListName = "G4EmPenelopePhysics";
    if (fRestPhysicsLists->FindPhysicsList(emPhysicsListName) >= 0) {
        if (fEmPhysicsList == nullptr) {
            fEmPhysicsList = new G4EmPenelopePhysics();
            fEmPhysicsListName = emPhysicsListName;
        }
        emCounter++;
    }

    emPhysicsListName = "G4EmStandardPhysics_option3";
    if (fRestPhysicsLists->FindPhysicsList(emPhysicsListName) >= 0) {
        if (fEmPhysicsList == nullptr) {
            fEmPhysicsList = new G4EmStandardPhysics_option3();
            fEmPhysicsListName = emPhysicsListName;
        }
        emCounter++;
    }

    emPhysicsListName = "G4EmStandardPhysics_option4";
    if (fRestPhysicsLists->FindPhysicsList(emPhysicsListName) >= 0) {
        if (fEmPhysicsList == nullptr) {
            fEmPhysicsList = new G4EmStandardPhysics_option4();
            fEmPhysicsListName = emPhysicsListName;
        }
        emCounter++;
    }

    if (fRestPhysicsLists->GetVerboseLevel() >= TRestLogManager::REST_Verbose_Level::REST_Silent &&
        emCounter == 0) {
        RESTWarning << "PhysicsList: No EM physics list has been enabled" << RESTendl;
    }

    if (emCounter > 1) {
        throw runtime_error("PhysicsList: More than 1 EM PhysicsList enabled.");
    }

    // Hadronic PhysicsList
    if (fRestPhysicsLists->FindPhysicsList("G4HadronPhysicsQGSP_BIC_HP") >= 0) {
        fHadronPhys.push_back(new G4HadronPhysicsQGSP_BIC_HP());
    }

    if (fRestPhysicsLists->FindPhysicsList("G4IonBinaryCascadePhysics") >= 0) {
        fHadronPhys.push_back(new G4IonBinaryCascadePhysics());
    }

    if (fRestPhysicsLists->FindPhysicsList("G4HadronElasticPhysicsHP") >= 0) {
        fHadronPhys.push_back(new G4HadronElasticPhysicsHP());
    }

    if (fRestPhysicsLists->FindPhysicsList("G4NeutronTrackingCut") >= 0) {
        fHadronPhys.push_back(new G4NeutronTrackingCut());
    }

    if (fRestPhysicsLists->FindPhysicsList("G4EmExtraPhysics") >= 0) {
        fHadronPhys.push_back(new G4EmExtraPhysics());
    }

    G4cout << "Number of hadronic physics lists added " << fHadronPhys.size() << G4endl;
}

void PhysicsList::ApplyParticleHPOptions() const {
    // ParticleHP options are global Geant4 settings. They must be applied before the hadronic
    // constructors build the neutron processes.
    ApplyParticleHPBooleanOption(fRestPhysicsLists, "usePhotoEvaporation", "UseOnlyPhotoEvaporation",
                                 &G4ParticleHPManager::SetUseOnlyPhotoEvaporation);
    ApplyParticleHPBooleanOption(fRestPhysicsLists, "skipMissingIsotopes", "SkipMissingIsotopes",
                                 &G4ParticleHPManager::SetSkipMissingIsotopes);
    ApplyParticleHPBooleanOption(fRestPhysicsLists, "neglectDopplerBroadening", "NeglectDoppler",
                                 &G4ParticleHPManager::SetNeglectDoppler);
    ApplyParticleHPBooleanOption(fRestPhysicsLists, "doNotAdjustFinalState", "DoNotAdjustFinalState",
                                 &G4ParticleHPManager::SetDoNotAdjustFinalState);
    ApplyParticleHPBooleanOption(fRestPhysicsLists, "produceFissionFragments", "ProduceFissionFragments",
                                 &G4ParticleHPManager::SetProduceFissionFragments);
    ApplyParticleHPBooleanOption(fRestPhysicsLists, "useNRESP71Model", "UseNRESP71Model",
                                 &G4ParticleHPManager::SetUseNRESP71Model);
#if G4VERSION_NUMBER >= 1100
    ApplyParticleHPBooleanOption(fRestPhysicsLists, "useWendtFissionModel", "UseWendtFissionModel",
                                 &G4ParticleHPManager::SetUseWendtFissionModel);
#else
    if (GetParticleHPOptionValue(fRestPhysicsLists, "useWendtFissionModel") != "NotDefined") {
        G4cout << "Ignoring ParticleHP option 'UseWendtFissionModel': "
               << "not available in this Geant4 version" << G4endl;
    }
#endif

    const std::string verbose = GetParticleHPOptionValue(fRestPhysicsLists, "verbose");
    if (verbose != "NotDefined") {
        G4cout << "Setting ParticleHP option 'VerboseLevel' to '" << verbose << "'" << G4endl;
        G4ParticleHPManager::GetInstance()->SetVerboseLevel(std::atoi(verbose.c_str()));
    }
}

void PhysicsList::ConstructParticle() {
    // pseudo-particles
    G4Geantino::GeantinoDefinition();

    // particles defined in PhysicsLists
    if (fDecPhysicsList) {
        fDecPhysicsList->ConstructParticle();
    }

    if (fEmPhysicsList) {
        fEmPhysicsList->ConstructParticle();
    }

    if (fRadDecPhysicsList) {
        fRadDecPhysicsList->ConstructParticle();
    }

    for (auto& hadronicPhysicsList : fHadronPhys) {
        hadronicPhysicsList->ConstructParticle();
    }
}

void PhysicsList::ConstructProcess() {
    AddTransportation();

    // Electromagnetic physics list
    if (fEmPhysicsList) {
        fEmPhysicsList->ConstructProcess();
        fEmConfig.AddModels();

        // Each option set once (pixe and auger true also switch fluo on in Geant4)
        G4UImanager* UI = G4UImanager::GetUIpointer();

        bool boolEmOptionPixe = TRestTools::StringToBool(
            fRestPhysicsLists->GetPhysicsListOptionValue(fEmPhysicsListName.c_str(), "pixe", "false"));
        string stringEmOptionPixe = (boolEmOptionPixe ? "true" : "false");
        G4cout << "Setting EM option '/process/em/pixe' to '" << stringEmOptionPixe << "' for physics list '"
               << fEmPhysicsListName << "'" << endl;
        UI->ApplyCommand(string("/process/em/pixe ") + stringEmOptionPixe);

        bool boolEmOptionFluo = TRestTools::StringToBool(
            fRestPhysicsLists->GetPhysicsListOptionValue(fEmPhysicsListName.c_str(), "fluo", "true"));
        string stringEmOptionFluo = (boolEmOptionFluo ? "true" : "false");
        G4cout << "Setting EM option '/process/em/fluo' to '" << stringEmOptionFluo << "' for physics list '"
               << fEmPhysicsListName << "'" << endl;
        UI->ApplyCommand(string("/process/em/fluo ") + stringEmOptionFluo);

        bool boolEmOptionAuger = TRestTools::StringToBool(
            fRestPhysicsLists->GetPhysicsListOptionValue(fEmPhysicsListName.c_str(), "auger", "true"));
        string stringEmOptionAuger = (boolEmOptionAuger ? "true" : "false");
        G4cout << "Setting EM option '/process/em/auger' to '" << stringEmOptionAuger
               << "' for physics list '" << fEmPhysicsListName << "'" << endl;
        UI->ApplyCommand(string("/process/em/auger ") + stringEmOptionAuger);
    }

    // Decay physics list
    if (fDecPhysicsList) {
        fDecPhysicsList->ConstructProcess();
    }

    // Radioactive decay
    if (fRadDecPhysicsList) {
        fRadDecPhysicsList->ConstructProcess();
    }

    ApplyParticleHPOptions();

    // Hadronic physics lists
    for (auto& hadronicPhysicsList : fHadronPhys) {
        hadronicPhysicsList->ConstructProcess();
    }

    // The radioactive decay processes registered (by G4RadioactiveDecayPhysics) for the generic ions and
    // the triton of this thread, configured before their physics tables are built. They are looked up, not
    // defined: a particle defined here, after the particle construction, has no process manager (a list
    // without ions, as for geantinos, would crash in G4PhysicsListHelper::CheckParticleList)
    std::vector<G4RadioactiveDecay*> radioactiveDecays;
    for (const char* name : {"GenericIon", "triton"}) {
        G4ParticleDefinition* particle = G4ParticleTable::GetParticleTable()->FindParticle(name);
        if (particle == nullptr) continue;
        auto* processManager = particle->GetProcessManager();
        if (processManager == nullptr) continue;
        const auto* processes = processManager->GetProcessList();
        for (std::size_t i = 0; i < processes->size(); i++) {
            if (auto* radioactiveDecay = dynamic_cast<G4RadioactiveDecay*>((*processes)[i])) {
                radioactiveDecays.push_back(radioactiveDecay);
            }
        }
    }

    // Very long decay time threshold: a nuclide living longer is stable, and a decay sampled later is
    // dropped. Geant4 sets 1 year since 11.2 (238U, 210Pb, 55Fe stable); 1e27 ns before, which dropped 21 %
    // of the 232Th decays. restG4 decays every nuclide unless G4RadioactiveDecay gives
    // thresholdForVeryLongDecayTime (the delayed decays are split in sub-events or killed by StackingAction
    // with subEventTimeDelay). Set on each process (Geant4 11.0 and later), it is compared while tracking.
    // The half-life threshold is not changed (the legacy 1 ns threshold was set on a process never attached)
    const double threshold = fRestPhysicsLists->GetVeryLongDecayTimeThreshold();
    const G4double veryLongDecayTime = threshold < 0 ? 1.0e60 * CLHEP::year : threshold * CLHEP::microsecond;
    for (auto* radioactiveDecay : radioactiveDecays) {
        radioactiveDecay->SetThresholdForVeryLongDecayTime(veryLongDecayTime);
    }

    if (fRestPhysicsLists->FindPhysicsList("G4RadioactiveDecay") >= 0) {
        // The options are applied to the radioactive decay processes of this thread
        if (radioactiveDecays.empty() &&
            fRestPhysicsLists->GetVerboseLevel() >= TRestLogManager::REST_Verbose_Level::REST_Silent) {
            RESTWarning << "PhysicsList 'G4RadioactiveDecay': no radioactive decay process registered "
                           "(G4RadioactiveDecayPhysics missing?), options 'ICM' and 'ARM' not applied"
                        << RESTendl;
        }

        // Setting Internal Conversion (ICM) option.
        const auto icm = fRestPhysicsLists->GetPhysicsListOptionValue("G4RadioactiveDecay", "ICM");
        if (icm == "true" || icm == "false") {
#if G4VERSION_NUMBER < 1120
            for (auto* radioactiveDecay : radioactiveDecays) radioactiveDecay->SetICM(icm == "true");
#else
            // Since Geant4 11.2 the radioactive decay always applies the internal conversion
            if (icm == "false") {
                RESTWarning << "PhysicsList 'G4RadioactiveDecay' option 'ICM' false ignored: Geant4 "
                            << G4VERSION_NUMBER << " always applies the internal conversion" << RESTendl;
            }
#endif
        } else if (fRestPhysicsLists->GetVerboseLevel() >= TRestLogManager::REST_Verbose_Level::REST_Silent) {
            RESTWarning << "PhysicsList 'G4RadioactiveDecay' option 'ICM' not defined" << RESTendl;
        }

        // Enabling electron re-arrangement (ARM) option.
        const auto arm = fRestPhysicsLists->GetPhysicsListOptionValue("G4RadioactiveDecay", "ARM");
        if (arm == "true" || arm == "false") {
            for (auto* radioactiveDecay : radioactiveDecays) radioactiveDecay->SetARM(arm == "true");
        } else if (fRestPhysicsLists->GetVerboseLevel() >= TRestLogManager::REST_Verbose_Level::REST_Silent) {
            RESTWarning << "PhysicsList 'G4RadioactiveDecay' option 'ARM' not defined" << RESTendl;
        }

#ifndef GEANT4_VERSION_LESS_11_0_0
        /*
         * If no TritiumDecay is set, do not produce tritium decay unless particle source is H3
         * If H3 is particle source, produce tritium decay unless TritiumDecay option is explicitly disabled
         * (since Geant4 11 G4RadioactiveDecayPhysics already gives the triton its radioactive decay, then
         * this only makes it unstable)
         */
        if (!(fRestPhysicsLists->GetPhysicsListOptionValue("G4RadioactiveDecay", "TritiumDecay") ==
              "false") &&
            (fRestPhysicsLists->GetPhysicsListOptionValue("G4RadioactiveDecay", "TritiumDecay", "false") ==
                 "true" ||
             (!fSimulationManager->GetRestMetadata()->GetGeant4PrimaryGeneratorInfo().fSources.empty() &&
              fSimulationManager->GetRestMetadata()
                      ->GetGeant4PrimaryGeneratorInfo()
                      .fSources.at(0)
                      .fParticleName == "H3"))) {
            // Tritium (H3) fix | https://geant4-forum.web.cern.ch/t/triton-decay-with-rdecay01-example/2616
            G4ParticleDefinition* tritium = G4Triton::Definition();
            tritium->SetPDGStable(false);

            // G4RadioactiveDecayPhysics already registers a radioactive decay for the triton (Geant4 11):
            // a second one would make it decay twice as often
            bool tritiumHasRadioactiveDecay = false;
            if (const auto* processes = tritium->GetProcessManager()->GetProcessList()) {
                for (std::size_t i = 0; i < processes->size(); i++) {
                    if (dynamic_cast<G4RadioactiveDecay*>((*processes)[i])) tritiumHasRadioactiveDecay = true;
                }
            }

            G4VProcess* decay = nullptr;
            G4ProcessManager* tritiumProcessManager = tritium->GetProcessManager();
            G4ProcessVector* tritiumProcessVector = tritiumProcessManager->GetAtRestProcessVector();
            for (unsigned int i = 0; i < tritiumProcessVector->size() && decay == nullptr; i++) {
                if ((*tritiumProcessVector)[i]->GetProcessName() == "Decay")
                    decay = (*tritiumProcessVector)[i];
            }
            if (decay) {
                tritiumProcessManager->RemoveProcess(decay);
            }

            if (!tritiumHasRadioactiveDecay) {
                tritium->GetProcessManager()->AddProcess(new G4RadioactiveDecay(), 1000, -1, 1000);
            }
        }
#endif
    }

    AddStepLimiters();
}

/// \brief Adds a G4StepLimiter to every charged particle (as G4StepLimiterPhysics), so that the `maxStep`
/// of the active volumes (G4UserLimits, DetectorConstruction) applies to all of them: electrons, muons,
/// hadrons, alphas and ions. The ions created during the run (radioactive decay products, recoils) share the
/// process manager of GenericIon, which gets the limiter once. Outside the volumes with `maxStep` the
/// limiter does nothing.
void PhysicsList::AddStepLimiters() {
    std::set<G4ProcessManager*> limited;
    auto particleIterator = GetParticleIterator();
    particleIterator->reset();
    while ((*particleIterator)()) {
        const G4ParticleDefinition* particle = particleIterator->value();
        if (particle->GetPDGCharge() == 0 || particle->IsShortLived()) continue;
        G4ProcessManager* processManager = particle->GetProcessManager();
        if (processManager == nullptr || !limited.insert(processManager).second) continue;
        processManager->AddDiscreteProcess(new G4StepLimiter());
    }
}

void PhysicsList::SetCuts() {
    SetCutsWithDefault();

    SetCutValue(fRestPhysicsLists->GetCutForGamma() * mm, "gamma");
    SetCutValue(fRestPhysicsLists->GetCutForElectron() * mm, "e-");
    SetCutValue(fRestPhysicsLists->GetCutForPositron() * mm, "e+");
    SetCutValue(fRestPhysicsLists->GetCutForMuon() * mm, "mu+");
    SetCutValue(fRestPhysicsLists->GetCutForMuon() * mm, "mu-");
    SetCutValue(fRestPhysicsLists->GetCutForNeutron() * mm, "neutron");
}
