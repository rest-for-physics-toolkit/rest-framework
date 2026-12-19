#include "TRestGeant4Manager.h"

#include <stdexcept>

#include "TRestGeant4CRY.h"
#include "TRestGeant4Metadata.h"
#include "TRestGeant4PhysicsLists.h"
#include "TRestLogManager.h"
#include "TRestRun.h"
#include "TRestTools.h"

using namespace TRestTools;

// ---------------------------------------------------------------------------
// Self-registration
// ---------------------------------------------------------------------------
namespace {
const bool kRegistered = []() {
    // The run, the Geant4 metadata and the physics lists
    TRestMetadataFieldRegistry::Instance().RegisterChildMetadata<TRestGeant4Manager>();
    MetadataClassRegistry::Instance().Register(
        "TRestGeant4Manager", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestGeant4Manager>(instanceName, params);
        });
    return true;
}();

/// \brief Takes `meta` into `owner` if it is a T. Throws if `owner` already holds one: two sections of
/// the class in the manager (the second one would replace the first silently)
template <class T>
void Keep(std::unique_ptr<TRestMetadata>& meta, std::unique_ptr<T>& owner, const std::string& section) {
    auto* object = dynamic_cast<T*>(meta.get());
    if (!object) return;
    if (owner) {
        throw std::runtime_error("TRestGeant4Manager: the section " + section + " is a second " +
                                 object->GetClassName() + " (one per manager)");
    }
    meta.release();
    owner.reset(object);
}
}  // namespace

/// \brief Builds Geant4 manager metadata from an in-memory YAML node.
TRestGeant4Manager::TRestGeant4Manager(const std::string& instanceName, const YAML::Node& node)
    : TRestMetadata(instanceName, node) {
    LoadConfig();
}

/// \brief Builds Geant4 manager metadata from a file section.
TRestGeant4Manager::TRestGeant4Manager(const std::string& fileName, const std::string& sectionName)
    : TRestMetadata(fileName, sectionName) {
    LoadConfig();
}

TRestGeant4Manager::~TRestGeant4Manager() = default;

/// \brief Resolves and stores nested metadata blocks declared under the manager node.
void TRestGeant4Manager::LoadConfig() {
    fRunInfo = nullptr;
    fRun.reset();
    fG4Metadata.reset();
    fG4PhysicsLists.reset();
    fCRY.reset();

    for (const auto& element : fNode) {
        const auto key = element.first.as<std::string>();
        auto value = element.second;

        if (!value || value.IsScalar() || !value.IsMap()) continue;

        auto meta = MetadataClassRegistry::Instance().Create(key, value);
        if (!meta) continue;

        Keep(meta, fRun, key);
        Keep(meta, fG4PhysicsLists, key);
        Keep(meta, fG4Metadata, key);
        Keep(meta, fCRY, key);
    }
    fRunInfo = fRun.get();

    // The cry generator takes the options of CRY of their own section, as a process its readout. With
    // another generator the section is not used (nor stored): the same configuration for several generators
    const bool cryGenerator = fG4Metadata && fG4Metadata->GetGeant4PrimaryGeneratorInfo().IsCRY();
    if (cryGenerator && !fCRY) {
        throw std::runtime_error(
            "TRestGeant4Manager: the generator type cry needs a section of class TRestGeant4CRY (the options "
            "of CRY) in the TRestGeant4Manager");
    }
    if (cryGenerator) {
        fG4Metadata->GetGeant4PrimaryGeneratorInfo().SetCRY(*fCRY);
    } else {
        fCRY.reset();
    }
}

/// \brief Persists configured Geant4 metadata blocks into the associated run metadata.
void TRestGeant4Manager::SaveMetadata() {
    if (fRunInfo == nullptr) {
        throw std::runtime_error("TRestGeant4Manager::Run - no TRestRun configured under manager section.");
    }

    // The run section itself (start and end time stamps, run number...): TRestRun::AddMetadata writes the
    // metadata in the output file of the run, and the run is not written by TRestRun::CloseFiles
    fRunInfo->AddMetadata(fRunInfo);
    if (fG4PhysicsLists) fRunInfo->AddMetadata(fG4PhysicsLists.get());
    if (fCRY) fRunInfo->AddMetadata(fCRY.get());
    if (fG4Metadata) {
        fG4Metadata->SyncMetadataMapsFromRuntime();
        fRunInfo->AddMetadata(fG4Metadata.get());
    }
}

/// \brief Prints manager-level metadata and its effective YAML configuration.
void TRestGeant4Manager::PrintMetadata() const {
    RESTMetadata << "=== TRestGeant4Manager ===" << RESTendl;
    if (fRunInfo) fRunInfo->PrintMetadata();
    if (fG4Metadata) fG4Metadata->PrintMetadata();
    if (fG4PhysicsLists) fG4PhysicsLists->PrintMetadata();
    if (fCRY) fCRY->PrintMetadata();
}
