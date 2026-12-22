/// Unit tests of the event pipeline (TRestEventProcessManager run by TRestManager, as restManager does): the
/// routing of the events between the stages (each process reads the output of the last previous stage of
/// its input event, otherwise the event of the input file), the event trees stored (outputEventStorage,
/// inputEventStorage), the events rejected by a process and by a cut (TRestSelectionProcess), a generator
/// read until the end of its input (readUntilEnd), the history of a file processed twice with the same
/// section names (SaveMetadata) and the search of an entry by its IDs and subevent tag (GetEntryWithID).
/// A small event (TestEvent, an integer value) and two processes (a generator and a process adding a
/// number) are defined and registered here as any REST class.

#include <TFile.h>
#include <TRestEvent.h>
#include <TRestEventProcess.h>
#include <TRestEventProcessManager.h>
#include <TRestManager.h>
#include <TRestRun.h>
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

namespace {

/// An event with an integer value (branch `value`)
class TestEvent : public TRestEvent {
   public:
    int fValue = 0;

    std::string GetClassName() const override { return "TestEvent"; }
    void Initialize() override {
        TRestEvent::Initialize();
        fValue = 0;
    }
    TPad* DrawEvent(const std::string& /*option*/) const override { return nullptr; }
    void CreateBranches(TTree* tree) override {
        TRestEvent::CreateBranches(tree);
        tree->Branch("value", &fValue, "value/I");
    }
    void SetBranchAddresses(TTree* tree) override {
        TRestEvent::SetBranchAddresses(tree);
        BindBranch(tree, "value", &fValue);
    }
    void CopyFrom(const TRestEvent* other) override {
        TRestEvent::CopyFrom(other);
        if (const auto* event = dynamic_cast<const TestEvent*>(other)) fValue = event->fValue;
    }
};

/// Another event type with the same content, the output of a process changing the event type
class TestOtherEvent : public TestEvent {
   public:
    std::string GetClassName() const override { return "TestOtherEvent"; }
};

/// A generator (input "None") of `events` TestEvent whose number is not known in advance, as a DAQ file:
/// the entry k has the value k, the event ID k / 2 and two subevents per ID (subEventID k % 2, tags
/// "first" and "second")
class TestGeneratorProcess : public TRestEventProcess {
   public:
    int fEvents = 1;
    int fGenerated = 0;

    TestGeneratorProcess(const std::string& instanceName, const YAML::Node& node)
        : TRestEventProcess(instanceName, node) {
        LoadConfig();
    }
    std::string GetClassName() const override { return "TestGeneratorProcess"; }
    std::string GetInputEvent() const override { return "None"; }
    std::string GetOutputEvent() const override { return "TestEvent"; }
    void LoadConfig() override {
        TRestEventProcess::LoadConfig();
        UpdateParamsFromYAML<TestGeneratorProcess>(fNode);
        UpdateYAMLFromParams<TestGeneratorProcess>(fNode);
    }
    void InitProcess() override { fGenerated = 0; }
    long long GetInputEventCount() const override { return -1; }
    double GetInputFraction() const override {
        return fEvents > 0 ? static_cast<double>(fGenerated) / fEvents : 1;
    }
    bool InputFinished() const override { return fGenerated >= fEvents; }
    bool ProcessEvent(const TRestEvent& /*input*/, TRestEvent& output) override {
        if (fGenerated >= fEvents) return false;
        auto& event = dynamic_cast<TestEvent&>(output);
        event.Initialize();
        event.SetID(fGenerated / 2);
        event.SetSubID(fGenerated % 2);
        event.SetSubEventTag(fGenerated % 2 == 0 ? "first" : "second");
        event.SetTime(1700000000L + fGenerated, 0);
        event.fValue = fGenerated;
        fGenerated++;
        return true;
    }
};

/// Adds `add` to the value of the event (observable `value`, the value written); rejects the events whose
/// input value is `reject`. `outputEvent` TestOtherEvent changes the event type.
class TestAddProcess : public TRestEventProcess {
   public:
    int fAdd = 0;
    int fReject = -1;
    std::string fInputEvent = "TestEvent";
    std::string fOutputEvent = "TestEvent";
    int fObservedValue = 0;

