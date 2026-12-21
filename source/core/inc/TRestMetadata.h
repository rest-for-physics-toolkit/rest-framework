#ifndef TRESTMETADATA_H
#define TRESTMETADATA_H

#include <TFile.h>
#include <yaml-cpp/yaml.h>

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <typeinfo>
#include <vector>

#include "TRestLogManager.h"
#include "TRestSystemOfUnits.h"

class TRestRun;

class TRestMetadataFieldRegistry;

/// \class TRestMetadata
/// \brief Abstract base class for metadata and configuration objects.
///
/// The details are described in the class documentation (TRestMetadata.cxx).
///
/// \author Igor G. Irastorza
/// \author Javier Galán <javier.galan@unizar.es>
/// \author Kaixiang Ni
/// \author JuanAn García <juanangp@unizar.es>
class TRestMetadata {
   protected:
    /// Metadata instance name.
    std::string fName = "";

    /// Source YAML file name, when configuration was loaded from file.
    std::string fConfigFileName = "";

    /// Section name used to locate this metadata in YAML.
    std::string fSectionName = "";

    /// Raw YAML node associated with this metadata instance.
    YAML::Node fNode;

    /// Verbose level of the messages of this instance: `verbose` of its configuration, otherwise the global
    /// one (restManager --v)
    TRestLogManager::REST_Verbose_Level fVerboseLevel = TRestLogManager::globalVerboseLevel;

    /// Run this metadata belongs to (not owned), or nullptr. Set by TRestRun on the metadata it rebuilds
    /// from an input file, and by the process managers on their processes.
    TRestRun* fRunInfo = nullptr;

   public:
    /// \brief Context of the messages (RESTInfo, RESTDebug...) written in the methods of this instance: its
    /// name and verbose level. Found before the global ::GetLogContext inside the methods of the metadata.
    /// Public so the process managers can pass it to TRestLogScope.
    TRestLogContext GetLogContext() const { return {fVerboseLevel, &fName}; }

   private:
    /// Whether the warning of a configuration newer than this class was given (once per instance)
    bool fNewerConfigWarned = false;

    /// \brief Reads `verbose` of the node (fVerboseLevel), and writes it so it is stored with the metadata
    void ReadVerbose();

    /// \brief Upgrades the node from its `configVersion` (UpgradeConfig) and sets it to GetConfigVersion
    void UpgradeConfigNode(YAML::Node node);

   protected:
    /// \brief Renames the key oldKey of an older configuration to newKey, with a warning (for
    /// UpgradeConfig). Nothing if oldKey is not given; throws if both are given.
    void RenameKey(YAML::Node& node, const std::string& oldKey, const std::string& newKey) const;

    /// \brief Removes the key of an older configuration, with a warning explaining why (for UpgradeConfig).
    /// Nothing if the key is not given.
    void RemoveKey(YAML::Node& node, const std::string& key, const std::string& reason) const;

    /// \brief Creates a metadata of a section of a container (TRestManager, TRestEventProcessManager);
    /// without its own `verbose` it takes the one of this instance
    std::unique_ptr<TRestMetadata> CreateChildMetadata(const std::string& instanceName,
                                                       YAML::Node node) const;

   public:
    /// \brief Returns the concrete class name.
    /// \return Class name string.
    virtual std::string GetClassName() const { return "TRestMetadata"; }

    /// \brief Returns the metadata instance name.
    /// \return Instance name.
    std::string GetName() const { return fName; }

    /// \brief Constructs metadata from explicit YAML node.
    /// \param instanceName Metadata instance name.
    /// \param node YAML node with metadata configuration.
    explicit TRestMetadata(const std::string& instanceName, const YAML::Node& node);

    /// \brief Constructs metadata by loading a YAML file/section; throws std::runtime_error if the file has
    /// no section `sectionName`.
    /// \param fileName YAML file path.
    /// \param sectionName Section name in YAML.
    explicit TRestMetadata(const std::string& fileName, const std::string& sectionName);

    /// \brief Default constructor.
    TRestMetadata() = default;

    /// \brief Sets metadata instance name.
    /// \param name Instance name.
    void SetName(const std::string& name) { fName = name; }

    /// \brief Sets the source config file name.
    /// \param f Config file path.
    void SetConfigFileName(const std::string& f) { fConfigFileName = f; }

    /// \brief Sets the YAML section name.
    /// \param s Section name.
    void SetSectionName(const std::string& s) { fSectionName = s; }

    /// \brief Get the associated YAML node.
    /// \return YAML node (shares its data with the stored one).
    YAML::Node GetYAMLNode() { return fNode; }

