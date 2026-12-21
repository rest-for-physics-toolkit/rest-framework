/// \class TRestEventProcessManager
/// Handles event-process pipeline loading and execution.
///
/// Each map with `class` of its section is created as a metadata: the TRestEventProcess form the
/// chain in declaration order, the other metadata are kept (e.g. a readout used by the processes, also
/// reachable through the TRestManager). Each process reads the output event of the last previous process
/// with its input event name, otherwise the event of the input file.
///
/// \code{.yaml}
/// pipeline:
///   class: TRestEventProcessManager
///   eventsToProcess: 0            # 0: all the entries of the input
///   nThreads: 1                   # >1: the entries are split among threads (TRestManager)
///   inputAnalysisStorage: true    # copy the observables of the input file to the output analysis tree
///   inputEventStorage: false      # also store the events of the input file
///   outputEventStorage: true      # store the output event of every event type (false: only the last)
///   peaksFinder:
///     class: TRestDetectorSignalPeaksFinderProcess
///     ...
/// \endcode

#include "TRestEventProcessManager.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <limits>
#include <mutex>
#include <set>
#include <stdexcept>

#include "TRestManager.h"
#include "TRestRun.h"
#include "TRestTools.h"

using namespace TRestTools;

namespace {
/// Seconds since a time point of the steady clock
double SecondsSince(const std::chrono::steady_clock::time_point& start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}
}  // namespace

static const bool TRestEventProcessManager_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestEventProcessManager>("inputAnalysisStorage",
                                                &TRestEventProcessManager::fInputAnalysisStorage);
    reg.RegisterField<TRestEventProcessManager>("inputEventStorage",
                                                &TRestEventProcessManager::fInputEventStorage);
    reg.RegisterField<TRestEventProcessManager>("outputEventStorage",
                                                &TRestEventProcessManager::fOutputEventStorage);
    reg.RegisterField<TRestEventProcessManager>("eventsToProcess",
                                                &TRestEventProcessManager::fEventsToProcess);
    reg.RegisterField<TRestEventProcessManager>("nThreads", &TRestEventProcessManager::fNThreads);
    // The processes and the metadata of the pipeline
    reg.RegisterChildMetadata<TRestEventProcessManager>();
    return true;
}();

// ---------------------------------------------------------------------------
// Self-registration
// ---------------------------------------------------------------------------
namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestEventProcessManager", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestEventProcessManager>(instanceName, params);
        });
    return true;
}();
}  // namespace

TRestEventProcessManager::TRestEventProcessManager() : TRestMetadata() { fName = "TRestEventProcessManager"; }

TRestEventProcessManager::TRestEventProcessManager(const std::string& instanceName, const YAML::Node& node)
    : TRestMetadata(instanceName, node) {
    LoadConfig();
}

TRestEventProcessManager::TRestEventProcessManager(const std::string& fileName,
                                                   const std::string& sectionName)
    : TRestMetadata(fileName, sectionName) {
    LoadConfig();
}

void TRestEventProcessManager::LoadConfig() {
    if (!fNode || fNode.IsNull()) {
        RESTError << "TRestEventProcessManager::LoadConfig - YAML node is missing" << RESTendl;
        return;
    }

    UpdateParamsFromYAML<TRestEventProcessManager>(fNode);
    // Sync resolved parameters to the node
    UpdateYAMLFromParams<TRestEventProcessManager>(fNode);

    LoadProcesses();
}

void TRestEventProcessManager::LoadProcesses() {
    fMetaObjects.clear();
    fProcessChain.clear();
    fStageOutputs.clear();
    fPipelineConnections.clear();
    fPipelineOutputClasses.clear();

    for (const auto& element : fNode) {
        const auto key = element.first.as<std::string>();
        auto value = element.second;

        if (!value || value.IsScalar() || !value.IsMap()) continue;

        auto meta = CreateChildMetadata(key, value);

        if (!meta) continue;

        if (auto* proc = dynamic_cast<TRestEventProcess*>(meta.get())) {
            std::unique_ptr<TRestEventProcess> processPtr(proc);
            meta.release();

            std::string inputEvent = proc->GetInputEvent();
            std::string outputEvent = proc->GetOutputEvent();
            // Processes for any event type (e.g. TRestSelectionProcess) take the event of the previous one
            if (inputEvent.empty()) {
                if (fPipelineConnections.empty()) {
                    throw std::runtime_error("TRestEventProcessManager: process '" + proc->GetName() +
                                             "' has no input event and it is the first process");
                }
                inputEvent = outputEvent = fPipelineConnections.back().second;
            }

            // One message per process, with its name (identical route messages would be suppressed)
            RESTInfo << "Loading process: " << proc->GetName() << " (" << proc->GetClassName() << "), route "
                     << inputEvent << " -> " << outputEvent << RESTendl;

            fPipelineConnections.emplace_back(inputEvent, outputEvent);
            fPipelineOutputClasses.emplace_back(outputEvent);
            fProcessChain.emplace_back(std::move(processPtr));
        } else {
            meta->PrintMetadata();
            fMetaObjects.emplace_back(std::move(meta));
        }
    }
}

