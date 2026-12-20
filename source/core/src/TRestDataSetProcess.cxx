/// \class TRestDataSetProcess
/// Process of a TRestDataSetProcessManager: computes its parameters from a reference dataset (e.g.
/// the calibration line from the peaks of a calibration) and adds columns to the dataset processed with them.
///
/// A process works in two steps, called by the manager for each dataset:
/// 1. ObtainParameters: the parameters (results, registered fields) are read from the reference if it was
///    processed by this process, otherwise computed on it (ComputeParameters, implemented by each process:
///    peak fits in TRestDataSetCalibration and TRestDataSetGainMap, PDFs in TRestDataSetLogOdds). The
///    reference is only read, its columns are not changed.
/// 2. Apply: the columns computed with the parameters are added to the dataset processed (e.g. the
///    calibrated energy of a background with the parameters of a calibration).
///
/// Parameters common to all the dataset processes:
/// * referenceFileName: dataset where the parameters are computed, used as it is (the previous processes
///   of the pipeline are not applied to it). Empty: the dataset processed, with the columns of the
///   previous processes. A pattern (* and ?) must match a single dataset, unless referenceSelection is
///   given. `restManager --r <process>=<file>` sets it.
/// * referenceSelection: how a dataset is chosen among those matching referenceFileName: "closest" in time
///   to the dataset processed (the smallest gap between their start and end times, 0 if they overlap;
///   then the closest middle times, then the first by name), e.g. the calibration taken nearest to a
///   background. Empty (default): a single match. Another value throws at configuration.
/// * cuts: names of the TRestCut (defined in the manager) applied to the reference; they can use run
///   parameters, dates and units as those of TRestDataSet (GetCutExpression).
///
/// If the reference has in its metadata a process with the same name and class (a dataset processed by
/// it), its stored configuration, with its results, is used and nothing is computed.
///
/// Results:
/// * referenceUsed: the dataset used as reference (chosen by referenceSelection).
/// * parametersFileName: the dataset where the parameters were computed. The same as referenceUsed unless
///   they were read from it: then the one where they were originally computed (stored with them), e.g. a
///   background B with a calibration A as reference, A processed with the parameters computed on C:
///   referenceUsed is A and parametersFileName is C.
///
/// The objects of a process (spectra, fits, PDFs) are in the folder RESTDataSetStore/<class>/<name> of the
/// dataset (e.g. RESTDataSetStore/TRestDataSetCalibration/calib), its configuration with the results in
/// RESTMetadataStore as any metadata.
///
/// \code{.yaml}
/// calib:
///   class: TRestDataSetCalibration   # a derived class, with its own keys
///   referenceFileName: "Dataset_Calibration_*.root"
///   referenceSelection: closest
///   cuts: ["energy"]
///   # referenceUsed and parametersFileName are results, written by REST
/// \endcode

#include "TRestDataSetProcess.h"

#include <TDirectory.h>
#include <TFile.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>

#include "TRestCut.h"
#include "TRestDataSet.h"
#include "TRestManager.h"
#include "TRestTools.h"
#include "TRestYAMLUtils.h"

static const bool TRestDataSetProcess_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestDataSetProcess>("referenceFileName", &TRestDataSetProcess::fReferenceFileName);
    reg.RegisterField<TRestDataSetProcess>("referenceSelection", &TRestDataSetProcess::fReferenceSelection);
    reg.RegisterField<TRestDataSetProcess>("cuts", &TRestDataSetProcess::fCutNames);
    reg.RegisterField<TRestDataSetProcess>("referenceUsed", &TRestDataSetProcess::fReferenceUsed);
    reg.RegisterField<TRestDataSetProcess>("parametersFileName", &TRestDataSetProcess::fParametersFileName);
    return true;
}();

std::string TRestDataSetProcess::AsDouble(ROOT::RDF::RNode& frame, const std::string& column) const {
    const std::string type = frame.GetColumnType(column);
    if (type == "double" || type == "Double_t") return column;
    const std::string name = fName + "_" + column + "_double";
    if (!frame.HasColumn(name)) frame = frame.Define(name, "static_cast<double>(" + column + ")");
    return name;
}

void TRestDataSetProcess::CheckFolds(const std::string& context, int folds, const std::string& foldColumn) {
    if (folds < 1) throw std::runtime_error(context + ": folds " + std::to_string(folds) + " (at least 1)");
    if (folds > 1 && foldColumn.empty()) throw std::runtime_error(context + ": folds without foldColumn");
}

