#include "TRestDataSetTMVA.h"

#include <TCanvas.h>
#include <TCut.h>
#include <TDirectory.h>
#include <TLegend.h>
#include <TMVA/Config.h>
#include <TMVA/DataLoader.h>
#include <TMVA/Factory.h>
#include <TMVA/MethodBDT.h>
#include <TMVA/MethodBase.h>
#include <TMVA/ROCCurve.h>
#include <TMVA/Reader.h>
#include <TMVA/Types.h>
#include <TMemFile.h>
#include <TROOT.h>
#include <TTree.h>
#include <unistd.h>

#include <ROOT/RVec.hxx>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "TRestDataSet.h"
#include "TRestTools.h"

/// \class TRestDataSetTMVA
///
/// Multivariate classifier of ROOT TMVA, a process of TRestDataSetProcessManager. A method of TMVA (a
/// boosted decision tree, BDT, by default) is trained to separate a signal, the reference (referenceFileName
/// with the cuts, see TRestDataSetProcess), from a background (backgroundFileName with backgroundCuts), with
/// the `observables` as input variables; the column `<name>_score` with its score is added to the dataset
/// processed. For a BDT, the higher the score, the more signal-like the entry.
///
/// The events of both samples are split in training and test samples (`splitOptions`); the method is
/// trained with the first and evaluated with the second. The entries are given to TMVA in the order of
/// their keys (runIndex, eventID, subEventID), so the split (SplitMode=Random, with its fixed seed) is the
/// same in every run, also with the implicit multithreading of ROOT. With `folds` N >= 2 (cross-training),
/// the entries are split instead by the value of an integer column (`foldColumn`, eventID by default) modulo
/// N: a method is trained per fold k with the entries of the other folds, tested with those of fold k, and
/// scores the entries of fold k of any dataset. With 2 folds and eventID, the method trained with the
/// even events scores the odd ones and the other way round: every entry of the samples trains one of the
/// methods and is scored by the other, which never saw it. The entries with an observable that is not finite
/// (NaN or inf, e.g. the first entry of TRestDataSetTardis, or a combined column without match), or out of
/// its range (`ranges`), are left out of the training (the log gives their numbers) and get a NaN score (a
/// selection never keeps them: as the reference has them too, the cut set on its score counts them as
/// rejected). The ranges are sanity cuts, as the ranges of the PDFs of TRestDataSetLogOdds: an observable
/// with a long tail (e.g. a few entries 1e4 times larger than the bulk) spreads the cuts tried by a BDT
/// (`nCuts` between the minimum and the maximum) over the tail, and the bulk falls in a single interval. The
/// weights of the trained method (TMVA XML) are stored in the configuration (`weights`): a dataset processed
/// by this process can be the reference of another, which is then classified with the same method, not
/// trained again.
///
/// ### Parameters
/// * observables: columns of the datasets, the input variables of the method.
/// * ranges: optional map of observable to its range [min, max) (min included, max excluded, as the
///   histograms of TRestDataSetLogOdds); the observables without range are not limited.
/// * backgroundFileName: background dataset (a pattern must match a single dataset).
/// * backgroundCuts: names of the TRestCut of the manager applied to the background.
/// * method: method of TMVA (BDT by default; Likelihood, Fisher, MLP...).
/// * options: options of the method (TMVA option string, e.g. "NTrees=800:MaxDepth=3" for a BDT).
/// * splitOptions: options of TMVA::DataLoader::PrepareTrainingAndTestTree
///   ("SplitMode=Random:NormMode=NumEvents:!V": half of the events of each sample for training); with
///   folds >= 2 only its normalization (NormMode), the split given by the folds.
/// * folds: number of folds (1 by default: a single method and `splitOptions`).
/// * foldColumn: integer column giving the fold of an entry, its value modulo `folds` (eventID).
/// * referenceFileName, cuts: the signal, see TRestDataSetProcess.
///
/// ### Results
/// * weights: the trained methods (TMVA XML), one per fold.
/// * rocIntegral: area under the ROC curve of the test sample (with folds, of all the test samples
///   together, each entry scored by the method of its fold).
/// * separation: separation of the score between signal and background in the test sample,
///   <S²> = 1/2 sum (s - b)² / (s + b) over the bins of the normalized distributions (0 for identical
///   distributions, 1 for disjoint ones).
/// * ksSignal, ksBackground: Kolmogorov test of the score between the training and test samples, of the
///   signal and the background (small values: overtraining).
/// * variableSeparation: separation of each observable between signal and background (whole samples), in
///   the order of `observables`, independent of the method.
/// * variableImportance: importance of each observable in a BDT (MethodBDT::GetVariableImportance), in the
///   order of `observables`, the mean of the folds; empty for the other methods (their ranking is in the
///   log of TMVA, verbose debug).
/// * referenceUsed, parametersFileName: see TRestDataSetProcess.
///
/// Objects (folder RESTDataSetStore/TRestDataSetTMVA/<name> of the output dataset): the ROC curve of the
/// test sample `roc` (background rejection versus signal efficiency), the score distributions of the test
/// sample `score_signal` and `score_background`, and of the training sample `score_signal_train` and
/// `score_background_train` (100 bins); with folds, those of all the folds together (an entry is in the
/// training samples of N - 1 folds).
///
/// DrawResults draws the ROC curve, the score distributions (overtraining check) and the separation and
/// importance of the observables; with the macro REST_ViewTMVA of restRoot for a dataset processed by it:
///
///    restRoot
///    [0] REST_ViewTMVA("Dataset_Background_TMVA.root", "bdt")
///
/// The files of TMVA (TMVA.root, weights/) are not kept. The score is computed with a TMVA::Reader per
/// thread of the data frame.
///
/// Example (in a TRestDataSetProcessManager, the cuts defined in the manager):
///
///    bdt:
///      class: "TRestDataSetTMVA"
///      referenceFileName: "Dataset_Calibration_Calibrated.root"
///      cuts: ["energy", "tracks"]
///      backgroundFileName: "Dataset_Background_Calibrated.root"
///      backgroundCuts: ["tracks"]
///      method: "BDT"
///      options: "NTrees=800:MinNodeSize=2.5%:MaxDepth=3:BoostType=AdaBoost:AdaBoostBeta=0.5:nCuts=20"
///      observables: ["tckAna_MaxTrack_XYZ_SigmaZ2", "tckAna_MaxTrackEnergyRatio"]
///      ranges:
///        tckAna_MaxTrack_XYZ_SigmaZ2: [0, 30]
///      folds: 2  # trained with the even eventIDs to score the odd ones, and the other way round
///
/// Differences with the TRestDataSetTMVA and TRestDataSetTMVAClassification of the framework pull request
/// #448 (not merged): a single process of a dataset pipeline, training (ComputeParameters) and
/// classification (Apply); a method per process (several processes to compare methods); the weights stored
/// in the dataset instead of a weights file; the cuts are TRestCut of the manager by name.

