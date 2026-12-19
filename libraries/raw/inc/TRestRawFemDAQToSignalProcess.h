#ifndef TRESTRAWFEMDAQTOSIGNALPROCESS_H
#define TRESTRAWFEMDAQTOSIGNALPROCESS_H

#include <TFile.h>

#include <limits>
#include <memory>
#include <vector>

class TTree;

#include "TRestEventProcess.h"
class TRestRawSignalEvent;

/// \class TRestRawFemDAQToSignalProcess
/// \brief Converts the ROOT files of the old FEMDAQ (tree `SignalEvent`, before restDAQ) into REST raw
/// signal events. The files of restDAQ are REST files, read directly.
///
/// The parameters (YAML keys), the observables and an example are described in the class documentation
/// (TRestRawFemDAQToSignalProcess.cxx).
///
/// \author JuanAn García <juanangp@unizar.es>
class TRestRawFemDAQToSignalProcess : public TRestEventProcess {
   private:
    /// Index in fEntries of the next entry to read
    long long fInputTreeEntry = 0;
    /// Entries of the input tree read: without those before a restart of the event counter
    std::vector<long long> fEntries;
    /// Subevent ID of each entry read: 0, or 1, 2... for an event ID repeated in consecutive entries
    std::vector<int> fSubIDs;

    std::unique_ptr<TFile> fInputFile;
    TTree* fInputTree = nullptr;

    double fTimestamp = 0;
    int fEventID = 0;
    std::vector<int>* fSignalIds = nullptr;
    std::vector<short>* fSignalValues = nullptr;
    double fStartTimestamp = std::numeric_limits<double>::max();
    double fEndTimestamp = 0;

   public:
    /// FEMDAQ file to read, the input file of the run if not given
    std::string fInputFileName;
    /// Take the run tag and type from the RunConfigYAML string of the file (YAML `useFeminosDaqRunInfo`)
    bool fUseFeminosDaqRunInfo = true;
    /// Set the run start and end times from the first and last events (YAML `setRunStartEndFromEvents`)
    bool fSetRunStartEndFromEvents = false;
    /// Discard the entries before a restart of the event counter and give a subevent ID to a repeated event
    /// ID (YAML `fixEventIDs`)
    bool fFixEventIDs = true;

    /// \brief Default constructor (no configuration).
    TRestRawFemDAQToSignalProcess();
    /// \brief Constructor from the YAML node of the process section.
    TRestRawFemDAQToSignalProcess(const std::string& instanceName, const YAML::Node& node);
    /// \brief Constructor from a YAML file and the name of the process section.
    TRestRawFemDAQToSignalProcess(const std::string& fileName, const std::string& sectionName);

    /// \brief Reads input file names and conversion options from YAML.
    virtual void LoadConfig() override;
    /// \brief Opens input ROOT resources and connects branch addresses.
    void InitProcess() override;
    /// \brief Converts one FemDAQ entry into a TRestRawSignalEvent payload.
    bool ProcessEvent(const TRestEvent& input, TRestEvent& output) override;
    /// \brief Closes input resources and updates run-level timestamps.
    void EndProcess() override;
    /// \brief Returns the number of available entries in the input tree.
    long long GetInputEventCount() const override { return fInputTree ? (long long)fEntries.size() : -1; }
    /// \brief True once all the entries of the input tree have been read.
    bool InputFinished() const override {
        return fInputTree && fInputTreeEntry >= (long long)fEntries.size();
    }

    std::string GetInputEvent() const override { return "None"; }
    std::string GetOutputEvent() const override { return "TRestRawSignalEvent"; }

    std::string GetClassName() const override { return "TRestRawFemDAQToSignalProcess"; }
};

#endif
