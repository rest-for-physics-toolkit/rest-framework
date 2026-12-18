#ifndef TRESTRAWSIGNALADDNOISPROCESS_H
#define TRESTRAWSIGNALADDNOISPROCESS_H

#include <vector>

#include "TRandom3.h"
#include "TRestEventProcess.h"
#include "TRestMetadata.h"
class TRestRawSignalEvent;

/// \class TRestNoiseParameters
/// \brief One noise component of TRestRawSignalAddNoiseProcess (an entry of its `noise` list).
///
/// YAML keys: `method` ("white", "sin" or "sinusoidal", "shaped"), `amplitude`, `period` (sin) and
/// `shapingType`, `shapingTime` (shaped).
class TRestNoiseParameters : public TRestMetadata {
   public:
    /// Sigma of the white and of the shaped noise, or maximum amplitude of the sinusoidal noise (ADC units)
    double fNoiseAmplitude = 10;  // ADC/Energy units
    /// Period of the sinusoidal noise in bins (not necessarily an integer), not used by the other methods
    double fNoisePeriod = 50;  // index units

    /// Noise method: "white" (gaussian), "sin"/"sinusoidal" or "shaped"
    std::string fNoiseMethod = "white";

    /// Response of the shaped noise (TRestPulseShapeAnalysis::kShapingTypes): gaus, exponential, shaper or
    /// shaperSin
    std::string fShapingType = "shaperSin";
    /// Shaping time of the shaped noise in bins (as TRestRawSignalShapingProcess), > 0 for it
    double fShapingTime = 0;

    /// Response of the shaped noise, built by LoadConfig
    std::vector<double> fResponse;  //!

    /// \brief Default constructor (white noise of amplitude 10).
    TRestNoiseParameters();
    /// \brief Constructor from the YAML node of one `noise` entry.
    TRestNoiseParameters(const std::string& name, const YAML::Node& node);
    /// \brief Reads the keys and validates `method`.
    void LoadConfig() override;
    void Initialize() override {}
    std::string GetClassName() const override { return "TRestNoiseParameters"; }
};

/// \class TRestRawSignalAddNoiseProcess
/// \brief Adds simulated electronic noise to every signal of a TRestRawSignalEvent.
///
/// The parameters (YAML keys), the observables and an example are described in the class documentation
/// (TRestRawSignalAddNoiseProcess.cxx).
///
/// \author Javier Gracia
/// \author JuanAn García <juanangp@unizar.es>
class TRestRawSignalAddNoiseProcess : public TRestEventProcess {
   private:
   public:
    /// Noise components added to the signals (YAML `noise`)
    std::vector<TRestNoiseParameters> fNoiseParams;

    /// \brief Default constructor (no noise).
    TRestRawSignalAddNoiseProcess();
    /// \brief Constructor from the YAML node of the process section.
    TRestRawSignalAddNoiseProcess(const std::string& instanceName, const YAML::Node& node);
    /// \brief Constructor from a YAML file and the name of the process section.
    TRestRawSignalAddNoiseProcess(const std::string& fileName, const std::string& sectionName);

    /// \brief Reads the `noise` list.
    virtual void LoadConfig() override;
    /// \brief Seeds the random generator (`seed`, 0: random).
    void InitProcess() override;
    /// \brief Copies the input event and adds each noise component to all its signals.
    bool ProcessEvent(const TRestEvent& input, TRestEvent& output) override;
    void EndProcess() override {}

    std::string GetInputEvent() const override { return "TRestRawSignalEvent"; }
    std::string GetOutputEvent() const override { return "TRestRawSignalEvent"; }

    std::string GetClassName() const override { return "TRestRawSignalAddNoiseProcess"; }
};

#endif
