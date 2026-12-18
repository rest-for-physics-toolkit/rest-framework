/// \class TRestRawSignalChannelSelectionProcess
/// Selects the signals (DAQ channels) of a TRestRawSignalEvent by their signal ID.
///
/// The signal IDs are given one by one (`...ChannelIds`) or as inclusive [min, max] ranges
/// (`...ChannelRange`, an inverted range throws):
/// - `keepChannelIds`, `keepChannelRange`: only these signals are kept. Without them all are kept.
/// - `removeChannelIds`, `removeChannelRange`: these signals are removed, also when they are kept.
///
/// It is the only selection of channels of the raw processes (they have no `signalsRange`), e.g.:
/// - Separate the detectors of a file: keep the veto channels to analyse them alone, remove them for the
///   Micromegas (see libraries/raw/examples/VetoAnalysis.yaml). Removing whole cards keeps the common
///   noise of the remaining ones.
/// - Dead channels: remove them to evaluate their impact on the detector response.
///
/// The event is dropped (not processed further) when no signal remains. No observables.
///
/// Example (the veto without channel 300):
/// \code
/// keepVeto:
///   class: "TRestRawSignalChannelSelectionProcess"
///   keepChannelRange:
///     - [288, 346]
///   removeChannelIds: [300]
/// \endcode

#include "TRestRawSignalChannelSelectionProcess.h"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "TRestRawSignalEvent.h"

namespace {
/// True if `id` is in `ids` or inside any of `ranges`
bool InSelection(int id, const std::vector<int>& ids, const std::vector<std::pair<int, int>>& ranges) {
    if (std::find(ids.begin(), ids.end(), id) != ids.end()) return true;
    for (const auto& [lo, hi] : ranges) {
        if (id >= lo && id <= hi) return true;
    }
    return false;
}
}  // namespace

static const bool TRestRawSignalChannelSelectionProcess_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestRawSignalChannelSelectionProcess>(
        "removeChannelIds", &TRestRawSignalChannelSelectionProcess::fRemoveChannelIds);
    reg.RegisterField<TRestRawSignalChannelSelectionProcess>(
        "removeChannelRange", &TRestRawSignalChannelSelectionProcess::fRemoveChannelRange);
    reg.RegisterField<TRestRawSignalChannelSelectionProcess>(
        "keepChannelIds", &TRestRawSignalChannelSelectionProcess::fKeepChannelIds);
    reg.RegisterField<TRestRawSignalChannelSelectionProcess>(
        "keepChannelRange", &TRestRawSignalChannelSelectionProcess::fKeepChannelRange);
    return true;
}();

namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestRawSignalChannelSelectionProcess",
        [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestRawSignalChannelSelectionProcess>(instanceName, params);
        });
    return true;
}();
}  // namespace

TRestRawSignalChannelSelectionProcess::TRestRawSignalChannelSelectionProcess() : TRestEventProcess() {
    fName = "TRestRawSignalChannelSelectionProcess";
}

TRestRawSignalChannelSelectionProcess::TRestRawSignalChannelSelectionProcess(const std::string& instanceName,
                                                                             const YAML::Node& node)
    : TRestEventProcess(instanceName, node) {
    LoadConfig();
}

TRestRawSignalChannelSelectionProcess::TRestRawSignalChannelSelectionProcess(const std::string& fileName,
                                                                             const std::string& sectionName)
    : TRestEventProcess(fileName, sectionName) {
    LoadConfig();
}

void TRestRawSignalChannelSelectionProcess::LoadConfig() {
    TRestEventProcess::LoadConfig();

    UpdateParamsFromYAML<TRestRawSignalChannelSelectionProcess>(fNode);

    // An inverted range throws: dropping it could leave the keep list empty, which keeps every channel
    auto checkRanges = [this](const std::string& key, const std::vector<std::pair<int, int>>& ranges) {
        for (const auto& [lo, hi] : ranges) {
            if (lo > hi) {
                throw std::runtime_error("TRestRawSignalChannelSelectionProcess '" + fName + "': inverted " +
                                         key + " [" + std::to_string(lo) + ", " + std::to_string(hi) + "]");
            }
        }
    };
    checkRanges("removeChannelRange", fRemoveChannelRange);
    checkRanges("keepChannelRange", fKeepChannelRange);

    UpdateYAMLFromParams<TRestRawSignalChannelSelectionProcess>(fNode);
}

bool TRestRawSignalChannelSelectionProcess::IsRemoved(int signalID) const {
    // Removed even if it is also kept
    if (InSelection(signalID, fRemoveChannelIds, fRemoveChannelRange)) return true;
    const bool keepAll = fKeepChannelIds.empty() && fKeepChannelRange.empty();
    return !keepAll && !InSelection(signalID, fKeepChannelIds, fKeepChannelRange);
}

bool TRestRawSignalChannelSelectionProcess::ProcessEvent(const TRestEvent& input, TRestEvent& output) {
    const auto* inEvent = dynamic_cast<const TRestRawSignalEvent*>(&input);
    auto* outEvent = dynamic_cast<TRestRawSignalEvent*>(&output);
    if (!inEvent || !outEvent) {
        throw std::runtime_error(
            "TRestRawSignalChannelSelectionProcess: input/output is not a TRestRawSignalEvent");
    }

    outEvent->CopyFrom(&input);
    // In one pass (keeping the veto channels of IAXO removes most of the signals)
    outEvent->RemoveSignalsIf([this](int signalID) { return IsRemoved(signalID); });
    outEvent->RefreshViews();

    if (outEvent->GetNumberOfSignals() == 0) return false;

    return true;
}
