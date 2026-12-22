/// Unit tests of libraries/raw (GoogleTest, BUILD_TESTING): TRestRawSignalEvent / TRestRawSignal /
/// TRestRawSignalData and the processing processes, with events built in memory and the processes configured
/// from YAML strings. The observables are read from an analysis tree in memory bound to a TRestRun without
/// files (TRestRun::fOutputAnalysisTree), as the process managers do. A pipeline (TRestEventProcessManager)
/// is run by a TRestManager on a small feminos-daq file written in the work directory; small .aqs files of
/// the Feminos cards (synthetic frames: several cards in a built event, the header of the next event at the
/// end of a frame, time bins of zero suppression, the 48-bit timestamp, files cut in an event or a frame)
/// are read by TRestRawMultiFEMINOSToSignalProcess, and FEMDAQ files with restarted and repeated event IDs by
/// TRestRawFemDAQToSignalProcess. TRestRawDAQMetadata (sizes and limits) and TRestRawDAQSignalEvent (FEM
/// entries copied, moved and stored in a tree) are also tested. The event is also drawn (DrawEvent) in a
/// canvas in batch mode.

#include <TCanvas.h>
#include <TFile.h>
#include <TGraph.h>
#include <TMultiGraph.h>
#include <TObjString.h>
#include <TPad.h>
#include <TROOT.h>
#include <TRandom.h>
#include <TRandom3.h>
#include <TRestEventProcessManager.h>
#include <TRestEventViewer.h>
#include <TRestManager.h>
#include <TRestPulseShapeAnalysis.h>
#include <TRestRawBaseLineCorrectionProcess.h>
#include <TRestRawCommonNoiseReductionProcess.h>
#include <TRestRawDAQMetadata.h>
#include <TRestRawDAQSignalEvent.h>
#include <TRestRawFemDAQToSignalProcess.h>
#include <TRestRawFeminosRootToSignalProcess.h>
#include <TRestRawMultiFEMINOSToSignalProcess.h>
#include <TRestRawSignalAddNoiseProcess.h>
#include <TRestRawSignalAnalysisProcess.h>
#include <TRestRawSignalChannelSelectionProcess.h>
#include <TRestRawSignalEvent.h>
#include <TRestRawSignalRecoverSaturationProcess.h>
#include <TRestRawSignalShapingProcess.h>
#include <TRestRawSignalTimeShiftProcess.h>
#include <TRestRawZeroSupressionToRawProcess.h>
#include <TRestRun.h>
#include <TTree.h>
#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace {

/// A process of class P configured from a YAML string
template <class P>
std::unique_ptr<P> MakeProcess(const std::string& name, const std::string& yaml) {
    return std::make_unique<P>(name, YAML::Load(yaml));
}

/// Analysis tree in memory bound to a TRestRun without files, so the processes register their observables
struct ObservableRun {
    std::unique_ptr<TTree> tree;
    TRestRun run;

    ObservableRun() : tree(std::make_unique<TTree>("AnalysisTree", "AnalysisTree")) {
        tree->SetDirectory(nullptr);
        run.SetOutputAnalysisTree(tree.get());
    }
    ~ObservableRun() { run.SetOutputAnalysisTree(nullptr); }

    /// Binds the process to the run and initializes it (registers its observables)
    void Init(TRestEventProcess& process) {
        process.SetRunInfo(&run);
        process.Initialize();
    }

    template <typename T>
    const T& Get(const std::string& name) const {
        return run.GetObservable<T>(name);
    }
};

std::vector<short> Flat(int n, short value) { return std::vector<short>(n, value); }

/// Baseline with a deterministic +-1 alternating noise (mean `base`, standard deviation 1 over an even
/// number of bins)
std::vector<short> Alternating(int n, short base) {
    std::vector<short> s(n);
    for (int b = 0; b < n; b++) s[b] = static_cast<short>(base + (b % 2 == 0 ? 1 : -1));
    return s;
}

/// Alternating baseline 250 with a triangular pulse of height 1000 at bin 200 (bins 181-219, no noise)
std::vector<short> TrianglePulse(int n = 512) {
    auto s = Alternating(n, 250);
    for (int b = 181; b <= 219; b++) s[b] = static_cast<short>(250 + 1000 - 50 * std::abs(b - 200));
    return s;
}

/// Common noise pattern of period 10 (sum 0 over a period, standard deviation ~3.7)
constexpr short kNoisePattern[10] = {0, 3, 5, 5, 3, 0, -3, -5, -5, -3};

std::vector<short> CommonNoiseSignal(int n, short base) {
    std::vector<short> s(n);
    for (int b = 0; b < n; b++) s[b] = static_cast<short>(base + kNoisePattern[b % 10]);
    return s;
}

double Mean(const std::vector<short>& v) { return std::accumulate(v.begin(), v.end(), 0.0) / v.size(); }