    /// \brief Sets the associated YAML node, and the verbose level of its `verbose`.
    /// \param node YAML node.
    void SetYAMLNode(const YAML::Node& node) {
        fNode = node;
        ReadVerbose();
    }

    /// \brief Virtual destructor.
    virtual ~TRestMetadata() = default;

    /// \brief Loads configuration into internal members.
    virtual void LoadConfig() = 0;

    /// \brief Performs initialization after configuration loading.
    virtual void Initialize() = 0;

    /// \brief Prints metadata summary.
    virtual void PrintMetadata() const;

    /// \brief Writes a configuration node as a YAML string (TObjString) named instanceName in the
    /// `RESTMetadataStore` directory of the file, overwriting a previous one. Nothing for an empty node.
    /// \param file Output file, must be valid and writable (throws otherwise).
    /// \param instanceName Key of the object in the store.
    /// \param configNode Configuration to store.
    /// \param subdirectory Subdirectory of `RESTMetadataStore` (e.g. "history/2", created if needed); empty:
    /// the store itself.
    static void WriteMetadata(TFile* file, const std::string& instanceName, const YAML::Node& configNode,
                              const std::string& subdirectory = "");
    /// \brief Updates the node with the current values of the registered fields and writes it to the
    /// file under the name of this instance.
    /// \param file Output file.
    virtual void WriteMetadata(TFile* file);
    /// \brief Reads a configuration written by WriteMetadata.
    /// \param file Input file.
    /// \param instanceName Key of the object in `RESTMetadataStore`.
    /// \return The YAML node, or a null node if the file, the store or the key is missing.
    static YAML::Node ReadMetadata(TFile* file, const std::string& instanceName);

    /// \brief Loads the objects of this metadata stored in the file it is read from (e.g. readouts,
    /// geometries), after it is created from its stored configuration (TRestMetadataStore, by TRestRun and
    /// TRestDataSet). Nothing by default.
    virtual void LoadFromFile(TFile* file) { (void)file; }

    /// \brief Sets the run this metadata belongs to. Overridable to finish loading what depends on the
    /// run (e.g. readouts stored in the run input file, see TRestDetectorReadoutManager).
    virtual void SetRunInfo(TRestRun* run) { fRunInfo = run; }
    /// \brief Run this metadata belongs to (see SetRunInfo), nullptr if none.
    TRestRun* GetRunInfo() const { return fRunInfo; }

    /// \brief Verbose level of the messages of this instance.
    inline TRestLogManager::REST_Verbose_Level GetVerboseLevel() const { return fVerboseLevel; }

    /// \brief Throws if the configuration node has keys that are not registered fields of this instance
    /// (besides class, name and verbose). Called by MetadataClassRegistry::Create; to be called by who
    /// creates a metadata from a configuration in another way (e.g. the TRestManager of restManager).
    void CheckConfig() const;

    /// \brief Whether a registered field was given in the configuration node (fNode), to tell a value given
    /// from the default. Throws std::logic_error if the key is not a registered field of this instance (a
    /// renamed field is not missed). After UpdateYAMLFromParams the node holds every field.
    bool IsFieldGiven(const std::string& yamlKey) const;

    /// \brief Keys of the configuration node read by other objects sharing it (e.g. the spatial generator
    /// reads the generator section of TRestGeant4PrimaryGeneratorInfo), valid for CheckConfig
    virtual std::set<std::string> GetSharedNodeKeys() const { return {}; }

    /// \brief Version of the configuration keys of this class: 1 by default, increased when a key of the
    /// class is renamed or removed (see UpgradeConfig). Written as `configVersion` with the metadata.
    virtual int GetConfigVersion() const { return 1; }

    /// \brief Brings a configuration node of the version `version` (its `configVersion`, 1 if not given) to
    /// the keys of this class, with RenameKey and RemoveKey. Called on every load, also at the current
    /// version: an override calls first the UpgradeConfig of its base class, whose changes are not
    /// versioned (they act only on the old keys present), and puts its own under `if (version < N)`.
    virtual void UpgradeConfig(YAML::Node& node, int version) const {
        (void)node;
        (void)version;
    }

    /// \brief Reads the registered fields of this instance from the node
    /// (TRestMetadataFieldRegistry::ApplyFields), after UpgradeConfigNode. Usually called from LoadConfig
    /// with fNode.
    /// \param processedNode Configuration node.
    template <typename ClassName, typename TNode>
    void UpdateParamsFromYAML(const TNode& processedNode);

