/// \class TRestEventProcess
/// Abstract base for event-processing pipeline stages.
///
/// A process consumes an input event and writes into an output event object.
/// Returning `false` from `ProcessEvent` indicates that the event is rejected. The event is also rejected
/// after the process if it does not pass the TRestCut of `cuts` (names of TRestCut in the manager).
///
/// Common configuration keys of every process (besides those of the derived class):
///
/// \code{.yaml}
/// pipeline:
///   class: TRestEventProcessManager
///   myProcess:
///     class: TRestSomeProcess
///     verbose: info
///     observables: ["all"]         # names offered by the process, "all" or "none" (default)
///     cuts: ["fiducial"]           # TRestCut of the manager applied after the process
/// \endcode
///
/// The observables are written in the analysis tree as `<processName>_<observable>`. A name in
/// `observables` that the process does not offer throws at initialization.
///
/// A derived process implements GetInputEvent / GetOutputEvent (event class names; "None" as input for a
/// generator creating the events, empty for processes of any event type taking the event of the
/// previous one), InitProcess (registering its observables with RegisterObservable) and ProcessEvent.
///
/// ProcessEvent copies the event info of the input to the output (SetEventInfo, or CopyFrom for the whole
/// event) and does not change it: only a generator sets the ID, time, `ok` flag and tag. The AnalysisTree
/// stores the info of one event of the entry (cloned from the input AnalysisTree, or bound to the first
/// event stored, TRestRun::RegisterEvent), which is that of every event only under this rule (checked by
/// the pipeline tests).

#include "TRestEventProcess.h"

#include <algorithm>
#include <stdexcept>

#include "TRestCut.h"
#include "TRestManager.h"
#include "TRestRun.h"

static const bool TRestEventProcess_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestEventProcess>("observables", &TRestEventProcess::fObservables);
    reg.RegisterField<TRestEventProcess>("cuts", &TRestEventProcess::fCutNames);
    return true;
}();

/// \brief Constructs a process with default name.
TRestEventProcess::TRestEventProcess() : TRestMetadata() { fName = "TRestEventProcess"; }

TRestEventProcess::TRestEventProcess(const std::string& instanceName, const YAML::Node& node)
    : TRestMetadata(instanceName, node) {
    LoadConfig();
}

TRestEventProcess::TRestEventProcess(const std::string& fileName, const std::string& sectionName)
    : TRestMetadata(fileName, sectionName) {
    LoadConfig();
}

/// \brief Reads the common fields (observables, cuts) from the YAML node.
void TRestEventProcess::LoadConfig() {
    UpdateParamsFromYAML<TRestEventProcess>(fNode);
    // Sync resolved parameters to the node
    UpdateYAMLFromParams<TRestEventProcess>(fNode);
}

long long TRestEventProcess::GetInputEventCount() const {
    // Without input file the count is unknown (-1), not 0: a generator that does not give its own count
    // would otherwise run no event (TRestEventProcessManager takes the first count >= 0)
    return fRunInfo && fRunInfo->IsOpen() ? fRunInfo->GetEntries() : -1;
}

bool TRestEventProcess::ShouldRegisterObservable(const std::string& name) const {
    // Two variables with the same name would share the branch, the last one replacing the other
    if (std::find(fOfferedObservables.begin(), fOfferedObservables.end(), name) !=
        fOfferedObservables.end()) {
        throw std::runtime_error(GetName() + ": the observable " + name +
                                 " is given twice (e.g. a volume and a particle with the same name)");
    }
    fOfferedObservables.push_back(name);
    if (!fRunInfo) return false;
    for (const auto& obs : fObservables) {
        if (obs == "none") return false;
        if (obs == "all" || obs == name) return true;
    }
    return false;
}

void TRestEventProcess::CheckObservables() const {
    std::string unknown;
    for (const auto& obs : fObservables) {
        if (obs == "all" || obs == "none") continue;
        if (std::find(fOfferedObservables.begin(), fOfferedObservables.end(), obs) !=
            fOfferedObservables.end()) {
            continue;
        }
        unknown += (unknown.empty() ? "" : ", ") + obs;
    }
    if (unknown.empty()) return;

    std::string offered;
    for (const auto& obs : fOfferedObservables) offered += (offered.empty() ? "" : ", ") + obs;
    throw std::runtime_error(GetName() + ": unknown observables " + unknown +
                             " (not given by the process with this configuration; available: " +
                             (offered.empty() ? "none" : offered) + ")");
}

void TRestEventProcess::InitCuts(const std::set<std::string>& available) {
    fCuts.clear();
    if (fCutNames.empty()) return;
    if (!fManager) throw std::runtime_error(GetName() + ": cuts need a TRestManager with the TRestCut");
    if (!fRunInfo || !fRunInfo->GetOutputAnalysisTree()) {
        throw std::runtime_error(GetName() + ": cuts need the output analysis tree");
    }
    const auto cuts = fManager->GetMetadataOfType<TRestCut>();
    for (const auto& name : fCutNames) {
        TRestCut* cut = TRestCut::Find(cuts, name, GetName());
        cut->Compile(fRunInfo->GetOutputAnalysisTree());
        // The cut is evaluated right after this process: an observable registered later (by a following
        // process) would still hold the value of the previous event
        for (const auto& observable : cut->GetObservables()) {
            if (available.count(observable) == 0) {
                throw std::runtime_error(GetName() + ": the cut '" + name + "' uses " + observable +
                                         ", an observable of a later process (evaluated after " + GetName() +
                                         ", it would read the previous event)");
            }
        }
        fCuts.push_back(cut);
    }
}

bool TRestEventProcess::PassCuts() const {
    for (const auto* cut : fCuts) {
        if (!cut->Evaluate()) return false;
    }
    return true;
}
