#include "TRestGeant4PhysicsLists.h"

#include <map>
#include <stdexcept>

const std::set<std::string> TRestGeant4PhysicsLists::fValidPhysicsLists = {"G4DecayPhysics",
                                                                           "G4RadioactiveDecayPhysics",
                                                                           "G4RadioactiveDecay",
                                                                           "G4RadioactiveDecayBase",
                                                                           "G4Radioactivation",
                                                                           "G4EmLivermorePhysics",
                                                                           "G4EmPenelopePhysics",
                                                                           "G4EmStandardPhysics_option3",
                                                                           "G4EmStandardPhysics_option4",
                                                                           "G4HadronElasticPhysicsHP",
                                                                           "G4IonBinaryCascadePhysics",
                                                                           "G4HadronPhysicsQGSP_BIC_HP",
                                                                           "G4NeutronTrackingCut",
                                                                           "G4EmExtraPhysics"};

namespace {
/// The options restG4 reads (restG4 PhysicsList), per physics list; the other lists take none
const std::map<std::string, std::set<std::string>>& KnownOptions() {
    static const std::set<std::string> em = {"pixe", "fluo", "auger"};
    static const std::set<std::string> particleHP = {
        "usePhotoEvaporation",     "skipMissingIsotopes", "neglectDopplerBroadening", "doNotAdjustFinalState",
        "produceFissionFragments", "useNRESP71Model",     "useWendtFissionModel",     "verbose"};
    static const std::map<std::string, std::set<std::string>> options = {
        {"G4EmLivermorePhysics", em},
        {"G4EmPenelopePhysics", em},
        {"G4EmStandardPhysics_option3", em},
        {"G4EmStandardPhysics_option4", em},
        {"G4RadioactiveDecay", {"ICM", "ARM", "TritiumDecay", "thresholdForVeryLongDecayTime"}},
        {"G4HadronPhysicsQGSP_BIC_HP", particleHP},
        {"G4HadronElasticPhysicsHP", particleHP}};
    return options;
}

/// The electromagnetic lists, only one can be used
const std::set<std::string> kEmPhysicsLists = {"G4EmLivermorePhysics", "G4EmPenelopePhysics",
                                               "G4EmStandardPhysics_option3", "G4EmStandardPhysics_option4"};

/// The names of a set joined by ", "
std::string Join(const std::set<std::string>& names) {
    std::string joined;
    for (const auto& name : names) joined += (joined.empty() ? "" : ", ") + name;
    return joined;
}
}  // namespace

// ---------------------------------------------------------------------------
// Self-registration
// ---------------------------------------------------------------------------
namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestGeant4PhysicsLists", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestGeant4PhysicsLists>(instanceName, params);
        });
    return true;
}();
}  // namespace

static const bool TRestPhysicsListOption_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestPhysicsListOption>("name", &TRestPhysicsListOption::name);
    reg.RegisterField<TRestPhysicsListOption>("value", &TRestPhysicsListOption::value);
    return true;
}();

static const bool TRestPhysicsListItem_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestPhysicsListItem>("name", &TRestPhysicsListItem::name);
    reg.RegisterField<TRestPhysicsListItem>("option", &TRestPhysicsListItem::option);
    return true;
}();

static const bool TRestGeant4PhysicsLists_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();

    reg.RegisterField<TRestGeant4PhysicsLists>("cutForElectron", &TRestGeant4PhysicsLists::fCutForElectron);
    reg.RegisterField<TRestGeant4PhysicsLists>("cutForGamma", &TRestGeant4PhysicsLists::fCutForGamma);
    reg.RegisterField<TRestGeant4PhysicsLists>("cutForPositron", &TRestGeant4PhysicsLists::fCutForPositron);
    reg.RegisterField<TRestGeant4PhysicsLists>("cutForMuon", &TRestGeant4PhysicsLists::fCutForMuon);
    reg.RegisterField<TRestGeant4PhysicsLists>("cutForNeutron", &TRestGeant4PhysicsLists::fCutForNeutron);
    reg.RegisterField<TRestGeant4PhysicsLists>("minEnergyRangeProductionCuts",
                                               &TRestGeant4PhysicsLists::fMinEnergyRangeProductionCuts);
    reg.RegisterField<TRestGeant4PhysicsLists>("maxEnergyRangeProductionCuts",
                                               &TRestGeant4PhysicsLists::fMaxEnergyRangeProductionCuts);

    reg.RegisterField<TRestGeant4PhysicsLists>("physicsList", &TRestGeant4PhysicsLists::fPhysicsLists);
    return true;
}();

