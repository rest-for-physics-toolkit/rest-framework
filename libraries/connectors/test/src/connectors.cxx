/// Unit tests of libraries/connectors (GoogleTest, BUILD_TESTING): the conversions between raw signals,
/// detector signals, hits and tracks on events built in memory, with the processes configured from YAML
/// strings and without readout (the readout is optional in these processes). The observables are read from
/// an analysis tree in memory bound to a TRestRun without files (TRestRun::fOutputAnalysisTree). The
/// histograms of the DAQ viewer (TRestDAQMonitor, without its window) with a configuration file and a
/// Micromegas readout written in the work directory, drawn in a canvas in batch mode.

#include <TCanvas.h>
#include <TFile.h>
#include <TGraph.h>
#include <TH1.h>
#include <TH2.h>
#include <THStack.h>
#include <TROOT.h>
#include <TRestDAQMonitor.h>
#include <TRestDetectorHitsEvent.h>
#include <TRestDetectorHitsToTrackProcess.h>
#include <TRestDetectorSignalEvent.h>
#include <TRestDetectorSignalToRawSignalProcess.h>
#include <TRestMicromegasReadout.h>
#include <TRestRawSignalEvent.h>
#include <TRestRawToDetectorSignalProcess.h>
#include <TRestRun.h>
#include <TRestTrackEvent.h>
#include <TTree.h>
#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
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

/// Alternating baseline 250 (+-1) with a triangular pulse of height 1000 at bin 200 (bins 181-219)
std::vector<short> TrianglePulse(int n = 512) {
    std::vector<short> s(n);
    for (int b = 0; b < n; b++) s[b] = static_cast<short>(250 + (b % 2 == 0 ? 1 : -1));
    for (int b = 181; b <= 219; b++) s[b] = static_cast<short>(250 + 1000 - 50 * std::abs(b - 200));
    return s;
}

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

}  // namespace

// ---------------------------------------------------------------------------------------------------------
// TRestRawToDetectorSignalProcess
// ---------------------------------------------------------------------------------------------------------

TEST(RawToDetectorSignal, PointsOverThresholdWithoutZeroSuppression) {
    auto process = MakeProcess<TRestRawToDetectorSignalProcess>(
        "rawToSignal",
        "sampling: 0.5\ntriggerStarts: 1\ngain: 2\nthreshold: 0.1\n"
        "observables: [NSignalsRejected, SignalsID, SignalsMaxAmplitude]");
    EXPECT_EQ(process->GetInputEvent(), "TRestRawSignalEvent");
    EXPECT_EQ(process->GetOutputEvent(), "TRestDetectorSignalEvent");
    ObservableRun obs;
    obs.Init(*process);

    TRestRawSignalEvent input;
    input.SetID(7);
    input.AddSignal(3, {0, 5, 0, 10});
    input.AddSignal(4, {0, 0, 0, 0});  // no points: rejected
    TRestDetectorSignalEvent output;

    ASSERT_TRUE(process->ProcessEvent(input, output));
    EXPECT_EQ(output.GetID(), 7);
    ASSERT_EQ(output.GetNumberOfSignals(), 1);
    const auto& signal = output.GetSignal(0);
    EXPECT_EQ(signal.GetSignalID(), 3);
    ASSERT_EQ(signal.GetNPoints(), 2);
    EXPECT_DOUBLE_EQ(signal.GetPoint(0).first, 1.5);
    EXPECT_DOUBLE_EQ(signal.GetPoint(0).second, 10);
    EXPECT_DOUBLE_EQ(signal.GetPoint(1).first, 2.5);
    EXPECT_DOUBLE_EQ(signal.GetPoint(1).second, 20);

    EXPECT_EQ(obs.Get<int>("rawToSignal_NSignalsRejected"), 1);
    EXPECT_EQ(obs.Get<std::vector<int>>("rawToSignal_SignalsID"), (std::vector<int>{3}));
    EXPECT_EQ(obs.Get<std::vector<double>>("rawToSignal_SignalsMaxAmplitude"), (std::vector<double>{20}));
}

