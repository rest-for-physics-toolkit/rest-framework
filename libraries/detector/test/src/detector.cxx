/// Unit tests of the detector library (GoogleTest, BUILD_TESTING): the hits and signal events, a Micromegas
/// readout built in memory (with a decoding file written in the work directory) and its export/import, a
/// GDML readout of a small geometry (also exported and loaded by a readout manager), the medium with fixed
/// transport parameters or a gain table, a drift response built by hand, and the hits and signal processes
/// fed with events built by hand (also the photosensor response). The events are also drawn (DrawEvent) in
/// a canvas in batch mode.
/// The processes that need a readout or a medium get them from a TRestManager created from a YAML string,
/// with the readout added to its TRestDetectorReadoutManager; the observables are read from an in-memory
/// analysis tree given to the process through a TRestRun.

#include <TCanvas.h>
#include <TFile.h>
#include <TGeoManager.h>
#include <TGeoNode.h>
#include <TGraph.h>
#include <TH1.h>
#include <TH2D.h>
#include <TMultiGraph.h>
#include <TObjString.h>
#include <TPad.h>
#include <TPolyMarker3D.h>
#include <TROOT.h>
#include <TRandom3.h>
#include <TRestDataSet.h>
#include <TRestDataSetChannelGain.h>
#include <TRestDataSetGainMap.h>
#include <TRestDataSetTardis.h>
#include <TRestDetectorAmplificationResponse.h>
#include <TRestDetectorAvalancheProcess.h>
#include <TRestDetectorDriftResponse.h>
#include <TRestDetectorHitsAnalysisProcess.h>
#include <TRestDetectorHitsDriftProcess.h>
#include <TRestDetectorHitsEvent.h>
#include <TRestDetectorHitsSmearingProcess.h>
#include <TRestDetectorHitsTimeProjectionProcess.h>
#include <TRestDetectorHitsToSignalProcess.h>
#include <TRestDetectorHitsTransformationProcess.h>
#include <TRestDetectorMedium.h>
#include <TRestDetectorPhotosensorProcess.h>
#include <TRestDetectorReadoutManager.h>
#include <TRestDetectorSignalEvent.h>
#include <TRestDetectorSignalPeaksFinderProcess.h>
#include <TRestDetectorSignalRecoveryProcess.h>
#include <TRestDetectorSignalShapingProcess.h>
#include <TRestDetectorSignalToHitsProcess.h>
#include <TRestDetectorTransportManager.h>
#include <TRestGDMLReadout.h>
#include <TRestManager.h>
#include <TRestMicromegasReadout.h>
#include <TRestRun.h>
#include <TTree.h>
#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using ROOT::Math::XYZVector;

namespace {

const double kNaN = std::numeric_limits<double>::quiet_NaN();
using HitType = TRestHitsData::REST_HitType;

/// Analysis tree in memory (no file) given to the processes through a TRestRun, to read their observables
struct AnalysisTree {
    TRestRun run;
    std::unique_ptr<TTree> tree;

    AnalysisTree() : tree(std::make_unique<TTree>("AnalysisTree", "AnalysisTree")) {
        tree->SetDirectory(nullptr);
        run.SetOutputAnalysisTree(tree.get());
    }
    ~AnalysisTree() { run.SetOutputAnalysisTree(nullptr); }

    /// Current value of the observable processName_name
    template <typename T>
    T Get(const std::string& name) const {
        return run.GetObservable<T>(name);
    }
};

// --- Micromegas readout of the tests: 4 X strips and 4 Y strips of pitch 1 mm, plane at z = 0, normal +Z,
// drift volume of 50 mm. DAQ channel = 100 + physical ID (Y strips 0-3, X strips 4-7) ---
constexpr int kNChannels = 4;
constexpr double kPitch = 1;
constexpr double kThickness = 0.1;
constexpr double kGasThickness = 50;

int DaqID(int physicalID) { return 100 + physicalID; }
/// DAQ channel of the X strip n (physical ID nChannels + n) and of the Y strip n (physical ID n)
int XStrip(int n) { return DaqID(kNChannels + n); }
int YStrip(int n) { return DaqID(n); }
/// X of the X strip n and Y of the Y strip n (GetPositionFromChannel): centred at positionRelative (0)
double XStripPosition(int n) { return (n - (kNChannels - 1) / 2.) * kPitch; }
double YStripPosition(int n) { return (n - (kNChannels - 1) / 2.) * kPitch; }
/// Centre of the pixel nPix of the X strip n (half a pitch below the Y strip nPix) and of the Y strip n
/// (half a pitch after the X strip nPix), on the plane (z = 0)
XYZVector XStripPixel(int n, int nPix) { return {XStripPosition(n), YStripPosition(nPix) - kPitch / 2, 0}; }
XYZVector YStripPixel(int n, int nPix) { return {XStripPosition(nPix) + kPitch / 2, YStripPosition(n), 0}; }

/// Decoding file of the readout in the work directory, one per test (ctest runs them in parallel)
std::string WriteDecoding(int nChannels = kNChannels) {
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    const std::string path =
        std::string(TESTS_WORK_DIR) + "/readout_" + test->test_suite_name() + "_" + test->name() + ".dec";
    std::ofstream out(path);
    out << "# daqChannel physicalID\n";
    for (int physicalID = 0; physicalID < 2 * nChannels; physicalID++) {
        out << DaqID(physicalID) << "\t" << physicalID << "\n";
    }
    return path;
}

YAML::Node ReadoutNode(const std::string& normal = "[0, 0, 1]", int nChannels = kNChannels) {
    return YAML::Load(
        "class: TRestMicromegasReadout\n"
        "name: mmTest\n"
        "decodingFile: \"" +
        WriteDecoding(nChannels) +
        "\"\n"
        "readoutParameters:\n"
        "  nChannels: " +
        std::to_string(nChannels) +
        "\n"
        "  pitch: 1 mm\n"
        "  thickness: 0.1 mm\n"
        "  gasThickness: 50 mm\n"
        "  normal: " +
        normal + "\n");
}

std::unique_ptr<TRestMicromegasReadout> BuildReadout(const std::string& normal = "[0, 0, 1]",
                                                     int nChannels = kNChannels) {
    auto readout = std::make_unique<TRestMicromegasReadout>("mmTest", ReadoutNode(normal, nChannels));
    readout->BuildGeometry();
    return readout;
}

/// Charge response with fixed transport parameters (no medium file)
const std::string kChargeNoDiffusion = "{wValue: 26.2 eV, fanoFactor: 0.2, driftVelocity: 10}";
const std::string kChargeDiffusion =
    "{wValue: 26.2 eV, fanoFactor: 0.2, driftVelocity: 10, longDiff: 0.03, transDiff: 0.04}";

/// A TRestManager with a TRestDetectorReadoutManager holding the readout of the tests and a medium
struct Detector {
    std::unique_ptr<TRestManager> manager;
    TRestDetectorReadoutManager* readouts = nullptr;
    TRestDetectorReadout* readout = nullptr;
};

/// A readout of nChannels strips per plane (DAQ channel = 100 + physical ID, X strips from nChannels)
Detector MakeDetector(const std::string& charge = kChargeNoDiffusion, int nChannels = kNChannels) {
    const YAML::Node node = YAML::Load(
        "class: TRestManager\n"
        "readouts:\n"
        "  class: TRestDetectorReadoutManager\n"
        "  readout: mmTest\n"
        "gas:\n"
        "  class: TRestDetectorMedium\n"
        "  name: ArIso\n"
        "  charge: " +
        charge + "\n");
    Detector detector;
    detector.manager = std::make_unique<TRestManager>("manager", node);
    detector.readouts = dynamic_cast<TRestDetectorReadoutManager*>(
        detector.manager->GetMetadataClass("TRestDetectorReadoutManager"));
    if (!detector.readouts) throw std::runtime_error("no TRestDetectorReadoutManager in the manager");
    auto readout = BuildReadout("[0, 0, 1]", nChannels);
    detector.readout = readout.get();
    detector.readouts->fReadoutMap["mmTest"] = readout.release();  // owned by the readout manager
    return detector;
}

double TotalEnergy(const TRestDetectorHitsEvent& event) { return event.GetTotalEnergy(); }

}  // namespace

// ============================================================================
// Events
// ============================================================================

TEST(DetectorHitsEvent, AddHitsAndObservables) {
    TRestDetectorHitsEvent event;
    event.SetID(3);
    event.AddHit(1, 2, 3, 4, 0.5);
    event.AddHit(XYZVector(3, 2, 7), 4, 1.5);
    event.AddHit(5, kNaN, 10, 2, 0, HitType::XZ, 1000020040);  // alpha

    ASSERT_EQ(event.GetNumberOfHits(), 3u);
    EXPECT_EQ(event.GetParticleID(0), 0);  // unknown by default
    EXPECT_EQ(event.GetParticleID(2), 1000020040);
    EXPECT_DOUBLE_EQ(event.GetX(1), 3);
    EXPECT_DOUBLE_EQ(event.GetTime(1), 1.5);
    EXPECT_EQ(event.GetType(0), HitType::XYZ);
    EXPECT_EQ(event.GetType(2), HitType::XZ);
    EXPECT_TRUE(std::isnan(event.GetY(2)));
    EXPECT_DOUBLE_EQ(event.GetTotalEnergy(), 10);
    EXPECT_DOUBLE_EQ(event.GetMaximumHitEnergy(), 4);
    EXPECT_DOUBLE_EQ(event.GetMinimumHitEnergy(), 2);
    // Energy weighted means of the hits defining each coordinate
    EXPECT_NEAR(event.GetMeanPositionX(), (1 * 4 + 3 * 4 + 5 * 2) / 10., 1e-6);
    EXPECT_NEAR(event.GetMeanPositionY(), 2, 1e-6);
    EXPECT_NEAR(event.GetMeanPositionZ(), (3 * 4 + 7 * 4 + 10 * 2) / 10., 1e-6);
    EXPECT_EQ(event.GetXZHits()->GetNumberOfHits(), 1u);
    EXPECT_EQ(event.GetXYZHits()->GetNumberOfHits(), 2u);
    EXPECT_EQ(event.GetYZHits()->GetNumberOfHits(), 0u);

    TRestDetectorHitsEvent copy;
    copy.CopyFrom(&event);
    EXPECT_EQ(copy.GetID(), 3);
    ASSERT_EQ(copy.GetNumberOfHits(), 3u);
    EXPECT_DOUBLE_EQ(copy.GetZ(2), 10);
    EXPECT_EQ(copy.GetParticleID(2), 1000020040);

    event.Initialize();
    EXPECT_EQ(event.GetNumberOfHits(), 0u);
    EXPECT_EQ(event.GetID(), 0);
    EXPECT_EQ(copy.GetNumberOfHits(), 3u);
}

TEST(DetectorHitsEvent, SortAndEventSeed) {
    TRestDetectorHitsEvent event;
    event.AddHit(0, 0, 0, 1, 0, HitType::XYZ, 11);
    event.AddHit(0, 0, 1, 3, 0, HitType::XYZ, 13);
    event.AddHit(0, 0, 2, 2, 0, HitType::XYZ, 2212);
    event.Sort();  // descending energy by default, the particles with their hits
    EXPECT_DOUBLE_EQ(event.GetEnergy(0), 3);
    EXPECT_DOUBLE_EQ(event.GetEnergy(2), 1);
    EXPECT_EQ(event.GetParticleID(0), 13);
    EXPECT_EQ(event.GetParticleID(2), 11);
    for (size_t i = 0; i + 1 < event.GetNumberOfHits(); i++)
        EXPECT_GE(event.GetEnergy(i), event.GetEnergy(i + 1));

    event.Sort([&event](int a, int b) { return event.GetZ(a) < event.GetZ(b); });
    EXPECT_DOUBLE_EQ(event.GetZ(0), 0);
    EXPECT_DOUBLE_EQ(event.GetZ(2), 2);
    EXPECT_EQ(event.GetParticleID(2), 2212);

    // The seed of an event: deterministic, never 0, different for other events, seeds and processes (one
    // seed shared by the processes of a pipeline)
    TRestDetectorHitsEvent other;
    event.SetID(1);
    other.SetID(2);
    const auto seed = TRestEvent::EventSeed(17, event, "hitsDrift");
    EXPECT_EQ(seed, TRestEvent::EventSeed(17, event, "hitsDrift"));
    EXPECT_NE(seed, 0u);
    EXPECT_NE(seed, TRestEvent::EventSeed(17, other, "hitsDrift"));
    EXPECT_NE(seed, TRestEvent::EventSeed(18, event, "hitsDrift"));
    EXPECT_NE(seed, TRestEvent::EventSeed(17, event, "hitsSmearing"));
}

TEST(DetectorSignalEvent, AddRemoveAndAccess) {
    TRestDetectorSignalEvent event;
    event.AddSignal(10, {{0, 1}, {1, 2}, {2, 3}});
    event.AddSignal(20, std::vector<double>{0, 1}, std::vector<double>{5, 6});
    event.AddSignal(10, {{0, 100}});                                         // repeated ID: ignored
    event.AddSignal(30, std::vector<double>{0, 1}, std::vector<double>{1});  // size mismatch: ignored

    ASSERT_EQ(event.GetNumberOfSignals(), 2);
    EXPECT_TRUE(event.HasSignalID(20));
    EXPECT_FALSE(event.HasSignalID(30));
    EXPECT_EQ(event.GetSignal(0).GetSignalID(), 10);
    EXPECT_EQ(event.GetSignal(0).GetNPoints(), 3);
    EXPECT_EQ(event.GetSignalByID(20).GetNPoints(), 2);
    EXPECT_DOUBLE_EQ(event.GetSignalByID(20).GetPoint(1).second, 6);
    EXPECT_THROW(event.GetSignalByID(99), std::runtime_error);
    EXPECT_THROW(event.GetSignal(5), std::out_of_range);

    event.RemoveSignalByID(10);
    ASSERT_EQ(event.GetNumberOfSignals(), 1);
    EXPECT_EQ(event.GetSignal(0).GetSignalID(), 20);
    EXPECT_EQ(event.GetSignal(0).GetCharge(), (std::vector<double>{5, 6}));
    EXPECT_EQ(event.GetSignal(0).GetTime(), (std::vector<double>{0, 1}));

    TRestDetectorSignalEvent copy;
    copy.CopyFrom(&event);
    ASSERT_EQ(copy.GetNumberOfSignals(), 1);
    EXPECT_DOUBLE_EQ(copy.GetSignalByID(20).GetPoint(0).second, 5);

    // The index of the signal IDs (DET-11) follows the removals, the additions and new contents
    event.AddSignal(10, {{0, 7}});
    EXPECT_EQ(event.GetSignalByID(10).GetNPoints(), 1);
    event.AddSignal(10, {{0, 8}});  // repeated after a removal: ignored
    ASSERT_EQ(event.GetNumberOfSignals(), 2);
    EXPECT_FALSE(event.HasSignalID(30));
    event.AddSignal(30, {{0, 1}});
    EXPECT_EQ(event.GetSignal(2).GetSignalID(), 30);
    EXPECT_TRUE(event.HasSignalID(30));
    TRestDetectorSignalEvent other;
    other.AddSignal(40, {{0, 4}});
    event.CopyFrom(&other);
    EXPECT_FALSE(event.HasSignalID(30));
    EXPECT_TRUE(event.HasSignalID(40));
    event.Initialize();
    EXPECT_FALSE(event.HasSignalID(40));
    event = other;
    EXPECT_DOUBLE_EQ(event.GetSignalByID(40).GetPoint(0).second, 4);
}

TEST(DetectorSignalEvent, SignalOperations) {
    TRestDetectorSignalEvent event;
    event.AddSignal(1, {{2, 20}, {0, 10}, {1, 15}});
    event.AddSignal(2, {{0, 1}, {2, 3}});

    auto& first = event.GetSignalByID(1);
    EXPECT_EQ(first.GetNPoints(), 3);
    first.Sort();
    // Sorting the first signal does not change the second one
    EXPECT_EQ(event.GetSignalByID(2).GetCharge(), (std::vector<double>{1, 3}));
    EXPECT_EQ(first.GetTime(), (std::vector<double>{0, 1, 2}));
    EXPECT_EQ(first.GetCharge(), (std::vector<double>{10, 15, 20}));
    EXPECT_EQ(first.GetTimeIndex(2), 2);
    EXPECT_EQ(first.GetTimeIndex(5), -1);

    first.MultiplySignalBy(2);
    first.AddOffset(-1);
    EXPECT_EQ(first.GetCharge(), (std::vector<double>{19, 29, 39}));

    // Addition point by point, only with the same times
    auto& second = event.GetSignalByID(2);
    TRestDetectorSignalEvent other;
    other.AddSignal(5, {{0, 1}, {2, 1}});
    other.AddSignal(6, {{0, 1}, {1, 1}});
    second.SignalAddition(&other.GetSignalByID(5));
    EXPECT_EQ(second.GetCharge(), (std::vector<double>{2, 4}));
    second.SignalAddition(&other.GetSignalByID(6));  // different times: nothing added
    EXPECT_EQ(second.GetCharge(), (std::vector<double>{2, 4}));

    const TGraph graph = second.GetGraph();
    EXPECT_EQ(graph.GetN(), 2);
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

// Drawing in a canvas in batch mode: all the signals in one TMultiGraph
TEST(DetectorSignalEvent, DrawEvent) {
    BatchCanvas batch;
    TRestDetectorSignalEvent event;
    event.SetID(2);
    EXPECT_EQ(event.DrawEvent(), nullptr);  // no signals

    event.AddSignal(10, {{0, 1}, {1, 2}, {2, 3}});
    event.AddSignal(85, {{0, 4}, {1, 5}});
    TPad* pad = event.DrawEvent();
    ASSERT_NE(pad, nullptr);
    EXPECT_EQ(gPad, batch.canvas);  // the current pad is restored
    const auto graphs = Drawn<TMultiGraph>(pad);
    ASSERT_EQ(graphs.size(), 1u);
    EXPECT_STREQ(graphs[0]->GetTitle(), "Event ID 2;Time;Amplitude / Charge");  // with the axis titles
    ASSERT_EQ(graphs[0]->GetListOfGraphs()->GetSize(), 2);
    const auto* second = static_cast<TGraph*>(graphs[0]->GetListOfGraphs()->At(1));
    EXPECT_EQ(second->GetN(), 2);
    EXPECT_DOUBLE_EQ(second->GetPointY(1), 5);
    EXPECT_EQ(second->GetLineColor(), 85 % 72 + 1);

    // Drawn again in the same pad, cleared
    EXPECT_EQ(event.DrawEvent(), pad);
    EXPECT_EQ(Drawn<TMultiGraph>(pad).size(), 1u);

    // A pad per block of 72 IDs (TRestEvent::DrawSignals), the color by ID % 72
    EXPECT_EQ(event.DrawEvent("group=72"), pad);
    EXPECT_EQ(NumberOfPads(pad), 2u);
    const auto blocks = Drawn<TMultiGraph>(pad);
    ASSERT_EQ(blocks.size(), 2u);
    EXPECT_STREQ(blocks[1]->GetTitle(), "Event ID 2, IDs 72-143;Time;Amplitude / Charge");
    EXPECT_EQ(static_cast<TGraph*>(blocks[1]->GetListOfGraphs()->At(0))->GetLineColor(), 85 % 72 + 1);
}

// Drawing in a canvas in batch mode: one row of pads per option
TEST(DetectorHitsEvent, DrawEvent) {
    BatchCanvas batch;
    TRestDetectorHitsEvent event;
    event.SetID(4);
    EXPECT_EQ(event.DrawEvent(), nullptr);  // no hits

    for (int i = 0; i < 4; i++) event.AddHit(i, 1 + i, 2 + i, 1 + i, 0);
    auto histogram = [](TVirtualPad* pad, const std::string& name) -> TH1* {
        for (auto* hist : Drawn<TH1>(pad)) {
            if (hist->GetName() == name) return hist;
        }
        return nullptr;
    };

    // Default hist: the projections, the 3D view and the distributions weighted by energy
    TPad* pad = event.DrawEvent();
    ASSERT_NE(pad, nullptr);
    EXPECT_EQ(gPad, batch.canvas);  // the current pad is restored
    EXPECT_EQ(NumberOfPads(pad), 1u);
    ASSERT_NE(histogram(pad, "XZ"), nullptr);
    EXPECT_DOUBLE_EQ(histogram(pad, "XZ")->Integral(), 10);
    EXPECT_EQ(histogram(pad, "XYZ")->GetEntries(), 4);

    // Two options, print and an empty one skipped; the graphs of the three projections
    pad = event.DrawEvent("graph::print:hist(colz)[2]");
    EXPECT_EQ(NumberOfPads(pad), 2u);
    EXPECT_EQ(Drawn<TGraph>(pad).size(), 3u);
    EXPECT_DOUBLE_EQ(histogram(pad, "X")->GetXaxis()->GetBinWidth(1), 2);  // pitch in brackets

    // An unknown option keeps its (empty) row
    pad = event.DrawEvent("unknown");
    EXPECT_EQ(NumberOfPads(pad), 1u);
    EXPECT_TRUE(Drawn<TH1>(pad).empty());

    // markers: the 3D view of the strips as markers, without lines
    event.Initialize();
    event.AddHit(0, kNaN, 0, 1, 0, HitType::XZ);
    event.AddHit(kNaN, 5, 0, 1, 0, HitType::YZ);
    pad = event.DrawEvent("markers");
    const auto markers = Drawn<TPolyMarker3D>(pad);
    ASSERT_EQ(markers.size(), 1u);
    double x, y, z;
    markers[0]->GetPoint(0, x, y, z);
    EXPECT_DOUBLE_EQ(x, 0);
    EXPECT_DOUBLE_EQ(y, 5);
    EXPECT_DOUBLE_EQ(z, 0);
}

// ============================================================================
// Readout and medium
// ============================================================================

TEST(DetectorReadout, MicromegasPositionToChannel) {
    const auto readout = BuildReadout();
    ASSERT_NE(readout->GetGeoManager(), nullptr);

    for (int n = 0; n < kNChannels; n++) {
        for (int nPix : {0, kNChannels - 1}) {
            const auto x = XStripPixel(n, nPix);
            EXPECT_EQ(readout->GetChannelFromPosition(x.X(), x.Y(), x.Z()), XStrip(n))
                << "X strip " << n << ", pixel " << nPix;
            const auto y = YStripPixel(n, nPix);
            EXPECT_EQ(readout->GetChannelFromPosition(y.X(), y.Y(), y.Z()), YStrip(n))
                << "Y strip " << n << ", pixel " << nPix;
        }
    }
    // Outside the plane, and in the drift volume (no channel)
    EXPECT_EQ(readout->GetChannelFromPosition(100, 100, 0), -1);
    EXPECT_EQ(readout->GetChannelFromPosition(0, 0, 10), -1);

    // The position in the pixel (squares of pitch / sqrt(2) rotated 45 degrees): 0.1 mm from the centre
    // along a side of the pixel, also with the plane rotated by 30 degrees about its normal
    const double half = kPitch / std::sqrt(8.), d = 0.1;
    YAML::Node rotatedNode = ReadoutNode();
    rotatedNode["readoutParameters"]["globalRotation"] = "30 deg";
    TRestMicromegasReadout rotated("mmTest", rotatedNode);
    rotated.BuildGeometry();
    const double angle = 30 * std::acos(-1.) / 180;
    for (const bool rotate : {false, true}) {
        const TRestDetectorReadout& plane = rotate ? static_cast<TRestDetectorReadout&>(rotated) : *readout;
        const auto centre = YStripPixel(1, 2);
        const XYZVector inPlane = centre + XYZVector(d, d, 0) / std::sqrt(2.);
        const XYZVector point =
            rotate ? XYZVector(inPlane.X() * std::cos(angle) - inPlane.Y() * std::sin(angle),
                               inPlane.X() * std::sin(angle) + inPlane.Y() * std::cos(angle), 0)
                   : inPlane;
        TRestDetectorReadout::PixelPosition pixel;
        ASSERT_TRUE(plane.GetPixelPosition(point, pixel)) << "rotated " << rotate;
        EXPECT_EQ(pixel.daqID, YStrip(1));
        EXPECT_NEAR(std::abs(pixel.local.X()) + std::abs(pixel.local.Y()), d, 1e-9);
        EXPECT_NEAR(std::abs(pixel.local.X() * pixel.local.Y()), 0, 1e-9);
        EXPECT_NEAR(std::abs(pixel.local.Z()), 0, 1e-9);
        EXPECT_NEAR(pixel.halfSize.X(), half, 1e-9);
        EXPECT_NEAR(pixel.halfSize.Y(), half, 1e-9);
    }
    TRestDetectorReadout::PixelPosition pixel;
    EXPECT_FALSE(readout->GetPixelPosition(XYZVector(100, 100, 0), pixel));
    EXPECT_EQ(pixel.daqID, -1);
}

TEST(DetectorReadout, MicromegasChannelPositionsAndDecoding) {
    const auto readout = BuildReadout();

    const auto xStrip = readout->GetPositionFromChannel(XStrip(2));
    EXPECT_NEAR(xStrip.X(), XStripPosition(2), 1e-9);
    EXPECT_TRUE(std::isnan(xStrip.Y()));
    EXPECT_TRUE(std::isnan(xStrip.Z()));
    const auto yStrip = readout->GetPositionFromChannel(YStrip(1));
    EXPECT_NEAR(yStrip.Y(), YStripPosition(1), 1e-9);
    EXPECT_TRUE(std::isnan(yStrip.X()));
    EXPECT_TRUE(std::isnan(readout->GetPositionFromChannel(999).X()));

    EXPECT_TRUE(readout->IsChannelConnected(YStrip(0)));
    EXPECT_FALSE(readout->IsChannelConnected(999));
    EXPECT_EQ(readout->GetPhysicalID(XStrip(1)), kNChannels + 1);
    EXPECT_EQ(readout->GetPhysicalID(999), -1);
    EXPECT_NE(readout->GetDecodingAsString().find(std::to_string(XStrip(2)) + "\t" +
                                                  std::to_string(kNChannels + 2)),
              std::string::npos);

    // Neighbours in the same plane: the last Y strip and the first X strip are not adjacent
    EXPECT_EQ(readout->GetAdjacentChannels(YStrip(1)), std::make_pair(YStrip(0), YStrip(2)));
    EXPECT_EQ(readout->GetAdjacentChannels(YStrip(kNChannels - 1)).second, -1);
    EXPECT_EQ(readout->GetAdjacentChannels(XStrip(0)).first, -1);
    EXPECT_EQ(readout->GetAdjacentChannels(XStrip(0)).second, XStrip(1));
    EXPECT_EQ(readout->GetAdjacentChannels(999), std::make_pair(-1, -1));
}

TEST(DetectorReadout, MicromegasCentredAtPositionRelative) {
    // The strips centred at positionRelative and the plane rotated by globalRotation about its normal
    // through it: the pixel (u, v) of the plane frame at positionRelative + R(30 deg) (u, v), for each
    // normal. The channel positions are positionRelative plus the strip coordinate (without the rotation)
    const double angle = 30 * std::acos(-1.) / 180;
    const double centre[3] = {3, -2, 1.5};
    const auto component = [](const XYZVector& v, int axis) {
        return axis == 0 ? v.X() : axis == 1 ? v.Y() : v.Z();
    };
    for (const std::string normal : {"[0, 0, 1]", "[1, 0, 0]", "[0, -1, 0]"}) {
        YAML::Node node = ReadoutNode(normal);
        node["readoutParameters"]["globalRotation"] = "30 deg";
        node["readoutParameters"]["positionRelative"] = YAML::Load("[3, -2, 1.5]");
        TRestMicromegasReadout readout("mmTest", node);
        readout.BuildGeometry();
        const int axisX = readout.fReadoutParams.GetStripAxisX();
        const int axisY = readout.fReadoutParams.GetStripAxisY();
        const int axisNormal = readout.fReadoutParams.GetNormalAxis();
        const auto global = [&](const XYZVector& local) {
            double position[3];
            position[axisX] = centre[axisX] + local.X() * std::cos(angle) - local.Y() * std::sin(angle);
            position[axisY] = centre[axisY] + local.X() * std::sin(angle) + local.Y() * std::cos(angle);
            position[axisNormal] = centre[axisNormal];
            return XYZVector(position[0], position[1], position[2]);
        };
        for (int n = 0; n < kNChannels; n++) {
            for (int nPix : {0, kNChannels - 1}) {
                const auto x = global(XStripPixel(n, nPix));
                EXPECT_EQ(readout.GetChannelFromPosition(x.X(), x.Y(), x.Z()), XStrip(n))
                    << normal << ", X strip " << n << ", pixel " << nPix;
                const auto y = global(YStripPixel(n, nPix));
                EXPECT_EQ(readout.GetChannelFromPosition(y.X(), y.Y(), y.Z()), YStrip(n))
                    << normal << ", Y strip " << n << ", pixel " << nPix;
            }
            EXPECT_NEAR(component(readout.GetPositionFromChannel(XStrip(n)), axisX),
                        centre[axisX] + XStripPosition(n), 1e-9)
                << normal;
            EXPECT_NEAR(component(readout.GetPositionFromChannel(YStrip(n)), axisY),
                        centre[axisY] + YStripPosition(n), 1e-9)
                << normal;
        }
        // The bounding box of the channels (frame of the plane) centred at positionRelative
        const auto [minimum, maximum] = readout.GetChannelsBoundingBox();
        for (const int axis : {axisX, axisY}) {
            const double low = component(minimum, axis), high = component(maximum, axis);
            EXPECT_NEAR((low + high) / 2, centre[axis], 1e-9) << normal << ", axis " << axis;
            EXPECT_NEAR(high - low, kNChannels * kPitch, 1e-9) << normal << ", axis " << axis;
        }
    }
}

TEST(DetectorReadout, MicromegasRotatedAndMovedCentreByHand) {
    // A plane rotated by 90 degrees about its normal (+Z) and centred at positionRelative (10, 20, 5): the
    // point (a, b) of the frame of the strips is at (10 - b, 20 + a, 5). The expected channels are written
    // by hand, not with the strip helpers above: in the frame of the strips the pixels are squares turned
    // 45 degrees of half diagonal 0.5 mm, those of the X strips 0-3 centred at x = -1.5, -0.5, 0.5, 1.5 and
    // y = -2, -1, 0, 1, those of the Y strips 0-3 at y = -1.5, -0.5, 0.5, 1.5 and x = -1, 0, 1, 2
    YAML::Node node = ReadoutNode();
    node["readoutParameters"]["globalRotation"] = "90 deg";
    node["readoutParameters"]["positionRelative"] = YAML::Load("[10, 20, 5]");
    TRestMicromegasReadout readout("mmTest", node);
    readout.BuildGeometry();

    // The four pixels around the centre of the strips, 0.25 mm from (10, 20): (0.25, 0) and (-0.25, 0) of
    // the plane in the X strips 2 and 1, (0, 0.25) and (0, -0.25) in the Y strips 2 and 1
    EXPECT_EQ(readout.GetChannelFromPosition(10, 20.25, 5), XStrip(2));
    EXPECT_EQ(readout.GetChannelFromPosition(10, 19.75, 5), XStrip(1));
    EXPECT_EQ(readout.GetChannelFromPosition(9.75, 20, 5), YStrip(2));
    EXPECT_EQ(readout.GetChannelFromPosition(10.25, 20, 5), YStrip(1));
    // The corners: the first pixel of the X strip 0, (-1.5, -2) of the plane, and the last pixel of the Y
    // strip 3, (2, 1.5)
    EXPECT_EQ(readout.GetChannelFromPosition(12, 18.5, 5), XStrip(0));
    EXPECT_EQ(readout.GetChannelFromPosition(8.5, 22, 5), YStrip(3));
    // Nothing at the origin, nor at positionRelative rotated with the plane, (-20, 10)
    EXPECT_EQ(readout.GetChannelFromPosition(0.25, 0, 5), -1);
    EXPECT_EQ(readout.GetChannelFromPosition(-20, 10.25, 5), -1);
    // The plane at z = 5 (normal +Z)
    EXPECT_DOUBLE_EQ(readout.GetDistanceToReadout(XYZVector(10, 20, 12)), 7);
}

TEST(DetectorReadout, MicromegasDriftGeometry) {
    const auto readout = BuildReadout();
    EXPECT_DOUBLE_EQ(readout->GetDistanceToReadout(XYZVector(1, 2, 30)), 30);
    EXPECT_DOUBLE_EQ(readout->GetDistanceToReadout(XYZVector(1, 2, -5)), -5);
    EXPECT_NEAR(readout->GetMaxDistanceToReadout(XYZVector(0, 0, 0)), kThickness / 2 + kGasThickness, 1e-9);
    // Per channel: NaN for a channel not in the decoding
    EXPECT_DOUBLE_EQ(readout->GetDistanceToReadout(XStrip(0), XYZVector(0, 0, 7)), 7);
    EXPECT_TRUE(std::isnan(readout->GetDistanceToReadout(999, XYZVector(0, 0, 7))));

    const auto normal = readout->GetReadoutNormal(XYZVector(1, 2, 30));
    EXPECT_NEAR(normal.Z(), 1, 1e-12);
    EXPECT_NEAR(normal.X(), 0, 1e-12);
    const auto projected = readout->ProjectToReadout(XYZVector(1, 2, 30));
    EXPECT_NEAR(projected.X(), 1, 1e-12);
    EXPECT_NEAR(projected.Y(), 2, 1e-12);
    EXPECT_NEAR(projected.Z(), 0, 1e-12);

    // The normal sets the drift side
    const auto inverted = BuildReadout("[0, 0, -1]");
    EXPECT_DOUBLE_EQ(inverted->GetDistanceToReadout(XYZVector(0, 0, -20)), 20);
    EXPECT_NEAR(inverted->GetReadoutNormal(XYZVector(0, 0, -20)).Z(), -1, 1e-12);

    // The normal must be along an axis
    EXPECT_THROW(TRestMicromegasReadout("bad", ReadoutNode("[1, 1, 0]")), std::runtime_error);
    // Strip parameters must be positive, also without readoutParameters (its defaults, 0, are written to the
    // node and read): was an empty plane
    for (const std::string key : {"nChannels", "pitch", "thickness"}) {
        YAML::Node zero = ReadoutNode();
        zero["readoutParameters"][key] = 0;
        EXPECT_THROW(TRestMicromegasReadout("bad", zero), std::runtime_error) << key;
    }
    YAML::Node noParameters = ReadoutNode();
    noParameters.remove("readoutParameters");
    EXPECT_THROW(TRestMicromegasReadout("bad", noParameters), std::runtime_error);
    // A physical ID of the decoding out of [0, 2 nChannels) (2 nChannels is the gas)
    YAML::Node outOfRange = ReadoutNode();
    const std::string outOfRangeFile = std::string(TESTS_WORK_DIR) + "/readout_outOfRange.dec";
    std::ofstream(outOfRangeFile) << "# daqChannel physicalID\n100\t0\n101\t" << 2 * kNChannels << "\n";
    outOfRange["decodingFile"] = outOfRangeFile;
    TRestMicromegasReadout withGasID("bad", outOfRange);
    EXPECT_THROW(withGasID.BuildGeometry(), std::runtime_error);

    // A key that is not a parameter (a typo of decodingFile): CheckConfig, as the readout macros do
    YAML::Node typo = ReadoutNode();
    typo["decodingfile"] = "decoding.dat";
    TRestMicromegasReadout withTypo("typo", typo);
    EXPECT_THROW(withTypo.CheckConfig(), std::runtime_error);
    EXPECT_NO_THROW(TRestMicromegasReadout("good", ReadoutNode()).CheckConfig());

    // The X and Y pixels do not overlap (sampling check of the strips and the gas)
    EXPECT_EQ(readout->CheckOverlaps(), 0);
}

TEST(DetectorReadout, ExportAndImportWithManager) {
    const std::string fileName = std::string(TESTS_WORK_DIR) + "/detector_test_readout.root";
    {
        const auto readout = BuildReadout();
        std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "RECREATE"));
        ASSERT_TRUE(file && !file->IsZombie());
        ASSERT_TRUE(readout->Export(file.get(), "mmTest", "test_decoding"));
        file->Close();
    }

    const YAML::Node node = YAML::Load(
        "readout: mmTest\n"
        "readouts:\n"
        "  - {instanceName: mmTest, decodingName: test_decoding, inputFileName: \"" +
        fileName + "\"}\n");
    TRestDetectorReadoutManager manager("readouts", node);
    EXPECT_EQ(manager.fReadoutInfo.size(), 1u);
    manager.LoadReadout();
    ASSERT_TRUE(manager.HasReadout("mmTest"));
    EXPECT_EQ(manager.GetDataReadoutName(), "mmTest");

    std::string name;
    TRestDetectorReadout* readout = manager.SelectReadout(name, "test");
    ASSERT_NE(readout, nullptr);
    EXPECT_EQ(name, "mmTest");
    EXPECT_EQ(readout->GetClassName(), "TRestMicromegasReadout");
    const auto pixel = XStripPixel(1, 2);
    EXPECT_EQ(readout->GetChannelFromPosition(pixel.X(), pixel.Y(), pixel.Z()), XStrip(1));
    EXPECT_NEAR(readout->GetPositionFromChannel(YStrip(3)).Y(), YStripPosition(3), 1e-9);

    std::string missing = "other";
    EXPECT_THROW(manager.SelectReadout(missing, "test"), std::runtime_error);
}

