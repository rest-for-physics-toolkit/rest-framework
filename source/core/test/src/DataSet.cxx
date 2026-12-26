/// Unit tests of TRestDataSet: generation from small run files written with TRestRun (selection of the runs
/// with runConditions, the files left out not read, TRestCut on the entries, observables, new columns with
/// run parameters), writing and opening the dataset file, the file name patterns of the runs ([runRange],
/// [runTag|Mixed]...), merging datasets, the setup the runs must share and their processings, dates, units
/// and run parameters in the conditions and cuts, a dataset opened with a column added and written again,
/// and the errors (repeated runs, missing cuts or files); and
/// TRestAnalysisPlot on a run file (its histograms, panel and output file). The files are written in a work
/// directory per test.

#include <TCanvas.h>
#include <TFile.h>
#include <TH1.h>
#include <TLatex.h>
#include <TRestAnalysisPlot.h>
#include <TRestCut.h>
#include <TRestDataSet.h>
#include <TRestEventProcessManager.h>
#include <TRestManager.h>
#include <TRestRunInfo.h>
#include <TRestTools.h>
#include <TRestVersion.h>
#include <TRestYAMLUtils.h>
#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

#include <ROOT/RDataFrame.hxx>
#include <algorithm>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

#include "TestUtils.h"

namespace fs = std::filesystem;

namespace {
/// Three runs in dir/runs: R00001_Calib (300 V), R00002_Calib and R00003_Calib (400 V), each with the
/// entries ana_energy = 10, 20, 30, 40, 50 and one hour apart
void WriteRuns(const fs::path& dir) {
    for (int number = 1; number <= 3; number++) {
        TestUtils::RunFile run;
        run.runNumber = number;
        run.runTag = "Calib";
        run.meshVoltage = number == 1 ? "300 V" : "400 V";
        run.startTime = 1.7e9 + 3600 * number;
        TestUtils::WriteRunFile(dir / "runs", run);
    }
}

/// Configuration of a dataset of the runs of dir/runs
YAML::Node DataSetConfig(const fs::path& dir, const std::string& extra = "") {
    YAML::Node node = YAML::Load("class: TRestDataSet\n" + extra);
    node["filePattern"] = (dir / "runs" / "R*_Calib.root").string();
    return node;
}

/// Values of a column of the dataset
template <typename T>
std::vector<T> Column(const TRestDataSet& dataSet, const std::string& name) {
    auto values = dataSet.GetDataFrame().Take<T>(name);
    std::vector<T> result(values->begin(), values->end());
    std::sort(result.begin(), result.end());
    return result;
}
}  // namespace

TEST(DataSet, GenerateAllRuns) {
    const fs::path dir = TestUtils::WorkDir();
    WriteRuns(dir);
    TRestDataSet dataSet("dataSet", DataSetConfig(dir));
    EXPECT_FALSE(dataSet.HasDataFrame());
    dataSet.Generate();
    ASSERT_TRUE(dataSet.HasDataFrame());

    const auto& runs = dataSet.GetRuns();
    ASSERT_EQ(runs.size(), 3u);
    // In the order of the files
    EXPECT_EQ(runs[0].run->GetRunNumber(), 1);
    EXPECT_EQ(runs[2].run->GetRunNumber(), 3);
    EXPECT_EQ(runs[1].entries, 5);
    EXPECT_EQ(fs::path(runs[1].fileName).filename(), "R00002_Calib.root");
    EXPECT_EQ(*dataSet.GetDataFrame().Count(), 15u);

    // Always written: the event info and runIndex; all the observables without `observables`
    const auto& columns = dataSet.GetColumns();
    for (const std::string column :
         {"eventID", "subEventID", "timeSeconds", "timeNanoSecs", "runIndex", "ana_energy"}) {
        EXPECT_NE(std::find(columns.begin(), columns.end(), column), columns.end()) << column;
    }
    EXPECT_EQ(Column<int>(dataSet, "runIndex"),
              (std::vector<int>{0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2}));

    // The runs: parameters, times and file name patterns
    const auto voltages = dataSet.GetRunParameter("runInfo.meshVoltage");
    ASSERT_EQ(voltages.size(), 3u);
    EXPECT_EQ(voltages[0], "300 V");
    EXPECT_EQ(voltages[2], "400 V");
    EXPECT_FALSE(dataSet.GetRunParameter("runInfo.missing")[0].has_value());
    EXPECT_DOUBLE_EQ(dataSet.GetTotalTime(), 3 * 1800.);
    EXPECT_DOUBLE_EQ(dataSet.GetStartTime(), 1.7e9 + 3600);
    EXPECT_DOUBLE_EQ(dataSet.GetEndTime(), 1.7e9 + 3 * 3600 + 1800);

    EXPECT_EQ(dataSet.ResolveFilePattern("D_[runStart]_[runEnd]_[runTag].root"), "D_00001_00003_Calib.root");
    EXPECT_EQ(dataSet.ResolveFilePattern("D_[runRange].root"), "D_00001_00003.root");
    EXPECT_EQ(dataSet.ResolveFilePattern("D_[runInfo.meshVoltage|Mixed].root"), "D_Mixed.root");
    EXPECT_THROW(dataSet.ResolveFilePattern("D_[runInfo.meshVoltage].root"), std::runtime_error);
}

