/// Pipeline tests (GoogleTest, BUILD_TESTING), as the legacy pipeline validation: restManager runs the YAML
/// of the examples, as a user would, on the data of rest-common-data (downloaded by URL): real data cut to a
/// few hundred events and fixed restG4 simulations (the processing is tested, not Geant4; the random
/// processes of the examples have fixed seeds), each test in its own work directory, and the analysis tree
/// of each output is compared event by event with a reference of examples/test/reference: every numeric
/// column (scalars and vectors; strings are not compared), with a relative tolerance (looser for the results
/// of fits and of the classifiers trained by TMVA, which depend on the platform), and its event info with
/// that of each event tree of the output (CheckEventInfo). With the environment variable
/// REST_UPDATE_REFERENCE=1 the references are written instead (after an intended change, committed with it).

#include <TFile.h>
#include <TKey.h>
#include <TLeaf.h>
#include <TRestGDMLReadout.h>
#include <TRestMetadata.h>
#include <TRestTools.h>
#include <TTree.h>
#include <TTreeFormula.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

/// Release of rest-common-data with the input files
const std::string kData =
    "https://github.com/rest-for-physics-toolkit/rest-common-data/releases/download/v1.2/";
/// Tolerance of the comparison: relative, or absolute for values close to 0
constexpr double kTolerance = 1e-5;
/// Results of fits (columns whose name contains "Gauss", e.g. trackAnalysis_MaxTrackGaussSigmaX): the
/// minimization is deterministic, but last-bit differences of libm (erf) between platforms can move the
/// minimum of a flat chi2, or a fit can be at its limit on one of them only. Their tolerance, and the
/// fraction of their values allowed to differ; a fit without result (-1) on either side is not compared
constexpr double kFitTolerance = 1e-2;
constexpr double kFitNoResult = -1;
constexpr double kFitMismatches = 0.02;
const std::regex kFitColumn(".*Gauss.*");
/// Scores of the classifiers trained by ROOT TMVA (e.g. bdt_score): ROOT is not built with -ffp-contract=off,
/// so on arm64 (macOS) its fused multiply-adds change the cuts of the trees and the scores (by a few
/// hundredths) of the same training. Their absolute tolerance (scores in [-1, 1]), the fraction of their
/// values allowed to differ, and the relative tolerance of the number of entries of a selection by a score
const std::regex kTrainedColumn(".*_score");
constexpr double kTrainedTolerance = 0.1;
constexpr double kTrainedMismatches = 0.05;
constexpr double kTrainedEntries = 0.3;
/// Mismatches printed per column
constexpr int kMaxPrinted = 5;

/// Work directory of the current test (work/<suite>_<test>), created again for each test
fs::path WorkDirectory() {
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    const fs::path directory =
        fs::path(TESTS_WORK_DIR) / (std::string(test->test_suite_name()) + "_" + test->name());
    static std::string created;
    if (created != directory.string()) {
        fs::remove_all(directory);
        fs::create_directories(directory);
        created = directory.string();
    }
    return directory;
}

/// A file of rest-common-data in the work directory, with its own name (the run parameters are read from
/// it) or `linkName` (e.g. the name a configuration expects): downloaded once (cached) and linked
std::string Input(const std::string& name, const std::string& linkName = "") {
    const std::string fileName = linkName.empty() ? name : linkName;
    const fs::path link = WorkDirectory() / fileName;
    if (!fs::exists(link)) fs::create_symlink(TRestTools::DownloadFile(kData + name), link);
    return fileName;
}

