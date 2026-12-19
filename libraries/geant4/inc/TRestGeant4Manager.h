#ifndef TRESTGEANT4MANAGER_H
#define TRESTGEANT4MANAGER_H

#include <memory>

#include "TRestGeant4CRY.h"
#include "TRestGeant4Metadata.h"
#include "TRestGeant4PhysicsLists.h"
#include "TRestMetadata.h"
#include "TRestRun.h"

/// \class TRestGeant4Manager
/// \brief Top-level orchestrator that loads configured metadata classes.
///
/// `TRestGeant4Manager` parses configuration and instantiates metadata objects. It is the top section of
/// a restG4 configuration: each child section with a registered `class` is created, and the TRestRun,
/// the TRestGeant4Metadata, the TRestGeant4PhysicsLists and the TRestGeant4CRY (the options of CRY for the
/// `cry` generator, linked to it; not used with another generator) are kept, owned by the manager (other
/// classes are ignored; a second section of one of these classes is an error).
///
///     g4Manager:
///       class: "TRestGeant4Manager"
///       run:
///         class: "TRestRun"
///         runTag: "NLDBD"
///         outputFileName: "Run[runNumber]_[runTag]_[experimentName].root"
///       geant4Metadata:
///         class: "TRestGeant4Metadata"     # see TRestGeant4Metadata
///         gdmlFilename: "geometry/setup.gdml"
///         ...
///       physicsG4:
///         class: "TRestGeant4PhysicsLists" # see TRestGeant4PhysicsLists
///         ...
///       cry:                               # used only by the generator `type: "cry"`
///         class: "TRestGeant4CRY"          # see TRestGeant4CRY
///         ...
///
/// \author JuanAn García <juanangp@unizar.es>
class TRestGeant4Manager : public TRestMetadata {
   private:
    /// The run (also fRunInfo)
    std::unique_ptr<TRestRun> fRun;
    /// The Geant4 metadata (generator, geometry, storage...)
    std::unique_ptr<TRestGeant4Metadata> fG4Metadata;
    /// The physics lists
    std::unique_ptr<TRestGeant4PhysicsLists> fG4PhysicsLists;
    /// The options of CRY for the cry generator (none with another generator)
    std::unique_ptr<TRestGeant4CRY> fCRY;

   public:
    /// \brief Manager configured from a YAML node.
    TRestGeant4Manager(const std::string& instanceName, const YAML::Node& node);
    /// \brief Manager configured from the section `sectionName` of a YAML file.
    TRestGeant4Manager(const std::string& fileName, const std::string& sectionName);
    ~TRestGeant4Manager() override;

    /// \brief Returns "TRestGeant4Manager".
    std::string GetClassName() const override { return "TRestGeant4Manager"; }

    /// \brief The Geant4 metadata, nullptr if the configuration has none.
    TRestGeant4Metadata* GetGeant4Metadata() const { return fG4Metadata.get(); }
    /// \brief The physics lists, nullptr if the configuration has none.
    TRestGeant4PhysicsLists* GetPhysicsLists() const { return fG4PhysicsLists.get(); }
    /// \brief The options of CRY of the cry generator, nullptr with another generator.
    TRestGeant4CRY* GetCRY() const { return fCRY.get(); }

    /// \brief Resolves linked metadata objects from the YAML section: creates the child sections and keeps
    /// the run (fRunInfo), the Geant4 metadata, the physics lists and the CRY options, given to the cry
    /// generator (an error if they are missing; not kept with another generator).
    void LoadConfig() override;
    /// \brief No-op for this manager: initialization is done during config loading.
    void Initialize() override {}
    /// \brief Prints discovered Geant4 metadata and physics list associations.
    void PrintMetadata() const override;
    /// \brief Writes the metadata in the output file of the run: the run itself, the physics lists, the CRY
    /// options and the Geant4 metadata (with its ID maps synchronized from the simulation), the ones
    /// configured. Throws if there is no run.
    void SaveMetadata();
};

#endif