TEST(DetectorReadout, PositionToChannelFromSeveralThreads) {
    // One readout shared by the threads (as the threads of restManager share the metadata of the main
    // manager), the channels of positions and the positions of channels looked up at the same time: the
    // channels of positions searched without the lock (LocateNode), the positions of channels computed once
    // with the lock of the geometries (GeometryLock) and then read without it (DET-12)
    ROOT::EnableThreadSafety();
    const std::string fileName = std::string(TESTS_WORK_DIR) + "/detector_test_readout_threads.root";
    {
        const auto readout = BuildReadout();
        std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "RECREATE"));
        ASSERT_TRUE(file && !file->IsZombie());
        ASSERT_TRUE(readout->Export(file.get(), "mmTest", "nominal"));
    }
    TRestDetectorReadoutManager manager("readouts",
                                        YAML::Load("readouts:\n  - {instanceName: mmTest, decodingName: "
                                                   "nominal, inputFileName: \"" +
                                                   fileName + "\"}\n"));
    manager.LoadReadout();
    ASSERT_TRUE(manager.HasReadout("mmTest"));
    const TRestDetectorReadout* readout = manager.GetReadout("mmTest");
    EXPECT_TRUE(readout->CanLocateUnlocked());
    // The positions of the channels from one thread: the volumes in the geometry (cd and current matrix, as
    // the GDML readouts; TRestMicromegasReadout gives the nominal strip positions, without geometry)
    const auto position = [readout](int daqID) {
        return readout->TRestDetectorReadout::GetPositionFromChannel(daqID);
    };
    std::vector<ROOT::Math::XYZVector> positions;
    for (int n = 0; n < kNChannels; n++) {
        positions.push_back(position(XStrip(n)));
        positions.push_back(position(YStrip(n)));
    }
    for (const auto& p : positions) ASSERT_FALSE(std::isnan(p.X()) || std::isnan(p.Y()) || std::isnan(p.Z()));

    constexpr int kThreads = 8;
    std::vector<int> wrong(kThreads, 0);
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; t++) {
        threads.emplace_back([readout, &position, &positions, &wrong, t] {
            for (int repeat = 0; repeat < 50; repeat++) {
                for (int n = 0; n < kNChannels; n++) {
                    const auto x = XStripPixel(n, (repeat + t) % kNChannels);
                    if (readout->GetChannelFromPosition(x.X(), x.Y(), x.Z()) != XStrip(n)) wrong[t]++;
                    const auto y = YStripPixel(n, (repeat + t) % kNChannels);
                    if (readout->GetChannelFromPosition(y.X(), y.Y(), y.Z()) != YStrip(n)) wrong[t]++;
                    if (position(XStrip(n)) != positions[2 * n]) wrong[t]++;
                    if (position(YStrip(n)) != positions[2 * n + 1]) wrong[t]++;
                }
            }
        });
    }
    for (auto& thread : threads) thread.join();
    for (int t = 0; t < kThreads; t++) EXPECT_EQ(wrong[t], 0) << "thread " << t;
}

TEST(DetectorReadout, AddDecodingToAFile) {
    const std::string fileName = std::string(TESTS_WORK_DIR) + "/detector_test_add_decoding.root";
    {
        const auto readout = BuildReadout();
        std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "RECREATE"));
        ASSERT_TRUE(readout->Export(file.get(), "mmTest", "nominal"));
    }
    // Another decoding (DAQ channel = 200 + physical ID), written on Windows (CRLF) with comments and blank
    // lines indented by tabs, and one with a physical ID of no strip
    const std::string other = std::string(TESTS_WORK_DIR) + "/detector_test_other.dec";
    const std::string wrong = std::string(TESTS_WORK_DIR) + "/detector_test_wrong.dec";
    {
        std::ofstream out(other, std::ios::binary);
        out << "\t# daqChannel physicalID\r\n \t\r\n";
        for (int physicalID = 0; physicalID < 2 * kNChannels; physicalID++) {
            out << 200 + physicalID << "\t" << physicalID << "\r\n";
        }
        std::ofstream(wrong) << "300\t" << 2 * kNChannels << "\n";
    }
    {
        std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "UPDATE"));
        // No line of the decoding is taken as malformed
        ::testing::internal::CaptureStdout();
        EXPECT_TRUE(TRestDetectorReadout::AddDecoding(file.get(), "mmTest", "other", other));
        const std::string output = ::testing::internal::GetCapturedStdout();
        EXPECT_EQ(output.find("malformed"), std::string::npos) << output;
        EXPECT_FALSE(TRestDetectorReadout::AddDecoding(file.get(), "mmTest", "wrong", wrong));
        EXPECT_FALSE(TRestDetectorReadout::AddDecoding(file.get(), "missing", "other", other));
    }
    std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "READ"));
    const auto names = TRestDetectorReadout::GetDecodingNames(file.get(), "mmTest");
    EXPECT_EQ(std::set<std::string>(names.begin(), names.end()), (std::set<std::string>{"nominal", "other"}));

    // The readout manager uses the added decoding (the geometry of the file)
    const YAML::Node node = YAML::Load(
        "readouts:\n  - {instanceName: mmTest, decodingName: other, inputFileName: \"" + fileName + "\"}\n");
    TRestDetectorReadoutManager manager("readouts", node);
    manager.LoadReadout();
    ASSERT_TRUE(manager.HasReadout("mmTest"));
    const auto pixel = XStripPixel(1, 2);
    EXPECT_EQ(manager.GetReadout("mmTest")->GetChannelFromPosition(pixel.X(), pixel.Y(), pixel.Z()),
              200 + kNChannels + 1);
}

TEST(DetectorReadout, DecodingFileWithTabsAndComments) {
    // The decoding file read by BuildGeometry (DAQ channel = 500 + physical ID): columns separated by tabs
    // or spaces, comment and blank lines indented by tabs, a comment after the columns, an unconnected DAQ
    // channel (negative physical ID, skipped), a line ending in CR and the last line without a newline
    const std::string decoding = std::string(TESTS_WORK_DIR) + "/readout_tabs_and_comments.dec";
    {
        std::ofstream out(decoding, std::ios::binary);
        out << "# daqChannel physicalID\n"
               "\t# indented comment\n"
               " \t \n"
               "\n"
               "500\t0\n"
               "501 1\n"
               "\t502 \t 2\n"
               "503\t3\t# strip 3\n"
               "520\t-1\n"
               "504\t4\r\n"
               "505  5\n"
               "506\t6\n"
               "507\t7";
    }
    YAML::Node node = ReadoutNode();
    node["decodingFile"] = decoding;
    TRestMicromegasReadout readout("mmTest", node);
    // No line taken as malformed
    ::testing::internal::CaptureStdout();
    EXPECT_NO_THROW(readout.BuildGeometry());
    const std::string output = ::testing::internal::GetCapturedStdout();
    EXPECT_EQ(output.find("malformed"), std::string::npos) << output;

    for (int physicalID = 0; physicalID < 2 * kNChannels; physicalID++) {
        EXPECT_EQ(readout.GetPhysicalID(500 + physicalID), physicalID) << physicalID;
    }
    EXPECT_FALSE(readout.IsChannelConnected(520));
    EXPECT_EQ(readout.GetPhysicalID(520), -1);
    // The geometry uses the decoding: the Y strip 2 (physical ID 2) is the DAQ channel 502
    const auto pixel = YStripPixel(2, 1);
    EXPECT_EQ(readout.GetChannelFromPosition(pixel.X(), pixel.Y(), pixel.Z()), 502);
}

TEST(DetectorReadoutManager, WritesOnlyTheDataReadout) {
    // Two readouts (the same geometry under two names, as the two planes of TREX-DM)
    const std::string input = std::string(TESTS_WORK_DIR) + "/detector_test_two_readouts.root";
    {
        const auto readout = BuildReadout();
        std::unique_ptr<TFile> file(TFile::Open(input.c_str(), "RECREATE"));
        ASSERT_TRUE(readout->Export(file.get(), "plane0", "nominal"));
        ASSERT_TRUE(readout->Export(file.get(), "plane1", "nominal"));
    }
    auto write = [&](const std::string& dataReadout, const std::string& output) {
        const std::string source = "decodingName: nominal, inputFileName: \"" + input + "\"";
        const YAML::Node node =
            YAML::Load("readout: \"" + dataReadout + "\"\nreadouts:\n" + "  - {instanceName: plane0, " +
                       source + "}\n" + "  - {instanceName: plane1, " + source + "}\n");
        TRestDetectorReadoutManager manager("readoutManager", node);
        manager.LoadReadout();
        EXPECT_TRUE(manager.HasReadout("plane0") && manager.HasReadout("plane1"));
        std::unique_ptr<TFile> file(TFile::Open(output.c_str(), "RECREATE"));
        manager.WriteMetadata(file.get());
    };

    // With a data readout, only that one is stored
    const std::string onePlane = std::string(TESTS_WORK_DIR) + "/detector_test_data_readout.root";
    write("plane1", onePlane);
    {
        std::unique_ptr<TFile> file(TFile::Open(onePlane.c_str(), "READ"));
        EXPECT_TRUE(TRestMetadata::ReadMetadata(file.get(), "plane0").IsNull());
        EXPECT_TRUE(TRestMetadata::ReadMetadata(file.get(), "plane1").IsMap());
        const YAML::Node stored = TRestMetadata::ReadMetadata(file.get(), "readoutManager");
        ASSERT_TRUE(stored.IsMap() && stored["readouts"]);
        ASSERT_EQ(stored["readouts"].size(), 1u);
        EXPECT_EQ(stored["readouts"][0]["instanceName"].as<std::string>(), "plane1");
    }
    {
        std::unique_ptr<TFile> file(TFile::Open(onePlane.c_str(), "READ"));
        const YAML::Node stored = TRestMetadata::ReadMetadata(file.get(), "readoutManager");
        TRestDetectorReadoutManager manager("readoutManager", stored);
        manager.LoadFromFile(file.get());
        EXPECT_FALSE(manager.HasReadout("plane0"));
        EXPECT_TRUE(manager.HasReadout("plane1"));
    }

    // Without a data readout, all of them
    const std::string allPlanes = std::string(TESTS_WORK_DIR) + "/detector_test_all_readouts.root";
    write("", allPlanes);
    std::unique_ptr<TFile> file(TFile::Open(allPlanes.c_str(), "READ"));
    EXPECT_TRUE(TRestMetadata::ReadMetadata(file.get(), "plane0").IsMap());
    EXPECT_TRUE(TRestMetadata::ReadMetadata(file.get(), "plane1").IsMap());
}

namespace {
/// GDML of the TRestGDMLReadout tests (mm): two copies of a module, at x = -200 and at x = 200 rotated 180
/// degrees around X, each one with a scintillator (local z = -20) and its light guide (local z = 60)
std::string WriteVetoGeometry() {
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    const std::string path = std::string(TESTS_WORK_DIR) + "/veto_" + test->name() + ".gdml";
    std::ofstream out(path);
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
           "<gdml>\n"
           "<define/>\n"
           "<materials>\n"
           "  <element name=\"Hydrogen\" formula=\"H\" Z=\"1\"><atom value=\"1.008\"/></element>\n"
           "  <material name=\"Plastic\" state=\"solid\"><D value=\"1.03\"/>"
           "<fraction n=\"1\" ref=\"Hydrogen\"/></material>\n"
           "</materials>\n"
           "<solids>\n"
           "  <box name=\"worldBox\" x=\"1000\" y=\"1000\" z=\"1000\" lunit=\"mm\"/>\n"
           "  <box name=\"moduleBox\" x=\"100\" y=\"100\" z=\"200\" lunit=\"mm\"/>\n"
           "  <box name=\"scintillatorBox\" x=\"50\" y=\"50\" z=\"100\" lunit=\"mm\"/>\n"
           "  <box name=\"guideBox\" x=\"50\" y=\"50\" z=\"20\" lunit=\"mm\"/>\n"
           "</solids>\n"
           "<structure>\n"
           "  <volume name=\"scintillatorVolume\"><materialref ref=\"Plastic\"/>"
           "<solidref ref=\"scintillatorBox\"/></volume>\n"
           "  <volume name=\"lightGuideVolume\"><materialref ref=\"Plastic\"/>"
           "<solidref ref=\"guideBox\"/></volume>\n"
           "  <volume name=\"moduleVolume\"><materialref ref=\"Plastic\"/><solidref ref=\"moduleBox\"/>\n"
           "    <physvol name=\"scintillator\"><volumeref ref=\"scintillatorVolume\"/>"
           "<position name=\"scintillatorPosition\" z=\"-20\" unit=\"mm\"/></physvol>\n"
           "    <physvol name=\"lightGuide\"><volumeref ref=\"lightGuideVolume\"/>"
           "<position name=\"guidePosition\" z=\"60\" unit=\"mm\"/></physvol>\n"
           "  </volume>\n"
           "  <volume name=\"World\"><materialref ref=\"Plastic\"/><solidref ref=\"worldBox\"/>\n"
           "    <physvol name=\"module0\"><volumeref ref=\"moduleVolume\"/>"
           "<position name=\"module0Position\" x=\"-200\" unit=\"mm\"/></physvol>\n"
           "    <physvol name=\"module1\"><volumeref ref=\"moduleVolume\"/>"
           "<position name=\"module1Position\" x=\"200\" unit=\"mm\"/>"
           "<rotation name=\"module1Rotation\" x=\"180\" unit=\"deg\"/></physvol>\n"
           "  </volume>\n"
           "</structure>\n"
           "<setup name=\"Default\" version=\"1.0\"><world ref=\"World\"/></setup>\n"
           "</gdml>\n";
    return path;
}

/// A TRestGDMLReadout of the veto geometry: the scintillators are the channels 10 + module (DAQ 300 and
/// 301), with readoutInfo extra keys appended to the entry and `volume` its expression (YAML escaped)
std::unique_ptr<TRestGDMLReadout> BuildVetoReadout(const std::string& readoutInfo,
                                                   const std::string& volume = "module(\\\\d)/scintillator") {
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    const std::string decoding = std::string(TESTS_WORK_DIR) + "/veto_" + test->name() + ".dec";
    std::ofstream(decoding) << "# daqChannel physicalID\n300\t10\n301\t11\n";
    auto readout = std::make_unique<TRestGDMLReadout>(
        "veto", YAML::Load("class: TRestGDMLReadout\n"
                           "name: veto\n"
                           "decodingFile: \"" +
                           decoding +
                           "\"\n"
                           "readoutParameters:\n"
                           "  gdmlFileName: \"" +
                           WriteVetoGeometry() +
                           "\"\n"
                           "  readoutInfo:\n"
                           "    - {volume: \"" +
                           volume + "\", offset: 10" + readoutInfo + "}\n"));
    readout->BuildGeometry();
    return readout;
}
}  // namespace

TEST(DetectorReadout, GDMLChannelsAndReadoutVolumes) {
    const auto readout = BuildVetoReadout(", readoutVolume: lightGuide");
    // Physical ID offset + the module number captured by the expression
    EXPECT_EQ(readout->GetPhysicalID(300), 10);
    EXPECT_EQ(readout->GetPhysicalID(301), 11);
    ASSERT_EQ(readout->fPhysicalIDToReadoutPath.size(), 2u);

    // Channel volumes and their readout volumes in the global frame (the second module rotated)
    const auto channel0 = readout->GetPositionFromChannel(300);
    const auto channel1 = readout->GetPositionFromChannel(301);
    EXPECT_NEAR((channel0 - XYZVector(-200, 0, -20)).R(), 0, 1e-9);
    EXPECT_NEAR((channel1 - XYZVector(200, 0, 20)).R(), 0, 1e-9);
    EXPECT_NEAR((readout->GetReadoutPosition(300) - XYZVector(-200, 0, 60)).R(), 0, 1e-9);
    EXPECT_NEAR((readout->GetReadoutPosition(301) - XYZVector(200, 0, -60)).R(), 0, 1e-9);
    EXPECT_NEAR(readout->GetDistanceToReadout(300, XYZVector(-200, 0, -20)), 80, 1e-9);
    EXPECT_NEAR(readout->GetDistanceToReadout(301, XYZVector(200, 0, 0)), 60, 1e-9);
    // Computed once per geometry (DET-10, DET-12): a geometry built again computes them again
    readout->BuildGeometry();
    EXPECT_NEAR((readout->GetPositionFromChannel(301) - XYZVector(200, 0, 20)).R(), 0, 1e-9);
    EXPECT_NEAR((readout->GetReadoutPosition(301) - XYZVector(200, 0, -60)).R(), 0, 1e-9);
    EXPECT_TRUE(std::isnan(readout->GetPositionFromChannel(999).X()));
    // The hits are not drifted
    EXPECT_TRUE(std::isnan(readout->GetDistanceToReadout(XYZVector(-200, 0, -20))));

    // Positions in the scintillators give their channels; outside them (light guide, world), none
    EXPECT_EQ(readout->GetChannelFromPosition(-200, 10, -30), 300);
    EXPECT_EQ(readout->GetChannelFromPosition(200, -10, 30), 301);
    EXPECT_EQ(readout->GetChannelFromPosition(-200, 0, 60), -1);
    EXPECT_EQ(readout->GetChannelFromPosition(0, 0, 0), -1);

    // The bounding box of the two scintillators (50 x 50 x 100 mm), found by their navigator paths
    const auto [minimum, maximum] = readout->GetChannelsBoundingBox();
    EXPECT_NEAR((minimum - XYZVector(-225, -25, -70)).R(), 0, 1e-9);
    EXPECT_NEAR((maximum - XYZVector(225, 25, 70)).R(), 0, 1e-9);

    // Visibility: the channels and the readout volumes (in another colour) shown
    TGeoManager* geometry = readout->GetGeoManager();
    EXPECT_TRUE(geometry->GetVolume("scintillatorVolume")->IsVisible());
    EXPECT_TRUE(geometry->GetVolume("lightGuideVolume")->IsVisible());
    EXPECT_EQ(geometry->GetVolume("lightGuideVolume")->GetLineColor(), kAzure + 1);
    EXPECT_EQ(geometry->GetVolume("scintillatorVolume")->GetLineColor(), kGray);
}

