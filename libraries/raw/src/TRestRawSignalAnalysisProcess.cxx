#include "TRestRawSignalAnalysisProcess.h"

#include <limits>

#include "TRestPulseShapeAnalysis.h"
#include "TRestRawSignalEvent.h"
#include "TRestRun.h"
#include "TRestTools.h"

using namespace std;
using namespace TRestPulseShapeAnalysis;

static const bool TRestRawSignalAnalysisProcess_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    TRestRawPulseParameters::RegisterFields<TRestRawSignalAnalysisProcess>(
        &TRestRawSignalAnalysisProcess::fPulse);
    reg.RegisterField<TRestRawSignalAnalysisProcess>("maxOption", &TRestRawSignalAnalysisProcess::fMaxOption);

    return true;
}();

// Registration in MetadataClassRegistry
namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestRawSignalAnalysisProcess", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestRawSignalAnalysisProcess>(instanceName, params);
        });
    return true;
}();
}  // namespace

/// \brief Default constructor for raw signal analysis processing.
TRestRawSignalAnalysisProcess::TRestRawSignalAnalysisProcess() : TRestEventProcess() {
    fName = "TRestRawSignalAnalysisProcess";
}

/// \brief Constructor from an in-memory YAML node.
TRestRawSignalAnalysisProcess::TRestRawSignalAnalysisProcess(const std::string& instanceName,
                                                             const YAML::Node& node)
    : TRestEventProcess(instanceName, node) {
    LoadConfig();
}

/// \brief Constructor from a file and YAML section name.
TRestRawSignalAnalysisProcess::TRestRawSignalAnalysisProcess(const std::string& fileName,
                                                             const std::string& sectionName)
    : TRestEventProcess(fileName, sectionName) {
    LoadConfig();
}

/// \brief Loads process parameters and synchronizes resolved values back to YAML.
void TRestRawSignalAnalysisProcess::LoadConfig() {
    TRestEventProcess::LoadConfig();

    UpdateParamsFromYAML<TRestRawSignalAnalysisProcess>(fNode);
    fPulse.Normalize();
    fMaxOption = TRestTools::NormalizeOption("maxOption", fMaxOption, kMaxOptions);
    // Sync resolved parameters to the node
    UpdateYAMLFromParams<TRestRawSignalAnalysisProcess>(fNode);
}

/// \brief Registers all event observables produced by this process.
void TRestRawSignalAnalysisProcess::InitProcess() {
    RegisterObservable("SignalsID", fObs.SignalsID);
    RegisterObservable("Baseline", fObs.Baseline);
    RegisterObservable("BaselineSigma", fObs.BaselineSigma);
    RegisterObservable("AmpSgnMaxMethod", fObs.AmpSgnMaxMethod);
    RegisterObservable("AmpSgnIntMethod", fObs.AmpSgnIntMethod);
    RegisterObservable("RiseTime", fObs.RiseTime);
    RegisterObservable("RiseSlope", fObs.RiseSlope);
    RegisterObservable("PeakTime", fObs.PeakTime);
    RegisterObservable("Width", fObs.Width);
    RegisterObservable("PointsOverThr", fObs.PointsOverThr);
    RegisterObservable("Saturated", fObs.Saturated);

    RegisterObservable("BaselineAvg", fObs.BaselineAvg);
    RegisterObservable("BaselineSigmaAvg", fObs.BaselineSigmaAvg);
    RegisterObservable("TimeBinLength", fObs.TimeBinLength);
    RegisterObservable("NSignals", fObs.NSignals);
    RegisterObservable("NGoodSignals", fObs.NGoodSignals);
    RegisterObservable("FullIntegralSum", fObs.FullIntegralSum);
    RegisterObservable("ThresholdIntegralSum", fObs.ThresholdIntegralSum);

    RegisterObservable("RiseSlopeAvg", fObs.RiseSlopeAvg);
    RegisterObservable("SlopeIntegral", fObs.SlopeIntegral);
    RegisterObservable("RateOfChangeAvg", fObs.RateOfChangeAvg);
    RegisterObservable("RiseTimeAvg", fObs.RiseTimeAvg);
    RegisterObservable("MaxIntegral", fObs.MaxIntegral);
    RegisterObservable("IntegralBalance", fObs.IntegralBalance);
    RegisterObservable("AmplitudeIntegralRatio", fObs.AmplitudeIntegralRatio);
    RegisterObservable("MinPeakAmplitude", fObs.MinPeakAmplitude);
    RegisterObservable("MaxPeakAmplitude", fObs.MaxPeakAmplitude);
    RegisterObservable("PeakAmplitudeIntegral", fObs.PeakAmplitudeIntegral);
    RegisterObservable("MinEventValue", fObs.MinEventValue);
    RegisterObservable("AmplitudeRatio", fObs.AmplitudeRatio);
    RegisterObservable("MaxPeakTime", fObs.MaxPeakTime);
    RegisterObservable("MinPeakTime", fObs.MinPeakTime);
    RegisterObservable("MaxPeakTimeDelay", fObs.MaxPeakTimeDelay);
    RegisterObservable("AveragePeakTime", fObs.AveragePeakTime);
    RegisterObservable("AmplitudeAvg", fObs.AmplitudeAvg);
    RegisterObservable("IntegralAvg", fObs.IntegralAvg);
    RegisterObservable("WidthAvg", fObs.WidthAvg);
    RegisterObservable("PointsOverThrAvg", fObs.PointsOverThrAvg);
}

