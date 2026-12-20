/// Unit tests of TRestRun: the configuration (output file name with [parameter] patterns and mainDataPath,
/// "/dev/null" output, run parameters taken from the name of the input file with inputFormat), writing a
/// small run file (analysis tree with observables, metadata) and reading it back (run parameters,
/// entries, observables, metadata of the file), and a run configured with that file as input
/// (inheritInputRun), and the history of the processing of a file processed twice (AddHistoricMetadata,
/// ReadMetadataHistory). The files are written in a work directory per test.

#include <TFile.h>
#include <TNamed.h>
#include <TRestCut.h>
#include <TRestManager.h>
#include <TRestRun.h>
#include <TRestSelectionProcess.h>
#include <TRestTools.h>
#include <TRestVersion.h>
#include <TRestYAMLUtils.h>
#include <TTree.h>
#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "TestUtils.h"

namespace fs = std::filesystem;

TEST(Run, OutputFileName) {
    const fs::path dir = TestUtils::WorkDir();
    YAML::Node node = YAML::Load(
        "class: TRestRun\n"
        "runNumber: 7\n"
        "runTag: My Tag\n"
        "runInfo: {meshVoltage: 300 V}\n"
        "outputFileName: \"R[runNumber]_[runTag]_[runInfo.meshVoltage].root\"\n");
    node["mainDataPath"] = dir.string();
    TRestRun run("run", node);
    EXPECT_EQ(run.GetClassName(), "TRestRun");
    EXPECT_EQ(run.GetRunNumber(), 7);
    // Relative to mainDataPath, the texts without spaces
    EXPECT_EQ(fs::path(run.GetOutputFileName()), dir / "R00007_MyTag_300V.root");
    EXPECT_FALSE(run.HasNullOutput());
    EXPECT_FALSE(run.HasOutputFileOpen());  // opened by OpenOutputFile
    EXPECT_FALSE(run.IsOpen());             // no input
    // The resolved values are written to the node
    EXPECT_EQ(run.GetYAMLNode()["outputFileName"].as<std::string>(), run.GetOutputFileName());

    EXPECT_EQ(run.PrefixMainDataPath("/abs/file.root"), "/abs/file.root");
    EXPECT_EQ(run.PrefixMainDataPath("/dev/null"), "/dev/null");

    // Without mainDataPath, the output file name stays relative: to the launch directory, not to the one
    // where the configuration was read (restG4 reads it from the directory of the configuration file)
    TRestRun relative("run",
                      YAML::Load("class: TRestRun\nrunNumber: 7\noutputFileName: \"R[runNumber].root\"\n"));
    EXPECT_EQ(relative.GetOutputFileName(), "R00007.root");
}

TEST(Run, NullOutputAndErrors) {
    TRestRun null("run", YAML::Load("class: TRestRun\nrunNumber: 1\noutputFileName: Null\n"));
    EXPECT_TRUE(null.HasNullOutput());
    EXPECT_EQ(null.GetOutputFileName(), "/dev/null");
    TRestRun defaults("run", YAML::Load("class: TRestRun\nrunNumber: 1\n"));
    EXPECT_TRUE(defaults.HasNullOutput());

    EXPECT_THROW(TRestRun("run", YAML::Load("class: TRestRun\nrunTag: preserve\n")), std::runtime_error);
    EXPECT_THROW(TRestRun("run", YAML::Load("class: TRestRun\noutputFileName: \"R[unknown].root\"\n")),
                 std::runtime_error);
    // A configuration key that does not exist (as restManager creates it, by class)
    EXPECT_THROW(MetadataClassRegistry::Instance().Create(
                     "run", YAML::Load("class: TRestRun\nrunNumber: 1\noutputFile: x.root\n")),
                 std::runtime_error);
    // Not a REST run file
    EXPECT_THROW(TRestRun("/nonexistent/file.root"), std::runtime_error);
}