    /// \brief Writes the current values of the registered fields of this instance into the node
    /// (TRestMetadataFieldRegistry::ApplyFieldsToYAML).
    /// \param nodeToUpdate Node to update.
    template <typename ClassName, typename TNode>
    void UpdateYAMLFromParams(TNode& nodeToUpdate);
};

/// \class MetadataClassRegistry
/// \brief Runtime factory registry for TRestMetadata-derived classes.
///
/// Singleton mapping a class name (the `class` key of a YAML section) to a creator function.
class MetadataClassRegistry {
   public:
    /// Function type used to create metadata instances.
    using Creator = std::function<std::unique_ptr<TRestMetadata>(const std::string&, const YAML::Node&)>;

    /// \brief Returns the singleton registry instance (defined in the .cxx: one for all the libraries).
    /// \return Singleton reference.
    static MetadataClassRegistry& Instance();

    MetadataClassRegistry(const MetadataClassRegistry&) = delete;  ///< Non-copyable singleton.
    MetadataClassRegistry& operator=(const MetadataClassRegistry&) = delete;

    /// \brief Registers a metadata creator for a type key (an existing key is kept).
    /// \param type Type name key.
    /// \param creator Creator functor.
    void Register(const std::string& type, Creator creator) { creators.emplace(type, std::move(creator)); }

    /// \brief Creates a metadata object by type explicitly specified.
    /// \param type Type key.
    /// \param instanceName Metadata instance name.
    /// \param params YAML node with parameters.
    /// \param check Throw if params has keys that are not fields of the class (TRestMetadata::CheckConfig);
    /// false for metadata read from a file, written by REST.
    /// \return Newly created metadata instance.
    /// \throws std::runtime_error if the type is not registered or (check) the node has unknown keys.
    std::unique_ptr<TRestMetadata> Create(const std::string& type, const std::string& instanceName,
                                          const YAML::Node& params, bool check = true) const;

    /// \brief Overload: Creates a metadata object extracting the type from params["class"] (checking the
    /// keys); throws if `class` is missing or not a scalar.
    std::unique_ptr<TRestMetadata> Create(const std::string& instanceName, const YAML::Node& params) const {
        if (!params["class"] || !params["class"].IsScalar()) {
            throw std::runtime_error("MetadataClassRegistry: 'class' key missing or invalid in YAML params " +
                                     instanceName);
        }

        std::string type = params["class"].as<std::string>();

        return Create(type, instanceName, params);
    }

    /// \brief Checks whether a type is registered.
    /// \param type Type key.
    /// \return `true` if the type exists in the registry.
    bool Contains(const std::string& type) const { return creators.count(type) != 0; }

   private:
    MetadataClassRegistry() = default;
    std::map<std::string, Creator> creators;
};

/// \class TRestMetadataFieldRegistry
/// \brief Fields of the metadata classes: the YAML key of each member, how it is read from the configuration
/// and written back. Only registered fields are read, and CheckFields throws for the keys of a
/// configuration that are not registered. Reading a field with units (TRestWithUnits) replaces its value in
/// the node read by the plain number in REST units (e.g. "2 mm" becomes 2), so the YAML stored with the
/// metadata holds plain numbers (see YAML::convert<REST_Units::WithUnits>).
class TRestMetadataFieldRegistry {
   public:
    /// Registered field: its YAML key and how it is read, written and to which instances it applies.
    struct FieldActions {
        std::string yamlKey;                                              ///< Key in the YAML section.
        std::function<void(TRestMetadata*, const YAML::Node&)> readFunc;  ///< Reads the member from a node.
        std::function<void(TRestMetadata*, YAML::Node&)> writeFunc;       ///< Writes the member to a node.
        std::function<bool(const TRestMetadata*)> appliesTo;  ///< True for instances of the class.
    };

    /// \brief Returns the singleton registry instance (defined in the .cxx: one for all the libraries).
    static TRestMetadataFieldRegistry& Instance();

    TRestMetadataFieldRegistry(const TRestMetadataFieldRegistry&) = delete;  ///< Non-copyable singleton.
    TRestMetadataFieldRegistry& operator=(const TRestMetadataFieldRegistry&) = delete;

