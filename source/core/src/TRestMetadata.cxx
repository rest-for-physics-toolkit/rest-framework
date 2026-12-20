/// \class TRestMetadata
/// Abstract base class for metadata and configuration objects.
///
/// Instances are configured from YAML nodes or files and define a common
/// lifecycle interface (`LoadConfig`, `Initialize`, `PrintMetadata`).
///
/// Every derived class registers its configurable members once (usually in a static initializer of its
/// .cxx) with TRestMetadataFieldRegistry::RegisterField, and itself in MetadataClassRegistry so it can
/// be created from the `class` key of a YAML section:
///
/// \code
/// static bool registered = [] {
///     auto& reg = TRestMetadataFieldRegistry::Instance();
///     reg.RegisterField<TRestCut>("conditions", &TRestCut::fConditions);
///     MetadataClassRegistry::Instance().Register("TRestCut", ...creator...);
///     return true;
/// }();
/// \endcode
///
/// Only registered keys may appear in the configuration: besides them, every section accepts `class`,
/// `name`, `verbose` (`silent`, `error`, `warning`, `info`, `debug`) and `configVersion`, and any other
/// key throws (CheckConfig). The configuration (with the values actually used) is stored in the output ROOT
/// file as a YAML string in the `RESTMetadataStore` directory (WriteMetadata), and read back with
/// ReadMetadata / TRestMetadataStore.
///
/// ### Configuration versions
///
/// The keys of a class have a version, GetConfigVersion (1 by default), written as `configVersion` with
/// the metadata; a configuration without it is of version 1. When a key is renamed or removed, the class
/// increases its version and upgrades the older configurations in UpgradeConfig, so the YAML files and
/// the ROOT files written before are still read, with a warning per old key:
///
/// \code
/// int GetConfigVersion() const override { return 2; }
/// void UpgradeConfig(YAML::Node& node, int version) const override {
///     TRestEventProcess::UpgradeConfig(node, version);
///     if (version < 2) RenameKey(node, "channelIds", "deadChannels");
/// }
/// \endcode
///
/// UpdateParamsFromYAML upgrades the node before reading the fields, so CheckConfig sees the new keys.
/// The rules:
/// - an upgrade acts only on the old keys present (it can be repeated without effect: a derived class
///   calling the LoadConfig of its base upgrades once);
/// - a key whose meaning or units change gets a new name (RenameKey would read the old value with the new
///   meaning otherwise), and a removed key is not reused;
/// - the changes of a base class are not versioned: the UpgradeConfig of a class calls the one of its base
///   first, which applies them at any version;
/// - classes reading the same node (GetSharedNodeKeys) share its version: they increase it together;
/// - a configuration newer than the class (written by a newer rest-framework) gives a warning: its new keys
///   are an error in a configuration (CheckConfig) and ignored in a file.
/// A node whose `class` is another class (TRestRunInfo reads the fields of a TRestRun) is not upgraded.

#include "TRestMetadata.h"

#include <TObjString.h>

#include <stdexcept>

#include "TRestTools.h"
#include "TRestYAMLUtils.h"

using namespace TRestTools;

TRestMetadata::TRestMetadata(const std::string& instanceName, const YAML::Node& node)
    : fName(instanceName), fNode(node) {
    if (fNode) {
        fName = TRestYAMLUtils::ReadParamOrDefault<std::string>(fNode, "name", fName);
    }
    ReadVerbose();
}

TRestMetadata::TRestMetadata(const std::string& fileName, const std::string& sectionName)
    : fConfigFileName(fileName), fSectionName(sectionName) {
    YAML::Node raw = TRestYAMLUtils::LoadConfigFile(fileName);
    // Its own parameters, without replacing those of the main configuration
    YAML::Node cfg = TRestYAMLUtils::ResolveRefs(raw, {}, false);
    fNode = cfg[sectionName];
    // A missing section would give a metadata with no configuration and no name
    if (!fNode) {
        throw std::runtime_error("TRestMetadata: section '" + sectionName + "' not found in " + fileName);
    }
    fName = TRestYAMLUtils::ReadParamOrDefault<std::string>(fNode, "name", sectionName);
    ReadVerbose();
}

std::unique_ptr<TRestMetadata> TRestMetadata::CreateChildMetadata(const std::string& instanceName,
                                                                  YAML::Node node) const {
    if (node.IsMap() && !node["verbose"]) {
        node["verbose"] = TRestLogManager::GetStringFromVerbose(fVerboseLevel);
    }
    return MetadataClassRegistry::Instance().Create(instanceName, node);
}

void TRestMetadata::ReadVerbose() {
    if (!fNode || !fNode.IsMap()) return;
    if (fNode["verbose"]) {
        try {
            fVerboseLevel = TRestLogManager::GetVerboseLevelFromString(fNode["verbose"].as<std::string>());
        } catch (const std::exception& error) {
            throw std::runtime_error(GetClassName() + " '" + fName + "': " + error.what());
        }
    }
    TRestYAMLUtils::SetParam(fNode, "verbose", TRestLogManager::GetStringFromVerbose(fVerboseLevel));
}