/// restManager in the work directory with a configuration of the repository (path from its root), one
/// thread (the order of the events; another --j in the options replaces it) and other options; true if it
/// succeeds
bool RestManager(const std::string& config, const std::string& input, const std::string& options = "") {
    // Without display (ROOT in batch mode) and without terminal input: the plots with previewPlot do not
    // open a window nor wait for Enter (TRestAnalysisPlot)
    const std::string configPath = (fs::path(REPOSITORY_DIR) / config).string();
    const std::string line = "cd '" + WorkDirectory().string() + "' && env -u DISPLAY -u WAYLAND_DISPLAY " +
                             RESTMANAGER_EXECUTABLE + " --c '" + configPath + "' --i '" + input + "' --j 1 " +
                             options + " < /dev/null";
    std::cout << "Running: " << line << std::endl;
    return std::system(line.c_str()) == 0;
}

/// The veto readout of libraries/detector/examples/GDMLReadout.yaml in a file, as the macro
/// REST_Detector_GenerateGDMLReadout, built from the repository root (the paths of the YAML); true if done
bool GenerateVetoReadout(const std::string& fileName) {
    const fs::path previous = fs::current_path();
    fs::current_path(REPOSITORY_DIR);
    bool done = false;
    try {
        TRestGDMLReadout readout("libraries/detector/examples/GDMLReadout.yaml", "readout");
        readout.CheckConfig();
        readout.BuildGeometry();
        std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "RECREATE"));
        done = file && !file->IsZombie() && readout.Export(file.get(), readout.GetName(), "veto_decoding");
    } catch (const std::exception& error) {
        std::cerr << "GenerateVetoReadout: " << error.what() << std::endl;
    }
    fs::current_path(previous);
    return done;
}

/// The only file of the work directory whose name matches a regular expression (empty if none or several)
std::string Output(const std::string& pattern) {
    std::vector<std::string> found;
    for (const auto& entry : fs::directory_iterator(WorkDirectory())) {
        if (std::regex_match(entry.path().filename().string(), std::regex(pattern))) {
            found.push_back(entry.path().string());
        }
    }
    EXPECT_EQ(found.size(), 1u) << "files matching " << pattern;
    return found.size() == 1 ? found[0] : "";
}

/// Values of a numeric column of an analysis tree: the values of all the entries one after the other and the
/// number of values of each entry (1 for a scalar, the size for a vector)
struct Column {
    std::vector<double> values;
    std::vector<int> sizes;
};

/// Whether a branch holds numbers (a basic type or a std::vector of one), not strings or other objects
bool IsNumeric(TBranch* branch) {
    static const std::regex number(
        "(Double_t|Float_t|Int_t|UInt_t|Long64_t|ULong64_t|Long_t|ULong_t|Short_t|UShort_t|Bool_t|double|"
        "float|int|unsigned int|long|unsigned long|long long|unsigned long long|short|unsigned short|bool)");
    const std::string className = branch->GetClassName();
    if (!className.empty()) {
        std::smatch match;
        static const std::regex vector("vector<(.+)>");
        return std::regex_match(className, match, vector) && std::regex_match(match[1].str(), number);
    }
    auto* leaves = branch->GetListOfLeaves();
    if (!leaves || leaves->GetEntries() != 1) return false;
    return std::regex_match(std::string(static_cast<TLeaf*>(leaves->At(0))->GetTypeName()), number);
}

/// Name of the pseudo column with the number of entries of the analysis tree (when not all are read)
const std::string kEntriesColumn = "[entries]";