TEST(DataSet, SelectionCutsColumnsAndWrite) {
    const fs::path dir = TestUtils::WorkDir();
    WriteRuns(dir);
    TRestCut highEnergy("highEnergy", YAML::Load("class: TRestCut\nconditions: {e: \"ana_energy > 25\"}\n"));
    TRestDataSet dataSet("dataSet", DataSetConfig(dir,
                                                  "observables: [\"ana_*\"]\n"
                                                  "runConditions:\n"
                                                  "  mesh: \"runInfo.meshVoltage > 0.35 kV\"\n"
                                                  "  tag: 'runTag == \"Calib\"'\n"
                                                  "cuts: [highEnergy]\n"
                                                  "columns:\n"
                                                  "  energyPerVolt: \"ana_energy / runInfo.meshVoltage\"\n"
                                                  "  doubled: \"2 * energyPerVolt\"\n"));
    dataSet.Generate({&highEnergy});

    // Runs 2 and 3 (400 V), the entries with ana_energy > 25
    ASSERT_EQ(dataSet.GetRuns().size(), 2u);
    EXPECT_EQ(dataSet.GetRuns()[0].run->GetRunNumber(), 2);
    EXPECT_EQ(dataSet.GetRuns()[1].run->GetRunNumber(), 3);
    EXPECT_EQ(*dataSet.GetDataFrame().Count(), 6u);
    EXPECT_EQ(Column<double>(dataSet, "ana_energy"), (std::vector<double>{30, 30, 40, 40, 50, 50}));
    // The run parameter of the run of each entry, in REST units
    const auto perVolt = Column<double>(dataSet, "energyPerVolt");
    ASSERT_EQ(perVolt.size(), 6u);
    EXPECT_NEAR(perVolt.front(), 30. / 400, 1e-12);
    EXPECT_NEAR(perVolt.back(), 50. / 400, 1e-12);
    EXPECT_NEAR(Column<double>(dataSet, "doubled").back(), 2 * 50. / 400, 1e-12);
    EXPECT_EQ(Column<int>(dataSet, "runIndex"), (std::vector<int>{0, 0, 0, 1, 1, 1}));

    // A column added from restRoot
    dataSet.Define("energyKeV", "ana_energy * 1000");
    const auto& columns = dataSet.GetColumns();
    EXPECT_NE(std::find(columns.begin(), columns.end(), "energyKeV"), columns.end());

    // Written: the name from the runs, the selected entries of each run
    dataSet.Write((dir / "D_[runRange]_[runTag].root").string());
    const fs::path fileName = dir / "D_00002_00003_Calib.root";
    ASSERT_TRUE(fs::exists(fileName));
    EXPECT_EQ(dataSet.GetRuns()[0].selectedEntries, 3);
    EXPECT_EQ(dataSet.GetRuns()[1].selectedEntries, 3);
    EXPECT_EQ(fs::path(dataSet.fOutputFileName), fileName);
    EXPECT_TRUE(TRestTools::isDataSet(fileName.string()));
    EXPECT_FALSE(TRestTools::isValidTRestRun(fileName.string()));

    // Its metadata: the dataset (with its input and output) and the cut applied
    const YAML::Node store = TRestYAMLUtils::ReadMetadataStore(fileName.string());
    EXPECT_EQ(store["dataSet"]["class"].as<std::string>(), "TRestDataSet");
    EXPECT_EQ(store["highEnergy"]["class"].as<std::string>(), "TRestCut");
    EXPECT_FALSE(store["run"].IsDefined());  // the runs are in RESTDataSetInfo
    // The code that wrote it
    EXPECT_EQ(store["dataSet"]["codeVersion"].as<std::string>(), REST_Version::GetVersion());
    EXPECT_EQ(store["dataSet"]["codeCommit"].as<std::string>(), REST_Version::GetCommit());
    EXPECT_EQ(store["dataSet"]["codeClean"].as<bool>(), REST_Version::IsClean());

    // Opened as it is
    TRestDataSet opened(fileName.string());
    ASSERT_TRUE(opened.HasDataFrame());
    ASSERT_EQ(opened.GetRuns().size(), 2u);
    EXPECT_EQ(opened.GetRuns()[1].run->GetRunNumber(), 3);
    EXPECT_EQ(opened.GetRuns()[1].run->GetParameter("runInfo.meshVoltage"), "400 V");
    EXPECT_EQ(opened.GetRuns()[0].selectedEntries, 3);
    EXPECT_EQ(opened.GetRuns()[0].entries, 5);
    EXPECT_EQ(*opened.GetDataFrame().Count(), 6u);
    const auto openedColumns = opened.GetColumns();
    for (const std::string column :
         {"runIndex", "timeSeconds", "timeNanoSecs", "energyPerVolt", "doubled", "energyKeV", "ana_energy"}) {
        EXPECT_NE(std::find(openedColumns.begin(), openedColumns.end(), column), openedColumns.end())
            << column;
    }
    EXPECT_EQ(opened.GetConfig()["class"].as<std::string>(), "TRestDataSet");
    EXPECT_THROW(TRestDataSet((dir / "runs" / "R00001_Calib.root").string()), std::runtime_error);
}

