#ifndef TRESTDETECTORSIGNALRECOVERYPROCESS_H
#define TRESTDETECTORSIGNALRECOVERYPROCESS_H

#include <string>
#include <vector>

#include "TRestEventProcess.h"

class TRestDetectorReadout;

/// \class TRestDetectorSignalRecoveryProcess
/// \brief Recovers the signals of dead channels of a TRestDetectorSignalEvent from their adjacent channels,
/// preserving the energy.
///
/// The parameters (YAML keys), the observables and an example are described in the class documentation
/// (TRestDetectorSignalRecoveryProcess.cxx).
///
/// \author Javier Galán <javier.galan@unizar.es>
/// \author Ana Quintana
/// \author JuanAn García <juanangp@unizar.es>
class TRestDetectorSignalRecoveryProcess : public TRestEventProcess {
   private:
    /// A group of consecutive dead channels between two alive channels
    struct DeadGroup {
        int left = -1;
        std::vector<int> dead;
        int right = -1;
    };

    TRestDetectorReadout* fReadout = nullptr;
    std::vector<DeadGroup> fGroups;

   public:
    /// DAQ IDs of the dead channels
    std::vector<int> fDeadChannels;

    /// Name of the readout giving the adjacent channels (empty: the data readout of the manager)
    std::string fReadoutName = "";

    /// \brief Default constructor (no configuration).
    TRestDetectorSignalRecoveryProcess();
    /// \brief Builds the process from an in-memory YAML section (LoadConfig).
    TRestDetectorSignalRecoveryProcess(const std::string& instanceName, const YAML::Node& node);
    /// \brief Builds the process from the section sectionName of a YAML file (LoadConfig).
    TRestDetectorSignalRecoveryProcess(const std::string& fileName, const std::string& sectionName);

    /// \brief Reads the parameters from the YAML node.
    void LoadConfig() override;
    /// \brief Configuration version 2: `channelIds` renamed `deadChannels` (3.3.0).
    int GetConfigVersion() const override { return 2; }
    /// \brief Renames `channelIds` of a configuration of version 1.
    void UpgradeConfig(YAML::Node& node, int version) const override;
    /// \brief Gets the readout and builds the groups of consecutive dead channels with their neighbours.
    void InitProcess() override;
    /// \brief Replaces the signals of the dead channels by the ones recovered from their neighbours.
    /// \return Always true.
    bool ProcessEvent(const TRestEvent& input, TRestEvent& output) override;
    /// \brief Nothing to do at the end of the processing.
    void EndProcess() override {}

    /// \brief Input event type, "TRestDetectorSignalEvent".
    std::string GetInputEvent() const override { return "TRestDetectorSignalEvent"; }
    /// \brief Output event type, "TRestDetectorSignalEvent".
    std::string GetOutputEvent() const override { return "TRestDetectorSignalEvent"; }
    /// \brief Returns the class name, "TRestDetectorSignalRecoveryProcess".
    std::string GetClassName() const override { return "TRestDetectorSignalRecoveryProcess"; }
};

#endif