TEST(DetectorReadout, GDMLWithoutReadoutVolume) {
    const auto readout = BuildVetoReadout("");
    EXPECT_EQ(readout->GetPhysicalID(301), 11);
    EXPECT_TRUE(readout->fPhysicalIDToReadoutPath.empty());
    EXPECT_TRUE(std::isnan(readout->GetReadoutPosition(300).X()));
    EXPECT_TRUE(std::isnan(readout->GetDistanceToReadout(300, XYZVector(-200, 0, -20))));
    // Without readout volume the light guides are hidden
    EXPECT_TRUE(readout->GetGeoManager()->GetVolume("scintillatorVolume")->IsVisible());
    EXPECT_FALSE(readout->GetGeoManager()->GetVolume("lightGuideVolume")->IsVisible());

    // Errors: a readout volume not in the module, an invalid expression
    EXPECT_THROW(BuildVetoReadout(", readoutVolume: notAVolume"), std::runtime_error);
    EXPECT_THROW(BuildVetoReadout(", readoutVolume: \"(lightGuide\""), std::runtime_error);
    // A captured group that is not a number (was skipped: channels lost) and a physical ID given twice
    // (both groups capture the module number: 10 + n * (-1) + n = 10 for both modules)
    EXPECT_THROW(BuildVetoReadout("", "(module)(\\\\d)/scintillator"), std::runtime_error);
    EXPECT_THROW(BuildVetoReadout(", multiplier: -1", "module((\\\\d))/scintillator"), std::runtime_error);
}

TEST(DetectorReadoutManager, GDMLReadoutExportedAndImported) {
    // A GDML readout exported to a file and loaded by a readout manager, then written by the manager to
    // another file (inputFileName: self) and loaded from it: the geometry, the decoding, the paths of the
    // channels and of their readout volumes (volumeToPhysicalIDMap, physicalIDToReadoutPath) come from the
    // file, so the GDML and decoding files are removed before loading it
    const std::string fileName = std::string(TESTS_WORK_DIR) + "/detector_test_gdml_readout.root";
    {
        const auto readout = BuildVetoReadout(", readoutVolume: lightGuide");
        std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "RECREATE"));
        ASSERT_TRUE(file && !file->IsZombie());
        ASSERT_TRUE(readout->Export(file.get(), "veto", "nominal"));
    }
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    for (const std::string extension : {".gdml", ".dec"}) {
        std::filesystem::remove(std::string(TESTS_WORK_DIR) + "/veto_" + test->name() + extension);
    }

    // As GDMLChannelsAndReadoutVolumes
    const auto check = [](const TRestDetectorReadout* readout, const std::string& label) {
        ASSERT_NE(readout, nullptr) << label;
        EXPECT_EQ(readout->GetClassName(), "TRestGDMLReadout") << label;
        EXPECT_EQ(readout->GetPhysicalID(300), 10) << label;
        EXPECT_EQ(readout->GetPhysicalID(301), 11) << label;
        EXPECT_NEAR((readout->GetPositionFromChannel(300) - XYZVector(-200, 0, -20)).R(), 0, 1e-9) << label;
        EXPECT_NEAR((readout->GetPositionFromChannel(301) - XYZVector(200, 0, 20)).R(), 0, 1e-9) << label;
        EXPECT_NEAR((readout->GetReadoutPosition(300) - XYZVector(-200, 0, 60)).R(), 0, 1e-9) << label;
        EXPECT_NEAR((readout->GetReadoutPosition(301) - XYZVector(200, 0, -60)).R(), 0, 1e-9) << label;
        EXPECT_NEAR(readout->GetDistanceToReadout(301, XYZVector(200, 0, 0)), 60, 1e-9) << label;
        EXPECT_EQ(readout->GetChannelFromPosition(-200, 10, -30), 300) << label;
        EXPECT_EQ(readout->GetChannelFromPosition(200, -10, 30), 301) << label;
        EXPECT_EQ(readout->GetChannelFromPosition(-200, 0, 60), -1) << label;
        const auto [minimum, maximum] = readout->GetChannelsBoundingBox();
        EXPECT_NEAR((minimum - XYZVector(-225, -25, -70)).R(), 0, 1e-9) << label;
        EXPECT_NEAR((maximum - XYZVector(225, 25, 70)).R(), 0, 1e-9) << label;
        EXPECT_EQ(readout->GetGeoManager()->GetVolume("lightGuideVolume")->GetLineColor(), kAzure + 1)
            << label;
    };

    TRestDetectorReadoutManager manager(
        "readouts", YAML::Load("readout: veto\nreadouts:\n  - {instanceName: veto, decodingName: nominal, "
                               "inputFileName: \"" +
                               fileName + "\"}\n"));
    manager.LoadReadout();
    ASSERT_TRUE(manager.HasReadout("veto"));
    check(manager.GetReadout("veto"), "exported");

    const std::string written = std::string(TESTS_WORK_DIR) + "/detector_test_gdml_manager.root";
    {
        std::unique_ptr<TFile> file(TFile::Open(written.c_str(), "RECREATE"));
        manager.WriteMetadata(file.get());
    }
    std::unique_ptr<TFile> file(TFile::Open(written.c_str(), "READ"));
    ASSERT_TRUE(file && !file->IsZombie());
    const YAML::Node stored = TRestMetadata::ReadMetadata(file.get(), "readouts");
    ASSERT_TRUE(stored.IsMap() && stored["readouts"]);
    TRestDetectorReadoutManager reloaded("readouts", stored);
    reloaded.LoadFromFile(file.get());
    ASSERT_TRUE(reloaded.HasReadout("veto"));
    check(reloaded.GetReadout("veto"), "written by the manager");
}

namespace {
/// The DAQ channel of the node TGeoManager::FindNode gives (with gGeoManager the geometry, as GeometryLock),
/// by unique ID or by path; -1 for none or the top
int FindNodeChannel(const TRestDetectorReadout& readout, double x, double y, double z) {
    TGeoManager* geometry = readout.GetGeoManager();
    TGeoManager* previous = gGeoManager;
    gGeoManager = geometry;
    const TGeoNode* node = geometry->FindNode(x, y, z);
    const std::string path = geometry->GetPath();
    gGeoManager = previous;
    if (!node || node == geometry->GetTopNode()) return -1;
    int physicalID = static_cast<int>(node->GetUniqueID());
    if (!readout.fPathToPhysicalIDMap.empty()) {
        const auto it = readout.fPathToPhysicalIDMap.find(path);
        physicalID = it == readout.fPathToPhysicalIDMap.end() ? -1 : it->second;
    }
    if (physicalID < 0) return -1;
    return readout.GetDAQID(physicalID);
}
}  // namespace

TEST(DetectorReadout, PositionToChannelWithoutTheLock) {
    // The channels of positions searched in the geometry without the lock (LocateNode) are those of
    // TGeoManager::FindNode: random points on the Micromegas planes (within their thickness), in the gas
    // and outside, with the planes rotated about their normal and other normals
    for (const std::string normal : {"[0, 0, 1]", "[0, -1, 0]", "[1, 0, 0]"}) {
        for (const std::string rotation : {"0 deg", "30 deg", "45 deg"}) {
            YAML::Node node = ReadoutNode(normal);
            node["readoutParameters"]["globalRotation"] = rotation;
            node["readoutParameters"]["positionRelative"] = YAML::Load("[0.3, -0.2, 0.1]");
            TRestMicromegasReadout readout("mmTest", node);
            readout.BuildGeometry();
            ASSERT_TRUE(readout.CanLocateUnlocked()) << normal << " " << rotation;
            const int axisX = readout.fReadoutParams.GetStripAxisX();
            const int axisY = readout.fReadoutParams.GetStripAxisY();
            const int axisNormal = readout.fReadoutParams.GetNormalAxis();
            const double sign = readout.fReadoutParams.GetNormalSign();
            const double heights[6] = {0, 0.04, -0.04, 0.06 * sign, 10 * sign, -10 * sign};
            TRandom3 random(3);
            int channels = 0;
            for (int p = 0; p < 4000; p++) {
                double position[3];
                position[axisX] = random.Uniform(-4, 4);
                position[axisY] = random.Uniform(-4, 4);
                const int h = static_cast<int>(random.Integer(6));
                position[axisNormal] = readout.fReadoutParams.fPositionRelative[axisNormal] + heights[h];
                const int expected = FindNodeChannel(readout, position[0], position[1], position[2]);
                EXPECT_EQ(readout.GetChannelFromPosition(position[0], position[1], position[2]), expected)
                    << normal << " " << rotation << ", point " << position[0] << " " << position[1] << " "
                    << position[2];
                if (expected >= 0) channels++;
            }
            EXPECT_GT(channels, 400) << normal << " " << rotation;  // ~600: half the points on the plane
        }
    }

    // A GDML readout, its channels by path
    const auto veto = BuildVetoReadout(", readoutVolume: lightGuide");
    ASSERT_TRUE(veto->CanLocateUnlocked());
    ASSERT_FALSE(veto->fPathToPhysicalIDMap.empty());
    TRandom3 random(5);
    int channels = 0;
    for (int p = 0; p < 4000; p++) {
        const double x = random.Uniform(-300, 300);
        const double y = random.Uniform(-60, 60);
        const double z = random.Uniform(-120, 120);
        const int expected = FindNodeChannel(*veto, x, y, z);
        EXPECT_EQ(veto->GetChannelFromPosition(x, y, z), expected) << x << " " << y << " " << z;
        if (expected >= 0) channels++;
    }
    EXPECT_GT(channels, 60);  // ~115: the scintillators, 3 % of the volume
}

TEST(DetectorMedium, FixedChargeResponse) {
    const YAML::Node node = YAML::Load(
        "name: ArIso\n"
        "pressure: 1.4 bar\n"
        "charge: {wValue: 26.2 eV, fanoFactor: 0.2, driftVelocity: 1.2 mm/us, longDiff: 0.03, "
        "transDiff: 0.04, attachment: 0.1}\n"
        "light: {attenuationLength: 3 m, effectiveLightSpeed: 150 mm/us}\n");
    TRestDetectorMedium medium("medium", node);
    EXPECT_EQ(medium.GetName(), "ArIso");
    EXPECT_TRUE(medium.IsGas());
    EXPECT_DOUBLE_EQ(medium.GetPressure(), 1.4);

    const auto& charge = medium.GetChargeResponse("test");
    EXPECT_NEAR(charge.GetWValue(), 0.0262, 1e-12);  // keV
    EXPECT_DOUBLE_EQ(charge.GetFanoFactor(), 0.2);
    EXPECT_FALSE(charge.HasTransportTables());
    EXPECT_DOUBLE_EQ(charge.GetDriftVelocity(), 1.2);
    EXPECT_DOUBLE_EQ(charge.GetLongitudinalDiffusion(), 0.03);
    EXPECT_DOUBLE_EQ(charge.GetTransversalDiffusion(), 0.04);
    EXPECT_DOUBLE_EQ(charge.GetAttachment(), 0.1);
    // Without tables the fixed values for any field, no Townsend and only electrons
    EXPECT_DOUBLE_EQ(charge.GetDriftVelocity(50.), 1.2);
    EXPECT_DOUBLE_EQ(charge.GetTownsend(50.), 0);
    EXPECT_THROW(charge.GetDriftVelocity(50., "ion"), std::runtime_error);
    EXPECT_THROW(charge.GetGainTable(0.05), std::runtime_error);

    const auto& light = medium.GetLightResponse("test");
    EXPECT_DOUBLE_EQ(light.GetAttenuationLength(), 3000);
    EXPECT_DOUBLE_EQ(light.GetEffectiveLightSpeed(), 150);
    // Without scintillation profiles the photons are emitted at once
    TRandom3 random(3);
    EXPECT_EQ(light.GetScintillationProfile(11), nullptr);
    EXPECT_DOUBLE_EQ(light.GetScintillationTime(11, random), 0);

    // Scintillation profiles per particle: default (fast) and nuclei (slow, no rise time)
    const TRestDetectorLightResponse scintillator(
        "light", YAML::Load("{lightYield: 10, scintillation: ["
                            "{components: [{fraction: 1, riseTime: 1 ns, decayTime: 2 ns}]},"
                            "{particles: [alpha, ion], components: [{fraction: 0.5, decayTime: 10 ns},"
                            "{fraction: 0.5, decayTime: 100 ns}]}]}"));
    const auto* fast = scintillator.GetScintillationProfile(11);
    const auto* slow = scintillator.GetScintillationProfile(1000180400);  // Ar40 recoil
    ASSERT_NE(fast, nullptr);
    ASSERT_NE(slow, nullptr);
    EXPECT_TRUE(fast->IsDefault());
    EXPECT_FALSE(slow->IsDefault());
    EXPECT_EQ(scintillator.GetScintillationProfile(0), fast);           // unknown particle (data)
    EXPECT_EQ(scintillator.GetScintillationProfile(1000020040), slow);  // alpha
    // Mean emission time: decay + rise (us)
    const int n = 20000;
    double fastMean = 0, slowMean = 0;
    for (int i = 0; i < n; i++) {
        const double t = scintillator.GetScintillationTime(13, random);
        ASSERT_GE(t, 0);
        fastMean += t / n;
        slowMean += scintillator.GetScintillationTime(1000020040, random) / n;
    }
    EXPECT_NEAR(fastMean, 0.003, 0.0002);
    EXPECT_NEAR(slowMean, 0.055, 0.003);
    // Errors: fractions not adding up to 1, unknown particle, two defaults, negative time
    EXPECT_THROW(TRestDetectorLightResponse(
                     "l", YAML::Load("{scintillation: [{components: [{fraction: 0.5, decayTime: 2 ns}]}]}")),
                 std::runtime_error);
    EXPECT_THROW(TRestDetectorLightResponse("l", YAML::Load("{scintillation: [{particles: [electron], "
                                                            "components: [{decayTime: 2 ns}]}]}")),
                 std::runtime_error);
    EXPECT_THROW(TRestDetectorLightResponse("l", YAML::Load("{scintillation: ["
                                                            "{components: [{decayTime: 2 ns}]},"
                                                            "{components: [{decayTime: 3 ns}]}]}")),
                 std::runtime_error);
    EXPECT_THROW(
        TRestDetectorLightResponse("l", YAML::Load("{scintillation: [{components: [{decayTime: -2 ns}]}]}")),
        std::runtime_error);

    // Without name, the name of the instance (as any metadata)
    EXPECT_EQ(TRestDetectorMedium("m", YAML::Load("{charge: {wValue: 26 eV}}")).GetName(), "m");
    // Errors: negative parameters, pressure of a solid
    EXPECT_THROW(TRestDetectorMedium("m", YAML::Load("{name: a, charge: {wValue: -1}}")), std::runtime_error);
    EXPECT_THROW(TRestDetectorMedium("m", YAML::Load("{name: a, state: solid, pressure: 2 bar}")),
                 std::runtime_error);
    TRestDetectorMedium noCharge("m", YAML::Load("{name: a}"));
    EXPECT_EQ(noCharge.GetChargeResponse(), nullptr);
    EXPECT_THROW(noCharge.GetChargeResponse("test"), std::runtime_error);
}

// The readout and the charge medium of a process, found in its manager (FindReadout, FindCharge)
TEST(DetectorMedium, FindReadoutAndCharge) {
    auto detector = MakeDetector();
    std::string name;
    EXPECT_EQ(TRestDetectorReadoutManager::FindReadout(detector.manager.get(), name, "test"),
              detector.readout);
    EXPECT_EQ(name, "mmTest");  // the readout of the data, stored by the process
    EXPECT_THROW(TRestDetectorReadoutManager::FindReadout(nullptr, name, "test"), std::runtime_error);
    EXPECT_EQ(TRestDetectorMedium::FindCharge(detector.manager.get(), "", "test").GetName(), "ArIso");
    EXPECT_THROW(TRestDetectorMedium::FindCharge(nullptr, "", "test"), std::runtime_error);
    EXPECT_THROW(TRestDetectorMedium::FindCharge(detector.manager.get(), "Other", "test"),
                 std::runtime_error);
    // Without wValue
    auto noWValue = MakeDetector("{driftVelocity: 10}");
    EXPECT_THROW(TRestDetectorMedium::FindCharge(noWValue.manager.get(), "", "test"), std::runtime_error);
}

TEST(DetectorMedium, DiffuseElectron) {
    TRandom3 random(5);
    // Without diffusion and attachment the electron stays where it is
    XYZVector position(1, 2, 30);
    ASSERT_TRUE(
        TRestDetectorChargeResponse::DiffuseElectron(position, XYZVector(0, 0, 1), 30, 0, 0, 0, random));
    EXPECT_NEAR((position - XYZVector(1, 2, 30)).R(), 0, 1e-12);

    // Gaussian spread sigma = D sqrt(distance), D in sqrt(cm) and distance in mm
    const double distance = 40, longDiff = 0.03, transDiff = 0.05;
    const int n = 20000;
    double sumX2 = 0, sumZ = 0, sumZ2 = 0;
    for (int i = 0; i < n; i++) {
        XYZVector p(0, 0, distance);
        ASSERT_TRUE(TRestDetectorChargeResponse::DiffuseElectron(p, XYZVector(0, 0, 1), distance, longDiff,
                                                                 transDiff, 0, random));
        sumX2 += p.X() * p.X();
        sumZ += p.Z();
        sumZ2 += (p.Z() - distance) * (p.Z() - distance);
    }
    const double sigmaT = 10 * transDiff * std::sqrt(distance / 10);
    const double sigmaL = 10 * longDiff * std::sqrt(distance / 10);
    EXPECT_NEAR(std::sqrt(sumX2 / n), sigmaT, 0.03 * sigmaT);
    EXPECT_NEAR(std::sqrt(sumZ2 / n), sigmaL, 0.03 * sigmaL);
    EXPECT_NEAR(sumZ / n, distance, 0.02);

    // Attachment: survival exp(-attachment * distance(cm))
    int survived = 0;
    for (int i = 0; i < n; i++) {
        XYZVector p(0, 0, distance);
        survived +=
            TRestDetectorChargeResponse::DiffuseElectron(p, XYZVector(0, 0, 1), distance, 0, 0, 0.2, random);
    }
    EXPECT_NEAR(survived / double(n), std::exp(-0.2 * distance / 10), 0.015);
}

// ============================================================================
// Hits processes
// ============================================================================

TEST(DetectorHitsDriftProcess, ElectronsWithoutFluctuations) {
    auto detector = MakeDetector(kChargeNoDiffusion);
    AnalysisTree analysis;
    TRestDetectorHitsDriftProcess drift(
        "drift", YAML::Load("{fluctuations: none, maxHits: 1000, seed: 3, observables: [NHitsOutside]}"));
    drift.SetManager(detector.manager.get());
    drift.SetRunInfo(&analysis.run);
    drift.Initialize();
    EXPECT_EQ(drift.fMediumName, "ArIso");

    TRestDetectorHitsEvent input, output;
    input.SetID(1);
    input.AddHit(1, 2, 20, 5.9, 0.5);
    input.AddHit(0, 0, -1, 1);  // behind the readout plane
    input.AddHit(0, 0, 60, 1);  // beyond the cathode
    ASSERT_TRUE(drift.ProcessEvent(input, output));

    EXPECT_EQ(output.GetID(), 1);
    EXPECT_EQ(analysis.Get<int>("drift_NHitsOutside"), 2);
    EXPECT_DOUBLE_EQ(drift.fDriftVelocity, 10);  // from the medium
    // energy / W electrons, each one with the energy W, on the readout plane below the hit (no diffusion)
    // at its arrival time 0.5 + 20 / 10
    EXPECT_EQ(output.GetNumberOfHits(), (size_t)std::lround(5.9 / 0.0262));
    EXPECT_NEAR(TotalEnergy(output), 5.9, 1e-3);
    for (size_t n = 0; n < output.GetNumberOfHits(); n++) {
        EXPECT_NEAR(output.GetX(n), 1, 1e-5);
        EXPECT_NEAR(output.GetY(n), 2, 1e-5);
        EXPECT_NEAR(output.GetZ(n), 0, 1e-5);
        EXPECT_NEAR(output.GetTime(n), 2.5, 1e-6);
    }

    // maxHits: each electron carries the energy of several
    TRestDetectorHitsEvent big, bigOutput;
    big.AddHit(0, 0, 10, 100);
    ASSERT_TRUE(drift.ProcessEvent(big, bigOutput));
    EXPECT_EQ(analysis.Get<int>("drift_NHitsOutside"), 0);  // reset at each event
    EXPECT_EQ(bigOutput.GetNumberOfHits(), 1000u);
    EXPECT_NEAR(TotalEnergy(bigOutput), 100, 1e-2);
    // maxHits counts only the energy drifted: the hit beyond the cathode does not halve the electrons
    big.AddHit(0, 0, 60, 100);
    TRestDetectorHitsEvent partlyOutside;
    ASSERT_TRUE(drift.ProcessEvent(big, partlyOutside));
    EXPECT_EQ(analysis.Get<int>("drift_NHitsOutside"), 1);
    EXPECT_EQ(partlyOutside.GetNumberOfHits(), 1000u);
    EXPECT_NEAR(TotalEnergy(partlyOutside), 100, 1e-2);

    // Only hits outside the drift volume: rejected
    TRestDetectorHitsEvent outside, outsideOutput;
    outside.AddHit(0, 0, -3, 5);
    EXPECT_FALSE(drift.ProcessEvent(outside, outsideOutput));

    // A given transport: used instead of the one of the medium (written with the value used)
    TRestDetectorHitsDriftProcess given("drift", YAML::Load("{fluctuations: none, diffusion: false, "
                                                            "driftVelocity: 20 mm/us, attachment: 0.5}"));
    given.SetManager(detector.manager.get());
    given.Initialize();
    EXPECT_DOUBLE_EQ(given.fDriftVelocity, 20);
    EXPECT_DOUBLE_EQ(given.fAttachment, 0.5);
    EXPECT_DOUBLE_EQ(given.fLongitudinalDiffusion, drift.fLongitudinalDiffusion);  // from the medium
    EXPECT_DOUBLE_EQ(given.GetYAMLNode()["driftVelocity"].as<double>(), 20);
    TRestDetectorHitsEvent oneHit, givenOutput;
    oneHit.AddHit(1, 2, 20, 0.0262, 0.5);
    ASSERT_TRUE(given.ProcessEvent(oneHit, givenOutput));
    ASSERT_EQ(givenOutput.GetNumberOfHits(), 1u);  // the whole hit (diffusion false)
    EXPECT_NEAR(givenOutput.GetTime(0), 0.5 + 20. / 20, 1e-6);
    EXPECT_NEAR(givenOutput.GetEnergy(0), 0.0262 * std::exp(-0.5 * 2), 1e-9);  // 0.5 / cm over 2 cm
    TRestDetectorHitsDriftProcess zero("drift", YAML::Load("{driftVelocity: 0}"));
    zero.SetManager(detector.manager.get());
    EXPECT_THROW(zero.Initialize(), std::runtime_error);
}

TEST(DetectorHitsDriftProcess, DiffusionIsSeeded) {
    auto detector = MakeDetector(kChargeDiffusion);
    const YAML::Node node = YAML::Load("{fluctuations: fano, seed: 11}");
    TRestDetectorHitsDriftProcess drift("drift", node);
    drift.SetManager(detector.manager.get());
    drift.Initialize();
    EXPECT_DOUBLE_EQ(drift.fLongitudinalDiffusion, 0.03);
    EXPECT_DOUBLE_EQ(drift.fTransversalDiffusion, 0.04);

    TRestDetectorHitsEvent input, first, second;
    input.SetID(7);
    input.AddHit(0, 0, 30, 5.9);
    ASSERT_TRUE(drift.ProcessEvent(input, first));
    ASSERT_TRUE(drift.ProcessEvent(input, second));

    // Same seed and event: the same electrons
    ASSERT_EQ(first.GetNumberOfHits(), second.GetNumberOfHits());
    for (size_t n = 0; n < first.GetNumberOfHits(); n++) {
        EXPECT_FLOAT_EQ(first.GetX(n), second.GetX(n));
        EXPECT_FLOAT_EQ(first.GetTime(n), second.GetTime(n));
    }
    // Fano fluctuation of the number of electrons and the diffusion around the hit: transversal in the
    // position on the plane, longitudinal in the arrival time (distance / 10, between the plane and the
    // cathode)
    EXPECT_NEAR(TotalEnergy(first), 5.9, 1.0);
    EXPECT_NEAR(first.GetMeanPositionX(), 0, 0.3);
    EXPECT_GT(first.GetSigmaX(), 0);
    double meanTime = 0;
    for (size_t n = 0; n < first.GetNumberOfHits(); n++) {
        EXPECT_NEAR(first.GetZ(n), 0, 1e-5);
        EXPECT_GE(first.GetTime(n), -1e-6);
        EXPECT_LE(first.GetTime(n), (kThickness / 2 + kGasThickness) / 10 + 1e-4);
        meanTime += first.GetTime(n) / first.GetNumberOfHits();
    }
    EXPECT_NEAR(meanTime, 3, 0.03);

    // Without diffusion: the whole hit on the readout plane below it at 30 / 10 us, with its charge
    auto attaching = MakeDetector(
        "{wValue: 26.2 eV, fanoFactor: 0.2, driftVelocity: 10, longDiff: 0.03, transDiff: 0.04, "
        "attachment: 0.1}");
    TRestDetectorHitsDriftProcess whole("drift", YAML::Load("{fluctuations: none, diffusion: false}"));
    whole.SetManager(attaching.manager.get());
    whole.Initialize();
    TRestDetectorHitsEvent projected;
    input.AddHit(0, 0, -1, 1);  // behind the readout plane: removed
    ASSERT_TRUE(whole.ProcessEvent(input, projected));
    ASSERT_EQ(projected.GetNumberOfHits(), 1u);
    EXPECT_NEAR(projected.GetX(0), 0, 1e-5);
    EXPECT_NEAR(projected.GetZ(0), 0, 1e-5);
    EXPECT_NEAR(projected.GetTime(0), 3, 1e-6);
    EXPECT_NEAR(projected.GetEnergy(0), 5.9 * std::exp(-0.1 * 3), 1e-4);  // mean attachment over 3 cm

    // Fano fluctuations need fanoFactor > 0
    auto noFano = MakeDetector("{wValue: 26.2 eV, driftVelocity: 10}");
    TRestDetectorHitsDriftProcess fano("drift", YAML::Load("{fluctuations: fano}"));
    fano.SetManager(noFano.manager.get());
    EXPECT_THROW(fano.Initialize(), std::runtime_error);
    TRestDetectorHitsDriftProcess noManager("drift", YAML::Load("{}"));
    EXPECT_THROW(noManager.Initialize(), std::runtime_error);

    // Constant spreads without diffusion of the medium: gaussian widths transSpread on the readout plane
    // and longSpread / driftVelocity in the arrival time, around the hit below 30 mm at 3 us
    auto still = MakeDetector(kChargeNoDiffusion);
    TRestDetectorHitsDriftProcess spread(
        "drift", YAML::Load("{fluctuations: none, maxHits: 0, transSpread: 0.5 mm, longSpread: 2 mm, "
                            "seed: 5}"));
    spread.SetManager(still.manager.get());
    spread.Initialize();
    EXPECT_DOUBLE_EQ(spread.fTransSpread, 0.5);
    TRestDetectorHitsEvent big, spreadOutput;
    big.AddHit(0, 0, 30, 100);
    ASSERT_TRUE(spread.ProcessEvent(big, spreadOutput));
    double sumX2 = 0, sumY2 = 0, sumT = 0, sumT2 = 0;
    const size_t nHits = spreadOutput.GetNumberOfHits();
    for (size_t n = 0; n < nHits; n++) {
        EXPECT_NEAR(spreadOutput.GetZ(n), 0, 1e-5);
        sumX2 += spreadOutput.GetX(n) * spreadOutput.GetX(n);
        sumY2 += spreadOutput.GetY(n) * spreadOutput.GetY(n);
        sumT += spreadOutput.GetTime(n);
        sumT2 += (spreadOutput.GetTime(n) - 3) * (spreadOutput.GetTime(n) - 3);
    }
    ASSERT_GT(nHits, 3000u);
    EXPECT_NEAR(std::sqrt(sumX2 / nHits), 0.5, 0.03);
    EXPECT_NEAR(std::sqrt(sumY2 / nHits), 0.5, 0.03);
    EXPECT_NEAR(sumT / nHits, 3, 0.01);
    EXPECT_NEAR(std::sqrt(sumT2 / nHits), 0.2, 0.012);

    // Spreads: >= 0 and only with the gaussian diffusion
    TRestDetectorHitsDriftProcess negative("drift", YAML::Load("{transSpread: -1}"));
    negative.SetManager(still.manager.get());
    EXPECT_THROW(negative.Initialize(), std::runtime_error);
    TRestDetectorHitsDriftProcess projectedSpread("drift",
                                                  YAML::Load("{diffusion: false, longSpread: 0.1 mm}"));
    projectedSpread.SetManager(still.manager.get());
    EXPECT_THROW(projectedSpread.Initialize(), std::runtime_error);
}