TEST(DataSet, MergeDataSets) {
    const fs::path dir = TestUtils::WorkDir();
    WriteRuns(dir);
    fs::create_directories(dir / "datasets");
    TRestDataSet first("first", DataSetConfig(dir, "runConditions: {number: \"runNumber == 1\"}\n"));
    first.Generate();
    first.Write((dir / "datasets" / "D_[runRange].root").string());
    TRestDataSet second("second", DataSetConfig(dir, "runConditions: {number: \"runNumber > 1\"}\n"));
    second.Generate();
    second.Write((dir / "datasets" / "D_[runRange].root").string());
    EXPECT_TRUE(fs::exists(dir / "datasets" / "D_00001.root"));
    EXPECT_TRUE(fs::exists(dir / "datasets" / "D_00002_00003.root"));

    YAML::Node node = YAML::Load("class: TRestDataSet\n");
    node["filePattern"] = (dir / "datasets" / "D_*.root").string();
    TRestDataSet merged("merged", node);
    merged.Generate();
    // The runs joined, runIndex renumbered
    ASSERT_EQ(merged.GetRuns().size(), 3u);
    EXPECT_EQ(merged.GetRuns()[0].run->GetRunNumber(), 1);
    EXPECT_EQ(merged.GetRuns()[2].run->GetRunNumber(), 3);
    EXPECT_EQ(*merged.GetDataFrame().Count(), 15u);
    EXPECT_EQ(Column<int>(merged, "runIndex").back(), 2);
    // The file of each run is the run file
    EXPECT_EQ(fs::path(merged.GetRuns()[2].fileName).filename(), "R00003_Calib.root");

    // The same run twice (a dataset and its runs) cannot be merged
    TestUtils::WriteRunFile(dir / "datasets", TestUtils::RunFile());  // R00001_Test.root, not a dataset
    YAML::Node mixed = YAML::Load("class: TRestDataSet\n");
    mixed["filePattern"] = (dir / "datasets" / "*.root").string();
    TRestDataSet mixedDataSet("mixed", mixed);
    EXPECT_THROW(mixedDataSet.Generate(), std::runtime_error);  // run files and datasets
}

TEST(DataSet, ExcludedFilesNotRead) {
    const fs::path dir = TestUtils::WorkDir();
    WriteRuns(dir);
    // Run 4 with another analysis tree (an older processing), left out by runConditions
    TestUtils::RunFile older;
    older.runNumber = 4;
    older.runTag = "Calib";
    older.observable = "old_energy";
    TestUtils::WriteRunFile(dir / "runs", older);

    TRestDataSet dataSet("dataSet", DataSetConfig(dir, "runConditions: {number: \"runNumber < 4\"}\n"));
    dataSet.Generate();
    ASSERT_EQ(dataSet.GetRuns().size(), 3u);
    EXPECT_EQ(*dataSet.GetDataFrame().Count(), 15u);
    const auto& columns = dataSet.GetColumns();
    EXPECT_NE(std::find(columns.begin(), columns.end(), "ana_energy"), columns.end());
    EXPECT_EQ(std::find(columns.begin(), columns.end(), "old_energy"), columns.end());
    fs::create_directories(dir / "datasets");
    dataSet.Write((dir / "datasets" / "D_[runRange].root").string());
    TRestDataSet opened((dir / "datasets" / "D_00001_00003.root").string());
    EXPECT_EQ(*opened.GetDataFrame().Count(), 15u);

    // Only run 4: its own tree
    TRestDataSet onlyOlder("onlyOlder", DataSetConfig(dir, "runConditions: {number: \"runNumber == 4\"}\n"));
    onlyOlder.Generate();
    EXPECT_EQ(Column<double>(onlyOlder, "old_energy"), (std::vector<double>{10, 20, 30, 40, 50}));
}