TEST(Run, ParametersFromInputFileName) {
    const fs::path dir = TestUtils::WorkDir();
    // Not a REST run file (e.g. a DAQ file): not opened, its name gives the run parameters
    const fs::path input = dir / "R00042_Calib_V350.dat";
    TestUtils::WriteFile(input, "raw data");
    YAML::Node node = YAML::Load(
        "class: TRestRun\n"
        "runType: given\n"
        "inputFormat: \"R[runNumber]_[runTag]_V[runInfo.meshVoltage].dat\"\n");
    node["inputFileName"] = input.string();
    TRestRun run("run", node);
    EXPECT_FALSE(run.IsOpen());
    EXPECT_EQ(run.GetRunNumber(), 42);
    EXPECT_EQ(run.GetRunTag(), "Calib");
    EXPECT_EQ(run.GetRunType(), "given");  // the configuration wins
    EXPECT_EQ(run.GetRunInformation().at("meshVoltage"), "350");

    const auto parameters = run.ParseInputFormat();
    EXPECT_EQ(parameters.at("runNumber"), "00042");
    EXPECT_EQ(parameters.at("runInfo.meshVoltage"), "350");

    // "_" in one text parameter: taken when only one of them gives a match
    const fs::path underscore = dir / "Run00058_OpenLoopRings_AlphaCAMM_241Am_Calibration_002.dat";
    TestUtils::WriteFile(underscore, "raw data");
    YAML::Node literal = YAML::Load(
        "class: TRestRun\n"
        "inputFormat: \"Run[runNumber]_[runTag]_AlphaCAMM_[runType]_[subRunNumber].dat\"\n");
    literal["inputFileName"] = underscore.string();
    TRestRun withUnderscore("run", literal);
    EXPECT_EQ(withUnderscore.GetRunNumber(), 58);
    EXPECT_EQ(withUnderscore.GetSubRunNumber(), 2);
    EXPECT_EQ(withUnderscore.GetRunTag(), "OpenLoopRings");
    EXPECT_EQ(withUnderscore.GetRunType(), "241Am_Calibration");
    // Ambiguous ("_" in the tag or in the type): nothing taken
    YAML::Node ambiguous = YAML::Load(
        "class: TRestRun\n"
        "inputFormat: \"Run[runNumber]_[runTag]_[experimentName]_[runType]_[subRunNumber].dat\"\n");
    ambiguous["inputFileName"] = underscore.string();
    EXPECT_TRUE(TRestRun("run", ambiguous).ParseInputFormat().empty());

    // A [parameter] that is not of the run
    YAML::Node wrong = YAML::Load("class: TRestRun\ninputFormat: \"R[runNumber]_[detector].dat\"\n");
    wrong["inputFileName"] = input.string();
    EXPECT_THROW(TRestRun("run", wrong), std::runtime_error);
}