namespace {
/// Drift response of a grid x, y in [-10, 10] mm, z in [0, 50] mm, 2 x 2 x 2 nodes, 4 bins (no file)
TRestDetectorDriftResponse SmallDriftResponse(const std::string& responseFile) {
    return TRestDetectorDriftResponse(
        "drift", YAML::Load("{fieldMap: field.txt, responseFile: \"" + responseFile +
                            "\", xRange: [-10 mm, 10 mm], yRange: [-10 mm, 10 mm], zRange: [0 mm, 50 mm], "
                            "gridStep: [20 mm, 20 mm, 50 mm], positionBins: 4, timeBins: 4}"));
}

/// The 4 nodes of a layer k of the small response with `arrived` of 100 electrons at (u, v, t)
void SetLayer(TRestDetectorDriftResponse& response, int k, int arrived,
              const std::array<double, 3>& arrival) {
    for (int j = 0; j < 2; j++) {
        for (int i = 0; i < 2; i++) {
            response.SetNode(response.NodeIndex(i, j, k), 100,
                             std::vector<std::array<double, 3>>(arrived, arrival));
        }
    }
}
}  // namespace

TEST(DetectorDriftResponse, WriteReadAndSample) {
    const std::string fileName = std::string(TESTS_WORK_DIR) + "/DriftResponse_WriteReadAndSample.root";
    auto response = SmallDriftResponse(fileName);
    EXPECT_EQ(response.GetNumberOfNodes(), 8u);
    EXPECT_DOUBLE_EQ(response.GetNodePosition(response.NodeIndex(1, 0, 1)).X(), 10);
    EXPECT_DOUBLE_EQ(response.GetNodePosition(response.NodeIndex(1, 0, 1)).Z(), 50);
    // Readout plane axes: normal +z gives u = x, v = y
    const auto [u, v] = TRestDetectorDriftResponse::PlaneAxes({0, 0, 2});
    EXPECT_NEAR(u.X(), 1, 1e-12);
    EXPECT_NEAR(v.Y(), 1, 1e-12);

    // The histograms of a node over the range of its arrivals
    response.SetNode(0, 10, {{0, 0, 0}, {1, 1, 1}});
    const auto& node = response.fNodes[0];
    EXPECT_EQ(node.fArrived, 2);
    EXPECT_EQ(node.fPositionCounts[0], 1);
    EXPECT_EQ(node.fPositionCounts[3 + 4 * 3], 1);
    EXPECT_EQ(node.fTimeCounts[3], 1);
    // Its summary from the bin centres (0.125 and 0.875 mm, us): survival 2 / 10
    const auto summary = response.GetNodeSummary(0);
    EXPECT_NEAR(summary.fSurvival, 0.2, 1e-12);
    EXPECT_NEAR(summary.fMeanU, 0.5, 1e-12);
    EXPECT_NEAR(summary.fMeanV, 0.5, 1e-12);
    EXPECT_NEAR(summary.fMeanT, 0.5, 1e-12);
    EXPECT_NEAR(summary.fSigmaU, 0.375, 1e-12);
    EXPECT_NEAR(summary.fSigmaT, 0.375, 1e-12);

    // All the electrons of the readout side arrive (u = 1, v = -2 mm at 0 us), half of those of the cathode
    // side (at 5 us)
    SetLayer(response, 0, 100, {1, -2, 0});
    SetLayer(response, 1, 50, {1, -2, 5});
    response.fMedium = "ArIso";
    {
        std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "RECREATE"));
        response.Write(file.get(), YAML::Load("{program: test}"));
    }
    std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "READ"));
    const auto read = TRestDetectorDriftResponse::Read(file.get());
    EXPECT_EQ(read.fMedium, "ArIso");
    ASSERT_EQ(read.fNodes.size(), 8u);
    EXPECT_EQ(read.fNodes[read.NodeIndex(0, 1, 1)].fArrived, 50);
    const auto cathode = read.GetNodeSummary(read.NodeIndex(0, 1, 1));
    EXPECT_NEAR(cathode.fSurvival, 0.5, 1e-12);
    EXPECT_NEAR(cathode.fMeanU, 1, 1e-12);
    EXPECT_NEAR(cathode.fMeanV, -2, 1e-12);
    EXPECT_NEAR(cathode.fMeanT, 5, 1e-12);
    EXPECT_NEAR(cathode.fSigmaU, 0, 1e-12);
    // The summary in the tree, to draw the response
    auto* tree = file->Get<TTree>("DriftResponse");
    ASSERT_NE(tree, nullptr);
    EXPECT_EQ(tree->Draw("meanT", "z == 50 && x == -10 && y == 10", "goff"), 1);
    EXPECT_NEAR(tree->GetV1()[0], 5, 1e-12);

    EXPECT_TRUE(read.Contains({0, 0, 25}));
    EXPECT_FALSE(read.Contains({0, 0, 51}));
    EXPECT_FALSE(read.Contains({11, 0, 0}));
    EXPECT_NEAR(read.GetSurvival({0, 0, 0}), 1, 1e-12);
    EXPECT_NEAR(read.GetSurvival({3, -4, 50}), 0.5, 1e-12);
    EXPECT_NEAR(read.GetSurvival({0, 0, 25}), 0.75, 1e-12);
    EXPECT_EQ(read.GetSurvival({0, 0, 60}), 0);

    // At z = 25 mm a node of each layer, the cathode side with weight 0.5 * 0.5 / (0.5 + 0.25) = 1/3
    TRandom3 random(1);
    int late = 0;
    const int samples = 6000;
    for (int i = 0; i < samples; i++) {
        double du = 0, dv = 0, time = -1;
        ASSERT_TRUE(read.SampleArrival({0, 0, 25}, random, du, dv, time));
        EXPECT_DOUBLE_EQ(du, 1);
        EXPECT_DOUBLE_EQ(dv, -2);
        ASSERT_TRUE(time == 0 || time == 5) << time;
        if (time == 5) late++;
    }
    EXPECT_NEAR(static_cast<double>(late) / samples, 1. / 3, 0.03);
    double du, dv, time;
    EXPECT_FALSE(read.SampleArrival({0, 0, 60}, random, du, dv, time));

    // Configuration errors
    EXPECT_THROW(TRestDetectorDriftResponse("drift", YAML::Load("{fieldMap: f.txt, responseFile: r.root, "
                                                                "xRange: [1 mm, 0 mm], yRange: [0 mm, 1 mm], "
                                                                "zRange: [0 mm, 1 mm]}")),
                 std::runtime_error);
    const std::string twoSteps =
        "{fieldMap: f.txt, responseFile: r.root, xRange: [0 mm, 1 mm], yRange: [0 mm, 1 mm], "
        "zRange: [0 mm, 1 mm], gridStep: [1 mm, 1 mm]}";
    EXPECT_THROW(TRestDetectorDriftResponse("drift", YAML::Load(twoSteps)), std::runtime_error);
    const std::string manyElectrons =
        "{fieldMap: f.txt, responseFile: r.root, xRange: [0 mm, 1 mm], yRange: [0 mm, 1 mm], "
        "zRange: [0 mm, 1 mm], gridStep: [1 mm, 1 mm, 1 mm], electrons: 70000}";  // counts of 16 bits
    EXPECT_THROW(TRestDetectorDriftResponse("drift", YAML::Load(manyElectrons)), std::runtime_error);

    // gridStep: the fewest equal steps not larger than it (at least 2 nodes); x and y not given (the readout
    // area, set with SetRange): no nodes until they are set, and the file keeps them
    TRestDetectorDriftResponse onReadout(
        "drift", YAML::Load("{fieldMap: f.txt, responseFile: r.root, zRange: [0 mm, 10 mm], "
                            "gridStep: [3 mm, 30 mm, 4 mm]}"));
    EXPECT_FALSE(onReadout.HasRange(0));
    EXPECT_TRUE(onReadout.HasRange(2));
    EXPECT_EQ(onReadout.fGridNodes[2], 4);  // 10 mm in 3 steps of 3.33 mm
    EXPECT_EQ(onReadout.GetNumberOfNodes(), 0u);
    EXPECT_FALSE(onReadout.Contains({0, 0, 5}));
    onReadout.SetRange(0, -6, 6);
    onReadout.SetRange(1, -6, 6);
    EXPECT_EQ(onReadout.fGridNodes[0], 5);  // 12 mm in 4 steps of 3 mm (exact)
    EXPECT_EQ(onReadout.fGridNodes[1], 2);
    EXPECT_EQ(onReadout.GetNumberOfNodes(), 40u);
    EXPECT_DOUBLE_EQ(onReadout.GetNodePosition(onReadout.NodeIndex(1, 0, 0)).X(), -3);
    for (size_t index = 0; index < onReadout.GetNumberOfNodes(); index++) onReadout.SetNode(index, 1, {});
    const std::string onReadoutFile = std::string(TESTS_WORK_DIR) + "/DriftResponse_OnReadout.root";
    {
        std::unique_ptr<TFile> out(TFile::Open(onReadoutFile.c_str(), "RECREATE"));
        onReadout.Write(out.get(), YAML::Load("{program: test}"));
    }
    std::unique_ptr<TFile> in(TFile::Open(onReadoutFile.c_str(), "READ"));
    const auto readOnReadout = TRestDetectorDriftResponse::Read(in.get());
    EXPECT_EQ(readOnReadout.GetNumberOfNodes(), 40u);
    EXPECT_DOUBLE_EQ(readOnReadout.fXRange.first, -6);
    EXPECT_THROW(onReadout.SetRange(0, 1, 1), std::runtime_error);
}

TEST(DetectorHitsDriftProcess, ElectronsFromTheResponse) {
    auto detector = MakeDetector(kChargeNoDiffusion);
    const std::string fileName = std::string(TESTS_WORK_DIR) + "/DriftResponse_Process.root";
    {
        // Every electron arrives displaced by (0.5, -0.25) mm (u = x, v = y for the normal +z) after 3 us
        auto response = SmallDriftResponse(fileName);
        SetLayer(response, 0, 100, {0.5, -0.25, 3});
        SetLayer(response, 1, 100, {0.5, -0.25, 3});
        std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "RECREATE"));
        response.Write(file.get(), YAML::Load("{program: test}"));
    }
    TRestDetectorHitsDriftProcess drift(
        "drift", YAML::Load("{responseFile: \"" + fileName + "\", fluctuations: none, seed: 3}"));
    drift.SetManager(detector.manager.get());
    drift.Initialize();
    EXPECT_EQ(drift.fMediumName, "ArIso");

    TRestDetectorHitsEvent input, output;
    input.SetID(2);
    input.AddHit(1, 2, 20, 5.9, 0.5);
    input.AddHit(0, 0, 60, 1);  // out of the grid of the response
    ASSERT_TRUE(drift.ProcessEvent(input, output));
    EXPECT_EQ(output.GetID(), 2);
    // energy / W electrons on the readout plane, displaced, at 0.5 + 3 us
    EXPECT_EQ(output.GetNumberOfHits(), (size_t)std::lround(5.9 / 0.0262));
    EXPECT_NEAR(TotalEnergy(output), 5.9, 1e-3);
    for (size_t n = 0; n < output.GetNumberOfHits(); n++) {
        EXPECT_NEAR(output.GetX(n), 1.5, 1e-5);
        EXPECT_NEAR(output.GetY(n), 1.75, 1e-5);
        EXPECT_NEAR(output.GetZ(n), 0, 1e-5);
        EXPECT_NEAR(output.GetTime(n), 3.5, 1e-6);
    }

    // Only hits out of the grid: rejected
    TRestDetectorHitsEvent outside, outsideOutput;
    outside.AddHit(0, 0, 60, 5);
    EXPECT_FALSE(drift.ProcessEvent(outside, outsideOutput));

    // Errors: no response file, diffusion false with a response
    TRestDetectorHitsDriftProcess noFile("drift", YAML::Load("{responseFile: none.root}"));
    noFile.SetManager(detector.manager.get());
    EXPECT_ANY_THROW(noFile.Initialize());
    TRestDetectorHitsDriftProcess whole("drift",
                                        YAML::Load("{responseFile: \"" + fileName + "\", diffusion: false}"));
    whole.SetManager(detector.manager.get());
    EXPECT_ANY_THROW(whole.Initialize());
    // A transport with a response: not used
    TRestDetectorHitsDriftProcess velocity(
        "drift", YAML::Load("{responseFile: \"" + fileName + "\", driftVelocity: 20 mm/us}"));
    velocity.SetManager(detector.manager.get());
    EXPECT_THROW(velocity.Initialize(), std::runtime_error);
    // Written without the transport (negative: not used)
    EXPECT_LT(drift.GetYAMLNode()["driftVelocity"].as<double>(), 0);
}

TEST(DetectorHitsSmearingProcess, OneGainPerEvent) {
    TRestDetectorHitsSmearingProcess smearing(
        "smearing", YAML::Load("{energyReference: 5.9 keV, resolutionReference: 15, seed: 42}"));
    smearing.Initialize();

    TRestDetectorHitsEvent input;
    input.AddHit(1, 2, 3, 2.0, 0.1);
    input.AddHit(4, 5, 6, 3.9, 0.2);

    // Deterministic with the seed and the same gain for all the hits; positions and times unchanged
    TRestDetectorHitsEvent first, second;
    input.SetID(1);
    ASSERT_TRUE(smearing.ProcessEvent(input, first));
    ASSERT_TRUE(smearing.ProcessEvent(input, second));
    ASSERT_EQ(first.GetNumberOfHits(), 2u);
    EXPECT_FLOAT_EQ(first.GetEnergy(0), second.GetEnergy(0));
    EXPECT_NEAR(first.GetEnergy(0) / 2.0, first.GetEnergy(1) / 3.9, 1e-5);
    EXPECT_FLOAT_EQ(first.GetX(1), 4);
    EXPECT_FLOAT_EQ(first.GetTime(1), 0.2);

    // Relative spread FWHM / 2.355 at the reference energy
    const int n = 4000;
    double sum = 0, sum2 = 0;
    for (int i = 0; i < n; i++) {
        TRestDetectorHitsEvent output;
        input.SetID(i);
        ASSERT_TRUE(smearing.ProcessEvent(input, output));
        const double gain = TotalEnergy(output) / 5.9;
        sum += gain;
        sum2 += gain * gain;
    }
    const double mean = sum / n;
    const double sigma = std::sqrt(sum2 / n - mean * mean);
    EXPECT_NEAR(mean, 1, 0.006);
    EXPECT_NEAR(sigma, 0.15 / 2.35482, 0.006);

    // No resolution: no smearing
    TRestDetectorHitsSmearingProcess none("smearing", YAML::Load("{resolutionReference: 0, seed: 1}"));
    none.Initialize();
    TRestDetectorHitsEvent output;
    ASSERT_TRUE(none.ProcessEvent(input, output));
    EXPECT_NEAR(TotalEnergy(output), 5.9, 1e-5);
}

TEST(DetectorHitsSmearingProcess, SubtractFano) {
    auto detector = MakeDetector(kChargeNoDiffusion);
    // Resolution below the Fano contribution at this energy: not smeared
    TRestDetectorHitsSmearingProcess smearing(
        "smearing",
        YAML::Load("{energyReference: 5.9 keV, resolutionReference: 0.5, subtractFano: true, seed: 3}"));
    smearing.SetManager(detector.manager.get());
    smearing.Initialize();
    EXPECT_EQ(smearing.fMediumName, "ArIso");

    TRestDetectorHitsEvent input, output;
    input.AddHit(0, 0, 0, 5.9);
    ASSERT_TRUE(smearing.ProcessEvent(input, output));
    EXPECT_NEAR(TotalEnergy(output), 5.9, 1e-5);

    TRestDetectorHitsSmearingProcess noManager("smearing", YAML::Load("{subtractFano: true}"));
    EXPECT_THROW(noManager.Initialize(), std::runtime_error);

    // With a constant term: only the constant term for the events below the Fano contribution
    TRestDetectorHitsSmearingProcess constant(
        "smearing", YAML::Load("{energyReference: 5.9 keV, resolutionReference: 0.5, constantTerm: 5, "
                               "subtractFano: true, seed: 3}"));
    constant.SetManager(detector.manager.get());
    constant.Initialize();
    const int n = 4000;
    double sum = 0, sum2 = 0;
    for (int i = 0; i < n; i++) {
        input.SetID(i);
        ASSERT_TRUE(constant.ProcessEvent(input, output));
        const double gain = TotalEnergy(output) / 5.9;
        sum += gain;
        sum2 += gain * gain;
    }
    const double mean = sum / n;
    EXPECT_NEAR(std::sqrt(sum2 / n - mean * mean), 0.05 / 2.35482, 0.001);
}

TEST(DetectorHitsSmearingProcess, ConstantTerm) {
    // Relative spread of the gain of n events of one hit of this energy
    const auto spread = [](TRestDetectorHitsSmearingProcess& smearing, double energy) {
        TRestDetectorHitsEvent input;
        input.AddHit(0, 0, 0, energy);
        const int n = 4000;
        double sum = 0, sum2 = 0;
        for (int i = 0; i < n; i++) {
            TRestDetectorHitsEvent output;
            input.SetID(i);
            EXPECT_TRUE(smearing.ProcessEvent(input, output));
            const double gain = TotalEnergy(output) / energy;
            sum += gain;
            sum2 += gain * gain;
        }
        const double mean = sum / n;
        return std::sqrt(sum2 / n - mean * mean);
    };

    // Only the constant term: the same spread at every energy
    TRestDetectorHitsSmearingProcess constant(
        "smearing", YAML::Load("{resolutionReference: 0, constantTerm: 3, seed: 5}"));
    constant.Initialize();
    EXPECT_NEAR(spread(constant, 5.9), 0.03 / 2.35482, 0.0005);
    EXPECT_NEAR(spread(constant, 5500), 0.03 / 2.35482, 0.0005);

    // Both terms in quadrature: the square root term at the reference energy, negligible at 1000 times it
    TRestDetectorHitsSmearingProcess both(
        "smearing",
        YAML::Load("{energyReference: 5.9 keV, resolutionReference: 15, constantTerm: 10, seed: 7}"));
    both.Initialize();
    EXPECT_NEAR(spread(both, 5.9), std::sqrt(0.15 * 0.15 + 0.10 * 0.10) / 2.35482, 0.003);
    EXPECT_NEAR(spread(both, 5900), std::sqrt(0.15 * 0.15 / 1000 + 0.10 * 0.10) / 2.35482, 0.002);
    EXPECT_DOUBLE_EQ(both.GetYAMLNode()["constantTerm"].as<double>(), 10);

    TRestDetectorHitsSmearingProcess negative("smearing", YAML::Load("{constantTerm: -1}"));
    EXPECT_THROW(negative.Initialize(), std::runtime_error);
}

TEST(DetectorHitsTransformationProcess, TranslationRotationMirror) {
    TRestDetectorHitsEvent input;
    input.AddHit(10, 0, 5, 2, 1);
    input.AddHit(1, kNaN, 3, 4, 2, HitType::XZ);  // not XYZ: only the energy changes

    {
        TRestDetectorHitsTransformationProcess process(
            "transform", YAML::Load("{energyFactor: 0.5, rotationAxis: [0, 0, 1], rotationAngle: 90 deg, "
                                    "translation: [100 mm, 0, 1 cm]}"));
        process.Initialize();
        TRestDetectorHitsEvent output;
        ASSERT_TRUE(process.ProcessEvent(input, output));
        ASSERT_EQ(output.GetNumberOfHits(), 2u);
        // (10, 0, 5) rotated 90 deg around Z: (0, 10, 5), then translated
        EXPECT_NEAR(output.GetX(0), 100, 1e-4);
        EXPECT_NEAR(output.GetY(0), 10, 1e-4);
        EXPECT_NEAR(output.GetZ(0), 15, 1e-4);
        EXPECT_FLOAT_EQ(output.GetEnergy(0), 1);
        EXPECT_FLOAT_EQ(output.GetTime(0), 1);
        EXPECT_FLOAT_EQ(output.GetX(1), 1);
        EXPECT_FLOAT_EQ(output.GetZ(1), 3);
        EXPECT_FLOAT_EQ(output.GetEnergy(1), 2);
        EXPECT_EQ(output.GetType(1), HitType::XZ);
    }
    {
        // Rotation about an axis through a centre, and a mirror on the plane z = 1
        TRestDetectorHitsTransformationProcess process(
            "transform", YAML::Load("{rotationCenter: [10, 0, 0], rotationAxis: [0, 0, 2], rotationAngle: "
                                    "180 deg, mirrorPosition: [0, 0, 1], mirrorNormal: [0, 0, 1]}"));
        process.Initialize();
        TRestDetectorHitsEvent output;
        ASSERT_TRUE(process.ProcessEvent(input, output));
        // Mirror first: z = 5 -> -3; the point is on the rotation axis
        EXPECT_NEAR(output.GetX(0), 10, 1e-4);
        EXPECT_NEAR(output.GetY(0), 0, 1e-4);
        EXPECT_NEAR(output.GetZ(0), -3, 1e-4);
    }

    TRestDetectorHitsTransformationProcess bad("transform",
                                               YAML::Load("{rotationAxis: [0, 0, 0], rotationAngle: 1}"));
    EXPECT_THROW(bad.Initialize(), std::runtime_error);
}

TEST(DetectorHitsAnalysisProcess, ProjectionObservables) {
    AnalysisTree analysis;
    TRestDetectorHitsAnalysisProcess process("hitsAna",
                                             YAML::Load("{projections: [XZ, YZ], observables: [all]}"));
    process.SetRunInfo(&analysis.run);
    process.Initialize();

    TRestDetectorHitsEvent input, output;
    input.AddHit(1, kNaN, 10, 2, 0, HitType::XZ);
    input.AddHit(3, kNaN, 10, 2, 0, HitType::XZ);
    input.AddHit(kNaN, -2, 20, 6, 0, HitType::YZ);
    ASSERT_TRUE(process.ProcessEvent(input, output));
    EXPECT_EQ(output.GetNumberOfHits(), 3u);  // copied unchanged

    EXPECT_EQ(analysis.Get<int>("hitsAna_NHits"), 3);
    EXPECT_NEAR(analysis.Get<double>("hitsAna_Energy"), 10, 1e-6);
    EXPECT_NEAR(analysis.Get<double>("hitsAna_MaxHitEnergy"), 6, 1e-6);
    EXPECT_NEAR(analysis.Get<double>("hitsAna_MinHitEnergy"), 2, 1e-6);
    EXPECT_NEAR(analysis.Get<double>("hitsAna_MeanHitEnergy"), 10 / 3., 1e-6);
    EXPECT_NEAR(analysis.Get<double>("hitsAna_MeanX"), 2, 1e-6);
    EXPECT_NEAR(analysis.Get<double>("hitsAna_MeanY"), -2, 1e-6);
    EXPECT_NEAR(analysis.Get<double>("hitsAna_MeanZ"), 16, 1e-5);
    EXPECT_NEAR(analysis.Get<double>("hitsAna_SigmaX"), 1, 1e-5);
    EXPECT_EQ(analysis.Get<int>("hitsAna_NHits_XZ"), 2);
    EXPECT_EQ(analysis.Get<int>("hitsAna_NHits_YZ"), 1);
    EXPECT_NEAR(analysis.Get<double>("hitsAna_Energy_YZ"), 6, 1e-6);
    EXPECT_NEAR(analysis.Get<double>("hitsAna_NHitsBalance_XZ_YZ"), 1 / 3., 1e-9);
    EXPECT_NEAR(analysis.Get<double>("hitsAna_EnergyBalance_XZ_YZ"), -0.2, 1e-6);
    EXPECT_NEAR(analysis.Get<double>("hitsAna_SigmaBalance_XZ_YZ"), 1, 1e-5);
    // Not registered without their parameters
    EXPECT_THROW(analysis.Get<double>("hitsAna_FiducialEnergy"), std::runtime_error);

    TRestDetectorHitsEvent empty, emptyOutput;
    EXPECT_FALSE(process.ProcessEvent(empty, emptyOutput));
}

TEST(DetectorHitsAnalysisProcess, FiducialAndErrors) {
    AnalysisTree analysis;
    TRestDetectorHitsAnalysisProcess process(
        "hitsAna", YAML::Load("{fiducialRadius: 5 mm, fiducialLength: 10 mm, observables: [FiducialEnergy, "
                              "MeanX, SigmaY]}"));
    process.SetRunInfo(&analysis.run);
    process.Initialize();

    TRestDetectorHitsEvent input, output;
    input.AddHit(1, 0, 0, 3);   // inside
    input.AddHit(10, 0, 0, 2);  // outside the radius
    input.AddHit(0, 1, 8, 4);   // outside the length
    ASSERT_TRUE(process.ProcessEvent(input, output));
    EXPECT_NEAR(analysis.Get<double>("hitsAna_FiducialEnergy"), 3, 1e-6);
    EXPECT_NEAR(analysis.Get<double>("hitsAna_MeanX"), (3 + 20) / 9., 1e-5);
    // Not in the observables of the configuration
    EXPECT_THROW(analysis.Get<int>("hitsAna_NHits"), std::runtime_error);

    TRestDetectorHitsAnalysisProcess unknown("hitsAna", YAML::Load("{observables: [Unknown]}"));
    unknown.SetRunInfo(&analysis.run);
    EXPECT_THROW(unknown.Initialize(), std::runtime_error);
    EXPECT_THROW(TRestDetectorHitsAnalysisProcess("hitsAna", YAML::Load("{fiducialRadius: -1}")),
                 std::runtime_error);
}

TEST(DetectorHitsAnalysisProcess, GaussFit) {
    AnalysisTree analysis;
    TRestDetectorHitsAnalysisProcess process(
        "hitsAna", YAML::Load("{gaussFit: true, observables: [GaussSigmaX, GaussSigmaY, GaussSigmaZ]}"));
    process.SetRunInfo(&analysis.run);
    process.Initialize();

    // XZ hits on X strips of 1 mm from -6 to 6 mm, with the energy of a gaussian (sigma 1.2 mm, centre
    // 0.3 mm, 1000 in all) integrated over each strip, all at the same Z
    const double sigma = 1.2, centre = 0.3;
    const auto strip = [sigma, centre](double x) {
        const double scale = 1 / (sigma * std::sqrt(2.0));
        return 1000 * 0.5 * (std::erf((x + 0.5 - centre) * scale) - std::erf((x - 0.5 - centre) * scale));
    };
    TRestDetectorHitsEvent input, output;
    for (int x = -6; x <= 6; x++) input.AddHit(x, kNaN, 10, strip(x), 0, HitType::XZ);
    ASSERT_TRUE(process.ProcessEvent(input, output));
    EXPECT_NEAR(analysis.Get<double>("hitsAna_GaussSigmaX"), sigma, 2e-3);
    EXPECT_TRUE(std::isnan(analysis.Get<double>("hitsAna_GaussSigmaY")));  // no hit defines Y
    EXPECT_EQ(analysis.Get<double>("hitsAna_GaussSigmaZ"), -1);            // a single position

    // Not registered without gaussFit
    AnalysisTree noFitAnalysis;
    TRestDetectorHitsAnalysisProcess noFit("noFit", YAML::Load("{observables: [all]}"));
    noFit.SetRunInfo(&noFitAnalysis.run);
    noFit.Initialize();
    ASSERT_TRUE(noFit.ProcessEvent(input, output));
    EXPECT_THROW(noFitAnalysis.Get<double>("noFit_GaussSigmaX"), std::runtime_error);
}

// ============================================================================
// Signal processes
// ============================================================================