TEST(DataSet, Errors) {
    const fs::path dir = TestUtils::WorkDir();
    WriteRuns(dir);

    // A run twice: the same runNumber and subRunNumber in two files
    TestUtils::RunFile repeated;
    repeated.runNumber = 2;
    repeated.runTag = "Calib2";
    TestUtils::WriteRunFile(dir / "runs", repeated);  // R00002_Calib2.root
    YAML::Node all = YAML::Load("class: TRestDataSet\n");
    all["filePattern"] = (dir / "runs" / "R*.root").string();
    TRestDataSet twice("twice", all);
    try {
        twice.Generate();
        FAIL() << "a repeated run must throw";
    } catch (const std::runtime_error& error) {
        EXPECT_NE(std::string(error.what()).find("twice"), std::string::npos) << error.what();
    }

    // A cut that is not given
    TRestDataSet withCut("withCut", DataSetConfig(dir, "cuts: [missingCut]\n"));
    EXPECT_THROW(withCut.Generate(), std::runtime_error);

    // No run selected, no files, no pattern
    TRestDataSet none("none", DataSetConfig(dir, "runConditions: {number: \"runNumber > 100\"}\n"));
    EXPECT_THROW(none.Generate(), std::runtime_error);
    YAML::Node noFiles = YAML::Load("class: TRestDataSet\n");
    noFiles["filePattern"] = (dir / "runs" / "X*.root").string();
    TRestDataSet empty("empty", noFiles);
    EXPECT_THROW(empty.Generate(), std::runtime_error);
    TRestDataSet noPattern("noPattern", YAML::Load("class: TRestDataSet\n"));
    EXPECT_THROW(noPattern.Generate(), std::runtime_error);

    // Not generated
    EXPECT_THROW(noPattern.Write((dir / "out.root").string()), std::runtime_error);
    EXPECT_THROW(noPattern.Define("x", "1"), std::runtime_error);
    // An empty run condition
    EXPECT_THROW(TRestDataSet("bad", DataSetConfig(dir, "runConditions: {a: \"\"}\n")), std::runtime_error);
    // inputFileName (a dataset already generated) with a key of the generation: thrown before opening it
    EXPECT_THROW(TRestDataSet("both", DataSetConfig(dir, "inputFileName: Dataset.root\n")),
                 std::runtime_error);
    EXPECT_THROW(TRestDataSet("both", YAML::Load("{inputFileName: Dataset.root, cuts: [fiducial]}")),
                 std::runtime_error);
}

TEST(DataSet, SetupsAndProcessings) {
    const fs::path dir = TestUtils::WorkDir();
    // Runs 1 and 2 processed with the cut a, run 3 with the cut b and 40 more: the same processes, other
    // parameters
    const auto pipeline = [](const std::string& process) {
        const YAML::Node node = YAML::Load("class: TRestEventProcessManager\n" + process);
        return TRestEventProcessManager("pipeline", node);
    };
    TRestEventProcessManager cutA = pipeline("select: {class: TRestSelectionProcess, event: X, cuts: [a]}\n");
    std::string cutsB = "b";
    for (int cut = 1; cut <= 40; cut++) cutsB += ", cut" + std::to_string(cut);
    TRestEventProcessManager cutB =
        pipeline("select: {class: TRestSelectionProcess, event: X, cuts: [" + cutsB + "]}\n");
    for (int number = 1; number <= 3; number++) {
        TestUtils::RunFile run;
        run.runNumber = number;
        run.runTag = "Calib";
        TestUtils::WriteRunFile(dir / "runs", run, {number < 3 ? &cutA : &cutB});
    }
    TRestDataSet dataSet("dataSet", DataSetConfig(dir));
    // A warning lists the parameters that differ, a long list shortened with its number of values
    ::testing::internal::CaptureStdout();
    dataSet.Generate();
    const std::string log = ::testing::internal::GetCapturedStdout();
    EXPECT_NE(log.find("pipeline.select.cuts: [a] (2 runs: "), std::string::npos) << log;
    EXPECT_NE(log.find("[b, cut1, cut2, "), std::string::npos) << log;
    EXPECT_NE(log.find("... (41 values) (1 runs: "), std::string::npos) << log;
    EXPECT_EQ(log.find("cut40"), std::string::npos) << log;
    ASSERT_EQ(dataSet.GetProcessings().size(), 2u);
    ASSERT_EQ(dataSet.GetRuns().size(), 3u);
    EXPECT_EQ(dataSet.GetRuns()[1].processing, 0);
    EXPECT_EQ(dataSet.GetRuns()[2].processing, 1);
    EXPECT_EQ(dataSet.GetProcessing(0)["pipeline"]["select"]["cuts"][0].as<std::string>(), "a");
    EXPECT_EQ(dataSet.GetProcessing(2)["pipeline"]["select"]["cuts"][0].as<std::string>(), "b");
    EXPECT_EQ(dataSet.GetProcessing(2)["pipeline"]["select"]["cuts"].size(), 41u);
    EXPECT_FALSE(dataSet.GetProcessing(2)["pipeline"]["verbose"].IsDefined());  // not a processing parameter
    EXPECT_THROW(dataSet.GetProcessing(3), std::runtime_error);
    // Written and opened: the processings and the processing of each run kept
    dataSet.Write((dir / "D_[runRange].root").string());
    TRestDataSet opened((dir / "D_00001_00003.root").string());
    ASSERT_EQ(opened.GetProcessings().size(), 2u);
    EXPECT_EQ(opened.GetRuns()[2].processing, 1);
    EXPECT_EQ(opened.GetProcessing(2)["pipeline"]["select"]["cuts"][0].as<std::string>(), "b");

    // Another process: another setup, an error
    TRestEventProcessManager other = pipeline("other: {class: TRestSelectionProcess, event: X}\n");
    TestUtils::RunFile fourth;
    fourth.runNumber = 4;
    fourth.runTag = "Calib";
    TestUtils::WriteRunFile(dir / "runs", fourth, {&other});
    TRestDataSet withOther("withOther", DataSetConfig(dir));
    std::string message;
    try {
        withOther.Generate();
    } catch (const std::runtime_error& error) {
        message = error.what();
    }
    EXPECT_NE(message.find("the processes of 'pipeline' of"), std::string::npos) << message;
    EXPECT_NE(message.find("R00004_Calib.root is not the same as in"), std::string::npos) << message;

    // Another analysis tree (another observable): another setup
    fs::remove(dir / "runs" / "R00004_Calib.root");
    TestUtils::RunFile older;
    older.runNumber = 5;
    older.runTag = "Calib";
    older.observable = "old_energy";
    TestUtils::WriteRunFile(dir / "runs", older, {&cutA});
    TRestDataSet withOlder("withOlder", DataSetConfig(dir));
    message.clear();
    try {
        withOlder.Generate();
    } catch (const std::runtime_error& error) {
        message = error.what();
    }
    EXPECT_NE(message.find("the branches of the analysis tree"), std::string::npos) << message;
}

