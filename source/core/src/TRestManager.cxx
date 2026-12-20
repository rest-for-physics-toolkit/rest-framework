/// \class TRestManager
/// Top-level orchestrator that loads configured metadata classes.
///
/// `TRestManager` parses configuration and instantiates metadata objects.
/// Event pipeline execution is delegated to `TRestEventProcessManager`; after it, RunPlots draws the
/// TRestAnalysisPlot of the manager. The TRestRun is the input of the pipeline; a manager with only plots
/// has no TRestRun: each plot has its own input (inputFileName: a run file, a dataset or a pattern). A
/// TRestDataSetProcessManager (dataset pipeline, instead of TRestRun and TRestEventProcessManager) processes
/// a dataset; a TRestDataSet section generates a dataset (with the TRestCut of the manager), processed in
/// memory by the dataset pipeline if there is one (then written only if it has an outputFileName). The plots
/// without inputFileName draw the last output.
///
/// It is the top section of the configuration given to restManager (`restManager --c config.yaml`), which
/// calls Run, SaveMetadata and RunPlots. Every map with `class` inside it is created as a metadata (with
/// the `verbose` of the manager unless it has its own); after creation, all of them receive the TRestRun
/// (SetRunInfo), and the processes can reach them through FindMetadata / GetMetadataOfType.
///
/// \code{.yaml}
/// manager:
///   class: TRestManager
///   name: manager
///   verbose: info
///   run:
///     class: TRestRun
///     inputFileName: input.root
///     outputFileName: output.root
///   fiducial:
///     class: TRestCut
///     conditions: {energy: "ana_Energy > 1000"}
///   pipeline:
///     class: TRestEventProcessManager
///     ...processes...
///   plots:
///     class: TRestAnalysisPlot
///     ...
/// \endcode

#include "TRestManager.h"

#include <TFile.h>
#include <TFileMerger.h>

#include <exception>
#include <filesystem>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>

#include "TRestAnalysisPlot.h"
#include "TRestCut.h"
#include "TRestDataSet.h"
#include "TRestDataSetProcessManager.h"
#include "TRestEventProcessManager.h"
#include "TRestLogManager.h"
#include "TRestRun.h"
#include "TRestTools.h"
#include "TRestYAMLUtils.h"

using namespace TRestTools;

std::atomic<bool> TRestManager::fStopRequested{false};

namespace {
const bool kRegistered = []() {
    // The metadata of the manager (run, pipeline, readouts...)
    TRestMetadataFieldRegistry::Instance().RegisterChildMetadata<TRestManager>();
    MetadataClassRegistry::Instance().Register(
        "TRestManager", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestManager>(instanceName, params);
        });
    return true;
}();
}  // namespace

TRestManager::TRestManager(const std::string& instanceName, const YAML::Node& node)
    : TRestMetadata(instanceName, node) {
    LoadConfig();
}

TRestManager::TRestManager(const std::string& fileName, const std::string& sectionName)
    : TRestMetadata(fileName, sectionName) {
    LoadConfig();
}

void TRestManager::LoadConfig() {
    fMetaObjects.clear();
    fProcessManager = nullptr;
    fDataSetProcessManager = nullptr;
    fDataSet = nullptr;
    fRunInfo = nullptr;

    for (const auto& element : fNode) {
        const auto key = element.first.as<std::string>();
        auto value = element.second;

        if (!value || value.IsScalar() || !value.IsMap()) continue;

        auto meta = CreateChildMetadata(key, value);
        if (!meta) continue;

        if (auto* processManager = dynamic_cast<TRestEventProcessManager*>(meta.get())) {
            fProcessManager = processManager;
        }
        if (auto* dataSetProcessManager = dynamic_cast<TRestDataSetProcessManager*>(meta.get())) {
            fDataSetProcessManager = dataSetProcessManager;
        }
        if (auto* dataSet = dynamic_cast<TRestDataSet*>(meta.get())) {
            fDataSet = dataSet;
        }
        if (auto* run = dynamic_cast<TRestRun*>(meta.get())) {
            fRunInfo = run;
        }

        meta->PrintMetadata();
        fMetaObjects.emplace_back(std::move(meta));
    }

    // After the loop: the run may be declared after the metadata that uses it
    if (fRunInfo) {
        for (const auto& meta : fMetaObjects) {
            if (meta.get() != fRunInfo) meta->SetRunInfo(fRunInfo);
        }
    }
}