static const bool TRestDataSetTMVA_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestDataSetTMVA>("observables", &TRestDataSetTMVA::fObservables);
    reg.RegisterField<TRestDataSetTMVA>("ranges", &TRestDataSetTMVA::fRanges);
    reg.RegisterField<TRestDataSetTMVA>("backgroundFileName", &TRestDataSetTMVA::fBackgroundFileName);
    reg.RegisterField<TRestDataSetTMVA>("backgroundCuts", &TRestDataSetTMVA::fBackgroundCutNames);
    reg.RegisterField<TRestDataSetTMVA>("method", &TRestDataSetTMVA::fMethod);
    reg.RegisterField<TRestDataSetTMVA>("options", &TRestDataSetTMVA::fOptions);
    reg.RegisterField<TRestDataSetTMVA>("splitOptions", &TRestDataSetTMVA::fSplitOptions);
    reg.RegisterField<TRestDataSetTMVA>("folds", &TRestDataSetTMVA::fFolds);
    reg.RegisterField<TRestDataSetTMVA>("foldColumn", &TRestDataSetTMVA::fFoldColumn);
    reg.RegisterField<TRestDataSetTMVA>("weights", &TRestDataSetTMVA::fWeights);
    reg.RegisterField<TRestDataSetTMVA>("rocIntegral", &TRestDataSetTMVA::fROCIntegral);
    reg.RegisterField<TRestDataSetTMVA>("separation", &TRestDataSetTMVA::fSeparation);
    reg.RegisterField<TRestDataSetTMVA>("ksSignal", &TRestDataSetTMVA::fKSSignal);
    reg.RegisterField<TRestDataSetTMVA>("ksBackground", &TRestDataSetTMVA::fKSBackground);
    reg.RegisterField<TRestDataSetTMVA>("variableSeparation", &TRestDataSetTMVA::fVariableSeparation);
    reg.RegisterField<TRestDataSetTMVA>("variableImportance", &TRestDataSetTMVA::fVariableImportance);
    return true;
}();

namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestDataSetTMVA", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestDataSetTMVA>(instanceName, params);
        });
    return true;
}();

/// Number of bins of the distributions (scores and observables)
constexpr int kBins = 100;
/// Names of the score distributions: signal and background, test and training samples
const std::vector<std::string> kScoreNames = {"score_signal", "score_background", "score_signal_train",
                                              "score_background_train"};

/// Separation <S²> = 1/2 sum (s - b)² / (s + b) of two distributions (same binning), normalized to 1
double Separation(const TH1D& signal, const TH1D& background) {
    const double integralS = signal.Integral(), integralB = background.Integral();
    if (integralS <= 0 || integralB <= 0) return 0;
    double separation = 0;
    for (int bin = 1; bin <= signal.GetNbinsX(); bin++) {
        const double s = signal.GetBinContent(bin) / integralS, b = background.GetBinContent(bin) / integralB;
        if (s + b > 0) separation += (s - b) * (s - b) / (s + b);
    }
    return separation / 2;
}

/// Range [min, max] of the values of two samples, widened so that the maximum is inside the last bin
std::pair<double, double> Range(const std::vector<double>& a, const std::vector<double>& b) {
    double min = std::numeric_limits<double>::max(), max = std::numeric_limits<double>::lowest();
    for (const auto* values : {&a, &b}) {
        for (double value : *values) {
            min = std::min(min, value);
            max = std::max(max, value);
        }
    }
    if (min > max) return {0, 1};
    const double margin = max > min ? (max - min) * 1e-6 : 0.5;
    return {min, max + margin};
}

