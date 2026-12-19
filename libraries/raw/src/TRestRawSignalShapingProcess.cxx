/// \class TRestRawSignalShapingProcess
/// Convolves every signal of a TRestRawSignalEvent with a response kernel
/// (all widths are expressed in bins), to emulate the shaping of real electronics.
///
/// The kernel is built once in InitProcess (TRestPulseShapeAnalysis::BuildResponse); an unknown type or an
/// empty kernel throws. With a valid `baselineRange` the baseline is removed before the convolution and
/// added back; otherwise the negative samples are ignored in the convolution. The results are rounded and
/// clamped to the short range. Events without signals pass (empty). No observables.
///
/// Example:
/// \code
/// shaping:
///   class: "TRestRawSignalShapingProcess"
///   shapingType: "shaperSin"   # gaus, exponential, shaper or shaperSin
///   shapingTime: 10            # bins
///   gain: 1
///   baselineRange: [5, 55]
/// \endcode

#include "TRestRawSignalShapingProcess.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

#include "TRestPulseShapeAnalysis.h"
#include "TRestRawSignalEvent.h"
#include "TRestTools.h"

static const bool TRestRawSignalShapingProcess_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestRawSignalShapingProcess>("shapingType",
                                                    &TRestRawSignalShapingProcess::fShapingType);
    reg.RegisterField<TRestRawSignalShapingProcess>("shapingTime",
                                                    &TRestRawSignalShapingProcess::fShapingTime);
    reg.RegisterField<TRestRawSignalShapingProcess>("gain", &TRestRawSignalShapingProcess::fShapingGain);
    reg.RegisterField<TRestRawSignalShapingProcess>("baselineRange",
                                                    &TRestRawSignalShapingProcess::fBaselineRange);
    return true;
}();

namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestRawSignalShapingProcess", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestRawSignalShapingProcess>(instanceName, params);
        });
    return true;
}();
}  // namespace

TRestRawSignalShapingProcess::TRestRawSignalShapingProcess() : TRestEventProcess() {
    fName = "TRestRawSignalShapingProcess";
}

TRestRawSignalShapingProcess::TRestRawSignalShapingProcess(const std::string& instanceName,
                                                           const YAML::Node& node)
    : TRestEventProcess(instanceName, node) {
    LoadConfig();
}

TRestRawSignalShapingProcess::TRestRawSignalShapingProcess(const std::string& fileName,
                                                           const std::string& sectionName)
    : TRestEventProcess(fileName, sectionName) {
    LoadConfig();
}

void TRestRawSignalShapingProcess::LoadConfig() {
    TRestEventProcess::LoadConfig();

    UpdateParamsFromYAML<TRestRawSignalShapingProcess>(fNode);
    fShapingType =
        TRestTools::NormalizeOption("shapingType", fShapingType, TRestPulseShapeAnalysis::kShapingTypes);
    UpdateYAMLFromParams<TRestRawSignalShapingProcess>(fNode);
}

void TRestRawSignalShapingProcess::InitProcess() {
    fResponse =
        TRestPulseShapeAnalysis::BuildResponse(fShapingType, fShapingTime, fShapingGain, fResponseCenter);

    if (fResponse.empty()) {
        throw std::runtime_error("TRestRawSignalShapingProcess: cannot build the response for shapingType '" +
                                 fShapingType + "' with shapingTime " + std::to_string(fShapingTime) +
                                 ". Valid types: gaus, exponential, shaper, shaperSin; shapingTime must give "
                                 "a kernel with at least one non-null sample.");
    }
}

bool TRestRawSignalShapingProcess::ProcessEvent(const TRestEvent& input, TRestEvent& output) {
    const auto* inEvent = dynamic_cast<const TRestRawSignalEvent*>(&input);
    auto* outEvent = dynamic_cast<TRestRawSignalEvent*>(&output);
    if (!inEvent || !outEvent) {
        throw std::runtime_error("TRestRawSignalShapingProcess: input/output is not a TRestRawSignalEvent");
    }

    // An event without signals passes (empty), as in the other signal processes
    const int nSignals = inEvent->GetNumberOfSignals();
    outEvent->CopyFrom(&input);

    constexpr long kMin = std::numeric_limits<short>::min();
    constexpr long kMax = std::numeric_limits<short>::max();

    const bool useBaseline = fBaselineRange.second > fBaselineRange.first;

    for (int s = 0; s < nSignals; ++s) {
        const std::vector<short> data = inEvent->GetSignal(s).GetData();

        double baseline = 0, sigma = 0;
        std::vector<double> centered(data.begin(), data.end());
        if (useBaseline) {
            TRestPulseShapeAnalysis::GetBaselineSigma(data, fBaselineRange.first, fBaselineRange.second,
                                                      baseline, sigma);
            for (double& v : centered) v -= baseline;
        }

        std::vector<double> shaped =
            TRestPulseShapeAnalysis::Convolve(centered, fResponse, fResponseCenter, !useBaseline);
        if (useBaseline) {
            for (double& v : shaped) v += baseline;
        }

        auto& outSig = outEvent->GetSignal(s);
        const int nPoints = std::min((int)shaped.size(), outSig.GetNPoints());
        for (int b = 0; b < nPoints; ++b) {
            const short newSample = static_cast<short>(std::clamp(std::lround(shaped[b]), kMin, kMax));
            outSig.IncreaseBinBy(b, newSample - outSig.GetPoint(b));
        }
    }

    return true;
}