void TRestManager::Run() {
    const auto plotList = GetMetadataOfType<TRestAnalysisPlot>();
    const bool plots = !plotList.empty();
    // Datasets: generation (TRestDataSet) and/or pipeline (TRestDataSetProcessManager), no TRestRun nor
    // event pipeline
    if (fDataSet || fDataSetProcessManager) {
        if (fProcessManager || fRunInfo) {
            throw std::runtime_error(
                "TRestManager::Run - a TRestDataSet or a TRestDataSetProcessManager works on datasets: the "
                "manager cannot have a TRestRun nor a TRestEventProcessManager");
        }
        if (fDataSet) {
            if (fDataSet->fFilePattern.empty()) {
                throw std::runtime_error("TRestManager::Run - the TRestDataSet '" + fDataSet->GetName() +
                                         "' has no filePattern (or --i)");
            }
            if (fDataSet->fOutputFileName.empty() && !fDataSetProcessManager) {
                throw std::runtime_error("TRestManager::Run - the TRestDataSet '" + fDataSet->GetName() +
                                         "' has no outputFileName (or --o)");
            }
            fDataSet->Generate(GetMetadataOfType<TRestCut>());
            // Written with the name resolved ([runStart], [runTag|Mixed]...), kept in fOutputFileName; with a
            // dataset pipeline only if it has an outputFileName (the dataset before the processes)
            if (!fDataSet->fOutputFileName.empty()) fDataSet->Write(fDataSet->fOutputFileName);
        }
        if (fDataSetProcessManager) {
            fDataSetProcessManager->SetManager(this);
            // The dataset generated is processed in memory: only the processed one is written
            if (fDataSet) {
                fDataSetProcessManager->Run(*fDataSet);
            } else {
                fDataSetProcessManager->Run();
            }
        }
        return;
    }
    // Only plots (RunPlots): each one with its own input, no TRestRun
    if (fProcessManager == nullptr && fRunInfo == nullptr && plots) return;
    if (fProcessManager == nullptr && plots) {
        throw std::runtime_error(
            "TRestManager::Run - a manager with only plots has no TRestRun: remove the TRestRun section '" +
            fRunInfo->GetName() +
            "', the input is the inputFileName of each TRestAnalysisPlot (--i sets it when there is no "
            "TRestRun)");
    }
    if (fProcessManager == nullptr) {
        throw std::runtime_error(
            "TRestManager::Run - no TRestEventProcessManager configured under manager section (a TRestRun is "
            "the "
            "input of the pipeline; for only plots, the input is the inputFileName of each "
            "TRestAnalysisPlot, "
            "or --i)");
    }
    if (fRunInfo == nullptr) {
        throw std::runtime_error("TRestManager::Run - no TRestRun configured under manager section.");
    }

    // The plots without inputFileName are made with the output of the pipeline
    for (const auto* plot : plotList) {
        if (plot->fInputFileName.empty() && fRunInfo->HasNullOutput()) {
            throw std::runtime_error("TRestManager::Run - the TRestAnalysisPlot '" + plot->GetName() +
                                     "' is made with the output of the pipeline: the TRestRun needs an "
                                     "outputFileName");
        }
    }

    if (!fileExists(fRunInfo->GetInputFileName())) {
        throw std::runtime_error("TRestManager::Run - input file " + fRunInfo->GetInputFileName() +
                                 " not found");
    }

    fProcessManager->SetManager(this);

    const unsigned int nThreads = fProcessManager->fNThreads;
    if (nThreads > 1) {
        RunMultithreaded(nThreads);
    } else {
        try {
            fProcessManager->Run();
        } catch (...) {
            // The output opened by this run has partial trees and no metadata (rejected as a REST file):
            // removed, as the outputs of the threads (a file of a previous run, not opened, is kept)
            if (fRunInfo->HasOutputFileOpen() && !fRunInfo->HasNullOutput()) {
                const std::string output = fRunInfo->GetOutputFile()->GetName();
                fRunInfo->CloseFiles();
                std::error_code error;
                if (std::filesystem::remove(output, error)) {
                    RESTError << "TRestManager: the run failed, its output " << output << " removed"
                              << RESTendl;
                }
            }
            throw;
        }
    }

    if (fRunInfo->HasNullOutput()) {
        RESTError << "TRestManager: no outputFileName in the TRestRun, nothing has been saved" << RESTendl;
    }
}