/// Histogram (not attached to any directory) of values in a range
std::unique_ptr<TH1D> MakeHistogram(const std::string& name, const std::string& title,
                                    const std::vector<double>& values, std::pair<double, double> range) {
    auto histogram = std::make_unique<TH1D>(name.c_str(), title.c_str(), kBins, range.first, range.second);
    histogram->SetDirectory(nullptr);
    for (double value : values) histogram->Fill(value);
    return histogram;
}

/// True if all the values are finite and in their range [min, max)
bool InRanges(const ROOT::RVecD& values, const std::vector<std::pair<double, double>>& ranges) {
    for (size_t i = 0; i < values.size(); i++) {
        if (!std::isfinite(values[i]) || values[i] < ranges[i].first || values[i] >= ranges[i].second)
            return false;
    }
    return true;
}

/// The entries of a sample: the values of the observables (a vector per observable) and the fold of each
/// entry
struct Sample {
    std::vector<std::vector<double>> values;
    std::vector<int> folds;
    size_t Size() const { return folds.size(); }
};

/// Some entries of a sample (their indices, in order), those of a training or a test
struct SampleEntries {
    const Sample* sample = nullptr;
    std::vector<size_t> indices;
    size_t Size() const { return indices.size(); }
};

/// Tree in memory (not attached to any directory) with a double branch per observable, filled with some
/// entries of a sample
std::unique_ptr<TTree> MakeTree(const std::string& name, const std::vector<std::string>& observables,
                                const SampleEntries& entries) {
    TDirectory::TContext context(nullptr);
    auto tree = std::make_unique<TTree>(name.c_str(), name.c_str());
    std::vector<double> row(observables.size());
    for (size_t i = 0; i < observables.size(); i++)
        tree->Branch(observables[i].c_str(), &row[i], (observables[i] + "/D").c_str());
    const auto& values = entries.sample->values;
    for (size_t entry : entries.indices) {
        for (size_t i = 0; i < observables.size(); i++) row[i] = values[i][entry];
        tree->Fill();
    }
    tree->ResetBranchAddresses();
    return tree;
}

/// The keys of the entries of a data frame (runIndex, eventID, subEventID; a key column missing, as in
/// hand-made datasets, is 0 for all), booked with its other results
struct EntryKeys {
    std::vector<ROOT::RDF::RResultPtr<std::vector<int>>> columns;
    explicit EntryKeys(ROOT::RDF::RNode& frame) {
        for (const std::string name : {"runIndex", "eventID", "subEventID"}) {
            if (frame.HasColumn(name)) columns.push_back(frame.Take<int>(name));
        }
    }
    /// The order of the entries (n of them) by their keys, the order of the frame for equal keys
    std::vector<size_t> Order(size_t n) {
        std::vector<size_t> order(n);
        std::iota(order.begin(), order.end(), 0);
        std::vector<const std::vector<int>*> keys;
        for (auto& column : columns) keys.push_back(&*column);
        std::stable_sort(order.begin(), order.end(), [&keys](size_t a, size_t b) {
            for (const auto* key : keys) {
                if ((*key)[a] != (*key)[b]) return (*key)[a] < (*key)[b];
            }
            return false;
        });
        return order;
    }
};

/// The entries of a data frame (the values of the observables and the folds) in the order of their keys
/// (runIndex, eventID, subEventID; Take gives another order in each run with implicit multithreading, and
/// TMVA splits a sample with SplitMode=Random by its order), without those with a value that is not finite
/// (e.g. NaN, the first entry of TRestDataSetTardis) or out of its range in some observable: their numbers
/// in `notFinite` and `outOfRange`
Sample TakeValues(std::vector<ROOT::RDF::RResultPtr<std::vector<double>>>& results,
                  ROOT::RDF::RResultPtr<std::vector<int>>& folds, EntryKeys& keys,
                  const std::vector<std::pair<double, double>>& ranges, size_t& notFinite,
                  size_t& outOfRange) {
    // Read in place (not copied): only the entries kept are copied
    std::vector<const std::vector<double>*> values;
    for (auto& result : results) values.push_back(&*result);
    const std::vector<int>& entryFolds = *folds;
    const std::vector<size_t> order = keys.Order(entryFolds.size());
    notFinite = outOfRange = 0;
    Sample kept;
    kept.values.resize(values.size());
    ROOT::RVecD entryValues(values.size());
    for (const size_t entry : order) {
        for (size_t i = 0; i < values.size(); i++) entryValues[i] = (*values[i])[entry];
        if (!InRanges(entryValues, ranges)) {
            const bool finite = std::all_of(entryValues.begin(), entryValues.end(),
                                            [](double value) { return std::isfinite(value); });
            (finite ? outOfRange : notFinite)++;
            continue;
        }
        for (size_t i = 0; i < values.size(); i++) kept.values[i].push_back(entryValues[i]);
        kept.folds.push_back(entryFolds[entry]);
    }
    return kept;
}

/// The entries of a sample in a fold (inFold) or out of it (indices: the values are not copied)
SampleEntries FoldEntries(const Sample& sample, int fold, bool inFold) {
    SampleEntries selected;
    selected.sample = &sample;
    for (size_t entry = 0; entry < sample.Size(); entry++) {
        if ((sample.folds[entry] == fold) == inFold) selected.indices.push_back(entry);
    }
    return selected;
}