TEST(RawToDetectorSignal, ZeroSuppression) {
    auto process = MakeProcess<TRestRawToDetectorSignalProcess>(
        "rawToSignal",
        "sampling: 1\nzeroSuppression: true\nbaselineRange: [5, 55]\nintegralRange: [100, 500]\n"
        "pointsThreshold: 3\nsignalThreshold: 5\npointsOverThreshold: 5\n");
    process->Initialize();

    TRestRawSignalEvent input;
    input.AddSignal(1, TrianglePulse());
    TRestDetectorSignalEvent output;

    ASSERT_TRUE(process->ProcessEvent(input, output));
    ASSERT_EQ(output.GetNumberOfSignals(), 1);
    const auto points = output.GetSignal(0).GetPointsVector();
    // Only the pulse (bins 181-219), with the baseline subtracted
    ASSERT_EQ(points.size(), 39u);
    EXPECT_DOUBLE_EQ(points.front().first, 181);
    EXPECT_NEAR(points.front().second, 50, 1e-6);
    EXPECT_DOUBLE_EQ(points[19].first, 200);
    EXPECT_NEAR(points[19].second, 1000, 1e-6);
    EXPECT_DOUBLE_EQ(points.back().first, 219);
}

TEST(RawToDetectorSignal, RejectsEventWithoutPoints) {
    auto process = MakeProcess<TRestRawToDetectorSignalProcess>("rawToSignal", "threshold: 100");
    process->Initialize();

    TRestRawSignalEvent input;
    input.AddSignal(1, {10, 20, 30});
    TRestDetectorSignalEvent output;
    EXPECT_FALSE(process->ProcessEvent(input, output));
    EXPECT_EQ(output.GetNumberOfSignals(), 0);

    // keepEmptyEvents: the event is kept, without signals
    auto keep =
        MakeProcess<TRestRawToDetectorSignalProcess>("rawToSignal", "threshold: 100\nkeepEmptyEvents: true");
    keep->Initialize();
    TRestDetectorSignalEvent kept;
    EXPECT_TRUE(keep->ProcessEvent(input, kept));
    EXPECT_EQ(kept.GetNumberOfSignals(), 0);
}

TEST(RawToDetectorSignal, PhysicalIDNeedsReadout) {
    auto process =
        MakeProcess<TRestRawToDetectorSignalProcess>("rawToSignal", "observables: [SignalsPhysicalID]");
    ObservableRun obs;
    EXPECT_THROW(obs.Init(*process), std::runtime_error);
}

// ---------------------------------------------------------------------------------------------------------
// TRestDetectorSignalToRawSignalProcess
// ---------------------------------------------------------------------------------------------------------

namespace {
/// Signal 7 with charges 10 at 1.0 us, 5 at 1.1 us and 20 at 2.0 us (the events are not copied: their
/// views point to their own storage)
void FillChargeEvent(TRestDetectorSignalEvent& event) {
    event.SetID(5);
    event.AddSignal(7, std::vector<double>{1.0, 1.1, 2.0}, std::vector<double>{10, 5, 20});
}
}  // namespace

TEST(DetectorSignalToRaw, IntegrateWithFixedTrigger) {
    auto process = MakeProcess<TRestDetectorSignalToRawSignalProcess>(
        "signalToRaw",
        "sampling: 0.25\nnPoints: 32\nmode: integrate\ntriggerMode: fixed\ntriggerFixedStartTime: 0\n"
        "gain: 2\noffset: 100\nobservables: [TriggerTime, NSaturatedSignals]");
    EXPECT_EQ(process->GetInputEvent(), "TRestDetectorSignalEvent");
    EXPECT_EQ(process->GetOutputEvent(), "TRestRawSignalEvent");
    ObservableRun obs;
    obs.Init(*process);

    TRestDetectorSignalEvent input;
    FillChargeEvent(input);
    TRestRawSignalEvent output;
    ASSERT_TRUE(process->ProcessEvent(input, output));
    EXPECT_EQ(output.GetID(), 5);
    ASSERT_EQ(output.GetNumberOfSignals(), 1);
    EXPECT_EQ(output.GetSignal(0).GetSignalID(), 7);
    const auto data = output.GetSignal(0).GetData();
    ASSERT_EQ(data.size(), 32u);
    for (int b = 0; b < 32; b++) {
        // 1.0 and 1.1 us in the bin 4 [1.0, 1.25), 2.0 us in the bin 8
        const short expected = b == 4 ? 100 + 2 * 15 : b == 8 ? 100 + 2 * 20 : 100;
        EXPECT_EQ(data[b], expected) << "bin " << b;
    }
    EXPECT_DOUBLE_EQ(obs.Get<double>("signalToRaw_TriggerTime"), 0);
    EXPECT_EQ(obs.Get<int>("signalToRaw_NSaturatedSignals"), 0);
}