/// The numeric columns of the AnalysisTree of a file, of its first `maxEntries` entries (0: all of them;
/// fewer than the tree has: the number of entries is added as the column kEntriesColumn)
std::map<std::string, Column> ReadAnalysisTree(const std::string& fileName, Long64_t maxEntries = 0) {
    std::map<std::string, Column> columns;
    std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "READ"));
    if (!file || file->IsZombie()) {
        ADD_FAILURE() << "cannot open " << fileName;
        return columns;
    }
    auto* tree = file->Get<TTree>("AnalysisTree");
    if (!tree) {
        ADD_FAILURE() << "no AnalysisTree in " << fileName;
        return columns;
    }
    // An output without events would pass any comparison
    if (tree->GetEntries() == 0) {
        ADD_FAILURE() << "AnalysisTree without entries in " << fileName;
        return columns;
    }
    const Long64_t entries = maxEntries > 0 ? std::min(maxEntries, tree->GetEntries()) : tree->GetEntries();
    if (entries < tree->GetEntries()) {
        columns[kEntriesColumn] = {{static_cast<double>(tree->GetEntries())}, {1}};
    }
    for (auto* object : *tree->GetListOfBranches()) {
        auto* branch = static_cast<TBranch*>(object);
        if (!IsNumeric(branch)) continue;
        TTreeFormula formula(branch->GetName(), branch->GetName(), tree);
        if (formula.GetNdim() == 0) continue;
        Column& column = columns[branch->GetName()];
        for (Long64_t entry = 0; entry < entries; entry++) {
            tree->LoadTree(entry);
            const int size = formula.GetNdata();
            column.sizes.push_back(size);
            for (int i = 0; i < size; i++) column.values.push_back(formula.EvalInstance(i));
        }
    }
    return columns;
}

bool Equal(double value, double reference, double tolerance) {
    if (std::isnan(value) || std::isnan(reference)) return std::isnan(value) && std::isnan(reference);
    if (std::isinf(value) || std::isinf(reference)) return value == reference;
    return std::abs(value - reference) <= tolerance * std::max(1., std::abs(reference));
}

/// Checks that the event info of the AnalysisTree of a REST file (eventID, subEventID, time, ok) is that of
/// each event tree, entry by entry (its first `maxEntries`, 0: all): the processes copy the info of their
/// input event and only a generator sets it, so every event of an entry has the same info, whichever event
/// the AnalysisTree takes it from (TRestRun::RegisterEvent). Files without event trees (datasets) pass.
void CheckEventInfo(const std::string& fileName, Long64_t maxEntries = 0) {
    std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "READ"));
    if (!file || file->IsZombie()) return;  // Reported by ReadAnalysisTree
    auto* analysis = file->Get<TTree>("AnalysisTree");
    if (!analysis || !analysis->GetBranch("eventID")) return;
    std::set<std::string> trees;
    for (auto* object : *file->GetListOfKeys()) {
        auto* key = static_cast<TKey*>(object);
        if (std::string(key->GetClassName()) == "TTree" && std::string(key->GetName()) != "AnalysisTree") {
            trees.insert(key->GetName());
        }
    }
    for (const auto& treeName : trees) {
        auto* tree = file->Get<TTree>(treeName.c_str());
        if (!tree || !tree->GetBranch("eventID")) continue;
        if (tree->GetEntries() != analysis->GetEntries()) {
            ADD_FAILURE() << treeName << ": " << tree->GetEntries() << " entries, AnalysisTree "
                          << analysis->GetEntries();
            continue;
        }
        const Long64_t entries =
            maxEntries > 0 ? std::min(maxEntries, tree->GetEntries()) : tree->GetEntries();
        for (const std::string name : {"eventID", "subEventID", "timeSeconds", "timeNanoSecs", "ok"}) {
            if (!tree->GetBranch(name.c_str()) || !analysis->GetBranch(name.c_str())) continue;
            TTreeFormula inTree(name.c_str(), name.c_str(), tree);
            TTreeFormula inAnalysis(name.c_str(), name.c_str(), analysis);
            Long64_t differ = 0;
            for (Long64_t entry = 0; entry < entries; entry++) {
                tree->LoadTree(entry);
                analysis->LoadTree(entry);
                inTree.GetNdata();
                inAnalysis.GetNdata();
                if (inTree.EvalInstance(0) != inAnalysis.EvalInstance(0)) differ++;
            }
            EXPECT_EQ(differ, 0) << name << " of " << treeName << " differs from that of the AnalysisTree in "
                                 << differ << " entries of " << fileName;
        }
    }
}