double StdDev(const std::vector<short>& v) {
    const double m = Mean(v);
    double s2 = 0;
    for (short x : v) s2 += (x - m) * (x - m);
    return std::sqrt(s2 / v.size());
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------
// TRestRawSignalEvent, TRestRawSignal, TRestRawSignalData
// ---------------------------------------------------------------------------------------------------------

TEST(RawSignalEvent, AddSignalsAndAccess) {
    TRestRawSignalEvent event;
    event.AddSignal(10, {1, 2, 3});
    event.AddSignal(20, {4, 5});
    event.AddSignal(30, {6, 7, 8, 9});

    ASSERT_EQ(event.GetNumberOfSignals(), 3);
    EXPECT_TRUE(event.SignalExists(20));
    EXPECT_FALSE(event.SignalExists(40));

    EXPECT_EQ(event.GetSignal(0).GetSignalID(), 10);
    EXPECT_EQ(event.GetSignal(1).GetNPoints(), 2);
    EXPECT_EQ(event.GetSignal(2).GetNPoints(), 4);
    EXPECT_EQ(event.GetSignal(2).GetPoint(3), 9);
    EXPECT_EQ(event.GetSignalByID(20).GetData(), (std::vector<short>{4, 5}));
    EXPECT_EQ(event.GetSignalByID(30).GetData(), (std::vector<short>{6, 7, 8, 9}));

    const TRestRawSignalEvent& constEvent = event;
    EXPECT_EQ(constEvent.GetSignal(0).GetData(), (std::vector<short>{1, 2, 3}));
    EXPECT_EQ(constEvent.GetSignalByID(10).GetPoint(1), 2);
}

TEST(RawSignalEvent, DuplicatedIDIsIgnored) {
    TRestRawSignalEvent event;
    event.AddSignal(5, {1, 2});
    event.AddSignal(5, {3, 4, 5});
    ASSERT_EQ(event.GetNumberOfSignals(), 1);
    EXPECT_EQ(event.GetSignalByID(5).GetData(), (std::vector<short>{1, 2}));
}

TEST(RawSignalEvent, InvalidAccessThrows) {
    TRestRawSignalEvent event;
    event.AddSignal(1, {0, 0});
    EXPECT_THROW(event.GetSignal(1), std::out_of_range);
    EXPECT_THROW(event.GetSignalByID(2), std::runtime_error);
}

TEST(RawSignalEvent, RemoveSignalCompactsStorage) {
    TRestRawSignalEvent event;
    event.AddSignal(1, {1, 1, 1});
    event.AddSignal(2, {2, 2});
    event.AddSignal(3, {3, 3, 3, 3});

    event.RemoveSignal(1);
    ASSERT_EQ(event.GetNumberOfSignals(), 2);
    EXPECT_FALSE(event.SignalExists(2));
    EXPECT_EQ(event.GetSignal(1).GetSignalID(), 3);
    EXPECT_EQ(event.GetSignal(1).GetData(), (std::vector<short>{3, 3, 3, 3}));

    event.RemoveSignal(5);  // beyond the last signal: nothing
    EXPECT_EQ(event.GetNumberOfSignals(), 2);

    event.RemoveSignalByID(1);
    ASSERT_EQ(event.GetNumberOfSignals(), 1);
    EXPECT_EQ(event.GetSignal(0).GetSignalID(), 3);
    EXPECT_EQ(event.GetSignal(0).GetData(), (std::vector<short>{3, 3, 3, 3}));

    event.RemoveSignalByID(99);  // not found: nothing
    EXPECT_EQ(event.GetNumberOfSignals(), 1);

    // Adding after removing appends at the end of the compacted storage
    event.AddSignal(4, {4, 5});
    EXPECT_EQ(event.GetSignalByID(4).GetData(), (std::vector<short>{4, 5}));
    EXPECT_EQ(event.GetSignalByID(3).GetNPoints(), 4);

    // Several signals removed in one pass (RAW-10), the others in their order
    event.AddSignal(5, {5});
    event.AddSignal(6, {6, 6, 6});
    EXPECT_EQ(event.RemoveSignalsIf([](int id) { return id == 3 || id == 5; }), 2);
    ASSERT_EQ(event.GetNumberOfSignals(), 2);
    EXPECT_EQ(event.GetSignal(0).GetSignalID(), 4);
    EXPECT_EQ(event.GetSignal(0).GetData(), (std::vector<short>{4, 5}));
    EXPECT_EQ(event.GetSignal(1).GetSignalID(), 6);
    EXPECT_EQ(event.GetSignal(1).GetData(), (std::vector<short>{6, 6, 6}));
    EXPECT_EQ(event.RemoveSignalsIf([](int) { return false; }), 0);
    EXPECT_EQ(event.RemoveSignalsIf([](int) { return true; }), 2);
    EXPECT_EQ(event.GetNumberOfSignals(), 0);
}

TEST(RawSignalEvent, IncreaseBin) {
    TRestRawSignalEvent event;
    event.AddSignal(1, {10, 20, 30});
    event.AddSignal(2, {SHRT_MAX - 5, SHRT_MIN + 5, 0});

    event.GetSignal(0).IncreaseBinBy(1, 5);
    EXPECT_EQ(event.GetSignal(0).GetData(), (std::vector<short>{10, 25, 30}));
    // The other signal is not modified
    EXPECT_EQ(event.GetSignal(1).GetPoint(2), 0);

    auto& sig = event.GetSignal(1);
    sig.IncreaseBinByClamped(0, 100);
    sig.IncreaseBinByClamped(1, -100);
    sig.IncreaseBinByClamped(2, -7);
    EXPECT_EQ(sig.GetPoint(0), SHRT_MAX);
    EXPECT_EQ(sig.GetPoint(1), SHRT_MIN);
    EXPECT_EQ(sig.GetPoint(2), -7);
}

TEST(RawSignalEvent, ADCSaturation) {
    TRestRawSignalEvent event;
    event.AddSignal(1, {0, 10, 4095, 4095, 4095, 20, 0});  // flat top of 3 bins
    event.AddSignal(2, {0, 10, 4095, 4095, 20, 0});        // flat top of 2 bins
    event.AddSignal(3, {0, 10, 500, 20, 0});               // single maximum
    event.AddSignal(4, {0, 10, 20, 100, 100});             // flat top cut by the end of the signal
    event.AddSignal(5, {});

    EXPECT_TRUE(event.GetSignal(0).IsADCSaturation());
    EXPECT_FALSE(event.GetSignal(1).IsADCSaturation());
    EXPECT_TRUE(event.GetSignal(1).IsADCSaturation(2));
    EXPECT_FALSE(event.GetSignal(2).IsADCSaturation());
    EXPECT_TRUE(event.GetSignal(2).IsADCSaturation(1));
    EXPECT_FALSE(event.GetSignal(3).IsADCSaturation());
    EXPECT_TRUE(event.GetSignal(3).IsADCSaturation(2));
    EXPECT_FALSE(event.GetSignal(4).IsADCSaturation());
    EXPECT_FALSE(event.GetSignal(0).IsADCSaturation(0));
}

TEST(RawSignalEvent, CopyMoveAndInitialize) {
    TRestRawSignalEvent source;
    source.SetID(42);
    source.SetSubEventTag("tag");
    source.AddSignal(1, {1, 2});
    source.AddSignal(2, {3});

    TRestRawSignalEvent copy;
    copy.AddSignal(9, {9, 9, 9});
    copy.CopyFrom(&source);
    EXPECT_EQ(copy.GetID(), 42);
    EXPECT_EQ(copy.GetSubEventTag(), "tag");
    ASSERT_EQ(copy.GetNumberOfSignals(), 2);
    EXPECT_FALSE(copy.SignalExists(9));
    EXPECT_EQ(copy.GetSignalByID(2).GetData(), (std::vector<short>{3}));
    // The copy is independent of the source
    copy.GetSignal(0).IncreaseBinBy(0, 10);
    EXPECT_EQ(source.GetSignal(0).GetPoint(0), 1);

    TRestRawSignalEvent moved;
    moved.MoveFrom(&source);
    EXPECT_EQ(moved.GetID(), 42);
    ASSERT_EQ(moved.GetNumberOfSignals(), 2);
    EXPECT_EQ(moved.GetSignalByID(1).GetData(), (std::vector<short>{1, 2}));
    EXPECT_EQ(source.GetNumberOfSignals(), 0);

    moved.Initialize();
    EXPECT_EQ(moved.GetNumberOfSignals(), 0);
    EXPECT_EQ(moved.GetID(), 0);
    EXPECT_EQ(moved.GetSubEventTag(), "");
}

TEST(RawSignalEvent, ViewOverSignalData) {
    TRestRawSignalData data;
    data.allSamples = {1, 2, 3, 4, 5};
    data.signalIDs = {7, 8};
    data.offsets = {0, 3};

    const TRestRawSignal first(&data, 0), second(&data, 1);
    EXPECT_EQ(first.GetSignalID(), 7);
    EXPECT_EQ(first.GetNPoints(), 3);
    EXPECT_EQ(second.GetNPoints(), 2);
    EXPECT_EQ(second.GetData(), (std::vector<short>{4, 5}));

    const TGraph graph = second.GetGraph();
    EXPECT_EQ(graph.GetN(), 2);

    data.clear();
    EXPECT_TRUE(data.allSamples.empty());
    EXPECT_TRUE(data.signalIDs.empty());
    EXPECT_TRUE(data.offsets.empty());
}

TEST(RawSignalEvent, RegisteredInEventRegistry) {
    ASSERT_TRUE(EventRegistry::Instance().Contains("TRestRawSignalEvent"));
    auto event = EventRegistry::Instance().Create("TRestRawSignalEvent", "myRaw");
    EXPECT_EQ(event->GetName(), "myRaw");
    EXPECT_NE(dynamic_cast<TRestRawSignalEvent*>(event.get()), nullptr);
}

namespace {

/// Canvas in batch mode (no display) where the events draw their pads
struct BatchCanvas {
    TCanvas* canvas = nullptr;
    BatchCanvas() {
        gROOT->SetBatch(true);
        canvas = new TCanvas("drawEventTest", "drawEventTest", 800, 600);
    }
    ~BatchCanvas() { delete canvas; }
};

/// Objects of class T drawn in a pad and in its sub-pads, in drawing order
template <class T>
std::vector<T*> Drawn(TVirtualPad* pad) {
    std::vector<T*> objects;
    for (auto* object : *pad->GetListOfPrimitives()) {
        if (auto* subPad = dynamic_cast<TVirtualPad*>(object)) {
            const auto inside = Drawn<T>(subPad);
            objects.insert(objects.end(), inside.begin(), inside.end());
        } else if (auto* typed = dynamic_cast<T*>(object)) {
            objects.push_back(typed);
        }
    }
    return objects;
}

/// Number of sub-pads of a pad (its divisions)
size_t NumberOfPads(TVirtualPad* pad) {
    size_t n = 0;
    for (auto* object : *pad->GetListOfPrimitives()) n += object->InheritsFrom(TVirtualPad::Class());
    return n;
}

}  // namespace

// Drawing in a canvas in batch mode: a TMultiGraph with the selected signals, the pad of the event reused
TEST(RawSignalEvent, DrawEvent) {
    BatchCanvas batch;
    TRestRawSignalEvent event;
    event.SetID(5);
    EXPECT_EQ(event.DrawEvent(), nullptr);  // no signals

    event.AddSignal(4320, {1, 2, 3});
    event.AddSignal(4330, {4, 5, 6});
    event.AddSignal(4400, {7, 8, 9, 10});
    TPad* pad = event.DrawEvent();
    ASSERT_NE(pad, nullptr);
    EXPECT_EQ(gPad, batch.canvas);  // the current pad is restored
    auto graphs = Drawn<TMultiGraph>(pad);
    ASSERT_EQ(graphs.size(), 1u);
    EXPECT_STREQ(graphs[0]->GetTitle(), "Event ID 5;Time Bin;ADC Channels");  // with the axis titles
    ASSERT_EQ(graphs[0]->GetListOfGraphs()->GetSize(), 3);
    const auto* first = static_cast<TGraph*>(graphs[0]->GetListOfGraphs()->At(0));
    EXPECT_EQ(first->GetN(), 3);
    EXPECT_DOUBLE_EQ(first->GetPointY(2), 3);
    EXPECT_EQ(first->GetLineColor(), 4320 % 72 + 1);  // colour by channel
    EXPECT_EQ(static_cast<TGraph*>(graphs[0]->GetListOfGraphs()->At(1))->GetLineColor(), 4330 % 72 + 1);

    // Selections: one ID, a range, ids[] with a range or two IDs (case insensitive)
    const std::vector<std::pair<std::string, int>> selections = {
        {"4400", 1}, {"4320-4391", 2}, {"ids[4320-4330]", 2}, {"IDS[4330,4400]", 2}, {"printids", 3}};
    for (const auto& [option, nSignals] : selections) {
        EXPECT_EQ(event.DrawEvent(option), pad) << option;  // the same pad, cleared
        graphs = Drawn<TMultiGraph>(pad);
        ASSERT_EQ(graphs.size(), 1u) << option;
        EXPECT_EQ(graphs[0]->GetListOfGraphs()->GetSize(), nSignals) << option;
    }

    // No signal in the range: an empty pad with a title
    EXPECT_EQ(event.DrawEvent("5000-6000"), pad);
    EXPECT_TRUE(Drawn<TMultiGraph>(pad).empty());
    EXPECT_STREQ(pad->GetTitle(), "No Signals Found");

    // A pad per block of 72 IDs (an ASIC of the Feminos cards: REST_Raw_PulsesViewer), in ascending order
    // in a grid of ceil(sqrt(n)) columns, the color by ID % group; with a selection; "group=0" is one pad
    event.AddSignal(80, {1, 2});
    event.AddSignal(300, {3, 4});
    EXPECT_EQ(event.DrawEvent("group=72"), pad);
    EXPECT_EQ(NumberOfPads(pad), 4u);  // blocks 1, 4, 60 and 61 in 2 x 2
    graphs = Drawn<TMultiGraph>(pad);
    ASSERT_EQ(graphs.size(), 4u);
    EXPECT_STREQ(graphs[0]->GetTitle(), "Event ID 5, IDs 72-143;Time Bin;ADC Channels");
    EXPECT_STREQ(graphs[2]->GetTitle(), "Event ID 5, IDs 4320-4391;Time Bin;ADC Channels");
    ASSERT_EQ(graphs[2]->GetListOfGraphs()->GetSize(), 2);
    EXPECT_EQ(static_cast<TGraph*>(graphs[2]->GetListOfGraphs()->At(1))->GetLineColor(), 4330 % 72 + 1);
    EXPECT_EQ(event.DrawEvent("GROUP=72 4320-4400"), pad);
    EXPECT_EQ(NumberOfPads(pad), 2u);
    EXPECT_EQ(Drawn<TMultiGraph>(pad).size(), 2u);
    EXPECT_EQ(event.DrawEvent("group=0"), pad);
    EXPECT_EQ(NumberOfPads(pad), 0u);
    graphs = Drawn<TMultiGraph>(pad);
    ASSERT_EQ(graphs.size(), 1u);
    EXPECT_EQ(graphs[0]->GetListOfGraphs()->GetSize(), 5);
}

// The generic event viewer (TRestBrowser) in a standalone canvas in batch mode: the pad of the event drawn in
// its canvas with the plot option, the canvas cleared without event
TEST(RawSignalEvent, EventViewer) {
    gROOT->SetBatch(true);
    auto event = std::make_unique<TRestRawSignalEvent>();
    event->SetID(8);
    event->AddSignal(4320, {1, 2, 3});
    event->AddSignal(4400, {4, 5, 6});

    TRestEventViewer viewer;
    viewer.Embed(nullptr);  // standalone canvas
    auto* canvas = viewer.GetCanvas();
    ASSERT_NE(canvas, nullptr);
    // Another viewer has its own canvas: the first one is not deleted (VIEW-1)
    {
        TRestEventViewer other;
        other.Embed(nullptr);
        ASSERT_NE(other.GetCanvas(), nullptr);
        EXPECT_STRNE(other.GetCanvas()->GetName(), canvas->GetName());
        EXPECT_NE(gROOT->GetListOfCanvases()->FindObject(canvas), nullptr);
        delete other.GetCanvas();  // not owned by the viewer
    }
    viewer.AddEvent(event.get());
    EXPECT_EQ(viewer.GetEvent(), event.get());

    viewer.Plot("4400");
    ASSERT_EQ(canvas->GetListOfPrimitives()->GetSize(), 1);
    auto* pad = static_cast<TPad*>(canvas->GetListOfPrimitives()->At(0));
    EXPECT_STREQ(pad->GetName(), "pad_event_8");
    auto graphs = Drawn<TMultiGraph>(pad);
    ASSERT_EQ(graphs.size(), 1u);
    EXPECT_EQ(graphs[0]->GetListOfGraphs()->GetSize(), 1);

    // Plotted again: the same pad, once in the canvas
    viewer.Plot("");
    ASSERT_EQ(canvas->GetListOfPrimitives()->GetSize(), 1);
    EXPECT_EQ(canvas->GetListOfPrimitives()->At(0), pad);
    EXPECT_EQ(Drawn<TMultiGraph>(pad)[0]->GetListOfGraphs()->GetSize(), 2);

    // The event is forgotten, not deleted; once deleted (with its pad, as the browser deletes the events of
    // its run) the canvas is cleared
    viewer.DeleteCurrentEvent();
    EXPECT_EQ(viewer.GetEvent(), nullptr);
    EXPECT_EQ(event->GetNumberOfSignals(), 2);
    event.reset();
    EXPECT_EQ(canvas->GetListOfPrimitives()->GetSize(), 0);
    viewer.Plot("");
    EXPECT_EQ(canvas->GetListOfPrimitives()->GetSize(), 0);
    delete canvas;  // not owned by the viewer
}

// ---------------------------------------------------------------------------------------------------------
// Processes: creation from the registry
// ---------------------------------------------------------------------------------------------------------

TEST(RawProcesses, CreatedFromRegistry) {
    auto metadata = MetadataClassRegistry::Instance().Create(
        "sel", YAML::Load("class: TRestRawSignalChannelSelectionProcess\nkeepChannelIds: [3]"));
    auto* process = dynamic_cast<TRestRawSignalChannelSelectionProcess*>(metadata.get());
    ASSERT_NE(process, nullptr);
    EXPECT_EQ(process->GetName(), "sel");
    EXPECT_EQ(process->fKeepChannelIds, (std::vector<int>{3}));
    EXPECT_EQ(process->GetInputEvent(), "TRestRawSignalEvent");
    EXPECT_EQ(process->GetOutputEvent(), "TRestRawSignalEvent");
}

TEST(RawProcesses, UnknownKeyThrows) {
    EXPECT_ANY_THROW(MetadataClassRegistry::Instance().Create(
        "bl", YAML::Load("class: TRestRawBaseLineCorrectionProcess\nsmoothingWindw: 5")));
}

// The pulse parameters (TRestPulseShapeAnalysis::PulseParameters) share their keys, each process its
// defaults; the saturation recovery searches the whole signal (no integralRange)
TEST(RawProcesses, PulseParameters) {
    const auto analysis = MakeProcess<TRestRawSignalAnalysisProcess>("rawAna", "baselineOption: Robust");
    EXPECT_EQ(analysis->fPulse.fIntegralRange, std::make_pair(10, 500));
    EXPECT_DOUBLE_EQ(analysis->fPulse.fPointsThreshold, 2);
    EXPECT_EQ(analysis->fPulse.fBaselineOption, "robust");

    const auto shift = MakeProcess<TRestRawSignalTimeShiftProcess>(
        "shift", "integralRange: [20, 400]\npointsThreshold: 4\nnPointsFlat: 10\n");
    EXPECT_EQ(shift->fPulse.fIntegralRange, std::make_pair(20, 400));
    EXPECT_DOUBLE_EQ(shift->fPulse.fPointsThreshold, 4);
    EXPECT_EQ(shift->fPulse.fNPointsFlat, 10);
    EXPECT_EQ(shift->GetYAMLNode()["pointsThreshold"].as<double>(), 4);
    EXPECT_EQ(MakeProcess<TRestRawSignalTimeShiftProcess>("shift", "")->fPulse.fIntegralRange,
              std::make_pair(100, 500));

    EXPECT_ANY_THROW(MetadataClassRegistry::Instance().Create(
        "recSat", YAML::Load("class: TRestRawSignalRecoverSaturationProcess\nintegralRange: [10, 500]")));
}

// ---------------------------------------------------------------------------------------------------------
// TRestRawSignalChannelSelectionProcess
// ---------------------------------------------------------------------------------------------------------

TEST(RawChannelSelection, KeepAndRemove) {
    auto process = MakeProcess<TRestRawSignalChannelSelectionProcess>(
        "sel", "keepChannelRange: [[10, 12]]\nkeepChannelIds: [20]\nremoveChannelIds: [11]");
    process->Initialize();

    TRestRawSignalEvent input, output;
    input.SetID(3);
    for (int id : {9, 10, 11, 12, 13, 20}) input.AddSignal(id, {static_cast<short>(id)});

    ASSERT_TRUE(process->ProcessEvent(input, output));
    ASSERT_EQ(output.GetNumberOfSignals(), 3);
    EXPECT_TRUE(output.SignalExists(10));
    EXPECT_TRUE(output.SignalExists(12));
    EXPECT_TRUE(output.SignalExists(20));
    EXPECT_EQ(output.GetSignalByID(12).GetPoint(0), 12);
    EXPECT_EQ(output.GetID(), 3);
    // The input is not modified
    EXPECT_EQ(input.GetNumberOfSignals(), 6);

    EXPECT_TRUE(process->IsRemoved(11));
    EXPECT_TRUE(process->IsRemoved(13));
    EXPECT_FALSE(process->IsRemoved(10));
}

TEST(RawChannelSelection, RemoveRangeAndDropEmptyEvent) {
    auto process = MakeProcess<TRestRawSignalChannelSelectionProcess>("sel", "removeChannelRange: [[0, 5]]");
    process->Initialize();

    TRestRawSignalEvent input, output;
    input.AddSignal(2, {1});
    input.AddSignal(6, {1});
    ASSERT_TRUE(process->ProcessEvent(input, output));
    ASSERT_EQ(output.GetNumberOfSignals(), 1);
    EXPECT_EQ(output.GetSignal(0).GetSignalID(), 6);

    TRestRawSignalEvent onlyRemoved, output2;
    onlyRemoved.AddSignal(0, {1});
    onlyRemoved.AddSignal(5, {1});
    EXPECT_FALSE(process->ProcessEvent(onlyRemoved, output2));
}

TEST(RawChannelSelection, InvertedRangeThrows) {
    // Ignoring it would leave no keep range, which keeps every channel
    EXPECT_THROW(MakeProcess<TRestRawSignalChannelSelectionProcess>("sel", "keepChannelRange: [[12, 10]]"),
                 std::runtime_error);
    EXPECT_THROW(
        MakeProcess<TRestRawSignalChannelSelectionProcess>("sel", "removeChannelRange: [[0, 5], [9, 8]]"),
        std::runtime_error);
}

// ---------------------------------------------------------------------------------------------------------
// TRestRawBaseLineCorrectionProcess
// ---------------------------------------------------------------------------------------------------------

TEST(RawBaseLineCorrection, RemovesFlatBaselineKeepingPulse) {
    auto process = MakeProcess<TRestRawBaseLineCorrectionProcess>("bl", "smoothingWindow: 75");
    process->Initialize();

    auto samples = Flat(512, 250);
    for (int b = 100; b < 110; b++) samples[b] = 350;
    TRestRawSignalEvent input, output;
    input.AddSignal(1, samples);

    ASSERT_TRUE(process->ProcessEvent(input, output));
    const auto corrected = output.GetSignal(0).GetData();
    ASSERT_EQ(corrected.size(), 512u);
    for (int b = 0; b < 512; b++) {
        const short expected = (b >= 100 && b < 110) ? 100 : 0;
        ASSERT_EQ(corrected[b], expected) << "bin " << b;
    }
}

TEST(RawBaseLineCorrection, InvalidWindowThrows) {
    EXPECT_THROW(MakeProcess<TRestRawBaseLineCorrectionProcess>("bl", "smoothingWindow: 0"),
                 std::runtime_error);
}

// ---------------------------------------------------------------------------------------------------------
// TRestRawCommonNoiseReductionProcess
// ---------------------------------------------------------------------------------------------------------

TEST(RawCommonNoiseReduction, RemovesCommonNoise) {
    // Without blocks: the whole event, minSignalsRequired 20
    auto process =
        MakeProcess<TRestRawCommonNoiseReductionProcess>("cnr", "class: TRestRawCommonNoiseReductionProcess");
    process->Initialize();

    TRestRawSignalEvent input, output;
    for (int id = 0; id < 24; id++) {
        auto samples = CommonNoiseSignal(512, 250);
        if (id == 5) {
            for (int b = 300; b < 310; b++) samples[b] += 200;  // real signal, not used in the estimate
        }
        input.AddSignal(id, samples);
    }

    ASSERT_TRUE(process->ProcessEvent(input, output));
    ASSERT_EQ(output.GetNumberOfSignals(), 24);
    for (int s = 0; s < 24; s++) {
        const auto data = output.GetSignal(s).GetData();
        const int id = output.GetSignal(s).GetSignalID();
        for (int b = 0; b < 512; b++) {
            const short expected = (id == 5 && b >= 300 && b < 310) ? 450 : 250;
            ASSERT_EQ(data[b], expected) << "signal " << id << " bin " << b;
        }
    }
}

TEST(RawCommonNoiseReduction, BlocksAndMinimumSignals) {
    // Only the block [0, 11] is corrected (12 signals >= 5)
    auto process = MakeProcess<TRestRawCommonNoiseReductionProcess>(
        "cnr", "channels:\n  - channelRange: [[0, 11]]\n    minSignalsRequired: 5\n    mode: 1\n");
    ASSERT_EQ(process->fBlocks.size(), 1u);
    EXPECT_EQ(process->fBlocks[0].fMode, 1);
    EXPECT_TRUE(process->fBlocks[0].ContainsID(11));
    EXPECT_FALSE(process->fBlocks[0].ContainsID(12));
    process->Initialize();

    TRestRawSignalEvent input, output;
    for (int id = 0; id < 24; id++) input.AddSignal(id, CommonNoiseSignal(256, 250));

    ASSERT_TRUE(process->ProcessEvent(input, output));
    for (int s = 0; s < 24; s++) {
        const int id = output.GetSignal(s).GetSignalID();
        const auto data = output.GetSignal(s).GetData();
        if (id <= 11) {
            EXPECT_EQ(*std::min_element(data.begin(), data.end()), 250) << "signal " << id;
            EXPECT_EQ(*std::max_element(data.begin(), data.end()), 250) << "signal " << id;
        } else {
            EXPECT_EQ(data, CommonNoiseSignal(256, 250)) << "signal " << id;
        }
    }

    // Fewer signals than the default minSignalsRequired (20): nothing is done
    auto defaultProcess = MakeProcess<TRestRawCommonNoiseReductionProcess>(
        "cnr2", "class: TRestRawCommonNoiseReductionProcess");
    defaultProcess->Initialize();
    TRestRawSignalEvent few, fewOutput;
    for (int id = 0; id < 10; id++) few.AddSignal(id, CommonNoiseSignal(256, 250));
    ASSERT_TRUE(defaultProcess->ProcessEvent(few, fewOutput));
    for (int s = 0; s < 10; s++) EXPECT_EQ(fewOutput.GetSignal(s).GetData(), CommonNoiseSignal(256, 250));

    // Invalid block parameters throw at configuration
    for (const std::string block : {"mode: 2", "centerWidth: -5", "centerWidth: 101", "minSignalsRequired: 0",
                                    "baselineRange: [-1, 100]", "baselineRange: [100, 100]"}) {
        EXPECT_THROW(MakeProcess<TRestRawCommonNoiseReductionProcess>(
                         "cnr3", "channels:\n  - channelRange: [[0, 11]]\n    " + block + "\n"),
                     std::runtime_error)
            << block;
    }
}

TEST(RawCommonNoiseReduction, SignalRange) {
    // A first bin far from the baseline in every signal (the FEMDAQ files of IAXO-D1 in the LSC): searched
    // in the whole signal, every signal has real signal and nothing is corrected; with signalRange [10, 500)
    // all are used, and the first bin, common to all, is corrected too
    TRestRawSignalEvent input;
    for (int id = 0; id < 24; id++) {
        auto samples = CommonNoiseSignal(512, 250);
        samples[0] = 1650;
        input.AddSignal(id, samples);
    }

    auto whole =
        MakeProcess<TRestRawCommonNoiseReductionProcess>("cnr", "class: TRestRawCommonNoiseReductionProcess");
    whole->Initialize();
    TRestRawSignalEvent wholeOutput;
    ASSERT_TRUE(whole->ProcessEvent(input, wholeOutput));
    for (int s = 0; s < 24; s++) EXPECT_EQ(wholeOutput.GetSignal(s).GetData(), input.GetSignal(s).GetData());

    auto range = MakeProcess<TRestRawCommonNoiseReductionProcess>(
        "cnr2", "channels:\n  - channelRange: [[0, 23]]\n    signalRange: [10, 500]\n");
    ASSERT_EQ(range->fBlocks.size(), 1u);
    EXPECT_EQ(range->fBlocks[0].fSignalRange, std::make_pair(10, 500));
    range->Initialize();
    TRestRawSignalEvent rangeOutput;
    ASSERT_TRUE(range->ProcessEvent(input, rangeOutput));
    for (int s = 0; s < 24; s++) {
        const auto data = rangeOutput.GetSignal(s).GetData();
        EXPECT_EQ(*std::min_element(data.begin(), data.end()), 250) << "signal " << s;
        EXPECT_EQ(*std::max_element(data.begin(), data.end()), 250) << "signal " << s;
    }
}

// ---------------------------------------------------------------------------------------------------------
// TRestRawSignalTimeShiftProcess
// ---------------------------------------------------------------------------------------------------------

TEST(RawSignalTimeShift, ShiftsTheBlocks) {
    // Delayed by one sample the channels 10 to 19, advanced by two the channel 30; 20 not in a block
    auto metadata =
        MetadataClassRegistry::Instance().Create("shift", YAML::Load("class: TRestRawSignalTimeShiftProcess\n"
                                                                     "channels:\n"
                                                                     "  - channelRange: [[10, 19]]\n"
                                                                     "    shift: 1\n"
                                                                     "  - channelRange: [[30, 30]]\n"
                                                                     "    shift: -2\n"));
    auto* process = dynamic_cast<TRestRawSignalTimeShiftProcess*>(metadata.get());
    ASSERT_NE(process, nullptr);
    ASSERT_EQ(process->fBlocks.size(), 2u);
    EXPECT_EQ(process->GetShift(10), 1);
    EXPECT_EQ(process->GetShift(19), 1);
    EXPECT_EQ(process->GetShift(20), 0);
    EXPECT_EQ(process->GetShift(30), -2);
    process->Initialize();

    const std::vector<short> samples = {100, 101, 300, 500, 200, 102};
    TRestRawSignalEvent input, output;
    for (const int id : {10, 20, 30}) input.AddSignal(id, samples);
    ASSERT_TRUE(process->ProcessEvent(input, output));
    ASSERT_EQ(output.GetNumberOfSignals(), 3);
    // The samples left empty take the value of the first (delay) or the last (advance) one
    EXPECT_EQ(output.GetSignal(0).GetData(), (std::vector<short>{100, 100, 101, 300, 500, 200}));
    EXPECT_EQ(output.GetSignal(1).GetData(), samples);
    EXPECT_EQ(output.GetSignal(2).GetData(), (std::vector<short>{300, 500, 200, 102, 102, 102}));
    // The input is not changed; a shift longer than the signal leaves the first value
    EXPECT_EQ(input.GetSignal(0).GetData(), samples);
    EXPECT_EQ(TRestRawSignalTimeShiftProcess::Shift(samples, 10), std::vector<short>(6, 100));
    // Extreme values do not overflow
    const std::vector<short> extreme = {SHRT_MIN, SHRT_MAX};
    EXPECT_EQ(TRestRawSignalTimeShiftProcess::Shift(extreme, 1), (std::vector<short>{SHRT_MIN, SHRT_MIN}));
    TRestRawSignalEvent extremeInput, extremeOutput;
    extremeInput.AddSignal(10, extreme);
    ASSERT_TRUE(process->ProcessEvent(extremeInput, extremeOutput));
    EXPECT_EQ(extremeOutput.GetSignal(0).GetData(), (std::vector<short>{SHRT_MIN, SHRT_MIN}));
}

TEST(RawSignalTimeShift, Errors) {
    // A channel in two blocks, an inverted range, a wrong baseline range, an unknown key
    EXPECT_THROW(
        MakeProcess<TRestRawSignalTimeShiftProcess>("shift",
                                                    "channels:\n  - channelRange: [[0, 10]]\n    shift: 1\n"
                                                    "  - channelRange: [[5, 20]]\n    shift: 2\n"),
        std::runtime_error);
    EXPECT_THROW(MakeProcess<TRestRawSignalTimeShiftProcess>(
                     "shift", "channels:\n  - channelRange: [[10, 0]]\n    shift: 1\n"),
                 std::runtime_error);
    EXPECT_THROW(MakeProcess<TRestRawSignalTimeShiftProcess>("shift", "baselineRange: [100, 20]\n"),
                 std::runtime_error);
    EXPECT_ANY_THROW(MetadataClassRegistry::Instance().Create(
        "shift", YAML::Load("class: TRestRawSignalTimeShiftProcess\nchannels:\n  - channelRange: [[0, 1]]\n"
                            "    shfit: 1\n")));
}

namespace {
/// Blocks of four chips: X strips 0-9 and 10-19 (group 0), Y strips 20-29 and 30-39 (group 1)
const char* kTimeShiftBlocks =
    "channels:\n"
    "  - {channelRange: [[0, 9]], group: 0}\n"
    "  - {channelRange: [[10, 19]], group: 0}\n"
    "  - {channelRange: [[20, 29]], group: 1}\n"
    "  - {channelRange: [[30, 39]], group: 1}\n";

/// Alternating baseline 250 (bins 0-99) with a symmetric pulse of height `height` peaking at `peak`
std::vector<short> PulseAt(int peak, short height) {
    auto s = Alternating(200, 250);
    for (int b = peak - 5; b <= peak + 5; b++) {
        s[b] = static_cast<short>(250 + height - height / 6 * std::abs(b - peak));
    }
    return s;
}
}  // namespace

TEST(RawSignalTimeShift, TimesOfTheBlocks) {
    auto process = MakeProcess<TRestRawSignalTimeShiftProcess>(
        "chipTimeShift",
        std::string(kTimeShiftBlocks) + "baselineRange: [0, 100]\nobservables: [BlockTimes]\n");
    ObservableRun obs;
    obs.Init(*process);

    // Block 0: pulses at 120 (amplitude 600) and 130 (amplitude 200): weighted 122.5; block 2: at 125;
    // block 1: only noise; block 3: a spike of one sample (not a pulse: fewer than pointsOverThreshold
    // points); a channel in no block (50) ignored
    TRestRawSignalEvent input, output;
    input.AddSignal(1, PulseAt(120, 600));
    input.AddSignal(2, PulseAt(130, 200));
    input.AddSignal(11, Alternating(200, 250));
    input.AddSignal(21, PulseAt(125, 600));
    auto spike = Alternating(200, 250);
    spike[190] = 850;
    input.AddSignal(31, spike);
    input.AddSignal(50, PulseAt(150, 600));
    const auto times = process->GetBlockTimes(input);
    ASSERT_EQ(times.size(), 4u);
    EXPECT_NEAR(times[0], 122.5, 1e-9);
    EXPECT_DOUBLE_EQ(times[1], -1);
    EXPECT_NEAR(times[2], 125, 1e-9);
    EXPECT_DOUBLE_EQ(times[3], -1);
    ASSERT_TRUE(process->ProcessEvent(input, output));
    EXPECT_EQ(obs.Get<std::vector<double>>("chipTimeShift_BlockTimes"), times);
    // No shifts configured: the signals are not changed
    EXPECT_EQ(output.GetSignalByID(21).GetData(), PulseAt(125, 600));
}

TEST(RawSignalTimeShift, FitOfTheOffsets) {
    // Events of an X chip and a Y chip at random, the chips 1 and 2 one sample early (resolution 0.3); in
    // one event of five the other Y chip has noise within 100 samples (the mean of a pair would be wrong by
    // ~0.7 samples, its median is not)
    TRandom3 random(11);
    const double offset[4] = {0, -1, -1, 0};
    std::vector<std::vector<double>> blockTimes;
    for (int e = 0; e < 4000; e++) {
        std::vector<double> times(4, -1);
        const double t0 = random.Uniform(100, 300);
        const int x = random.Uniform() < 0.5 ? 0 : 1;
        const int y = random.Uniform() < 0.5 ? 2 : 3;
        times[x] = t0 + offset[x] + random.Gaus(0, 0.3);
        times[y] = t0 + offset[y] + random.Gaus(0, 0.3);
        if (random.Uniform() < 0.2) times[5 - y] = t0 + random.Uniform(-100, 100);
        blockTimes.push_back(times);
    }
    auto process = MakeProcess<TRestRawSignalTimeShiftProcess>("shift", kTimeShiftBlocks);
    auto blocks = process->fBlocks;
    EXPECT_EQ(TRestRawSignalTimeShiftProcess::FitOffsets(blockTimes, blocks), 4000);
    const int shift[4] = {0, 1, 1, 0};
    for (int b = 0; b < 4; b++) {
        EXPECT_NEAR(blocks[b].fOffset, offset[b], 0.03) << "block " << b;
        EXPECT_EQ(blocks[b].fShift, shift[b]) << "block " << b;
        EXPECT_GT(blocks[b].fEntries, 1500) << "block " << b;
    }
    // Blocks of a single group: no pairs, no shifts
    for (auto& block : blocks) block.fGroup = 0;
    EXPECT_EQ(TRestRawSignalTimeShiftProcess::FitOffsets(blockTimes, blocks), 0);
    for (const auto& block : blocks) EXPECT_EQ(block.fShift, 0);
}

TEST(RawSignalTimeShift, ShiftsMeasuredOnACalibration) {
    // The output of a calibration: BlockTimes of the process chipTimeShift (events of the chips 0 and 2, 1
    // and 2, 0 and 3), the chip 1 one sample early; the events with energy < 0 (excluded by shiftsCut)
    // would give the chip 1 three samples late
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    const std::string path = std::string(TESTS_WORK_DIR) + "/timeshift_" + test->name() + ".root";
    const auto writeCalibration = [&path](int events) {
        TFile file(path.c_str(), "RECREATE");
        TTree tree("AnalysisTree", "AnalysisTree");
        std::vector<double> times;
        double energy = 0;
        tree.Branch("chipTimeShift_BlockTimes", &times);
        tree.Branch("energy", &energy);
        TRandom3 random(5);
        for (int e = 0; e < events; e++) {
            const double t0 = random.Uniform(100, 300);
            energy = e % 10 == 0 ? -1 : 1;
            const double late = energy < 0 ? 3 : -1;
            const double jitter = random.Gaus(0, 0.2);
            if (e % 3 == 0) times = {t0, -1, t0 + jitter, -1};
            if (e % 3 == 1) times = {-1, t0 + late + jitter, t0, -1};
            if (e % 3 == 2) times = {t0, -1, -1, t0 + jitter};
            tree.Fill();
        }
        tree.Write();
    };
    writeCalibration(1000);

    auto process = MakeProcess<TRestRawSignalTimeShiftProcess>(
        "chipTimeShift",
        std::string(kTimeShiftBlocks) + "shiftsFile: \"" + path + "\"\nshiftsCut: \"energy > 0\"\n");
    process->Initialize();
    EXPECT_NEAR(process->fBlocks[1].fOffset, -1, 0.05);
    EXPECT_EQ(process->GetShift(15), 1);
    EXPECT_EQ(process->GetShift(5), 0);
    EXPECT_EQ(process->GetShift(25), 0);
    EXPECT_EQ(process->GetShift(35), 0);
    EXPECT_EQ(process->fBlocks[1].fEntries, 300);  // e % 3 == 1 (333) without e % 10 == 0 (33)
    // Applied to all the events: the signals of the chip 1 delayed by one sample
    TRestRawSignalEvent input, output;
    input.AddSignal(15, {1, 2, 3});
    input.AddSignal(5, {1, 2, 3});
    ASSERT_TRUE(process->ProcessEvent(input, output));
    EXPECT_EQ(output.GetSignalByID(15).GetData(), (std::vector<short>{1, 1, 2}));
    EXPECT_EQ(output.GetSignalByID(5).GetData(), (std::vector<short>{1, 2, 3}));
    // The shifts used, in the stored configuration
    EXPECT_EQ(process->GetYAMLNode()["channels"][1]["shift"].as<int>(), 1);

    // Another instance with the same input (another thread of the run) takes that measurement; the file
    // written again (500 events) is measured again
    const std::string config =
        std::string(kTimeShiftBlocks) + "shiftsFile: \"" + path + "\"\nshiftsCut: \"energy > 0\"\n";
    auto again = MakeProcess<TRestRawSignalTimeShiftProcess>("chipTimeShift", config);
    again->Initialize();
    for (size_t b = 0; b < 4; b++) {
        EXPECT_DOUBLE_EQ(again->fBlocks[b].fOffset, process->fBlocks[b].fOffset);
        EXPECT_EQ(again->fBlocks[b].fEntries, process->fBlocks[b].fEntries);
    }
    EXPECT_EQ(again->GetYAMLNode()["channels"][1]["shift"].as<int>(), 1);
    writeCalibration(500);
    auto rewritten = MakeProcess<TRestRawSignalTimeShiftProcess>("chipTimeShift", config);
    rewritten->Initialize();
    EXPECT_EQ(rewritten->fBlocks[1].fEntries, 150);  // e % 3 == 1 (167) without e % 30 == 10 (17)
    EXPECT_EQ(rewritten->GetShift(15), 1);

    // Errors: another instance name (no column), a different number of blocks
    auto other = MakeProcess<TRestRawSignalTimeShiftProcess>(
        "other", std::string(kTimeShiftBlocks) + "shiftsFile: \"" + path + "\"\n");
    EXPECT_ANY_THROW(other->Initialize());
    auto three = MakeProcess<TRestRawSignalTimeShiftProcess>(
        "chipTimeShift", "shiftsFile: \"" + path + "\"\nchannels:\n  - {channelRange: [[0, 9]]}\n");
    EXPECT_ANY_THROW(three->Initialize());
}

// ---------------------------------------------------------------------------------------------------------
// TRestRawZeroSupressionToRawProcess
// ---------------------------------------------------------------------------------------------------------

TEST(RawZeroSuppressionToRaw, SubtractsFirstNonZeroSample) {
    auto process =
        MakeProcess<TRestRawZeroSupressionToRawProcess>("zs", "class: TRestRawZeroSupressionToRawProcess");
    process->Initialize();

    TRestRawSignalEvent input, output;
    input.AddSignal(1, {0, 0, 100, 105, 0, 110, 0});
    input.AddSignal(2, {0, 0, 0});
    input.AddSignal(3, {50, 60});

    ASSERT_TRUE(process->ProcessEvent(input, output));
    EXPECT_EQ(output.GetSignalByID(1).GetData(), (std::vector<short>{0, 0, 0, 5, 0, 10, 0}));
    EXPECT_EQ(output.GetSignalByID(2).GetData(), (std::vector<short>{0, 0, 0}));
    EXPECT_EQ(output.GetSignalByID(3).GetData(), (std::vector<short>{0, 10}));

    // Static version, in place; nothing for a null event
    TRestRawZeroSupressionToRawProcess::ZeroSuppressionToRaw(&input);
    EXPECT_EQ(input.GetSignalByID(1).GetData(), (std::vector<short>{0, 0, 0, 5, 0, 10, 0}));
    TRestRawZeroSupressionToRawProcess::ZeroSuppressionToRaw(nullptr);
}

// ---------------------------------------------------------------------------------------------------------
// TRestRawSignalRecoverSaturationProcess
// ---------------------------------------------------------------------------------------------------------

namespace {
/// AGET pulse without sine (the shape fitted by the process) of amplitude 6000 over a baseline 250 with its
/// maximum at bin 200 and width 10 bins, clipped at 4095; +-1 noise in the bins before 150 (baseline sigma)
std::vector<short> SaturatedAgetPulse(double amplitude = 6000) {
    std::vector<short> s(512);
    const double norm = TRestPulseShapeAnalysis::AgetShape(1.0, false);
    for (int b = 0; b < 512; b++) {
        double value = (b < 150) ? 250 + (b % 2 == 0 ? 1 : -1) : 250;
        const double u = (b - 200) / 10.0 + 1.0;
        if (u > 0) value += amplitude * TRestPulseShapeAnalysis::AgetShape(u, false) / norm;
        s[b] = static_cast<short>(std::min(4095L, std::lround(value)));
    }
    return s;
}
}  // namespace

TEST(RawRecoverSaturation, RecoversClippedPulse) {
    auto process = MakeProcess<TRestRawSignalRecoverSaturationProcess>(
        "recSat", "observables: [SignalsSaturated, SignalsRecovered, AddedAmplitude, AddedIntegral]");
    ObservableRun obs;
    obs.Init(*process);

    TRestRawSignalEvent input, output;
    input.AddSignal(1, SaturatedAgetPulse());
    ASSERT_TRUE(input.GetSignal(0).IsADCSaturation());

    ASSERT_TRUE(process->ProcessEvent(input, output));
    EXPECT_EQ(obs.Get<int>("recSat_SignalsSaturated"), 1);
    EXPECT_EQ(obs.Get<int>("recSat_SignalsRecovered"), 1);
    EXPECT_GT(obs.Get<double>("recSat_AddedAmplitude"), 0);

    const auto data = output.GetSignal(0).GetData();
    const short maximum = *std::max_element(data.begin(), data.end());
    // True maximum 250 + 6000
    EXPECT_GT(maximum, 5800);
    EXPECT_LT(maximum, 6700);
    // Only the saturated bins change; the observables are the amounts actually added (rounded once)
    const auto original = input.GetSignal(0).GetData();
    double addedIntegral = 0, addedAmplitude = 0;
    for (int b = 0; b < 512; b++) {
        if (original[b] < 4095) {
            ASSERT_EQ(data[b], original[b]) << "bin " << b;
        }
        addedIntegral += data[b] - original[b];
        addedAmplitude = std::max(addedAmplitude, (double)(data[b] - original[b]));
    }
    EXPECT_DOUBLE_EQ(obs.Get<double>("recSat_AddedIntegral"), addedIntegral);
    EXPECT_DOUBLE_EQ(obs.Get<double>("recSat_AddedAmplitude"), addedAmplitude);
}

TEST(RawRecoverSaturation, NotSaturatedSignalUnchanged) {
    auto process = MakeProcess<TRestRawSignalRecoverSaturationProcess>(
        "recSat", "observables: [SignalsSaturated, SignalsRecovered]");
    ObservableRun obs;
    obs.Init(*process);

    TRestRawSignalEvent input, output;
    input.AddSignal(1, SaturatedAgetPulse(1000));  // maximum 1250, below 4095
    ASSERT_TRUE(process->ProcessEvent(input, output));
    EXPECT_EQ(obs.Get<int>("recSat_SignalsSaturated"), 0);
    EXPECT_EQ(obs.Get<int>("recSat_SignalsRecovered"), 0);
    EXPECT_EQ(output.GetSignal(0).GetData(), input.GetSignal(0).GetData());
}

// ---------------------------------------------------------------------------------------------------------
// TRestRawSignalShapingProcess
// ---------------------------------------------------------------------------------------------------------

TEST(RawShaping, GaussianConservesIntegral) {
    auto process =
        MakeProcess<TRestRawSignalShapingProcess>("shaping", "shapingType: gaus\nshapingTime: 5\ngain: 1");
    process->Initialize();

    auto samples = Flat(256, 0);
    samples[100] = 1000;
    TRestRawSignalEvent input, output;
    input.AddSignal(1, samples);

    ASSERT_TRUE(process->ProcessEvent(input, output));
    const auto data = output.GetSignal(0).GetData();
    ASSERT_EQ(data.size(), 256u);
    const int maxBin = std::max_element(data.begin(), data.end()) - data.begin();
    EXPECT_EQ(maxBin, 100);
    // Peak of a normalized gaussian of sigma 5: 1000 / (sqrt(2 pi) 5) ~ 79.8
    EXPECT_NEAR(data[100], 79.8, 1.5);
    EXPECT_EQ(data[95], data[105]);
    EXPECT_NEAR(std::accumulate(data.begin(), data.end(), 0.0), 1000, 20);
    EXPECT_EQ(data[50], 0);
}

TEST(RawShaping, ExponentialIsCausalAndKeepsBaseline) {
    auto process = MakeProcess<TRestRawSignalShapingProcess>(
        "shaping", "shapingType: Exponential\nshapingTime: 4\nbaselineRange: [5, 55]");
    EXPECT_EQ(process->fShapingType, "exponential");  // normalized option
    process->Initialize();

    auto samples = Flat(256, 300);
    samples[100] = 1300;
    TRestRawSignalEvent input, output;
    input.AddSignal(1, samples);

    ASSERT_TRUE(process->ProcessEvent(input, output));
    const auto data = output.GetSignal(0).GetData();
    EXPECT_EQ(data[0], 300);
    EXPECT_EQ(data[99], 300);
    EXPECT_GT(data[100], 300);
    EXPECT_EQ(std::max_element(data.begin(), data.end()) - data.begin(), 100);
    EXPECT_GT(data[100], data[101]);
    EXPECT_EQ(data[255], 300);
}

TEST(RawShaping, InvalidTypeThrows) {
    EXPECT_ANY_THROW(MakeProcess<TRestRawSignalShapingProcess>("shaping", "shapingType: triangle"));
    auto process = MakeProcess<TRestRawSignalShapingProcess>("shaping", "shapingType: gaus\nshapingTime: 0");
    EXPECT_THROW(process->Initialize(), std::runtime_error);
}

// ---------------------------------------------------------------------------------------------------------
// TRestRawSignalAddNoiseProcess
// ---------------------------------------------------------------------------------------------------------

TEST(RawAddNoise, WhiteNoiseStatistics) {
    auto process =
        MakeProcess<TRestRawSignalAddNoiseProcess>("noise", "noise:\n  - method: white\n    amplitude: 10\n");
    ASSERT_EQ(process->fNoiseParams.size(), 1u);
    process->Initialize();

    gRandom->SetSeed(12345);
    TRestRawSignalEvent input, output;
    for (int id = 0; id < 4; id++) input.AddSignal(id, Flat(4096, 1000));
    ASSERT_TRUE(process->ProcessEvent(input, output));

    std::vector<short> all;
    for (int s = 0; s < 4; s++) {
        const auto data = output.GetSignal(s).GetData();
        all.insert(all.end(), data.begin(), data.end());
    }
    EXPECT_NEAR(Mean(all), 1000, 0.5);
    // Rounded to the nearest integer: sqrt(10^2 + 1/12) (truncated toward zero it was 9.6)
    EXPECT_GT(StdDev(all), 9.75);
    EXPECT_LT(StdDev(all), 10.25);
    // Independent noise in each signal
    EXPECT_NE(output.GetSignal(0).GetData(), output.GetSignal(1).GetData());
}

TEST(RawAddNoise, ComponentsRoundedOnce) {
    // Two white components of sigma 2 and 1, added up as double and rounded once: rms sqrt(5 + 1/12) = 2.255
    // (each component truncated toward zero: about 1.8)
    auto process = MakeProcess<TRestRawSignalAddNoiseProcess>(
        "noise",
        "seed: 13579\nnoise:\n  - method: white\n    amplitude: 2\n  - method: white\n    amplitude: 1\n");
    process->Initialize();

    TRestRawSignalEvent input, output;
    for (int id = 0; id < 8; id++) input.AddSignal(id, Flat(4096, 1000));
    ASSERT_TRUE(process->ProcessEvent(input, output));

    std::vector<short> all;
    for (int s = 0; s < 8; s++) {
        const auto data = output.GetSignal(s).GetData();
        all.insert(all.end(), data.begin(), data.end());
    }
    EXPECT_NEAR(Mean(all), 1000, 0.05);
    EXPECT_NEAR(StdDev(all), 2.255, 0.04);
}

TEST(RawAddNoise, ReproducibleWithSeed) {
    const std::string noise =
        "noise:\n  - method: white\n    amplitude: 15\n  - method: sin\n    amplitude: 50\n    period: 20\n";
    auto process = MakeProcess<TRestRawSignalAddNoiseProcess>("noise", noise + "seed: 777\n");
    EXPECT_EQ(process->fSeed, 777u);
    process->Initialize();

    TRestRawSignalEvent input, first, second, other;
    input.SetID(5);
    input.AddSignal(1, Flat(512, 500));
    input.AddSignal(2, Flat(512, 500));

    // The same event gives the same noise (re-seeded from the seed, name and event IDs), whatever gRandom
    ASSERT_TRUE(process->ProcessEvent(input, first));
    gRandom->SetSeed(1);
    ASSERT_TRUE(process->ProcessEvent(input, second));
    for (int s = 0; s < 2; s++) EXPECT_EQ(first.GetSignal(s).GetData(), second.GetSignal(s).GetData());
    EXPECT_NE(first.GetSignal(0).GetData(), Flat(512, 500));
    // Another event, another noise
    input.SetID(6);
    ASSERT_TRUE(process->ProcessEvent(input, other));
    EXPECT_NE(first.GetSignal(0).GetData(), other.GetSignal(0).GetData());
    // Another process with the same seed and name: the same noise
    auto copy = MakeProcess<TRestRawSignalAddNoiseProcess>("noise", noise + "seed: 777\n");
    copy->Initialize();
    TRestRawSignalEvent again;
    ASSERT_TRUE(copy->ProcessEvent(input, again));
    EXPECT_EQ(other.GetSignal(0).GetData(), again.GetSignal(0).GetData());
    // The same seed in a process with another name (one seed for a whole pipeline): another noise
    auto renamed = MakeProcess<TRestRawSignalAddNoiseProcess>("noise2", noise + "seed: 777\n");
    renamed->Initialize();
    TRestRawSignalEvent different;
    ASSERT_TRUE(renamed->ProcessEvent(input, different));
    EXPECT_NE(other.GetSignal(0).GetData(), different.GetSignal(0).GetData());
}

TEST(RawAddNoise, SinNoiseBounded) {
    auto process = MakeProcess<TRestRawSignalAddNoiseProcess>(
        "noise", "noise:\n  - method: sinusoidal\n    amplitude: 50\n    period: 20\n");
    process->Initialize();

    gRandom->SetSeed(4321);
    TRestRawSignalEvent input, output;
    input.AddSignal(1, Flat(1024, 1000));
    ASSERT_TRUE(process->ProcessEvent(input, output));
    for (short v : output.GetSignal(0).GetData()) {
        ASSERT_LE(std::abs(v - 1000), 50);
    }
}

TEST(RawAddNoise, ShapedNoiseCorrelated) {
    auto process = MakeProcess<TRestRawSignalAddNoiseProcess>(
        "noise", "seed: 2468\nnoise:\n  - method: Shaped\n    amplitude: 10\n    shapingTime: 10\n");
    ASSERT_EQ(process->fNoiseParams.size(), 1u);
    EXPECT_EQ(process->fNoiseParams[0].fNoiseMethod, "shaped");  // normalized option
    EXPECT_EQ(process->fNoiseParams[0].fShapingType, "shaperSin");
    process->Initialize();

    // seed: the same noise in every run (without it a random seed, and the rms of the first 100 samples,
    // correlated over the shaping time, fluctuates by ~10 %); 16 signals for that rms
    TRestRawSignalEvent input, output;
    for (int id = 0; id < 16; id++) input.AddSignal(id, Flat(4096, 1000));
    ASSERT_TRUE(process->ProcessEvent(input, output));

    // rms of the amplitude (rounded to short: sqrt(10^2 + 1/12)), the same at the start of the signal, and
    // correlated between neighbouring samples (white noise: 0)
    double sum2 = 0, sumLag = 0, sumStart = 0;
    long n = 0, nStart = 0;
    for (int s = 0; s < 16; s++) {
        const auto data = output.GetSignal(s).GetData();
        for (size_t i = 0; i < data.size(); i++) {
            const double v = data[i] - 1000;
            sum2 += v * v;
            if (i + 1 < data.size()) sumLag += v * (data[i + 1] - 1000);
            if (i < 100) {
                sumStart += v * v;
                nStart++;
            }
            n++;
        }
    }
    EXPECT_GT(std::sqrt(sum2 / n), 9.0);
    EXPECT_LT(std::sqrt(sum2 / n), 10.5);
    EXPECT_GT(std::sqrt(sumStart / nStart), 8.0);
    EXPECT_GT(sumLag / sum2, 0.9);
    EXPECT_NE(output.GetSignal(0).GetData(), output.GetSignal(1).GetData());

    // Without shapingTime or with an unknown response: errors
    EXPECT_ANY_THROW(MakeProcess<TRestRawSignalAddNoiseProcess>(
        "noise", "noise:\n  - method: shaped\n    amplitude: 1\n"));
    EXPECT_ANY_THROW(MakeProcess<TRestRawSignalAddNoiseProcess>(
        "noise", "noise:\n  - method: shaped\n    amplitude: 1\n    shapingTime: 5\n    shapingType: box\n"));
}

TEST(RawAddNoise, NoNoiseAndInvalidMethod) {
    auto process =
        MakeProcess<TRestRawSignalAddNoiseProcess>("noise", "class: TRestRawSignalAddNoiseProcess");
    EXPECT_TRUE(process->fNoiseParams.empty());
    process->Initialize();
    TRestRawSignalEvent input, output;
    input.AddSignal(1, Flat(64, 7));
    ASSERT_TRUE(process->ProcessEvent(input, output));
    EXPECT_EQ(output.GetSignal(0).GetData(), Flat(64, 7));

    EXPECT_ANY_THROW(
        MakeProcess<TRestRawSignalAddNoiseProcess>("noise", "noise:\n  - method: pink\n    amplitude: 1\n"));
}

// ---------------------------------------------------------------------------------------------------------
// TRestRawSignalAnalysisProcess
// ---------------------------------------------------------------------------------------------------------

TEST(RawSignalAnalysis, ObservablesOfSyntheticPulse) {
    auto process = MakeProcess<TRestRawSignalAnalysisProcess>(
        "rawAna",
        "baselineRange: [5, 55]\nintegralRange: [10, 500]\nmaxOption: onlyMax\n"
        "observables: [NSignals, NGoodSignals, BaselineAvg, MaxPeakAmplitude, MaxPeakTime, "
        "ThresholdIntegralSum, FullIntegralSum, TimeBinLength, Baseline, AmpSgnMaxMethod, SignalsID]");
    ObservableRun obs;
    obs.Init(*process);

    TRestRawSignalEvent input, output;
    input.SetID(11);
    input.AddSignal(1, TrianglePulse());
    input.AddSignal(2, Alternating(512, 250));

    ASSERT_TRUE(process->ProcessEvent(input, output));
    // The event passes unchanged
    EXPECT_EQ(output.GetNumberOfSignals(), 2);
    EXPECT_EQ(output.GetID(), 11);
    EXPECT_EQ(output.GetSignalByID(1).GetData(), TrianglePulse());

    EXPECT_EQ(obs.Get<int>("rawAna_NSignals"), 2);
    EXPECT_EQ(obs.Get<int>("rawAna_NGoodSignals"), 1);
    EXPECT_EQ(obs.Get<int>("rawAna_TimeBinLength"), 512);
    EXPECT_NEAR(obs.Get<double>("rawAna_BaselineAvg"), 250, 1e-9);
    EXPECT_NEAR(obs.Get<double>("rawAna_MaxPeakAmplitude"), 1000, 1e-6);
    EXPECT_NEAR(obs.Get<double>("rawAna_MaxPeakTime"), 200, 1e-6);
    // Pulse points: 1000 + 2 * (950 + 900 + ... + 50)
    EXPECT_NEAR(obs.Get<double>("rawAna_ThresholdIntegralSum"), 20000, 1e-3);
    // Plus the alternating noise of [10, 500) outside the pulse
    EXPECT_NEAR(obs.Get<double>("rawAna_FullIntegralSum"), 20000, 2);

    const auto& ids = obs.Get<std::vector<int>>("rawAna_SignalsID");
    EXPECT_EQ(ids, (std::vector<int>{1, 2}));
    const auto& baselines = obs.Get<std::vector<double>>("rawAna_Baseline");
    ASSERT_EQ(baselines.size(), 2u);
    EXPECT_NEAR(baselines[0], 250, 1e-9);
    const auto& amplitudes = obs.Get<std::vector<double>>("rawAna_AmpSgnMaxMethod");
    ASSERT_EQ(amplitudes.size(), 2u);
    EXPECT_NEAR(amplitudes[0], 1000, 1e-6);
    EXPECT_EQ(amplitudes[1], 0);  // no points over threshold
}

TEST(RawSignalAnalysis, WidthInTheIntegralRange) {
    // A spike out of integralRange (bin 2, higher than the pulse, e.g. the first bin of the FEMDAQ files of
    // IAXO-D1) does not give the width: that of the pulse at bin 200 (above 500 in bins 191-209)
    auto process = MakeProcess<TRestRawSignalAnalysisProcess>(
        "rawAna", "baselineRange: [5, 55]\nintegralRange: [10, 500]\nobservables: [Width, MaxPeakTime]");
    ObservableRun obs;
    obs.Init(*process);
    auto signal = TrianglePulse();
    signal[2] = 250 + 3000;
    TRestRawSignalEvent input, output;
    input.AddSignal(1, signal);
    ASSERT_TRUE(process->ProcessEvent(input, output));
    const auto& widths = obs.Get<std::vector<double>>("rawAna_Width");
    ASSERT_EQ(widths.size(), 1u);
    EXPECT_DOUBLE_EQ(widths[0], 20);
    EXPECT_NEAR(obs.Get<double>("rawAna_MaxPeakTime"), 200, 1e-6);
}

TEST(RawSignalAnalysis, EmptyEventHasNeutralValues) {
    auto process = MakeProcess<TRestRawSignalAnalysisProcess>(
        "rawAna", "observables: [NSignals, MinPeakAmplitude, MinPeakTime, MinEventValue]");
    ObservableRun obs;
    obs.Init(*process);

    TRestRawSignalEvent input, output;
    ASSERT_TRUE(process->ProcessEvent(input, output));
    EXPECT_EQ(obs.Get<int>("rawAna_NSignals"), 0);
    EXPECT_EQ(obs.Get<double>("rawAna_MinPeakAmplitude"), 0);
    EXPECT_EQ(obs.Get<double>("rawAna_MinPeakTime"), 0);
    EXPECT_EQ(obs.Get<double>("rawAna_MinEventValue"), 0);
}

TEST(RawSignalAnalysis, InvalidConfigurationThrows) {
    EXPECT_ANY_THROW(MakeProcess<TRestRawSignalAnalysisProcess>("rawAna", "maxOption: secondMax"));
    EXPECT_ANY_THROW(MakeProcess<TRestRawSignalAnalysisProcess>("rawAna", "baselineOption: median"));

    // An observable the process does not offer
    auto process = MakeProcess<TRestRawSignalAnalysisProcess>("rawAna", "observables: [NSignalz]");
    EXPECT_THROW(process->Initialize(), std::runtime_error);
}

// A copied event (copy constructor and assignment) has its own storage: changing the original after the
// copy does not change the copy (its views do not point to the storage of the original)
TEST(RawSignalEvent, CopyHasItsOwnStorage) {
    TRestRawSignalEvent original;
    original.AddSignal(3, std::vector<short>{1, 2, 3});
    original.GetSignal(0);  // the views are built before the copy
    TRestRawSignalEvent copy(original);
    TRestRawSignalEvent assigned;
    assigned = original;
    original.Initialize();
    original.AddSignal(9, std::vector<short>{7, 8, 9});
    original.GetSignal(0);
    for (auto* event : {&copy, &assigned}) {
        ASSERT_EQ(event->GetNumberOfSignals(), 1);
        EXPECT_EQ(event->GetSignal(0).GetSignalID(), 3);
        EXPECT_EQ(event->GetSignal(0).GetData(), (std::vector<short>{1, 2, 3}));
    }
}

// ---------------------------------------------------------------------------------------------------------
// TRestEventProcessManager: a pipeline run by TRestManager from a feminos-daq file
// ---------------------------------------------------------------------------------------------------------

namespace {

/// A feminos-daq ROOT file of 4 events (timestamps 1700000000000 + 1000 * i ms) with the signals 1 and 2:
/// the even events with a pulse in the signal 1, the odd ones only baseline
std::string WriteFeminosFile(const std::string& path) {
    TFile file(path.c_str(), "RECREATE");
    TTree events("events", "events");
    unsigned long long timestamp = 0;
    std::vector<unsigned short> ids, values;
    events.Branch("timestamp", &timestamp);
    events.Branch("signal_ids", &ids);
    events.Branch("signal_values", &values);
    for (int i = 0; i < 4; i++) {
        timestamp = 1700000000000ULL + 1000ULL * i;
        ids = {1, 2};
        const std::vector<short> first = i % 2 == 0 ? TrianglePulse() : Alternating(512, 250);
        const std::vector<short> second = Alternating(512, 250);
        values.assign(first.begin(), first.end());
        values.insert(values.end(), second.begin(), second.end());
        events.Fill();
    }
    events.Write();
    TTree run("run", "run");
    run.Write();
    return path;
}

/// A manager running the pipeline: feminos-daq file to raw signals, their analysis and a selection of the
/// events with a pulse (extra keys of the pipeline and of the feminos process appended)
std::unique_ptr<TRestManager> MakePipeline(const std::string& name, const std::string& pipelineKeys,
                                           const std::string& feminosKeys = "") {
    const std::string work = std::string(TESTS_WORK_DIR) + "/pipeline_" + name;
    return std::make_unique<TRestManager>(
        "manager", YAML::Load("class: TRestManager\n"
                              "run:\n"
                              "  class: TRestRun\n"
                              "  inputFileName: \"" +
                              WriteFeminosFile(work + "_feminos.root") +
                              "\"\n"
                              "  outputFileName: \"" +
                              work +
                              "_output.root\"\n"
                              "withPulse:\n"
                              "  class: TRestCut\n"
                              "  conditions: {pulse: \"rawAna_NGoodSignals > 0\"}\n"
                              "pipeline:\n"
                              "  class: TRestEventProcessManager\n" +
                              pipelineKeys +
                              "  feminos: {class: TRestRawFeminosRootToSignalProcess, useFeminosDaqRunInfo: "
                              "false" +
                              feminosKeys +
                              "}\n"
                              "  rawAna: {class: TRestRawSignalAnalysisProcess, baselineRange: [5, 55], "
                              "integralRange: [10, 500], maxOption: onlyMax, "
                              "observables: [NGoodSignals, MaxPeakAmplitude]}\n"
                              "  select: {class: TRestSelectionProcess, cuts: [withPulse]}\n"));
}

/// Runs the pipeline of a manager and closes its output file, as restManager does
std::string RunPipeline(TRestManager& manager) {
    manager.Run();
    manager.SaveMetadata();
    auto* run = dynamic_cast<TRestRun*>(manager.GetMetadataClass("TRestRun"));
    if (!run) throw std::runtime_error("no TRestRun in the manager");
    const std::string output = run->GetOutputFileName();
    run->CloseFiles();
    return output;
}

}  // namespace

TEST(EventProcessManager, PipelineFromAGeneratorWithASelection) {
    auto manager = MakePipeline("all", "  eventsToProcess: 0\n");
    auto* pipeline =
        dynamic_cast<TRestEventProcessManager*>(manager->GetMetadataClass("TRestEventProcessManager"));
    ASSERT_NE(pipeline, nullptr);
    EXPECT_TRUE(pipeline->HasGenerator());
    EXPECT_EQ(pipeline->GetOutputEvent(), "TRestRawSignalEvent");

    // The events with a pulse (0 and 2) are stored, with their observables, and the run times of the file
    const std::string outputFile = RunPipeline(*manager);
    TRestRun output(outputFile);
    ASSERT_TRUE(output.IsOpen());
    EXPECT_TRUE(output.HasEvent("TRestRawSignalEvent"));
    ASSERT_EQ(output.GetEntries(), 2);
    for (const int entry : {0, 1}) {
        ASSERT_TRUE(output.GetEntry(entry));
        EXPECT_EQ(output.GetObservable<int>("eventID"), 2 * entry);
        EXPECT_EQ(output.GetObservable<int>("rawAna_NGoodSignals"), 1);
        EXPECT_NEAR(output.GetObservable<double>("rawAna_MaxPeakAmplitude"), 1000, 1e-6);
    }
    EXPECT_DOUBLE_EQ(output.GetStartTime(), 1700000000.);
    EXPECT_DOUBLE_EQ(output.GetEndTime(), 1700000003.);
    // The configuration of the pipeline is stored
    EXPECT_EQ(output.GetMetadata("withPulse")["class"].as<std::string>(), "TRestCut");

    // Only the input event trees to read (CORE-5): without them the entry comes from the analysis tree
    // alone and the event keeps its values
    auto& rawEvent = output.GetEvent<TRestRawSignalEvent>("TRestRawSignalEvent");
    EXPECT_TRUE(output.IsInputEventRead("TRestRawSignalEvent"));
    output.SetInputEventsToRead({});
    EXPECT_FALSE(output.IsInputEventRead("TRestRawSignalEvent"));
    rawEvent.Initialize();
    ASSERT_TRUE(output.GetEntry(1));
    EXPECT_EQ(output.GetObservable<int>("eventID"), 2);
    EXPECT_EQ(rawEvent.GetNumberOfSignals(), 0);
    output.SetInputEventsToRead({"TRestRawSignalEvent"});
    ASSERT_TRUE(output.GetEntry(1));
    EXPECT_GT(rawEvent.GetNumberOfSignals(), 0);
    output.CloseFiles();
    EXPECT_TRUE(output.IsInputEventRead("TRestRawSignalEvent"));
    // Closed (CORE-7): its events are deleted and the file can be opened again
    EXPECT_FALSE(output.HasEvent("TRestRawSignalEvent"));
    EXPECT_EQ(output.GetEvent(), nullptr);
    EXPECT_EQ(output.GetEntries(), 0);
    output.OpenInputFile(outputFile);
    ASSERT_TRUE(output.HasEvent("TRestRawSignalEvent"));
    ASSERT_EQ(output.GetEntries(), 2);
    ASSERT_TRUE(output.GetEntry(1));
    EXPECT_EQ(output.GetObservable<int>("eventID"), 2);
    EXPECT_GT(output.GetEvent<TRestRawSignalEvent>("TRestRawSignalEvent").GetNumberOfSignals(), 0);
    EXPECT_EQ(output.GetMetadata("withPulse")["class"].as<std::string>(), "TRestCut");
    output.CloseFiles();

    // eventsToProcess: only the first event
    auto first = MakePipeline("first", "  eventsToProcess: 1\n");
    TRestRun firstOutput(RunPipeline(*first));
    EXPECT_EQ(firstOutput.GetEntries(), 1);
    firstOutput.CloseFiles();

    // A cut of a process on an observable of a later one (it would read the previous event): an error
    auto early = MakePipeline("early", "  eventsToProcess: 0\n", ", cuts: [withPulse]");
    try {
        RunPipeline(*early);
        ADD_FAILURE() << "no error for a cut on an observable of a later process";
    } catch (const std::runtime_error& error) {
        EXPECT_NE(std::string(error.what()).find("rawAna_NGoodSignals, an observable of a later process"),
                  std::string::npos)
            << error.what();
    }
}

TEST(EventProcessManager, Errors) {
    // The first process needs an input event
    EXPECT_THROW(TRestEventProcessManager("pipeline", YAML::Load("{select: {class: TRestSelectionProcess}}")),
                 std::runtime_error);
    // Unknown key of a process
    EXPECT_THROW(TRestEventProcessManager(
                     "pipeline", YAML::Load("{rawAna: {class: TRestRawSignalAnalysisProcess, unknown: 1}}")),
                 std::runtime_error);
    // Running without a run
    const YAML::Node analysis = YAML::Load("{rawAna: {class: TRestRawSignalAnalysisProcess}}");
    TRestEventProcessManager noRun("pipeline", analysis);
    EXPECT_THROW(noRun.Run(), std::runtime_error);
}

TEST(RawFemDAQToSignal, RunTimesFromTheEvents) {
    // FEMDAQ files: the times of the file (startTime, endTime) and events with the given timestamps, the
    // signals ids and their samples one after the other (pulses)
    auto writeSignals = [](const std::string& name, const std::vector<double>& timestamps,
                           std::vector<int> ids, std::vector<short> pulses, const std::string& startTime) {
        const std::string path = std::string(TESTS_WORK_DIR) + "/femdaq_" + name + ".root";
        TFile file(path.c_str(), "RECREATE");
        TTree tree("SignalEvent", "SignalEvent");
        double timestamp = 0;
        int eventID = 0;
        tree.Branch("timestamp", &timestamp);
        tree.Branch("eventID", &eventID);
        tree.Branch("signalsID", &ids);
        tree.Branch("pulses", &pulses);
        for (const double t : timestamps) {
            timestamp = t;
            eventID++;
            tree.Fill();
        }
        tree.Write();
        TObjString(startTime.c_str()).Write("startTime");
        TObjString("60").Write("endTime");
        return path;
    };
    auto writeFile = [&writeSignals](const std::string& name, const std::vector<double>& timestamps) {
        return writeSignals(name, timestamps, {1}, std::vector<short>(512, 250), "50");
    };
    const std::string first = writeFile("first", {100, 200});
    const std::string second = writeFile("second", {300, 400});
    const std::string empty = writeFile("empty", {});

    TRestRun run;
    TRestRawFemDAQToSignalProcess process(
        "femdaq", YAML::Load("{inputFileName: \"" + first +
                             "\", setRunStartEndFromEvents: true, useFeminosDaqRunInfo: false}"));
    process.SetRunInfo(&run);
    auto readAll = [&process](const std::string& path) {
        process.fInputFileName = path;
        process.Initialize();
        TRestRawSignalEvent input, output;
        int events = 0;
        while (process.ProcessEvent(input, output)) events++;
        process.EndProcess();
        return events;
    };
    EXPECT_EQ(readAll(first), 2);
    EXPECT_DOUBLE_EQ(run.GetStartTime(), 100);
    EXPECT_DOUBLE_EQ(run.GetEndTime(), 200);
    // Initialised again: only the times of the events of this file
    EXPECT_EQ(readAll(second), 2);
    EXPECT_DOUBLE_EQ(run.GetStartTime(), 300);
    EXPECT_DOUBLE_EQ(run.GetEndTime(), 400);
    // No event: the times of the file
    EXPECT_EQ(readAll(empty), 0);
    EXPECT_DOUBLE_EQ(run.GetStartTime(), 50);
    EXPECT_DOUBLE_EQ(run.GetEndTime(), 60);

    // The samples per signal from the size of pulses: two signals of 256 samples
    std::vector<short> twoSignals(512, 100);
    std::fill(twoSignals.begin() + 256, twoSignals.end(), short(300));
    process.fInputFileName = writeSignals("short", {10}, {4, 7}, twoSignals, "50");
    process.Initialize();
    TRestRawSignalEvent input, output;
    ASSERT_TRUE(process.ProcessEvent(input, output));
    ASSERT_EQ(output.GetNumberOfSignals(), 2);
    EXPECT_EQ(output.GetSignal(0).GetSignalID(), 4);
    EXPECT_EQ(output.GetSignal(0).GetNPoints(), 256);
    EXPECT_EQ(output.GetSignal(1).GetSignalID(), 7);
    EXPECT_EQ(output.GetSignal(1).GetNPoints(), 256);
    EXPECT_EQ(output.GetSignal(1).GetPoint(0), 300);
    process.EndProcess();
    // Samples that are not a multiple of the signals: an error (they were short or empty signals)
    process.fInputFileName = writeSignals("odd", {10}, {4, 7}, std::vector<short>(511, 100), "50");
    process.Initialize();
    EXPECT_THROW(process.ProcessEvent(input, output), std::runtime_error);
    process.EndProcess();
    // A start time that is not a number: an error with the file name
    process.fInputFileName = writeSignals("badTime", {10}, {1}, std::vector<short>(512, 250), "50 s");
    try {
        process.Initialize();
        ADD_FAILURE() << "no error for a startTime that is not a number";
    } catch (const std::runtime_error& error) {
        EXPECT_NE(std::string(error.what()).find("femdaq_badTime.root"), std::string::npos) << error.what();
    }
}

TEST(RawFeminosRootToSignal, InitialisedAgain) {
    // A process initialised again reads the file from its first entry, with the times of its events
    const std::string path = WriteFeminosFile(std::string(TESTS_WORK_DIR) + "/feminos_again.root");
    TRestRun run;
    run.SetInputFileName(path);
    TRestRawFeminosRootToSignalProcess process("feminos", YAML::Load("{useFeminosDaqRunInfo: false}"));
    process.SetRunInfo(&run);
    for (int pass = 0; pass < 2; pass++) {
        process.Initialize();
        TRestRawSignalEvent input, output;
        int events = 0;
        while (process.ProcessEvent(input, output)) events++;
        process.EndProcess();
        EXPECT_EQ(events, 4) << pass;
        EXPECT_DOUBLE_EQ(run.GetStartTime(), 1700000000.) << pass;
        EXPECT_DOUBLE_EQ(run.GetEndTime(), 1700000003.) << pass;
    }
}

TEST(RawMultiFEMINOSToSignal, CardsOutOfSyncAndLateChannels) {
    const std::string path = std::string(TESTS_WORK_DIR) + "/multifeminos_out_of_sync.aqs";
    {
        std::ofstream file(path, std::ios::binary);
        auto write = [&file](const std::vector<unsigned short>& words) {
            file.write(reinterpret_cast<const char*>(words.data()), words.size() * sizeof(unsigned short));
        };
        write({0x0100});
        const int startTime = 1700000000;
        file.write(reinterpret_cast<const char*>(&startTime), sizeof(int));
        // Built event: card 0 with the count 1 (channel 5), card 1 with the count 7 (out of sync, its channel
        // 3 is the DAQ id 3 + 72 * 4 = 291)
        write({0x0009});
        write({0x0800, 26, 0x00F0, 0, 0, 0, 1, 0, 0xC005, 0x3064, 0x00E0, 0, 0x000F});
        write({0x0800, 26, 0x00F0, 0, 0, 0, 7, 0, 0xC203, 0x3064, 0x00E0, 0, 0x000F});
        write({0x0008});
        // Next built event, count 2 for its card: its own header (not the count 7 of the previous one)
        write({0x0009});
        write({0x0800, 26, 0x00F0, 100, 0, 0, 2, 0, 0xC006, 0x3064, 0x00E0, 0, 0x000F});
        write({0x0008});
        // Outside a built event: channel 7 after the End of Event in the frame of the event 3
        write({0x0800, 30, 0x00F0, 200, 0, 0, 3, 0, 0xC005, 0x3064, 0x00E0, 0, 0xC007, 0x3050, 0x000F});
    }
    TRestRun run;
    run.SetInputFileName(path);
    TRestRawMultiFEMINOSToSignalProcess process("feminos", YAML::Load("{verbose: warning}"));
    process.SetRunInfo(&run);
    process.Initialize();

    TRestRawSignalEvent input, output;
    ::testing::internal::CaptureStdout();
    ASSERT_TRUE(process.ProcessEvent(input, output));
    std::string warning = ::testing::internal::GetCapturedStdout();
    EXPECT_NE(warning.find("built event 1 has a card with the event count 7"), std::string::npos) << warning;
    EXPECT_EQ(output.GetID(), 1);
    ASSERT_EQ(output.GetNumberOfSignals(), 2);
    EXPECT_EQ(output.GetSignal(1).GetSignalID(), 291);

    ASSERT_TRUE(process.ProcessEvent(input, output));
    EXPECT_EQ(output.GetID(), 2);
    EXPECT_GT(output.GetTime(), 1700000000.);  // its timestamp, not that of the card out of sync (0)

    ::testing::internal::CaptureStdout();
    ASSERT_TRUE(process.ProcessEvent(input, output));
    warning = ::testing::internal::GetCapturedStdout();
    EXPECT_NE(warning.find("event 3: channel 7 after the end of the event"), std::string::npos) << warning;
    EXPECT_EQ(output.GetID(), 3);
    EXPECT_EQ(output.GetNumberOfSignals(), 2);

    EXPECT_FALSE(process.ProcessEvent(input, output));
    ::testing::internal::CaptureStdout();
    process.EndProcess();
    warning = ::testing::internal::GetCapturedStdout();
    EXPECT_NE(warning.find("1 built events with cards out of sync"), std::string::npos) << warning;
    EXPECT_NE(warning.find("1 channels after the end of their event"), std::string::npos) << warning;
}

TEST(RawMultiFEMINOSToSignal, IncompleteEventAtTheEndOfTheFile) {
    // .aqs file: header (string prefix, start time of the run) and data frames (prefix, size in bytes)
    const std::string path = std::string(TESTS_WORK_DIR) + "/multifeminos_incomplete.aqs";
    {
        std::ofstream file(path, std::ios::binary);
        auto write = [&file](const std::vector<unsigned short>& words) {
            file.write(reinterpret_cast<const char*>(words.data()), words.size() * sizeof(unsigned short));
        };
        write({0x0100});
        const int startTime = 1700000000;
        file.write(reinterpret_cast<const char*>(&startTime), sizeof(int));
        // Event 1: start of event (timestamp 0, count 1), channel 5 with samples 100 and 50, end of event
        write({0x0800, 28, 0x00F0, 0, 0, 0, 1, 0, 0xC005, 0x3064, 0x3032, 0x00E0, 0, 0x000F});
        // Event 2, the file cut before its end of event
        write({0x0800, 24, 0x00F0, 0, 0, 0, 2, 0, 0xC007, 0x3050, 0x3028, 0x000F});
    }
    TRestRun run;
    run.SetInputFileName(path);
    TRestRawMultiFEMINOSToSignalProcess process("feminos", YAML::Load("{verbose: warning}"));
    process.SetRunInfo(&run);
    process.Initialize();

    TRestRawSignalEvent input, output;
    ASSERT_TRUE(process.ProcessEvent(input, output));
    EXPECT_EQ(output.GetID(), 1);
    ASSERT_EQ(output.GetNumberOfSignals(), 1);
    EXPECT_EQ(output.GetSignal(0).GetSignalID(), 5);

    // The incomplete event is dropped with a warning
    ::testing::internal::CaptureStdout();
    EXPECT_FALSE(process.ProcessEvent(input, output));
    const std::string warning = ::testing::internal::GetCapturedStdout();
    EXPECT_TRUE(process.InputFinished());
    EXPECT_NE(warning.find("event 2 incomplete at the end of the file (1 signals"), std::string::npos)
        << warning;
    process.EndProcess();
}

// ---------------------------------------------------------------------------------------------------------
// Feminos frames (.aqs), FEMDAQ event IDs, restDAQ metadata and events
// ---------------------------------------------------------------------------------------------------------

namespace {

/// An .aqs file in the work directory: the header (string prefix, start time of the run 1700000000 s,
/// unless `header` is false) and the blocks of short words one after the other
std::string WriteAqs(const std::string& name, const std::vector<std::vector<unsigned short>>& blocks,
                     bool header = true) {
    const std::string path = std::string(TESTS_WORK_DIR) + "/multifeminos_" + name + ".aqs";
    std::ofstream file(path, std::ios::binary);
    auto write = [&file](const std::vector<unsigned short>& words) {
        file.write(reinterpret_cast<const char*>(words.data()), words.size() * sizeof(unsigned short));
    };
    if (header) {
        write({0x0100});
        const int startTime = 1700000000;
        file.write(reinterpret_cast<const char*>(&startTime), sizeof(int));
    }
    for (const auto& block : blocks) write(block);
    return path;
}

/// A data frame: its prefix, its size in bytes (the whole frame: prefix, size, content and end of frame),
/// the content and the end of frame
std::vector<unsigned short> Frame(const std::vector<unsigned short>& content) {
    std::vector<unsigned short> frame = {0x0800, static_cast<unsigned short>(2 * (content.size() + 3))};
    frame.insert(frame.end(), content.begin(), content.end());
    frame.push_back(0x000F);
    return frame;
}

/// The word of a channel: 14-bit content, card (5 bits), chip (2 bits), channel (7 bits)
unsigned short Channel(int card, int chip, int channel) {
    return static_cast<unsigned short>(0xC000 | (card << 9) | (chip << 7) | channel);
}

/// A FEMDAQ file (tree SignalEvent) with one event per ID, at the time 10 s times its entry, each with
/// the signal 1 (512 samples of 250)
std::string WriteFemDAQFile(const std::string& name, const std::vector<int>& eventIDs) {
    const std::string path = std::string(TESTS_WORK_DIR) + "/femdaq_" + name + ".root";
    TFile file(path.c_str(), "RECREATE");
    TTree tree("SignalEvent", "SignalEvent");
    double timestamp = 0;
    int eventID = 0;
    std::vector<int> ids = {1};
    std::vector<short> pulses(512, 250);
    tree.Branch("timestamp", &timestamp);
    tree.Branch("eventID", &eventID);
    tree.Branch("signalsID", &ids);
    tree.Branch("pulses", &pulses);
    for (size_t n = 0; n < eventIDs.size(); n++) {
        timestamp = 10. * n;
        eventID = eventIDs[n];
        tree.Fill();
    }
    tree.Write();
    return path;
}

}  // namespace

TEST(RawMultiFEMINOSToSignal, BuiltEventOfSeveralCards) {
    // A built event with its size (PFX_SOBE_SIZE and two words) and the frames of two cards with the same
    // Start of Event: timestamp words (16 LSBs first) 1, 2, 3 and event count words (16 LSBs first) 2, 1.
    // Card 0: chip 0 channel 5 and chip 3 channel 71; card 2: chip 1 channel 10
    const std::vector<unsigned short> start = {0x00F0, 0x0001, 0x0002, 0x0003, 0x0002, 0x0001};
    std::vector<unsigned short> card0 = start, card2 = start;
    card0.insert(card0.end(), {Channel(0, 0, 5), 0x3064, Channel(0, 3, 71), 0x3020, 0x00E0, 0x0000});
    card2.insert(card2.end(), {Channel(2, 1, 10), 0x3050, 0x00E0, 0x0000});
    const std::string path =
        WriteAqs("built_event", {{0x0006, 0x0040, 0x0000}, Frame(card0), Frame(card2), {0x0008}});

    TRestRun run;
    run.SetInputFileName(path);
    TRestRawMultiFEMINOSToSignalProcess process("feminos", YAML::Load("{verbose: warning}"));
    process.SetRunInfo(&run);
    process.Initialize();

    TRestRawSignalEvent input, output;
    ::testing::internal::CaptureStdout();
    ASSERT_TRUE(process.ProcessEvent(input, output));
    std::string warning = ::testing::internal::GetCapturedStdout();
    EXPECT_EQ(warning.find("out of sync"), std::string::npos) << warning;
    // The event count of 32 bits: 1 * 65536 + 2
    EXPECT_EQ(output.GetID(), 65538);
    // The 48-bit timestamp in 10 ns ticks: 3 * 2^32 + 2 * 2^16 + 1
    const double time = 1700000000. + (3. * 4294967296. + 2. * 65536. + 1.) * 1e-8;
    EXPECT_NEAR(output.GetTime(), time, 1e-6);
    EXPECT_NEAR(run.GetStartTime(), time, 1e-6);
    EXPECT_NEAR(run.GetEndTime(), time, 1e-6);
    // The signals of both cards in one event, DAQ id channel + 72 * (4 * card + chip)
    ASSERT_EQ(output.GetNumberOfSignals(), 3);
    EXPECT_EQ(output.GetSignalByID(5).GetPoint(0), 100);
    EXPECT_EQ(output.GetSignalByID(71 + 72 * 3).GetPoint(0), 32);
    EXPECT_EQ(output.GetSignalByID(10 + 72 * 9).GetPoint(0), 80);
    EXPECT_EQ(output.GetSignalByID(10 + 72 * 9).GetNPoints(), 512);

    EXPECT_FALSE(process.ProcessEvent(input, output));
    EXPECT_TRUE(process.InputFinished());
    ::testing::internal::CaptureStdout();
    process.EndProcess();
    warning = ::testing::internal::GetCapturedStdout();
    EXPECT_EQ(warning.find("out of sync"), std::string::npos) << warning;

    // Initialized twice without EndProcess: the file opened first is closed (no descriptor left open)
    // and the event is read again from the start of the file
    auto openFiles = [] {
        const std::filesystem::directory_iterator fds("/dev/fd");
        return std::distance(std::filesystem::begin(fds), std::filesystem::end(fds));
    };
    const auto filesBefore = openFiles();
    process.Initialize();
    process.Initialize();
    ASSERT_TRUE(process.ProcessEvent(input, output));
    EXPECT_EQ(output.GetID(), 65538);
    process.EndProcess();
    EXPECT_EQ(openFiles(), filesBefore);
}

TEST(RawMultiFEMINOSToSignal, NextEventHeaderAndTimeBins) {
    // Frames outside built events, timestamps in 10 ns ticks.
    // Event 1 (timestamp 1000): channel 5 with two pulses (zero suppression), from the time bins 10 (100,
    // 50) and 20 (16); its frame ends with the Start of Event of the event 2 (timestamp 65536)
    std::vector<unsigned short> event1 = {0x00F0, 1000, 0, 0, 1, 0, Channel(0, 0, 5)};
    event1.insert(event1.end(), {0x0E0A, 0x3064, 0x3032, 0x0E14, 0x3010, 0x00E0, 0});
    event1.insert(event1.end(), {0x00F0, 0, 1, 0, 2, 0});
    // Event 2: its channel 7 in the next frame, without its own Start of Event
    const std::vector<unsigned short> event2 = {Channel(0, 0, 7), 0x3050, 0x00E0, 0};
    // Event 3 without signals; event 4 (timestamp 3 * 65536) with the channel 8 without samples and the
    // channel 9 with a sample at the time bin 31
    const std::vector<unsigned short> event3 = {0x00F0, 0, 2, 0, 3, 0, 0x00E0, 0};
    const std::vector<unsigned short> event4 = {
        0x00F0, 0, 3, 0, 4, 0, Channel(0, 0, 8), Channel(0, 0, 9), 0x0E1F, 0x3001, 0x00E0, 0};
    const std::string path =
        WriteAqs("next_header", {Frame(event1), Frame(event2), Frame(event3), Frame(event4)});

    TRestRun run;
    run.SetInputFileName(path);
    TRestRawMultiFEMINOSToSignalProcess process("feminos", YAML::Load("{verbose: warning}"));
    process.SetRunInfo(&run);
    process.Initialize();

    TRestRawSignalEvent input, output;
    ASSERT_TRUE(process.ProcessEvent(input, output));
    EXPECT_EQ(output.GetID(), 1);
    EXPECT_NEAR(output.GetTime(), 1700000000. + 1000e-8, 1e-6);
    ASSERT_EQ(output.GetNumberOfSignals(), 1);
    const auto& signal = output.GetSignal(0);
    EXPECT_EQ(signal.GetSignalID(), 5);
    ASSERT_EQ(signal.GetNPoints(), 512);
    // The samples at their time bins, 0 in the bins not sent
    const std::vector<std::pair<int, short>> samples = {{0, 0},  {9, 0},  {10, 100}, {11, 50},
                                                        {12, 0}, {19, 0}, {20, 16},  {21, 0}};
    for (const auto& [bin, value] : samples) {
        EXPECT_EQ(signal.GetPoint(bin), value) << bin;
    }

    // The header of the event 2 from the end of the previous frame
    ASSERT_TRUE(process.ProcessEvent(input, output));
    EXPECT_EQ(output.GetID(), 2);
    EXPECT_NEAR(output.GetTime(), 1700000000. + 65536e-8, 1e-6);
    ASSERT_EQ(output.GetNumberOfSignals(), 1);
    EXPECT_EQ(output.GetSignal(0).GetSignalID(), 7);
    EXPECT_EQ(output.GetSignal(0).GetPoint(0), 80);

    // The event 3 skipped with a warning; the channel 8 of the event 4 not added
    ::testing::internal::CaptureStdout();
    ASSERT_TRUE(process.ProcessEvent(input, output));
    std::string warning = ::testing::internal::GetCapturedStdout();
    EXPECT_NE(warning.find("event 3 without signals, skipped"), std::string::npos) << warning;
    EXPECT_EQ(output.GetID(), 4);
    ASSERT_EQ(output.GetNumberOfSignals(), 1);
    EXPECT_EQ(output.GetSignal(0).GetSignalID(), 9);
    EXPECT_EQ(output.GetSignal(0).GetPoint(30), 0);
    EXPECT_EQ(output.GetSignal(0).GetPoint(31), 1);

    EXPECT_FALSE(process.ProcessEvent(input, output));
    EXPECT_TRUE(process.InputFinished());
    // The run from the first event to the last one read
    EXPECT_NEAR(run.GetStartTime(), 1700000000. + 1000e-8, 1e-6);
    EXPECT_NEAR(run.GetEndTime(), 1700000000. + 3. * 65536e-8, 1e-6);
    // The header of the next event at the end of a frame is not a channel after the end of the event
    ::testing::internal::CaptureStdout();
    process.EndProcess();
    warning = ::testing::internal::GetCapturedStdout();
    EXPECT_EQ(warning.find("channels after the end"), std::string::npos) << warning;
}

TEST(RawMultiFEMINOSToSignal, TruncatedFrameAndInvalidWords) {
    // Event 1, then a frame of 26 bytes cut after its first 6 words (the file ends in the frame)
    std::vector<unsigned short> cut = Frame({0x00F0, 0, 0, 0, 2, 0, Channel(0, 0, 6), 0x3064, 0x00E0, 0});
    ASSERT_EQ(cut[1], 26);
    cut.resize(6);
    const std::vector<unsigned short> event1 = {0x00F0, 0, 0, 0, 1, 0, Channel(0, 0, 5), 0x3064, 0x00E0, 0};
    const std::string truncated = WriteAqs("truncated_frame", {Frame(event1), cut});

    TRestRun run;
    run.SetInputFileName(truncated);
    TRestRawMultiFEMINOSToSignalProcess process("feminos", YAML::Load("{verbose: warning}"));
    process.SetRunInfo(&run);
    process.Initialize();
    TRestRawSignalEvent input, output;
    ASSERT_TRUE(process.ProcessEvent(input, output));
    EXPECT_EQ(output.GetID(), 1);
    ::testing::internal::CaptureStdout();
    EXPECT_FALSE(process.ProcessEvent(input, output));
    const std::string warning = ::testing::internal::GetCapturedStdout();
    EXPECT_NE(warning.find("incomplete frame at the end of the file"), std::string::npos) << warning;
    EXPECT_TRUE(process.InputFinished());
    process.EndProcess();

    // A word that is not a prefix of the format, a frame of 2 bytes (shorter than its prefix and size)
    auto expectThrow = [&](const std::string& name, const std::vector<unsigned short>& words) {
        run.SetInputFileName(WriteAqs(name, {words}));
        process.Initialize();
        EXPECT_THROW(process.ProcessEvent(input, output), std::runtime_error) << name;
        process.EndProcess();
    };
    expectThrow("invalid_word", {0x1234});
    expectThrow("short_frame", {0x0800, 2});
    // A file without the string prefix of its header
    run.SetInputFileName(WriteAqs("no_header", {Frame({0x00F0, 0, 0, 0, 1, 0, 0x00E0, 0})}, false));
    EXPECT_THROW(process.Initialize(), std::runtime_error);
    process.EndProcess();
}

TEST(RawFemDAQToSignal, FixEventIDs) {
    // Event IDs of the DAQ: 3, 4, a restart (0, 1), another restart (0, 1), the ID 1 twice more (a FEM
    // that restarted its counter, still synchronized), then 2
    const std::string path = WriteFemDAQFile("fix_ids", {3, 4, 0, 1, 0, 1, 1, 1, 2});
    TRestRun run;
    // (event ID, subevent ID, time) of the events read, and the warnings of the initialization
    auto readAll = [&run, &path](const std::string& fixEventIDs, std::string& warnings) {
        TRestRawFemDAQToSignalProcess process(
            "femdaq", YAML::Load("{inputFileName: \"" + path + "\", useFeminosDaqRunInfo: false, " +
                                 "verbose: warning, fixEventIDs: " + fixEventIDs + "}"));
        process.SetRunInfo(&run);
        ::testing::internal::CaptureStdout();
        process.Initialize();
        warnings = ::testing::internal::GetCapturedStdout();
        std::vector<std::tuple<int, int, double>> events;
        TRestRawSignalEvent input, output;
        while (process.ProcessEvent(input, output)) {
            events.emplace_back(output.GetID(), output.GetSubID(), output.GetTime());
        }
        process.EndProcess();
        return events;
    };

    // The entries before the last restart (the entry 4) discarded; the repeated IDs as subevents 1 and 2
    std::string warnings;
    const std::vector<std::tuple<int, int, double>> fixed = {
        {0, 0, 40}, {1, 0, 50}, {1, 1, 60}, {1, 2, 70}, {2, 0, 80}};
    EXPECT_EQ(readAll("true", warnings), fixed);
    EXPECT_NE(warnings.find("restarts at the entry 4"), std::string::npos) << warnings;
    EXPECT_NE(warnings.find("the 4 entries before it are discarded"), std::string::npos) << warnings;
    EXPECT_NE(warnings.find("2 entries of"), std::string::npos) << warnings;

    // Without fixEventIDs: every entry, with the IDs of the DAQ, without warnings
    const std::vector<std::tuple<int, int, double>> all = {{3, 0, 0},  {4, 0, 10}, {0, 0, 20},
                                                           {1, 0, 30}, {0, 0, 40}, {1, 0, 50},
                                                           {1, 0, 60}, {1, 0, 70}, {2, 0, 80}};
    EXPECT_EQ(readAll("false", warnings), all);
    EXPECT_EQ(warnings.find("restarts"), std::string::npos) << warnings;
    EXPECT_EQ(warnings.find("subevent"), std::string::npos) << warnings;
}

TEST(RawDAQMetadata, SizesAndLimits) {
    // maxFileSize in bytes (powers of 1024), the update rate raised to 1 s, the FEMs
    const TRestRawDAQMetadata daq(
        "daq", YAML::Load("{maxFileSize: \"1.5 kB\", updateRate: 0.5 s, time: 2 s, nEvents: 10, "
                          "fems: [{id: 3, IP: \"192.168.10.2\", FECs: [0, 1]}]}"));
    EXPECT_EQ(daq.GetMaxFileSizeBytes(), 1536u);
    EXPECT_DOUBLE_EQ(daq.GetUpdateRateSeconds(), 1.);
    EXPECT_DOUBLE_EQ(daq.GetMaxTimeSeconds(), 2.);
    EXPECT_EQ(daq.fNEvents, 10);
    ASSERT_EQ(daq.fFEMs.size(), 1u);
    EXPECT_EQ(daq.fFEMs[0].fId, 3);
    EXPECT_EQ(daq.fFEMs[0].fIP, "192.168.10.2");
    EXPECT_EQ(daq.fFEMs[0].fFECs, (std::vector<int>{0, 1}));
    EXPECT_EQ(TRestRawDAQMetadata("daq", YAML::Load("{maxFileSize: \"250\"}")).GetMaxFileSizeBytes(), 250u);

    // The defaults: 1 GB, 5 s, no limits
    const TRestRawDAQMetadata defaults;
    EXPECT_EQ(defaults.GetMaxFileSizeBytes(), 1024u * 1024 * 1024);
    EXPECT_DOUBLE_EQ(defaults.GetUpdateRateSeconds(), 5.);
    EXPECT_DOUBLE_EQ(defaults.GetMaxTimeSeconds(), 0.);

    // An invalid maxFileSize (unknown unit, no number) throws in the configuration, as an unknown key
    EXPECT_THROW(TRestRawDAQMetadata("daq", YAML::Load("{maxFileSize: \"1TB\"}")), std::runtime_error);
    EXPECT_THROW(TRestRawDAQMetadata("daq", YAML::Load("{maxFileSize: \"MB\"}")), std::runtime_error);
    EXPECT_ANY_THROW(MetadataClassRegistry::Instance().Create(
        "daq", YAML::Load("class: TRestRawDAQMetadata\nmaxFileSiz: \"1GB\"")));
}

TEST(RawDAQSignalEvent, FEMsCopiedMovedAndStored) {
    // Two FEMs, each after its signals: FEM 0 (event count 4) with the signals 1 and 2, FEM 1 (event
    // without header, 0xFFFFFFFF) with the signal 80
    TRestRawDAQSignalEvent event, copied, moved, fromPlain, writer, reader, readerOfPlain;
    TRestRawSignalEvent plain, plainReader;
    event.SetID(4);
    event.AddSignal(1, std::vector<short>(512, 10));
    event.AddSignal(2, std::vector<short>(512, 20));
    event.AddFEM(0, 4, 123456789012ULL, 2);
    event.AddSignal(80, std::vector<short>(512, 30));
    event.AddFEM(1, 0xFFFFFFFF, 5, 1);
    EXPECT_TRUE(event.HasFEMInfo());
    ASSERT_EQ(event.GetNumberOfFEMs(), 2);
    EXPECT_EQ(event.GetFEMTimestamp(0), 123456789012ULL);
    EXPECT_EQ(event.GetFEMEventCount(1), 0xFFFFFFFFu);
    EXPECT_THROW(event.GetFEMID(2), std::out_of_range);
    // The FEM entries of an event: (id, event count, timestamp, signals)
    using FEMs = std::vector<std::tuple<int, unsigned int, unsigned long long, int>>;
    auto expectFEMs = [](const TRestRawDAQSignalEvent& e, const FEMs& expected) {
        ASSERT_EQ(e.GetNumberOfFEMs(), static_cast<int>(expected.size()));
        for (int n = 0; n < e.GetNumberOfFEMs(); n++) {
            EXPECT_EQ(std::make_tuple(e.GetFEMID(n), e.GetFEMEventCount(n), e.GetFEMTimestamp(n),
                                      e.GetFEMNSignals(n)),
                      expected[n])
                << n;
        }
    };
    const FEMs fems = {{0, 4, 123456789012ULL, 2}, {1, 0xFFFFFFFF, 5, 1}};

    // Copy: the signals and the FEMs, the source unchanged
    copied.CopyFrom(&event);
    EXPECT_EQ(copied.GetID(), 4);
    EXPECT_EQ(copied.GetNumberOfSignals(), 3);
    expectFEMs(copied, fems);
    expectFEMs(event, fems);
    // Move: the source left without signals and FEMs
    moved.MoveFrom(&event);
    EXPECT_EQ(moved.GetNumberOfSignals(), 3);
    expectFEMs(moved, fems);
    EXPECT_EQ(event.GetNumberOfSignals(), 0);
    EXPECT_EQ(event.GetNumberOfFEMs(), 0);
    EXPECT_FALSE(event.HasFEMInfo());
    // From and to a plain raw signal event: only the signals
    plain.CopyFrom(&copied);
    EXPECT_EQ(plain.GetNumberOfSignals(), 3);
    fromPlain.CopyFrom(&plain);
    EXPECT_EQ(fromPlain.GetNumberOfSignals(), 3);
    EXPECT_FALSE(fromPlain.HasFEMInfo());
    // An event with FEMs copied or moved from a plain event keeps none of its previous FEM entries
    TRestRawDAQSignalEvent withFEMs;
    withFEMs.CopyFrom(&copied);
    expectFEMs(withFEMs, fems);
    withFEMs.CopyFrom(&plain);
    EXPECT_EQ(withFEMs.GetNumberOfSignals(), 3);
    EXPECT_EQ(withFEMs.GetNumberOfFEMs(), 0);
    withFEMs.CopyFrom(&copied);
    TRestRawSignalEvent plainToMove;  // a copy of the plain event, which is written below
    plainToMove.CopyFrom(&plain);
    withFEMs.MoveFrom(&plainToMove);
    EXPECT_EQ(withFEMs.GetNumberOfSignals(), 3);
    EXPECT_EQ(withFEMs.GetNumberOfFEMs(), 0);
    EXPECT_FALSE(withFEMs.HasFEMInfo());
    // Initialize clears the FEMs
    copied.Initialize();
    EXPECT_EQ(copied.GetNumberOfFEMs(), 0);
    EXPECT_FALSE(copied.HasFEMInfo());

    // A tree with the FEM branches (the event 4, then the event 5 with one FEM) and a tree without them
    // (written by a plain raw signal event); the trees declared after the events that bind their branches
    TTree tree("daq", "daq");
    tree.SetDirectory(nullptr);
    writer.CreateBranches(&tree);
    writer.CopyFrom(&moved);
    tree.Fill();
    writer.Initialize();
    writer.SetID(5);
    writer.AddSignal(3, std::vector<short>(512, 40));
    writer.AddFEM(2, 5, 7, 1);
    tree.Fill();
    TTree plainTree("plain", "plain");
    plainTree.SetDirectory(nullptr);
    plain.CreateBranches(&plainTree);
    plainTree.Fill();

    reader.SetBranchAddresses(&tree);
    EXPECT_TRUE(reader.HasFEMInfo());
    ASSERT_GT(tree.GetEntry(0), 0);
    reader.RefreshViews();
    EXPECT_EQ(reader.GetID(), 4);
    ASSERT_EQ(reader.GetNumberOfSignals(), 3);
    EXPECT_EQ(reader.GetSignalByID(80).GetPoint(0), 30);
    expectFEMs(reader, fems);
    ASSERT_GT(tree.GetEntry(1), 0);
    reader.RefreshViews();
    EXPECT_EQ(reader.GetID(), 5);
    EXPECT_EQ(reader.GetNumberOfSignals(), 1);
    expectFEMs(reader, {{2, 5, 7, 1}});

    // The tree of the FEMs read as a plain raw signal event, which ignores their branches
    plainReader.SetBranchAddresses(&tree);
    ASSERT_GT(tree.GetEntry(0), 0);
    plainReader.RefreshViews();
    EXPECT_EQ(plainReader.GetNumberOfSignals(), 3);

    // A tree without the FEM branches: no FEM information
    readerOfPlain.SetBranchAddresses(&plainTree);
    EXPECT_FALSE(readerOfPlain.HasFEMInfo());
    ASSERT_GT(plainTree.GetEntry(0), 0);
    readerOfPlain.RefreshViews();
    EXPECT_EQ(readerOfPlain.GetNumberOfSignals(), 3);
    EXPECT_EQ(readerOfPlain.GetNumberOfFEMs(), 0);
}