    TestAddProcess(const std::string& instanceName, const YAML::Node& node)
        : TRestEventProcess(instanceName, node) {
        LoadConfig();
    }
    std::string GetClassName() const override { return "TestAddProcess"; }
    std::string GetInputEvent() const override { return fInputEvent; }
    std::string GetOutputEvent() const override { return fOutputEvent; }
    void LoadConfig() override {
        TRestEventProcess::LoadConfig();
        UpdateParamsFromYAML<TestAddProcess>(fNode);
        UpdateYAMLFromParams<TestAddProcess>(fNode);
    }
    void InitProcess() override { RegisterObservable("value", fObservedValue); }
    bool ProcessEvent(const TRestEvent& input, TRestEvent& output) override {
        const auto& in = dynamic_cast<const TestEvent&>(input);
        if (in.fValue == fReject) return false;
        auto& out = dynamic_cast<TestEvent&>(output);
        out.CopyFrom(&in);
        out.fValue += fAdd;
        fObservedValue = out.fValue;
        return true;
    }
};

const bool kPipelineClassesRegistered = [] {
    EventRegistry::Instance().Register("TestEvent", [] { return std::make_unique<TestEvent>(); });
    EventRegistry::Instance().Register("TestOtherEvent", [] { return std::make_unique<TestOtherEvent>(); });
    auto& fields = TRestMetadataFieldRegistry::Instance();
    fields.RegisterField<TestGeneratorProcess>("events", &TestGeneratorProcess::fEvents);
    fields.RegisterField<TestAddProcess>("add", &TestAddProcess::fAdd);
    fields.RegisterField<TestAddProcess>("reject", &TestAddProcess::fReject);
    fields.RegisterField<TestAddProcess>("inputEvent", &TestAddProcess::fInputEvent);
    fields.RegisterField<TestAddProcess>("outputEvent", &TestAddProcess::fOutputEvent);
    auto& classes = MetadataClassRegistry::Instance();
    classes.Register("TestGeneratorProcess", [](const std::string& instanceName, const YAML::Node& params) {
        return std::make_unique<TestGeneratorProcess>(instanceName, params);
    });
    classes.Register("TestAddProcess", [](const std::string& instanceName, const YAML::Node& params) {
        return std::make_unique<TestAddProcess>(instanceName, params);
    });
    return true;
}();

/// The values of an integer branch of a tree of a file, in entry order; empty if the file has no such tree
std::vector<int> TreeValues(const std::string& fileName, const std::string& treeName,
                            const std::string& branch = "value") {
    std::vector<int> values;
    std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "READ"));
    if (!file || file->IsZombie()) return values;
    auto* tree = file->Get<TTree>(treeName.c_str());
    if (!tree) return values;
    int value = 0;
    tree->SetBranchAddress(branch.c_str(), &value);
    for (long long entry = 0; entry < tree->GetEntries(); entry++) {
        tree->GetEntry(entry);
        values.push_back(value);
    }
    return values;
}

/// Whether a file has an object with that name
bool HasObject(const std::string& fileName, const std::string& name) {
    std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "READ"));
    return file && !file->IsZombie() && file->Get(name.c_str()) != nullptr;
}

/// Writes R<runNumber>_<runTag>.root in `dir` with the generator of `events` events, without input file,
/// as restManager (the event loop of the pipeline, then SaveMetadata). Returns the file name.
std::string Generate(const fs::path& dir, int events, int eventsToProcess = 0,
                     const std::string& runTag = "Gen") {
    YAML::Node node = YAML::Load(
        "run: {class: TRestRun, runNumber: 5}\n"
        "pipeline:\n"
        "  class: TRestEventProcessManager\n"
        "  generate: {class: TestGeneratorProcess}\n");
    node["run"]["runTag"] = runTag;
    node["run"]["outputFileName"] = (dir / "R[runNumber]_[runTag].root").string();
    node["pipeline"]["eventsToProcess"] = eventsToProcess;
    node["pipeline"]["generate"]["events"] = events;
    TRestManager manager("manager", node);
    // TRestManager::Run needs an input file: the pipeline is run directly
    auto* pipeline = manager.GetMetadataOfType<TRestEventProcessManager>().front();
    pipeline->SetManager(&manager);
    pipeline->Run();
    manager.SaveMetadata();
    return manager.GetMetadataOfType<TRestRun>().front()->GetOutputFileName();
}