TEST(DetectorSignalToRaw, FirstDepositTriggerWithDelay) {
    auto process = MakeProcess<TRestDetectorSignalToRawSignalProcess>(
        "signalToRaw",
        "sampling: 0.25\nnPoints: 32\ntriggerMode: firstDeposit\ntriggerDelay: 1\n"
        "observables: [TriggerTime]");
    ObservableRun obs;
    obs.Init(*process);

    TRestDetectorSignalEvent input;
    FillChargeEvent(input);
    TRestRawSignalEvent output;
    ASSERT_TRUE(process->ProcessEvent(input, output));
    // Trigger at the first deposit (1.0 us), the window starts 1 us before it
    EXPECT_DOUBLE_EQ(obs.Get<double>("signalToRaw_TriggerTime"), 1.0);
    const auto data = output.GetSignal(0).GetData();
    EXPECT_EQ(data[4], 15);
    EXPECT_EQ(data[8], 20);
    EXPECT_EQ(data[0], 0);
}

TEST(DetectorSignalToRaw, SaturationAtMaxValue) {
    auto process = MakeProcess<TRestDetectorSignalToRawSignalProcess>(
        "signalToRaw",
        "sampling: 0.25\nnPoints: 32\ntriggerMode: fixed\ngain: 10\nmaxValue: 120\n"
        "observables: [NSaturatedSignals]");
    ObservableRun obs;
    obs.Init(*process);

    TRestDetectorSignalEvent input;
    FillChargeEvent(input);
    input.AddSignal(8, std::vector<double>{3.0}, std::vector<double>{1});  // 10 ADC, not saturated
    TRestRawSignalEvent output;
    ASSERT_TRUE(process->ProcessEvent(input, output));
    EXPECT_EQ(obs.Get<int>("signalToRaw_NSaturatedSignals"), 1);
    EXPECT_EQ(output.GetSignalByID(7).GetPoint(4), 120);  // 150 clipped
    EXPECT_EQ(output.GetSignalByID(7).GetPoint(8), 120);  // 200 clipped
    EXPECT_EQ(output.GetSignalByID(8).GetPoint(12), 10);
}

TEST(DetectorSignalToRaw, SampleModeInterpolates) {
    auto process = MakeProcess<TRestDetectorSignalToRawSignalProcess>(
        "signalToRaw", "sampling: 0.25\nnPoints: 16\nmode: Sample\ntriggerMode: fixed");
    EXPECT_EQ(process->fMode, "sample");  // normalized option
    process->Initialize();

    TRestDetectorSignalEvent input;
    input.AddSignal(1, std::vector<double>{0.0, 1.0, 2.0}, std::vector<double>{0, 100, 0});
    TRestRawSignalEvent output;
    ASSERT_TRUE(process->ProcessEvent(input, output));
    const auto data = output.GetSignal(0).GetData();
    EXPECT_EQ(data[0], 0);
    EXPECT_EQ(data[1], 25);
    EXPECT_EQ(data[2], 50);
    EXPECT_EQ(data[4], 100);
    EXPECT_EQ(data[6], 50);
    EXPECT_EQ(data[8], 0);
    EXPECT_EQ(data[12], 0);  // after the last point
}

TEST(DetectorSignalToRaw, CalibrationRange) {
    // Energy 0 at the middle of the ADC range, 10 at its maximum
    auto process = MakeProcess<TRestDetectorSignalToRawSignalProcess>(
        "signalToRaw",
        "sampling: 1\nnPoints: 4\ntriggerMode: fixed\ncalibrationEnergy: [0, 10]\n"
        "calibrationRange: [0.5, 1]");
    process->Initialize();

    TRestDetectorSignalEvent input;
    input.AddSignal(1, std::vector<double>{1.5}, std::vector<double>{10});
    TRestRawSignalEvent output;
    ASSERT_TRUE(process->ProcessEvent(input, output));
    const auto data = output.GetSignal(0).GetData();
    // offset -32768 + 0.5 * 65535 = -0.5, rounded away from zero
    EXPECT_EQ(data[0], -1);
    EXPECT_EQ(data[1], 32767);
}