    /// \brief A metadata member configured from its own section: SetYAMLNode(node[yamlKey]) and LoadConfig
    template <typename Class, typename Nested,
              std::enable_if_t<std::is_base_of_v<TRestMetadata, Nested>, int> = 0>
    void RegisterNestedField(const std::string& yamlKey, Nested Class::* memberPtr) {
        auto readFunc = [this, yamlKey, memberPtr](TRestMetadata* base, const YAML::Node& node) {
            auto* object = dynamic_cast<Class*>(base);
            if (!object || !node || !node[yamlKey]) return;
            auto& nested = object->*memberPtr;
            nested.SetYAMLNode(node[yamlKey]);
            nested.LoadConfig();
            CheckFields(&nested, node[yamlKey]);
        };
        auto writeFunc = [this, yamlKey, memberPtr](TRestMetadata* base, YAML::Node& node) {
            auto* object = dynamic_cast<Class*>(base);
            if (!object) return;
            auto& nested = object->*memberPtr;
            YAML::Node nestedNode = nested.GetYAMLNode();
            if (!nestedNode) return;
            ApplyFieldsToYAML(&nested, nestedNode);
            node[yamlKey] = nestedNode;
        };
        Add<Class>(yamlKey, readFunc, writeFunc);
    }

    /// \brief A metadata member of a polymorphic class created by factory(yamlKey, node[yamlKey]) (e.g.
    /// TRestGeant4EnergyDistribution::Create from its `type`)
    template <typename Class, typename Pointer, typename Factory>
    void RegisterFactoryField(const std::string& yamlKey, Pointer Class::* memberPtr, Factory factory) {
        auto readFunc = [this, yamlKey, memberPtr, factory](TRestMetadata* base, const YAML::Node& node) {
            auto* object = dynamic_cast<Class*>(base);
            if (!object || !node || !node[yamlKey]) return;
            object->*memberPtr = factory(yamlKey, node[yamlKey]);
            CheckFields((object->*memberPtr).get(), node[yamlKey]);
        };
        auto writeFunc = [this, yamlKey, memberPtr](TRestMetadata* base, YAML::Node& node) {
            auto* object = dynamic_cast<Class*>(base);
            if (!object || !(object->*memberPtr)) return;
            YAML::Node childNode = (object->*memberPtr)->GetYAMLNode();
            if (!childNode) return;
            ApplyFieldsToYAML((object->*memberPtr).get(), childNode);
            node[yamlKey] = childNode;
        };
        Add<Class>(yamlKey, readFunc, writeFunc);
    }

    /// \brief A list of metadata, each one built from a map of the sequence node[yamlKey] (or from the map
    /// itself if it is not a sequence)
    template <typename Class, typename T, std::enable_if_t<std::is_base_of_v<TRestMetadata, T>, int> = 0>
    void RegisterField(const std::string& yamlKey, std::vector<T> Class::* memberPtr) {
        auto readFunc = [this, yamlKey, memberPtr](TRestMetadata* base, const YAML::Node& node) {
            auto* object = dynamic_cast<Class*>(base);
            if (!object || !node || !node[yamlKey]) return;
            const YAML::Node source = node[yamlKey];
            auto& values = object->*memberPtr;
            values.clear();
            auto add = [&](const YAML::Node& child) {
                if (!child.IsMap()) throw std::runtime_error("each element must be a map");
                values.emplace_back(yamlKey, YAML::Node(child));
                CheckFields(&values.back(), child);
            };
            if (source.IsSequence()) {
                for (const auto& child : source) add(child);
            } else {
                add(source);
            }
        };

        auto writeFunc = [yamlKey, memberPtr](TRestMetadata* base, YAML::Node& n) {
            auto* object = dynamic_cast<Class*>(base);
            if (!object) return;
            // Each element is written in its own node (the one it keeps): assigning n[yamlKey] redirects
            // the node already there, so a single map element is not replaced by a sequence
            auto& values = object->*memberPtr;
            YAML::Node existing = n[yamlKey];
            YAML::Node sequence(YAML::NodeType::Sequence);
            for (auto& value : values) {
                YAML::Node child = value.GetYAMLNode();
                if (!child) child = YAML::Node(YAML::NodeType::Map);
                value.template UpdateYAMLFromParams<T>(child);
                if (values.size() == 1 && child.is(existing)) return;
                sequence.push_back(child);
            }
            n[yamlKey] = sequence;
        };

        Add<Class>(yamlKey, readFunc, writeFunc);
    }

