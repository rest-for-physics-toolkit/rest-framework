#ifndef TRESTRAWFEMINOSROOTTOSIGNALPROCESS_H
#define TRESTRAWFEMINOSROOTTOSIGNALPROCESS_H

#include <TFile.h>

#include <limits>
#include <memory>
#include <vector>

class TTree;

#include "TRestEventProcess.h"

/// \class TRestRawFeminosRootToSignalProcess
/// \brief Converts the ROOT files of feminos-daq (https://github.com/rest-for-physics/feminos-daq) into
/// TRestRawSignalEvent.
///
/// The parameters (YAML keys), the observables and an example are described in the class documentation
/// (TRestRawFeminosRootToSignalProcess.cxx).
///
/// \author Luis Obis <luis.antonio.obis@gmail.com>
/// \author Álvaro Ezquerro <aezquerro@unizar.es>
/// \author JuanAn García <juanangp@unizar.es>
class TRestRawFeminosRootToSignalProcess : public TRestEventProcess {
   private:
    long long fInputTreeEntry = 0;

    std::unique_ptr<TFile> fInputFile;
    TTree* fInputTree = nullptr;

    unsigned long long fTimestamp = 0;
    std::vector<unsigned short>* fSignalIds = nullptr;
    std::vector<unsigned short>* fSignalValues = nullptr;
    unsigned long long fStartTimestamp = std::numeric_limits<unsigned long long>::max();
    unsigned long long fEndTimestamp = 0;
    /// True when the run start time was taken from the `run` tree
    bool fStartFromRunTree = false;

    /// \brief Copies the run information of the `run` tree to the TRestRun. Returns true if it set the
    /// run start time (the tree has a `timestamp` branch).
    bool ReadRunInfo(TTree* runTree);

   public:
    /// Take the run number, tag, description, start time and runInfo from the `run` tree (YAML
    /// `useFeminosDaqRunInfo`)
    bool fUseFeminosDaqRunInfo = true;

    /// \brief Default constructor (no configuration).
    TRestRawFeminosRootToSignalProcess();
    /// \brief Constructor from the YAML node of the process section.
    TRestRawFeminosRootToSignalProcess(const std::string& instanceName, const YAML::Node& node);
    /// \brief Constructor from a YAML file and the name of the process section.
    TRestRawFeminosRootToSignalProcess(const std::string& fileName, const std::string& sectionName);

    /// \brief Reads `useFeminosDaqRunInfo`.
    void LoadConfig() override;
    /// \brief Opens the input file, reads the run information and connects the event branches.
    void InitProcess() override;
    /// \brief Converts one entry of the `events` tree into a TRestRawSignalEvent.
    bool ProcessEvent(const TRestEvent& input, TRestEvent& output) override;
    /// \brief Sets the run times and closes the input file.
    void EndProcess() override;

    /// \brief Number of entries of the `events` tree (-1 before InitProcess).
    long long GetInputEventCount() const override { return fInputTree ? fInputTree->GetEntries() : -1; }
    /// \brief True once all the entries of the `events` tree have been read.
    bool InputFinished() const override { return fInputTree && fInputTreeEntry >= fInputTree->GetEntries(); }

    std::string GetInputEvent() const override { return "None"; }
    std::string GetOutputEvent() const override { return "TRestRawSignalEvent"; }

    std::string GetClassName() const override { return "TRestRawFeminosRootToSignalProcess"; }
};

#endif
