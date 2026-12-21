#ifndef TRESTHALOGRAPHTOEVENTPROCESS_H
#define TRESTHALOGRAPHTOEVENTPROCESS_H

#include <string>
#include <vector>

#include "TRestEventProcess.h"
#include "TRestHaloEvent.h"

class TFile;
class TGraph;

/// \class TRestHaloGraphToEventProcess
/// \brief Reads the spectra of a haloscope stored as TGraph objects (frequency, value) in a ROOT file
/// (legacy processor.py of halolib) and writes each one as a TRestHaloEvent.
///
/// The input file is the `inputFileName` of the TRestRun. Its graphs whose name starts with
/// `graphPrefix` are read in the order of the number after the prefix (e.g. SpectrumSumFile_0,
/// SpectrumSumFile_1, ...; by name if it is not a number, or with a warning if it is out of the range of
/// int or repeated, e.g. _007 and _7): the event ID is that number (or the order) and
/// the subevent tag the name of the graph. A graph with error bars (TGraphErrors) gives the uncertainties.
///
/// - The x values are frequencies in `frequencyUnits` (Hz by default), uniformly spaced (it throws
///   otherwise); the step is (last - first) / (bins - 1).
/// - The y values are in `inputUnit` (V_RMS or W) and are converted to `outputUnit` with P = V_RMS^2 / R,
///   R = `impedance` (ohm). The legacy halolib wrote 8 V_RMS^2 (the peak-to-peak voltage squared) as
///   "W": `impedance: 0.125` gives those values.
/// - `uncertainties`: "graph" (the error bars of a TGraphErrors, none for a TGraph) or "stdDev" (every
///   bin the standard deviation of the values of its spectrum, as the StdDev of the legacy metadata),
///   needed to combine spectra (TRestHaloCombine). The standard deviation of the whole spectrum includes
///   the edges of the band of the receiver: with TRestHaloTrimProcess, `uncertainties: stdDev` there
///   computes it from the bins kept.
///
/// The spectra have no time: the event time is the start time of the run (`startTime` of the TRestRun)
/// plus the order of the spectrum times the `integrationTime` of the TRestHaloMetadata of the manager (if
/// there is one and it is positive), which also sets the end time of the run. No observables (see
/// TRestHaloAnalysisProcess).
///
/// \code{.yaml}
/// graphToHalo:
///   class: "TRestHaloGraphToEventProcess"
///   graphPrefix: "SpectrumSumFile_"
///   frequencyUnits: "Hz"
///   inputUnit: "V_RMS"
///   outputUnit: "W"
///   impedance: 50                # ohm
///   uncertainties: "graph"       # graph or stdDev
/// \endcode
///
/// \author Sophia
/// \author Cristina Margalejo
/// \author JuanAn García <juanangp@unizar.es>
class TRestHaloGraphToEventProcess : public TRestEventProcess {
   private:
    TFile* fInputFile = nullptr;
    /// Names of the graphs to read, in order, and the event ID of each one
    std::vector<std::string> fGraphNames;
    std::vector<int> fGraphIDs;
    size_t fNextGraph = 0;

    double fFrequencyFactor = 1e-6;  ///< frequencyUnits to MHz (Hz by default)
    TRestHaloEvent::EValueUnit fInputUnit = TRestHaloEvent::V_RMS;
    TRestHaloEvent::EValueUnit fOutputUnit = TRestHaloEvent::W;
    double fIntegrationTime = 0;  ///< Seconds per spectrum (TRestHaloMetadata), 0 if none
    double fStartTime = 0;        ///< Start time of the run (s)

   public:
    /// Prefix of the names of the graphs read (YAML `graphPrefix`)
    std::string fGraphPrefix = "SpectrumSumFile_";
    /// Units of the x values of the graphs (YAML `frequencyUnits`)
    std::string fFrequencyUnits = "Hz";
    /// Unit of the y values of the graphs, V_RMS or W (YAML `inputUnit`)
    std::string fInputUnitName = "V_RMS";
    /// Unit of the values of the events, V_RMS or W (YAML `outputUnit`)
    std::string fOutputUnitName = "W";
    /// Impedance of the receiver for the conversion between V_RMS and W, ohm (YAML `impedance`)
    double fImpedance = 50;
    /// Uncertainties of the events: graph or stdDev (YAML `uncertainties`)
    std::string fUncertainties = "graph";

    /// \brief Default constructor (no configuration).
    TRestHaloGraphToEventProcess();
    /// \brief Constructor from the YAML node of the process section.
    TRestHaloGraphToEventProcess(const std::string& instanceName, const YAML::Node& node);
    /// \brief Constructor from a YAML file and the name of the process section.
    TRestHaloGraphToEventProcess(const std::string& fileName, const std::string& sectionName);
    ~TRestHaloGraphToEventProcess() override;

    /// \brief Reads the keys; throws for unknown units or uncertainties, or an impedance not positive.
    void LoadConfig() override;
    /// \brief Opens the input file, lists its graphs and takes the integration time of the TRestHaloMetadata.
    void InitProcess() override;
    /// \brief Converts the next graph into a TRestHaloEvent (false after the last one).
    bool ProcessEvent(const TRestEvent& input, TRestEvent& output) override;
    /// \brief Sets the end time of the run (with an integration time) and closes the input file.
    void EndProcess() override;

    /// \brief Number of graphs read (-1 before InitProcess).
    long long GetInputEventCount() const override {
        return fInputFile ? static_cast<long long>(fGraphNames.size()) : -1;
    }
    /// \brief True once all the graphs have been read.
    bool InputFinished() const override { return fInputFile && fNextGraph >= fGraphNames.size(); }

    std::string GetInputEvent() const override { return "None"; }
    std::string GetOutputEvent() const override { return "TRestHaloEvent"; }
    std::string GetClassName() const override { return "TRestHaloGraphToEventProcess"; }

    /// \brief Fills `event` with the spectrum of a graph (the conversions of the process, not the ID nor the
    /// time). Throws std::runtime_error if its frequencies are not uniformly spaced.
    void GraphToEvent(const TGraph& graph, TRestHaloEvent& event) const;
};

#endif