TEST(DetectorHitsToSignalProcess, ChannelsAndTimes) {
    auto detector = MakeDetector(kChargeNoDiffusion);
    AnalysisTree analysis;
    TRestDetectorHitsToSignalProcess process("hitsToSignal", YAML::Load("{observables: [NHitsRejected]}"));
    process.SetManager(detector.manager.get());
    process.SetRunInfo(&analysis.run);
    process.Initialize();

    // Hits on the readout plane (e.g. drifted by TRestDetectorHitsDriftProcess): the channel at their
    // position, at their time (no drift)
    const auto xPixel = XStripPixel(2, 1);
    const auto yPixel = YStripPixel(1, 2);
    TRestDetectorHitsEvent hits;
    hits.SetID(5);
    hits.AddHit(xPixel.X(), xPixel.Y(), 0, 3, 4);
    hits.AddHit(xPixel.X(), xPixel.Y(), 0, 1, 4);  // same channel and time: added
    hits.AddHit(yPixel.X(), yPixel.Y(), 0, 2, 1);
    hits.AddHit(xPixel.X(), xPixel.Y(), 30, 1, 0);  // in the gas, not on a channel
    hits.AddHit(100, 100, 0, 1, 0);                 // no channel

    TRestDetectorSignalEvent signals;
    ASSERT_TRUE(process.ProcessEvent(hits, signals));
    EXPECT_EQ(signals.GetID(), 5);
    EXPECT_EQ(analysis.Get<int>("hitsToSignal_NHitsRejected"), 2);
    ASSERT_EQ(signals.GetNumberOfSignals(), 2);
    ASSERT_TRUE(signals.HasSignalID(XStrip(2)));
    ASSERT_TRUE(signals.HasSignalID(YStrip(1)));
    const auto& xSignal = signals.GetSignalByID(XStrip(2));
    ASSERT_EQ(xSignal.GetNPoints(), 1);
    EXPECT_NEAR(xSignal.GetPoint(0).first, 4, 1e-6);
    EXPECT_NEAR(xSignal.GetPoint(0).second, 4, 1e-6);
    EXPECT_NEAR(signals.GetSignalByID(YStrip(1)).GetPoint(0).first, 1, 1e-6);

    // Sampling: times rounded down to its multiples
    TRestDetectorHitsToSignalProcess sampled("hitsToSignal", YAML::Load("{sampling: 0.5}"));
    sampled.SetManager(detector.manager.get());
    sampled.Initialize();
    TRestDetectorHitsEvent one;
    one.AddHit(xPixel.X(), xPixel.Y(), 0, 1, 0.75);
    TRestDetectorSignalEvent sampledSignals;
    ASSERT_TRUE(sampled.ProcessEvent(one, sampledSignals));
    EXPECT_NEAR(sampledSignals.GetSignal(0).GetPoint(0).first, 0.5, 1e-9);

    // Dead channel (a floating strip): its charge is lost, a fraction deadChannelTransfer collected by the
    // live channels around
    TRestDetectorHitsToSignalProcess dead(
        "hitsToSignal", YAML::Load("{deadChannels: [" + std::to_string(YStrip(1)) +
                                   "], deadChannelTransfer: 0.5, observables: [NHitsDead]}"));
    dead.SetManager(detector.manager.get());
    dead.SetRunInfo(&analysis.run);
    dead.Initialize();
    TRestDetectorHitsEvent onDead;
    onDead.AddHit(yPixel.X(), yPixel.Y(), 0, 2, 1);
    onDead.AddHit(xPixel.X(), xPixel.Y(), 0, 3, 4);
    TRestDetectorSignalEvent deadSignals;
    ASSERT_TRUE(dead.ProcessEvent(onDead, deadSignals));
    EXPECT_EQ(analysis.Get<int>("hitsToSignal_NHitsDead"), 1);
    EXPECT_FALSE(deadSignals.HasSignalID(YStrip(1)));
    double total = 0;
    for (int s = 0; s < deadSignals.GetNumberOfSignals(); s++) {
        const auto& signal = deadSignals.GetSignal(s);
        for (int p = 0; p < signal.GetNPoints(); p++) total += signal.GetPoint(p).second;
    }
    EXPECT_NEAR(total, 3 + 0.5 * 2, 1e-9);

    // Without transfer the charge is lost: only a hit on the dead channel gives no signals
    TRestDetectorHitsToSignalProcess lost("hitsToSignal",
                                          YAML::Load("{deadChannels: [" + std::to_string(YStrip(1)) + "]}"));
    lost.SetManager(detector.manager.get());
    lost.Initialize();
    TRestDetectorHitsEvent onlyDead;
    onlyDead.AddHit(yPixel.X(), yPixel.Y(), 0, 2, 1);
    TRestDetectorSignalEvent lostSignals;
    EXPECT_FALSE(lost.ProcessEvent(onlyDead, lostSignals));

    // A transfer out of [0, 1] or a dead channel not in the readout
    TRestDetectorHitsToSignalProcess badTransfer("hitsToSignal", YAML::Load("{deadChannelTransfer: 1.5}"));
    badTransfer.SetManager(detector.manager.get());
    EXPECT_THROW(badTransfer.Initialize(), std::runtime_error);
    TRestDetectorHitsToSignalProcess badChannel("hitsToSignal", YAML::Load("{deadChannels: [999999]}"));
    badChannel.SetManager(detector.manager.get());
    EXPECT_THROW(badChannel.Initialize(), std::runtime_error);

    // Gains of the channels (a dataset processed by a TRestDataSetChannelGain): the charge of the X strip 2
    // doubled, the other channels with gain 1
    const std::string gainsPath = std::string(TESTS_WORK_DIR) + "/HitsToSignal_ChannelGains.root";
    {
        TRestDataSetChannelGain channelGain(
            "channelGain", YAML::Load("{class: TRestDataSetChannelGain, channels: [" +
                                      std::to_string(XStrip(2)) + "], gains: [2], entries: [9]}"));
        TFile file(gainsPath.c_str(), "RECREATE");
        channelGain.Save(&file);
    }
    TRestDetectorHitsToSignalProcess withGains("hitsToSignal",
                                               YAML::Load("{channelGains: \"" + gainsPath + "\"}"));
    withGains.SetManager(detector.manager.get());
    withGains.Initialize();
    TRestDetectorSignalEvent gainSignals;
    ASSERT_TRUE(withGains.ProcessEvent(hits, gainSignals));
    EXPECT_NEAR(gainSignals.GetSignalByID(XStrip(2)).GetPoint(0).second, 2 * 4, 1e-9);
    EXPECT_NEAR(gainSignals.GetSignalByID(YStrip(1)).GetPoint(0).second, 2, 1e-9);
    const std::string missing = std::string(TESTS_WORK_DIR) + "/no_such_file.root";
    TRestDetectorHitsToSignalProcess noGains("hitsToSignal",
                                             YAML::Load("{channelGains: \"" + missing + "\"}"));
    noGains.SetManager(detector.manager.get());
    EXPECT_ANY_THROW(noGains.Initialize());

    // Only rejected hits: no signals. The drift parameters are not keys of this process
    TRestDetectorHitsEvent rejected;
    rejected.AddHit(100, 100, 0, 1, 0);
    TRestDetectorSignalEvent none;
    EXPECT_FALSE(process.ProcessEvent(rejected, none));
    EXPECT_ANY_THROW(MetadataClassRegistry::Instance().Create("TRestDetectorHitsToSignalProcess", "h",
                                                              YAML::Load("{driftVelocity: 4}")));
}

TEST(DetectorSignalShapingProcess, GaussianResponse) {
    TRestDetectorSignalShapingProcess process("shaping",
                                              YAML::Load("{shapingType: gaus, shapingTime: 1 us, gain: 2}"));
    process.Initialize();

    TRestDetectorSignalEvent input, output;
    input.AddSignal(7, {{100, 3}, {10, 5}});  // far apart: two groups
    ASSERT_TRUE(process.ProcessEvent(input, output));
    ASSERT_EQ(output.GetNumberOfSignals(), 1);
    const auto& signal = output.GetSignal(0);
    EXPECT_EQ(signal.GetSignalID(), 7);

    // Height gain * charge at the time of each point, no grid points between the groups
    double max10 = 0, max100 = 0, timeMax10 = 0;
    for (int i = 0; i < signal.GetNPoints(); i++) {
        const auto [time, value] = signal.GetPoint(i);
        EXPECT_FALSE(time > 15 && time < 95) << "point at " << time;
        if (time < 50 && value > max10) {
            max10 = value;
            timeMax10 = time;
        }
        if (time > 50) max100 = std::max(max100, value);
    }
    EXPECT_NEAR(max10, 10, 1e-3);
    EXPECT_NEAR(max100, 6, 1e-3);
    EXPECT_NEAR(timeMax10, 10, 0.051);
    // Sigma of the response: value at one shaping time from the maximum
    for (int i = 0; i < signal.GetNPoints(); i++) {
        const auto [time, value] = signal.GetPoint(i);
        if (std::abs(time - 11) < 1e-6) {
            EXPECT_NEAR(value, 10 * std::exp(-0.5), 1e-3);
        }
    }

    TRestDetectorSignalShapingProcess bad("shaping", YAML::Load("{shapingTime: 0}"));
    EXPECT_THROW(bad.Initialize(), std::runtime_error);
}

TEST(DetectorSignalShapingProcess, ExponentialResponse) {
    // An instantaneous rise: its maximum is at the time of the charge, between the grid points (steps of
    // 0.1 us), and the response is computed up to 10 shaping times
    TRestDetectorSignalShapingProcess process(
        "shaping", YAML::Load("{shapingType: exponential, shapingTime: 1 us, gain: 2}"));
    process.Initialize();
    TRestDetectorSignalEvent input, output;
    input.AddSignal(3, {{10.03, 3}, {12.37, 1}});
    ASSERT_TRUE(process.ProcessEvent(input, output));
    ASSERT_EQ(output.GetNumberOfSignals(), 1);
    const auto& signal = output.GetSignal(0);

    double previousTime = -1, maximum = 0, valueAt12_37 = -1, lastTime = 0;
    for (int i = 0; i < signal.GetNPoints(); i++) {
        const auto [time, value] = signal.GetPoint(i);
        EXPECT_GT(time, previousTime);
        previousTime = time;
        maximum = std::max(maximum, value);
        if (std::abs(time - 12.37) < 1e-9) valueAt12_37 = value;
        lastTime = time;
    }
    EXPECT_NEAR(maximum, 6, 1e-3);
    // The second charge on the tail of the first one
    EXPECT_NEAR(valueAt12_37, 6 * std::exp(-2.34) + 2, 1e-3);
    EXPECT_GE(lastTime, 22.37 - 1e-9);
}

namespace {
/// Value of the point of a signal at a time (within 1e-6 us), NaN if there is none
double ValueAt(const TRestDetectorSignal& signal, double time) {
    for (int i = 0; i < signal.GetNPoints(); i++) {
        const auto [t, value] = signal.GetPoint(i);
        if (std::abs(t - time) < 1e-6) return value;
    }
    return kNaN;
}
}  // namespace

TEST(DetectorSignalShapingProcess, ShaperAndCloseCharges) {
    // shaper: h(u) = u^3 exp(-3 u), maximum exp(-3) at u = 1, normalized to it: an isolated charge q at t0
    // gives gain * q at t0 + shapingTime, and h(2) / h(1) = 8 exp(-3) one more shaping time later. The
    // charges at 10 and 11 us (supports of 5 us overlapping) are added on one grid of steps of 0.1 us, the
    // one at 40 us has its own: no points between them
    TRestDetectorSignalShapingProcess shaper("shaping",
                                             YAML::Load("{shapingType: shaper, shapingTime: 1 us, gain: 3}"));
    shaper.Initialize();
    TRestDetectorSignalEvent input, output;
    input.AddSignal(5, {{40, 5}, {11, 2}, {10, 4}});
    ASSERT_TRUE(shaper.ProcessEvent(input, output));
    ASSERT_EQ(output.GetNumberOfSignals(), 1);
    const auto& signal = output.GetSignal(0);
    const double h2 = 8 * std::exp(-3.);
    EXPECT_NEAR(ValueAt(signal, 11), 3 * 4, 1e-4);             // the second charge starts at 0
    EXPECT_NEAR(ValueAt(signal, 12), 3 * (4 * h2 + 2), 1e-4);  // the second one at its maximum
    EXPECT_NEAR(ValueAt(signal, 41), 3 * 5, 1e-4);
    // The times increase (one grid for the overlapping charges), in steps of 0.1 us within each group
    for (int i = 1; i < signal.GetNPoints(); i++) {
        const double previous = signal.GetPoint(i - 1).first, time = signal.GetPoint(i).first;
        EXPECT_GT(time, previous);
        if (time < 20 || previous > 30) {
            EXPECT_NEAR(time - previous, 0.1, 1e-9) << time;
        }
        EXPECT_FALSE(time > 16.5 && time < 39.5) << "point at " << time;
    }

    // exponential (a jump at the start): a point at the time of each charge between the grid points, one
    // for the two charges at 10.03 us (their sum), the charge at 10.05 us on their tail
    TRestDetectorSignalShapingProcess exponential(
        "shaping", YAML::Load("{shapingType: exponential, shapingTime: 1 us, gain: 2}"));
    exponential.Initialize();
    TRestDetectorSignalEvent close, shaped;
    close.AddSignal(3, {{10.03, 3}, {10.05, 2}, {10.03, 1}});
    ASSERT_TRUE(exponential.ProcessEvent(close, shaped));
    ASSERT_EQ(shaped.GetNumberOfSignals(), 1);
    const auto& tail = shaped.GetSignal(0);
    EXPECT_NEAR(ValueAt(tail, 10.03), 2 * (3 + 1), 1e-4);
    EXPECT_NEAR(ValueAt(tail, 10.05), 2 * (4 * std::exp(-0.02) + 2), 1e-4);
    int atCharge = 0;
    for (int i = 0; i < tail.GetNPoints(); i++) {
        if (std::abs(tail.GetPoint(i).first - 10.03) < 1e-9) atCharge++;
        if (i > 0) {
            EXPECT_GT(tail.GetPoint(i).first, tail.GetPoint(i - 1).first);
        }
    }
    EXPECT_EQ(atCharge, 1);
}

TEST(DetectorSignalPeaksFinderProcess, PeaksAndWindows) {
    AnalysisTree analysis;
    TRestDetectorSignalPeaksFinderProcess process(
        "peaks",
        YAML::Load("{threshold: 100, distance: 2 us, halfWindow: 2, maxGreaterEqual: 0, "
                   "refineMaximum: false, amplitudeHalfWindow: 0, window: 1 us, observables: [all]}"));
    process.SetRunInfo(&analysis.run);
    process.Initialize();

    // Gaussian pulses (sigma 0.5 us, sampled every 0.1 us): signal 1 at 5 and 20 us, signal 2 at 5.3 us
    auto pulses = [](const std::vector<double>& centers) {
        std::vector<std::pair<double, double>> points;
        for (int i = 0; i <= 300; i++) {
            const double t = i * 0.1;
            double value = 0;
            for (double c : centers) value += 1000 * std::exp(-0.5 * (t - c) * (t - c) / 0.25);
            points.emplace_back(t, value);
        }
        return points;
    };
    TRestDetectorSignalEvent input, output;
    input.AddSignal(1, pulses({5, 20}));
    // The points of a signal in any order: sorted in time before looking for its peaks
    auto reversed = pulses({5.3});
    std::reverse(reversed.begin(), reversed.end());
    input.AddSignal(2, reversed);
    ASSERT_TRUE(process.ProcessEvent(input, output));
    EXPECT_EQ(output.GetNumberOfSignals(), 2);  // copied unchanged

    EXPECT_EQ(analysis.Get<int>("peaks_NPeaks"), 3);
    EXPECT_EQ(analysis.Get<int>("peaks_NPeaksSignals"), 2);
    EXPECT_EQ(analysis.Get<int>("peaks_NWindows"), 2);
    EXPECT_NEAR(analysis.Get<double>("peaks_PeaksAmplitudeSum"), 3000, 1);

    const auto times = analysis.Get<std::vector<double>>("peaks_PeaksTime");
    ASSERT_EQ(times.size(), 3u);
    EXPECT_NEAR(times[0], 5, 1e-6);
    EXPECT_NEAR(times[1], 5.3, 1e-6);
    EXPECT_NEAR(times[2], 20, 1e-6);
    EXPECT_EQ(analysis.Get<std::vector<int>>("peaks_PeaksSignalID"), (std::vector<int>{1, 2, 1}));
    EXPECT_EQ(analysis.Get<std::vector<int>>("peaks_PeaksWindowIndex"), (std::vector<int>{0, 0, 1}));
    EXPECT_EQ(analysis.Get<std::vector<int>>("peaks_WindowMultiplicity"), (std::vector<int>{2, 1}));
}

/// A process initialized with the manager of the detector
template <typename Process>
std::unique_ptr<Process> Initialized(const Detector& detector, const std::string& yaml) {
    auto process = std::make_unique<Process>("process", YAML::Load(yaml));
    process->SetManager(detector.manager.get());
    process->Initialize();
    return process;
}

TEST(DetectorSignalToHitsProcess, IntegralAndQCenter) {
    auto detector = MakeDetector(kChargeNoDiffusion);
    AnalysisTree analysis;
    TRestDetectorSignalToHitsProcess process(
        "process", YAML::Load("{method: integral, observables: [NSignalsWithoutChannel]}"));
    process.SetManager(detector.manager.get());
    process.SetRunInfo(&analysis.run);
    process.Initialize();
    // The drift is reconstructed afterwards, with the drift velocity of the medium
    auto reconstruction = Initialized<TRestDetectorHitsTimeProjectionProcess>(detector, "{}");
    EXPECT_DOUBLE_EQ(reconstruction->fDriftVelocity, 10);
    EXPECT_EQ(reconstruction->fMediumName, "ArIso");

    TRestDetectorSignalEvent signals;
    signals.SetID(9);
    signals.AddSignal(XStrip(2), {{1, 10}, {2, 50}, {3, 20}});
    signals.AddSignal(YStrip(1), {{0.5, 4}});
    signals.AddSignal(999, {{1, 10}});  // not in the readout: skipped

    TRestDetectorHitsEvent onReadout, hits;
    ASSERT_TRUE(process.ProcessEvent(signals, onReadout));
    EXPECT_EQ(analysis.Get<int>("process_NSignalsWithoutChannel"), 1);
    EXPECT_EQ(onReadout.GetID(), 9);
    ASSERT_EQ(onReadout.GetNumberOfHits(), 2u);
    // Only the coordinates of the channels: X of the X strip, Y of the Y strip
    EXPECT_EQ(onReadout.GetType(0), HitType::X);
    EXPECT_TRUE(std::isnan(onReadout.GetZ(0)));
    EXPECT_EQ(onReadout.GetType(1), HitType::Y);
    ASSERT_TRUE(reconstruction->ProcessEvent(onReadout, hits));
    EXPECT_EQ(hits.GetID(), 9);
    ASSERT_EQ(hits.GetNumberOfHits(), 2u);
    // X strip: X of the strip, Z from the drift (time of the maximum * velocity)
    EXPECT_EQ(hits.GetType(0), HitType::XZ);
    EXPECT_NEAR(hits.GetX(0), XStripPosition(2), 1e-5);
    EXPECT_TRUE(std::isnan(hits.GetY(0)));
    EXPECT_NEAR(hits.GetZ(0), 20, 1e-5);
    EXPECT_NEAR(hits.GetEnergy(0), 80, 1e-4);
    EXPECT_NEAR(hits.GetTime(0), 2, 1e-6);
    EXPECT_EQ(hits.GetType(1), HitType::YZ);
    EXPECT_NEAR(hits.GetY(1), YStripPosition(1), 1e-5);
    EXPECT_NEAR(hits.GetZ(1), 5, 1e-5);

    auto qCenter = Initialized<TRestDetectorSignalToHitsProcess>(detector, "{method: qCenter}");
    auto slower = Initialized<TRestDetectorHitsTimeProjectionProcess>(detector, "{driftVelocity: 2}");
    EXPECT_DOUBLE_EQ(slower->fDriftVelocity, 2);  // given: the medium is not used
    TRestDetectorHitsEvent qOnReadout, qHits;
    ASSERT_TRUE(qCenter->ProcessEvent(signals, qOnReadout));
    ASSERT_TRUE(slower->ProcessEvent(qOnReadout, qHits));
    ASSERT_GE(qHits.GetNumberOfHits(), 1u);
    EXPECT_NEAR(qHits.GetTime(0), (10 + 100 + 60) / 80., 1e-5);
    EXPECT_NEAR(qHits.GetEnergy(0), 80 / 3., 1e-4);
    EXPECT_NEAR(qHits.GetZ(0), 2 * (10 + 100 + 60) / 80., 1e-4);

    EXPECT_THROW(TRestDetectorSignalToHitsProcess("s", YAML::Load("{method: unknownMethod}")),
                 std::exception);
    // The drift parameters are not keys of SignalToHits
    EXPECT_ANY_THROW(MetadataClassRegistry::Instance().Create("TRestDetectorSignalToHitsProcess", "s",
                                                              YAML::Load("{driftVelocity: 2}")));

    // Normal along -Y: the drift fills Y (distance to the readout = velocity * time), the hits keep their Z
    auto inverted = MakeDetector(kChargeNoDiffusion);
    auto readout = BuildReadout("[0, -1, 0]");
    const auto* alongYReadout = readout.get();
    delete inverted.readouts->fReadoutMap["mmTest"];
    inverted.readouts->fReadoutMap["mmTest"] = readout.release();
    auto alongY = Initialized<TRestDetectorHitsTimeProjectionProcess>(inverted, "{}");
    TRestDetectorHitsEvent xHit, xyHit;
    xHit.AddHit(3, 0, 7, 1, 2, HitType::XZ);
    ASSERT_TRUE(alongY->ProcessEvent(xHit, xyHit));
    EXPECT_EQ(xyHit.GetType(0), HitType::XYZ);
    EXPECT_NEAR(xyHit.GetX(0), 3, 1e-5);
    EXPECT_NEAR(xyHit.GetZ(0), 7, 1e-5);
    EXPECT_NEAR(alongYReadout->GetDistanceToReadout(xyHit.GetPosition(0)), 20, 1e-4);

    // Without driftVelocity the medium must exist
    TRestDetectorHitsTimeProjectionProcess unknownMedium("r", YAML::Load("{medium: Other}"));
    unknownMedium.SetManager(detector.manager.get());
    EXPECT_ANY_THROW(unknownMedium.Initialize());
}

TEST(DetectorSignalToHitsProcess, RoundTripWithHitsToSignal) {
    // Drift (one electron, no fluctuations nor diffusion), signals, hits and drift reconstruction
    auto detector = MakeDetector(kChargeNoDiffusion);
    auto drift = Initialized<TRestDetectorHitsDriftProcess>(detector, "{fluctuations: none, maxHits: 1}");
    auto toSignal = Initialized<TRestDetectorHitsToSignalProcess>(detector, "{}");
    auto toHits = Initialized<TRestDetectorSignalToHitsProcess>(detector, "{method: integral}");
    auto reconstruction = Initialized<TRestDetectorHitsTimeProjectionProcess>(detector, "{}");

    const auto pixel = YStripPixel(3, 0);
    TRestDetectorHitsEvent input, drifted, onReadout, output;
    input.AddHit(pixel.X(), pixel.Y(), 27, 5.9, 0);
    TRestDetectorSignalEvent signals;
    ASSERT_TRUE(drift->ProcessEvent(input, drifted));
    ASSERT_TRUE(toSignal->ProcessEvent(drifted, signals));
    ASSERT_TRUE(toHits->ProcessEvent(signals, onReadout));
    ASSERT_TRUE(reconstruction->ProcessEvent(onReadout, output));
    ASSERT_EQ(output.GetNumberOfHits(), 1u);
    EXPECT_NEAR(output.GetY(0), YStripPosition(3), 1e-5);
    EXPECT_NEAR(output.GetZ(0), 27, 1e-4);
    EXPECT_NEAR(output.GetEnergy(0), 5.9, 1e-5);
}

TEST(DetectorSignalToHitsProcess, AllIntWindowAndSmoothing) {
    auto detector = MakeDetector(kChargeNoDiffusion);
    // (time, energy) of the hits of the X strip 1
    const auto hitsOf = [](TRestDetectorSignalToHitsProcess& process,
                           const TRestDetectorSignalEvent& signals) {
        TRestDetectorHitsEvent hits;
        EXPECT_TRUE(process.ProcessEvent(signals, hits));
        std::vector<std::pair<double, double>> timesAndEnergies;
        for (size_t n = 0; n < hits.GetNumberOfHits(); n++) {
            EXPECT_NEAR(hits.GetX(n), XStripPosition(1), 1e-5);
            EXPECT_EQ(hits.GetType(n), HitType::X);
            timesAndEnergies.emplace_back(hits.GetTime(n), hits.GetEnergy(n));
        }
        return timesAndEnergies;
    };

    // all: a hit per point, with its time and value
    auto all = Initialized<TRestDetectorSignalToHitsProcess>(detector, "{method: all}");
    TRestDetectorSignalEvent points;
    points.AddSignal(XStrip(1), {{1, 10}, {2, 50}, {3, 20}});
    const auto allHits = hitsOf(*all, points);
    ASSERT_EQ(allHits.size(), 3u);
    const double allValues[] = {10, 50, 20};
    for (size_t n = 0; n < 3; n++) {
        EXPECT_NEAR(allHits[n].first, 1. + n, 1e-9);
        EXPECT_NEAR(allHits[n].second, allValues[n], 1e-5);
    }

    // intWindow of 2 us: a hit per window [2 k, 2 k + 2) at its centre, with the mean value of its points,
    // if over the threshold (15): [-2, 0) mean 50, [0, 2) mean 20, [2, 4) mean 22, [4, 6) mean 6 (rejected)
    auto windows = Initialized<TRestDetectorSignalToHitsProcess>(
        detector, "{method: intWindow, intWindow: 2 us, threshold: 15}");
    TRestDetectorSignalEvent windowed;
    windowed.AddSignal(XStrip(1), {{-0.5, 50}, {0.5, 10}, {1.5, 30}, {2.5, 40}, {3.5, 4}, {4.5, 6}});
    const auto windowHits = hitsOf(*windows, windowed);
    ASSERT_EQ(windowHits.size(), 3u);
    const std::vector<std::pair<double, double>> expectedWindows = {{-1, 50}, {1, 20}, {3, 22}};
    for (size_t n = 0; n < 3; n++) {
        EXPECT_NEAR(windowHits[n].first, expectedWindows[n].first, 1e-9) << n;
        EXPECT_NEAR(windowHits[n].second, expectedWindows[n].second, 1e-5) << n;
    }
    EXPECT_THROW(TRestDetectorSignalToHitsProcess("s", YAML::Load("{method: intWindow, intWindow: 0}")),
                 std::runtime_error);

    // onlyMax of a narrow spike (90 at 2 us) and a wide pulse (60 from 5 to 7 us): without smoothing the
    // spike; with the moving average of 3 points the wide pulse (60 at 6 us); 4 points are 5 (odd), the
    // average (90 + 0 + 0 + 60 + 60) / 5 = 42 at 4 us the largest
    TRestDetectorSignalEvent pulses;
    std::vector<std::pair<double, double>> pulse;
    const double values[10] = {0, 0, 90, 0, 0, 60, 60, 60, 0, 0};
    for (int i = 0; i < 10; i++) pulse.emplace_back(i, values[i]);
    pulses.AddSignal(XStrip(1), pulse);
    struct Expected {
        int smoothing;
        double time, energy;
    };
    for (const auto& [smoothing, time, energy] : std::vector<Expected>{{1, 2, 90}, {3, 6, 60}, {4, 4, 42}}) {
        auto onlyMax = Initialized<TRestDetectorSignalToHitsProcess>(
            detector, "{method: onlyMax, smoothingPoints: " + std::to_string(smoothing) + "}");
        const auto maxHits = hitsOf(*onlyMax, pulses);
        ASSERT_EQ(maxHits.size(), 1u) << smoothing;
        EXPECT_NEAR(maxHits[0].first, time, 1e-9) << smoothing;
        EXPECT_NEAR(maxHits[0].second, energy, 1e-4) << smoothing;
    }
}