TEST(Run, WriteAndReadRunFile) {
    const fs::path dir = TestUtils::WorkDir();
    TRestCut cut("fiducial", YAML::Load("class: TRestCut\nconditions: {e: \"ana_energy > 25\"}\n"));
    TestUtils::RunFile description;
    description.runNumber = 12;
    const std::string fileName = TestUtils::WriteRunFile(dir, description, {&cut});
    EXPECT_EQ(fs::path(fileName), dir / "R00012_Test.root");
    EXPECT_TRUE(TRestTools::isRootFile(fileName));
    EXPECT_TRUE(TRestTools::isValidTRestRun(fileName));
    EXPECT_FALSE(TRestTools::isDataSet(fileName));

    TRestRun run(fileName);
    ASSERT_TRUE(run.IsOpen());
    EXPECT_EQ(run.GetName(), "run");
    // The parameters of the run of the file
    EXPECT_EQ(run.GetRunNumber(), 12);
    EXPECT_EQ(run.GetRunTag(), "Test");
    EXPECT_EQ(run.GetRunType(), "Test");
    EXPECT_EQ(run.GetRunInformation().at("meshVoltage"), "300 V");
    EXPECT_DOUBLE_EQ(run.GetStartTime(), description.startTime);
    EXPECT_DOUBLE_EQ(run.GetEndTime(), description.startTime + 1800);
    EXPECT_EQ(run.GetEntriesSaved(), 5);
    EXPECT_EQ(run.GetEntries(), 5);

    // Observables of the input analysis tree, entry by entry: GetNextEntry starts at the first one
    EXPECT_EQ(run.GetCurrentEntry(), -1);
    ASSERT_TRUE(run.GetNextEntry());
    EXPECT_EQ(run.GetCurrentEntry(), 0);
    EXPECT_DOUBLE_EQ(run.GetObservable<double>("ana_energy"), 10.);
    ASSERT_TRUE(run.GetEntry(2));
    EXPECT_EQ(run.GetCurrentEntry(), 2);
    EXPECT_DOUBLE_EQ(run.GetObservable<double>("ana_energy"), 30.);
    EXPECT_EQ(run.GetObservable<int>("eventID"), 2);
    EXPECT_THROW(run.GetObservable<int>("ana_energy"), std::runtime_error);  // another type
    EXPECT_THROW(run.GetObservable<double>("ana_missing"), std::runtime_error);
    ASSERT_TRUE(run.GetNextEntry());
    EXPECT_DOUBLE_EQ(run.GetObservable<double>("ana_energy"), 40.);
    EXPECT_FALSE(run.GetEntry(10));

    EXPECT_EQ(run.GetEntryWithID(4), 4);
    EXPECT_DOUBLE_EQ(run.GetObservable<double>("ana_energy"), 50.);
    EXPECT_EQ(run.GetEntryWithID(99), -1);

    // The code that wrote the file
    EXPECT_EQ(run.fCodeVersion, REST_Version::GetVersion());
    EXPECT_EQ(run.fCodeCommit, REST_Version::GetCommit());
    EXPECT_EQ(run.fCodeClean, REST_Version::IsClean());

    // The metadata of the file
    EXPECT_EQ(run.GetMetadata("run")["runNumber"].as<int>(), 12);
    EXPECT_EQ(run.GetMetadata("fiducial")["class"].as<std::string>(), "TRestCut");
    auto* storedCut = dynamic_cast<TRestCut*>(run.GetMetadataClass("TRestCut"));
    ASSERT_NE(storedCut, nullptr);
    EXPECT_EQ(storedCut->GetName(), "fiducial");
    EXPECT_EQ(storedCut->GetRunInfo(), &run);
    EXPECT_EQ(run.GetMetadataOfType<TRestCut>().size(), 1u);
    // Its own TRestRun is not in the store
    EXPECT_EQ(run.GetMetadataClass("TRestRun"), nullptr);
    EXPECT_FALSE(run.HasEvent("TRestRawSignalEvent"));
    EXPECT_EQ(run.GetEvent(), nullptr);

    // The input events of a process: the entries of the input file; unknown (-1) without one, so that a
    // generator without its own count does not run zero events (CORE-9)
    TRestSelectionProcess select("select",
                                 YAML::Load("class: TRestSelectionProcess\nevent: TRestHitsEvent\n"));
    select.SetRunInfo(&run);
    EXPECT_EQ(select.GetInputEventCount(), 5);

    run.CloseFiles();
    EXPECT_FALSE(run.IsOpen());
    EXPECT_EQ(select.GetInputEventCount(), -1);
    // Nothing of the closed file is left (CORE-7)
    EXPECT_EQ(run.GetEntries(), 0);
    EXPECT_EQ(run.GetAnalysisTree(), nullptr);
    EXPECT_EQ(run.GetMetadataClass("TRestCut"), nullptr);
    EXPECT_TRUE(run.GetMetadata("fiducial").IsNull());

    // An AnalysisTree that is not a TTree: an error, not a crash (CORE-10)
    {
        TFile file(fileName.c_str(), "UPDATE");
        TNamed("AnalysisTree", "not a tree").Write("AnalysisTree", TObject::kOverwrite);
        file.Close();
    }
    EXPECT_THROW({ TRestRun broken(fileName); }, std::runtime_error);
}

TEST(Run, ObservablesWhileProcessing) {
    const fs::path dir = TestUtils::WorkDir();
    YAML::Node node = YAML::Load("class: TRestRun\nrunNumber: 3\nrunTag: Obs\n");
    node["outputFileName"] = (dir / "R[runNumber]_[runTag].root").string();
    TRestRun run("run", node);
    double unbound = 0;
    EXPECT_THROW(run.SetObservable("x", unbound), std::runtime_error);  // no output file yet

    run.OpenOutputFile();
    EXPECT_TRUE(run.HasOutputFileOpen());
    double energy = 0;
    std::string label = "none";
    run.SetObservable("proc_energy", energy);
    run.SetObservable("proc_label", label);
    // The reference is bound to the variable of the process
    const double& bound = run.GetObservable<double>("proc_energy");
    energy = 12.5;
    EXPECT_DOUBLE_EQ(bound, 12.5);
    label = "text";
    EXPECT_EQ(run.GetObservable<std::string>("proc_label"), "text");
    run.Fill();
    energy = 7;
    run.Fill();
    EXPECT_EQ(run.GetSavedEntries(), 2);
    EXPECT_EQ(run.GetEntriesSaved(), 2);
    const std::string fileName = run.GetOutputFileName();
    run.CloseFiles();

    TFile file(fileName.c_str(), "READ");
    auto* tree = file.Get<TTree>("AnalysisTree");
    ASSERT_NE(tree, nullptr);
    EXPECT_EQ(tree->GetEntries(), 2);
    EXPECT_NE(tree->GetBranch("proc_label"), nullptr);
}

