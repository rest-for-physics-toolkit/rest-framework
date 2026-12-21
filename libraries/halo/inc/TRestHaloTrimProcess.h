#ifndef TRESTHALOTRIMPROCESS_H
#define TRESTHALOTRIMPROCESS_H

#include <utility>

#include "TRestEventProcess.h"
#include "TRestSystemOfUnits.h"

/// \class TRestHaloTrimProcess
/// \brief Keeps the region of interest of the spectra of a haloscope: removes `trimBins` bins at each end
/// of the spectrum and then, if `frequencyRange` is given, the bins out of it.
///
/// The tails of the spectra (the edges of the band of the receiver) are not used by the analysis: trimming
/// them saves disk space and makes the fits of the central region easier. A spectrum left without bins is
/// rejected (with a warning). The values and their unit are not changed (legacy halolib also converted
/// V_RMS to W here: the conversion is now done when the spectra are read, TRestHaloGraphToEventProcess).
/// `uncertainties: stdDev` sets the uncertainty of every bin to the standard deviation of the values of
/// the bins kept (the weights of TRestHaloCombine; without the edges of the band, which
/// TRestHaloGraphToEventProcess would include); empty (default), the uncertainties are trimmed as the
/// values. No observables.
///
/// \code{.yaml}
/// trim:
///   class: "TRestHaloTrimProcess"
///   trimBins: 8000                            # removed at each end
///   frequencyRange: [8.40 GHz, 8.41 GHz]      # optional, kept (both included)
///   uncertainties: "stdDev"                   # optional, from the bins kept
/// \endcode
///
/// \author Sophia
/// \author Cristina Margalejo
/// \author JuanAn García <juanangp@unizar.es>
class TRestHaloTrimProcess : public TRestEventProcess {
   public:
    /// Bins removed at each end of the spectrum (YAML `trimBins`)
    int fTrimBins = 0;
    /// Frequencies kept, MHz (YAML `frequencyRange`; not used if the second is not larger than the first)
    TRestPairWithUnits<REST_Units::Frequency> fFrequencyRange = {0, 0};
    /// Uncertainties after trimming (YAML `uncertainties`): "" (those of the input, trimmed) or "stdDev"
    std::string fUncertainties = "";

    /// \brief Default constructor (no configuration).
    TRestHaloTrimProcess();
    /// \brief Constructor from the YAML node of the process section.
    TRestHaloTrimProcess(const std::string& instanceName, const YAML::Node& node);
    /// \brief Constructor from a YAML file and the name of the process section.
    TRestHaloTrimProcess(const std::string& fileName, const std::string& sectionName);

    /// \brief Reads `trimBins`, `frequencyRange` and `uncertainties`; throws for negative trimBins or other
    /// uncertainties than "" and "stdDev".
    void LoadConfig() override;
    void InitProcess() override {}
    /// \brief Copies the input spectrum and trims it; false if no bin is left.
    bool ProcessEvent(const TRestEvent& input, TRestEvent& output) override;

    std::string GetInputEvent() const override { return "TRestHaloEvent"; }
    std::string GetOutputEvent() const override { return "TRestHaloEvent"; }
    std::string GetClassName() const override { return "TRestHaloTrimProcess"; }
};

#endif
