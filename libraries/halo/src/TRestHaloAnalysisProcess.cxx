#include "TRestHaloAnalysisProcess.h"

#include <cmath>
#include <stdexcept>

#include "TRestHaloEvent.h"

static const bool TRestHaloAnalysisProcess_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestHaloAnalysisProcess>("frequencyRange", &TRestHaloAnalysisProcess::fFrequencyRange);
    return true;
}();

namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestHaloAnalysisProcess", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestHaloAnalysisProcess>(instanceName, params);
        });
    return true;
}();
}  // namespace

TRestHaloAnalysisProcess::TRestHaloAnalysisProcess() : TRestEventProcess() {
    fName = "TRestHaloAnalysisProcess";
}

TRestHaloAnalysisProcess::TRestHaloAnalysisProcess(const std::string& instanceName, const YAML::Node& node)
    : TRestEventProcess(instanceName, node) {
    LoadConfig();
}

TRestHaloAnalysisProcess::TRestHaloAnalysisProcess(const std::string& fileName,
                                                   const std::string& sectionName)
    : TRestEventProcess(fileName, sectionName) {
    LoadConfig();
}

void TRestHaloAnalysisProcess::LoadConfig() {
    TRestEventProcess::LoadConfig();

    if (!fNode || fNode.IsNull()) {
        RESTError << "TRestHaloAnalysisProcess::LoadConfig - YAML node is missing" << RESTendl;
        return;
    }

    UpdateParamsFromYAML<TRestHaloAnalysisProcess>(fNode);
    UpdateYAMLFromParams<TRestHaloAnalysisProcess>(fNode);
}

void TRestHaloAnalysisProcess::InitProcess() {
    RegisterObservable("NBins", fObs.NBins);
    RegisterObservable("StartFrequency", fObs.StartFrequency);
    RegisterObservable("EndFrequency", fObs.EndFrequency);
    RegisterObservable("CenterFrequency", fObs.CenterFrequency);
    RegisterObservable("FrequencyStep", fObs.FrequencyStep);
    RegisterObservable("NBinsInRange", fObs.NBinsInRange);
    RegisterObservable("Mean", fObs.Mean);
    RegisterObservable("StdDev", fObs.StdDev);
    RegisterObservable("Min", fObs.Min);
    RegisterObservable("Max", fObs.Max);
    RegisterObservable("MaxFrequency", fObs.MaxFrequency);
    RegisterObservable("MaxExcess", fObs.MaxExcess);
    RegisterObservable("Sum", fObs.Sum);
    RegisterObservable("MeanUncertainty", fObs.MeanUncertainty);
}

bool TRestHaloAnalysisProcess::ProcessEvent(const TRestEvent& input, TRestEvent& output) {
    output.CopyFrom(&input);
    const auto* event = dynamic_cast<const TRestHaloEvent*>(&output);
    if (!event) throw std::runtime_error("TRestHaloAnalysisProcess: output is not a TRestHaloEvent");

    fObs = Observables();
    const auto& values = event->GetValues();
    const auto& uncertainties = event->GetUncertainties();
    fObs.NBins = static_cast<int>(values.size());
    fObs.StartFrequency = event->GetStartFrequency();
    fObs.EndFrequency = event->GetEndFrequency();
    fObs.CenterFrequency = event->GetCenterFrequency();
    fObs.FrequencyStep = event->GetFrequencyStep();

    const double low = fFrequencyRange.first, high = fFrequencyRange.second;
    const bool useRange = high > low;
    // Tolerance of the range for the rounding of the frequencies of the bins
    const double tolerance = 1e-6 * event->GetFrequencyStep();

    double sum = 0, sum2 = 0, sumUncertainty = 0;
    int n = 0;
    for (size_t i = 0; i < values.size(); i++) {
        const double frequency = event->GetFrequency(i);
        if (useRange && (frequency < low - tolerance || frequency > high + tolerance)) continue;
        const double value = values[i];
        if (n == 0 || value < fObs.Min) fObs.Min = value;
        if (n == 0 || value > fObs.Max) {
            fObs.Max = value;
            fObs.MaxFrequency = frequency;
        }
        sum += value;
        if (!uncertainties.empty()) sumUncertainty += uncertainties[i];
        n++;
    }
    fObs.NBinsInRange = n;
    if (n == 0) return true;

    fObs.Sum = sum;
    fObs.Mean = sum / n;
    // Sample standard deviation from the deviations to the mean (a second pass, no cancellation)
    for (size_t i = 0; i < values.size(); i++) {
        const double frequency = event->GetFrequency(i);
        if (useRange && (frequency < low - tolerance || frequency > high + tolerance)) continue;
        sum2 += (values[i] - fObs.Mean) * (values[i] - fObs.Mean);
    }
    fObs.StdDev = n > 1 ? std::sqrt(sum2 / (n - 1)) : 0;
    fObs.MaxExcess = fObs.StdDev > 0 ? (fObs.Max - fObs.Mean) / fObs.StdDev : 0;
    fObs.MeanUncertainty = sumUncertainty / n;
    return true;
}