/// Processes `input` into dir/output with the sections of `config` (a section `pipeline` and other
/// metadata, e.g. cuts) and a TRestRun, as restManager does (Run, SaveMetadata). Returns the output file.
std::string Process(const fs::path& dir, const std::string& input, const std::string& output,
                    const std::string& config) {
    YAML::Node node = YAML::Load(config);
    node["run"]["class"] = "TRestRun";
    node["run"]["inputFileName"] = input;
    node["run"]["outputFileName"] = (dir / output).string();
    TRestManager manager("manager", node);
    manager.Run();
    manager.SaveMetadata();
    return manager.GetMetadataOfType<TRestRun>().front()->GetOutputFileName();
}

/// The message of the exception thrown by f, empty if none
template <typename Function>
std::string ErrorOf(Function f) {
    try {
        f();
    } catch (const std::exception& error) {
        return error.what();
    }
    return "";
}

/// Three processes: two on TestEvent and one changing it to TestOtherEvent
const char* kChain =
    "pipeline:\n"
    "  class: TRestEventProcessManager\n"
    "  add1: {class: TestAddProcess, add: 1, observables: [value]}\n"
    "  add10: {class: TestAddProcess, add: 10, observables: [value]}\n"
    "  convert: {class: TestAddProcess, add: 100, outputEvent: TestOtherEvent}\n";

}  // namespace

TEST(Pipeline, GeneratorReadUntilTheEnd) {
    ASSERT_TRUE(kPipelineClassesRegistered);
    const fs::path dir = TestUtils::WorkDir();
    // The loop goes on until the generator has no more events (its number is not known)
    const std::string fileName = Generate(dir, 6);
    EXPECT_EQ(fs::path(fileName), dir / "R00005_Gen.root");
    EXPECT_EQ(TreeValues(fileName, "TestEvent"), (std::vector<int>{0, 1, 2, 3, 4, 5}));
    EXPECT_EQ(TreeValues(fileName, "AnalysisTree", "eventID"), (std::vector<int>{0, 0, 1, 1, 2, 2}));

    TRestRun run(fileName);
    EXPECT_EQ(run.GetEntries(), 6);
    // The last saved event type is the event of the run
    ASSERT_NE(run.GetEvent(), nullptr);
    EXPECT_EQ(run.GetEvent()->GetClassName(), "TestEvent");
    const auto& event = run.GetEvent<TestEvent>("TestEvent");
    // The events created by a generator take the run number of this run
    ASSERT_TRUE(run.GetEntry(0));
    EXPECT_EQ(event.GetRunOrigin(), 5);

    // The first entry of an event ID, of a subevent ID, of a subevent tag
    EXPECT_EQ(run.GetEntryWithID(1), 2);
    EXPECT_EQ(event.fValue, 2);  // the entry is loaded
    EXPECT_EQ(run.GetEntryWithID(1, 1), 3);
    EXPECT_EQ(run.GetEntryWithID(2, -1, "second"), 5);
    EXPECT_EQ(event.GetSubEventTag(), "second");
    EXPECT_EQ(run.GetEntryWithID(2, -1, "first"), 4);
    EXPECT_EQ(run.GetEntryWithID(2, 0, "second"), -1);
    EXPECT_EQ(run.GetEntryWithID(1, -1, "third"), -1);
    EXPECT_EQ(run.GetEntryWithID(7), -1);

    // eventsToProcess stops it before its end
    EXPECT_EQ(TreeValues(Generate(dir, 6, 2, "Two"), "TestEvent"), (std::vector<int>{0, 1}));

    // Read sequentially from its start: it cannot start at another entry (a thread of restManager)
    YAML::Node node = YAML::Load(
        "run: {class: TRestRun}\n"
        "pipeline:\n"
        "  class: TRestEventProcessManager\n"
        "  generate: {class: TestGeneratorProcess, events: 4}\n");
    node["run"]["outputFileName"] = (dir / "Range.root").string();
    TRestManager manager("manager", node);
    auto* pipeline = manager.GetMetadataOfType<TRestEventProcessManager>().front();
    EXPECT_TRUE(pipeline->HasGenerator());
    pipeline->SetManager(&manager);
    pipeline->SetEntryRange(2, -1);
    const std::string message = ErrorOf([&] { pipeline->Run(); });
    EXPECT_NE(message.find("cannot start at entry 2"), std::string::npos) << message;
}