/// Scores of the training or test tree of TMVA: those of the signal class and of the others
std::pair<std::vector<double>, std::vector<double>> ReadScores(TTree* tree, const std::string& method,
                                                               int signalClass) {
    std::pair<std::vector<double>, std::vector<double>> scores;
    if (!tree) return scores;
    Int_t classID = 0;
    Float_t score = 0;
    tree->SetBranchAddress("classID", &classID);
    tree->SetBranchAddress(method.c_str(), &score);
    for (Long64_t entry = 0; entry < tree->GetEntries(); entry++) {
        tree->GetEntry(entry);
        (classID == signalClass ? scores.first : scores.second).push_back(score);
    }
    tree->ResetBranchAddresses();
    return scores;
}

/// Temporary directory of the weight file of TMVA, removed with its contents at the end
class WeightsDirectory {
    std::string fPath;

   public:
    WeightsDirectory() {
        std::string pattern = (std::filesystem::temp_directory_path() / "restTMVA_XXXXXX").string();
        if (!mkdtemp(pattern.data())) throw std::runtime_error("TRestDataSetTMVA: no temporary directory");
        fPath = pattern;
    }
    ~WeightsDirectory() {
        std::error_code error;
        std::filesystem::remove_all(fPath, error);
    }
    const std::string& GetPath() const { return fPath; }
};

/// Sets the weight file directory of a booked method (protected in TMVA::MethodBase; the factory sets it
/// only with model persistence). Never instantiated: a pointer to the member named through a derived class.
struct MethodWeightFileDirectory : TMVA::MethodBase {
    static void Set(TMVA::MethodBase& method, const std::string& directory) {
        (method.*&MethodWeightFileDirectory::SetWeightFileDir)(directory.c_str());
    }
};

/// A method trained by TMVA: its weights (TMVA XML), the importance of the observables (BDT; empty for the
/// other methods), and the scores of its test and training samples (signal, background)
struct TrainedMethod {
    std::string weights;
    std::vector<double> importance;
    std::pair<std::vector<double>, std::vector<double>> test, train;
};

/// What a training needs: the name of the data loader (and of the factory), the method and its options,
/// the split options, the observables and whether TMVA prints its log
struct TrainingSetup {
    std::string name, method, options, splitOptions, context;
    std::vector<std::string> observables;
    bool debug = false;
};

/// Trains and tests a method. Without test samples (nullptr), the training samples are split by the split
/// options; with them, the training samples are used whole for the training and the test samples for the
/// test.
TrainedMethod TrainMethod(const TrainingSetup& setup, const SampleEntries& signal,
                          const SampleEntries& background, const SampleEntries* signalTest,
                          const SampleEntries* backgroundTest) {
    // Training and evaluation, the files of TMVA in memory and in a temporary directory. Without model
    // persistence: with it, the factory destroys the trained method and reads it again from its weight file
    // before the test, and the trees read lose the importance of the observables (accumulated while they
    // are built: MethodBDT::GetVariableImportance gave 0 / 0); the weight file is written after the
    // training, from the method tested.
    std::vector<std::unique_ptr<TTree>> trees;
    WeightsDirectory weightsDirectory;
    TMemFile output(("TMVA_" + setup.name + ".root").c_str(), "RECREATE");
    // The factory (its methods) destroyed before the loader
    TMVA::DataLoader loader(setup.name.c_str());
    TMVA::Factory factory(setup.name.c_str(), &output,
                          std::string(setup.debug ? "!V:!Silent" : "!V:Silent") +
                              ":!Color:!DrawProgressBar:ModelPersistence=False:AnalysisType=Classification");
    for (const auto& observable : setup.observables) loader.AddVariable(observable.c_str());
    const auto add = [&](const std::string& name, const SampleEntries& sample, bool isSignal,
                         TMVA::Types::ETreeType type) {
        trees.push_back(MakeTree(name, setup.observables, sample));
        if (isSignal) {
            loader.AddSignalTree(trees.back().get(), 1.0, type);
        } else {
            loader.AddBackgroundTree(trees.back().get(), 1.0, type);
        }
    };
    const bool split = !signalTest || !backgroundTest;
    add("Signal", signal, true, split ? TMVA::Types::kMaxTreeType : TMVA::Types::kTraining);
    add("Background", background, false, split ? TMVA::Types::kMaxTreeType : TMVA::Types::kTraining);
    if (!split) {
        add("SignalTest", *signalTest, true, TMVA::Types::kTesting);
        add("BackgroundTest", *backgroundTest, false, TMVA::Types::kTesting);
    }
    loader.PrepareTrainingAndTestTree(TCut(""), TCut(""), setup.splitOptions.c_str());
    TMVA::MethodBase* method =
        factory.BookMethod(&loader, setup.method.c_str(), setup.method.c_str(), setup.options.c_str());
    if (!method) {
        throw std::runtime_error(setup.context + ": the method " + setup.method + " cannot be booked");
    }
    MethodWeightFileDirectory::Set(*method, weightsDirectory.GetPath());
    factory.TrainAllMethods();
    if (method != factory.GetMethod(setup.name.c_str(), setup.method.c_str())) {
        throw std::runtime_error(setup.context + ": the method " + setup.method + " was not trained");
    }

    TrainedMethod trained;
    auto* bdt = dynamic_cast<TMVA::MethodBDT*>(method);
    if (bdt) trained.importance = bdt->GetVariableImportance();
    method->WriteStateToFile();
    std::ifstream weightFile(method->GetWeightFileName().Data());
    std::stringstream weights;
    weights << weightFile.rdbuf();
    trained.weights = weights.str();
    if (trained.weights.empty()) {
        throw std::runtime_error(setup.context + ": no weight file " +
                                 std::string(method->GetWeightFileName().Data()));
    }
    factory.TestAllMethods();
    factory.EvaluateAllMethods();

    const int signalClass = loader.GetDataSetInfo().GetClassInfo("Signal")->GetNumber();
    trained.test =
        ReadScores(output.Get<TTree>((setup.name + "/TestTree").c_str()), setup.method, signalClass);
    trained.train =
        ReadScores(output.Get<TTree>((setup.name + "/TrainTree").c_str()), setup.method, signalClass);
    return trained;
}

