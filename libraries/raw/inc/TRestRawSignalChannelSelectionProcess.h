#ifndef TRESTRAWSIGNALCHANNELSELECTIONPROCESS_H
#define TRESTRAWSIGNALCHANNELSELECTIONPROCESS_H

#include <utility>
#include <vector>

#include "TRestEventProcess.h"

class TRestRawSignalEvent;

/// \class TRestRawSignalChannelSelectionProcess
/// \brief Selects the signals (DAQ channels) of a TRestRawSignalEvent by their signal ID.
///
/// The parameters (YAML keys), the observables and an example are described in the class documentation
/// (TRestRawSignalChannelSelectionProcess.cxx).
///
/// \author Javier Galán <javier.galan@unizar.es>
/// \author JuanAn García <juanangp@unizar.es>
class TRestRawSignalChannelSelectionProcess : public TRestEventProcess {
   public:
    /// Individual signal IDs to remove.
    std::vector<int> fRemoveChannelIds;

    /// Inclusive [min, max] signal ID ranges to remove.
    std::vector<std::pair<int, int>> fRemoveChannelRange;

    /// Individual signal IDs to keep (all if no keep field is given).
    std::vector<int> fKeepChannelIds;

    /// Inclusive [min, max] signal ID ranges to keep (all if no keep field is given).
    std::vector<std::pair<int, int>> fKeepChannelRange;

    /// \brief Default constructor (keeps all the signals).
    TRestRawSignalChannelSelectionProcess();
    /// \brief Constructor from the YAML node of the process section.
    TRestRawSignalChannelSelectionProcess(const std::string& instanceName, const YAML::Node& node);
    /// \brief Constructor from a YAML file and the name of the process section.
    TRestRawSignalChannelSelectionProcess(const std::string& fileName, const std::string& sectionName);

    /// \brief Reads the keep/remove keys; an inverted range throws.
    virtual void LoadConfig() override;
    void InitProcess() override {}
    /// \brief Copies the input event and removes the signals for which IsRemoved is true; returns false
    /// (event dropped) when no signal remains.
    bool ProcessEvent(const TRestEvent& input, TRestEvent& output) override;
    void EndProcess() override {}

    std::string GetInputEvent() const override { return "TRestRawSignalEvent"; }
    std::string GetOutputEvent() const override { return "TRestRawSignalEvent"; }
    std::string GetClassName() const override { return "TRestRawSignalChannelSelectionProcess"; }

    /// \brief True if `signalID` is in fRemoveChannelIds or inside any fRemoveChannelRange (even if it is
    /// kept), or keep fields are given and it is not in them.
    bool IsRemoved(int signalID) const;
};

#endif