TEST(Run, InputObservablesCopied) {
    const fs::path dir = TestUtils::WorkDir();
    TestUtils::RunFile description;
    description.runNumber = 31;
    const std::string input = TestUtils::WriteRunFile(dir, description);

    // The observables of the input file, read by no process, are copied to the output analysis tree
    YAML::Node node = YAML::Load("class: TRestRun\ninheritInputRun: true\n");
    node["inputFileName"] = input;
    node["outputFileName"] = (dir / "R[runNumber]_Copy.root").string();
    TRestRun run("run", node);
    run.OpenOutputFile();
    // An observable of the input bound with another type: an error, not wrong values (CORE-12)
    int wrongType = 0;
    EXPECT_THROW(run.SetObservable("ana_energy", wrongType), std::runtime_error);
    std::vector<double> energies;
    for (long long entry = 0; run.GetEntry(entry); entry++) {
        energies.push_back(run.GetObservable<double>("ana_energy"));
        run.Fill();
    }
    ASSERT_EQ(energies.size(), 5u);
    const std::string output = run.GetOutputFileName();
    run.CloseFiles();

    TFile file(output.c_str(), "READ");
    auto* tree = file.Get<TTree>("AnalysisTree");
    ASSERT_NE(tree, nullptr);
    ASSERT_EQ(tree->GetEntries(), 5);
    double energy = 0;
    tree->SetBranchAddress("ana_energy", &energy);
    for (long long entry = 0; entry < 5; entry++) {
        tree->GetEntry(entry);
        EXPECT_DOUBLE_EQ(energy, energies[entry]);
        EXPECT_NE(energy, 0.);
    }
}

TEST(Run, InputRunInherited) {
    const fs::path dir = TestUtils::WorkDir();
    TestUtils::RunFile description;
    description.runNumber = 21;
    description.runTag = "Background";
    const std::string input = TestUtils::WriteRunFile(dir, description);

    // inheritInputRun: the parameters not given from the run of the input file
    YAML::Node inherit = YAML::Load("class: TRestRun\ninheritInputRun: true\nrunTag: Processed\n");
    inherit["inputFileName"] = input;
    TRestRun inherited("run", inherit);
    EXPECT_TRUE(inherited.IsOpen());
    EXPECT_EQ(inherited.GetRunNumber(), 21);
    EXPECT_EQ(inherited.GetRunTag(), "Processed");
    EXPECT_EQ(inherited.GetEntries(), 5);
    EXPECT_EQ(inherited.GetRunInformation().at("meshVoltage"), "300 V");
    EXPECT_DOUBLE_EQ(inherited.GetStartTime(), description.startTime);  // always from the input run

    // Without it the number is not taken, the times and runInfo are
    YAML::Node plain = YAML::Load("class: TRestRun\n");
    plain["inputFileName"] = input;
    TRestRun notInherited("run", plain);
    EXPECT_EQ(notInherited.GetRunNumber(), -1);
    EXPECT_EQ(notInherited.GetRunInformation().at("meshVoltage"), "300 V");
    EXPECT_DOUBLE_EQ(notInherited.GetEndTime(), description.startTime + 1800);

    // The output cannot be the input
    YAML::Node same = YAML::Load("class: TRestRun\n");
    same["inputFileName"] = input;
    same["outputFileName"] = input;
    EXPECT_THROW(TRestRun("run", same), std::runtime_error);
}