/// Values as float (the scores of TMVA, read as float)
std::vector<Float_t> AsFloat(const std::vector<double>& values) {
    return std::vector<Float_t>(values.begin(), values.end());
}
}  // namespace

TRestDataSetTMVA::TRestDataSetTMVA() : TRestDataSetProcess() { fName = "TRestDataSetTMVA"; }

TRestDataSetTMVA::TRestDataSetTMVA(const std::string& instanceName, const YAML::Node& node)
    : TRestDataSetProcess(instanceName, node) {
    LoadConfig();
}

TRestDataSetTMVA::~TRestDataSetTMVA() = default;

void TRestDataSetTMVA::LoadConfig() {
    UpdateParamsFromYAML<TRestDataSetTMVA>(fNode);
    CheckBaseConfig();
    const std::string context = "TRestDataSetTMVA '" + fName + "'";
    if (fObservables.empty()) throw std::runtime_error(context + ": no observables");
    if (fBackgroundFileName.empty()) throw std::runtime_error(context + ": no backgroundFileName");
    try {
        TMVA::Types::Instance().GetMethodType(fMethod.c_str());
    } catch (const std::exception&) {
        throw std::runtime_error(context + ": unknown method '" + fMethod + "' of TMVA");
    }
    for (const auto& [observable, range] : fRanges) {
        if (std::find(fObservables.begin(), fObservables.end(), observable) == fObservables.end())
            throw std::runtime_error(context + ": range of '" + observable + "', not in observables");
        if (!(range.first < range.second))
            throw std::runtime_error(context + ": range [min, max) of '" + observable + "' with min >= max");
    }
    CheckFolds(context, fFolds, fFoldColumn);
    UpdateYAMLFromParams<TRestDataSetTMVA>(fNode);
}

std::vector<std::pair<double, double>> TRestDataSetTMVA::GetObservableRanges() const {
    constexpr double infinity = std::numeric_limits<double>::infinity();
    std::vector<std::pair<double, double>> ranges;
    for (const auto& observable : fObservables) {
        const auto range = fRanges.find(observable);
        ranges.push_back(range != fRanges.end() ? range->second : std::make_pair(-infinity, infinity));
    }
    return ranges;
}

