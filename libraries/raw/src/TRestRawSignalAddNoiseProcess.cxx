/// \class TRestRawSignalAddNoiseProcess
/// Adds simulated electronic noise to every signal of a TRestRawSignalEvent.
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

#include "TRestRawSignalAddNoiseProcess.h"

#include <TRandom.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

#include "TRestPulseShapeAnalysis.h"
#include "TRestRawSignalEvent.h"
#include "TRestTools.h"

using namespace TRestPulseShapeAnalysis;

//
// Example
//
//    addNoise:
//      class: "TRestRawSignalAddNoiseProcess"
//      noise:
//        - method: "white"
//          amplitude: 15
//        - method: "sin"
//          amplitude: 100
//          period: 55
//        - method: "shaped"
//          amplitude: 5
//          shapingTime: 25

static const bool TRestNoiseParameters_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestNoiseParameters>("method", &TRestNoiseParameters::fNoiseMethod);
    reg.RegisterField<TRestNoiseParameters>("amplitude", &TRestNoiseParameters::fNoiseAmplitude);
    reg.RegisterField<TRestNoiseParameters>("period", &TRestNoiseParameters::fNoisePeriod);
    reg.RegisterField<TRestNoiseParameters>("shapingType", &TRestNoiseParameters::fShapingType);
    reg.RegisterField<TRestNoiseParameters>("shapingTime", &TRestNoiseParameters::fShapingTime);
    return true;
}();

TRestNoiseParameters::TRestNoiseParameters() : TRestMetadata() { fName = "TRestNoiseParameters"; }

TRestNoiseParameters::TRestNoiseParameters(const std::string& name, const YAML::Node& node)
    : TRestMetadata(name, node) {
    LoadConfig();
}

void TRestNoiseParameters::LoadConfig() {
    UpdateParamsFromYAML<TRestNoiseParameters>(fNode);
    fNoiseMethod =
        TRestTools::NormalizeOption("method", fNoiseMethod, {"white", "sin", "sinusoidal", "shaped"});
    fShapingType = TRestTools::NormalizeOption("shapingType", fShapingType, kShapingTypes);
    fResponse.clear();
    if (fNoiseMethod == "shaped") {
        if (!(fShapingTime > 0)) {
            throw std::runtime_error("TRestNoiseParameters: the shaped noise needs shapingTime > 0 (bins)");
        }
        int center = 0;  // a shift of the response does not change the noise
        fResponse = BuildResponse(fShapingType, fShapingTime, 1, center);
        if (fResponse.empty()) {
            throw std::runtime_error("TRestNoiseParameters: empty response of the shaped noise");
        }
    }
    UpdateYAMLFromParams<TRestNoiseParameters>(fNode);
}

// --- TRestRawSignalAddNoiseProcess ---

static const bool TRestRawSignalAddNoiseProcess_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestRawSignalAddNoiseProcess>("noise", &TRestRawSignalAddNoiseProcess::fNoiseParams);
    reg.RegisterField<TRestRawSignalAddNoiseProcess>("seed", &TRestRawSignalAddNoiseProcess::fSeed);
    return true;
}();

namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestRawSignalAddNoiseProcess", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestRawSignalAddNoiseProcess>(instanceName, params);
        });
    return true;
}();
}  // namespace

TRestRawSignalAddNoiseProcess::TRestRawSignalAddNoiseProcess() : TRestEventProcess() {
    fName = "TRestRawSignalAddNoiseProcess";
}

TRestRawSignalAddNoiseProcess::TRestRawSignalAddNoiseProcess(const std::string& instanceName,
                                                             const YAML::Node& node)
    : TRestEventProcess(instanceName, node) {
    LoadConfig();
}

TRestRawSignalAddNoiseProcess::TRestRawSignalAddNoiseProcess(const std::string& fileName,
                                                             const std::string& sectionName)
    : TRestEventProcess(fileName, sectionName) {
    LoadConfig();
}

void TRestRawSignalAddNoiseProcess::LoadConfig() {
    TRestEventProcess::LoadConfig();

    UpdateParamsFromYAML<TRestRawSignalAddNoiseProcess>(fNode);
    UpdateYAMLFromParams<TRestRawSignalAddNoiseProcess>(fNode);
}

void TRestRawSignalAddNoiseProcess::InitProcess() {
    // Seed 0: random seed. Otherwise re-seeded at each event in ProcessEvent
    InitRandom();
}

bool TRestRawSignalAddNoiseProcess::ProcessEvent(const TRestEvent& input, TRestEvent& output) {
    output.CopyFrom(&input);

    const auto* inEvent = dynamic_cast<const TRestRawSignalEvent*>(&input);
    auto* signalEvent = dynamic_cast<TRestRawSignalEvent*>(&output);
    if (!inEvent || !signalEvent) {
        throw std::runtime_error("TRestRawSignalAddNoiseProcess: input/output is not a TRestRawSignalEvent");
    }
    SeedRandom(*inEvent);

    // The noise components of each signal are added up as double and rounded once when added to its samples,
    // as an ADC digitises the analog signal with all its noise: rounding each component would add a variance
    // of 1/12 per component, and truncating it toward zero (a cast) narrows the noise
    const int nSignals = signalEvent->GetNumberOfSignals();
    std::vector<std::vector<double>> totalNoise(nSignals);
    for (int s = 0; s < nSignals; s++) totalNoise[s].assign(signalEvent->GetSignal(s).GetNPoints(), 0.0);
    std::vector<double> noiseData;
    for (const auto& noisePar : fNoiseParams) {
        const std::string& method = noisePar.fNoiseMethod;
        const double noiseAmp = noisePar.fNoiseAmplitude;
        // Sine: the same phase for all the signals of the event
        const bool sine = method != "white" && method != "shaped";
        const double phase = sine ? fRandom.Uniform(0.0, 2.0 * TMath::Pi()) : 0.0;
        for (int s = 0; s < nSignals; s++) {
            noiseData.resize(totalNoise[s].size());
            if (method == "white") {
                GetWhiteNoise(noiseData, noiseAmp, &fRandom);
            } else if (method == "shaped") {
                GetShapedNoise(noiseData, noiseAmp, noisePar.fResponse, &fRandom);
            } else {  // sin or sinusoidal
                GetSinNoise(noiseData, noiseAmp, noisePar.fNoisePeriod, phase, &fRandom);
            }
            for (size_t b = 0; b < noiseData.size(); b++) totalNoise[s][b] += noiseData[b];
        }
    }

    // Rounded to the nearest integer (bounded before the conversion to int: the sample is clamped to the
    // short range anyway)
    constexpr double kMaxDelta = 1 << 17;
    for (int s = 0; s < nSignals; s++) {
        auto& sig = signalEvent->GetSignal(s);
        for (size_t b = 0; b < totalNoise[s].size(); b++) {
            const double delta = std::clamp(std::round(totalNoise[s][b]), -kMaxDelta, kMaxDelta);
            sig.IncreaseBinByClamped(static_cast<int>(b), static_cast<int>(delta));
        }
    }

    return true;
}