void TRestMetadata::UpgradeConfigNode(YAML::Node node) {
    if (!node || !node.IsMap()) return;
    if (node["class"] && node["class"].IsScalar() && node["class"].Scalar() != GetClassName()) return;
    const int current = GetConfigVersion();
    int version = 1;
    if (node["configVersion"]) {
        try {
            version = node["configVersion"].as<int>();
        } catch (const YAML::Exception&) {
            version = 0;
        }
        if (version < 1) {
            throw std::runtime_error(GetClassName() + " '" + fName +
                                     "': configVersion must be a positive integer, not '" +
                                     YAML::Dump(node["configVersion"]) + "'");
        }
    }
    UpgradeConfig(node, version);
    if (version > current) {
        if (!fNewerConfigWarned) {
            RESTWarning << GetClassName() << " '" << fName << "': configuration version " << version
                        << ", newer than the version " << current << " of this rest-framework: keys added "
                        << "since are unknown (an error in a configuration, ignored in a file)" << RESTendl;
        }
        fNewerConfigWarned = true;
        return;
    }
    node["configVersion"] = current;
}

void TRestMetadata::RenameKey(YAML::Node& node, const std::string& oldKey, const std::string& newKey) const {
    if (!node.IsMap() || !node[oldKey]) return;
    if (node[newKey]) {
        throw std::runtime_error(GetClassName() + " '" + fName + "': '" + oldKey + "' and '" + newKey +
                                 "' given, '" + oldKey + "' is the old name of '" + newKey + "'");
    }
    const YAML::Node value = node[oldKey];
    node.remove(oldKey);
    node[newKey] = value;
    RESTWarning << GetClassName() << " '" << fName << "': '" << oldKey << "' is now '" << newKey
                << "' (configuration version " << GetConfigVersion() << ")" << RESTendl;
}

void TRestMetadata::RemoveKey(YAML::Node& node, const std::string& key, const std::string& reason) const {
    if (!node.IsMap() || !node[key]) return;
    node.remove(key);
    RESTWarning << GetClassName() << " '" << fName << "': '" << key << "' removed, ignored: " << reason
                << " (configuration version " << GetConfigVersion() << ")" << RESTendl;
}

void TRestMetadata::WriteMetadata(TFile* file) {
    TRestMetadataFieldRegistry::Instance().ApplyFieldsToYAML(this, fNode);
    // Its version, unless the node is newer (read from a file of a newer rest-framework)
    if (fNode && fNode.IsMap()) {
        int version = 0;
        try {
            if (fNode["configVersion"]) version = fNode["configVersion"].as<int>();
        } catch (const YAML::Exception&) {
        }
        if (version < GetConfigVersion()) fNode["configVersion"] = GetConfigVersion();
    }

    TRestMetadata::WriteMetadata(file, fName, fNode);
}

void TRestMetadata::WriteMetadata(TFile* file, const std::string& instanceName, const YAML::Node& configNode,
                                  const std::string& subdirectory) {
    if (!file || file->IsZombie()) {
        throw std::runtime_error("TRestMetadata::WriteMetadata: the ROOT file is not valid (null or zombie)");
    }
    if (!file->IsWritable()) {
        throw std::runtime_error("TRestMetadata::WriteMetadata: the ROOT file is read-only");
    }
    if (!configNode || configNode.IsNull()) return;

    file->cd();

    TDirectory* metadataDir = file->GetDirectory("RESTMetadataStore");
    if (!metadataDir) {
        metadataDir = file->mkdir("RESTMetadataStore");
        if (!metadataDir) {
            throw std::runtime_error("TRestMetadata::WriteMetadata: cannot create RESTMetadataStore");
        }
    }
    if (!subdirectory.empty()) {
        TDirectory* directory = metadataDir->GetDirectory(subdirectory.c_str());
        if (!directory) directory = metadataDir->mkdir(subdirectory.c_str(), "", true);
        if (!directory) {
            throw std::runtime_error("TRestMetadata::WriteMetadata: cannot create RESTMetadataStore/" +
                                     subdirectory);
        }
        metadataDir = directory;
    }

    metadataDir->cd();

    std::string yamlDump = YAML::Dump(TRestYAMLUtils::Detach(configNode));

    auto* rootYamlString = new TObjString(yamlDump.c_str());

    rootYamlString->Write(instanceName.c_str(), TObject::kOverwrite);

    delete rootYamlString;

    file->cd();
}