std::string TRestDataSetProcess::GetFoldExpression(int folds, const std::string& foldColumn) {
    if (folds == 1) return "0";
    const std::string n = std::to_string(folds) + "LL";
    return "static_cast<int>((static_cast<long long>(" + foldColumn + ") % " + n + " + " + n + ") % " + n +
           ")";
}

/// \brief Checks the fields of the base class, called by the LoadConfig of the derived classes:
/// referenceSelection empty or "closest" (normalised, any case), also without referenceFileName (a typo
/// would otherwise pass until a reference pattern is given). Throws std::invalid_argument otherwise.
void TRestDataSetProcess::CheckBaseConfig() {
    if (!fReferenceSelection.empty()) {
        fReferenceSelection =
            TRestTools::NormalizeOption("referenceSelection", fReferenceSelection, {"closest"});
    }
}

void TRestDataSetProcess::LoadStoredConfig(const YAML::Node& config) {
    SetYAMLNode(TRestYAMLUtils::Detach(config));
    LoadConfig();
}

std::string TRestDataSetProcess::ResolveReference(const TRestDataSet& dataSet) const {
    const std::string context = GetClassName() + " '" + fName + "'";
    if (fReferenceFileName.empty()) return dataSet.fInputFileName;
    std::vector<std::string> files;
    for (const auto& file : TRestTools::GetFilesMatchingPattern(fReferenceFileName))
        files.push_back(TRestTools::GetFullPath(file));
    if (files.empty()) throw std::runtime_error(context + ": no file matches " + fReferenceFileName);
    if (files.size() == 1) return files.front();
    if (fReferenceSelection.empty()) {
        throw std::runtime_error(context + ": " + std::to_string(files.size()) + " files match " +
                                 fReferenceFileName + " (give one, or referenceSelection: closest)");
    }

    // The closest in time: the smallest gap between the times of the datasets, then the closest middles
    const double start = dataSet.GetStartTime(), end = dataSet.GetEndTime();
    std::string closest;
    std::pair<double, double> best = {std::numeric_limits<double>::infinity(), 0};
    for (const auto& fileName : files) {
        std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "READ"));
        const auto runs = file && !file->IsZombie() ? TRestDataSet::ReadRuns(file.get()) : std::nullopt;
        if (!runs || runs->empty()) throw std::runtime_error(context + ": " + fileName + " is not a dataset");
        double referenceStart = runs->front().run->GetStartTime(),
               referenceEnd = runs->front().run->GetEndTime();
        for (const auto& run : *runs) {
            referenceStart = std::min(referenceStart, run.run->GetStartTime());
            referenceEnd = std::max(referenceEnd, run.run->GetEndTime());
        }
        const double gap = std::max({0., referenceStart - end, start - referenceEnd});
        const double middles = std::abs((referenceStart + referenceEnd) / 2 - (start + end) / 2);
        if (std::make_pair(gap, middles) < best) {
            best = {gap, middles};
            closest = fileName;
        }
    }
    RESTInfo << context << ": reference " << closest << ", the closest in time of " << files.size()
             << " (gap " << best.first << " s)" << RESTendl;
    return closest;
}

std::string TRestDataSetProcess::GetCutExpression(const TRestDataSet& dataSet, ROOT::RDF::RNode& frame,
                                                  const std::vector<std::string>& cutNames) const {
    const std::vector<TRestCut*> cuts =
        fManager ? fManager->GetMetadataOfType<TRestCut>() : std::vector<TRestCut*>{};
    const std::string expression =
        TRestCut::JoinExpressions(cuts, cutNames, GetClassName() + " '" + fName + "' (cuts of the manager)");
    return expression.empty() ? expression : dataSet.ExpandExpression(frame, expression);
}