/// Compares the analysis tree of an output with the reference `name` (examples/test/reference/<name>.root),
/// or writes it with REST_UPDATE_REFERENCE=1. With `maxEntries`, only its first entries and its number of
/// entries (large outputs, e.g. datasets: the references are committed). An output selected by the score of a
/// trained classifier (`trained`, e.g. a selection by bdt_score): only its number of entries, within
/// kTrainedEntries
void CompareWithReference(const std::string& fileName, const std::string& name, Long64_t maxEntries = 0,
                          bool trained = false) {
    ASSERT_FALSE(fileName.empty());
    CheckEventInfo(fileName, maxEntries);
    const auto columns = ReadAnalysisTree(fileName, maxEntries);
    ASSERT_FALSE(columns.empty()) << "no numeric column in the AnalysisTree of " << fileName;
    const fs::path referenceFile = fs::path(TESTS_SOURCE_DIR) / "reference" / (name + ".root");

    const char* update = std::getenv("REST_UPDATE_REFERENCE");
    if (update && std::string(update) == "1") {
        fs::create_directories(referenceFile.parent_path());
        // LZMA: the references are committed
        TFile file(referenceFile.c_str(), "RECREATE", "", 207);
        TTree tree("Reference", "Numeric columns of the AnalysisTree");
        std::string column;
        std::vector<double> values;
        std::vector<int> sizes;
        tree.Branch("column", &column);
        tree.Branch("values", &values);
        tree.Branch("sizes", &sizes);
        for (const auto& [columnName, data] : columns) {
            column = columnName;
            values = data.values;
            sizes = data.sizes;
            tree.Fill();
        }
        tree.Write();
        std::cout << "Reference written: " << referenceFile << " (" << columns.size() << " columns)"
                  << std::endl;
        return;
    }

    std::unique_ptr<TFile> file(TFile::Open(referenceFile.c_str(), "READ"));
    ASSERT_TRUE(file && !file->IsZombie())
        << "no reference " << referenceFile << ": write it with REST_UPDATE_REFERENCE=1";
    auto* tree = file->Get<TTree>("Reference");
    ASSERT_NE(tree, nullptr);
    std::string* column = nullptr;
    std::vector<double>* values = nullptr;
    std::vector<int>* sizes = nullptr;
    tree->SetBranchAddress("column", &column);
    tree->SetBranchAddress("values", &values);
    tree->SetBranchAddress("sizes", &sizes);
    // The number of entries of an output or a reference: its [entries] column, or the length of its columns
    const auto entriesOf = [](const std::string& columnName, const std::vector<double>& columnValues,
                              const std::vector<int>& columnSizes) {
        return columnName == kEntriesColumn ? columnValues.at(0) : static_cast<double>(columnSizes.size());
    };
    if (trained) {
        double outputEntries = 0, referenceEntries = 0;
        for (const auto& [columnName, data] : columns) {
            outputEntries = std::max(outputEntries, entriesOf(columnName, data.values, data.sizes));
        }
        for (Long64_t n = 0; n < tree->GetEntries(); n++) {
            tree->GetEntry(n);
            referenceEntries = std::max(referenceEntries, entriesOf(*column, *values, *sizes));
        }
        EXPECT_LE(std::abs(outputEntries - referenceEntries), kTrainedEntries * referenceEntries)
            << name << ": " << outputEntries << " entries (reference " << referenceEntries << ")";
        return;
    }
    std::set<std::string> referenced;
    for (Long64_t n = 0; n < tree->GetEntries(); n++) {
        tree->GetEntry(n);
        referenced.insert(*column);
        const auto found = columns.find(*column);
        if (found == columns.end()) {
            ADD_FAILURE() << *column << ": in the reference, not in the output";
            continue;
        }
        const Column& output = found->second;
        if (output.sizes != *sizes) {
            ADD_FAILURE() << *column << ": " << output.sizes.size() << " entries (reference " << sizes->size()
                          << ") or different number of values in an entry";
            continue;
        }
        const bool fit = std::regex_match(*column, kFitColumn);
        const bool score = std::regex_match(*column, kTrainedColumn);
        const double tolerance = fit ? kFitTolerance : score ? kTrainedTolerance : kTolerance;
        // The mismatches allowed: a fraction of the values of a fit or score column, none otherwise
        const double fraction = fit ? kFitMismatches : score ? kTrainedMismatches : 0;
        const size_t allowed = static_cast<size_t>(fraction * values->size());
        std::vector<std::string> mismatches;
        size_t index = 0;
        for (size_t entry = 0; entry < sizes->size(); entry++) {
            for (int i = 0; i < (*sizes)[entry]; i++, index++) {
                if (Equal(output.values[index], (*values)[index], tolerance)) continue;
                if (fit && (output.values[index] == kFitNoResult || (*values)[index] == kFitNoResult)) {
                    continue;
                }
                std::ostringstream text;
                text << *column << ", entry " << entry << ", value " << i << ": " << output.values[index]
                     << " (reference " << (*values)[index] << ")";
                mismatches.push_back(text.str());
            }
        }
        if (mismatches.size() <= allowed) {
            if (!mismatches.empty()) {
                std::cout << *column << ": " << mismatches.size() << " values differ (allowed " << allowed
                          << ")" << std::endl;
            }
            continue;
        }
        ADD_FAILURE() << *column << ": " << mismatches.size() << " values differ (allowed " << allowed << ")";
        for (size_t m = 0; m < mismatches.size() && m < static_cast<size_t>(kMaxPrinted); m++) {
            ADD_FAILURE() << mismatches[m];
        }
    }
    for (const auto& [columnName, data] : columns) {
        if (!referenced.count(columnName)) {
            ADD_FAILURE() << columnName << ": in the output, not in the reference";
        }
    }
}

}  // namespace