TEST(DataSet, DatesUnitsAndRunParameters) {
    const fs::path dir = TestUtils::WorkDir();
    WriteRuns(dir);  // 2023/11/14 (local time within a day of it)
    // Run 4 ten days later
    TestUtils::RunFile later;
    later.runNumber = 4;
    later.runTag = "Calib";
    later.startTime = 1.7e9 + 10 * 86400;
    TestUtils::WriteRunFile(dir / "runs", later);

    // Dates in runConditions, in both formats
    TRestDataSet byDate("byDate",
                        DataSetConfig(dir, "runConditions: {d: 'startTime > date(\"2023/11/19\")'}\n"));
    byDate.Generate();
    ASSERT_EQ(byDate.GetRuns().size(), 1u);
    EXPECT_EQ(byDate.GetRuns()[0].run->GetRunNumber(), 4);
    TRestDataSet beforeDate(
        "beforeDate", DataSetConfig(dir, "runConditions: {d: 'endTime < date(\"2023-11-19 12:00\")'}\n"));
    beforeDate.Generate();
    EXPECT_EQ(beforeDate.GetRuns().size(), 3u);

    // A cut with units: 0.025 MeV is 25 keV (REST units)
    TRestCut withUnits("withUnits",
                       YAML::Load("class: TRestCut\nconditions: {e: \"ana_energy > 0.025 MeV\"}\n"));
    TRestDataSet inKeV("inKeV",
                       DataSetConfig(dir, "runConditions: {n: \"runNumber == 1\"}\ncuts: [withUnits]\n"));
    inKeV.Generate({&withUnits});
    EXPECT_EQ(Column<double>(inKeV, "ana_energy"), (std::vector<double>{30, 40, 50}));

    // A cut with a run parameter, the one of the run of each entry: above 30 in run 1 (300 V), above 40 in
    // runs 2 and 3 (400 V)
    TRestCut perRun("perRun", YAML::Load("class: TRestCut\n"
                                         "conditions: {e: \"ana_energy > runInfo.meshVoltage / 10\"}\n"));
    TRestDataSet byRun("byRun",
                       DataSetConfig(dir, "runConditions: {n: \"runNumber < 4\"}\ncuts: [perRun]\n"));
    byRun.Generate({&perRun});
    EXPECT_EQ(Column<double>(byRun, "ana_energy"), (std::vector<double>{40, 50, 50, 50}));
    EXPECT_EQ(Column<int>(byRun, "runIndex"), (std::vector<int>{0, 0, 1, 2}));
}

TEST(DataSet, OpenedDataSetDefinedAndWritten) {
    const fs::path dir = TestUtils::WorkDir();
    WriteRuns(dir);
    TRestCut highEnergy("highEnergy", YAML::Load("class: TRestCut\nconditions: {e: \"ana_energy > 25\"}\n"));
    TRestDataSet dataSet("dataSet", DataSetConfig(dir, "cuts: [highEnergy]\n"));
    dataSet.Generate({&highEnergy});
    dataSet.Write((dir / "First.root").string());

    // A column added to the dataset opened, with a run parameter, and written again
    TRestDataSet opened((dir / "First.root").string());
    opened.Define("perVolt", "ana_energy / runInfo.meshVoltage");
    const auto perVolt = Column<double>(opened, "perVolt");
    ASSERT_EQ(perVolt.size(), 9u);
    EXPECT_NEAR(perVolt.back(), 50. / 300, 1e-12);
    opened.Write((dir / "Second.root").string());

    TRestDataSet second((dir / "Second.root").string());
    EXPECT_EQ(*second.GetDataFrame().Count(), 9u);
    ASSERT_EQ(second.GetRuns().size(), 3u);
    EXPECT_EQ(second.GetRuns()[0].selectedEntries, 3);
    EXPECT_NEAR(Column<double>(second, "perVolt").back(), 50. / 300, 1e-12);
    // Its metadata: those of the opened file (the cut it applied), its configuration with the new output
    const YAML::Node store = TRestYAMLUtils::ReadMetadataStore((dir / "Second.root").string());
    EXPECT_EQ(store["highEnergy"]["class"].as<std::string>(), "TRestCut");
    EXPECT_EQ(fs::path(store["dataSet"]["outputFileName"].as<std::string>()), dir / "Second.root");
    EXPECT_EQ(store["dataSet"]["cuts"][0].as<std::string>(), "highEnergy");
}