TEST(Pipeline, StagesReadThePreviousOutput) {
    const fs::path dir = TestUtils::WorkDir();
    const std::string input = Generate(dir, 4);
    const std::string output = Process(dir, input, "Chain.root", kChain);

    // add10 reads the output of add1, not the event of the file; convert reads the one of add10
    EXPECT_EQ(TreeValues(output, "AnalysisTree", "add1_value"), (std::vector<int>{1, 2, 3, 4}));
    EXPECT_EQ(TreeValues(output, "AnalysisTree", "add10_value"), (std::vector<int>{11, 12, 13, 14}));
    // Every event type of the chain stored, its last stage
    EXPECT_EQ(TreeValues(output, "TestEvent"), (std::vector<int>{11, 12, 13, 14}));
    EXPECT_EQ(TreeValues(output, "TestOtherEvent"), (std::vector<int>{111, 112, 113, 114}));
    // The event info of the input kept
    EXPECT_EQ(TreeValues(output, "AnalysisTree", "subEventID"), (std::vector<int>{0, 1, 0, 1}));

    TRestRun run(output);
    ASSERT_NE(run.GetEvent(), nullptr);
    EXPECT_EQ(run.GetEvent()->GetClassName(), "TestOtherEvent");  // the output of the last process

    // A process without input event (any event type) cannot be the first one
    const std::string message = ErrorOf([] {
        TRestManager("manager", YAML::Load("pipeline:\n  class: TRestEventProcessManager\n"
                                           "  select: {class: TRestSelectionProcess}\n"));
    });
    EXPECT_NE(message.find("it is the first process"), std::string::npos) << message;
}

TEST(Pipeline, EventStorage) {
    const fs::path dir = TestUtils::WorkDir();
    const std::string input = Generate(dir, 4);
    const auto config = [](const std::string& options) {
        YAML::Node node = YAML::Load(kChain);
        for (const auto& option : YAML::Load(options))
            node["pipeline"][option.first.as<std::string>()] = option.second;
        return YAML::Dump(node);
    };

    // outputEventStorage false: only the output event of the last process
    const std::string last = Process(dir, input, "Last.root", config("{outputEventStorage: false}"));
    EXPECT_FALSE(HasObject(last, "TestEvent"));
    EXPECT_EQ(TreeValues(last, "TestOtherEvent"), (std::vector<int>{111, 112, 113, 114}));

    // inputEventStorage: the event of the input file stored as read
    const std::string withInput =
        Process(dir, input, "WithInput.root", config("{outputEventStorage: false, inputEventStorage: true}"));
    EXPECT_EQ(TreeValues(withInput, "TestEvent"), (std::vector<int>{0, 1, 2, 3}));
    EXPECT_EQ(TreeValues(withInput, "TestOtherEvent"), (std::vector<int>{111, 112, 113, 114}));

    // ... unless a stored process output has the same name: a single tree, the output of the processes
    const std::string both = Process(dir, input, "Both.root", config("{inputEventStorage: true}"));
    EXPECT_EQ(TreeValues(both, "TestEvent"), (std::vector<int>{11, 12, 13, 14}));
    EXPECT_EQ(TreeValues(both, "TestOtherEvent"), (std::vector<int>{111, 112, 113, 114}));
}

