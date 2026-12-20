/// \class TRestDetectorSignalRecoveryProcess
/// Recovers the signals of dead channels of a TRestDetectorSignalEvent from their adjacent channels,
/// preserving the energy.
///
/// The adjacent channels come from the readout (TRestDetectorReadout::GetAdjacentChannels). For a group of
/// k consecutive dead channels between the alive channels L and R, L and R keep half of their charge and
/// the other half is shared among the dead channels with linear weights: the dead channel j (1 to k, from
/// L) gets (k + 1 - j) / S · L / 2 + j / S · R / 2, S = k (k + 1) / 2, point by point in time. With one
/// dead channel s_i = (s_{i-1} + s_{i+1}) / 2, with two s_i = (2 s_{i-1} + s_{i+2}) / 6 and
/// s_{i+1} = (s_{i-1} + 2 s_{i+2}) / 6, as legacy. A neighbour without signal in the event has no charge;
/// a group is not recovered if neither neighbour has a signal or a neighbour is not in the readout (the
/// edge of a plane). A neighbour shared by n groups recovered in the event (a live channel between two
/// groups of dead channels) keeps 1 / (n + 1) of its charge and gives 1 / (n + 1) to each group, in place
/// of the half: with n = 2 a third each, and the live channel is not emptied. The signals already present
/// in the dead channels are replaced.
///
/// The sharing is a convention that preserves the charge measured. The charge that a dead strip really
/// sends to its neighbours depends on its state (floating, or shorted to the mesh) and would come from a
/// simulation of the electric field around it.
///
/// Parameters:
/// - `deadChannels`: DAQ IDs of the dead channels (as in TRestDetectorHitsToSignalProcess; `channelIds`
///   in legacy and before 3.3.0, read with a warning: configuration version 2).
/// - `readout`: readout (TRestDetectorReadoutManager) that gives the adjacent channels; empty: the data
///   readout.
///
/// No observables. A dead channel that is not in the readout is an error.
///
///    signalRecovery:
///      class: "TRestDetectorSignalRecoveryProcess"
///      deadChannels: [4490, 4489]
///      readout: "IAXO_D1_Readout"

#include "TRestDetectorSignalRecoveryProcess.h"

#include <map>
#include <set>
#include <stdexcept>

#include "TRestDetectorReadout.h"
#include "TRestDetectorReadoutManager.h"
#include "TRestDetectorSignalEvent.h"
#include "TRestManager.h"

static const bool TRestDetectorSignalRecoveryProcess_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    using P = TRestDetectorSignalRecoveryProcess;
    reg.RegisterField<P>("deadChannels", &P::fDeadChannels);
    reg.RegisterField<P>("readout", &P::fReadoutName);
    return true;
}();

namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestDetectorSignalRecoveryProcess", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestDetectorSignalRecoveryProcess>(instanceName, params);
        });
    return true;
}();
}  // namespace

TRestDetectorSignalRecoveryProcess::TRestDetectorSignalRecoveryProcess() : TRestEventProcess() {
    fName = "TRestDetectorSignalRecoveryProcess";
}

TRestDetectorSignalRecoveryProcess::TRestDetectorSignalRecoveryProcess(const std::string& instanceName,
                                                                       const YAML::Node& node)
    : TRestEventProcess(instanceName, node) {
    LoadConfig();
}

TRestDetectorSignalRecoveryProcess::TRestDetectorSignalRecoveryProcess(const std::string& fileName,
                                                                       const std::string& sectionName)
    : TRestEventProcess(fileName, sectionName) {
    LoadConfig();
}

void TRestDetectorSignalRecoveryProcess::UpgradeConfig(YAML::Node& node, int version) const {
    TRestEventProcess::UpgradeConfig(node, version);
    if (version < 2) RenameKey(node, "channelIds", "deadChannels");
}

void TRestDetectorSignalRecoveryProcess::LoadConfig() {
    TRestEventProcess::LoadConfig();

    if (!fNode || fNode.IsNull()) {
        RESTError << "TRestDetectorSignalRecoveryProcess::LoadConfig YAML node is missing" << RESTendl;
        return;
    }

    UpdateParamsFromYAML<TRestDetectorSignalRecoveryProcess>(fNode);
    UpdateYAMLFromParams<TRestDetectorSignalRecoveryProcess>(fNode);
}