TEST(Run, HistoryOfReplacedConfigurations) {
    const fs::path dir = TestUtils::WorkDir();
    const auto cutNode = [](const std::string& condition) {
        return YAML::Load("class: TRestCut\nconditions: {e: \"" + condition + "\"}\n");
    };
    // Step 1: a run file with the cuts fiducial, kept (the same in every step) and other (only here)
    TRestCut fiducial1("fiducial", cutNode("ana_energy > 25"));
    TRestCut kept1("kept", cutNode("ana_energy > 0"));
    TRestCut other("other", cutNode("ana_energy < 100"));
    TestUtils::RunFile description;
    description.runNumber = 12;
    const std::string step1 = TestUtils::WriteRunFile(dir, description, {&fiducial1, &kept1, &other});

    // A later processing of a file, as TRestManager::SaveMetadata: its metadata replace those with their
    // names
    const auto process = [&dir](const std::string& input, const std::string& output,
                                const std::vector<TRestMetadata*>& metadata) {
        YAML::Node node = YAML::Load("class: TRestRun\n");
        node["inputFileName"] = input;
        node["outputFileName"] = (dir / output).string();
        TRestRun run("run", node);
        run.OpenOutputFile();
        for (long long entry = 0; run.GetEntry(entry); entry++) run.Fill();
        std::vector<TRestMetadata*> current = metadata;
        current.push_back(&run);
        run.AddHistoricMetadata(current);
        for (auto* meta : current) run.AddMetadata(meta);
        const std::string fileName = run.GetOutputFileName();
        run.CloseFiles();
        return fileName;
    };
    const auto condition = [](const YAML::Node& cut) { return cut["conditions"]["e"].as<std::string>(); };

    // Step 2: fiducial changed; the one of step 1 and the run of step 1 go to history/1
    TRestCut fiducial2("fiducial", cutNode("ana_energy > 35"));
    TRestCut kept2("kept", cutNode("ana_energy > 0"));
    const std::string step2 = process(step1, "Step2.root", {&fiducial2, &kept2});
    {
        std::unique_ptr<TFile> file(TFile::Open(step2.c_str(), "READ"));
        ASSERT_TRUE(file && !file->IsZombie());
        // The store: the current configurations and the metadata of the input not replaced
        const YAML::Node store = TRestYAMLUtils::ReadMetadataStore(file.get());
        EXPECT_EQ(store.size(), 4u);
        EXPECT_EQ(condition(store["fiducial"]), "ana_energy > 35");
        EXPECT_EQ(condition(store["kept"]), "ana_energy > 0");
        EXPECT_EQ(condition(store["other"]), "ana_energy < 100");
        EXPECT_EQ(store["run"]["outputFileName"].as<std::string>(), step2);
        const YAML::Node history = TRestYAMLUtils::ReadMetadataHistory(file.get());
        ASSERT_EQ(history.size(), 1u);
        EXPECT_EQ(history[0].size(), 2u);  // kept is the same, other not replaced
        EXPECT_EQ(condition(history[0]["fiducial"]), "ana_energy > 25");
        EXPECT_EQ(history[0]["run"]["runNumber"].as<int>(), 12);
    }
    // The history is not seen by the readers of the store
    EXPECT_TRUE(TRestTools::isValidTRestRun(step2));
    {
        TRestRun run(step2);
        EXPECT_EQ(run.GetMetadataOfType<TRestCut>().size(), 3u);
        EXPECT_EQ(condition(run.GetMetadata("fiducial")), "ana_energy > 35");
    }

    // Step 3: fiducial changed again; history/1 copied, history/2 with the configurations of step 2
    TRestCut fiducial3("fiducial", cutNode("ana_energy > 45"));
    const std::string step3 = process(step2, "Step3.root", {&fiducial3});
    std::unique_ptr<TFile> file(TFile::Open(step3.c_str(), "READ"));
    ASSERT_TRUE(file && !file->IsZombie());
    EXPECT_EQ(condition(TRestYAMLUtils::ReadMetadataStore(file.get())["fiducial"]), "ana_energy > 45");
    const YAML::Node history = TRestYAMLUtils::ReadMetadataHistory(file.get());
    ASSERT_EQ(history.size(), 2u);
    EXPECT_EQ(condition(history[0]["fiducial"]), "ana_energy > 25");
    EXPECT_EQ(history[0]["run"]["runNumber"].as<int>(), 12);
    EXPECT_EQ(history[1].size(), 2u);
    EXPECT_EQ(condition(history[1]["fiducial"]), "ana_energy > 35");
    EXPECT_EQ(history[1]["run"]["outputFileName"].as<std::string>(), step2);
    // Without history: an empty sequence
    std::unique_ptr<TFile> first(TFile::Open(step1.c_str(), "READ"));
    EXPECT_EQ(TRestYAMLUtils::ReadMetadataHistory(first.get()).size(), 0u);
}

TEST(Run, FailedRunOutputRemoved) {
    const fs::path dir = TestUtils::WorkDir();
    TestUtils::RunFile description;
    description.runNumber = 41;
    const std::string input = TestUtils::WriteRunFile(dir, description);

    // A pipeline that fails once its output is open (the input event is not in the file): the output, with
    // partial trees and no metadata, is removed
    YAML::Node node = YAML::Load(
        "run:\n  class: TRestRun\n"
        "pipeline:\n  class: TRestEventProcessManager\n"
        "  select:\n    class: TRestSelectionProcess\n    event: TRestHitsEvent\n");
    node["run"]["inputFileName"] = input;
    const std::string output = (dir / "R41_Failed.root").string();
    node["run"]["outputFileName"] = output;
    fs::remove(output);
    TRestManager manager("manager", node);
    std::string message;
    try {
        manager.Run();
    } catch (const std::runtime_error& error) {
        message = error.what();
    }
    EXPECT_NE(message.find("neither in the input file"), std::string::npos) << message;
    EXPECT_FALSE(fs::exists(output));
}