TEST(DetectorSignalToRaw, InvalidConfigurationThrows) {
    // sampling is mandatory
    auto noSampling = MakeProcess<TRestDetectorSignalToRawSignalProcess>("signalToRaw", "nPoints: 512");
    EXPECT_THROW(noSampling->Initialize(), std::runtime_error);

    auto observableWithoutMode = MakeProcess<TRestDetectorSignalToRawSignalProcess>(
        "signalToRaw", "sampling: 0.1\ntriggerObservable: g4Ana_gas_FirstHitTime");
    EXPECT_THROW(observableWithoutMode->Initialize(), std::runtime_error);

    auto noThreshold = MakeProcess<TRestDetectorSignalToRawSignalProcess>(
        "signalToRaw", "sampling: 0.1\ntriggerMode: integralThreshold");
    EXPECT_THROW(noThreshold->Initialize(), std::runtime_error);

    EXPECT_ANY_THROW(
        MakeProcess<TRestDetectorSignalToRawSignalProcess>("signalToRaw", "sampling: 0.1\nmode: average"));
}

TEST(DetectorSignalToRaw, RejectsEventWithoutSignalsOrTrigger) {
    auto process = MakeProcess<TRestDetectorSignalToRawSignalProcess>(
        "signalToRaw", "sampling: 0.1\ntriggerMode: integralThreshold\nintegralThreshold: 100");
    process->Initialize();

    TRestDetectorSignalEvent empty;
    TRestRawSignalEvent output;
    EXPECT_FALSE(process->ProcessEvent(empty, output));

    // Charge 35 in total, below the threshold 100
    TRestDetectorSignalEvent lowCharge;
    FillChargeEvent(lowCharge);
    EXPECT_FALSE(process->ProcessEvent(lowCharge, output));
}

TEST(DetectorSignalToRaw, RoundTripWithRawToDetectorSignal) {
    auto toRaw = MakeProcess<TRestDetectorSignalToRawSignalProcess>(
        "signalToRaw", "sampling: 0.25\nnPoints: 32\ntriggerMode: fixed");
    toRaw->Initialize();
    auto back = MakeProcess<TRestRawToDetectorSignalProcess>("rawToSignal", "sampling: 0.25\nthreshold: 0.5");
    back->Initialize();

    TRestDetectorSignalEvent input;
    input.AddSignal(2, std::vector<double>{1.0, 2.0}, std::vector<double>{10, 20});
    TRestRawSignalEvent raw;
    ASSERT_TRUE(toRaw->ProcessEvent(input, raw));
    TRestDetectorSignalEvent output;
    ASSERT_TRUE(back->ProcessEvent(raw, output));

    ASSERT_EQ(output.GetNumberOfSignals(), 1);
    EXPECT_EQ(output.GetSignal(0).GetSignalID(), 2);
    EXPECT_EQ(output.GetSignal(0).GetTime(), (std::vector<double>{1.0, 2.0}));
    EXPECT_EQ(output.GetSignal(0).GetCharge(), (std::vector<double>{10, 20}));
}

// ---------------------------------------------------------------------------------------------------------
// TRestDetectorHitsToTrackProcess
// ---------------------------------------------------------------------------------------------------------

namespace {
/// Two groups of XYZ hits: three at x = 0, 1, 2 (energies 1, 2, 3) and two at x = 20, 21 (energies 5, 5)
void FillTwoClusters(TRestDetectorHitsEvent& event) {
    event.SetID(9);
    event.AddHit(0, 0, 0, 1);
    event.AddHit(20, 0, 0, 5);
    event.AddHit(1, 0, 0, 2);
    event.AddHit(21, 0, 0, 5);
    event.AddHit(2, 0, 0, 3);
}
}  // namespace

