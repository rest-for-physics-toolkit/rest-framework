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
/// Each entry of `noise` (TRestNoiseParameters) is generated in order for all the signals; the components of
/// each sample are added up as double and their sum rounded once to the nearest integer when added to the
/// sample, clamped to the short range (an ADC digitising the signal with all its noise: a sigma of
/// `amplitude` gives an rms of sqrt(amplitude^2 + 1/12) in the samples):
/// - `white`: gaussian noise of sigma `amplitude`, independent for each bin and signal.
/// - `sin` (or `sinusoidal`): a sine of period `period` bins with the same random phase for all the
///   signals of the event, and a slowly modulated random envelope of maximum `amplitude`.
/// - `shaped`: gaussian noise of rms `amplitude` filtered by the response `shapingType` of `shapingTime`
///   bins (TRestPulseShapeAnalysis::GetShapedNoise), independent for each signal: the noise of an
///   electronics whose shaper also filters its noise, correlated over the shaping time (as in the data of
///   the AGET/AFTER electronics; white noise is averaged out by the fits of the pulses, shaped noise shifts
///   their times and amplitudes).
///
/// `seed`: seed of the random generator (0, the default: a random seed). Otherwise the generator is
/// re-seeded at each event from the seed, the process name and the event and subevent IDs
/// (TRestEvent::EventSeed), so the noise does not depend on the number of threads.
///
/// No observables. Example:
/// \code
/// addNoise:
///   class: "TRestRawSignalAddNoiseProcess"
///   noise:
///     - method: "white"
///       amplitude: 15
///     - method: "sin"
///       amplitude: 100
///       period: 55
///     - method: "shaped"
///       amplitude: 5
///       shapingType: "shaperSin"
///       shapingTime: 25   # bins
///   seed: 1
/// \endcode
///
/// \author Javier Gracia
/// \author JuanAn García <juanangp@unizar.es>
class TRestRawSignalAddNoiseProcess : public TRestEventProcess {
   private:
    TRandom3 fRandom;  //!

   public:
    /// Noise components added to the signals (YAML `noise`)
    std::vector<TRestNoiseParameters> fNoiseParams;
    /// Seed of the random generator (YAML `seed`, 0: random seed)
    unsigned long fSeed = 0;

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