void TRestEventProcessManager::Run() {
    if (fRunInfo == nullptr) {
        throw std::runtime_error("TRestEventProcessManager::Run - run context is null");
    }

    if (fProcessChain.empty()) {
        return;
    }

    // The setup (output file, processes initialized: response files of the drift, the avalanche, the
    // light...) with the lock of the geometries, released during the event loop and taken again for the end
    // of the processes: the threads of restManager (TRestManager::RunMultithreaded) are set up and end in
    // turns, ROOT keeps global state
    std::unique_lock<std::recursive_mutex> setupLock(TRestTools::GetGeometryMutex());

    // Without inputAnalysisStorage the output analysis tree does not copy the observables of the input
    fRunInfo->SetInputAnalysisStorage(fInputAnalysisStorage);
    if (!fRunInfo->HasOutputFileOpen()) {
        fRunInfo->OpenOutputFile();
    }

    // The branches of the output analysis tree once each process is initialized (the input observables,
    // those of the previous processes and its own), the ones its cuts can use
    std::vector<std::set<std::string>> availableBranches;
    for (auto& proc : fProcessChain) {
        proc->SetRunInfo(fRunInfo);
        proc->SetManager(fManager);
        TRestLogScope logScope(proc->GetLogContext());
        proc->Initialize();
        // After the initialization: the values taken from other metadata (readout, medium, drift velocity...)
        proc->PrintMetadata();
        std::set<std::string> branches;
        if (TTree* tree = fRunInfo->GetOutputAnalysisTree()) {
            for (const auto* branch : *tree->GetListOfBranches()) branches.insert(branch->GetName());
        }
        availableBranches.push_back(std::move(branches));
    }
    // Once all the observables are registered
    for (size_t i = 0; i < fProcessChain.size(); i++) fProcessChain[i]->InitCuts(availableBranches[i]);

    fStageInputs.assign(fProcessChain.size(), nullptr);
    fStageOutputs.clear();
    fStageOutputs.resize(fProcessChain.size());
    // Output of the latest stage of each event name, and the names in order of first appearance
    std::map<std::string, TRestEvent*> latestOutputs;
    std::vector<std::string> outputNames;
    // Input event trees of the file read by some process
    std::set<std::string> inputsRead;

    for (size_t i = 0; i < fProcessChain.size(); ++i) {
        const std::string& inputName = fPipelineConnections[i].first;
        const std::string& outputName = fPipelineConnections[i].second;
        const std::string procClassName = fProcessChain[i]->GetClassName();

        // A previous stage output takes precedence over the input file, otherwise chained processes
        // on the same event type would all read the unmodified file event
        if (inputName != "None" && !inputName.empty()) {
            if (latestOutputs.find(inputName) != latestOutputs.end()) {
                fStageInputs[i] = latestOutputs[inputName];
            } else if (fRunInfo->HasEvent(inputName)) {
                fStageInputs[i] = fRunInfo->GetEvent(inputName);
                inputsRead.insert(inputName);
            } else {
                throw std::runtime_error("TRestEventProcessManager::Run - input event '" + inputName +
                                         "' of process '" + procClassName +
                                         "' is neither in the input file nor produced by a previous process");
            }
        }

        // Processes that change the event type declare it in GetOutputEvent
        std::string outputClassName = fPipelineOutputClasses[i];
        if (outputClassName.empty()) {
            if (!fStageInputs[i]) {
                throw std::runtime_error(
                    "TRestEventProcessManager::Run - outputClass must be specified for generator process '" +
                    procClassName + "'");
            }
            outputClassName = fStageInputs[i]->GetClassName();
        }
        fStageOutputs[i] = EventRegistry::Instance().Create(outputClassName, outputName);
        if (latestOutputs.find(outputName) == latestOutputs.end()) outputNames.push_back(outputName);
        latestOutputs[outputName] = fStageOutputs[i].get();
    }

    // One tree per event name, filled with the output of its last stage. Registered once per name in
    // order of first appearance (the first one binds the event info of the analysis tree). Without
    // outputEventStorage only the final event (output of the last process) is stored
    std::set<std::string> storedNames;
    if (fOutputEventStorage) {
        for (const auto& outputName : outputNames) {
            fRunInfo->RegisterEvent<TRestEvent>(outputName, *latestOutputs[outputName]);
            storedNames.insert(outputName);
        }
    } else if (!fStageOutputs.empty()) {
        fRunInfo->RegisterEvent<TRestEvent>(fPipelineConnections.back().second, *fStageOutputs.back());
        storedNames.insert(fPipelineConnections.back().second);
    }
    // Only the input event trees some process reads are read entry by entry (CORE-5), all of them with
    // inputEventStorage (they are stored)
    if (!fInputEventStorage) fRunInfo->SetInputEventsToRead(inputsRead);
    // With inputEventStorage the events of the input file are stored as read, unless a stored process
    // output has the same name (it takes precedence, a single tree per name)
    if (fInputEventStorage) {
        for (const auto& [inputName, inputEvent] : fRunInfo->GetEventMap()) {
            if (!inputEvent || storedNames.count(inputName) > 0) continue;
            fRunInfo->RegisterEvent<TRestEvent>(inputName, *inputEvent);
        }
    }

    long long totalEntries = fRunInfo->GetEntries();
    if (totalEntries <= 0) {
        for (const auto& process : fProcessChain) {
            const long long processEntries = process->GetInputEventCount();
            if (processEntries >= 0) {
                totalEntries = processEntries;
                break;
            }
        }
    }

    // A process reading an external file whose number of events is unknown (e.g. a DAQ binary file): the
    // loop goes on until it has no more events (InputFinished), the progress is the fraction of file read
    TRestEventProcess* fileSource = nullptr;
    if (totalEntries <= 0) {
        for (const auto& process : fProcessChain) {
            if (process->GetInputFraction() >= 0) {
                fileSource = process.get();
                break;
            }
        }
    }
    const bool readUntilEnd = fileSource != nullptr;

    long long loopStart = 0;
    long long loopEnd = readUntilEnd ? std::numeric_limits<long long>::max() : totalEntries;

    if (fEntryStart != -1) loopStart = fEntryStart;
    if (fEntryEnd != -1) loopEnd = fEntryEnd;

    if (fEntryEnd == -1 && fEventsToProcess > 0) loopEnd = loopStart + fEventsToProcess;
    // Neither eventsToProcess nor an explicit entry range go beyond the entries of the input
    if (totalEntries > 0) loopEnd = std::min(loopEnd, totalEntries);

    if (readUntilEnd && loopStart > 0) {
        throw std::runtime_error("TRestEventProcessManager::Run - process '" + fileSource->GetName() +
                                 "' reads its file sequentially, it cannot start at entry " +
                                 std::to_string(loopStart));
    }

    // Nothing to process (e.g. an empty input, or a generator without its own number of events and without
    // eventsToProcess): said, not silent
    if (loopEnd <= loopStart) {
        RESTWarning << "TRestEventProcessManager: no entries to process (entries [" << loopStart << ", "
                    << loopEnd << "): empty input, or a generator without eventsToProcess?)" << RESTendl;
    }

    const bool showProgress = (fEntryStart <= 0);
    // Progress by the fraction of file read if the number of events is not known
    const bool progressByFile = readUntilEnd && loopEnd == std::numeric_limits<long long>::max();

    if (progressByFile) {
        RESTInfo << "TRestEventProcessManager: Starting event loop until the end of the input of '"
                 << fileSource->GetName() << "'" << RESTendl;
    } else {
        RESTInfo << "TRestEventProcessManager: Starting event loop. Entries [" << loopStart << ", " << loopEnd
                 << ")" << RESTendl;
    }

    if (showProgress) {
        if (progressByFile)
            RESTProgress.Reset(100, 30, "% of the file");
        else
            RESTProgress.Reset(loopEnd - loopStart);
    }

    setupLock.unlock();

    long long acceptedCount = 0;
    long long rejectedCount = 0;
    fProcessTimes.assign(fProcessChain.size(), 0);
    fProcessCalls.assign(fProcessChain.size(), 0);
    fReadTime = 0;
    fWriteTime = 0;
    fReadCalls = 0;
    fWriteCalls = 0;
    using Clock = std::chrono::steady_clock;

    const bool hasInputTree = (totalEntries > 0);

    for (long long entry = loopStart; entry < loopEnd; ++entry) {
        if (TRestManager::StopRequested()) {
            RESTWarning << "TRestEventProcessManager: stop requested, breaking event loop at entry " << entry
                        << RESTendl;
            break;
        }

        // No more entries in the input event trees
        const auto readStart = Clock::now();
        const bool entryRead = !hasInputTree || fRunInfo->GetEntry(entry);
        fReadTime += SecondsSince(readStart);
        fReadCalls++;
        if (hasInputTree && !entryRead && fRunInfo->HasInputEventTrees()) {
            RESTWarning << "TRestEventProcessManager: entry " << entry
                        << " could not be read from the input file, breaking event loop" << RESTendl;
            break;
        }

        bool eventAccepted = true;
        bool inputFinished = false;
        for (size_t i = 0; i < fProcessChain.size(); ++i) {
            TRestEvent& outputEvent = *fStageOutputs[i];
            const TRestEvent& inputEvent = fStageInputs[i] ? *fStageInputs[i] : outputEvent;

            // The messages of the events and tools used by the process take its verbose
            TRestLogScope logScope(fProcessChain[i]->GetLogContext());
            const auto processStart = Clock::now();
            const bool processed = fProcessChain[i]->ProcessEvent(inputEvent, outputEvent);
            fProcessTimes[i] += SecondsSince(processStart);
            fProcessCalls[i]++;
            if (!processed) {
                // End of the external file of the process: not a rejected event
                inputFinished = fProcessChain[i]->InputFinished();
                eventAccepted = false;
                break;
            }
            if (!fProcessChain[i]->PassCuts()) {
                eventAccepted = false;
                break;
            }
            // Events created by a generator (e.g. from DAQ files) take the run and subrun of this run,
            // the others keep the ones of their input
            if (!fStageInputs[i]) outputEvent.InitializeReferences(fRunInfo);
        }

        if (inputFinished) {
            if (showProgress && progressByFile) RESTProgress.Update(100);
            break;
        }

        if (eventAccepted) {
            acceptedCount++;
            const auto writeStart = Clock::now();
            fRunInfo->Fill();
            fWriteTime += SecondsSince(writeStart);
            fWriteCalls++;
        } else {
            rejectedCount++;
        }

        if (showProgress && ((entry - loopStart) % 10 == 0 || entry == loopEnd - 1)) {
            if (progressByFile)
                RESTProgress.Update(static_cast<int>(100 * fileSource->GetInputFraction()));
            else
                RESTProgress.Update(entry - loopStart + 1);
        }
    }

    std::cout << "\n";

    // The end of the processes in turns as well, as their setup (threads of restManager)
    setupLock.lock();
    for (auto& proc : fProcessChain) {
        TRestLogScope logScope(proc->GetLogContext());
        proc->EndProcess();
    }

    RESTInfo << "TRestEventProcessManager: Pipeline finished. Accepted: " << acceptedCount
             << " events, Rejected: " << rejectedCount << " events" << RESTendl;
    PrintProcessTimes();
    RESTInfo << "Output file name: " << fRunInfo->GetOutputFileName() << RESTendl;
}