/// \brief Computes per-signal and event-level pulse-shape observables for one event.
bool TRestRawSignalAnalysisProcess::ProcessEvent(const TRestEvent& input, TRestEvent& output) {
    output.CopyFrom(&input);

    auto* sigEvent = dynamic_cast<TRestRawSignalEvent*>(&output);
    if (!sigEvent) {
        throw std::runtime_error("TRestRawSignalAnalysisProcess: output is not a TRestRawSignalEvent");
    }

    // Reset observable values
    fObs.clear();
    const auto thrParams = fPulse.GetThresholds();

    fObs.MaxPeakAmplitude = 0.0;
    fObs.MinPeakAmplitude = std::numeric_limits<double>::max();
    fObs.MinEventValue = std::numeric_limits<double>::max();

    fObs.MinPeakTime = std::numeric_limits<double>::max();
    fObs.MaxPeakTime = 0.0;
    fObs.AveragePeakTime = 0.0;

    // A signal is considered "good" (legacy criterion) when it has at least 2 points over threshold
    constexpr size_t kMinGoodPoints = 2;

    for (int s = 0; s < sigEvent->GetNumberOfSignals(); s++) {
        const auto& signal = sigEvent->GetSignal(s);
        const int sID = signal.GetSignalID();

        double baseline, baselineSigma;
        auto data = CalculateBaselineAndSigma(signal.GetData(), fPulse.fBaselineRange.first,
                                              fPulse.fBaselineRange.second, baseline, baselineSigma,
                                              fPulse.fBaselineOption);

        // GetPointsOverThreshold clamps the range to the signal length: use a per-signal copy
        auto range = fPulse.fIntegralRange;
        auto pointsOverThr = GetPointsOverThreshold(data, range, thrParams, fPulse.fPointsOverThreshold,
                                                    fPulse.fNPointsFlat, baselineSigma);
        const bool good = pointsOverThr.size() >= kMinGoodPoints;

        fObs.NSignals++;
        if (good) fObs.NGoodSignals++;

        double thrIntegral = 0;
        for (const auto& [bin, value] : pointsOverThr) {
            thrIntegral += value;
        }

        // Neutral values when there are no points over threshold
        std::pair<double, double> maxPeak{0., 0.};
        std::pair<double, double> minVal{0., 0.};
        if (!pointsOverThr.empty()) {
            const std::string title = "Signal ID: " + std::to_string(sID);
            auto sGraph = GetGraphPair(pointsOverThr, title);
            maxPeak = GetMax(sGraph, fMaxOption);
            minVal = GetMin(sGraph);
            // A fit-based maximum can fall outside the signal: treat it as invalid
            if (maxPeak.first < 0 || maxPeak.first >= signal.GetNPoints()) maxPeak = {0., 0.};
        }
        const auto riseTime = GetRiseTime(pointsOverThr);
        const auto riseSlope = GetRiseSlope(pointsOverThr);
        const bool saturated = signal.IsADCSaturation();
        // Full width at half maximum of the baseline-subtracted pulse, in bins
        const double width = pointsOverThr.empty() ? 0. : GetMaxPeakWidth(data);

        fObs.SignalsID.push_back(sID);
        fObs.Baseline.push_back(baseline);
        fObs.BaselineSigma.push_back(baselineSigma);
        fObs.AmpSgnMaxMethod.push_back(maxPeak.second);
        fObs.PeakTime.push_back(maxPeak.first);
        fObs.Width.push_back(width);
        fObs.AmpSgnIntMethod.push_back(thrIntegral);
        fObs.RiseTime.push_back(riseTime);
        fObs.RiseSlope.push_back(riseSlope);
        fObs.PointsOverThr.push_back(pointsOverThr.size());
        fObs.Saturated.push_back(saturated);

        if (good) {
            fObs.FullIntegralSum += GetIntegral(data, range.first, range.second);
            fObs.ThresholdIntegralSum += thrIntegral;
            fObs.MaxIntegral += maxPeak.second;
            fObs.SlopeIntegral += GetSlopeIntegral(pointsOverThr);
            if (maxPeak.second > fObs.MaxPeakAmplitude) fObs.MaxPeakAmplitude = maxPeak.second;
            if (maxPeak.second < fObs.MinPeakAmplitude) fObs.MinPeakAmplitude = maxPeak.second;

            fObs.AveragePeakTime += maxPeak.first;
            if (maxPeak.first < fObs.MinPeakTime) fObs.MinPeakTime = maxPeak.first;
            if (maxPeak.first > fObs.MaxPeakTime) fObs.MaxPeakTime = maxPeak.first;
            if (minVal.second < fObs.MinEventValue) {
                fObs.MinEventValue = minVal.second;
            }
        }
    }

    if (fObs.NSignals <= 0) {
        // Empty event: do not leave the accumulation sentinels (DBL_MAX) in the observables
        fObs.MinPeakAmplitude = 0.0;
        fObs.MinEventValue = 0.0;
        fObs.MinPeakTime = 0.0;
        return true;
    }
    fObs.BaselineAvg = std::accumulate(fObs.Baseline.begin(), fObs.Baseline.end(), 0.0) / fObs.NSignals;
    fObs.BaselineSigmaAvg =
        std::accumulate(fObs.BaselineSigma.begin(), fObs.BaselineSigma.end(), 0.0) / fObs.NSignals;

    auto calcAvgOverThr = [](const auto& data, const std::vector<int>& pointsThr,
                             size_t minPoints) -> double {
        if (data.size() != pointsThr.size()) return 0.0;
        double sum = 0.0;
        int count = 0;
        for (size_t i = 0; i < data.size(); ++i) {
            if ((size_t)pointsThr[i] >= minPoints) {
                sum += data[i];
                count++;
            }
        }
        return (count > 0) ? (sum / count) : 0.0;
    };

    fObs.RiseSlopeAvg = calcAvgOverThr(fObs.RiseSlope, fObs.PointsOverThr, kMinGoodPoints);
    fObs.RiseTimeAvg = calcAvgOverThr(fObs.RiseTime, fObs.PointsOverThr, kMinGoodPoints);
    fObs.AmplitudeAvg = calcAvgOverThr(fObs.AmpSgnMaxMethod, fObs.PointsOverThr, kMinGoodPoints);
    fObs.IntegralAvg = calcAvgOverThr(fObs.AmpSgnIntMethod, fObs.PointsOverThr, kMinGoodPoints);
    fObs.WidthAvg = calcAvgOverThr(fObs.Width, fObs.PointsOverThr, kMinGoodPoints);
    fObs.PointsOverThrAvg = calcAvgOverThr(fObs.PointsOverThr, fObs.PointsOverThr, kMinGoodPoints);
    fObs.TimeBinLength = sigEvent->GetSignal(0).GetNPoints();
    fObs.RateOfChangeAvg = (fObs.SlopeIntegral != 0) ? fObs.RiseSlopeAvg / fObs.SlopeIntegral : 0.0;
    const double integralTotal = fObs.FullIntegralSum + fObs.ThresholdIntegralSum;
    fObs.IntegralBalance =
        (integralTotal != 0) ? (fObs.FullIntegralSum - fObs.ThresholdIntegralSum) / integralTotal : 0.0;

    if (fObs.MaxIntegral > 0) fObs.AmplitudeIntegralRatio = fObs.ThresholdIntegralSum / fObs.MaxIntegral;
    if (fObs.MaxPeakAmplitude > 0) fObs.AmplitudeRatio = fObs.MaxIntegral / fObs.MaxPeakAmplitude;
    fObs.PeakAmplitudeIntegral = fObs.MaxIntegral;

    if (fObs.NGoodSignals > 0) {
        fObs.AveragePeakTime /= fObs.NGoodSignals;
        fObs.MaxPeakTimeDelay = fObs.MaxPeakTime - fObs.MinPeakTime;
    } else {
        fObs.MinPeakAmplitude = 0.0;
        fObs.MinEventValue = 0.0;
        fObs.MinPeakTime = 0.0;
    }

    return true;
}

/// \brief Finalization hook for the analysis process.
void TRestRawSignalAnalysisProcess::EndProcess() {}