TEST(DataSet, FirstSetupDifference) {
    const std::map<std::string, std::string> setup = {{"geometry", "abc"}, {"readout", "r1"}};
    EXPECT_FALSE(TRestDataSet::FirstSetupDifference(setup, setup));
    // Another description, a name only in the current one, a name only in the reference
    auto other = setup;
    other["readout"] = "r2";
    EXPECT_EQ(TRestDataSet::FirstSetupDifference(setup, other), "readout");
    other = setup;
    other["branches"] = "x/D";
    EXPECT_EQ(TRestDataSet::FirstSetupDifference(setup, other), "branches");
    other = setup;
    other.erase("geometry");
    EXPECT_EQ(TRestDataSet::FirstSetupDifference(setup, other), "geometry");
    EXPECT_EQ(TRestDataSet::FirstSetupDifference(other, setup), "geometry");
    EXPECT_FALSE(TRestDataSet::FirstSetupDifference({}, {}));
}

// ---------------------------------------------------------------------------
// TRestAnalysisPlot: the combined canvas of a run file
// ---------------------------------------------------------------------------

namespace {
/// Texts (TLatex) of a pad and of its sub-pads
void CollectTexts(TVirtualPad* pad, std::vector<std::string>& texts) {
    for (TObject* object : *pad->GetListOfPrimitives()) {
        if (auto* latex = dynamic_cast<TLatex*>(object)) texts.emplace_back(latex->GetTitle());
        if (auto* subPad = dynamic_cast<TVirtualPad*>(object)) CollectTexts(subPad, texts);
    }
}
}  // namespace

TEST(AnalysisPlot, HistogramsPanelAndOutputFile) {
    const fs::path dir = TestUtils::WorkDir();
    const std::string runFile = TestUtils::WriteRunFile(dir, TestUtils::RunFile());
    // A cut with run parameters, a text and units, as in a dataset
    const std::string cut =
        "high: {class: TRestCut, conditions: {e: \"ana_energy > 25\"}}\n"
        "byRun: {class: TRestCut, conditions: {v: 'runInfo.meshVoltage > 0.2 kV && runTag == \"Test\"', "
        "e: \"ana_energy > 0.035 MeV\"}}\n";
    TRestManager manager("manager", YAML::Load("class: TRestManager\n" + cut));
    YAML::Node config = YAML::Load(R"(
class: TRestAnalysisPlot
previewPlot: false
canvasDivisions: [3, 1]
panels:
  - labels:
      - {text: "Entries {entries}", position: [0.1, 0.8]}
      - {text: "Mean {mean(ana_energy)|%.1f}", position: [0.1, 0.6]}
      - {text: "Tag {run.runTag}", position: [0.1, 0.4]}
      - {text: "Typo {mean(ana_energi)}", position: [0.1, 0.3]}
      - {text: "Integer {entries|%d}", position: [0.1, 0.2]}
      - {text: "Percent {100*entries/allEntries|%.0f%%}", position: [0.1, 0.1]}
  - cuts: [high]
    labels:
      - {text: "Fraction {entries/allEntries|%.2f}", position: [0.1, 0.8]}
plots:
  - name: energy
    legend: true
    histos:
      - {name: all, variables: [{name: ana_energy, range: [0, 60], nBins: 6}]}
      - {name: high, cuts: [high], variables: [{name: ana_energy, range: [0, 60], nBins: 6}]}
      - {name: byRun, cuts: [byRun], variables: [{name: ana_energy, range: [0, 60], nBins: 6}]}
)");
    config["outputFileName"] = (dir / "plots_[runTag].root").string();
    TRestAnalysisPlot plot("plots", config);
    plot.PlotCombinedCanvas(runFile, &manager);

    // The histograms (all the entries, and those of the cut) and the canvas in the output file
    const fs::path output = dir / "plots_Test.root";
    ASSERT_TRUE(fs::exists(output));
    std::unique_ptr<TFile> file(TFile::Open(output.string().c_str(), "READ"));
    auto* all = file->Get<TH1>("all");
    auto* high = file->Get<TH1>("high");
    ASSERT_NE(all, nullptr);
    ASSERT_NE(high, nullptr);
    EXPECT_DOUBLE_EQ(all->GetEntries(), 5);
    EXPECT_DOUBLE_EQ(high->GetEntries(), 3);
    EXPECT_DOUBLE_EQ(all->GetBinContent(all->FindBin(20)), 1);
    EXPECT_DOUBLE_EQ(high->GetBinContent(high->FindBin(20)), 0);
    auto* byRun = file->Get<TH1>("byRun");
    ASSERT_NE(byRun, nullptr);
    EXPECT_DOUBLE_EQ(byRun->GetEntries(), 2);  // 40 and 50 keV
    // The metadata of the manager in the new file
    EXPECT_EQ(TRestMetadata::ReadMetadata(file.get(), "high")["class"].as<std::string>(), "TRestCut");

    // The panel with its expressions replaced
    auto* canvas = file->Get<TCanvas>("plots");
    ASSERT_NE(canvas, nullptr);
    std::vector<std::string> texts;
    CollectTexts(canvas, texts);
    // An observable that is not a column: "?" with a warning (a jitted filter failed at the event loop and
    // aborted every plot); a format that is not a conversion of a double (%d): the default; %% kept
    for (const std::string text :
         {"Entries 5", "Mean 30.0", "Tag Test", "Fraction 0.60", "Typo ?", "Integer 5", "Percent 100%"}) {
        EXPECT_NE(std::find(texts.begin(), texts.end(), text), texts.end()) << text;
    }
    file.reset();

    // A later plot of the same manager adds to the file; a plot of another manager creates it again (PLOT-5)
    YAML::Node again = YAML::Load(
        "class: TRestAnalysisPlot\npreviewPlot: false\n"
        "plots: [{name: again, histos: [{name: again,\n"
        "  variables: [{name: ana_energy, range: [0, 60], nBins: 6}]}]}]\n");
    again["outputFileName"] = config["outputFileName"];
    TRestAnalysisPlot sameManager("sameManager", again);
    sameManager.PlotCombinedCanvas(runFile, &manager);
    file.reset(TFile::Open(output.string().c_str(), "READ"));
    EXPECT_NE(file->Get<TH1>("all"), nullptr);
    EXPECT_NE(file->Get<TH1>("again"), nullptr);
    file.reset();
    TRestManager otherManager("otherManager", YAML::Load("class: TRestManager\n"));
    TRestAnalysisPlot newManager("newManager", again);
    newManager.PlotCombinedCanvas(runFile, &otherManager);
    file.reset(TFile::Open(output.string().c_str(), "READ"));
    EXPECT_EQ(file->Get<TH1>("all"), nullptr);
    EXPECT_NE(file->Get<TH1>("again"), nullptr);
}