void TRestDataSetProcess::ObtainParameters(const TRestDataSet& dataSet, const TRestManager* manager) {
    fManager = manager;
    // The cuts must be in the manager, also when the parameters are read (Apply may use them)
    TRestCut::JoinExpressions(manager ? manager->GetMetadataOfType<TRestCut>() : std::vector<TRestCut*>{},
                              fCutNames, GetClassName() + " '" + fName + "' (cuts of the manager)");

    // A dataset generated in memory (not in a file yet) is its own reference: computed, it has no processes;
    // the reference is the file it will be written to
    const std::string referenceFile = ResolveReference(dataSet);
    const bool inMemory = referenceFile.empty();
    fReferenceUsed = inMemory ? dataSet.fOutputFileName : referenceFile;

    // The reference processed by this process: its parameters, not computed
    std::unique_ptr<TFile> file;
    YAML::Node stored;
    if (!inMemory) {
        file.reset(TFile::Open(referenceFile.c_str(), "READ"));
        if (!file || file->IsZombie()) {
            throw std::runtime_error(GetClassName() + " '" + fName + "': cannot open " + referenceFile);
        }
        stored = TRestYAMLUtils::ReadMetadataStore(file.get())[fName];
    }
    if (stored && stored.IsMap() && stored["class"] && stored["class"].as<std::string>() == GetClassName()) {
        RESTWarning << GetClassName() << " '" << fName << "': parameters read from " << referenceFile
                    << " (processed by it), not computed" << RESTendl;
        const std::string reference = fReferenceFileName;
        const std::string selection = fReferenceSelection;
        const std::vector<std::string> cuts = fCutNames;
        const std::string verbose = TRestLogManager::GetStringFromVerbose(fVerboseLevel);
        YAML::Node config = TRestYAMLUtils::Detach(stored);
        config["verbose"] = verbose;
        LoadStoredConfig(config);
        ReadObjects(GetStoreDirectory(file.get(), GetClassName(), fName));
        // This configuration, with the stored results
        fReferenceFileName = reference;
        fReferenceSelection = selection;
        fReferenceUsed = referenceFile;
        fCutNames = cuts;
        UpdateYAMLFromParams<TRestDataSetProcess>(fNode);
        return;
    }
    file.reset();

    RESTInfo << GetClassName() << " '" << fName << "': computing the parameters on " << fReferenceUsed
             << RESTendl;
    // The cuts applied to the reference
    auto compute = [this](const TRestDataSet& reference) {
        ROOT::RDF::RNode frame = reference.GetDataFrame();
        const std::string cuts = GetCutExpression(reference, frame, fCutNames);
        if (!cuts.empty()) frame = frame.Filter(cuts);
        ComputeParameters(reference, frame);
    };
    if (fReferenceFileName.empty()) {
        compute(dataSet);
    } else {
        compute(TRestDataSet(referenceFile));
    }
    fParametersFileName = fReferenceUsed;
    UpdateYAMLFromParams<TRestDataSetProcess>(fNode);
}

void TRestDataSetProcess::ReadFromFile(const std::string& fileName, const std::string& name) {
    std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "READ"));
    if (!file || file->IsZombie()) {
        throw std::runtime_error(GetClassName() + ": cannot open " + fileName);
    }
    const YAML::Node store = TRestYAMLUtils::ReadMetadataStore(file.get());
    std::string instance = name;
    if (instance.empty()) instance = TRestYAMLUtils::GetMetadataClass(store, GetClassName()).first;
    const YAML::Node config = store[instance];
    if (instance.empty() || !config || !config.IsMap() || !config["class"] ||
        config["class"].as<std::string>() != GetClassName()) {
        throw std::runtime_error(GetClassName() + ": no " + GetClassName() + " '" + name + "' in " +
                                 fileName);
    }
    SetName(instance);
    LoadStoredConfig(config);
    ReadObjects(GetStoreDirectory(file.get(), GetClassName(), instance));
}

TDirectory* TRestDataSetProcess::GetStoreDirectory(TFile* file, const std::string& className,
                                                   const std::string& name) {
    if (!file) return nullptr;
    return file->GetDirectory((kStoreDirectory + "/" + className + "/" + name).c_str());
}

void TRestDataSetProcess::Save(TFile* file) {
    WriteMetadata(file);
    TDirectory* store = file->mkdir(kStoreDirectory.c_str(), "", true);
    TDirectory* classDirectory = store ? store->mkdir(GetClassName().c_str(), "", true) : nullptr;
    if (classDirectory && classDirectory->GetDirectory(fName.c_str())) classDirectory->rmdir(fName.c_str());
    TDirectory* directory = classDirectory ? classDirectory->mkdir(fName.c_str()) : nullptr;
    if (!directory) {
        throw std::runtime_error(GetClassName() + " '" + fName + "': cannot create its folder in " +
                                 file->GetName());
    }
    directory->cd();
    WriteObjects(directory);
    file->cd();
}

void TRestDataSetProcess::UpdateFile(const std::string& fileName) {
    std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "UPDATE"));
    if (!file || file->IsZombie()) {
        throw std::runtime_error(GetClassName() + " '" + fName + "': cannot open " + fileName);
    }
    Save(file.get());
    // Also in the processing of the runs that have it
    TRestDataSet::UpdateProcessings(file.get(), fName, fNode);
    file->Close();
    RESTInfo << GetClassName() << " '" << fName << "' updated in " << fileName
             << " (the columns of the dataset are not recomputed)" << RESTendl;
}