void TRestEventProcessManager::PrintProcessTimes() const {
    if (fProcessTimes.empty()) return;
    double total = fReadTime + fWriteTime;
    for (const double time : fProcessTimes) total += time;
    if (total <= 0) return;

    // name, total (s), per call (ms), fraction of the loop (%)
    std::vector<std::string> names;
    std::vector<double> times;
    std::vector<long long> calls;
    for (size_t i = 0; i < fProcessChain.size(); i++) {
        names.push_back(fProcessChain[i]->GetName() + " (" + fProcessChain[i]->GetClassName() + ")");
        times.push_back(fProcessTimes[i]);
        calls.push_back(fProcessCalls[i]);
    }
    names.push_back("reading the input");
    times.push_back(fReadTime);
    calls.push_back(fReadCalls);
    names.push_back("writing the output (accepted events)");
    times.push_back(fWriteTime);
    calls.push_back(fWriteCalls);

    size_t width = 0;
    for (const auto& name : names) width = std::max(width, name.size());
    RESTInfo << "TRestEventProcessManager: time of the event loop, " << total << " s:" << RESTendl;
    char line[512];
    for (size_t i = 0; i < names.size(); i++) {
        const double perCall = calls[i] > 0 ? 1e3 * times[i] / calls[i] : 0;
        std::snprintf(line, sizeof(line), "  %-*s %10.3f s %10.3f ms/event %6.1f %%", static_cast<int>(width),
                      names[i].c_str(), times[i], perCall, 100 * times[i] / total);
        RESTInfo << line << RESTendl;
    }
}