// IAXO-D1 data of the FEMDAQ: raw signals to tracks
TEST(Pipelines, IAXOFemDAQToTracks) {
    ASSERT_TRUE(
        RestManager("examples/FemDAQToTracks.yaml", Input("Run00229_Nominal_Test_Calibration_008.root")));
    CompareWithReference(Output("R00229_008_ANA_.*\\.root"), "FemDAQToTracks");
}

// TREX-DM data of the FEMDAQ: both planes to tracks, then the time since the previous event (Tardis) of the
// dataset of the plane 0 and its plots
TEST(Pipelines, TREXDMToTracksAndTardis) {
    const std::string input = Input("Run03318_Calibration109Cd_TREXDM_DAQ_001.root");
    for (const std::string plane : {"0", "1"}) {
        ASSERT_TRUE(RestManager("examples/TREXDMToTracks.yaml", input, "--set plane=" + plane));
        CompareWithReference(Output("Run03318_Calibration109Cd_TREXDM_Plane" + plane + "_001\\.root"),
                             "TREXDMToTracks_Plane" + plane);
    }
    ASSERT_TRUE(RestManager("examples/TREXDMTardis.yaml", "Run*_TREXDM_Plane0_*.root"));
    const std::string dataset = Output("Dataset_03318_Calibration109Cd_TREXDM_Plane0_Tardis\\.root");
    CompareWithReference(dataset, "TREXDMTardis_Plane0");
    ASSERT_FALSE(dataset.empty());
    EXPECT_TRUE(RestManager("examples/TREXDMTardisPlots.yaml", fs::path(dataset).filename().string()));
}

// .aqs file of the Feminos cards (TREX-DM, TCM mode): raw signals and their analysis
TEST(Pipelines, MultiFEMINOSToRaw) {
    ASSERT_TRUE(RestManager("libraries/raw/examples/MultiFEMINOSToRaw.yaml",
                            Input("R01928_tagTest_Vm_250_Vd_160_Pr_6_Gain_0x0_Shape_0xF_Clock_0x4-068.aqs")));
    ASSERT_TRUE(RestManager("libraries/raw/examples/RawSignalAnalysis.yaml", "RawSignals.root"));
    CompareWithReference(Output("R.*_RAWANA\\.root"), "MultiFEMINOSRawAnalysis");
}

