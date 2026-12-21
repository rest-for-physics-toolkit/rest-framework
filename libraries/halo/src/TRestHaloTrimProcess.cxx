#include "TRestHaloTrimProcess.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "TRestHaloEvent.h"

static const bool TRestHaloTrimProcess_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestHaloTrimProcess>("trimBins", &TRestHaloTrimProcess::fTrimBins);
    reg.RegisterField<TRestHaloTrimProcess>("frequencyRange", &TRestHaloTrimProcess::fFrequencyRange);
    reg.RegisterField<TRestHaloTrimProcess>("uncertainties", &TRestHaloTrimProcess::fUncertainties);
    return true;
}();

namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestHaloTrimProcess", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestHaloTrimProcess>(instanceName, params);
        });
    return true;
}();
}  // namespace

TRestHaloTrimProcess::TRestHaloTrimProcess() : TRestEventProcess() { fName = "TRestHaloTrimProcess"; }

TRestHaloTrimProcess::TRestHaloTrimProcess(const std::string& instanceName, const YAML::Node& node)
    : TRestEventProcess(instanceName, node) {
    LoadConfig();
}

TRestHaloTrimProcess::TRestHaloTrimProcess(const std::string& fileName, const std::string& sectionName)
    : TRestEventProcess(fileName, sectionName) {
    LoadConfig();
}

void TRestHaloTrimProcess::LoadConfig() {
    TRestEventProcess::LoadConfig();

    if (!fNode || fNode.IsNull()) {
        RESTError << "TRestHaloTrimProcess::LoadConfig - YAML node is missing" << RESTendl;
        return;
    }

    UpdateParamsFromYAML<TRestHaloTrimProcess>(fNode);
    if (fTrimBins < 0) throw std::runtime_error("TRestHaloTrimProcess: trimBins cannot be negative");
    if (!fUncertainties.empty() && fUncertainties != "stdDev") {
        throw std::runtime_error("TRestHaloTrimProcess: unknown uncertainties '" + fUncertainties +
                                 "' (empty or stdDev)");
    }
    UpdateYAMLFromParams<TRestHaloTrimProcess>(fNode);
}

bool TRestHaloTrimProcess::ProcessEvent(const TRestEvent& input, TRestEvent& output) {
    output.CopyFrom(&input);
    auto* event = dynamic_cast<TRestHaloEvent*>(&output);
    if (!event) throw std::runtime_error("TRestHaloTrimProcess: output is not a TRestHaloEvent");

    const size_t trim = static_cast<size_t>(fTrimBins);
    const size_t n = event->GetNumberOfBins();
    event->Crop(trim, n > 2 * trim ? n - 2 * trim : 0);

    const double low = fFrequencyRange.first, high = fFrequencyRange.second;
    if (high > low && event->GetNumberOfBins() > 0) {
        // The bins with low <= frequency <= high (a tolerance of 1e-6 steps for the rounding)
        const double start = event->GetStartFrequency(), step = event->GetFrequencyStep();
        const long bins = static_cast<long>(event->GetNumberOfBins());
        long first = 0, last = bins - 1;
        if (step > 0) {
            first = std::max(0L, static_cast<long>(std::ceil((low - start) / step - 1e-6)));
            last = std::min(bins - 1, static_cast<long>(std::floor((high - start) / step + 1e-6)));
        } else if (start < low || start > high) {
            last = -1;
        }
        event->Crop(static_cast<size_t>(std::min(first, bins)), last >= first ? last - first + 1 : 0);
    }

    if (event->GetNumberOfBins() == 0) {
        RESTWarning << "TRestHaloTrimProcess: no bin left in the event " << event->GetID() << " ("
                    << event->GetSubEventTag() << "), rejected" << RESTendl;
        return false;
    }
    if (fUncertainties == "stdDev") event->SetStdDevUncertainties();
    return true;
}