TEST(AnalysisPlot, Errors) {
    const fs::path dir = TestUtils::WorkDir();
    const std::string runFile = TestUtils::WriteRunFile(dir, TestUtils::RunFile());
    // A cut not in the manager
    TRestAnalysisPlot withCut(
        "plots", YAML::Load("{class: TRestAnalysisPlot, previewPlot: false, cuts: [missing], plots: "
                            "[{name: energy, variables: [{name: ana_energy, range: [0, 60]}]}]}"));
    EXPECT_THROW(withCut.PlotCombinedCanvas(runFile), std::runtime_error);
    // Unknown key of a plot
    EXPECT_THROW(TRestAnalysisPlot("plots", YAML::Load("{class: TRestAnalysisPlot, plots: [{name: energy, "
                                                       "colour: red}]}")),
                 std::runtime_error);
}

TEST(AnalysisPlot, PlotOptions) {
    const fs::path dir = TestUtils::WorkDir();
    WriteRuns(dir);
    TRestDataSet generated("dataSet", DataSetConfig(dir));
    generated.Generate();
    generated.Write((dir / "D_[runRange].root").string());
    const std::string dataSetFile = (dir / "D_00001_00003.root").string();
    TRestManager manager("manager",
                         YAML::Load("class: TRestManager\n"
                                    "none: {class: TRestCut, conditions: {e: \"ana_energy < 0\"}}\n"));

    YAML::Node config = YAML::Load(R"(
class: TRestAnalysisPlot
previewPlot: false
canvasDivisions: [3, 3]
plots:
  - name: normalized
    normalize: 1
    variables: [{name: ana_energy, range: [0, 60], nBins: 6}]
  - name: rate
    scale: "binSize*runLength*3600"
    variables: [{name: ana_energy, range: [0, 60], nBins: 6}]
  - name: time
    timeDisplay: true
    variables: [{name: timeSeconds, nBins: 10}]
  - name: map
    option: colz
    scale: binSize
    variables: [{name: ana_energy, range: [0, 60], nBins: 6}, {name: runIndex, range: [0, 3], nBins: 3}]
  - name: automatic
    variables: [{name: ana_energy}]
  - name: expression
    variables: [{name: "2*ana_energy + 1", range: [0, 120], nBins: 12}]
  - name: empty
    normalize: 1
    histos:
      - {name: none, cuts: [none], variables: [{name: ana_energy}]}
      - {name: some, variables: [{name: ana_energy, range: [0, 60], nBins: 6}]}
)");
    // The names with a run key (of the first run) and an expression; a plot saved alone
    config["outputFileName"] = (dir / "plots_[runTag]_{entries|%.0f}.root").string();
    config["save"] = (dir / "plots_{run.runTag}.pdf").string();
    config["plots"][4]["save"] = (dir / "automatic_{entries|%.0f}.pdf").string();
    TRestAnalysisPlot plot("plots", config);
    plot.PlotCombinedCanvas(dataSetFile, &manager);

    EXPECT_TRUE(fs::exists(dir / "plots_Calib.pdf"));
    EXPECT_TRUE(fs::exists(dir / "automatic_15.pdf"));
    const fs::path output = dir / "plots_Calib_15.root";
    ASSERT_TRUE(fs::exists(output));
    std::unique_ptr<TFile> file(TFile::Open(output.string().c_str(), "READ"));
    const auto histogram = [&file](const std::string& name) {
        auto* object = file->Get<TH1>(name.c_str());
        if (!object) ADD_FAILURE() << "no histogram " << name;
        return object;
    };

    // normalize: the integral; scale: a rate per bin width and per second of the runs (3 runs of 1800 s)
    auto* normalized = histogram("normalized");
    ASSERT_NE(normalized, nullptr);
    EXPECT_NEAR(normalized->Integral(), 1, 1e-12);
    auto* rate = histogram("rate");
    ASSERT_NE(rate, nullptr);
    EXPECT_NEAR(rate->GetBinContent(rate->FindBin(15)), 3 / (10 * 1.5 * 3600), 1e-15);

    // timeDisplay without range: the X axis from the start to the end of the runs, no entry out of it
    auto* time = histogram("time");
    ASSERT_NE(time, nullptr);
    EXPECT_DOUBLE_EQ(time->GetXaxis()->GetXmin(), generated.GetStartTime());
    EXPECT_NEAR(time->GetXaxis()->GetXmax(), generated.GetEndTime(), 1e-3);
    EXPECT_DOUBLE_EQ(time->GetBinContent(0), 0);
    EXPECT_DOUBLE_EQ(time->GetBinContent(11), 0);
    // The 5 entries of each run in the bins of its first seconds (bins of a bit more than 900 s: the first
    // entry of a run starting 3600 s after the first one is at the end of the previous bin)
    for (const auto& run : generated.GetRuns()) {
        const double start = run.run->GetStartTime();
        EXPECT_DOUBLE_EQ(time->Integral(time->FindBin(start), time->FindBin(start + 4)), 5) << start;
    }
    EXPECT_DOUBLE_EQ(time->Integral(), 15);

    // 2D, scaled by the bin area (10 x 1)
    auto* map = histogram("map");
    ASSERT_NE(map, nullptr);
    EXPECT_EQ(map->GetDimension(), 2);
    EXPECT_DOUBLE_EQ(map->GetEntries(), 15);
    EXPECT_NEAR(map->GetBinContent(map->FindBin(35, 1.5)), 0.1, 1e-12);  // 30 keV of the second run

    // Automatic range: every entry inside it
    auto* automatic = histogram("automatic");
    ASSERT_NE(automatic, nullptr);
    EXPECT_DOUBLE_EQ(automatic->GetEntries(), 15);
    EXPECT_DOUBLE_EQ(automatic->Integral(), 15);
    EXPECT_LE(automatic->GetXaxis()->GetXmin(), 10);
    EXPECT_GT(automatic->GetXaxis()->GetXmax(), 50);

    // An expression of the observables
    auto* expression = histogram("expression");
    ASSERT_NE(expression, nullptr);
    EXPECT_DOUBLE_EQ(expression->GetBinContent(expression->FindBin(21)), 3);
    EXPECT_DOUBLE_EQ(expression->GetBinContent(expression->FindBin(101)), 3);

    // An empty histogram (exclusive cut, automatic range): written, not normalized; the other one is
    auto* none = histogram("none");
    auto* some = histogram("some");
    ASSERT_NE(none, nullptr);
    ASSERT_NE(some, nullptr);
    EXPECT_DOUBLE_EQ(none->GetEntries(), 0);
    EXPECT_DOUBLE_EQ(none->Integral(), 0);
    EXPECT_NEAR(some->Integral(), 1, 1e-12);
    file.reset();

    // Vector observables of a dataset (a column added with Define): an entry per element, the elements
    // selected by a condition on them
    TRestDataSet dataSet(dataSetFile);
    dataSet.Define("pair", "ROOT::RVecD{ana_energy, ana_energy + 1}");
    YAML::Node vectorConfig = YAML::Load(R"(
class: TRestAnalysisPlot
previewPlot: false
plots:
  - name: elements
    variables: [{name: pair, range: [0, 60], nBins: 60}]
  - name: selected
    variables: [{name: "pair[pair > 30]", range: [0, 60], nBins: 60}]
)");
    vectorConfig["outputFileName"] = (dir / "vectors.root").string();
    TRestAnalysisPlot vectors("vectors", vectorConfig);
    vectors.PlotCombinedCanvas(dataSet, &manager);
    file.reset(TFile::Open((dir / "vectors.root").string().c_str(), "READ"));
    auto* elements = histogram("elements");
    auto* selected = histogram("selected");
    ASSERT_NE(elements, nullptr);
    ASSERT_NE(selected, nullptr);
    EXPECT_DOUBLE_EQ(elements->GetEntries(), 30);
    EXPECT_DOUBLE_EQ(elements->GetBinContent(elements->FindBin(11.5)), 3);
    EXPECT_DOUBLE_EQ(selected->GetEntries(), 15);  // 31, 40, 41, 50 and 51 of each run
    EXPECT_DOUBLE_EQ(selected->GetBinContent(selected->FindBin(30.5)), 0);
}