TEST(DetectorHitsTimeProjectionProcess, HitsWithoutDrift) {
    // On the Micromegas plane the X hit is projected (XZ, Z = velocity * time): NHitsWithoutDrift 0
    auto detector = MakeDetector(kChargeNoDiffusion);
    AnalysisTree analysis;
    TRestDetectorHitsTimeProjectionProcess plane("plane", YAML::Load("{observables: [NHitsWithoutDrift]}"));
    plane.SetManager(detector.manager.get());
    plane.SetRunInfo(&analysis.run);
    plane.Initialize();
    TRestDetectorHitsEvent xHit, projected;
    xHit.AddHit(XStripPosition(1), kNaN, kNaN, 5, 2, HitType::X);
    ASSERT_TRUE(plane.ProcessEvent(xHit, projected));
    EXPECT_EQ(analysis.Get<int>("plane_NHitsWithoutDrift"), 0);
    ASSERT_EQ(projected.GetNumberOfHits(), 1u);
    EXPECT_EQ(projected.GetType(0), HitType::XZ);
    EXPECT_NEAR(projected.GetZ(0), 20, 1e-4);

    // A readout without drift (the GDML veto readout: no distance to a readout plane): the hits are kept as
    // they are (position, energy, time, type and particle) and counted, again at each event
    auto veto = MakeDetector(kChargeNoDiffusion);
    delete veto.readouts->fReadoutMap["mmTest"];
    veto.readouts->fReadoutMap["mmTest"] = BuildVetoReadout("").release();
    TRestDetectorHitsTimeProjectionProcess noDrift("veto", YAML::Load("{observables: [NHitsWithoutDrift]}"));
    noDrift.SetManager(veto.manager.get());
    noDrift.SetRunInfo(&analysis.run);
    noDrift.Initialize();
    TRestDetectorHitsEvent input, output;
    input.AddHit(-200, 10, -30, 3, 1.5, HitType::XYZ, 2112);
    input.AddHit(200, -10, 30, 4, 2.5, HitType::XYZ, 22);
    ASSERT_TRUE(noDrift.ProcessEvent(input, output));
    EXPECT_EQ(analysis.Get<int>("veto_NHitsWithoutDrift"), 2);
    ASSERT_EQ(output.GetNumberOfHits(), 2u);
    for (size_t n = 0; n < 2; n++) {
        EXPECT_NEAR(output.GetX(n), input.GetX(n), 1e-9);
        EXPECT_NEAR(output.GetY(n), input.GetY(n), 1e-9);
        EXPECT_NEAR(output.GetZ(n), input.GetZ(n), 1e-9);
        EXPECT_DOUBLE_EQ(output.GetEnergy(n), input.GetEnergy(n));
        EXPECT_DOUBLE_EQ(output.GetTime(n), input.GetTime(n));
        EXPECT_EQ(output.GetType(n), HitType::XYZ);
        EXPECT_EQ(output.GetParticleID(n), input.GetParticleID(n));
    }
    TRestDetectorHitsEvent single, singleOutput;
    single.AddHit(-200, 10, -30, 3, 1.5);
    ASSERT_TRUE(noDrift.ProcessEvent(single, singleOutput));
    EXPECT_EQ(analysis.Get<int>("veto_NHitsWithoutDrift"), 1);
}

TEST(DetectorSignalRecoveryProcess, DeadChannelFromNeighbours) {
    auto detector = MakeDetector(kChargeNoDiffusion);
    TRestDetectorSignalRecoveryProcess process(
        "recovery", YAML::Load("{deadChannels: [" + std::to_string(YStrip(1)) + "]}"));
    process.SetManager(detector.manager.get());
    process.Initialize();

    TRestDetectorSignalEvent input, output;
    input.AddSignal(YStrip(0), {{1, 100}, {2, 40}});
    input.AddSignal(YStrip(2), {{1, 60}});
    ASSERT_TRUE(process.ProcessEvent(input, output));

    // Half of the charge of each neighbour goes to the dead channel
    ASSERT_TRUE(output.HasSignalID(YStrip(1)));
    const auto& recovered = output.GetSignalByID(YStrip(1));
    ASSERT_EQ(recovered.GetNPoints(), 2);
    EXPECT_NEAR(recovered.GetPoint(0).second, 0.5 * 100 + 0.5 * 60, 1e-9);
    EXPECT_NEAR(recovered.GetPoint(1).second, 0.5 * 40, 1e-9);
    EXPECT_NEAR(output.GetSignalByID(YStrip(0)).GetPoint(0).second, 50, 1e-9);
    EXPECT_NEAR(output.GetSignalByID(YStrip(2)).GetPoint(0).second, 30, 1e-9);

    // The total charge is preserved
    double before = 0, after = 0;
    for (int s = 0; s < input.GetNumberOfSignals(); s++)
        for (double q : input.GetSignal(s).GetCharge()) before += q;
    for (int s = 0; s < output.GetNumberOfSignals(); s++)
        for (double q : output.GetSignal(s).GetCharge()) after += q;
    EXPECT_NEAR(after, before, 1e-9);

    // A dead channel that is not in the readout: an error (as in TRestDetectorHitsToSignalProcess)
    TRestDetectorSignalRecoveryProcess unknown("recovery", YAML::Load("{deadChannels: [999]}"));
    unknown.SetManager(detector.manager.get());
    EXPECT_THROW(unknown.Initialize(), std::runtime_error);

    // `channelIds` of a configuration before 3.3.0 (configuration version 1): read as deadChannels with a
    // warning; an unknown key in the version 2
    const std::string channels = "channelIds: [" + std::to_string(YStrip(1)) + "]";
    auto old = MetadataClassRegistry::Instance().Create(
        "recovery", YAML::Load("{class: TRestDetectorSignalRecoveryProcess, " + channels + "}"));
    auto* renamed = dynamic_cast<TRestDetectorSignalRecoveryProcess*>(old.get());
    ASSERT_NE(renamed, nullptr);
    EXPECT_EQ(renamed->fDeadChannels, std::vector<int>{YStrip(1)});
    EXPECT_THROW(MetadataClassRegistry::Instance().Create(
                     "recovery", YAML::Load("{class: TRestDetectorSignalRecoveryProcess, configVersion: 2, " +
                                            channels + "}")),
                 std::runtime_error);
}

TEST(DetectorSignalRecoveryProcess, LiveChannelBetweenTwoDeadGroups) {
    // Y strips 1 and 3 dead in a readout of 6 strips per plane: the live strip 2 is a neighbour of both,
    // keeps a third of its charge and gives a third to each one (not emptied); strips 0 and 4 give a half
    auto detector = MakeDetector(kChargeNoDiffusion, 6);
    TRestDetectorSignalRecoveryProcess process(
        "recovery",
        YAML::Load("{deadChannels: [" + std::to_string(YStrip(1)) + ", " + std::to_string(YStrip(3)) + "]}"));
    process.SetManager(detector.manager.get());
    process.Initialize();

    TRestDetectorSignalEvent input, output;
    input.AddSignal(YStrip(0), {{1, 90}});
    input.AddSignal(YStrip(2), {{1, 60}});
    input.AddSignal(YStrip(4), {{1, 30}});
    ASSERT_TRUE(process.ProcessEvent(input, output));

    auto charge = [&output](int id) { return output.GetSignalByID(id).GetPoint(0).second; };
    ASSERT_TRUE(output.HasSignalID(YStrip(1)));
    ASSERT_TRUE(output.HasSignalID(YStrip(3)));
    EXPECT_NEAR(charge(YStrip(1)), 90 / 2. + 60 / 3., 1e-9);
    EXPECT_NEAR(charge(YStrip(3)), 60 / 3. + 30 / 2., 1e-9);
    EXPECT_NEAR(charge(YStrip(0)), 45, 1e-9);
    EXPECT_NEAR(charge(YStrip(2)), 20, 1e-9);
    EXPECT_NEAR(charge(YStrip(4)), 15, 1e-9);

    double after = 0;
    for (int s = 0; s < output.GetNumberOfSignals(); s++)
        for (double q : output.GetSignal(s).GetCharge()) after += q;
    EXPECT_NEAR(after, 90 + 60 + 30, 1e-9);
}

TEST(DetectorSignalRecoveryProcess, GroupOfDeadChannelsAndEdges) {
    // A readout of 6 strips per plane (Y strips: DAQ 100-105, X strips: DAQ 106-111). Dead: the Y strips 1
    // and 2 (a group of two between the live Y strips 0 and 3), the last Y strip 5 (no right neighbour)
    // and the X strips 0 and 1 (a group with no left neighbour): the groups at the edges are not recovered
    const int x0 = DaqID(6), x1 = DaqID(7), x2 = DaqID(8);
    auto detector = MakeDetector(kChargeNoDiffusion, 6);
    std::string dead;
    for (const int id : {YStrip(1), YStrip(2), YStrip(5), x0, x1}) {
        dead += (dead.empty() ? "" : ", ") + std::to_string(id);
    }
    TRestDetectorSignalRecoveryProcess process("recovery", YAML::Load("{deadChannels: [" + dead + "]}"));
    process.SetManager(detector.manager.get());
    process.Initialize();

    TRestDetectorSignalEvent input, output;
    input.AddSignal(YStrip(0), {{1, 120}});
    input.AddSignal(YStrip(1), {{3, 999}});  // replaced by the recovered signal
    input.AddSignal(YStrip(3), {{1, 60}, {2, 30}});
    input.AddSignal(YStrip(4), {{1, 20}});
    input.AddSignal(YStrip(5), {{1, 7}});
    input.AddSignal(x1, {{1, 9}});
    input.AddSignal(x2, {{1, 10}});
    ASSERT_TRUE(process.ProcessEvent(input, output));

    // k = 2 dead channels between L and R: the first one gets (2 L + R) / 6, the second one (L + 2 R) / 6,
    // point by point in time, and L and R keep half of their charge
    const auto points = [&output](int id) {
        return output.HasSignalID(id) ? output.GetSignalByID(id).GetPointsVector()
                                      : std::vector<std::pair<double, double>>{};
    };
    const auto first = points(YStrip(1)), second = points(YStrip(2));
    ASSERT_EQ(first.size(), 2u);
    ASSERT_EQ(second.size(), 2u);
    EXPECT_NEAR(first[0].first, 1, 1e-12);
    EXPECT_NEAR(first[0].second, (2 * 120 + 60) / 6., 1e-9);
    EXPECT_NEAR(first[1].first, 2, 1e-12);
    EXPECT_NEAR(first[1].second, 30 / 6., 1e-9);
    EXPECT_NEAR(second[0].second, (120 + 2 * 60) / 6., 1e-9);
    EXPECT_NEAR(second[1].second, 2 * 30 / 6., 1e-9);
    ASSERT_EQ(points(YStrip(0)).size(), 1u);
    EXPECT_NEAR(points(YStrip(0))[0].second, 60, 1e-9);
    const auto right = points(YStrip(3));
    ASSERT_EQ(right.size(), 2u);
    EXPECT_NEAR(right[0].second, 30, 1e-9);
    EXPECT_NEAR(right[1].second, 15, 1e-9);
    // The charge of the group and its neighbours is preserved
    double group = 0;
    for (const int id : {YStrip(0), YStrip(1), YStrip(2), YStrip(3)}) {
        for (const auto& point : points(id)) group += point.second;
    }
    EXPECT_NEAR(group, 120 + 60 + 30, 1e-9);

    // The groups at the edges: the dead channels keep their signals, the neighbour Y strip 4 its charge,
    // no signal is created in the X strip 0
    ASSERT_EQ(points(YStrip(5)).size(), 1u);
    EXPECT_NEAR(points(YStrip(5))[0].second, 7, 1e-9);
    ASSERT_EQ(points(YStrip(4)).size(), 1u);
    EXPECT_NEAR(points(YStrip(4))[0].second, 20, 1e-9);
    EXPECT_FALSE(output.HasSignalID(x0));
    ASSERT_EQ(points(x1).size(), 1u);
    EXPECT_NEAR(points(x1)[0].second, 9, 1e-9);
    ASSERT_EQ(points(x2).size(), 1u);
    EXPECT_NEAR(points(x2)[0].second, 10, 1e-9);
}

// A copied event (copy constructor and assignment) has its own storage: changing the original after the
// copy does not change the copy (its views do not point to the storage of the original)
TEST(DetectorHitsEvent, CopyHasItsOwnStorage) {
    TRestDetectorHitsEvent original;
    original.SetID(7);
    original.AddHit(1, 2, 3, 10);
    original.AddHit(4, 5, 6, 20);
    TRestDetectorHitsEvent copy(original);
    TRestDetectorHitsEvent assigned;
    assigned = original;
    original.Initialize();
    original.AddHit(100, 200, 300, 1000);
    for (const auto* event : {&copy, &assigned}) {
        EXPECT_EQ(event->GetID(), 7);
        ASSERT_EQ(event->GetNumberOfHits(), 2u);
        EXPECT_DOUBLE_EQ(event->GetX(0), 1);
        EXPECT_DOUBLE_EQ(event->GetX(1), 4);
        EXPECT_DOUBLE_EQ(event->GetEnergy(1), 20);
    }
}

TEST(DetectorSignalEvent, CopyHasItsOwnStorage) {
    TRestDetectorSignalEvent original;
    original.AddSignal(3, {{0., 1.}, {1., 2.}});
    original.GetSignal(0);  // the views are built before the copy
    TRestDetectorSignalEvent copy(original);
    TRestDetectorSignalEvent assigned;
    assigned = original;
    original.Initialize();
    original.AddSignal(9, {{0., 5.}});
    original.GetSignal(0);
    for (auto* event : {&copy, &assigned}) {
        ASSERT_EQ(event->GetNumberOfSignals(), 1);
        EXPECT_EQ(event->GetSignal(0).GetSignalID(), 3);
    }
}

TEST(DetectorTransportTable, SeveralMediaInAFile) {
    // Two media of a mixture (Ar99_iC4H10_1, Ar98_iC4H10_2) with tables of the same key in the same file
    const std::string fileName = std::string(TESTS_WORK_DIR) + "/detector_test_media.root";
    {
        std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "RECREATE"));
        for (const auto& [name, velocity] : {std::pair<std::string, double>{"Ar99_iC4H10_1", 10.},
                                             std::pair<std::string, double>{"Ar98_iC4H10_2", 20.}}) {
            TRestDetectorTransportTable table;
            table.fMedium = name;
            table.fFields = {1., 10.};
            auto& electron = table.fCarriers["electron"];
            electron.fDriftVelocity = {velocity, velocity};
            electron.fLongitudinalDiffusion = electron.fTransversalDiffusion = {0.03, 0.03};
            electron.fTownsend = electron.fAttachment = {0, 0};
            table.Write(file.get(), YAML::Load("{name: " + name + ", state: gas}"), YAML::Load("{}"));
        }
    }
    std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "READ"));
    for (const auto& [name, velocity] : {std::pair<std::string, double>{"Ar99_iC4H10_1", 10.},
                                         std::pair<std::string, double>{"Ar98_iC4H10_2", 20.}}) {
        const YAML::Node tables = TRestDetectorTransportTable::GetTables(file.get(), name);
        ASSERT_EQ(tables.size(), 1u);
        const auto table =
            TRestDetectorTransportTable::Read(file.get(), name, tables[0]["key"].as<std::string>());
        EXPECT_DOUBLE_EQ(table.GetDriftVelocity(5., 1.), velocity);
    }

    // A medium with these tables: a field out of the range takes the closest table, a field that is not
    // positive throws (no table can be chosen in log(E))
    const YAML::Node config =
        YAML::Load("name: Ar99_iC4H10_1\nmediumFile: \"" + fileName + "\"\ncharge: {wValue: 26.2 eV}\n");
    TRestDetectorMedium medium("medium", config);
    const auto& charge = medium.GetChargeResponse("test");
    ASSERT_TRUE(charge.HasTransportTables());
    ASSERT_NE(charge.GetTransportTable(5.), nullptr);
    EXPECT_EQ(charge.GetTransportTable(100.), charge.GetTransportTable(5.));
    EXPECT_DOUBLE_EQ(charge.GetDriftVelocity(5.), 10.);
    for (const double field : {0., -1., std::numeric_limits<double>::quiet_NaN()}) {
        EXPECT_THROW(charge.GetTransportTable(field), std::runtime_error) << field;
        EXPECT_THROW(charge.GetDriftVelocity(field), std::runtime_error) << field;
    }
}

TEST(DetectorAvalancheProcess, PolyaGainFromTheTable) {
    // Gain table of a 128 um gap at 1 bar and 293.15 K: gain 100 -> 1000 and theta 0.5 -> 1.5 from 2000 to
    // 4000 V/mm, transparency 1; the same with a 200 um gap and transparency 0.5
    const std::string fileName = std::string(TESTS_WORK_DIR) + "/detector_test_gain.root";
    {
        std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "RECREATE"));
        TRestDetectorGainTable table;
        table.fMedium = "ArIsoGain";
        table.fTableGap = 0.128;
        table.fFields = {2000., 4000.};
        table.fGain = {100., 1000.};
        table.fTheta = {0.5, 1.5};
        table.fTransparency = {1., 1.};
        const YAML::Node medium = YAML::Load("{name: ArIsoGain, state: gas}"), generator = YAML::Load("{}");
        table.Write(file.get(), medium, generator, {});
        table.fTableGap = 0.2;
        table.fTransparency = {0.5, 0.5};
        table.Write(file.get(), medium, generator, {});
        table.fTransparency.clear();
        EXPECT_THROW(table.Write(file.get(), medium, generator, {}), std::runtime_error);
    }
    const auto manager =
        std::make_unique<TRestManager>("manager", YAML::Load("class: TRestManager\n"
                                                             "gas:\n"
                                                             "  class: TRestDetectorMedium\n"
                                                             "  name: ArIsoGain\n"
                                                             "  mediumFile: \"" +
                                                             fileName +
                                                             "\"\n"
                                                             "  charge: {wValue: 26.2 eV}\n"));
    auto makeAvalanche = [&manager](const std::string& config) {
        auto avalanche = std::make_unique<TRestDetectorAvalancheProcess>("avalanche", YAML::Load(config));
        avalanche->SetManager(manager.get());
        return avalanche;
    };

    // 384 V / 128 um = 3000 V/mm: gain and theta interpolated (log G and theta linear in the field)
    auto avalanche = makeAvalanche("{amplificationVoltage: 384 V, gap: 128 um, seed: 5}");
    avalanche->Initialize();
    EXPECT_EQ(avalanche->fMediumName, "ArIsoGain");
    EXPECT_EQ(avalanche->fTable, "1bar_293.15K_gap128um_E20000-40000Vcm");
    EXPECT_NEAR(avalanche->fGain, std::sqrt(100. * 1000.), 1e-6);
    EXPECT_NEAR(avalanche->fTheta, 1, 1e-9);
    EXPECT_DOUBLE_EQ(avalanche->fTransparency, 1);

    // One electron per hit: Polya gains, mean G and relative variance 1 / (theta + 1)
    const double wValue = 0.0262, gain = avalanche->fGain;
    const int n = 20000;
    double sum = 0, sum2 = 0;
    for (int i = 0; i < n; i++) {
        TRestDetectorHitsEvent input, output;
        input.SetID(i);
        input.AddHit(1, 2, 3, wValue, 0.5);
        ASSERT_TRUE(avalanche->ProcessEvent(input, output));
        ASSERT_EQ(output.GetNumberOfHits(), 1u);
        const double ratio = output.GetEnergy(0) / wValue / gain;
        sum += ratio;
        sum2 += ratio * ratio;
    }
    const double mean = sum / n;
    EXPECT_NEAR(mean, 1, 0.02);
    EXPECT_NEAR(sum2 / n - mean * mean, 0.5, 0.03);

    // A hit of 1000 electrons: the gain per electron of the sum, same position and time; seeded per event
    TRestDetectorHitsEvent input, first, second;
    input.SetID(3);
    input.AddHit(1, 2, 3, 1000 * wValue, 0.5);
    input.AddHit(0, 0, 0, 0);  // no electrons: removed
    ASSERT_TRUE(avalanche->ProcessEvent(input, first));
    ASSERT_TRUE(avalanche->ProcessEvent(input, second));
    ASSERT_EQ(first.GetNumberOfHits(), 1u);
    EXPECT_DOUBLE_EQ(first.GetEnergy(0), second.GetEnergy(0));
    EXPECT_NEAR(first.GetEnergy(0) / (1000 * wValue * gain), 1, 5 / std::sqrt(2000.));
    EXPECT_NEAR(first.GetX(0), 1, 1e-6);
    EXPECT_NEAR(first.GetTime(0), 0.5, 1e-9);

    // Transparency 0.5 (600 V / 200 um = 3000 V/mm): half of the one electron hits are removed, the others
    // with the gain of the table; a hit of 1000 electrons with half of its gain
    auto halfTransparent = makeAvalanche("{amplificationVoltage: 600 V, gap: 200 um, seed: 5}");
    halfTransparent->Initialize();
    EXPECT_NEAR(halfTransparent->fTransparency, 0.5, 1e-9);
    int amplified = 0;
    double amplifiedSum = 0;
    for (int i = 0; i < n; i++) {
        TRestDetectorHitsEvent single, output;
        single.SetID(i);
        single.AddHit(1, 2, 3, wValue, 0.5);
        if (!halfTransparent->ProcessEvent(single, output)) continue;
        amplified++;
        amplifiedSum += output.GetEnergy(0) / wValue / gain;
    }
    EXPECT_NEAR(amplified / static_cast<double>(n), 0.5, 0.02);
    EXPECT_NEAR(amplifiedSum / amplified, 1, 0.03);
    TRestDetectorHitsEvent half;
    ASSERT_TRUE(halfTransparent->ProcessEvent(input, half));
    EXPECT_NEAR(half.GetEnergy(0) / (1000 * wValue * gain), 0.5, 0.05);

    // Given gain or theta: used instead of the table (both: no table needed, e.g. a legacy detectorGain)
    auto givenGain = makeAvalanche("{amplificationVoltage: 384 V, gap: 128 um, gain: 2000}");
    givenGain->Initialize();
    EXPECT_DOUBLE_EQ(givenGain->fGain, 2000);
    EXPECT_NEAR(givenGain->fTheta, 1, 1e-9);  // from the table
    auto noTable = makeAvalanche("{gain: 2000, theta: 0.5}");
    noTable->Initialize();
    EXPECT_DOUBLE_EQ(noTable->fGain, 2000);
    EXPECT_DOUBLE_EQ(noTable->fTheta, 0.5);
    EXPECT_DOUBLE_EQ(noTable->fTransparency, 1);
    // A configuration written by a run (sharingSigma 0 with a table) is accepted; a given transparency is
    // used instead of the one of the table
    makeAvalanche("{gain: 2000, theta: 0.5, transparency: 1, sharingSigma: 0}")->Initialize();
    auto givenTransparency = makeAvalanche("{gain: 2000, theta: 0.5, transparency: 0.5}");
    givenTransparency->Initialize();
    EXPECT_DOUBLE_EQ(givenTransparency->fTransparency, 0.5);
    auto tableTransparency = makeAvalanche("{amplificationVoltage: 384 V, gap: 128 um, transparency: 0.8}");
    tableTransparency->Initialize();
    EXPECT_DOUBLE_EQ(tableTransparency->fTransparency, 0.8);
    EXPECT_THROW(makeAvalanche("{gain: 0, theta: 0.5}")->Initialize(), std::runtime_error);
    EXPECT_THROW(makeAvalanche("{gain: 2000, theta: 0.5, sharingSigma: 0.1}")->Initialize(),
                 std::runtime_error);  // only with responseFile

    // Errors: field out of the range of the table, no table with the gap, no voltage, no manager
    EXPECT_THROW(makeAvalanche("{amplificationVoltage: 600 V, gap: 128 um}")->Initialize(),
                 std::runtime_error);
    EXPECT_THROW(makeAvalanche("{amplificationVoltage: 300 V, gap: 100 um}")->Initialize(),
                 std::runtime_error);
    EXPECT_THROW(makeAvalanche("{gap: 128 um}")->Initialize(), std::runtime_error);
    TRestDetectorAvalancheProcess noManager("avalanche",
                                            YAML::Load("{amplificationVoltage: 384 V, gap: 128 um}"));
    EXPECT_THROW(noManager.Initialize(), std::runtime_error);
}

TEST(DetectorAvalancheProcess, NonIntegerElectronCounts) {
    // Hits of 2.6 and 0.4 electrons (E / W), gain 100 and theta 1 given (no table). Transparency 1: the
    // gain of n electrons is Gamma(n (theta + 1), G / (theta + 1)) with n not rounded, so the energy over
    // E G has mean 1 and variance 1 / (n (theta + 1)): 1 / 5.2 and 1.25 (rounded, 1 / 6 and 0.5).
    // Transparency 0.5: Binomial(m, T) of m = round(n) electrons (at least 1) pass, m = 3 and 1: the hits
    // are removed with probability 0.5^3 and 0.5, and the energy over E G has mean T (0 when removed)
    auto detector = MakeDetector(kChargeNoDiffusion);
    auto full = Initialized<TRestDetectorAvalancheProcess>(detector, "{gain: 100, theta: 1, seed: 11}");
    auto half = Initialized<TRestDetectorAvalancheProcess>(
        detector, "{gain: 100, theta: 1, transparency: 0.5, seed: 12}");
    const double wValue = 0.0262, gain = 100;
    const double electrons[2] = {2.6, 0.4};
    const int n = 20000;
    double sum[2] = {0, 0}, sum2[2] = {0, 0}, halfSum[2] = {0, 0};
    int removed[2] = {0, 0};
    for (int i = 0; i < n; i++) {
        TRestDetectorHitsEvent input, output, halfOutput;
        input.SetID(i);
        for (int k = 0; k < 2; k++) input.AddHit(k + 1, 0, 0, electrons[k] * wValue, 0);
        ASSERT_TRUE(full->ProcessEvent(input, output));
        ASSERT_EQ(output.GetNumberOfHits(), 2u);
        for (int k = 0; k < 2; k++) {
            const double ratio = output.GetEnergy(k) / (input.GetEnergy(k) * gain);
            sum[k] += ratio;
            sum2[k] += ratio * ratio;
        }
        half->ProcessEvent(input, halfOutput);
        bool kept[2] = {false, false};
        for (size_t h = 0; h < halfOutput.GetNumberOfHits(); h++) {
            const int k = static_cast<int>(std::lround(halfOutput.GetX(h))) - 1;
            ASSERT_TRUE(k == 0 || k == 1);
            kept[k] = true;
            halfSum[k] += halfOutput.GetEnergy(h) / (input.GetEnergy(k) * gain);
        }
        for (int k = 0; k < 2; k++) removed[k] += kept[k] ? 0 : 1;
    }
    const double meanTolerance[2] = {0.02, 0.05}, varianceTolerance[2] = {0.015, 0.15};
    const double removedFraction[2] = {0.125, 0.5}, halfTolerance[2] = {0.02, 0.04};
    for (int k = 0; k < 2; k++) {
        const double mean = sum[k] / n;
        EXPECT_NEAR(mean, 1, meanTolerance[k]) << electrons[k];
        EXPECT_NEAR(sum2[k] / n - mean * mean, 1 / (electrons[k] * 2), varianceTolerance[k]) << electrons[k];
        EXPECT_NEAR(removed[k] / static_cast<double>(n), removedFraction[k], 0.012) << electrons[k];
        EXPECT_NEAR(halfSum[k] / n, 0.5, halfTolerance[k]) << electrons[k];
    }
}