TEST(HitsToTrack, GroupsHitsByDistance) {
    auto process = MakeProcess<TRestDetectorHitsToTrackProcess>("hitsToTrack", "clusterDistance: 3");
    EXPECT_EQ(process->GetInputEvent(), "TRestDetectorHitsEvent");
    EXPECT_EQ(process->GetOutputEvent(), "TRestTrackEvent");
    process->Initialize();

    TRestDetectorHitsEvent input;
    FillTwoClusters(input);
    TRestTrackEvent output;
    ASSERT_TRUE(process->ProcessEvent(input, output));
    EXPECT_EQ(output.GetID(), 9);
    ASSERT_EQ(output.GetNumberOfTracks(), 2);
    // Tracks in the order of their first hit
    EXPECT_EQ(output.GetNumberOfHits(0), 3);
    EXPECT_NEAR(output.GetTrackEnergy(0), 6, 1e-5);
    EXPECT_EQ(output.GetNumberOfHits(1), 2);
    EXPECT_NEAR(output.GetTrackEnergy(1), 10, 1e-5);
    EXPECT_NEAR(output.GetEnergy(), 16, 1e-5);
    EXPECT_EQ(output.GetTotalHits(), 5);
    EXPECT_TRUE(output.isXYZ());

    // A larger distance joins everything
    auto joined = MakeProcess<TRestDetectorHitsToTrackProcess>("hitsToTrack", "clusterDistance: 20");
    joined->Initialize();
    TRestTrackEvent oneTrack;
    ASSERT_TRUE(joined->ProcessEvent(input, oneTrack));
    ASSERT_EQ(oneTrack.GetNumberOfTracks(), 1);
    EXPECT_EQ(oneTrack.GetNumberOfHits(0), 5);
}

TEST(HitsToTrack, ProjectionsGiveSeparateTracks) {
    auto process = MakeProcess<TRestDetectorHitsToTrackProcess>("hitsToTrack", "clusterDistance: 3");
    process->Initialize();

    TRestDetectorHitsEvent input;
    input.AddHit(0, kNaN, 0, 1, 0, TRestHitsData::XZ);
    input.AddHit(1, kNaN, 0, 1, 0, TRestHitsData::XZ);
    input.AddHit(kNaN, 0, 0, 2, 0, TRestHitsData::YZ);
    input.AddHit(kNaN, 1, 0, 2, 0, TRestHitsData::YZ);
    TRestTrackEvent output;

    ASSERT_TRUE(process->ProcessEvent(input, output));
    ASSERT_EQ(output.GetNumberOfTracks(), 2);
    // The hits of each type separately, XZ (type 10) before YZ (type 15)
    EXPECT_TRUE(output.isXZ(0));
    EXPECT_TRUE(output.isYZ(1));
    EXPECT_NEAR(output.GetTrackEnergy(0), 2, 1e-5);
    EXPECT_NEAR(output.GetTrackEnergy(1), 4, 1e-5);
    EXPECT_EQ(output.GetNumberOfTracks("X"), 1);
    EXPECT_EQ(output.GetNumberOfTracks("Y"), 1);
}

TEST(HitsToTrack, AttachesIsolatedLowEnergyHits) {
    TRestDetectorHitsEvent input;
    FillTwoClusters(input);
    input.AddHit(5.5, 0, 0, 0.1);  // 3.5 mm from the first group: isolated with clusterDistance 3

    auto without = MakeProcess<TRestDetectorHitsToTrackProcess>("hitsToTrack", "clusterDistance: 3");
    without->Initialize();
    TRestTrackEvent separate;
    ASSERT_TRUE(without->ProcessEvent(input, separate));
    EXPECT_EQ(separate.GetNumberOfTracks(), 3);

    auto with = MakeProcess<TRestDetectorHitsToTrackProcess>(
        "hitsToTrack", "clusterDistance: 3\nattachEnergy: 1\nattachDistance: [4, 4, 10]");
    with->Initialize();
    TRestTrackEvent attached;
    ASSERT_TRUE(with->ProcessEvent(input, attached));
    ASSERT_EQ(attached.GetNumberOfTracks(), 2);
    EXPECT_EQ(attached.GetNumberOfHits(0), 4);
    EXPECT_NEAR(attached.GetTrackEnergy(0), 6.1, 1e-5);
    EXPECT_EQ(attached.GetNumberOfHits(1), 2);
    with->EndProcess();
}

TEST(HitsToTrack, EmptyEventAndInvalidConfiguration) {
    auto process = MakeProcess<TRestDetectorHitsToTrackProcess>("hitsToTrack", "clusterDistance: 3");
    process->Initialize();
    TRestDetectorHitsEvent empty;
    TRestTrackEvent output;
    EXPECT_FALSE(process->ProcessEvent(empty, output));
    EXPECT_EQ(output.GetNumberOfTracks(), 0);

    auto negative = MakeProcess<TRestDetectorHitsToTrackProcess>(
        "hitsToTrack", "attachEnergy: 1\nattachDistance: [-1, 3, 10]");
    EXPECT_THROW(negative->Initialize(), std::runtime_error);
}

