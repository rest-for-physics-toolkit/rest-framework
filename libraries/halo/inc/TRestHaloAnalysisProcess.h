#ifndef TRESTHALOANALYSISPROCESS_H
#define TRESTHALOANALYSISPROCESS_H

#include <utility>

#include "TRestEventProcess.h"
#include "TRestSystemOfUnits.h"

/// \class TRestHaloAnalysisProcess
/// \brief Observables of each spectrum of a haloscope (TRestHaloEvent), to follow the stability of the
/// data taking with the analysis tree, the cuts, the plots and the datasets of REST. The event is not
/// changed.
///
/// The statistics are computed over the bins in `frequencyRange` (MHz, both included), or over the whole
/// spectrum if it is not given; the values are in the unit of the event (W or V_RMS) and the frequencies
/// in MHz.
///
/// | Observable | Description |
/// |---|---|
/// | NBins | Bins of the spectrum |
/// | StartFrequency, EndFrequency, CenterFrequency | First and last bin, and their middle |
/// | FrequencyStep | Step between bins |
/// | NBinsInRange | Bins used for the statistics (those in frequencyRange) |
/// | Mean, StdDev | Mean and sample standard deviation of the values |
/// | Min, Max | Smallest and largest value |
/// | MaxFrequency | Frequency of the largest value |
/// | MaxExcess | (Max - Mean) / StdDev, the largest excess in standard deviations |
/// | Sum | Sum of the values |
/// | MeanUncertainty | Mean of the uncertainties (0 without uncertainties) |
///
/// Without bins in the range all the observables are 0 but NBins and the frequencies.
///
/// \code{.yaml}
/// haloAna:
///   class: "TRestHaloAnalysisProcess"
///   frequencyRange: [8.40 GHz, 8.41 GHz]      # optional
///   observables: ["all"]
/// \endcode
///
/// \author JuanAn García <juanangp@unizar.es>
class TRestHaloAnalysisProcess : public TRestEventProcess {
   private:
    /// Observables of the current event
    struct Observables {
        int NBins = 0;
        double StartFrequency = 0;
        double EndFrequency = 0;
        double CenterFrequency = 0;
        double FrequencyStep = 0;
        int NBinsInRange = 0;
        double Mean = 0;
        double StdDev = 0;
        double Min = 0;
        double Max = 0;
        double MaxFrequency = 0;
        double MaxExcess = 0;
        double Sum = 0;
        double MeanUncertainty = 0;
    };
    Observables fObs;

   public:
    /// Frequencies of the statistics, MHz (YAML `frequencyRange`; the whole spectrum if the second is not
    /// larger than the first)
    std::pair<TRestWithUnits, TRestWithUnits> fFrequencyRange = {0, 0};

    /// \brief Default constructor (no configuration).
    TRestHaloAnalysisProcess();
    /// \brief Constructor from the YAML node of the process section.
    TRestHaloAnalysisProcess(const std::string& instanceName, const YAML::Node& node);
    /// \brief Constructor from a YAML file and the name of the process section.
    TRestHaloAnalysisProcess(const std::string& fileName, const std::string& sectionName);

    /// \brief Reads `frequencyRange`.
    void LoadConfig() override;
    /// \brief Registers the observables.
    void InitProcess() override;
    /// \brief Copies the input event and computes its observables.
    bool ProcessEvent(const TRestEvent& input, TRestEvent& output) override;

    std::string GetInputEvent() const override { return "TRestHaloEvent"; }
    std::string GetOutputEvent() const override { return "TRestHaloEvent"; }
    std::string GetClassName() const override { return "TRestHaloAnalysisProcess"; }
};

#endif