// ROOT file of feminos-daq (TREX-DM): both planes to tracks
TEST(Pipelines, FeminosRootToTracks) {
    const std::string input =
        Input("R03137_Calibration37Ar_Vm_360_Vd_100_Pr_2_Gain_0x0_Shape_0xF_Clock_0x4.root");
    for (const std::string plane : {"0", "1"}) {
        ASSERT_TRUE(
            RestManager("libraries/raw/examples/FeminosRootToRaw.yaml", input, "--set plane=" + plane));
        CompareWithReference(Output("FeminosRoot_Plane" + plane + "\\.root"), "FeminosRoot_Plane" + plane);
    }
}

// Simulated cosmic neutrons in IAXO-D1 (restG4 example 13.IAXO, Neutrons.yaml): quenching, then the Geant4
// analysis and the hits of the gas and of the vetoes
TEST(Pipelines, IAXOSimulatedNeutrons) {
    ASSERT_TRUE(
        RestManager("libraries/geant4/examples/Quenching.yaml", Input("Run00010_CosmicNeutrons_IAXO.root")));
    const std::string quenching = "Run00010_CosmicNeutrons_IAXO_QUENCHING.root";
    CompareWithReference(Output(quenching), "Quenching");
    ASSERT_TRUE(RestManager("libraries/geant4/examples/Geant4Analysis.yaml", quenching));
    CompareWithReference(Output("Run00010_CosmicNeutrons_IAXO_G4ANA\\.root"), "Geant4Analysis");
    ASSERT_TRUE(RestManager("libraries/connectors/examples/Geant4ToHits.yaml", quenching));
    CompareWithReference(Output("Run00010_CosmicNeutrons_IAXO_HITS\\.root"), "Geant4ToHits");
}

// Simulated cosmic muons in IAXO-D1 (13.IAXO, Muons.yaml): raw signals of the vetoes, with their readout
// generated from the GDML of the example (GenerateVetoReadout)
TEST(Pipelines, IAXOSimulatedVetoes) {
    ASSERT_TRUE(GenerateVetoReadout((WorkDirectory() / "veto_readout_output.root").string()));
    ASSERT_TRUE(RestManager("libraries/connectors/examples/Geant4ToRawVeto.yaml",
                            Input("Run00001_CosmicMuons_IAXO.root")));
    CompareWithReference(Output("Run00001_CosmicMuons_IAXO_VETO_RAW\\.root"), "Geant4ToRawVeto");
}

// Simulated 241Am calibration of AlphaCAMM (Simulation.yaml of the AlphaCAMM repository): raw signals of the
// Micromegas, and the drifted hits
TEST(Pipelines, AlphaCAMMSimulatedCalibration) {
    const std::string input = Input("Run00001_Am241_calibration_AlphaCAMM.root");
    ASSERT_TRUE(RestManager("libraries/connectors/examples/Geant4ToRaw.yaml", input));
    CompareWithReference(Output("Run00001_Am241_calibration_AlphaCAMM_RAW\\.root"), "Geant4ToRaw");
    ASSERT_TRUE(RestManager("libraries/connectors/examples/Geant4ToDriftHits.yaml", input));
    CompareWithReference(Output("Run00001_Am241_calibration_AlphaCAMM_DRIFT\\.root"), "Geant4ToDriftHits");
}