void TRestDataSetTMVA::ComputeParameters(const TRestDataSet&, ROOT::RDF::RNode frame) {
    const std::string context = "TRestDataSetTMVA '" + fName + "'";

    // The background dataset, with its cuts
    const auto files = TRestTools::GetFilesMatchingPattern(fBackgroundFileName);
    if (files.size() != 1) {
        throw std::runtime_error(context + ": " + std::to_string(files.size()) + " files match " +
                                 fBackgroundFileName + " (one is needed)");
    }
    const TRestDataSet backgroundDataSet(TRestTools::GetFullPath(files.front()));
    ROOT::RDF::RNode backgroundFrame = backgroundDataSet.GetDataFrame();
    const std::string backgroundCut =
        GetCutExpression(backgroundDataSet, backgroundFrame, fBackgroundCutNames);
    if (!backgroundCut.empty()) backgroundFrame = backgroundFrame.Filter(backgroundCut);

    // The values of the observables and the fold of each entry, all booked before the event loops
    std::vector<ROOT::RDF::RResultPtr<std::vector<double>>> signalResults, backgroundResults;
    for (const auto& observable : fObservables) {
        signalResults.push_back(frame.Take<double>(AsDouble(frame, observable)));
        backgroundResults.push_back(backgroundFrame.Take<double>(AsDouble(backgroundFrame, observable)));
    }
    const std::string foldColumn = fName + "_fold";
    frame = DefineColumn(frame, foldColumn, GetFoldExpression());
    backgroundFrame = DefineColumn(backgroundFrame, foldColumn, GetFoldExpression());
    auto signalFolds = frame.Take<int>(foldColumn);
    auto backgroundFolds = backgroundFrame.Take<int>(foldColumn);
    EntryKeys signalKeys(frame), backgroundKeys(backgroundFrame);
    const auto ranges = GetObservableRanges();
    size_t signalNotFinite = 0, signalOutOfRange = 0, backgroundNotFinite = 0, backgroundOutOfRange = 0;
    const Sample signal =
        TakeValues(signalResults, signalFolds, signalKeys, ranges, signalNotFinite, signalOutOfRange);
    const Sample background = TakeValues(backgroundResults, backgroundFolds, backgroundKeys, ranges,
                                         backgroundNotFinite, backgroundOutOfRange);
    if (signalNotFinite > 0 || backgroundNotFinite > 0) {
        RESTWarning << context << ": entries with an observable not finite (NaN or inf) left out of the "
                    << "training: " << signalNotFinite << " of the signal, " << backgroundNotFinite
                    << " of the background" << RESTendl;
    }
    if (signalOutOfRange > 0 || backgroundOutOfRange > 0) {
        RESTInfo << context << ": entries with an observable out of its range left out of the training: "
                 << signalOutOfRange << " of the signal, " << backgroundOutOfRange << " of the background"
                 << RESTendl;
    }
    if (signal.Size() == 0 || background.Size() == 0) {
        throw std::runtime_error(context + ": no entries in the signal (" + std::to_string(signal.Size()) +
                                 ") or the background (" + std::to_string(background.Size()) + ")");
    }
    RESTInfo << context << ": training " << fMethod << " with " << signal.Size() << " signal and "
             << background.Size() << " background entries"
             << (fFolds > 1 ? ", " + std::to_string(fFolds) + " folds of " + fFoldColumn : "") << RESTendl;

    // Separation of each observable, independent of the method
    fVariableSeparation.clear();
    for (size_t i = 0; i < fObservables.size(); i++) {
        const auto range = Range(signal.values[i], background.values[i]);
        fVariableSeparation.push_back(Separation(*MakeHistogram("s", "", signal.values[i], range),
                                                 *MakeHistogram("b", "", background.values[i], range)));
    }

    // A method, or a method per fold: trained with the other folds, tested with its fold
    TrainingSetup setup;
    setup.name = fName;
    setup.method = fMethod;
    setup.options = fOptions;
    setup.splitOptions = fSplitOptions;
    setup.context = context;
    setup.observables = fObservables;
    setup.debug = fVerboseLevel >= TRestLogManager::REST_Verbose_Level::REST_Debug;
    std::vector<TrainedMethod> methods;
    if (fFolds == 1) {
        // One fold: all the entries are in the fold 0
        methods.push_back(TrainMethod(setup, FoldEntries(signal, 0, true), FoldEntries(background, 0, true),
                                      nullptr, nullptr));
    } else {
        for (int fold = 0; fold < fFolds; fold++) {
            const SampleEntries signalTrain = FoldEntries(signal, fold, false);
            const SampleEntries backgroundTrain = FoldEntries(background, fold, false);
            const SampleEntries signalTest = FoldEntries(signal, fold, true);
            const SampleEntries backgroundTest = FoldEntries(background, fold, true);
            for (const auto* sample : {&signalTrain, &backgroundTrain, &signalTest, &backgroundTest}) {
                if (sample->Size() == 0) {
                    throw std::runtime_error(context + ": fold " + std::to_string(fold) +
                                             " without training or test entries of the signal or the "
                                             "background");
                }
            }
            RESTInfo << context << ": fold " << fold << ", training with " << signalTrain.Size()
                     << " signal and " << backgroundTrain.Size() << " background entries, test with "
                     << signalTest.Size() << " and " << backgroundTest.Size() << RESTendl;
            setup.name = fName + "_fold" + std::to_string(fold);
            methods.push_back(TrainMethod(setup, signalTrain, backgroundTrain, &signalTest, &backgroundTest));
        }
    }

    // The weights, the mean importance and the scores of all the folds together
    fWeights.clear();
    fVariableImportance.assign(fObservables.size(), 0.);
    std::pair<std::vector<double>, std::vector<double>> test, train;
    for (const auto& method : methods) {
        fWeights.push_back(method.weights);
        if (method.importance.size() != fObservables.size()) {
            fVariableImportance.clear();
        } else if (!fVariableImportance.empty()) {
            for (size_t i = 0; i < fObservables.size(); i++)
                fVariableImportance[i] += method.importance[i] / methods.size();
        }
        test.first.insert(test.first.end(), method.test.first.begin(), method.test.first.end());
        test.second.insert(test.second.end(), method.test.second.begin(), method.test.second.end());
        train.first.insert(train.first.end(), method.train.first.begin(), method.train.first.end());
        train.second.insert(train.second.end(), method.train.second.begin(), method.train.second.end());
    }

    // ROC curve of the test samples (the integral with the points of TMVA::Factory::GetROCIntegral)
    TMVA::ROCCurve roc(AsFloat(test.first), AsFloat(test.second));
    fROCIntegral = roc.GetROCIntegral(TMVA::gConfig().fVariablePlotting.fNbinsXOfROCCurve + 1);
    fROC.reset(static_cast<TGraph*>(roc.GetROCCurve()->Clone("roc")));
    // The same range for the four distributions (as kScoreNames)
    const std::vector<const std::vector<double>*> samples = {&test.first, &test.second, &train.first,
                                                             &train.second};
    std::vector<double> all;
    for (const auto* scores : samples) all.insert(all.end(), scores->begin(), scores->end());
    const auto scoreRange = Range(all, {});
    const std::string title = ";" + fMethod + " score;Entries";
    fScores.clear();
    for (size_t i = 0; i < kScoreNames.size(); i++)
        fScores[kScoreNames[i]] = MakeHistogram(kScoreNames[i], title, *samples[i], scoreRange);
    fSeparation = Separation(*fScores["score_signal"], *fScores["score_background"]);
    fKSSignal = fScores["score_signal"]->KolmogorovTest(fScores["score_signal_train"].get());
    fKSBackground = fScores["score_background"]->KolmogorovTest(fScores["score_background_train"].get());

    RESTInfo << context << ": ROC integral " << fROCIntegral << ", separation " << fSeparation
             << ", Kolmogorov test (training/test) signal " << fKSSignal << " and background "
             << fKSBackground << RESTendl;
    UpdateYAMLFromParams<TRestDataSetTMVA>(fNode);
}

