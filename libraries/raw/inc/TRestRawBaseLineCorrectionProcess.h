#ifndef TRESTRAWBASELINECORRECTIONPROCESS_H
#define TRESTRAWBASELINECORRECTIONPROCESS_H

#include "TRestEventProcess.h"

/// \class TRestRawBaseLineCorrectionProcess
/// \brief Subtracts from each signal its baseline, a moving average that excludes the pulse.
///
/// The parameters (YAML keys), the observables and an example are described in the class documentation
/// (TRestRawBaseLineCorrectionProcess.cxx).
///
/// \author Konrad Altenmüller
/// \author JuanAn García <juanangp@unizar.es>
class TRestRawBaseLineCorrectionProcess : public TRestEventProcess {
   public:
    /// Number of bins of the moving average used as baseline (YAML `smoothingWindow`, at least 1)
    int fSmoothingWindow = 75;

    /// \brief Default constructor (no configuration).
    TRestRawBaseLineCorrectionProcess();
    /// \brief Constructor from the YAML node of the process section.
    TRestRawBaseLineCorrectionProcess(const std::string& instanceName, const YAML::Node& node);
    /// \brief Constructor from a YAML file and the name of the process section.
    TRestRawBaseLineCorrectionProcess(const std::string& fileName, const std::string& sectionName);

    /// \brief Reads `smoothingWindow`; throws if it is smaller than 1.
    virtual void LoadConfig() override;
    void InitProcess() override {}
    /// \brief Copies the input event and subtracts from each signal its moving-average baseline.
    bool ProcessEvent(const TRestEvent& input, TRestEvent& output) override;
    void EndProcess() override {}

    std::string GetInputEvent() const override { return "TRestRawSignalEvent"; }
    std::string GetOutputEvent() const override { return "TRestRawSignalEvent"; }
    std::string GetClassName() const override { return "TRestRawBaseLineCorrectionProcess"; }
};

#endif