TRestGeant4PhysicsLists::TRestGeant4PhysicsLists() : TRestMetadata() { fName = "TRestGeant4PhysicsLists"; }
TRestGeant4PhysicsLists::TRestGeant4PhysicsLists(const std::string& configFilename, const std::string& name)
    : TRestMetadata(configFilename, name) {
    LoadConfig();
}
TRestGeant4PhysicsLists::TRestGeant4PhysicsLists(const std::string& instanceName, const YAML::Node& node)
    : TRestMetadata(instanceName, node) {
    LoadConfig();
}

void TRestGeant4PhysicsLists::UpgradeConfig(YAML::Node& node, int version) const {
    TRestMetadata::UpgradeConfig(node, version);
    if (version < 2) {
        RemoveKey(node, "ionLimitStepList",
                  "maxStep of an active volume limits the steps of every charged particle (since 3.3.0)");
    }
}

/// \brief Reads the cuts and the physics lists, and checks the lists: names of fValidPhysicsLists, each list
/// once, at most one electromagnetic list, and only the options restG4 reads for each list, each once
/// (std::runtime_error otherwise: restG4 would ignore a typo).
void TRestGeant4PhysicsLists::LoadConfig() {
    UpdateParamsFromYAML<TRestGeant4PhysicsLists>(fNode);
    const std::string context = "TRestGeant4PhysicsLists '" + GetName() + "': ";
    std::set<std::string> lists, emLists;
    for (const auto& physicsList : fPhysicsLists) {
        // A name outside fValidPhysicsLists would be ignored by restG4 (a typo, or a list not supported)
        if (!PhysicsListExists(physicsList.name)) {
            throw std::runtime_error(
                context + "physics list '" + physicsList.name +
                "' of 'physicsList' is not valid. Valid ones: " + Join(fValidPhysicsLists));
        }
        if (!lists.insert(physicsList.name).second) {
            throw std::runtime_error(context + "physics list '" + physicsList.name + "' given twice");
        }
        if (kEmPhysicsLists.count(physicsList.name)) emLists.insert(physicsList.name);

        const auto known = KnownOptions().find(physicsList.name);
        std::set<std::string> options;
        for (const auto& option : physicsList.option) {
            if (known == KnownOptions().end() || !known->second.count(option.name)) {
                throw std::runtime_error(
                    context + "option '" + option.name + "' of the physics list '" + physicsList.name +
                    "' is not read by restG4. Valid ones: " +
                    (known == KnownOptions().end() ? std::string("none") : Join(known->second)));
            }
            if (!options.insert(option.name).second) {
                throw std::runtime_error(context + "option '" + option.name + "' of the physics list '" +
                                         physicsList.name + "' given twice");
            }
        }
    }
    if (emLists.size() > 1) {
        throw std::runtime_error(context + "more than one electromagnetic physics list (" + Join(emLists) +
                                 ")");
    }
    GetVeryLongDecayTimeThreshold();  // Throws if it is not a time
    UpdateYAMLFromParams<TRestGeant4PhysicsLists>(fNode);
}

double TRestGeant4PhysicsLists::GetVeryLongDecayTimeThreshold() const {
    const std::string value =
        GetPhysicsListOptionValue("G4RadioactiveDecay", "thresholdForVeryLongDecayTime", "");
    if (value.empty()) return -1;
    const std::string error = "TRestGeant4PhysicsLists '" + GetName() +
                              "': option 'thresholdForVeryLongDecayTime' of G4RadioactiveDecay ";
    try {
        REST_Units::CheckDimension(value, REST_Units::ToQuantity(REST_Units::Time));
    } catch (const std::invalid_argument& exception) {
        throw std::runtime_error(error + exception.what());
    }
    const auto time = REST_Units::ParseValueWithUnits(value);
    if (!time || *time < 0) throw std::runtime_error(error + "is not a time: '" + value + "'");
    return *time;
}

int TRestGeant4PhysicsLists::FindPhysicsList(const std::string& physicsListName) const {
    if (!PhysicsListExists(physicsListName)) return -1;
    for (size_t n = 0; n < fPhysicsLists.size(); n++) {
        if (fPhysicsLists[n].name == physicsListName) {
            return static_cast<int>(n);
        }
    }
    return -1;
}

std::string TRestGeant4PhysicsLists::GetPhysicsListOptionValue(const std::string& physicsListName,
                                                               const std::string& option,
                                                               const std::string& defaultValue) const {
    const int index = FindPhysicsList(physicsListName);
    if (index == -1) return defaultValue;

    for (const auto& opt : fPhysicsLists[index].option) {
        if (opt.name == option) {
            return opt.value;
        }
    }
    return defaultValue;
}

bool TRestGeant4PhysicsLists::PhysicsListExists(const std::string& physicsListName) const {
    return fValidPhysicsLists.count(physicsListName) > 0;
}