TEST(DetectorPhotosensorProcess, EqualTimesInInsertionOrder) {
    // Photoelectrons of the Y strip 1 at the same time (5 us), from three hits (particles 11, 22 with 20
    // photoelectrons and 211), one earlier (2 us, particle 13) and one of the X strip 2 (particle 2212):
    // the avalanches of each channel leave in time order and, at equal times, in the order they were
    // queued (DPROC-1: a heap on the time alone gives an order that depends on the standard library).
    // The crosstalk avalanches, queued later with the time of their parent, follow the photoelectrons of
    // that time
    auto detector = MakeDetector(kChargeNoDiffusion);
    const auto a = YStripPixel(1, 0), b = YStripPixel(1, 2), other = XStripPixel(2, 1);
    TRestDetectorHitsEvent input;
    input.SetID(4);
    input.AddHit(a.X(), a.Y(), a.Z(), 1, 5, HitType::XYZ, 11);
    input.AddHit(b.X(), b.Y(), b.Z(), 20, 5, HitType::XYZ, 22);
    input.AddHit(other.X(), other.Y(), other.Z(), 1, 5, HitType::XYZ, 2212);
    input.AddHit(a.X(), a.Y(), a.Z(), 1, 2, HitType::XYZ, 13);
    input.AddHit(a.X(), a.Y(), a.Z(), 1, 5, HitType::XYZ, 211);
    std::vector<int> photoelectrons = {13, 11};
    photoelectrons.insert(photoelectrons.end(), 20, 22);
    photoelectrons.push_back(211);

    // Without effects: the channels in increasing DAQ channel, the Y strip 1 (DAQ 101) first
    AnalysisTree analysis;
    TRestDetectorPhotosensorProcess ideal("ideal", YAML::Load("{observables: [NAvalanches]}"));
    ideal.SetManager(detector.manager.get());
    ideal.SetRunInfo(&analysis.run);
    ideal.Initialize();
    TRestDetectorHitsEvent avalanches;
    ASSERT_TRUE(ideal.ProcessEvent(input, avalanches));
    ASSERT_EQ(avalanches.GetNumberOfHits(), photoelectrons.size() + 1);
    for (size_t n = 0; n < photoelectrons.size(); n++) {
        EXPECT_EQ(avalanches.GetParticleID(n), photoelectrons[n]) << n;
        EXPECT_DOUBLE_EQ(avalanches.GetTime(n), n == 0 ? 2. : 5.) << n;
    }
    EXPECT_EQ(avalanches.GetParticleID(photoelectrons.size()), 2212);

    // Crosstalk 0.5: the crosstalk of the photoelectron at 2 us right after it, those at 5 us after the
    // photoelectrons at 5 us (each one with the particle of its parent); the same avalanches again
    TRestDetectorPhotosensorProcess crosstalk(
        "crosstalk", YAML::Load("{crosstalkProbability: 0.5, seed: 3, observables: [NCrosstalk]}"));
    crosstalk.SetManager(detector.manager.get());
    crosstalk.SetRunInfo(&analysis.run);
    crosstalk.Initialize();
    TRestDetectorHitsEvent withCrosstalk, again;
    ASSERT_TRUE(crosstalk.ProcessEvent(input, withCrosstalk));
    const int nCrosstalk = analysis.Get<int>("crosstalk_NCrosstalk");
    EXPECT_GT(nCrosstalk, 0);
    ASSERT_EQ(withCrosstalk.GetNumberOfHits(), photoelectrons.size() + 1 + static_cast<size_t>(nCrosstalk));
    std::vector<int> early, late;
    for (size_t n = 0; n < withCrosstalk.GetNumberOfHits(); n++) {
        if (withCrosstalk.GetParticleID(n) == 2212) continue;  // the other channel (and its crosstalk)
        EXPECT_TRUE(withCrosstalk.GetTime(n) == 2 || withCrosstalk.GetTime(n) == 5) << n;
        (withCrosstalk.GetTime(n) == 2 ? early : late).push_back(withCrosstalk.GetParticleID(n));
        if (n > 0) {
            EXPECT_GE(withCrosstalk.GetTime(n), withCrosstalk.GetTime(n - 1)) << n;
        }
    }
    ASSERT_GE(early.size(), 1u);
    for (const int particle : early) EXPECT_EQ(particle, 13);
    ASSERT_GE(late.size(), photoelectrons.size() - 1);
    for (size_t n = 0; n + 1 < photoelectrons.size(); n++) EXPECT_EQ(late[n], photoelectrons[n + 1]) << n;
    for (size_t n = photoelectrons.size() - 1; n < late.size(); n++) {
        EXPECT_TRUE(late[n] == 11 || late[n] == 22 || late[n] == 211) << n;
    }
    ASSERT_TRUE(crosstalk.ProcessEvent(input, again));
    ASSERT_EQ(again.GetNumberOfHits(), withCrosstalk.GetNumberOfHits());
    for (size_t n = 0; n < again.GetNumberOfHits(); n++) {
        EXPECT_EQ(again.GetParticleID(n), withCrosstalk.GetParticleID(n)) << n;
    }
}

TEST(DetectorAvalancheProcess, GainFromTheAmplificationResponse) {
    // 4 primaries, 3 avalanches at the anode: sizes 100, 100 and 200 at 10, 10 and 30 ns
    const std::string config =
        "{fieldMaps: [cell.txt], responseFile: r.root, start: 1 mm, anode: -55 um, sizeBins: 10, "
        "timeBins: 4}";
    TRestDetectorAmplificationResponse response("amplification", YAML::Load(config));
    EXPECT_DOUBLE_EQ(response.fStart, 1);
    EXPECT_DOUBLE_EQ(response.fAnode, -0.055);
    EXPECT_EQ(response.fPeriodicity, "xy");
    response.fMedium = "ArIso";
    TRestDetectorAmplificationResponse::Losses losses;
    losses.fConductor = 1;  // the fourth primary, e.g. on the mesh
    // Without the cell (fCellLow = fCellHigh): no map
    response.SetResult({{0, 0, 100, 0.01, 0}, {0, 0, 100, 0.01, 0}, {0, 0, 200, 0.03, 0}, {0, 0, 0, 0, 0}},
                       losses);
    EXPECT_FALSE(response.HasCellMap());
    EXPECT_DOUBLE_EQ(response.fAnodeElectrons, 400);
    EXPECT_DOUBLE_EQ(response.GetSharingSigma(), 0);  // no cell
    EXPECT_DOUBLE_EQ(response.GetTransparency(), 0.75);
    EXPECT_NEAR(response.fMeanSize, 400. / 3, 1e-9);
    EXPECT_NEAR(response.fSizeVariance, 10000. / 3, 1e-6);
    EXPECT_NEAR(response.GetTheta(), (400. / 3) * (400. / 3) / (10000. / 3) - 1, 1e-9);
    // Bins of 20 over [0, 200]: 100 in [100, 120), 200 in the last one; times in [10, 30] ns, 4 bins
    EXPECT_EQ(response.fSizeCounts[5], 2);
    EXPECT_EQ(response.fSizeCounts[9], 1);
    EXPECT_EQ(response.fTimeCounts[0], 2);
    EXPECT_EQ(response.fTimeCounts[3], 1);

    const std::string fileName = std::string(TESTS_WORK_DIR) + "/AmplificationResponse.root";
    {
        std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "RECREATE"));
        response.Write(file.get(), YAML::Load("{program: test}"));
        EXPECT_NE(file->Get("AmplificationSize"), nullptr);
    }
    {
        std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "READ"));
        const auto read = TRestDetectorAmplificationResponse::Read(file.get());
        EXPECT_EQ(read.fMedium, "ArIso");
        EXPECT_EQ(read.fPrimaries, 4);
        EXPECT_EQ(read.fCollected, 3);
        EXPECT_EQ(read.fLosses.fConductor, 1);
        EXPECT_EQ(read.fLosses.fDielectric, 0);
        EXPECT_EQ(read.fSizeCounts, response.fSizeCounts);
        EXPECT_EQ(read.fTimeCounts, response.fTimeCounts);
        EXPECT_DOUBLE_EQ(read.fSizeMax, 200);
        TRandom3 random(2);
        for (int i = 0; i < 100; i++) {
            const double size = read.SampleSize(random);
            EXPECT_TRUE((size >= 100 && size < 120) || (size >= 180 && size <= 200)) << size;
            const double time = read.SampleTime(random);
            EXPECT_TRUE((time >= 0.01 && time < 0.015) || (time >= 0.025 && time <= 0.03)) << time;
        }
    }

    // The process: one electron per hit, amplified with the transparency 0.75, its gain and time sampled
    auto detector = MakeDetector(kChargeNoDiffusion);
    TRestDetectorAvalancheProcess avalanche("avalanche",
                                            YAML::Load("{responseFile: \"" + fileName + "\", seed: 7}"));
    avalanche.SetManager(detector.manager.get());
    avalanche.Initialize();
    EXPECT_NEAR(avalanche.fGain, 400. / 3, 1e-9);
    EXPECT_DOUBLE_EQ(avalanche.fTransparency, 0.75);
    const double wValue = 0.0262;
    const int n = 4000;
    int amplified = 0;
    double sum = 0;
    for (int i = 0; i < n; i++) {
        TRestDetectorHitsEvent input, output;
        input.SetID(i);
        input.AddHit(1, 2, 0, wValue, 0.5);
        if (!avalanche.ProcessEvent(input, output)) continue;
        ASSERT_EQ(output.GetNumberOfHits(), 1u);
        amplified++;
        sum += output.GetEnergy(0) / wValue;
        EXPECT_NEAR(output.GetX(0), 1, 1e-6);
        EXPECT_GE(output.GetTime(0), 0.51 - 1e-9);
        EXPECT_LE(output.GetTime(0), 0.53 + 1e-9);
    }
    EXPECT_NEAR(static_cast<double>(amplified) / n, 0.75, 0.03);
    // The bin centres of the sampled sizes: (2 x 110 + 190) / 3
    EXPECT_NEAR(sum / amplified, 410. / 3, 3);

    // Errors: responseFile and a gap, no response file, a response without avalanches, the configuration
    auto initialize = [&detector](const std::string& node) {
        TRestDetectorAvalancheProcess process("avalanche", YAML::Load(node));
        process.SetManager(detector.manager.get());
        process.Initialize();
    };
    EXPECT_THROW(initialize("{responseFile: \"" + fileName + "\", gap: 128 um}"), std::runtime_error);
    EXPECT_ANY_THROW(initialize("{responseFile: none.root}"));
    // Given transparency and sharingSigma replace those of the response; a gain is not used
    TRestDetectorAvalancheProcess given(
        "avalanche",
        YAML::Load("{responseFile: \"" + fileName + "\", transparency: 0.5, sharingSigma: 20 um}"));
    given.SetManager(detector.manager.get());
    given.Initialize();
    EXPECT_DOUBLE_EQ(given.fTransparency, 0.5);
    EXPECT_NEAR(given.fSharingSigma, 0.02, 1e-12);
    EXPECT_NEAR(given.fGain, 400. / 3, 1e-9);
    EXPECT_THROW(initialize("{responseFile: \"" + fileName + "\", gain: 2000}"), std::runtime_error);
    const std::string emptyFile = std::string(TESTS_WORK_DIR) + "/AmplificationResponse_Empty.root";
    {
        response.SetResult(std::vector<TRestDetectorAmplificationResponse::Avalanche>(4));
        std::unique_ptr<TFile> file(TFile::Open(emptyFile.c_str(), "RECREATE"));
        response.Write(file.get(), YAML::Load("{program: test}"));
    }
    EXPECT_THROW(initialize("{responseFile: \"" + emptyFile + "\"}"), std::runtime_error);
    const std::string base = "fieldMaps: [cell.txt], responseFile: r.root";
    EXPECT_THROW(
        TRestDetectorAmplificationResponse("a", YAML::Load("{" + base + ", start: 0 mm, anode: 0 mm}")),
        std::runtime_error);
    EXPECT_THROW(TRestDetectorAmplificationResponse(
                     "a", YAML::Load("{" + base + ", start: 1 mm, dielectricMaps: [a.txt, b.txt]}")),
                 std::runtime_error);
    EXPECT_THROW(
        TRestDetectorAmplificationResponse("a", YAML::Load("{" + base + ", start: 1 mm, periodicity: xw}")),
        std::runtime_error);
    EXPECT_THROW(TRestDetectorAmplificationResponse("a", YAML::Load("{responseFile: r.root, start: 1 mm}")),
                 std::runtime_error);
    EXPECT_THROW(
        TRestDetectorAmplificationResponse("a", YAML::Load("{" + base + ", start: 1 mm, cellBins: -1}")),
        std::runtime_error);
}

TEST(DetectorAvalancheProcess, AmplificationDependingOnThePositionInThePixel) {
    // A cell of the size of the pixels of the test readout (pitch / sqrt(2)), 2 x 2 bins: the primaries
    // started in the half x < 0 are lost (e.g. on the solid mesh), those in x > 0 give 100 electrons in the
    // bin y < 0 and 300 in y > 0 (mean 200); 1 electron of 400 on the pad of another cell
    const double half = kPitch / std::sqrt(8.);
    TRestDetectorAmplificationResponse response(
        "amplification",
        YAML::Load("{fieldMaps: [cell.txt], responseFile: r.root, start: 1 mm, anode: -55 um, "
                   "sizeBins: 30, timeBins: 1, cellBins: 2}"));
    response.fMedium = "ArIso";
    response.fCellLow = {-half, -half};
    response.fCellHigh = {half, half};
    const double q = half / 2;
    response.SetResult({{-q, -q, 0, 0, 0}, {-q, q, 0, 0, 0}, {q, -q, 100, 0.01, 1}, {q, q, 300, 0.01, 0}});
    ASSERT_TRUE(response.HasCellMap());
    EXPECT_DOUBLE_EQ(response.GetTransparency(), 0.5);
    const int lostBin = response.GetCellBin(0.25, 0.75), lowBin = response.GetCellBin(0.75, 0.25),
              highBin = response.GetCellBin(0.75, 0.75);
    EXPECT_EQ(lostBin, 2);
    EXPECT_EQ(lowBin, 1);
    EXPECT_EQ(highBin, 3);
    EXPECT_DOUBLE_EQ(response.GetCellTransparency(lostBin), 0);
    EXPECT_DOUBLE_EQ(response.GetCellTransparency(highBin), 1);
    EXPECT_DOUBLE_EQ(response.GetCellGainFactor(lowBin), 0.5);
    EXPECT_DOUBLE_EQ(response.GetCellGainFactor(highBin), 1.5);
    EXPECT_DOUBLE_EQ(response.GetCellGainFactor(lostBin), 1);  // no avalanche: the mean
    EXPECT_DOUBLE_EQ(response.fSharedElectrons, 1);
    EXPECT_DOUBLE_EQ(response.fAnodeElectrons, 400);
    // 1 / 400 out of the cell: 4 edges, 4 sigma / (sqrt(2 pi) 2 half) = 1 / 400
    const double sigma = std::sqrt(2 * M_PI) * 2 * half / (4 * 400.);
    EXPECT_NEAR(response.GetSharingSigma(), sigma, 1e-12);

    const std::string fileName = std::string(TESTS_WORK_DIR) + "/AmplificationResponse_Cell.root";
    {
        std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "RECREATE"));
        response.Write(file.get(), YAML::Load("{program: test}"));
        EXPECT_NE(file->Get("AmplificationGainMap"), nullptr);
    }
    {
        std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "READ"));
        const auto read = TRestDetectorAmplificationResponse::Read(file.get());
        EXPECT_EQ(read.fCellBins, 2);
        EXPECT_EQ(read.fCellPrimaries, response.fCellPrimaries);
        EXPECT_EQ(read.fCellCollected, response.fCellCollected);
        EXPECT_EQ(read.fCellSizeSum, response.fCellSizeSum);
        EXPECT_DOUBLE_EQ(read.fCellHigh[0], half);
    }

    // The process: hits 0.1 mm from the centre of a pixel along its local x and 0.05 mm along its local y,
    // on each side of x
    auto detector = MakeDetector(kChargeNoDiffusion);
    TRestDetectorAvalancheProcess avalanche("avalanche",
                                            YAML::Load("{responseFile: \"" + fileName + "\", seed: 3}"));
    avalanche.SetManager(detector.manager.get());
    avalanche.Initialize();
    EXPECT_EQ(avalanche.fReadoutName, "mmTest");
    EXPECT_NEAR(avalanche.fSharingSigma, sigma, 1e-12);
    const auto centre = YStripPixel(1, 2);
    const XYZVector offset = XYZVector(0.1, 0.1, 0) / std::sqrt(2.);
    const XYZVector across = XYZVector(-0.05, 0.05, 0) / std::sqrt(2.);
    TRestDetectorReadout::PixelPosition pixel;
    ASSERT_TRUE(detector.readout->GetPixelPosition(centre + offset + across, pixel));
    ASSERT_NEAR(std::abs(pixel.local.X()), 0.1, 1e-9);
    ASSERT_NEAR(std::abs(pixel.local.Y()), 0.05, 1e-9);
    // The side of the pixel with local x > 0 (amplified) and the other one (lost)
    const bool positive = pixel.local.X() > 0;
    const XYZVector amplifiedSide = centre + across + (positive ? offset : -offset);
    const XYZVector lostSide = centre + across - (positive ? offset : -offset);
    ASSERT_TRUE(detector.readout->GetPixelPosition(amplifiedSide, pixel));
    const int amplifiedBin =
        response.GetCellBin(0.5 + pixel.local.X() / (2 * half), 0.5 + pixel.local.Y() / (2 * half));
    EXPECT_TRUE(amplifiedBin == lowBin || amplifiedBin == highBin);
    const double wValue = 0.0262;
    int amplified = 0, lost = 0;
    double sum = 0, spread = 0;
    const int n = 2000;
    for (int i = 0; i < n; i++) {
        TRestDetectorHitsEvent input, output;
        input.SetID(i);
        input.AddHit(amplifiedSide.X(), amplifiedSide.Y(), 0, wValue, 0.5);
        input.AddHit(lostSide.X(), lostSide.Y(), 0, wValue, 0.5);
        if (!avalanche.ProcessEvent(input, output)) continue;
        ASSERT_EQ(output.GetNumberOfHits(), 1u);
        // The two sides are 0.14 mm apart along x; the hits displaced in the readout plane (z) by the charge
        // sharing, sigma ~1 um
        if (std::abs(output.GetX(0) - amplifiedSide.X()) < 0.02) {
            amplified++;
            sum += output.GetEnergy(0) / wValue;
            const double dx = output.GetX(0) - amplifiedSide.X(), dy = output.GetY(0) - amplifiedSide.Y();
            spread += dx * dx + dy * dy;
            EXPECT_NEAR(output.GetZ(0), 0, 1e-6);
        } else {
            lost++;
        }
    }
    EXPECT_EQ(amplified, n);
    EXPECT_EQ(lost, 0);
    EXPECT_NEAR(std::sqrt(spread / (2 * amplified)), sigma, 0.1 * sigma);
    // The sizes of the whole cell (105 or 295, bins of 10 over [0, 300]: mean 200) scaled by the mean of the
    // bin of the hit over the mean of all
    EXPECT_NEAR(sum / amplified, 200 * response.GetCellGainFactor(amplifiedBin), 15);

    // Out of the pixels: the response averaged over the cell (transparency 0.5)
    int outside = 0;
    for (int i = 0; i < n; i++) {
        TRestDetectorHitsEvent input, output;
        input.SetID(n + i);
        input.AddHit(100, 100, 0, wValue, 0.5);
        if (avalanche.ProcessEvent(input, output)) outside++;
    }
    EXPECT_NEAR(static_cast<double>(outside) / n, 0.5, 0.05);

    // A response with the map or charge sharing needs a readout
    auto noReadout = std::make_unique<TRestManager>(
        "manager", YAML::Load("class: TRestManager\ngas:\n  class: TRestDetectorMedium\n  name: ArIso\n"
                              "  charge: " +
                              kChargeNoDiffusion + "\n"));
    TRestDetectorAvalancheProcess withoutReadout("avalanche",
                                                 YAML::Load("{responseFile: \"" + fileName + "\"}"));
    withoutReadout.SetManager(noReadout.get());
    EXPECT_THROW(withoutReadout.Initialize(), std::runtime_error);
}

// ---------------------------------------------------------------------------
// TRestDataSetTardis
// ---------------------------------------------------------------------------

namespace {

/// An entry of TRestDataSetTardis::TimeDelays at seconds + nanoseconds with physical channels
TRestDataSetTardis::Entry TardisEntry(long long seconds, int nanoseconds, std::vector<int> channels = {}) {
    TRestDataSetTardis::Entry entry;
    entry.seconds = seconds;
    entry.nanoseconds = nanoseconds;
    entry.channels = std::move(channels);
    return entry;
}

/// Physical IDs of the readout of the tests: X strip n and Y strip n
int XStripID(int n) { return kNChannels + n; }
int YStripID(int n) { return n; }

/// A file of the current test in the work directory (ctest runs the tests in parallel)
std::string TardisPath(const std::string& name) {
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    return std::string(TESTS_WORK_DIR) + "/tardis_" + test->name() + "_" + name;
}

/// A dataset of two runs with the timestamps out of order: eventID = entry, runIndex = entry % 2.
/// Chronological order: 4 (0 s), 3 (500 ns), 1 (999999999 ns), 0 and 2 (1 s, same timestamp).
std::string WriteTardisDataSet(const std::string& name) {
    const std::string path = TardisPath(name);
    TFile file(path.c_str(), "RECREATE");
    TTree tree("AnalysisTree", "AnalysisTree");
    int runIndex = 0, eventID = 0, subEventID = 0, nanos = 0;
    long long seconds = 0;
    tree.Branch("runIndex", &runIndex);
    tree.Branch("eventID", &eventID);
    tree.Branch("subEventID", &subEventID);
    tree.Branch("timeSeconds", &seconds);
    tree.Branch("timeNanoSecs", &nanos);
    const std::vector<long long> times = {1700000001, 1700000000, 1700000001, 1700000000, 1700000000};
    const std::vector<int> fractions = {0, 999999999, 0, 500, 0};
    for (size_t i = 0; i < times.size(); ++i) {
        runIndex = i % 2;
        eventID = i;
        seconds = times[i];
        nanos = fractions[i];
        tree.Fill();
    }
    tree.Write();
    TObjString runs(
        "- run: {runNumber: 1}\n  fileName: a.root\n  entries: 3\n  processing: 0\n"
        "- run: {runNumber: 2}\n  fileName: b.root\n  entries: 2\n  processing: 0\n");
    file.WriteTObject(&runs, "RESTDataSetInfo");
    return path;
}

/// eventID -> <column> of a dataset file
std::map<int, double> TardisDelays(const std::string& fileName, const std::string& column) {
    TFile file(fileName.c_str(), "READ");
    auto* tree = file.Get<TTree>("AnalysisTree");
    if (!tree) throw std::runtime_error("no AnalysisTree in " + fileName);
    int id = 0;
    double delay = 0;
    tree->SetBranchAddress("eventID", &id);
    tree->SetBranchAddress(column.c_str(), &delay);
    std::map<int, double> delays;
    for (Long64_t i = 0; i < tree->GetEntries(); ++i) {
        tree->GetEntry(i);
        delays[id] = delay;
    }
    return delays;
}

}  // namespace

TEST(DataSetTardis, TimeDelaysWithoutReadout) {
    const auto delays = TRestDataSetTardis::TimeDelays(
        {TardisEntry(10, 999999999), TardisEntry(11, 0), TardisEntry(11, 0), TardisEntry(13, 500)});
    ASSERT_EQ(delays.size(), 4u);
    EXPECT_TRUE(std::isnan(delays[0]));
    EXPECT_NEAR(delays[1], 1e-9, 1e-15);
    EXPECT_DOUBLE_EQ(delays[2], 0);
    EXPECT_NEAR(delays[3], 2 + 500e-9, 1e-12);
}

TEST(DataSetTardis, TimeDelaysSinceEventsOverAThreshold) {
    // Only the entries with canBePrevious (previousObservable over previousThreshold) are previous events
    auto entry = [](long long seconds, bool canBePrevious, std::vector<int> channels = {}) {
        auto result = TardisEntry(seconds, 0, std::move(channels));
        result.canBePrevious = canBePrevious;
        return result;
    };
    const auto delays = TRestDataSetTardis::TimeDelays(
        {entry(0, true), entry(1, false), entry(2, false), entry(5, true), entry(6, false)});
    ASSERT_EQ(delays.size(), 5u);
    EXPECT_TRUE(std::isnan(delays[0]));
    EXPECT_DOUBLE_EQ(delays[1], 1);
    EXPECT_DOUBLE_EQ(delays[2], 2);
    EXPECT_DOUBLE_EQ(delays[3], 5);
    EXPECT_DOUBLE_EQ(delays[4], 1);

    // With the readout: the previous event in the same place and over the threshold
    const auto readout = BuildReadout();
    const auto inPlace = TRestDataSetTardis::TimeDelays(
        {entry(0, true, {XStripID(0), YStripID(0)}), entry(1, false, {XStripID(0), YStripID(0)}),
         entry(2, false, {XStripID(1), YStripID(1)}), entry(3, true, {XStripID(0), YStripID(0)})},
        readout.get(), 1);
    EXPECT_DOUBLE_EQ(inPlace[1], 1);
    EXPECT_DOUBLE_EQ(inPlace[2], 2);  // the entry 0, not the entry 1 (under the threshold)
    EXPECT_DOUBLE_EQ(inPlace[3], 3);
}

TEST(DataSetTardis, TimeDelaysInTheSameStrips) {
    const auto readout = BuildReadout();
    const std::vector<TRestDataSetTardis::Entry> entries = {
        TardisEntry(0, 0, {XStripID(0), YStripID(0)}),
        TardisEntry(1, 0, {XStripID(3), YStripID(3)}),
        TardisEntry(2, 0, {XStripID(1), YStripID(1)}),  // next to the entry 0 in X and in Y
        TardisEntry(3, 0, {XStripID(1), YStripID(3)}),  // X of 0 and 2, Y of 1: none in both
        TardisEntry(4, 0, {XStripID(2)}),               // only X: next to the entry 3
        TardisEntry(5, 500000000, {YStripID(3)}),       // only Y: the entry 3 (not the X strip 0 next to it)
        TardisEntry(6, 0, {-1, 99}),                    // no channel of the readout
    };

    const auto delays = TRestDataSetTardis::TimeDelays(entries, readout.get(), 1);
    ASSERT_EQ(delays.size(), entries.size());
    EXPECT_TRUE(std::isnan(delays[0]));
    EXPECT_TRUE(std::isnan(delays[1]));
    EXPECT_DOUBLE_EQ(delays[2], 2);
    EXPECT_TRUE(std::isnan(delays[3]));
    EXPECT_DOUBLE_EQ(delays[4], 1);
    EXPECT_DOUBLE_EQ(delays[5], 2.5);
    EXPECT_TRUE(std::isnan(delays[6]));

    // Only the same channels
    const auto same = TRestDataSetTardis::TimeDelays(entries, readout.get(), 0);
    EXPECT_TRUE(std::isnan(same[2]));
    EXPECT_TRUE(std::isnan(same[4]));
    EXPECT_DOUBLE_EQ(same[5], 2.5);

    // Two neighbours: the entry 3 is next to the entry 2 (the same X strip, Y strips 3 and 1)
    const auto two = TRestDataSetTardis::TimeDelays(entries, readout.get(), 2);
    EXPECT_DOUBLE_EQ(two[3], 1);
}

TEST(DataSetTardis, ApplyAcrossRunsWithoutReordering) {
    const std::string input = WriteTardisDataSet("input.root");
    TRestDataSetTardis tardis("tardis", YAML::Load("{class: TRestDataSetTardis, verbose: warning}"));
    for (const bool multithreaded : {false, true}) {
        if (multithreaded) ROOT::EnableImplicitMT(2);
        TRestDataSet dataSet(input);
        tardis.ObtainParameters(dataSet, nullptr);
        tardis.Apply(dataSet);
        const std::string output = TardisPath(multithreaded ? "output_mt.root" : "output.root");
        dataSet.Write(output);
        if (multithreaded) ROOT::DisableImplicitMT();

        const auto delays = TardisDelays(output, "tardis_timeDelay");
        ASSERT_EQ(delays.size(), 5u);
        EXPECT_TRUE(std::isnan(delays.at(4)));
        EXPECT_NEAR(delays.at(3), 500e-9, 1e-15);
        EXPECT_NEAR(delays.at(1), 0.999999999 - 500e-9, 1e-15);
        // Same timestamp (both of run index 0): ordered by event, 0 first
        EXPECT_NEAR(delays.at(0), 1e-9, 1e-15);
        EXPECT_DOUBLE_EQ(delays.at(2), 0);

        // The dataset is not reordered (one thread)
        if (multithreaded) continue;
        TFile file(output.c_str(), "READ");
        auto* tree = file.Get<TTree>("AnalysisTree");
        ASSERT_NE(tree, nullptr);
        int id = 0;
        tree->SetBranchAddress("eventID", &id);
        for (int i = 0; i < 5; ++i) {
            tree->GetEntry(i);
            EXPECT_EQ(id, i);
        }
    }
}