// ---------------------------------------------------------------------------------------------------------
// TRestDAQMonitor (the histograms of TRestDAQViewer, whose window needs a display)
// ---------------------------------------------------------------------------------------------------------

namespace {
/// File of the work directory for the current test (ctest runs the tests in parallel)
std::string WorkFile(const std::string& name) {
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    return std::string(TESTS_WORK_DIR) + "/" + test->test_suite_name() + "_" + test->name() + "_" + name;
}

/// Micromegas readout with 4 X strips (physical IDs 4-7, x = -2.5, -1.5, -0.5, 0.5 mm) and 4 Y strips
/// (physical IDs 0-3, y = -1.125, -0.125, 0.875, 1.875 mm) of pitch 1 mm, DAQ channel 100 + physical ID,
/// exported to a ROOT file with the decoding "dec"; a configuration file with the readout, the pulse
/// parameters (pointsOverThreshold 4) and the parameters given, the files named with the tag. Returns the
/// configuration file.
std::string WriteMonitorConfig(const std::string& tag, const std::string& parameters) {
    const std::string decodingFile = WorkFile(tag + ".dec");
    {
        std::ofstream out(decodingFile);
        out << "# daqChannel physicalID\n";
        for (int physicalID = 0; physicalID < 8; physicalID++)
            out << 100 + physicalID << " " << physicalID << "\n";
    }
    const std::string readoutFile = WorkFile(tag + ".root");
    {
        TRestMicromegasReadout readout(
            "mm", YAML::Load("class: TRestMicromegasReadout\nname: mm\ndecodingFile: \"" + decodingFile +
                             "\"\nreadoutParameters: {nChannels: 4, pitch: 1 mm, thickness: 0.1 mm, "
                             "gasThickness: 50 mm, normal: [0, 0, 1]}\n"));
        readout.BuildGeometry();
        std::unique_ptr<TFile> file(TFile::Open(readoutFile.c_str(), "RECREATE"));
        if (!readout.Export(file.get(), "mm", "dec")) throw std::runtime_error("readout not exported");
        file->Close();
    }
    const std::string configFile = WorkFile(tag + ".yaml");
    std::ofstream out(configFile);
    out << "parameters:\n"
        << parameters << "\n"
        << "manager:\n"
        << "  readouts:\n"
        << "    class: TRestDetectorReadoutManager\n"
        << "    readouts:\n"
        << "      - {instanceName: mm, decodingName: dec, inputFileName: \"" << readoutFile << "\"}\n"
        << "  analysis:\n"
        << "    class: TRestRawSignalAnalysisProcess\n"
        << "    pointsOverThreshold: 4\n";
    return configFile;
}

/// Samples of an event with the given pulses one after the other, and the offset of each one
void AddPulse(const std::vector<short>& pulse, std::vector<short>& samples, std::vector<int>& offsets) {
    offsets.push_back(samples.size());
    samples.insert(samples.end(), pulse.begin(), pulse.end());
}
}  // namespace