void TRestDataSetTMVA::ReadObjects(TDirectory* directory) {
    fROC.reset();
    fScores.clear();
    if (!directory) return;
    // Owned once read: a TGraph is not attached to the directory, a histogram is detached from it
    fROC.reset(directory->Get<TGraph>("roc"));
    for (const auto& name : kScoreNames) {
        if (auto* histogram = directory->Get<TH1D>(name.c_str())) {
            histogram->SetDirectory(nullptr);
            fScores[name].reset(histogram);
        }
    }
}

void TRestDataSetTMVA::Apply(TRestDataSet& dataSet) const {
    const std::string context = "TRestDataSetTMVA '" + fName + "'";
    if (fWeights.empty()) throw std::runtime_error(context + ": no weights (not trained)");
    if (fWeights.size() != static_cast<size_t>(fFolds)) {
        throw std::runtime_error(context + ": " + std::to_string(fWeights.size()) + " weights for " +
                                 std::to_string(fFolds) + " folds");
    }

    // Per slot of the data frame (TMVA::Reader is not thread safe), a reader per fold, all with the values
    // of the entry
    struct SlotReader {
        std::vector<std::unique_ptr<TMVA::Reader>> readers;
        std::vector<TMVA::MethodBase*> methods;
        std::vector<float> values;
    };
    // The slots of the data frame (fixed when it was built, whatever the implicit MT now)
    ROOT::RDF::RNode frame = dataSet.GetDataFrame();
    const unsigned nSlots = std::max(1u, frame.GetNSlots());
    const bool debug = fVerboseLevel >= TRestLogManager::REST_Verbose_Level::REST_Debug;
    const auto methodType = TMVA::Types::Instance().GetMethodType(fMethod.c_str());
    auto readers = std::make_shared<std::vector<SlotReader>>(nSlots);
    for (auto& slot : *readers) {
        slot.values.resize(fObservables.size());
        for (const auto& weights : fWeights) {
            auto reader = std::make_unique<TMVA::Reader>(debug ? "!Color:!Silent" : "!Color:Silent");
            for (size_t i = 0; i < fObservables.size(); i++)
                reader->AddVariable(fObservables[i].c_str(), &slot.values[i]);
            auto* method = dynamic_cast<TMVA::MethodBase*>(reader->BookMVA(methodType, weights.c_str()));
            if (!method) {
                throw std::runtime_error(context + ": the weights of " + fMethod + " cannot be read");
            }
            slot.readers.push_back(std::move(reader));
            slot.methods.push_back(method);
        }
    }

    // The observables in a vector and the fold (hidden columns), then the score
    std::string inputs = "ROOT::RVecD{";
    for (size_t i = 0; i < fObservables.size(); i++)
        inputs += (i ? ", " : "") + std::string("static_cast<double>(") + fObservables[i] + ")";
    inputs += "}";
    const std::string inputColumn = fName + "_inputs";
    const std::string foldColumn = fName + "_fold";
    frame = DefineColumn(frame, inputColumn, inputs);
    frame = DefineColumn(frame, foldColumn, GetFoldExpression());
    // An entry with an observable not finite or out of its range gets a NaN score (never selected)
    auto score = [readers, ranges = GetObservableRanges()](unsigned slot, const ROOT::RVecD& values,
                                                           int fold) -> double {
        if (!InRanges(values, ranges)) return std::numeric_limits<double>::quiet_NaN();
        auto& reader = (*readers)[slot];
        for (size_t i = 0; i < reader.values.size(); i++) reader.values[i] = values[i];
        return reader.readers[fold]->EvaluateMVA(reader.methods[fold]);
    };
    const std::string column = GetColumn();
    frame = frame.HasColumn(column) ? frame.RedefineSlot(column, score, {inputColumn, foldColumn})
                                    : frame.DefineSlot(column, score, {inputColumn, foldColumn});
    dataSet.SetDataFrame(frame, {column});
}

void TRestDataSetTMVA::WriteObjects(TDirectory* directory) const {
    if (fROC) directory->WriteObject(fROC.get(), "roc");
    for (const auto& [name, histogram] : fScores) directory->WriteObject(histogram.get(), name.c_str());
}