// The same raw signals with 4 threads: the readout and the medium of the main manager shared by the threads,
// the seeds of each event (TRestEvent::EventSeed) and the outputs of the threads merged in order give the
// values of one thread (the same reference). It never writes the reference: with REST_UPDATE_REFERENCE=1
// it would write it at the same time as AlphaCAMMSimulatedCalibration (ctest in parallel)
TEST(Pipelines, AlphaCAMMSimulatedCalibrationThreads) {
    const char* update = std::getenv("REST_UPDATE_REFERENCE");
    if (update && std::string(update) == "1") {
        GTEST_SKIP() << "the reference Geant4ToRaw is written by AlphaCAMMSimulatedCalibration";
    }
    const std::string input = Input("Run00001_Am241_calibration_AlphaCAMM.root");
    ASSERT_TRUE(RestManager("libraries/connectors/examples/Geant4ToRaw.yaml", input,
                            "--j 4 --o Threads_Am241_calibration_AlphaCAMM_RAW.root"));
    const std::string output = Output("Threads_Am241_calibration_AlphaCAMM_RAW\\.root");
    CompareWithReference(output, "Geant4ToRaw");

    // The stored configuration of the processes as with one thread: the values resolved by their
    // InitProcess, which runs only in the threads (the drift velocity of the medium); nThreads of the run
    std::unique_ptr<TFile> file(TFile::Open(output.c_str(), "READ"));
    ASSERT_TRUE(file && !file->IsZombie());
    const YAML::Node pipeline = TRestMetadata::ReadMetadata(file.get(), "pipeline");
    ASSERT_TRUE(pipeline && pipeline["hitsDrift"]);
    EXPECT_GT(pipeline["hitsDrift"]["driftVelocity"].as<double>(), 0);
    EXPECT_EQ(pipeline["nThreads"].as<int>(), 4);
}

// Dataset chain of IAXO-D1 (calibration Run00229 and background Run00228, whole runs of FemDAQToTracks.yaml
// as datasets of IAXODataSet.yaml): calibration and gain map of both, log odds of both, BDT of both (trained
// with the calibration as signal and the background), and selection of the background with each one at 80%
// of the calibration.
// The datasets are large: the first entries of each output and its number of entries are compared; the
// selection by the BDT score only on its number of entries (the training changes on arm64). About two
// minutes (TMVA trains twice): in a Long suite (ctest -E Long skips it)
TEST(PipelinesLong, IAXODataSetChain) {
    constexpr Long64_t entries = 1000;
    Input("Dataset_IAXO_D1_Run00229_Calibration.root", "Dataset_Calibration.root");
    Input("Dataset_IAXO_D1_Run00228_Background.root", "Dataset_Background.root");
    for (const std::string sample : {"Calibration", "Background"}) {
        ASSERT_TRUE(RestManager("libraries/detector/examples/DataSetCalibration.yaml",
                                "Dataset_" + sample + ".root"));
        CompareWithReference(Output("Dataset_" + sample + "_Calibrated\\.root"),
                             "DataSetCalibration_" + sample, entries);
    }
    for (const std::string sample : {"Calibration", "Background"}) {
        ASSERT_TRUE(RestManager("examples/DataSetLogOdds.yaml", "Dataset_" + sample + "_Calibrated.root"));
        CompareWithReference(Output("Dataset_" + sample + "_LogOdds\\.root"), "DataSetLogOdds_" + sample,
                             entries);
    }
    for (const std::string sample : {"Calibration", "Background"}) {
        ASSERT_TRUE(RestManager("examples/DataSetTMVA.yaml", "Dataset_" + sample + "_Calibrated.root"));
        CompareWithReference(Output("Dataset_" + sample + "_TMVA\\.root"), "DataSetTMVA_" + sample, entries);
    }
    ASSERT_TRUE(RestManager("examples/DataSetSignalSelection.yaml", "Dataset_Background_TMVA.root"));
    CompareWithReference(Output("Dataset_Background_Selected\\.root"), "DataSetSignalSelection", entries,
                         true);
    ASSERT_TRUE(RestManager("examples/DataSetLogOddsSelection.yaml", "Dataset_Background_LogOdds.root"));
    CompareWithReference(Output("Dataset_Background_LogOddsSelected\\.root"), "DataSetLogOddsSelection",
                         entries);
}
