#ifndef TRESTHALOMETADATA_H
#define TRESTHALOMETADATA_H

#include <string>

#include "TRestMetadata.h"
#include "TRestSystemOfUnits.h"

/// \class TRestHaloMetadata
/// \brief Settings of the acquisition of a haloscope run (e.g. RADES), a section of the restManager
/// configuration stored in the output file.
///
/// All the keys are optional (0, false or empty by default). The run itself (number, tag, experiment,
/// description, start and end) is the TRestRun; the number of spectra and of bins, the unit of the values
/// and the uncertainties are in the events (TRestHaloEvent) and the observables of
/// TRestHaloAnalysisProcess. `integrationTime` gives the time of each spectrum in
/// TRestHaloGraphToEventProcess.
///
/// \code{.yaml}
/// halo:
///   class: "TRestHaloMetadata"
///   integrationTime: 3600 s      # time of each spectrum
///   framesPerSpectrum: 100       # FFT frames averaged in a spectrum
///   resolutionBandwidth: 1 Hz    # of the spectrum analyser
///   referencePower: -20          # dBm
///   preamplifier: true
///   centerFrequency: 8.4 GHz
///   attenuation: 10              # dB
///   calibrationFile: "cal_2026-06-05.root"
///   savitzkyGolay: "window=51, order=3"   # parameters of the baseline filter of the analysis
/// \endcode
///
/// \author Sophia
/// \author Cristina Margalejo
/// \author JuanAn García <juanangp@unizar.es>
class TRestHaloMetadata : public TRestMetadata {
   public:
    /// Time of each spectrum (YAML `integrationTime`, us)
    TRestWithUnits<REST_Units::Time> fIntegrationTime = 0;
    /// FFT frames averaged in a spectrum (YAML `framesPerSpectrum`)
    int fFramesPerSpectrum = 0;
    /// Resolution bandwidth of the spectrum analyser (YAML `resolutionBandwidth`, MHz)
    TRestWithUnits<REST_Units::Frequency> fResolutionBandwidth = 0;
    /// Reference power (YAML `referencePower`, dBm)
    double fReferencePower = 0;
    /// Whether the preamplifier was on (YAML `preamplifier`)
    bool fPreamplifier = false;
    /// Center frequency of the acquisition (YAML `centerFrequency`, MHz)
    TRestWithUnits<REST_Units::Frequency> fCenterFrequency = 0;
    /// Attenuation (YAML `attenuation`, dB)
    double fAttenuation = 0;
    /// Calibration file of the run (YAML `calibrationFile`)
    std::string fCalibrationFile = "";
    /// Parameters of the Savitzky-Golay filter of the analysis (YAML `savitzkyGolay`, free text)
    std::string fSavitzkyGolay = "";

    /// \brief Default constructor (no configuration).
    TRestHaloMetadata();
    /// \brief Constructor from the YAML node of the section.
    TRestHaloMetadata(const std::string& instanceName, const YAML::Node& node);
    /// \brief Constructor from a YAML file and the name of the section.
    TRestHaloMetadata(const std::string& fileName, const std::string& sectionName);

    /// \brief Reads the registered keys; throws for a negative time, number of frames or bandwidth.
    void LoadConfig() override;
    void Initialize() override {}
    /// \brief Prints the settings of the acquisition.
    void PrintMetadata() const override;
    std::string GetClassName() const override { return "TRestHaloMetadata"; }

    /// \brief Time of each spectrum in seconds.
    double GetIntegrationTimeSeconds() const { return fIntegrationTime / 1e6; }
};

#endif