void TRestDetectorSignalRecoveryProcess::InitProcess() {
    fReadout = TRestDetectorReadoutManager::FindReadout(fManager, fReadoutName,
                                                        "TRestDetectorSignalRecoveryProcess");
    // The stored metadata keeps the readout used
    UpdateYAMLFromParams<TRestDetectorSignalRecoveryProcess>(fNode);

    // Groups of consecutive dead channels, from the first one (its previous channel is alive) to the last
    const std::set<int> dead(fDeadChannels.begin(), fDeadChannels.end());
    std::set<int> grouped;
    fGroups.clear();
    for (const int id : fDeadChannels) {
        if (fReadout->GetPhysicalID(id) < 0) {
            throw std::runtime_error("TRestDetectorSignalRecoveryProcess: dead channel " +
                                     std::to_string(id) + " is not a channel of the readout");
        }
    }
    for (const int id : fDeadChannels) {
        if (grouped.count(id)) continue;

        int first = id;
        for (size_t n = 0; n < dead.size(); n++) {
            const int previous = fReadout->GetAdjacentChannels(first).first;
            if (previous < 0 || !dead.count(previous) || previous == id) break;
            first = previous;
        }

        DeadGroup group;
        group.left = fReadout->GetAdjacentChannels(first).first;
        int channel = first;
        while (true) {
            group.dead.push_back(channel);
            grouped.insert(channel);
            const int next = fReadout->GetAdjacentChannels(channel).second;
            if (next >= 0 && dead.count(next) && !grouped.count(next)) {
                channel = next;
            } else {
                group.right = next;
                break;
            }
        }

        if (group.left < 0 || group.right < 0) {
            RESTWarning << "TRestDetectorSignalRecoveryProcess: dead channels from " << group.dead.front()
                        << " to " << group.dead.back()
                        << " at the edge of the readout (no adjacent channel), not recovered" << RESTendl;
            continue;
        }
        RESTDebug << "Dead channels from " << group.dead.front() << " to " << group.dead.back()
                  << ", adjacent channels " << group.left << " and " << group.right << RESTendl;
        fGroups.push_back(group);
    }
}

bool TRestDetectorSignalRecoveryProcess::ProcessEvent(const TRestEvent& input, TRestEvent& output) {
    const auto* inEvent = dynamic_cast<const TRestDetectorSignalEvent*>(&input);
    auto* outEvent = dynamic_cast<TRestDetectorSignalEvent*>(&output);
    if (!inEvent || !outEvent) {
        throw std::runtime_error(
            "TRestDetectorSignalRecoveryProcess: input/output is not a TRestDetectorSignalEvent");
    }
    outEvent->CopyFrom(inEvent);

    auto points = [inEvent](int id) {
        return inEvent->HasSignalID(id) ? inEvent->GetSignalByID(id).GetPointsVector()
                                        : std::vector<std::pair<double, double>>{};
    };

    // Number of groups recovered in the event that each neighbour (with signal) gives charge to
    std::map<int, int> uses;
    auto hasCharge = [inEvent](int id) {
        return inEvent->HasSignalID(id) && inEvent->GetSignalByID(id).GetNPoints() > 0;
    };
    for (const auto& group : fGroups) {
        if (hasCharge(group.left)) uses[group.left]++;
        if (hasCharge(group.right)) uses[group.right]++;
    }
    // Fraction of its charge a neighbour gives to each group, and keeps
    auto share = [&uses](int id) {
        const auto it = uses.find(id);
        return it == uses.end() ? 0. : 1. / (it->second + 1);
    };

    for (const auto& group : fGroups) {
        const auto left = points(group.left);
        const auto right = points(group.right);
        if (left.empty() && right.empty()) continue;

        const int k = static_cast<int>(group.dead.size());
        const double sum = k * (k + 1) / 2.;
        for (int j = 1; j <= k; j++) {
            const double leftWeight = share(group.left) * (k + 1 - j) / sum;
            const double rightWeight = share(group.right) * j / sum;
            std::map<double, double> recovered;
            for (const auto& [time, charge] : left) recovered[time] += leftWeight * charge;
            for (const auto& [time, charge] : right) recovered[time] += rightWeight * charge;

            const int id = group.dead[j - 1];
            outEvent->RemoveSignalByID(id);
            outEvent->AddSignal(id,
                                std::vector<std::pair<double, double>>(recovered.begin(), recovered.end()));
        }
        RESTDebug << "Event " << inEvent->GetID() << ": channels " << group.dead.front() << " to "
                  << group.dead.back() << " recovered" << RESTendl;
    }

    // The neighbours keep the charge not given to the dead channels
    for (const auto& [id, n] : uses) outEvent->GetSignalByID(id).MultiplySignalBy(share(id));

    return true;
}
