#ifndef TRESTMETADATASTORE_H
#define TRESTMETADATASTORE_H

#include <memory>
#include <set>
#include <string>
#include <vector>

#include "TRestMetadata.h"

class TFile;
class TRestRun;

/// \class TRestMetadataStore
/// \brief The metadata stored in a REST file (RESTMetadataStore), created as objects: used by TRestRun and
/// TRestDataSet to give access to the metadata of their file (e.g. a readout or a TRestGeant4Metadata with
/// its geometry).
///
/// The details are described in the class documentation (TRestMetadataStore.cxx).
///
/// \author JuanAn García <juanangp@unizar.es>
class TRestMetadataStore {
   private:
    std::vector<std::unique_ptr<TRestMetadata>> fMetadata;

   public:
    TRestMetadataStore();                                          ///< Empty store.
    ~TRestMetadataStore();                                         ///< Destroys the owned metadata.
    TRestMetadataStore(TRestMetadataStore&&) noexcept;             ///< Move constructor.
    TRestMetadataStore& operator=(TRestMetadataStore&&) noexcept;  ///< Move assignment.

    /// \brief Creates the metadata of a file (replacing the previous ones), except those of `skipClasses`
    /// \param file Input file (nothing is loaded if null or zombie).
    /// \param run Run set to each metadata (SetRunInfo) before LoadFromFile, nullptr for none (dataset)
    /// \param skipClasses Class names that are not created (e.g. TRestRun, rebuilt by itself).
    void Load(TFile* file, TRestRun* run = nullptr, const std::set<std::string>& skipClasses = {});
    /// \brief Removes all the metadata.
    void Clear();

    /// \brief All the metadata, in the order of the file.
    const std::vector<std::unique_ptr<TRestMetadata>>& GetAll() const { return fMetadata; }
    /// \brief True if no metadata is loaded.
    bool IsEmpty() const { return fMetadata.empty(); }
    /// \brief The metadata of an instance name, nullptr if none
    TRestMetadata* Get(const std::string& instanceName) const;
    /// \brief The first metadata of a class (GetClassName), nullptr if none
    TRestMetadata* GetClass(const std::string& className) const;
    /// \brief The metadata of class T or derived from it, in the order of the file
    template <class T>
    std::vector<T*> GetOfType() const {
        std::vector<T*> result;
        for (const auto& metadata : fMetadata) {
            if (auto* object = dynamic_cast<T*>(metadata.get())) result.push_back(object);
        }
        return result;
    }
};

#endif