TEST(DAQMonitor, WithoutConfiguration) {
    gROOT->SetBatch(true);
    TRestDAQMonitor monitor;
    ASSERT_EQ(monitor.GetViews().size(), 1u);
    EXPECT_EQ(monitor.GetViews()[0].name, "All signals");
    EXPECT_EQ(monitor.GetViews()[0].hitmap, nullptr);
    EXPECT_EQ(monitor.GetViewOfSignal(12345), 0);  // every signal in the single view
    EXPECT_TRUE(monitor.DrawsAllPulses());
    EXPECT_EQ(monitor.GetPulseParameters().fPointsOverThreshold, 5);  // default of the process

    // The amplitude of a signal (maxOption tripleMaxAverage: (1250 + 1200 + 1200) / 3 - baseline 250), 0
    // for a flat one (noise)
    const auto pulse = TrianglePulse();
    const double amplitude = 2900. / 3;
    EXPECT_NEAR(monitor.GetAmplitude(pulse), amplitude, 1e-6);
    const std::vector<short> flat(512, 250);
    EXPECT_DOUBLE_EQ(monitor.GetAmplitude(flat), 0);

    // An event: the sum of the amplitudes in the spectrum, every pulse drawn (also the flat one); the last
    // signal has no samples (its offset is the end) and is skipped
    std::vector<short> samples;
    std::vector<int> offsets;
    AddPulse(pulse, samples, offsets);
    AddPulse(pulse, samples, offsets);
    AddPulse(flat, samples, offsets);
    offsets.push_back(samples.size());
    monitor.AddEvent(3, {10, 20, 30, 40}, samples, offsets, true);
    const auto& view = monitor.GetViews()[0];
    EXPECT_EQ(view.spectrum->GetEntries(), 1);
    EXPECT_NEAR(view.spectrum->GetMean(), 2 * amplitude, 1e-6);
    ASSERT_NE(view.pulses, nullptr);
    EXPECT_EQ(view.pulses->GetNhists(), 3);
    EXPECT_STREQ(view.pulses->GetTitle(), "All signals, event 3");

    // Not drawn: the histograms filled, the signals drawn kept
    monitor.AddEvent(4, {10}, std::vector<short>(pulse), {0}, false);
    EXPECT_EQ(view.spectrum->GetEntries(), 2);
    EXPECT_EQ(view.pulses->GetNhists(), 3);
    monitor.ClearEvent();
    EXPECT_EQ(view.pulses, nullptr);

    // Canvas: a column for the view and one for the rate, three rows
    TCanvas canvas("monitorTest", "monitorTest", 800, 600);
    monitor.DivideCanvas(&canvas);
    monitor.Draw(&canvas);
    size_t nPads = 0;
    for (auto* object : *canvas.GetListOfPrimitives()) nPads += object->InheritsFrom(TVirtualPad::Class());
    EXPECT_EQ(nPads, 6u);
    EXPECT_NE(canvas.GetPad(1)->GetListOfPrimitives()->FindObject(view.spectrum), nullptr);

    monitor.Reset();
    EXPECT_EQ(view.spectrum->GetEntries(), 0);
}

TEST(DAQMonitor, ReadoutHitMapAndSpectrum) {
    TRestDAQMonitor monitor;
    monitor.LoadConfig(
        WriteMonitorConfig("valid", "  spectrumBins: 50\n  spectrumMax: 5000\n  drawAllPulses: false"));
    EXPECT_EQ(monitor.GetPulseParameters().fPointsOverThreshold, 4);
    EXPECT_FALSE(monitor.DrawsAllPulses());
    ASSERT_EQ(monitor.GetViews().size(), 1u);
    const auto& view = monitor.GetViews()[0];
    EXPECT_EQ(view.name, "mm");
    EXPECT_EQ(view.spectrum->GetNbinsX(), 50);
    EXPECT_DOUBLE_EQ(view.spectrum->GetXaxis()->GetXmax(), 5000);
    // Hit map of the strips: X and Y, a bin centred on each strip
    ASSERT_NE(view.hitmap, nullptr);
    EXPECT_EQ(view.stripAxes[0], 0);
    EXPECT_EQ(view.stripAxes[1], 1);
    EXPECT_EQ(view.hitmap->GetNbinsX(), 4);
    EXPECT_NEAR(view.hitmap->GetXaxis()->GetBinCenter(2), -1.5, 1e-6);
    EXPECT_NEAR(view.hitmap->GetYaxis()->GetBinCenter(1), -1.125, 1e-6);
    EXPECT_EQ(monitor.GetViewOfSignal(105), 0);
    EXPECT_EQ(monitor.GetViewOfSignal(99), -1);  // not in the decoding

    // The X strip at -1.5 mm and the Y strip at -1.125 mm, a flat channel (not drawn with drawAllPulses
    // false) and a channel of no readout (ignored)
    std::vector<short> samples;
    std::vector<int> offsets;
    AddPulse(TrianglePulse(), samples, offsets);
    AddPulse(TrianglePulse(), samples, offsets);
    AddPulse(std::vector<short>(512, 250), samples, offsets);
    AddPulse(TrianglePulse(), samples, offsets);
    monitor.AddEvent(1, {105, 100, 106, 99}, samples, offsets, true);
    EXPECT_EQ(view.hitmap->GetEntries(), 1);
    EXPECT_DOUBLE_EQ(view.hitmap->GetBinContent(view.hitmap->FindBin(-1.5, -1.125)), 1);
    EXPECT_NEAR(view.spectrum->GetMean(), 2900. / 3 * 2, 1e-6);
    ASSERT_NE(view.pulses, nullptr);
    EXPECT_EQ(view.pulses->GetNhists(), 2);

    // Only the strips of one axis: no position
    monitor.AddEvent(2, {105}, TrianglePulse(), {0}, false);
    EXPECT_EQ(view.hitmap->GetEntries(), 1);
    EXPECT_EQ(view.spectrum->GetEntries(), 2);

    // A configuration not valid (a readout spectrum with max <= min) changes nothing
    const std::string wrong = WriteMonitorConfig("wrong", "  spectrumMax_mm: -1");
    EXPECT_THROW(monitor.LoadConfig(wrong), std::runtime_error);
    EXPECT_THROW(monitor.LoadConfig(WorkFile("missing.yaml")), std::runtime_error);
    ASSERT_EQ(monitor.GetViews().size(), 1u);
    EXPECT_EQ(monitor.GetViews()[0].spectrum->GetEntries(), 2);
    EXPECT_NEAR(monitor.GetViews()[0].readout->GetPositionFromChannel(105).X(), -1.5, 1e-9);
}