TEST(Pipeline, RejectedByAProcessAndByACut) {
    const fs::path dir = TestUtils::WorkDir();
    const std::string input = Generate(dir, 5);

    // add1 rejects the input value 3 (output 4); the selection keeps the values above 2. The selection,
    // without event, takes the one of the previous process and copies it unchanged
    const std::string output =
        Process(dir, input, "Selected.root",
                "high: {class: TRestCut, conditions: {v: \"add1_value > 2\"}}\n"
                "pipeline:\n"
                "  class: TRestEventProcessManager\n"
                "  add1: {class: TestAddProcess, add: 1, reject: 3, observables: [value]}\n"
                "  select: {class: TRestSelectionProcess, cuts: [high]}\n");
    EXPECT_EQ(TreeValues(output, "TestEvent"), (std::vector<int>{3, 5}));
    EXPECT_EQ(TreeValues(output, "AnalysisTree", "add1_value"), (std::vector<int>{3, 5}));
    EXPECT_EQ(TreeValues(output, "AnalysisTree", "eventID"), (std::vector<int>{1, 2}));

    // The cuts of any process, here on add1 itself
    const std::string cutOnProcess =
        Process(dir, input, "CutOnProcess.root",
                "low: {class: TRestCut, conditions: {v: \"add1_value < 3\"}}\n"
                "pipeline:\n"
                "  class: TRestEventProcessManager\n"
                "  add1: {class: TestAddProcess, add: 1, observables: [value], cuts: [low]}\n");
    EXPECT_EQ(TreeValues(cutOnProcess, "TestEvent"), (std::vector<int>{1, 2}));

    // A cut on an observable of a later process would read the previous event: an error, the output removed
    const std::string message = ErrorOf([&] {
        Process(dir, input, "Later.root",
                "high: {class: TRestCut, conditions: {v: \"add1_value > 2\"}}\n"
                "pipeline:\n"
                "  class: TRestEventProcessManager\n"
                "  select: {class: TRestSelectionProcess, event: TestEvent, cuts: [high]}\n"
                "  add1: {class: TestAddProcess, add: 1, observables: [value]}\n");
    });
    EXPECT_NE(message.find("an observable of a later process"), std::string::npos) << message;
    EXPECT_FALSE(fs::exists(dir / "Later.root"));
}

TEST(Pipeline, HistoryOfRepeatedSectionNames) {
    const fs::path dir = TestUtils::WorkDir();
    // Three processings with the same section names (run, pipeline): each one replaces the configurations
    // of the previous one, kept in the history
    const std::string step1 = Generate(dir, 3);
    const auto addPipeline = [](int add) {
        return "pipeline:\n  class: TRestEventProcessManager\n  add1: {class: TestAddProcess, add: " +
               std::to_string(add) + "}\n";
    };
    const std::string step2 = Process(dir, step1, "Step2.root", addPipeline(1));
    const std::string step3 = Process(dir, step2, "Step3.root", addPipeline(2));
    EXPECT_EQ(TreeValues(step3, "TestEvent"), (std::vector<int>{3, 4, 5}));

    std::unique_ptr<TFile> file(TFile::Open(step3.c_str(), "READ"));
    ASSERT_TRUE(file && !file->IsZombie());
    const YAML::Node store = TRestYAMLUtils::ReadMetadataStore(file.get());
    EXPECT_EQ(store["pipeline"]["add1"]["add"].as<int>(), 2);
    EXPECT_EQ(store["run"]["inputFileName"].as<std::string>(), step2);
    const YAML::Node history = TRestYAMLUtils::ReadMetadataHistory(file.get());
    ASSERT_EQ(history.size(), 2u);
    EXPECT_EQ(history[0]["pipeline"]["generate"]["events"].as<int>(), 3);
    EXPECT_EQ(history[0]["run"]["runNumber"].as<int>(), 5);
    EXPECT_EQ(history[1]["pipeline"]["add1"]["add"].as<int>(), 1);
    EXPECT_EQ(history[1]["run"]["inputFileName"].as<std::string>(), step1);
}
