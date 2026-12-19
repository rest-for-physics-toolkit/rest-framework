/// \class TRestEvent
/// Abstract base class for all physics event payloads.
///
/// Derived events are persisted in ROOT trees and share common event metadata
/// (run IDs, timestamps, status, and subevent tag).
///
/// A derived event must implement GetClassName, Initialize (calling TRestEvent::Initialize) and
/// DrawEvent, and usually extends CreateBranches / SetBranchAddresses with its own branches (calling
/// the base versions first). Event types are created by name through EventRegistry, where each event
/// class registers itself.

#include "TRestEvent.h"

#include <TGraph.h>
#include <TMultiGraph.h>
#include <TVirtualPad.h>

#include <cctype>
#include <cmath>
#include <cstdlib>

#include "TRestLogManager.h"
#include "TRestRun.h"
#include "TRestTools.h"

/// The singletons are defined out of line: an inline function-local static is one per shared library when
/// inline functions are hidden (-fvisibility-inlines-hidden, e.g. the compiler flags of conda-forge)
EventRegistry& EventRegistry::Instance() {
    static EventRegistry inst;
    return inst;
}

void TRestEvent::SetTime(double time) {
    // Whole seconds (floor, also for negative times, beyond the range of int) and nanoseconds in [0, 1e9)
    const double seconds = std::floor(time);
    auto nanoseconds = static_cast<long long>(std::llround((time - seconds) * 1e9));
    auto wholeSeconds = static_cast<long long>(seconds);
    if (nanoseconds >= 1000000000LL) {
        nanoseconds -= 1000000000LL;
        ++wholeSeconds;
    }
    fInfo.timeSeconds = wholeSeconds;
    fInfo.timeNanoSeconds = static_cast<int>(nanoseconds);
}

void TRestEvent::SetEventInfo(const TRestEvent* eve) {
    if (!eve) return;
    fInfo = eve->fInfo;
}

void TRestEvent::InitializeReferences(TRestRun* run) {
    SetRunOrigin(run->GetRunNumber());
    SetSubRunOrigin(run->GetSubRunNumber());
}

void TRestEvent::SetRestRun(TRestRun* run) { fRestRun = run; }

void TRestEvent::PrintEvent() const {
    RESTLog << "\nEventID: " << fInfo.eventID << "  SubEventID: " << fInfo.subEventID << RESTendl;
    RESTLog << "  Timestamp: " << TRestTools::GetTimeStampFromUnixTime(GetTime()) << RESTendl;
    if (fInfo.subEventTag[0] != '\0') RESTLog << "  Tag: " << fInfo.subEventTag << RESTendl;
    if (!fInfo.ok) RESTLog << "  [Status NOT OK]" << RESTendl;
}

int TRestEvent::TakeGroupOption(std::string& option) {
    const std::string lower = TRestTools::ToLower(option);
    const size_t start = lower.find("group=");
    if (start == std::string::npos) return 0;
    size_t end = start + 6;
    while (end < option.size() && std::isdigit(static_cast<unsigned char>(option[end]))) end++;
    const std::string value = option.substr(start + 6, end - start - 6);
    option.erase(start, end - start);
    return value.empty() ? 0 : std::atoi(value.c_str());
}

void TRestEvent::DrawSignals(const std::vector<std::pair<int, TGraph*>>& graphs, int group,
                             const std::string& title, const std::string& axes) {
    // The graphs of each block of IDs (one block, 0, without group)
    std::map<int, TMultiGraph*> blocks;
    for (const auto& [id, graph] : graphs) {
        graph->SetLineColor(id % (group > 0 ? group : 72) + 1);
        const int block = group > 0 ? id / group : 0;
        auto& multiGraph = blocks[block];
        if (multiGraph == nullptr) {
            multiGraph = new TMultiGraph();
            const std::string ids = group > 0 ? ", IDs " + std::to_string(block * group) + "-" +
                                                    std::to_string((block + 1) * group - 1)
                                              : "";
            multiGraph->SetTitle((title + ids + axes).c_str());
        }
        multiGraph->Add(graph, "L");
    }
    if (blocks.empty()) return;

    TVirtualPad* pad = gPad;
    if (group > 0) {
        const int nBlocks = static_cast<int>(blocks.size());
        const int nColumns = static_cast<int>(std::ceil(std::sqrt(nBlocks)));
        pad->Divide(nColumns, (nBlocks + nColumns - 1) / nColumns);
    }
    int n = 1;
    for (const auto& block : blocks) {
        if (group > 0) pad->cd(n++);
        DrawOwned(block.second, "A");
    }
    pad->cd();
}