    /// \brief A member of a type convertible from YAML (YAML::convert), including YAML::Node for structured
    /// configurations read by the class itself; a number with units is a TRestWithUnits of its quantity
    /// (e.g. TRestWithUnits<REST_Units::Energy>, or a pair, array or vector of them)
    template <typename Class, typename MemberClass, typename T>
    void RegisterField(const std::string& yamlKey, T MemberClass::* memberPtr) {
        auto readFunc = [yamlKey, memberPtr](TRestMetadata* base, const YAML::Node& n) {
            auto* object = dynamic_cast<MemberClass*>(base);
            if (object && n && n[yamlKey]) object->*memberPtr = n[yamlKey].as<T>();
        };

        auto writeFunc = [yamlKey, memberPtr](TRestMetadata* base, YAML::Node& n) {
            auto* object = dynamic_cast<MemberClass*>(base);
            if (!object) return;
            if constexpr (std::is_same_v<T, YAML::Node>) {
                if (!(object->*memberPtr) || (object->*memberPtr).IsNull()) return;  // not given
            }
            n[yamlKey] = object->*memberPtr;
        };

        Add<Class>(yamlKey, readFunc, writeFunc);
    }

    /// \brief A member of a plain struct member of the class, read and written with its own key in the
    /// section of the class (parameters shared by several classes, e.g.
    /// TRestPulseShapeAnalysis::PulseParameters)
    template <typename Class, typename Struct, typename T>
    void RegisterField(const std::string& yamlKey, Struct Class::* structPtr, T Struct::* memberPtr) {
        auto readFunc = [yamlKey, structPtr, memberPtr](TRestMetadata* base, const YAML::Node& n) {
            auto* object = dynamic_cast<Class*>(base);
            if (object && n && n[yamlKey]) (object->*structPtr).*memberPtr = n[yamlKey].as<T>();
        };

        auto writeFunc = [yamlKey, structPtr, memberPtr](TRestMetadata* base, YAML::Node& n) {
            auto* object = dynamic_cast<Class*>(base);
            if (object) n[yamlKey] = (object->*structPtr).*memberPtr;
        };

        Add<Class>(yamlKey, readFunc, writeFunc);
    }

    /// \brief The configuration of Class may contain metadata (maps with `class`, e.g. the processes of a
    /// TRestEventProcessManager), created by Class itself
    template <typename Class>
    void RegisterChildMetadata() {
        fChildContainers.push_back(
            [](const TRestMetadata* base) { return dynamic_cast<const Class*>(base) != nullptr; });
    }

    /// \brief Reads the registered fields of the instance from params; throws if a value cannot be read
    void ApplyFields(TRestMetadata* instance, const YAML::Node& params);

    /// \brief Writes the current values of the registered fields of the instance into params: the keys not
    /// in params are added by class (in the order of their type names) and, in a class, in registration
    /// order, the same on every platform
    void ApplyFieldsToYAML(TRestMetadata* instance, YAML::Node& params);

    /// \brief Keys of the registered fields of the instance (its class and its base classes)
    std::set<std::string> GetFieldKeys(const TRestMetadata* instance) const;

    /// \brief Throws if the node has keys that are not registered fields of the instance, besides class,
    /// name, verbose, the keys of GetSharedNodeKeys and the metadata of RegisterChildMetadata classes
    void CheckFields(const TRestMetadata* instance, const YAML::Node& node) const;

   private:
    TRestMetadataFieldRegistry() = default;

    template <typename Class>
    void Add(const std::string& yamlKey, std::function<void(TRestMetadata*, const YAML::Node&)> readFunc,
             std::function<void(TRestMetadata*, YAML::Node&)> writeFunc) {
        auto appliesTo = [](const TRestMetadata* base) {
            return dynamic_cast<const Class*>(base) != nullptr;
        };
        fFieldMaps[typeid(Class).name()].push_back(
            {yamlKey, std::move(readFunc), std::move(writeFunc), appliesTo});
    }

    /// Fields of each registered class, by the name of its type (typeid: the mangled name, the same on Linux
    /// and macOS): the order of the classes in which the fields are read and written to the YAML. Not a
    /// std::type_index, whose order (type_info::before) depends on the standard library, nor the
    /// registration order, which depends on the order the libraries are loaded
    std::map<std::string, std::vector<FieldActions>> fFieldMaps;
    std::vector<std::function<bool(const TRestMetadata*)>> fChildContainers;
};

template <typename ClassName, typename TNode>
inline void TRestMetadata::UpdateParamsFromYAML(const TNode& processedNode) {
    UpgradeConfigNode(processedNode);
    TRestMetadataFieldRegistry::Instance().ApplyFields(this, processedNode);
}

template <typename ClassName, typename TNode>
inline void TRestMetadata::UpdateYAMLFromParams(TNode& nodeToUpdate) {
    TRestMetadataFieldRegistry::Instance().ApplyFieldsToYAML(this, nodeToUpdate);
}

#endif