TEST(DataSetTardis, CutsFilterTheDataSet) {
    const std::string input = WriteTardisDataSet("input.root");
    TRestManager manager("manager", YAML::Load("class: TRestManager\n"
                                               "even:\n"
                                               "  class: TRestCut\n"
                                               "  conditions: {even: \"runNumber == 1\"}\n"));
    TRestDataSetTardis tardis("tardis",
                              YAML::Load("{class: TRestDataSetTardis, verbose: warning, cuts: [even]}"));
    TRestDataSet dataSet(input);
    tardis.ObtainParameters(dataSet, &manager);
    tardis.Apply(dataSet);
    const std::string output = TardisPath("output.root");
    dataSet.Write(output);

    // Entries 0, 2 and 4 (run 1, a run parameter in the cut): 4 at 0 s, then 0 and 2 at 1 s
    const auto delays = TardisDelays(output, "tardis_timeDelay");
    ASSERT_EQ(delays.size(), 3u);
    EXPECT_TRUE(std::isnan(delays.at(4)));
    EXPECT_DOUBLE_EQ(delays.at(0), 1);
    EXPECT_DOUBLE_EQ(delays.at(2), 0);
}

TEST(DataSetTardis, Errors) {
    // A reference is not used: cleared (warning)
    TRestDataSetTardis tardis("tardis", YAML::Load("{class: TRestDataSetTardis, verbose: error, "
                                                   "referenceFileName: other.root}"));
    EXPECT_TRUE(tardis.fReferenceFileName.empty());
    const YAML::Node negative = YAML::Load("{class: TRestDataSetTardis, channelTolerance: -1}");
    EXPECT_THROW(TRestDataSetTardis("tardis", negative), std::runtime_error);
    const YAML::Node noChannels =
        YAML::Load("{class: TRestDataSetTardis, channelObservable: rawToSignal_SignalsMaxAmplitude}");
    EXPECT_THROW(TRestDataSetTardis("tardis", noChannels), std::runtime_error);

    // Cuts without a manager
    TRestDataSetTardis withCuts("tardis", YAML::Load("{class: TRestDataSetTardis, cuts: [even]}"));
    TRestDataSet dataSet(WriteTardisDataSet("input.root"));
    EXPECT_THROW(withCuts.ObtainParameters(dataSet, nullptr), std::runtime_error);

    // Channels without a readout in the dataset
    TRestDataSetTardis withChannels(
        "tardis", YAML::Load("{class: TRestDataSetTardis, channels: rawToSignal_SignalsPhysicalID}"));
    EXPECT_THROW(withChannels.Apply(dataSet), std::runtime_error);
}

// ---------------------------------------------------------------------------
// TRestDataSetGainMap
// ---------------------------------------------------------------------------

namespace {

/// A dataset of one run with the columns charge, posX and posY: 6000 events in each half of the readout
/// (posX in (-10, 0) with 100 per keV, posX in (0, 10) with 200 per keV), 6 of every 7 of the peak of
/// 22.5 keV and the others of the peak of 8 keV (sigma 3 %), and 10 events without position (NaN)
std::string WriteGainMapDataSet() {
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    const std::string path = std::string(TESTS_WORK_DIR) + "/gainmap_" + test->name() + ".root";
    TFile file(path.c_str(), "RECREATE");
    TTree tree("AnalysisTree", "AnalysisTree");
    int runIndex = 0, eventID = 0;
    double charge = 0, posX = 0, posY = 0;
    tree.Branch("runIndex", &runIndex);
    tree.Branch("eventID", &eventID);
    tree.Branch("charge", &charge);
    tree.Branch("posX", &posX);
    tree.Branch("posY", &posY);
    TRandom3 random(17);
    for (int i = 0; i < 12010; i++) {
        eventID = i;
        const double energy = i % 7 == 0 ? 8 : 22.5;
        const bool right = i % 2 == 1;
        const double mean = energy * (right ? 200 : 100);
        charge = random.Gaus(mean, 0.03 * mean);
        posX = i >= 12000 ? kNaN : (right ? random.Uniform(0, 10) : random.Uniform(-10, 0));
        posY = random.Uniform(-10, 10);
        tree.Fill();
    }
    tree.Write();
    TObjString runs("- run: {runNumber: 1}\n  fileName: a.root\n  entries: 12010\n  processing: 0\n");
    file.WriteTObject(&runs, "RESTDataSetInfo");
    return path;
}

const std::string kGainMapConfig =
    "{class: TRestDataSetGainMap, verbose: error, observable: charge, spatialObservableX: posX, "
    "spatialObservableY: posY, splitX: [-10, 0, 10], splitY: [-10, 10], range: [0, 6000], nBins: 600, "
    "peaks: [{energy: 22.5 keV}, {energy: 8 keV}]}";

}  // namespace

TEST(DataSetGainMap, SegmentsCalibratedWithTheirGain) {
    const std::string path = WriteGainMapDataSet();
    TRestDataSet dataSet(path);
    TRestDataSetGainMap gainMap("gainMap", YAML::Load(kGainMapConfig));
    EXPECT_EQ(gainMap.GetNumberOfSegmentsX(), 2);
    EXPECT_EQ(gainMap.GetNumberOfSegmentsY(), 1);
    gainMap.ObtainParameters(dataSet, nullptr);

    // energy = slope * charge + intercept: 1 keV per 100 on the left, per 200 on the right
    EXPECT_EQ(gainMap.GetSegment(-5, 0), std::make_pair(0, 0));
    EXPECT_EQ(gainMap.GetSegment(5, 0), std::make_pair(1, 0));
    EXPECT_EQ(gainMap.GetSegment(20, 0), std::make_pair(1, 0));  // outside: the last segment
    EXPECT_NEAR(gainMap.GetSlope(-5, 0), 0.01, 1e-4);
    EXPECT_NEAR(gainMap.GetSlope(5, 0), 0.005, 5e-5);
    EXPECT_NEAR(gainMap.GetIntercept(-5, 0), 0, 0.2);
    EXPECT_NEAR(gainMap.GetIntercept(5, 0), 0, 0.2);
    EXPECT_TRUE(gainMap.fRejected.empty());
    // The whole readout: the windows from the maximum of its spectrum (the 22.5 keV peak on the left)
    EXPECT_NEAR(gainMap.fFullSlope, 0.01, 1e-4);

    // Spectra of the segments and linear fits of the two peaks
    ASSERT_NE(gainMap.GetSegmentSpectrum(1, 0), nullptr);
    EXPECT_NEAR(gainMap.GetSegmentSpectrum(1, 0)->Integral(), 6000, 1);
    ASSERT_NE(gainMap.GetSegmentLinearFit(0, 0), nullptr);
    EXPECT_EQ(gainMap.GetSegmentLinearFit(0, 0)->GetN(), 2);
    EXPECT_EQ(gainMap.GetSegmentSpectrum(2, 0), nullptr);

    // The columns: calibrated with the segment of the event (NaN without position) and the whole readout
    gainMap.Apply(dataSet);
    EXPECT_EQ(gainMap.GetEnergyColumn(), "gainMap_Energy");
    const auto charge = *dataSet.GetDataFrame().Take<double>("charge");
    const auto posX = *dataSet.GetDataFrame().Take<double>("posX");
    const auto energy = *dataSet.GetDataFrame().Take<double>("gainMap_Energy");
    const auto full = *dataSet.GetDataFrame().Take<double>("gainMap_EnergyNoSegmentation");
    ASSERT_EQ(energy.size(), 12010u);
    for (size_t i = 0; i < energy.size(); i++) {
        EXPECT_NEAR(full[i], gainMap.fFullSlope * charge[i] + gainMap.fFullIntercept, 1e-9);
        if (std::isnan(posX[i])) {
            EXPECT_TRUE(std::isnan(energy[i]));
            continue;
        }
        EXPECT_NEAR(energy[i], gainMap.GetSlope(posX[i], 0) * charge[i] + gainMap.GetIntercept(posX[i], 0),
                    1e-9);
    }

    // The relative gain of the segments: the 22.5 keV peak over the one of the whole readout (on the left)
    const auto map = gainMap.GetGainMap(0);
    ASSERT_NE(map, nullptr);
    EXPECT_EQ(map->GetNbinsX(), 2);
    EXPECT_EQ(map->GetNbinsY(), 1);
    EXPECT_NEAR(map->GetBinContent(1, 1), 1, 0.01);
    EXPECT_NEAR(map->GetBinContent(2, 1), 2, 0.02);
    EXPECT_EQ(gainMap.GetGainMap(2), nullptr);

    // A refit of a peak of a segment keeps its calibration
    gainMap.RefitAt(5, 0, 22.5, {4000, 5000});
    EXPECT_NEAR(gainMap.GetSlope(5, 0), 0.005, 5e-5);

    // Stored in the dataset and read back with its objects
    gainMap.UpdateFile(path);
    TRestDataSetGainMap read;
    read.ReadFromFile(path, "gainMap");
    EXPECT_NEAR(read.GetSlope(5, 0), gainMap.GetSlope(5, 0), 1e-12);
    EXPECT_NEAR(read.fFullSlope, gainMap.fFullSlope, 1e-12);
    ASSERT_NE(read.GetSegmentSpectrum(0, 0), nullptr);
    EXPECT_NEAR(read.GetSegmentSpectrum(0, 0)->Integral(), 6000, 1);
    // The gain map of each peak in the dataset
    TFile stored(path.c_str());
    for (const std::string peak : {"0", "1"}) {
        const std::string key = "RESTDataSetStore/TRestDataSetGainMap/gainMap/relativeGain_" + peak;
        auto* storedMap = stored.Get<TH2D>(key.c_str());
        ASSERT_NE(storedMap, nullptr) << peak;
        EXPECT_NEAR(storedMap->GetBinContent(2, 1), 2, 0.02) << peak;
    }
}

TEST(DataSetGainMap, RejectedSegments) {
    // A gain beyond maxGainDeviation (the right half, gain 2 relative to the whole readout): calibrated with
    // the whole readout, 0 in the gain map
    YAML::Node config = YAML::Load(kGainMapConfig);
    config["maxGainDeviation"] = 0.3;
    TRestDataSet dataSet(WriteGainMapDataSet());
    TRestDataSetGainMap deviation("gainMap", config);
    deviation.ObtainParameters(dataSet, nullptr);
    EXPECT_FALSE(deviation.IsRejected(0, 0));
    EXPECT_TRUE(deviation.IsRejected(1, 0));
    EXPECT_EQ(deviation.GetRejection(0, 0), "");
    EXPECT_NE(deviation.GetRejection(1, 0).find("maxGainDeviation"), std::string::npos)
        << deviation.GetRejection(1, 0);
    EXPECT_NEAR(deviation.GetSlope(-5, 0), 0.01, 1e-4);
    EXPECT_DOUBLE_EQ(deviation.GetSlope(5, 0), deviation.fFullSlope);
    EXPECT_DOUBLE_EQ(deviation.GetIntercept(5, 0), deviation.fFullIntercept);
    const auto map = deviation.GetGainMap(0);
    ASSERT_NE(map, nullptr);
    EXPECT_NEAR(map->GetBinContent(1, 1), 1, 0.01);
    EXPECT_EQ(map->GetBinContent(2, 1), 0);
    // A refit giving a calibration line accepts it again
    deviation.RefitAt(5, 0, 22.5, {4000, 5000});
    EXPECT_FALSE(deviation.IsRejected(1, 0));
    EXPECT_TRUE(deviation.fRejectionReasons.empty());
    EXPECT_NEAR(deviation.GetSlope(5, 0), 0.005, 5e-5);

    // Fewer entries than minEntries (6000 in each segment): not fitted, both rejected
    config = YAML::Load(kGainMapConfig);
    config["minEntries"] = 7000;
    TRestDataSetGainMap fewEntries("gainMap", config);
    fewEntries.ObtainParameters(dataSet, nullptr);
    EXPECT_EQ(fewEntries.fRejected.size(), 2u);
    EXPECT_DOUBLE_EQ(fewEntries.GetSlope(-5, 0), fewEntries.fFullSlope);
    ASSERT_NE(fewEntries.GetSegmentLinearFit(0, 0), nullptr);
    EXPECT_EQ(fewEntries.GetSegmentLinearFit(0, 0)->GetN(), 0);
    // A rejected segment drawn as rejected
    fewEntries.DrawSegmentSpectrum(0, 0);
    const std::string title = fewEntries.GetSegmentSpectrum(0, 0)->GetTitle();
    EXPECT_NE(title.find("rejected"), std::string::npos) << title;
}

TEST(DataSetGainMap, MedianAndFilledSegments) {
    // The position of the peaks by the median of their windows: the same calibration as the fits
    YAML::Node config = YAML::Load(kGainMapConfig);
    config["peakEstimator"] = "Median";
    TRestDataSet dataSet(WriteGainMapDataSet());
    TRestDataSetGainMap median("gainMap", config);
    EXPECT_EQ(median.fPeakEstimator, "median");
    median.ObtainParameters(dataSet, nullptr);
    EXPECT_TRUE(median.fRejected.empty());
    EXPECT_NEAR(median.GetSlope(-5, 0), 0.01, 1e-4);
    EXPECT_NEAR(median.GetSlope(5, 0), 0.005, 5e-5);
    EXPECT_NEAR(median.fFullSlope, 0.01, 1e-4);
    // A refit uses the median too
    median.RefitAt(5, 0, 22.5, {4000, 5000});
    EXPECT_NEAR(median.GetSlope(5, 0), 0.005, 5e-5);

    // fillRejected: the right half rejected (maxGainDeviation) takes the calibration of its only valid
    // neighbour, the left half, instead of the whole readout
    config["maxGainDeviation"] = 0.3;
    config["fillRejected"] = true;
    TRestDataSetGainMap filled("gainMap", config);
    filled.ObtainParameters(dataSet, nullptr);
    EXPECT_TRUE(filled.IsRejected(1, 0));
    EXPECT_NE(filled.GetRejection(1, 0).find("filled with 1 neighbours"), std::string::npos)
        << filled.GetRejection(1, 0);
    EXPECT_DOUBLE_EQ(filled.GetSlope(5, 0), filled.GetSlope(-5, 0));
    EXPECT_DOUBLE_EQ(filled.GetIntercept(5, 0), filled.GetIntercept(-5, 0));
    // A refit of the left half (the upper side of its peak: another median) changes the right one too
    const double slope = filled.GetSlope(-5, 0);
    filled.Refit(0, 0, 0, {2250, 2500});
    EXPECT_GT(std::abs(filled.GetSlope(-5, 0) - slope), 1e-4);
    EXPECT_DOUBLE_EQ(filled.GetSlope(5, 0), filled.GetSlope(-5, 0));
    EXPECT_DOUBLE_EQ(filled.GetIntercept(5, 0), filled.GetIntercept(-5, 0));
    // A refit of the right half without counts in the windows of its two peaks (with one of them, the line
    // of the other and (0, 0) is accepted): rejected again and filled, not the whole readout
    filled.Refit(1, 0, 0, {5700, 5900});
    filled.Refit(1, 0, 1, {5700, 5900});
    EXPECT_TRUE(filled.IsRejected(1, 0));
    EXPECT_DOUBLE_EQ(filled.GetSlope(5, 0), filled.GetSlope(-5, 0));
    const std::string reason = filled.GetRejection(1, 0);
    EXPECT_NE(reason.find("filled with 1 neighbours"), std::string::npos) << reason;
    EXPECT_EQ(reason.find("filled"), reason.rfind("filled")) << reason;

    // Both rejected (minEntries): no valid neighbour, the whole readout
    config["minEntries"] = 7000;
    TRestDataSetGainMap none("gainMap", config);
    none.ObtainParameters(dataSet, nullptr);
    EXPECT_EQ(none.fRejected.size(), 2u);
    EXPECT_DOUBLE_EQ(none.GetSlope(5, 0), none.fFullSlope);
    EXPECT_EQ(none.GetRejection(1, 0).find("filled"), std::string::npos);
    // A refit of the whole readout changes them
    const double fullSlope = none.fFullSlope;
    none.RefitFull(0, {2250, 2500});
    EXPECT_GT(std::abs(none.fFullSlope - fullSlope), 1e-4);
    EXPECT_DOUBLE_EQ(none.GetSlope(5, 0), none.fFullSlope);
    EXPECT_DOUBLE_EQ(none.GetIntercept(5, 0), none.fFullIntercept);
}

TEST(DataSetGainMap, EmptySpectrumNotCalibrated) {
    // A range above every event: the spectra are empty, the energies NaN (not 0 keV, a valid energy)
    YAML::Node config = YAML::Load(kGainMapConfig);
    config["range"] = YAML::Load("[10000, 20000]");
    TRestDataSet dataSet(WriteGainMapDataSet());
    TRestDataSetGainMap gainMap("gainMap", config);
    gainMap.ObtainParameters(dataSet, nullptr);
    EXPECT_TRUE(std::isnan(gainMap.fFullSlope));
    EXPECT_TRUE(std::isnan(gainMap.fFullIntercept));
    EXPECT_EQ(gainMap.fRejected.size(), 2u);
    EXPECT_EQ(gainMap.GetRejection(0, 0), "empty spectrum");
    EXPECT_TRUE(std::isnan(gainMap.GetSlope(-5, 0)));
    gainMap.Apply(dataSet);
    for (const std::string column : {"gainMap_Energy", "gainMap_EnergyNoSegmentation"}) {
        const auto energy = *dataSet.GetDataFrame().Take<double>(column);
        ASSERT_EQ(energy.size(), 12010u) << column;
        for (const double e : energy) ASSERT_TRUE(std::isnan(e)) << column;
    }
}

TEST(DataSetGainMap, Errors) {
    YAML::Node noPeaks = YAML::Load(kGainMapConfig);
    noPeaks.remove("peaks");
    EXPECT_THROW(TRestDataSetGainMap("gainMap", noPeaks), std::runtime_error);
    YAML::Node badSplit = YAML::Load(kGainMapConfig);
    badSplit["splitX"] = YAML::Load("[0, 0]");
    EXPECT_THROW(TRestDataSetGainMap("gainMap", badSplit), std::runtime_error);
    YAML::Node noSpatial = YAML::Load(kGainMapConfig);
    noSpatial.remove("spatialObservableY");
    EXPECT_THROW(TRestDataSetGainMap("gainMap", noSpatial), std::runtime_error);
    YAML::Node negative = YAML::Load(kGainMapConfig);
    negative["minEntries"] = -1;
    EXPECT_THROW(TRestDataSetGainMap("gainMap", negative), std::runtime_error);
    negative = YAML::Load(kGainMapConfig);
    negative["maxGainDeviation"] = -0.1;
    EXPECT_THROW(TRestDataSetGainMap("gainMap", negative), std::runtime_error);
    YAML::Node estimator = YAML::Load(kGainMapConfig);
    estimator["peakEstimator"] = "mode";
    EXPECT_THROW(TRestDataSetGainMap("gainMap", estimator), std::invalid_argument);

    // Segments without edges need the readout of the dataset (none here)
    YAML::Node segments = YAML::Load(kGainMapConfig);
    segments.remove("splitX");
    segments.remove("splitY");
    segments["segments"] = YAML::Load("[2, 2]");
    TRestDataSetGainMap withoutReadout("gainMap", segments);
    TRestDataSet dataSet(WriteGainMapDataSet());
    EXPECT_THROW(withoutReadout.ObtainParameters(dataSet, nullptr), std::runtime_error);
}

// ---------------------------------------------------------------------------
// TRestDataSetChannelGain
// ---------------------------------------------------------------------------

TEST(DataSetChannelGain, FitOfTheStripsBalancingXAndY) {
    auto detector = MakeDetector();
    // Gains of the strips: the X strip 1 25 % higher, the X strip 2 20 % lower, the Y strip 3 10 % lower
    std::map<int, double> trueGain;
    for (int n = 0; n < kNChannels; n++) {
        trueGain[XStrip(n)] = n == 1 ? 1.25 : (n == 2 ? 0.8 : 1);
        trueGain[YStrip(n)] = n == 3 ? 0.9 : 1;
    }
    // Events of a peak: the charge split between the X and Y strips around a half, and among the strips of
    // each group at random; a channel not in the readout (999, half of the charge) is not fitted and not
    // in the balance of the groups. The X/Y split of each event is a noise of the fit (statistical error of
    // a gain ~1.5 % with 3000 events, ~0.5 % with 20000)
    TRandom3 random(5);
    std::vector<ROOT::RVec<int>> ids;
    std::vector<ROOT::RVec<double>> amplitudes;
    for (int e = 0; e < 20000; e++) {
        const double charge = random.Gaus(1000, 30);
        const double fractionX = random.Uniform(0.45, 0.55);
        ROOT::RVec<int> id;
        ROOT::RVec<double> amplitude;
        for (const bool x : {true, false}) {
            std::vector<double> weights(kNChannels);
            double sum = 0;
            for (double& w : weights) {
                w = random.Uniform(0.2, 1);
                sum += w;
            }
            for (int n = 0; n < kNChannels; n++) {
                const int channel = x ? XStrip(n) : YStrip(n);
                id.push_back(channel);
                amplitude.push_back(trueGain[channel] * charge * (x ? fractionX : 1 - fractionX) *
                                    weights[n] / sum);
            }
        }
        id.push_back(999);
        amplitude.push_back(500);
        ids.push_back(id);
        amplitudes.push_back(amplitude);
    }

    EXPECT_EQ(TRestDataSetChannelGain::ChannelGroup(detector.readout, XStrip(0)), 1);  // x defined
    EXPECT_EQ(TRestDataSetChannelGain::ChannelGroup(detector.readout, YStrip(0)), 2);  // y defined
    EXPECT_EQ(TRestDataSetChannelGain::ChannelGroup(detector.readout, 999), -1);
    EXPECT_EQ(TRestDataSetChannelGain::ChannelGroup(nullptr, 999), 0);

    const auto result = TRestDataSetChannelGain::FitGains(ids, amplitudes, detector.readout);
    EXPECT_EQ(result.events, 20000);
    std::map<int, double> gain;
    for (size_t c = 0; c < result.channels.size(); c++) gain[result.channels[c]] = result.gains[c];
    ASSERT_EQ(gain.size(), 2u * kNChannels + 1);
    EXPECT_DOUBLE_EQ(gain[999], 1);
    // The gains relative to the X strip 0, the same for the X and the Y strips
    for (const auto& [channel, g] : trueGain) EXPECT_NEAR(gain[channel] / g / gain[XStrip(0)], 1, 0.02);
    EXPECT_NEAR(gain[YStrip(0)] / gain[XStrip(0)], 1, 0.02);
    // The mean total amplitude is kept
    double raw = 0, corrected = 0;
    for (size_t e = 0; e < ids.size(); e++) {
        for (size_t s = 0; s < ids[e].size(); s++) {
            raw += amplitudes[e][s];
            corrected += amplitudes[e][s] / gain[ids[e][s]];
        }
    }
    EXPECT_NEAR(corrected / raw, 1, 1e-9);

    // An excluded channel and the channels with few events keep the gain 1
    const auto excluded = TRestDataSetChannelGain::FitGains(ids, amplitudes, detector.readout, {XStrip(1)});
    std::map<int, double> excludedGain;
    for (size_t c = 0; c < excluded.channels.size(); c++) {
        excludedGain[excluded.channels[c]] = excluded.gains[c];
    }
    EXPECT_DOUBLE_EQ(excludedGain[XStrip(1)], 1);
    EXPECT_NEAR(excludedGain[XStrip(2)] / 0.8 / excludedGain[XStrip(0)], 1, 0.05);
    // A fixed channel of gain 1: every gain is the true one (the channel 999 in the target of the groups
    // biased the X strips against the Y strips by ~10 %)
    const auto fixed = TRestDataSetChannelGain::FitGains(ids, amplitudes, detector.readout, {XStrip(3)});
    for (size_t c = 0; c < fixed.channels.size(); c++) {
        if (fixed.channels[c] == 999) continue;
        EXPECT_NEAR(fixed.gains[c] / trueGain[fixed.channels[c]], 1, 0.03) << fixed.channels[c];
    }
    const auto few = TRestDataSetChannelGain::FitGains(ids, amplitudes, detector.readout, {}, 50000);
    for (const double g : few.gains) EXPECT_DOUBLE_EQ(g, 1);
}

TEST(DataSetChannelGain, ProcessOfADataSet) {
    // A dataset of one run with two channels in each event, the channel 2 with twice the gain; no readout:
    // a single group
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    const std::string path = std::string(TESTS_WORK_DIR) + "/channelgain_" + test->name() + ".root";
    {
        TFile file(path.c_str(), "RECREATE");
        TTree tree("AnalysisTree", "AnalysisTree");
        int runIndex = 0, eventID = 0;
        std::vector<int> ids;
        std::vector<double> amplitudes;
        tree.Branch("runIndex", &runIndex);
        tree.Branch("eventID", &eventID);
        tree.Branch("rawToSignal_SignalsID", &ids);
        tree.Branch("rawToSignal_SignalsMaxAmplitude", &amplitudes);
        TRandom3 random(3);
        for (int i = 0; i < 2000; i++) {
            eventID = i;
            const double share = random.Uniform(0.3, 0.7);
            ids = {1, 2};
            amplitudes = {100 * share, 2 * 100 * (1 - share)};
            tree.Fill();
        }
        tree.Write();
        TObjString runs("- run: {runNumber: 1}\n  fileName: a.root\n  entries: 2000\n  processing: 0\n");
        file.WriteTObject(&runs, "RESTDataSetInfo");
    }
    TRestDataSet dataSet(path);
    TRestDataSetChannelGain channelGain("channelGain",
                                        YAML::Load("{class: TRestDataSetChannelGain, verbose: error}"));
    channelGain.ObtainParameters(dataSet, nullptr);
    EXPECT_EQ(channelGain.fEvents, 2000);
    EXPECT_EQ(channelGain.fChannels, (std::vector<int>{1, 2}));
    EXPECT_NEAR(channelGain.GetGain(2) / channelGain.GetGain(1), 2, 1e-6);
    EXPECT_DOUBLE_EQ(channelGain.GetGain(77), 1);

    // The column of the corrected amplitudes
    channelGain.Apply(dataSet);
    const auto corrected = *dataSet.GetDataFrame().Take<ROOT::RVec<double>>("channelGain_Amplitudes");
    const auto raw = *dataSet.GetDataFrame().Take<ROOT::RVec<double>>("rawToSignal_SignalsMaxAmplitude");
    ASSERT_EQ(corrected.size(), 2000u);
    EXPECT_NEAR(corrected[0][1], raw[0][1] / channelGain.GetGain(2), 1e-9);

    // Stored in the dataset and read back
    channelGain.UpdateFile(path);
    TRestDataSetChannelGain read;
    read.ReadFromFile(path, "channelGain");
    EXPECT_NEAR(read.GetGain(2), channelGain.GetGain(2), 1e-12);

    // Errors: minEntries, results of different sizes, columns not in the dataset
    EXPECT_THROW(TRestDataSetChannelGain("c", YAML::Load("{minEntries: 0}")), std::runtime_error);
    EXPECT_THROW(TRestDataSetChannelGain("c", YAML::Load("{channels: [1], gains: []}")), std::runtime_error);
    TRestDataSetChannelGain other("c", YAML::Load("{idColumn: missing}"));
    TRestDataSet again(path);
    EXPECT_THROW(other.ObtainParameters(again, nullptr), std::runtime_error);
}