TCanvas* TRestDataSetTMVA::DrawResults(TCanvas* canvas) const {
    if (!canvas) {
        canvas = new TCanvas((fName + "_results").c_str(), ("TRestDataSetTMVA " + fName).c_str(), 1500, 500);
    } else {
        canvas->Clear();
    }
    canvas->Divide(3, 1);
    const int signalColor = kBlue + 1, backgroundColor = kRed + 1;

    // ROC curve
    canvas->cd(1);
    if (fROC) {
        auto* roc = static_cast<TGraph*>(fROC->Clone());
        roc->SetBit(kCanDelete);
        roc->SetTitle(Form("ROC (test), integral %.4f;Signal efficiency;Background rejection", fROCIntegral));
        roc->SetLineWidth(2);
        roc->Draw("AL");
    } else {
        RESTWarning << "TRestDataSetTMVA '" << fName << "': no ROC curve (trained or read?)" << RESTendl;
    }

    // Score distributions: test filled, training as points, normalized
    canvas->cd(2);
    const auto find = [this](const std::string& name) -> const TH1D* {
        const auto it = fScores.find(name);
        return it == fScores.end() ? nullptr : it->second.get();
    };
    if (find("score_signal") && find("score_background")) {
        auto* legend = new TLegend(0.12, 0.7, 0.6, 0.88);
        legend->SetBit(kCanDelete);
        legend->SetBorderSize(0);
        legend->SetFillStyle(0);
        double maximum = 0;
        std::vector<TH1D*> drawn;
        for (const auto& name : kScoreNames) {
            const TH1D* histogram = find(name);
            if (!histogram) continue;
            auto* copy = static_cast<TH1D*>(histogram->Clone());
            copy->SetDirectory(nullptr);
            copy->SetBit(kCanDelete);
            if (copy->Integral() > 0) copy->Scale(1. / copy->Integral());
            const bool signal = name.find("signal") != std::string::npos;
            const bool train = name.find("train") != std::string::npos;
            const int color = signal ? signalColor : backgroundColor;
            copy->SetLineColor(color);
            copy->SetMarkerColor(color);
            if (train) {
                copy->SetMarkerStyle(20);
                copy->SetMarkerSize(0.6);
            } else {
                copy->SetFillColorAlpha(color, 0.3);
            }
            maximum = std::max(maximum, copy->GetMaximum());
            drawn.push_back(copy);
            const std::string label =
                std::string(signal ? "Signal" : "Background") + (train ? " (training)" : " (test)");
            legend->AddEntry(copy, label.c_str(), train ? "p" : "f");
        }
        for (size_t i = 0; i < drawn.size(); i++) {
            drawn[i]->SetMaximum(1.3 * maximum);
            drawn[i]->SetTitle(Form("KS signal %.3f, background %.3f;%s score;Normalized entries", fKSSignal,
                                    fKSBackground, fMethod.c_str()));
            const bool train = std::string(drawn[i]->GetName()).find("train") != std::string::npos;
            drawn[i]->Draw(i == 0 ? (train ? "E1" : "HIST") : (train ? "E1 SAME" : "HIST SAME"));
        }
        legend->Draw();
    } else {
        RESTWarning << "TRestDataSetTMVA '" << fName << "': no score distributions" << RESTendl;
    }

    // Separation (and importance) of each observable
    canvas->cd(3);
    const int nObservables = static_cast<int>(fObservables.size());
    if (nObservables > 0 && fVariableSeparation.size() == fObservables.size()) {
        const bool importance = fVariableImportance.size() == fObservables.size();
        auto* separation =
            new TH1D((fName + "_variableSeparation").c_str(),
                     importance ? "Observables;;Separation, importance" : "Observables;;Separation",
                     nObservables, 0, nObservables);
        separation->SetDirectory(nullptr);
        separation->SetBit(kCanDelete);
        separation->SetStats(false);
        separation->SetFillColor(kAzure + 1);
        separation->SetBarWidth(importance ? 0.4 : 0.8);
        separation->SetBarOffset(0.1);
        double maximum = 0;
        for (int i = 0; i < nObservables; i++) {
            separation->SetBinContent(i + 1, fVariableSeparation[i]);
            separation->GetXaxis()->SetBinLabel(i + 1, fObservables[i].c_str());
            maximum = std::max(maximum, fVariableSeparation[i]);
            if (importance) maximum = std::max(maximum, fVariableImportance[i]);
        }
        separation->SetMaximum(1.2 * maximum);
        separation->SetMinimum(0);
        gPad->SetBottomMargin(0.3);
        separation->Draw("BAR");
        if (importance) {
            auto* importances =
                static_cast<TH1D*>(separation->Clone((fName + "_variableImportance").c_str()));
            importances->SetDirectory(nullptr);
            importances->SetBit(kCanDelete);
            importances->SetFillColor(kOrange + 1);
            importances->SetBarOffset(0.5);
            for (int i = 0; i < nObservables; i++) importances->SetBinContent(i + 1, fVariableImportance[i]);
            importances->Draw("BAR SAME");
            auto* legend = new TLegend(0.6, 0.78, 0.88, 0.88);
            legend->SetBit(kCanDelete);
            legend->SetBorderSize(0);
            legend->SetFillStyle(0);
            legend->AddEntry(separation, "Separation", "f");
            legend->AddEntry(importances, "Importance (BDT)", "f");
            legend->Draw();
        }
    }
    canvas->cd();
    canvas->Update();
    return canvas;
}