TEST(DAQMonitor, Rate) {
    TRestDAQMonitor monitor;
    const TGraph* rate = monitor.GetRateGraph();
    // The first entry starts the rate, then a point every 10 entries at the mean time (the first one
    // replaces the start point)
    monitor.AddRatePoint(0, 100, 10);
    ASSERT_EQ(rate->GetN(), 1);
    EXPECT_DOUBLE_EQ(rate->GetPointY(0), 0);
    monitor.AddRatePoint(5, 103, 10);
    monitor.AddRatePoint(10, 110, 10);
    ASSERT_EQ(rate->GetN(), 1);
    EXPECT_DOUBLE_EQ(rate->GetPointX(0), 105);
    EXPECT_DOUBLE_EQ(rate->GetPointY(0), 1);
    monitor.AddRatePoint(20, 115, 10);
    ASSERT_EQ(rate->GetN(), 2);
    EXPECT_DOUBLE_EQ(rate->GetPointX(1), 112.5);
    EXPECT_DOUBLE_EQ(rate->GetPointY(1), 2);

    monitor.Reset();
    EXPECT_EQ(rate->GetN(), 1);
}

TEST(DAQMonitor, RunFiles) {
    int run = -1, subrun = -1;
    EXPECT_TRUE(TRestDAQMonitor::ParseRunSubrun("/data/Run00012_Test_AlphaCAMM_003.root", run, subrun));
    EXPECT_EQ(run, 12);
    EXPECT_EQ(subrun, 3);
    EXPECT_FALSE(TRestDAQMonitor::ParseRunSubrun("other.root", run, subrun));
    EXPECT_EQ(run, 12);

    const std::vector<std::string> files = {"Run00012_Test_000.root", "Run00012_Test_001.root",
                                            "Run00013_Test_000.root", "other.root"};
    // The next subrun first, then the next run, nothing after the last one
    auto next = TRestDAQMonitor::FindNextFile(files, 12, 0, 1);
    EXPECT_EQ(next.name, "Run00012_Test_001.root");
    EXPECT_TRUE(next.subrun);
    next = TRestDAQMonitor::FindNextFile(files, 12, 1, 1);
    EXPECT_EQ(next.name, "Run00013_Test_000.root");
    EXPECT_FALSE(next.subrun);
    EXPECT_TRUE(TRestDAQMonitor::FindNextFile(files, 13, 0, 1).name.empty());
    // Offset 0: the current run from its first subrun
    next = TRestDAQMonitor::FindNextFile(files, 12, 1, 0);
    EXPECT_EQ(next.name, "Run00012_Test_000.root");
    EXPECT_FALSE(next.subrun);

    // restDAQ numbers the subruns from 1: the first subrun of a run is the lowest one present
    const std::vector<std::string> fromOne = {"Run00014_Test_002.root", "Run00014_Test_001.root",
                                              "Run00014_Test_001.log"};
    next = TRestDAQMonitor::FindNextFile(fromOne, 13, 1, 1);
    EXPECT_EQ(next.name, "Run00014_Test_001.root");
    EXPECT_FALSE(next.subrun);
    next = TRestDAQMonitor::FindNextFile(fromOne, 14, 1, 1);
    EXPECT_EQ(next.name, "Run00014_Test_002.root");
    EXPECT_TRUE(next.subrun);
}