YAML::Node TRestMetadata::ReadMetadata(TFile* file, const std::string& instanceName) {
    if (!file || file->IsZombie()) return YAML::Node();

    file->cd();

    TDirectory* metadataDir = file->GetDirectory("RESTMetadataStore");
    if (!metadataDir) {
        return YAML::Node();
    }

    // Owned by the caller
    std::unique_ptr<TObjString> yamlObj(metadataDir->Get<TObjString>(instanceName.c_str()));

    YAML::Node node;
    if (yamlObj) {
        try {
            node = YAML::Load(yamlObj->GetString().Data());
        } catch (const std::exception& error) {
            throw std::runtime_error("TRestMetadata::ReadMetadata: cannot read '" + instanceName +
                                     "' of RESTMetadataStore: " + error.what());
        }
    }

    file->cd();

    return node;
}

void TRestMetadata::PrintMetadata() const {
    if (fNode && !fNode.IsNull()) {
        RESTMetadata << "===" << GetClassName() << "===" << RESTendl;
        RESTMetadata << YAML::Dump(fNode) << RESTendl;
    }
}

/// The singletons are defined out of line: an inline function-local static is one per shared library when
/// inline functions are hidden (-fvisibility-inlines-hidden, e.g. the compiler flags of conda-forge)
MetadataClassRegistry& MetadataClassRegistry::Instance() {
    static MetadataClassRegistry inst;
    return inst;
}

/// \brief Returns the singleton registry instance.
TRestMetadataFieldRegistry& TRestMetadataFieldRegistry::Instance() {
    static TRestMetadataFieldRegistry inst;
    return inst;
}

void TRestMetadataFieldRegistry::ApplyFields(TRestMetadata* instance, const YAML::Node& params) {
    if (!instance || !params) return;
    for (const auto& [type, fields] : fFieldMaps) {
        for (const auto& field : fields) {
            if (!field.appliesTo(instance)) continue;
            try {
                field.readFunc(instance, params);
            } catch (const std::exception& error) {
                throw std::runtime_error(instance->GetClassName() + " '" + instance->GetName() + "': '" +
                                         field.yamlKey + "': " + error.what());
            }
        }
    }
}

void TRestMetadataFieldRegistry::ApplyFieldsToYAML(TRestMetadata* instance, YAML::Node& params) {
    if (!instance) return;
    for (const auto& [type, fields] : fFieldMaps) {
        for (const auto& field : fields) {
            if (field.appliesTo(instance)) field.writeFunc(instance, params);
        }
    }
}

std::set<std::string> TRestMetadataFieldRegistry::GetFieldKeys(const TRestMetadata* instance) const {
    std::set<std::string> keys;
    if (!instance) return keys;
    for (const auto& [type, fields] : fFieldMaps) {
        for (const auto& field : fields) {
            if (field.appliesTo(instance)) keys.insert(field.yamlKey);
        }
    }
    return keys;
}

void TRestMetadataFieldRegistry::CheckFields(const TRestMetadata* instance, const YAML::Node& node) const {
    if (!instance || !node || !node.IsMap()) return;
    std::set<std::string> keys = GetFieldKeys(instance);
    for (const auto& key : instance->GetSharedNodeKeys()) keys.insert(key);
    bool hasChildren = false;
    for (const auto& isContainer : fChildContainers) hasChildren = hasChildren || isContainer(instance);

    std::string unknown;
    for (const auto& element : node) {
        const auto key = element.first.as<std::string>();
        if (keys.count(key) || key == "class" || key == "name" || key == "verbose" || key == "configVersion")
            continue;
        if (hasChildren && element.second.IsMap() && element.second["class"]) continue;
        unknown += " '" + key + "'";
    }
    if (unknown.empty()) return;

    std::string valid;
    for (const auto& key : keys) valid += " " + key;
    throw std::runtime_error(instance->GetClassName() + " '" + instance->GetName() +
                             "': unknown parameter(s)" + unknown +
                             ". Valid parameters: class name verbose configVersion" + valid +
                             (hasChildren ? " and metadata (maps with class)" : ""));
}

std::unique_ptr<TRestMetadata> MetadataClassRegistry::Create(const std::string& type,
                                                             const std::string& instanceName,
                                                             const YAML::Node& params, bool check) const {
    auto it = creators.find(type);
    if (it == creators.end()) throw std::runtime_error("MetadataClassRegistry: unknown type '" + type + "'");
    auto metadata = it->second(instanceName, params);
    if (check && metadata) TRestMetadataFieldRegistry::Instance().CheckFields(metadata.get(), params);
    return metadata;
}

void TRestMetadata::CheckConfig() const { TRestMetadataFieldRegistry::Instance().CheckFields(this, fNode); }

bool TRestMetadata::IsFieldGiven(const std::string& yamlKey) const {
    if (!TRestMetadataFieldRegistry::Instance().GetFieldKeys(this).count(yamlKey)) {
        throw std::logic_error(GetClassName() + "::IsFieldGiven: '" + yamlKey +
                               "' is not a registered field");
    }
    return fNode && fNode.IsMap() && fNode[yamlKey];
}