void TRestManager::RunMultithreaded(unsigned int nThreads) {
    if (nThreads <= 1) {
        fProcessManager->Run();
        return;
    }

    // A process creating the events (e.g. from a DAQ file) reads them sequentially from the start
    if (fProcessManager->HasGenerator()) {
        RESTWarning << "TRestManager::RunMultithreaded: a process creates the events from its input, running "
                       "single-thread."
                    << RESTendl;
        fProcessManager->Run();
        return;
    }

    long long totalEntries = fProcessManager->fEventsToProcess;

    // Not beyond the entries of the input file
    const long long inputEntries = fRunInfo->GetEntries();
    if (totalEntries <= 0 || (inputEntries > 0 && totalEntries > inputEntries)) {
        totalEntries = inputEntries;
    }

    if (totalEntries <= 0) {
        RESTError << "TRestManager::RunMultithreaded: cannot determine the number of entries to run, falling "
                     "back to single-thread."
                  << RESTendl;
        fProcessManager->Run();
        return;
    }

    auto [runKeyOrig, runNodeOrig] = TRestYAMLUtils::GetMetadataClass(fNode, "TRestRun");
    if (runNodeOrig && !runNodeOrig.IsNull()) {
        TRestYAMLUtils::OverrideParam(runNodeOrig, "runNumber", std::to_string(fRunInfo->GetRunNumber()));
    }

    const std::string baseOutput = fRunInfo->GetOutputFileName();
    // Without output (/dev/null) the threads do not write either, and there is nothing to merge
    const bool nullOutput = fRunInfo->HasNullOutput();
    std::filesystem::path outPath(baseOutput);
    const std::string stem = outPath.stem().string();
    const std::string ext = outPath.extension().string();
    const std::string dir = outPath.parent_path().string();

    const long long chunk = totalEntries / nThreads;
    std::vector<std::pair<long long, long long>> ranges(nThreads);
    for (unsigned int t = 0; t < nThreads; ++t) {
        ranges[t] = {t * chunk, (t == nThreads - 1) ? totalEntries : (t + 1) * chunk};
    }

    // The configuration of the threads: the scalars of the manager and the sections that are their own (the
    // run, the pipeline, and the cuts, compiled against the analysis tree of each run; by type, also derived
    // classes). The other metadata (readouts, media...) are those of this manager, shared read only, not
    // created again for each thread. The sections are named as their metadata (CreateChildMetadata)
    std::set<std::string> threadSections;
    std::vector<TRestMetadata*> sharedMetadata;
    for (const auto& meta : fMetaObjects) {
        const TRestMetadata* object = meta.get();
        if (dynamic_cast<const TRestRun*>(object) || dynamic_cast<const TRestEventProcessManager*>(object) ||
            dynamic_cast<const TRestCut*>(object)) {
            threadSections.insert(meta->GetName());
        } else {
            sharedMetadata.push_back(meta.get());
        }
    }
    YAML::Node threadTemplate(YAML::NodeType::Map);
    for (const auto& element : fNode) {
        const auto key = element.first.as<std::string>();
        const YAML::Node& value = element.second;
        if (value && value.IsMap() && threadSections.count(key) == 0 &&
            (!value["name"] || threadSections.count(value["name"].as<std::string>()) == 0))
            continue;
        threadTemplate[key] = YAML::Clone(value);
    }

    std::vector<std::string> threadOutputs(nThreads);
    // Entries saved by each thread (their runs fill, not this one), and the exception of each thread: an
    // exception escaping a std::thread would terminate the program
    std::vector<long long> threadEntriesSaved(nThreads, 0);
    std::vector<std::exception_ptr> threadErrors(nThreads);
    // The configuration of the pipeline of thread 0 after its run: its processes initialised
    YAML::Node pipelineAfterRun;
    const bool stopRequestedBefore = StopRequested();
    std::vector<std::thread> workers;

    for (unsigned int t = 0; t < nThreads; ++t) {
        threadOutputs[t] = (dir.empty() ? "" : dir + "/") + stem + ".thread" + std::to_string(t) + ext;
        if (nullOutput) threadOutputs[t] = baseOutput;

        workers.emplace_back([this, t, &ranges, &threadOutputs, &threadEntriesSaved, &threadErrors,
                              &threadTemplate, &sharedMetadata, &pipelineAfterRun] {
            std::unique_ptr<TRestManager> threadManager;
            try {
                YAML::Node threadManagerNode;
                {
                    const std::lock_guard<std::recursive_mutex> clone(TRestTools::GetGeometryMutex());
                    threadManagerNode = YAML::Clone(threadTemplate);
                }

                auto [runKey, runNode] = TRestYAMLUtils::GetMetadataClass(threadManagerNode, "TRestRun");
                auto [pipeKey, pipeNode] =
                    TRestYAMLUtils::GetMetadataClass(threadManagerNode, "TRestEventProcessManager");
                if (!runNode || runNode.IsNull() || !pipeNode || pipeNode.IsNull()) {
                    throw std::runtime_error(
                        "TRestManager::RunMultithreaded - TRestRun or TRestEventProcessManager section not "
                        "found");
                }

                TRestYAMLUtils::OverrideParam(runNode, "outputFileName", threadOutputs[t]);
                TRestYAMLUtils::OverrideParam(pipeNode, "nThreads", std::string("1"));

                {
                    // Created in turns (ROOT keeps global state), as the processes are initialized
                    // (TRestEventProcessManager::Run: response files of the drift, the avalanche...)
                    const std::lock_guard<std::recursive_mutex> setup(TRestTools::GetGeometryMutex());
                    threadManager = std::make_unique<TRestManager>(GetName(), threadManagerNode);
                    threadManager->fSharedMetadata = sharedMetadata;
                }

                auto* threadRun = threadManager->GetRunInfo();
                auto* threadPipeline = dynamic_cast<TRestEventProcessManager*>(
                    threadManager->GetMetadataClass("TRestEventProcessManager"));
                if (!threadRun || !threadPipeline) {
                    throw std::runtime_error(
                        "TRestManager::RunMultithreaded - cannot retrieve the TRestRun or the "
                        "TRestEventProcessManager of the thread");
                }

                threadPipeline->SetEntryRange(ranges[t].first, ranges[t].second);
                threadPipeline->SetManager(threadManager.get());
                threadPipeline->Run();

                // Closed and deleted in turns, as created (ROOT keeps global state: writing the last
                // baskets and the metadata, closing the files, the objects of the processes)
                const std::lock_guard<std::recursive_mutex> end(TRestTools::GetGeometryMutex());
                threadEntriesSaved[t] = threadRun->GetEntriesSaved();
                if (t == 0) pipelineAfterRun = YAML::Clone(threadPipeline->GetYAMLNode());
                threadRun->CloseFiles();
                threadManager.reset();
            } catch (...) {
                threadErrors[t] = std::current_exception();
                // The other threads stop at their next entry
                RequestStop();
            }
            if (threadManager) {
                const std::lock_guard<std::recursive_mutex> end(TRestTools::GetGeometryMutex());
                threadManager.reset();
            }
        });
    }

    for (auto& w : workers) w.join();

    // The first error is thrown, before merging; the outputs of the threads are removed
    std::exception_ptr firstError;
    for (unsigned int t = 0; t < nThreads; ++t) {
        if (!threadErrors[t]) continue;
        if (!firstError) firstError = threadErrors[t];
        try {
            std::rethrow_exception(threadErrors[t]);
        } catch (const std::exception& error) {
            RESTError << "TRestManager::RunMultithreaded: thread " << t << " failed: " << error.what()
                      << RESTendl;
        } catch (...) {
            RESTError << "TRestManager::RunMultithreaded: thread " << t << " failed (unknown exception)"
                      << RESTendl;
        }
    }
    if (firstError) {
        // The stop was requested by the failing thread, not by the user
        if (!stopRequestedBefore) ResetStopRequest();
        if (!nullOutput) {
            std::error_code error;
            for (const auto& f : threadOutputs) std::filesystem::remove(f, error);
        }
        RESTError << "TRestManager::RunMultithreaded: a thread failed, the output of the threads is not "
                     "merged"
                  << RESTendl;
        std::rethrow_exception(firstError);
    }

    // The entries saved by this run (written with its metadata) are the ones of the threads
    long long entriesSaved = 0;
    for (const auto entries : threadEntriesSaved) entriesSaved += entries;
    fRunInfo->SetEntriesSaved(entriesSaved);

    // The processes of this pipeline are not initialised, only those of the threads: the stored
    // configuration of the processes (SaveMetadata) is that of thread 0 after its run, with the values
    // resolved by InitProcess (e.g. taken from the readout or the medium), as with one thread. The scalars of
    // the pipeline (nThreads) stay those of this one
    if (pipelineAfterRun && pipelineAfterRun.IsMap()) {
        YAML::Node pipelineNode = fProcessManager->GetYAMLNode();
        for (const auto& element : pipelineAfterRun) {
            if (element.second.IsMap()) pipelineNode[element.first.as<std::string>()] = element.second;
        }
    }

    if (nullOutput) return;

    // Entry by entry (not fast): the trees of the threads end with partial baskets, a fast merge would keep
    // them (one basket per branch and thread, a larger file). No merge options: TTree::Merge takes any
    // option containing "fast" (also "no-fast") as the fast method
    TFileMerger merger(kFALSE);
    merger.SetFastMethod(kFALSE);
    merger.OutputFile(baseOutput.c_str(), "RECREATE");
    for (unsigned int t = 0; t < nThreads; ++t) merger.AddFile(threadOutputs[t].c_str());
    if (!merger.Merge()) {
        throw std::runtime_error("TRestManager::RunMultithreaded - error merging output files");
    }
    for (const auto& f : threadOutputs) std::filesystem::remove(f);

    fRunInfo->OpenOutputFile(baseOutput, "UPDATE");

    if (StopRequested()) {
        RESTError << "TRestManager::RunMultithreaded: Stop requested, output file may be cropped" << RESTendl;
    }

    RESTLog << "TRestManager: " << nThreads << " file merged in " << baseOutput << RESTendl;
}

