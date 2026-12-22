/// \class TRestRawDAQSignalEvent
/// TRestRawSignalEvent acquired by restDAQ, with the information of each FEM that sent signals.
///
/// It is written in the tree `TRestRawSignalEvent` (TRestRun::RegisterEvent with that name), so the files
/// are read as a plain TRestRawSignalEvent, which ignores the branches of the FEMs: the pipeline, the
/// browser and the readout work as with any raw signal event. The signals are grouped by FEM, in the order
/// of the FEM entries (AddFEM after its signals). The branches, one entry per FEM:
///
/// * **fFEMIDs**: FEM id (`id` of the FEM in TRestRawDAQMetadata).
/// * **fFEMEventCounts**: event counter of the FEM (0xFFFFFFFF: event without header).
/// * **fFEMTimestamps**: timestamp of the FEM, in ticks of 10 ns.
/// * **fFEMNSignals**: number of signals of the FEM.
///
/// A process resynchronizing the FEMs must check that the branches exist (HasFEMInfo after
/// SetBranchAddresses).

#include "TRestRawDAQSignalEvent.h"

#include "TRestLogManager.h"

// ---------------------------------------------------------------------------
// Self-registration in EventRegistry (no macro)
// ---------------------------------------------------------------------------
namespace {
const bool kRegistered = []() {
    EventRegistry::Instance().Register("TRestRawDAQSignalEvent",
                                       []() { return std::make_unique<TRestRawDAQSignalEvent>(); });
    return true;
}();
}  // namespace

void TRestRawDAQSignalEvent::CreateBranches(TTree* tree) {
    TRestRawSignalEvent::CreateBranches(tree);
    tree->Branch("fFEMIDs", &fFEMIDs);
    tree->Branch("fFEMEventCounts", &fFEMEventCounts);
    tree->Branch("fFEMTimestamps", &fFEMTimestamps);
    tree->Branch("fFEMNSignals", &fFEMNSignals);
}

void TRestRawDAQSignalEvent::SetBranchAddresses(TTree* tree) {
    TRestRawSignalEvent::SetBranchAddresses(tree);
    fHasFEMInfo = tree->GetBranch("fFEMIDs") != nullptr;
    if (!fHasFEMInfo) return;
    fPtrFEMIDs = &fFEMIDs;
    fPtrFEMEventCounts = &fFEMEventCounts;
    fPtrFEMTimestamps = &fFEMTimestamps;
    fPtrFEMNSignals = &fFEMNSignals;
    BindBranch(tree, "fFEMIDs", &fPtrFEMIDs);
    BindBranch(tree, "fFEMEventCounts", &fPtrFEMEventCounts);
    BindBranch(tree, "fFEMTimestamps", &fPtrFEMTimestamps);
    BindBranch(tree, "fFEMNSignals", &fPtrFEMNSignals);
}

void TRestRawDAQSignalEvent::CopyFrom(const TRestEvent* other) {
    TRestRawSignalEvent::CopyFrom(other);
    auto source = dynamic_cast<const TRestRawDAQSignalEvent*>(other);
    if (!source) {
        // A plain TRestRawSignalEvent has no FEM entries: none are kept from the previous event
        ClearFEMs();
        return;
    }
    fFEMIDs = source->fFEMIDs;
    fFEMEventCounts = source->fFEMEventCounts;
    fFEMTimestamps = source->fFEMTimestamps;
    fFEMNSignals = source->fFEMNSignals;
}

void TRestRawDAQSignalEvent::MoveFrom(TRestEvent* other) {
    TRestRawSignalEvent::MoveFrom(other);
    auto source = dynamic_cast<TRestRawDAQSignalEvent*>(other);
    if (!source) {
        ClearFEMs();
        return;
    }
    fFEMIDs = std::move(source->fFEMIDs);
    fFEMEventCounts = std::move(source->fFEMEventCounts);
    fFEMTimestamps = std::move(source->fFEMTimestamps);
    fFEMNSignals = std::move(source->fFEMNSignals);
    source->fFEMIDs.clear();
    source->fFEMEventCounts.clear();
    source->fFEMTimestamps.clear();
    source->fFEMNSignals.clear();
}

void TRestRawDAQSignalEvent::PrintEvent() const {
    TRestRawSignalEvent::PrintEvent();
    for (int n = 0; n < GetNumberOfFEMs(); ++n) {
        RESTLog << "  FEM " << fFEMIDs[n] << ": event count " << fFEMEventCounts[n] << ", timestamp "
                << fFEMTimestamps[n] << ", " << fFEMNSignals[n] << " signals" << RESTendl;
    }
}