void TRestManager::SaveMetadata() {
    // Without pipeline (only plots) there is no output file
    if (fRunInfo == nullptr || !fRunInfo->HasOutputFileOpen()) return;

    std::vector<TRestMetadata*> current;
    for (const auto& meta : fMetaObjects) current.push_back(meta.get());
    fRunInfo->AddHistoricMetadata(current);

    // Last saved event type, the one selected when the file is opened (otherwise the one of the input file)
    if (fProcessManager && !fProcessManager->GetOutputEvent().empty())
        fRunInfo->SetOutputEvent(fProcessManager->GetOutputEvent());

    for (const auto& meta : fMetaObjects) {
        fRunInfo->AddMetadata(meta.get());
    }
}

void TRestManager::RunPlots() {
    const auto plots = GetMetadataOfType<TRestAnalysisPlot>();
    if (plots.empty()) return;
    // The output of the pipeline, for the plots without inputFileName; closed, so the plots can update it
    // (outputFileName of each plot)
    std::string pipelineOutput;
    if (fProcessManager && fRunInfo) {
        pipelineOutput = fRunInfo->GetOutputFileName();
        fRunInfo->CloseFiles();
    }
    if (fDataSet) pipelineOutput = fDataSet->fOutputFileName;
    if (fDataSetProcessManager) pipelineOutput = fDataSetProcessManager->fWrittenFileName;
    for (auto* plot : plots) {
        const std::string fileName = plot->fInputFileName.empty() ? pipelineOutput : plot->fInputFileName;
        if (fileName.empty()) {
            throw std::runtime_error("TRestManager::RunPlots - the TRestAnalysisPlot '" + plot->GetName() +
                                     "' has no input: its inputFileName (or --i), or a pipeline");
        }
        plot->PlotCombinedCanvas(fileName, this);
    }
}
