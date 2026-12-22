/// Unit tests of the track library (GoogleTest, BUILD_TESTING): TRestTrackEvent and TRestTrack built by hand,
/// and the reduction, path minimization, linearization and analysis processes on tracks of known geometry
/// (straight lines of hits with a known length and direction; for the path, open and closed shortest paths
/// of small known sets, exact and heuristic; reduction of reduced tracks keeping their spread; strip
/// projections and tracks without energy in the analysis). The observables are read from an in-memory
/// analysis tree given to the process through a TRestRun. The event is also drawn (DrawEvent) in a canvas in
/// batch mode.

#include <TCanvas.h>
#include <TGraph.h>
#include <TH1.h>
#include <TMarker.h>
#include <TPad.h>
#include <TPolyLine3D.h>
#include <TPolyMarker3D.h>
#include <TROOT.h>
#include <TRestRun.h>
#include <TRestTrack.h>
#include <TRestTrackAnalysisProcess.h>
#include <TRestTrackBlobAnalysisProcess.h>
#include <TRestTrackEvent.h>
#include <TRestTrackLineAnalysisProcess.h>
#include <TRestTrackLinearizationProcess.h>
#include <TRestTrackPathMinimizationProcess.h>
#include <TRestTrackReductionProcess.h>
#include <TTree.h>
#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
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

/// Adds a track with the hits start + i * step (i = 0 ... n - 1), the energy of each one given by energy(i)
void AddLine(TRestTrackEvent& event, int trackID, int n, const XYZVector& start, const XYZVector& step,
             const std::function<double(int)>& energy, HitType type = HitType::XYZ) {
    event.AddTrack(trackID, 0);
    for (int i = 0; i < n; i++) {
        XYZVector position = start + double(i) * step;
        if (!TRestHitsData::IsDefined(type, 0)) position.SetX(kNaN);
        if (!TRestHitsData::IsDefined(type, 1)) position.SetY(kNaN);
        if (!TRestHitsData::IsDefined(type, 2)) position.SetZ(kNaN);
        event.AddHitToTrack(position, energy(i), 0, type);
    }
}

double Constant(int) { return 1; }

/// Distance from a point to the line through the origin along direction
double DistanceToLine(const XYZVector& point, const XYZVector& direction) {
    return point.Cross(direction.Unit()).R();
}

/// Positions of the hits of a track, in their order
std::vector<XYZVector> TrackPositions(const TRestTrackEvent& event, int track) {
    const TRestHits hits = event.GetTrack(track).GetHits();
    std::vector<XYZVector> positions;
    for (int n = 0; n < (int)hits.GetNumberOfHits(); n++) positions.push_back(hits.GetPosition(n));
    return positions;
}

}  // namespace

// ============================================================================
// Event
// ============================================================================

TEST(TrackEvent, TracksAndGetters) {
    TRestTrackEvent event;
    event.SetID(4);
    AddLine(event, 1, 11, {0, 0, 0}, {1, 0, 0}, [](int) { return 2.; });
    AddLine(event, 2, 3, {0, 5, 0}, {0, 0, 1}, Constant);
    AddLine(event, 3, 4, {0, 0, 1}, {1, 0, 0}, Constant, HitType::XZ);
    AddLine(event, 4, 2, {0, 0, 1}, {0, 1, 0}, [](int) { return 5.; }, HitType::YZ);

    ASSERT_EQ(event.GetNumberOfTracks(), 4);
    EXPECT_EQ(event.GetTotalHits(), 20);
    EXPECT_EQ(event.GetNumberOfTracks("X"), 1);
    EXPECT_EQ(event.GetNumberOfTracks("Y"), 1);
    EXPECT_EQ(event.GetNumberOfTracks("XYZ"), 2);
    EXPECT_EQ(event.GetNumberOfTracks(""), 4);
    EXPECT_FALSE(event.isXYZ());
    EXPECT_TRUE(event.isXZ(2));
    EXPECT_TRUE(event.isYZ(3));

    EXPECT_NEAR(event.GetEnergy(), 22 + 3 + 4 + 10, 1e-6);
    EXPECT_NEAR(event.GetEnergy("X"), 4, 1e-6);
    EXPECT_NEAR(event.GetEnergy("Y"), 10, 1e-6);
    EXPECT_NEAR(event.GetTrackEnergy(0), 22, 1e-6);
    EXPECT_NEAR(event.GetTrackLength(0), 10, 1e-5);
    EXPECT_NEAR(event.GetTrackVolume(0), 100, 1e-4);
    EXPECT_NEAR(event.GetTrackMeanPosition(0).X(), 5, 1e-5);
    // The distances of the XZ track in its plane
    EXPECT_NEAR(event.GetTrackLength(2), 3, 1e-5);

    // Main tracks of each projection ("" is XYZ)
    EXPECT_EQ(event.GetMaxEnergyTrack().GetTrackID(), 1);
    EXPECT_EQ(event.GetSecondMaxEnergyTrack().GetTrackID(), 2);
    EXPECT_EQ(event.GetMaxEnergyTrackInX().GetTrackID(), 3);
    EXPECT_EQ(event.GetMaxEnergyTrackInY().GetTrackID(), 4);
    EXPECT_EQ(event.GetSecondMaxEnergyTrack("X").GetEvent(), nullptr);
    EXPECT_NEAR(event.GetMaxEnergyTrackLength(), 10, 1e-5);
    EXPECT_NEAR(event.GetMaxEnergyTrackVolume(), 100, 1e-4);

    TRestTrack track = event.GetTrackById(2);
    ASSERT_NE(track.GetEvent(), nullptr);
    EXPECT_EQ(track.GetIndex(), 1u);
    EXPECT_EQ(track.GetNumberOfHits(), 3);
    EXPECT_EQ(track.GetParentID(), 0);
    EXPECT_NEAR(track.GetEnergy(), 3, 1e-6);
    EXPECT_NEAR(track.GetLength(), 2, 1e-5);
    EXPECT_NEAR(track.GetHits().GetZ(2), 2, 1e-6);
    EXPECT_NEAR(track.GetHits().GetY(0), 5, 1e-6);

    // Invalid tracks
    EXPECT_EQ(event.GetTrackById(99).GetEvent(), nullptr);
    TRestTrack invalid;
    EXPECT_EQ(invalid.GetTrackID(), -1);
    EXPECT_EQ(invalid.GetNumberOfHits(), 0);
    EXPECT_DOUBLE_EQ(invalid.GetEnergy(), 0);

    TRestTrackEvent copy;
    copy.CopyFrom(&event);
    EXPECT_EQ(copy.GetID(), 4);
    EXPECT_EQ(copy.GetNumberOfTracks(), 4);
    EXPECT_NEAR(copy.GetTrackEnergy(3), 10, 1e-6);
}

TEST(TrackEvent, RemoveSortAndMerge) {
    TRestTrackEvent event;
    AddLine(event, 1, 3, {0, 0, 0}, {1, 0, 0}, Constant);
    event.AddTrack(2, 1);
    event.AddHitToTrack({0, 0, 3}, 1, 0, HitType::XYZ, {0.1, 0.2, 0.3});
    event.AddHitToTrack({0, 0, 1}, 3, 0, HitType::XYZ);
    event.AddHitToTrack({0, 0, 2}, 2, 0, HitType::XYZ);

    EXPECT_NEAR(event.GetSigmaY(1, 0), 0.2, 1e-6);
    EXPECT_NEAR(event.GetClusterSize(1, 0), std::sqrt(0.01 + 0.04 + 0.09), 1e-6);
    EXPECT_EQ(event.GetParentID(1), 1);

    // Default order: increasing z; the sigmas follow their hits
    event.SortTrackHits(1);
    TRestTrack track = event.GetTrack(1);
    EXPECT_NEAR(track.GetHits().GetZ(0), 1, 1e-6);
    EXPECT_NEAR(track.GetHits().GetZ(2), 3, 1e-6);
    EXPECT_NEAR(event.GetSigmaZ(1, 2), 0.3, 1e-6);

    // Energy weighted merge of the hits 0 (z = 1, E = 3) and 1 (z = 2, E = 2)
    event.MergeTrackHits(1, 0, 1);
    ASSERT_EQ(event.GetNumberOfHits(1), 2);
    EXPECT_NEAR(event.GetTrack(1).GetHits().GetZ(0), (3 * 1 + 2 * 2) / 5., 1e-5);
    EXPECT_NEAR(event.GetTrack(1).GetHits().GetEnergy(0), 5, 1e-6);
    EXPECT_NEAR(event.GetTrackEnergy(1), 6, 1e-6);

    event.RemoveTrackHit(0, 0);
    EXPECT_EQ(event.GetNumberOfHits(0), 2);
    EXPECT_NEAR(event.GetTrack(0).GetHits().GetX(0), 1, 1e-6);
    // The sigmas of the next track follow its first hit, one earlier now (TRACK-8)
    EXPECT_NEAR(event.GetSigmaZ(1, 1), 0.3, 1e-6);

    // Removing the first track keeps the hits of the second one
    event.RemoveTrack(0);
    ASSERT_EQ(event.GetNumberOfTracks(), 1);
    EXPECT_EQ(event.GetTrackID(0), 2);
    EXPECT_EQ(event.GetTotalHits(), 2);
    EXPECT_NEAR(event.GetSigmaZ(0, 1), 0.3, 1e-6);
    EXPECT_NEAR(event.GetTrackEnergy(0), 6, 1e-6);

    event.RemoveTracks();
    EXPECT_EQ(event.GetNumberOfTracks(), 0);
    EXPECT_EQ(event.GetMaxEnergyTrack().GetEvent(), nullptr);
}

// ============================================================================
// Reconstruction processes
// ============================================================================

TEST(TrackReductionProcess, LineReducedToNodes) {
    for (const std::string kMeans : {"false", "true"}) {
        TRestTrackReductionProcess process(
            "reduction",
            YAML::Load("{startingDistance: 0.5 mm, minimumDistance: 3 mm, distanceStepFactor: 1.5, "
                       "maxNodes: 10, kMeans: " +
                       kMeans + "}"));
        process.Initialize();

        TRestTrackEvent input, output;
        input.SetID(2);
        AddLine(input, 7, 100, {0, 0, 0}, {1, 0, 0}, Constant);
        AddLine(input, 8, 20, {0, 0, 5}, {0.5, 0, 0}, Constant, HitType::XZ);
        ASSERT_TRUE(process.ProcessEvent(input, output));

        EXPECT_EQ(output.GetID(), 2);
        ASSERT_EQ(output.GetNumberOfTracks(), 2);
        EXPECT_EQ(output.GetParentID(0), 7);
        EXPECT_EQ(output.GetParentID(1), 8);
        const int nodes = output.GetNumberOfHits(0);
        EXPECT_GE(nodes, 2) << "kMeans " << kMeans;
        EXPECT_LE(nodes, 10) << "kMeans " << kMeans;
        // The energy is kept and the nodes stay on the line, inside its extent
        EXPECT_NEAR(output.GetTrackEnergy(0), 100, 1e-3);
        const TRestHits hits = output.GetTrack(0).GetHits();
        double sigmaX = 0;
        for (int n = 0; n < nodes; n++) {
            EXPECT_NEAR(hits.GetY(n), 0, 1e-6);
            EXPECT_NEAR(hits.GetZ(n), 0, 1e-6);
            EXPECT_GE(hits.GetX(n), -1e-4);
            EXPECT_LE(hits.GetX(n), 99 + 1e-4);
            sigmaX = std::max(sigmaX, output.GetSigmaX(0, n));
        }
        EXPECT_GT(sigmaX, 0);  // spread of the hits of each node

        // XZ track: the undefined coordinate stays NaN
        EXPECT_NEAR(output.GetTrackEnergy(1), 20, 1e-3);
        EXPECT_TRUE(output.isXZ(1));
        EXPECT_TRUE(std::isnan(output.GetTrack(1).GetHits().GetY(0)));
    }

    TRestTrackReductionProcess bad("reduction", YAML::Load("{distanceStepFactor: 1}"));
    EXPECT_THROW(bad.Initialize(), std::runtime_error);
}

TEST(TrackReductionProcess, InputSigmasKeptWithKMeans) {
    // Hits along X with a sigma 0.5 in Y (e.g. already reduced): the nodes keep it, also after k-means
    for (const std::string kMeans : {"false", "true"}) {
        const std::string config =
            "{startingDistance: 0.5 mm, minimumDistance: 3 mm, maxNodes: 10, kMeans: " + kMeans + "}";
        TRestTrackReductionProcess process("reduction", YAML::Load(config));
        process.Initialize();
        TRestTrackEvent input, output;
        input.AddTrack(1, 0);
        for (int x = 0; x < 50; x++) input.AddHitToTrack({double(x), 0, 0}, 1, 0, HitType::XYZ, {0, 0.5, 0});
        ASSERT_TRUE(process.ProcessEvent(input, output));
        ASSERT_EQ(output.GetNumberOfTracks(), 1);
        ASSERT_GE(output.GetNumberOfHits(0), 2);
        for (int n = 0; n < output.GetNumberOfHits(0); n++) {
            EXPECT_NEAR(output.GetSigmaY(0, n), 0.5, 1e-6) << "kMeans " << kMeans << ", node " << n;
        }
    }
}

TEST(TrackReductionProcess, KMeansOnReducedTrack) {
    // 100 hits at (x, x % 2, 0), x = 0 ... 99, of energy 1: mean (49.5, 0.5), variance (100^2 - 1) / 12 =
    // 833.25 in X and 0.25 in Y. Each node holds the energy weighted spread of its hits around it (the
    // sigmas of the input hits included), so the nodes keep the total second moment of the hits:
    // sum_n E_n (sigma_n^2 + (x_n - mean)^2) / E. A reduced track reduced again keeps it too, also with
    // k-means; when k-means left out the input sigmas (TRACK-1) the spread inside the first nodes was lost
    // (830.4 in X and 0 in Y with these nodes)
    TRestTrackReductionProcess first(
        "reduction", YAML::Load("{startingDistance: 0.5 mm, minimumDistance: 3 mm, maxNodes: 30}"));
    first.Initialize();
    TRestTrackEvent input, reduced;
    input.AddTrack(1, 0);
    for (int x = 0; x < 100; x++) input.AddHitToTrack({double(x), double(x % 2), 0}, 1, 0, HitType::XYZ);
    ASSERT_TRUE(first.ProcessEvent(input, reduced));
    ASSERT_EQ(reduced.GetNumberOfTracks(), 1);
    ASSERT_LE(reduced.GetNumberOfHits(0), 30);

    for (const std::string kMeans : {"false", "true"}) {
        TRestTrackReductionProcess second(
            "reduction", YAML::Load("{startingDistance: 1 mm, minimumDistance: 10 mm, maxNodes: 5, kMeans: " +
                                    kMeans + "}"));
        second.Initialize();
        TRestTrackEvent output;
        ASSERT_TRUE(second.ProcessEvent(reduced, output));
        ASSERT_EQ(output.GetNumberOfTracks(), 1);
        EXPECT_EQ(output.GetParentID(0), 1);
        const int nodes = output.GetNumberOfHits(0);
        EXPECT_GE(nodes, 2) << "kMeans " << kMeans;  // k-means needs 2 nodes at least
        EXPECT_LE(nodes, 5) << "kMeans " << kMeans;

        const auto positions = TrackPositions(output, 0);
        const TRestHits hits = output.GetTrack(0).GetHits();
        double energy = 0, meanX = 0, meanY = 0;
        for (int n = 0; n < nodes; n++) {
            energy += hits.GetEnergy(n);
            meanX += hits.GetEnergy(n) * positions[n].X();
            meanY += hits.GetEnergy(n) * positions[n].Y();
        }
        meanX /= energy;
        meanY /= energy;
        double momentX = 0, momentY = 0, momentZ = 0;
        for (int n = 0; n < nodes; n++) {
            const double e = hits.GetEnergy(n), dx = positions[n].X() - meanX, dy = positions[n].Y() - meanY;
            momentX += e * (std::pow(output.GetSigmaX(0, n), 2) + dx * dx) / energy;
            momentY += e * (std::pow(output.GetSigmaY(0, n), 2) + dy * dy) / energy;
            momentZ += e * (std::pow(output.GetSigmaZ(0, n), 2) + std::pow(positions[n].Z(), 2)) / energy;
        }
        EXPECT_NEAR(energy, 100, 1e-3) << "kMeans " << kMeans;
        EXPECT_NEAR(meanX, 49.5, 1e-3) << "kMeans " << kMeans;
        EXPECT_NEAR(meanY, 0.5, 1e-5) << "kMeans " << kMeans;
        EXPECT_NEAR(momentX, 833.25, 0.01) << "kMeans " << kMeans;
        EXPECT_NEAR(momentY, 0.25, 1e-4) << "kMeans " << kMeans;
        EXPECT_NEAR(momentZ, 0, 1e-9) << "kMeans " << kMeans;
    }
}

TEST(TrackReductionProcess, MixedTypesKept) {
    TRestTrackReductionProcess process("reduction", YAML::Load("{maxNodes: 2}"));
    process.Initialize();

    TRestTrackEvent input, output;
    input.AddTrack(1, 0);
    input.AddHitToTrack({0, kNaN, 0}, 1, 0, HitType::XZ);
    input.AddHitToTrack({kNaN, 1, 0}, 1, 0, HitType::YZ);
    input.AddHitToTrack({kNaN, 2, 0}, 1, 0, HitType::YZ);
    ASSERT_TRUE(process.ProcessEvent(input, output));
    ASSERT_EQ(output.GetNumberOfTracks(), 1);
    EXPECT_EQ(output.GetNumberOfHits(0), 3);
    EXPECT_EQ(output.GetParentID(0), 1);
}

TEST(TrackPathMinimizationProcess, OrdersShuffledLine) {
    AnalysisTree analysis;
    TRestTrackPathMinimizationProcess process("path", YAML::Load("{observables: [Branches]}"));
    process.SetRunInfo(&analysis.run);
    process.Initialize();

    // A line of 10 hits along X every 2 mm, in a scrambled order
    TRestTrackEvent input, output;
    input.AddTrack(5, 0);
    for (int i : {5, 0, 9, 3, 7, 1, 8, 2, 6, 4}) input.AddHitToTrack({2. * i, 1, 0}, 1 + i, 0, HitType::XYZ);
    EXPECT_GT(input.GetTrackLength(0), 18);
    ASSERT_TRUE(process.ProcessEvent(input, output));

    ASSERT_EQ(output.GetNumberOfTracks(), 1);
    EXPECT_EQ(output.GetParentID(0), 5);
    ASSERT_EQ(output.GetNumberOfHits(0), 10);
    EXPECT_NEAR(output.GetTrackLength(0), 18, 1e-4);
    EXPECT_NEAR(output.GetTrackEnergy(0), input.GetTrackEnergy(0), 1e-4);
    // Monotonic in X (either direction), each hit with its energy
    const TRestHits hits = output.GetTrack(0).GetHits();
    const double sense = hits.GetX(9) > hits.GetX(0) ? 1 : -1;
    for (int n = 1; n < 10; n++) EXPECT_GT(sense * (hits.GetX(n) - hits.GetX(n - 1)), 0);
    for (int n = 0; n < 10; n++) EXPECT_NEAR(hits.GetEnergy(n), 1 + hits.GetX(n) / 2, 1e-5);
    EXPECT_EQ(analysis.Get<int>("path_Branches"), 0);

    // A gap: one jump longer than branchFactor times the median step
    TRestTrackEvent gap, gapOutput;
    gap.AddTrack(1, 0);
    for (double x : {21., 0., 3., 1., 23., 2., 20., 4., 22.})
        gap.AddHitToTrack({x, 0, 0}, 1, 0, HitType::XYZ);
    ASSERT_TRUE(process.ProcessEvent(gap, gapOutput));
    EXPECT_NEAR(gapOutput.GetTrackLength(0), 4 + 16 + 3, 1e-4);
    EXPECT_EQ(analysis.Get<int>("path_Branches"), 1);

    // Coincident nodes (steps of 0) are left out of the median step: no jump along a continuous line
    TRestTrackEvent coincident, coincidentOutput;
    coincident.AddTrack(1, 0);
    for (double x : {0., 0., 0., 0., 0., 1., 2.}) coincident.AddHitToTrack({x, 0, 0}, 1, 0, HitType::XYZ);
    ASSERT_TRUE(process.ProcessEvent(coincident, coincidentOutput));
    EXPECT_EQ(analysis.Get<int>("path_Branches"), 0);

    // A closed path: the step back to the first hit counts. 8 hits on a half circle of radius 10 (convex:
    // the closed path is the arc, steps of 4.45 mm, and the diameter back, 20 mm, a jump)
    TRestTrackPathMinimizationProcess cyclic("path", YAML::Load("{cyclic: true, observables: [Branches]}"));
    cyclic.SetRunInfo(&analysis.run);
    cyclic.Initialize();
    TRestTrackEvent arc, arcOutput;
    arc.AddTrack(1, 0);
    for (int i = 0; i < 8; i++) {
        const double angle = M_PI * i / 7;
        arc.AddHitToTrack({10 * std::cos(angle), 10 * std::sin(angle), 0}, 1, 0, HitType::XYZ);
    }
    ASSERT_TRUE(cyclic.ProcessEvent(arc, arcOutput));
    EXPECT_EQ(analysis.Get<int>("path_Branches"), 1);

    TRestTrackPathMinimizationProcess bad("path", YAML::Load("{branchFactor: 1}"));
    EXPECT_THROW(bad.Initialize(), std::runtime_error);
}

TEST(TrackPathMinimizationProcess, CyclicAndHeuristicPaths) {
    AnalysisTree analysis;
    // Steps between consecutive hits of the first track of an event, and from the last hit to the first
    auto closedSteps = [](const TRestTrackEvent& event) {
        const auto positions = TrackPositions(event, 0);
        std::vector<double> steps;
        for (size_t n = 0; n < positions.size(); n++)
            steps.push_back((positions[(n + 1) % positions.size()] - positions[n]).R());
        return steps;
    };

    // Closed path, exact (10 hits): a ladder of 2 x 5 hits 1 mm apart, scrambled. The only closed path of
    // 10 steps of 1 mm is its border (perimeter 10); an open path of 9 steps of 1 mm may zigzag instead
    TRestTrackPathMinimizationProcess cyclic("path", YAML::Load("{cyclic: true, observables: [Branches]}"));
    cyclic.SetRunInfo(&analysis.run);
    cyclic.Initialize();
    TRestTrackEvent ladder, ladderOutput;
    ladder.AddTrack(1, 0);
    for (const auto& xy : std::vector<std::pair<double, double>>{
             {1, 0}, {1, 1}, {4, 1}, {0, 1}, {2, 0}, {0, 0}, {3, 1}, {3, 0}, {4, 0}, {2, 1}}) {
        ladder.AddHitToTrack({xy.first, xy.second, 0}, 1, 0, HitType::XYZ);
    }
    ASSERT_TRUE(cyclic.ProcessEvent(ladder, ladderOutput));
    ASSERT_EQ(ladderOutput.GetNumberOfHits(0), 10);
    for (const double step : closedSteps(ladderOutput)) EXPECT_NEAR(step, 1, 1e-5);
    EXPECT_NEAR(ladderOutput.GetTrackLength(0), 9, 1e-4);  // the open length, without the closing step
    EXPECT_EQ(analysis.Get<int>("path_Branches"), 0);

    // Closed path, heuristic (20 hits > maxExactNodes 12): 20 hits on a circle of radius 10 mm, in the
    // order 0, 7, 14, 1, 8... The shortest closed path of points on a convex curve goes around it: 20 steps
    // of 20 sin(pi / 20) mm
    TRestTrackEvent circle, circleOutput;
    circle.AddTrack(1, 0);
    for (int k = 0; k < 20; k++) {
        const double angle = 2 * M_PI * ((7 * k) % 20) / 20;
        circle.AddHitToTrack({10 * std::cos(angle), 10 * std::sin(angle), 0}, 1, 0, HitType::XYZ);
    }
    ASSERT_TRUE(cyclic.ProcessEvent(circle, circleOutput));
    ASSERT_EQ(circleOutput.GetNumberOfHits(0), 20);
    const double chord = 20 * std::sin(M_PI / 20);
    for (const double step : closedSteps(circleOutput)) EXPECT_NEAR(step, chord, 1e-4);
    EXPECT_EQ(analysis.Get<int>("path_Branches"), 0);

    // Open path, heuristic (maxExactNodes 4) and exact (default 12), on 7 hits whose shortest path (the
    // only one, among the 7! / 2 paths) is (1, 5), (0, 3), (2, 2), (3, 0), (4, 2), (6, 1), (6, 4): 5 steps
    // of sqrt(5) and one of 3 mm. The nearest neighbour paths are longer (the shortest, from (1, 5): (0, 3),
    // (2, 2), (4, 2), (6, 1), (6, 4), (3, 0), 3 sqrt(5) + 10 = 16.71 mm): 2-opt gives the shortest path
    const std::vector<XYZVector> shortest = {{1, 5, 0}, {0, 3, 0}, {2, 2, 0}, {3, 0, 0},
                                             {4, 2, 0}, {6, 1, 0}, {6, 4, 0}};
    TRestTrackEvent scattered;
    scattered.AddTrack(1, 0);
    for (int i : {0, 5, 1, 6, 4, 3, 2}) scattered.AddHitToTrack(shortest[i], 1, 0, HitType::XYZ);
    for (const std::string config : {"{maxExactNodes: 4}", "{}"}) {
        TRestTrackPathMinimizationProcess openPath("path", YAML::Load(config));
        openPath.Initialize();
        TRestTrackEvent output;
        ASSERT_TRUE(openPath.ProcessEvent(scattered, output));
        ASSERT_EQ(output.GetNumberOfHits(0), 7) << config;
        EXPECT_NEAR(output.GetTrackLength(0), 5 * std::sqrt(5.) + 3, 1e-4) << config;
        // The order of the shortest path, in either direction
        auto positions = TrackPositions(output, 0);
        if ((positions.front() - shortest.front()).R() > 1e-4)
            std::reverse(positions.begin(), positions.end());
        for (size_t n = 0; n < shortest.size(); n++)
            EXPECT_NEAR((positions[n] - shortest[n]).R(), 0, 1e-4) << config << ", hit " << n;
    }
}

TEST(TrackLinearizationProcess, NodesAlongTheLine) {
    const XYZVector direction(1, 1, 0);
    {
        TRestTrackLinearizationProcess process("linear", YAML::Load("{maxNodes: 6}"));
        process.Initialize();

        // 61 hits from the origin to 30 mm along (1, 1, 0)
        TRestTrackEvent input, output;
        AddLine(input, 3, 61, {0, 0, 0}, 0.5 * direction.Unit(), Constant);
        ASSERT_TRUE(process.ProcessEvent(input, output));
        ASSERT_EQ(output.GetNumberOfTracks(), 1);
        EXPECT_EQ(output.GetParentID(0), 3);
        ASSERT_EQ(output.GetNumberOfHits(0), 6);
        EXPECT_NEAR(output.GetTrackEnergy(0), 61, 1e-3);
        const TRestHits nodes = output.GetTrack(0).GetHits();
        for (int n = 0; n < 6; n++) {
            EXPECT_NEAR(DistanceToLine(nodes.GetPosition(n), direction), 0, 1e-3);
            const double along = nodes.GetPosition(n).Dot(direction.Unit());
            EXPECT_GE(along, -1e-3);
            EXPECT_LE(along, 30 + 1e-3);
        }
    }
    {
        // nodeDistance: length / nodeDistance + 1 nodes
        TRestTrackLinearizationProcess process("linear", YAML::Load("{maxNodes: 20, nodeDistance: 10 mm}"));
        process.Initialize();
        TRestTrackEvent input, output;
        AddLine(input, 3, 61, {0, 0, 0}, 0.5 * direction.Unit(), Constant);
        ASSERT_TRUE(process.ProcessEvent(input, output));
        EXPECT_EQ(output.GetNumberOfHits(0), 4);
    }
    {
        // fixBoundaries: the first and last nodes at the ends of the line, without energy
        TRestTrackLinearizationProcess process("linear", YAML::Load("{maxNodes: 5, fixBoundaries: true}"));
        process.Initialize();
        TRestTrackEvent input, output;
        AddLine(input, 3, 41, {0, 0, 0}, {0, 0, 0.5}, Constant);
        ASSERT_TRUE(process.ProcessEvent(input, output));
        const TRestHits nodes = output.GetTrack(0).GetHits();
        ASSERT_GE(nodes.GetNumberOfHits(), 2u);
        const int last = (int)nodes.GetNumberOfHits() - 1;
        EXPECT_NEAR(std::min(nodes.GetZ(0), nodes.GetZ(last)), 0, 1e-3);
        EXPECT_NEAR(std::max(nodes.GetZ(0), nodes.GetZ(last)), 20, 1e-3);
        EXPECT_NEAR(output.GetTrackEnergy(0), 41, 1e-3);
    }

    // Parameters out of range throw at configuration (were only logged, every track copied unchanged)
    for (const std::string yaml : {"{maxNodes: 1}", "{maxIterations: 0}", "{nodeDistance: -1 mm}"}) {
        EXPECT_THROW(TRestTrackLinearizationProcess("linear", YAML::Load(yaml)), std::runtime_error) << yaml;
    }
}

// ============================================================================
// Analysis processes
// ============================================================================

TEST(TrackAnalysisProcess, MainTrackObservables) {
    AnalysisTree analysis;
    TRestTrackAnalysisProcess process("trackAna", YAML::Load("{observables: [all]}"));
    process.SetRunInfo(&analysis.run);
    process.Initialize();

    TRestTrackEvent input, output;
    AddLine(input, 1, 3, {0, 5, 0}, {0, 0, 1}, Constant);
    AddLine(input, 2, 11, {0, 0, 0}, {1, 0, 0}, [](int) { return 2.; });
    ASSERT_TRUE(process.ProcessEvent(input, output));
    EXPECT_EQ(output.GetNumberOfTracks(), 2);  // copied unchanged

    EXPECT_EQ(analysis.Get<int>("trackAna_NTracks"), 2);
    EXPECT_NEAR(analysis.Get<double>("trackAna_TotalEnergy"), 25, 1e-5);
    EXPECT_NEAR(analysis.Get<double>("trackAna_MaxTrackEnergy"), 22, 1e-5);
    EXPECT_EQ(analysis.Get<int>("trackAna_MaxTrackNHits"), 11);
    EXPECT_NEAR(analysis.Get<double>("trackAna_MaxTrackLength"), 10, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("trackAna_MaxTrackVolume"), 100, 1e-3);
    EXPECT_NEAR(analysis.Get<double>("trackAna_MaxTrackMeanX"), 5, 1e-5);
    EXPECT_NEAR(analysis.Get<double>("trackAna_MaxTrackSigmaY"), 0, 1e-5);
    EXPECT_NEAR(analysis.Get<double>("trackAna_MaxTrackSigmaX"), std::sqrt(10.), 1e-4);
    EXPECT_NEAR(analysis.Get<double>("trackAna_MaxTrackEnergyRatio"), 3. / 25, 1e-6);
    // The other tracks
    const auto energies = analysis.Get<std::vector<double>>("trackAna_TracksEnergy");
    ASSERT_EQ(energies.size(), 1u);
    EXPECT_NEAR(energies[0], 3, 1e-5);
    EXPECT_EQ(analysis.Get<std::vector<int>>("trackAna_TracksNHits"), std::vector<int>{3});

    // Cut on the number of tracks
    TRestTrackAnalysisProcess cut("trackAnaCut", YAML::Load("{cutsEnabled: true, nTracksCut: [1, 1]}"));
    cut.Initialize();
    TRestTrackEvent cutOutput;
    EXPECT_FALSE(cut.ProcessEvent(input, cutOutput));
}

TEST(TrackAnalysisProcess, ProjectionObservables) {
    AnalysisTree analysis;
    TRestTrackAnalysisProcess process("trackAna", YAML::Load("{projections: [XZ, YZ], observables: [all]}"));
    process.SetRunInfo(&analysis.run);
    process.Initialize();

    TRestTrackEvent input, output;
    AddLine(input, 1, 5, {0, 0, 10}, {1, 0, 0}, [](int) { return 2.; }, HitType::XZ);  // E = 10
    AddLine(input, 2, 1, {20, 0, 10}, {1, 0, 0}, Constant, HitType::XZ);               // E = 1
    AddLine(input, 3, 3, {0, 0, 10}, {0, 1, 0}, [](int) { return 3.; }, HitType::YZ);  // E = 9
    ASSERT_TRUE(process.ProcessEvent(input, output));

    EXPECT_EQ(analysis.Get<int>("trackAna_NTracks"), 3);
    EXPECT_EQ(analysis.Get<int>("trackAna_NTracks_XZ"), 2);
    EXPECT_EQ(analysis.Get<int>("trackAna_NTracks_YZ"), 1);
    EXPECT_NEAR(analysis.Get<double>("trackAna_MaxTrack_XZ_Energy"), 10, 1e-5);
    EXPECT_EQ(analysis.Get<int>("trackAna_MaxTrack_XZ_NHits"), 5);
    EXPECT_NEAR(analysis.Get<double>("trackAna_MaxTrack_XZ_Length"), 4, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("trackAna_MaxTrack_XZ_MeanX"), 2, 1e-5);
    EXPECT_NEAR(analysis.Get<double>("trackAna_MaxTrack_XZ_EnergyRatio"), 1. / 11, 1e-6);
    EXPECT_NEAR(analysis.Get<double>("trackAna_MaxTrack_YZ_Energy"), 9, 1e-5);
    EXPECT_NEAR(analysis.Get<double>("trackAna_MaxTrack_YZ_MeanY"), 1, 1e-5);
    // The main tracks of both projections together
    EXPECT_NEAR(analysis.Get<double>("trackAna_MaxTrackEnergy"), 19, 1e-5);
    EXPECT_EQ(analysis.Get<int>("trackAna_MaxTrackNHits"), 8);
    EXPECT_NEAR(analysis.Get<double>("trackAna_MaxTrackMeanZ"), 10, 1e-5);
    EXPECT_NEAR(analysis.Get<double>("trackAna_MaxTrackEnergyRatio"), 1. / 20, 1e-6);
    EXPECT_NEAR(analysis.Get<double>("trackAna_EnergyBalance_XZ_YZ"), 1. / 19, 1e-6);
    EXPECT_NEAR(analysis.Get<double>("trackAna_SigmaBalance_XZ_YZ"),
                (std::sqrt(2.) - std::sqrt(2. / 3)) / (std::sqrt(2.) + std::sqrt(2. / 3)), 1e-5);
    // Mean, sigma and gaussian sigma only along the coordinates of the projection
    EXPECT_THROW(analysis.Get<double>("trackAna_MaxTrack_XZ_MeanY"), std::runtime_error);

    // No track of type YZ: its position and spread are NaN (not a track at 0), and the sigma balance too
    TRestTrackEvent onlyXZ, onlyXZOutput;
    AddLine(onlyXZ, 1, 5, {0, 0, 10}, {1, 0, 0}, Constant, HitType::XZ);
    ASSERT_TRUE(process.ProcessEvent(onlyXZ, onlyXZOutput));
    EXPECT_EQ(analysis.Get<int>("trackAna_NTracks_YZ"), 0);
    EXPECT_EQ(analysis.Get<double>("trackAna_MaxTrack_YZ_Energy"), 0);
    for (const std::string name : {"MeanY", "MeanZ", "SigmaY", "SigmaZ", "GaussSigmaY"}) {
        EXPECT_TRUE(std::isnan(analysis.Get<double>("trackAna_MaxTrack_YZ_" + name))) << name;
    }
    EXPECT_NEAR(analysis.Get<double>("trackAna_MaxTrack_XZ_MeanX"), 2, 1e-5);
    EXPECT_TRUE(std::isnan(analysis.Get<double>("trackAna_SigmaBalance_XZ_YZ")));
    EXPECT_EQ(analysis.Get<double>("trackAna_MaxTrack_YZ_EnergyRatio"), 0);
    // The main track (the XZ one alone): Y, defined only by YZ, is NaN; all the energy on the XZ side
    EXPECT_NEAR(analysis.Get<double>("trackAna_MaxTrackEnergy"), 5, 1e-5);
    EXPECT_NEAR(analysis.Get<double>("trackAna_MaxTrackMeanX"), 2, 1e-5);
    EXPECT_NEAR(analysis.Get<double>("trackAna_MaxTrackMeanZ"), 10, 1e-5);
    EXPECT_TRUE(std::isnan(analysis.Get<double>("trackAna_MaxTrackMeanY")));
    EXPECT_TRUE(std::isnan(analysis.Get<double>("trackAna_MaxTrackSigmaY")));
    EXPECT_NEAR(analysis.Get<double>("trackAna_EnergyBalance_XZ_YZ"), 1, 1e-9);
}

TEST(TrackBlobAnalysisProcess, BlobsAtTheEnds) {
    AnalysisTree analysis;
    TRestTrackBlobAnalysisProcess process(
        "blob", YAML::Load("{hitsToCheckFraction: 0.2, radii: [1.5 mm], observables: [all]}"));
    process.SetRunInfo(&analysis.run);
    process.Initialize();

    // Nodes along z = 1 ... 10; blobs at z = 1 (E = 10) and z = 10 (E = 5)
    TRestTrackEvent input, output;
    AddLine(input, 1, 10, {0, 0, 1}, {0, 0, 1}, [](int i) { return i == 0 ? 10. : i == 9 ? 5. : 1.; });
    ASSERT_TRUE(process.ProcessEvent(input, output));

    EXPECT_NEAR(analysis.Get<double>("blob_Z1"), 1, 1e-6);
    EXPECT_NEAR(analysis.Get<double>("blob_Z2"), 10, 1e-6);
    EXPECT_NEAR(analysis.Get<double>("blob_X1"), 0, 1e-6);
    EXPECT_NEAR(analysis.Get<double>("blob_Distance"), 9, 1e-5);
    const auto q1 = analysis.Get<std::vector<double>>("blob_Q1");
    const auto q2 = analysis.Get<std::vector<double>>("blob_Q2");
    ASSERT_EQ(q1.size(), 1u);
    ASSERT_EQ(q2.size(), 1u);
    EXPECT_NEAR(q1[0], 11, 1e-5);
    EXPECT_NEAR(q2[0], 6, 1e-5);
    EXPECT_NEAR(analysis.Get<std::vector<double>>("blob_QBalance")[0], 5. / 17, 1e-6);
    EXPECT_NEAR(analysis.Get<std::vector<double>>("blob_QRatio")[0], 11. / 6, 1e-6);

    // Without tracks: NaN positions
    TRestTrackEvent empty, emptyOutput;
    ASSERT_TRUE(process.ProcessEvent(empty, emptyOutput));
    EXPECT_TRUE(std::isnan(analysis.Get<double>("blob_Distance")));

    TRestTrackBlobAnalysisProcess bad("blob", YAML::Load("{hitsToCheckFraction: 0.7}"));
    EXPECT_THROW(bad.Initialize(), std::runtime_error);
}

TEST(TrackBlobAnalysisProcess, Projections) {
    AnalysisTree analysis;
    TRestTrackBlobAnalysisProcess process(
        "blob", YAML::Load("{projections: [XZ, YZ], hitsToCheckFraction: 0.2, radii: [1.5 mm], "
                           "observables: [all]}"));
    process.SetRunInfo(&analysis.run);
    process.Initialize();

    TRestTrackEvent input, output;
    // XZ: 10 nodes X = 0 ... 9 at Z = 10 (E = 18), the ends checked are the 2 first and the 2 last nodes:
    // blob 1 at X = 0 (E = 2), blob 2 at X = 9 (E = 8); same |Z|, the order of the path is kept
    AddLine(
        input, 1, 10, {0, 0, 10}, {1, 0, 0}, [](int i) { return i == 0   ? 2.
                                                                : i == 9 ? 8.
                                                                         : 1.; },
        HitType::XZ);
    AddLine(input, 2, 2, {50, 0, 0}, {1, 0, 0}, Constant, HitType::XZ);  // E = 2, not the main XZ track
    // YZ: 5 nodes from (Y, Z) = (0, 20) to (8, 12), steps of 2 sqrt(2) mm (one end checked each side): blob
    // 1 is the end closer to Z = 0, the last node (E = 6), blob 2 the first one (E = 3)
    AddLine(
        input, 3, 5, {0, 0, 20}, {0, 2, -2}, [](int i) { return i == 0   ? 3.
                                                                : i == 4 ? 6.
                                                                         : 1.; },
        HitType::YZ);
    // The most energetic track, of another type: in no projection
    AddLine(input, 4, 3, {100, 100, 100}, {1, 0, 0}, [](int) { return 50.; });
    ASSERT_TRUE(process.ProcessEvent(input, output));
    EXPECT_EQ(output.GetNumberOfTracks(), 4);  // copied unchanged

    EXPECT_NEAR(analysis.Get<double>("blob_X1_XZ"), 0, 1e-6);
    EXPECT_NEAR(analysis.Get<double>("blob_X2_XZ"), 9, 1e-6);
    EXPECT_NEAR(analysis.Get<double>("blob_Z1_XZ"), 10, 1e-6);
    EXPECT_NEAR(analysis.Get<double>("blob_Z2_XZ"), 10, 1e-6);
    EXPECT_TRUE(std::isnan(analysis.Get<double>("blob_Y1_XZ")));
    EXPECT_TRUE(std::isnan(analysis.Get<double>("blob_Y2_XZ")));
    EXPECT_NEAR(analysis.Get<double>("blob_Distance_XZ"), 9, 1e-5);
    // Nodes within 1.5 mm: X = 0, 1 (E = 3) and X = 8, 9 (E = 9)
    EXPECT_NEAR(analysis.Get<std::vector<double>>("blob_Q1_XZ")[0], 3, 1e-5);
    EXPECT_NEAR(analysis.Get<std::vector<double>>("blob_Q2_XZ")[0], 9, 1e-5);
    EXPECT_NEAR(analysis.Get<std::vector<double>>("blob_QHigh_XZ")[0], 9, 1e-5);
    EXPECT_NEAR(analysis.Get<std::vector<double>>("blob_QLow_XZ")[0], 3, 1e-5);
    EXPECT_NEAR(analysis.Get<std::vector<double>>("blob_QBalance_XZ")[0], 0.5, 1e-6);
    EXPECT_NEAR(analysis.Get<std::vector<double>>("blob_QRatio_XZ")[0], 3, 1e-5);

    EXPECT_TRUE(std::isnan(analysis.Get<double>("blob_X1_YZ")));
    EXPECT_NEAR(analysis.Get<double>("blob_Y1_YZ"), 8, 1e-5);
    EXPECT_NEAR(analysis.Get<double>("blob_Z1_YZ"), 12, 1e-5);
    EXPECT_NEAR(analysis.Get<double>("blob_Y2_YZ"), 0, 1e-5);
    EXPECT_NEAR(analysis.Get<double>("blob_Z2_YZ"), 20, 1e-5);
    EXPECT_NEAR(analysis.Get<double>("blob_Distance_YZ"), 8 * std::sqrt(2.), 1e-5);
    // Only the node of each blob within 1.5 mm
    EXPECT_NEAR(analysis.Get<std::vector<double>>("blob_Q1_YZ")[0], 6, 1e-5);
    EXPECT_NEAR(analysis.Get<std::vector<double>>("blob_Q2_YZ")[0], 3, 1e-5);
    EXPECT_NEAR(analysis.Get<std::vector<double>>("blob_QBalance_YZ")[0], 1. / 3, 1e-6);
    EXPECT_NEAR(analysis.Get<std::vector<double>>("blob_QRatio_YZ")[0], 2, 1e-5);

    // With projections there are no observables without suffix
    EXPECT_THROW(analysis.Get<double>("blob_Distance"), std::runtime_error);

    // No YZ track: its positions and distance are NaN, its Q entries 0
    TRestTrackEvent onlyXZ, onlyXZOutput;
    AddLine(
        onlyXZ, 1, 10, {0, 0, 10}, {1, 0, 0}, [](int i) { return i == 0   ? 2.
                                                                 : i == 9 ? 8.
                                                                          : 1.; },
        HitType::XZ);
    ASSERT_TRUE(process.ProcessEvent(onlyXZ, onlyXZOutput));
    EXPECT_NEAR(analysis.Get<double>("blob_Distance_XZ"), 9, 1e-5);
    EXPECT_TRUE(std::isnan(analysis.Get<double>("blob_Distance_YZ")));
    EXPECT_TRUE(std::isnan(analysis.Get<double>("blob_Y1_YZ")));
    EXPECT_EQ(analysis.Get<std::vector<double>>("blob_Q1_YZ"), std::vector<double>{0});
    EXPECT_EQ(analysis.Get<std::vector<double>>("blob_QBalance_YZ"), std::vector<double>{0});
}

TEST(TrackLineAnalysisProcess, OriginEndAndDirection) {
    AnalysisTree analysis;
    TRestTrackLineAnalysisProcess process("lineAna", YAML::Load("{observables: [all]}"));
    process.SetRunInfo(&analysis.run);
    process.Initialize();

    // Main track: 11 nodes from (0, 0, 0) to (30, 0, 40), the energy growing towards the end (Bragg peak)
    TRestTrackEvent input, output;
    input.SetID(8);
    AddLine(input, 1, 11, {0, 0, 0}, {3, 0, 4}, [](int i) { return 1. + i; });
    AddLine(input, 2, 2, {100, 100, 100}, {1, 0, 0}, [](int) { return 3.; });
    ASSERT_TRUE(process.ProcessEvent(input, output));

    // The output keeps the main track only
    EXPECT_EQ(output.GetID(), 8);
    ASSERT_EQ(output.GetNumberOfTracks(), 1);
    EXPECT_EQ(output.GetParentID(0), 1);

    EXPECT_NEAR(analysis.Get<double>("lineAna_OriginX"), 0, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_OriginZ"), 0, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_EndX"), 30, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_EndY"), 0, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_EndZ"), 40, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_Length"), 50, 1e-4);
    // origin - end = (-30, 0, -40)
    EXPECT_NEAR(analysis.Get<double>("lineAna_Angle"), std::acos(-0.8), 1e-6);
    EXPECT_NEAR(std::abs(analysis.Get<double>("lineAna_Phi")), M_PI, 1e-6);
    EXPECT_EQ(analysis.Get<int>("lineAna_Downwards"), -1);
    EXPECT_NEAR(analysis.Get<double>("lineAna_Energy"), 66, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_TrackBalance"), 66. / 72, 1e-6);
    EXPECT_NEAR(analysis.Get<double>("lineAna_Residual"), 0, 1e-3);
    EXPECT_GT(analysis.Get<double>("lineAna_Asymmetry"), 0);
    EXPECT_LE(analysis.Get<double>("lineAna_Asymmetry"), 1);

    // No tracks: rejected
    TRestTrackEvent empty, emptyOutput;
    EXPECT_FALSE(process.ProcessEvent(empty, emptyOutput));
    // A track without energy is still the main track (as TRestTrackEvent::GetMaxEnergyTrack), the first one
    // of several (TRACK-2: they were never chosen, the event rejected)
    TRestTrackEvent noEnergy, noEnergyOutput;
    AddLine(noEnergy, 4, 5, {0, 0, 0}, {1, 0, 0}, [](int) { return 0.; });
    AddLine(noEnergy, 5, 5, {0, 10, 0}, {1, 0, 0}, [](int) { return 0.; });
    ASSERT_TRUE(process.ProcessEvent(noEnergy, noEnergyOutput));
    ASSERT_EQ(noEnergyOutput.GetNumberOfTracks(), 1);
    EXPECT_EQ(noEnergyOutput.GetParentID(0), 4);
    EXPECT_EQ(analysis.Get<double>("lineAna_Energy"), 0);
    EXPECT_EQ(analysis.Get<double>("lineAna_TrackBalance"), 0);  // no energy: 0
}

TEST(TrackLineAnalysisProcess, Projections) {
    AnalysisTree analysis;
    TRestTrackLineAnalysisProcess process("lineAna",
                                          YAML::Load("{projections: [XZ, YZ], observables: [all]}"));
    process.SetRunInfo(&analysis.run);
    process.Initialize();

    // The same track seen by X strips (X from 0 to 10) and Y strips (Y from 0 to 20), Z from 0 to 40
    TRestTrackEvent input, output;
    AddLine(input, 1, 11, {0, 0, 0}, {1, 0, 4}, [](int i) { return 1. + i; }, HitType::XZ);
    AddLine(input, 2, 11, {0, 0, 0}, {0, 2, 4}, [](int i) { return 1. + i; }, HitType::YZ);
    ASSERT_TRUE(process.ProcessEvent(input, output));
    EXPECT_EQ(output.GetNumberOfTracks(), 2);

    EXPECT_NEAR(analysis.Get<double>("lineAna_EndX"), 10, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_EndY"), 20, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_EndZ"), 40, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_OriginZ"), 0, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_Length"), std::sqrt(100. + 400. + 1600.), 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_Length_XZ"), std::sqrt(100. + 1600.), 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_Length_YZ"), std::sqrt(400. + 1600.), 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_TrackBalance_XZ"), 1, 1e-9);
    EXPECT_NEAR(analysis.Get<double>("lineAna_Energy"), 132, 1e-4);

    // A horizontal track along X (Z = 10, X from 0 to 40): the Y strips see a short track (Y from 0 to 1)
    // with a false Z extent (from 5 to 15, the length of the signals). Z weighted by the own extents (40 for
    // XZ, 1 for YZ): close to 90 deg, not pushed away by the YZ track as with the plain mean (Z from 7.5 to
    // 12.5, angle 1.69 rad)
    TRestTrackEvent horizontal, horizontalOutput;
    AddLine(horizontal, 1, 11, {0, 0, 10}, {4, 0, 0}, [](int i) { return 1. + i; }, HitType::XZ);
    AddLine(horizontal, 2, 3, {0, 0, 5}, {0, 0.5, 5}, [](int i) { return 1. + i; }, HitType::YZ);
    ASSERT_TRUE(process.ProcessEvent(horizontal, horizontalOutput));
    EXPECT_NEAR(analysis.Get<double>("lineAna_OriginZ"), 405. / 41, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_EndZ"), 415. / 41, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_EndX"), 40, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_Angle"), M_PI / 2, 0.01);

    // A horizontal diagonal track (X and Y from 0 to 40, Bragg peak at 40) whose small Z extents have
    // opposite signs in XZ (10 to 10.5) and YZ (10 to 9.5): each projection keeps its own Bragg direction.
    // Aligned along Z, YZ was reversed: Y from 40 to 0 and Z from 9.75 to 10.25
    TRestTrackEvent diagonal, diagonalOutput;
    AddLine(diagonal, 1, 11, {0, 0, 10}, {4, 0, 0.05}, [](int i) { return 2. + i; }, HitType::XZ);
    AddLine(diagonal, 2, 11, {0, 0, 10}, {0, 4, -0.05}, [](int i) { return 1. + i; }, HitType::YZ);
    ASSERT_TRUE(process.ProcessEvent(diagonal, diagonalOutput));
    EXPECT_NEAR(analysis.Get<double>("lineAna_OriginY"), 0, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_EndY"), 40, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_OriginZ"), 10, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_EndZ"), 10, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_Angle"), M_PI / 2, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_Phi"), -3 * M_PI / 4, 1e-4);

    // "3D": the inclined track paired along Z gives the same ends; the diagonal one, its projections going
    // opposite ways along Z, falls back to "default" (paired, both ends at Z = 10: length 0, angle NaN)
    AnalysisTree analysis3D;
    TRestTrackLineAnalysisProcess process3D(
        "lineAna", YAML::Load("{projections: [XZ, YZ], lineAnaMethod: 3D, observables: [all]}"));
    process3D.SetRunInfo(&analysis3D.run);
    process3D.Initialize();
    TRestTrackEvent output3D, diagonalOutput3D;
    ASSERT_TRUE(process3D.ProcessEvent(input, output3D));
    EXPECT_NEAR(analysis3D.Get<double>("lineAna_EndX"), 10, 1e-4);
    EXPECT_NEAR(analysis3D.Get<double>("lineAna_EndY"), 20, 1e-4);
    EXPECT_NEAR(analysis3D.Get<double>("lineAna_EndZ"), 40, 1e-4);
    EXPECT_NEAR(analysis3D.Get<double>("lineAna_Length"), std::sqrt(100. + 400. + 1600.), 1e-4);
    ASSERT_TRUE(process3D.ProcessEvent(diagonal, diagonalOutput3D));
    EXPECT_NEAR(analysis3D.Get<double>("lineAna_EndX"), 40, 1e-4);
    EXPECT_NEAR(analysis3D.Get<double>("lineAna_EndY"), 40, 1e-4);
    EXPECT_NEAR(analysis3D.Get<double>("lineAna_Length"), std::sqrt(3200.), 1e-4);
    EXPECT_NEAR(analysis3D.Get<double>("lineAna_Angle"), M_PI / 2, 1e-4);
    EXPECT_NEAR(analysis3D.Get<double>("lineAna_Phi"), -3 * M_PI / 4, 1e-4);

    // "3D", every shared coordinate weighted: an XYZ track (0,0,0) to (40,40,100) and an XZ one (10,0,0) to
    // (50,0,100) paired along Z; X only from XYZ (own extent 40 in Y, 0 for XZ), not the plain mean (5, 45)
    AnalysisTree analysisShared;
    TRestTrackLineAnalysisProcess processShared(
        "lineAna", YAML::Load("{projections: [XYZ, XZ], lineAnaMethod: 3D, observables: [all]}"));
    processShared.SetRunInfo(&analysisShared.run);
    processShared.Initialize();
    TRestTrackEvent shared, sharedOutput;
    AddLine(shared, 1, 11, {0, 0, 0}, {4, 4, 10}, [](int i) { return 1. + i; }, HitType::XYZ);
    AddLine(shared, 2, 11, {10, 0, 0}, {4, 0, 10}, [](int i) { return 1. + i; }, HitType::XZ);
    ASSERT_TRUE(processShared.ProcessEvent(shared, sharedOutput));
    EXPECT_NEAR(analysisShared.Get<double>("lineAna_OriginX"), 0, 1e-4);
    EXPECT_NEAR(analysisShared.Get<double>("lineAna_EndX"), 40, 1e-4);
    EXPECT_NEAR(analysisShared.Get<double>("lineAna_EndY"), 40, 1e-4);
    EXPECT_NEAR(analysisShared.Get<double>("lineAna_EndZ"), 100, 1e-4);

    // A projection without tracks: rejected
    TRestTrackEvent onlyX, onlyXOutput;
    AddLine(onlyX, 1, 5, {0, 0, 0}, {1, 0, 1}, Constant, HitType::XZ);
    EXPECT_FALSE(process.ProcessEvent(onlyX, onlyXOutput));

    // A projection whose tracks have no energy: its first track is its main track, the event is kept
    // (TRACK-2: rejected as a projection without tracks)
    TRestTrackEvent zeroX, zeroXOutput;
    AddLine(zeroX, 1, 5, {0, 0, 0}, {1, 0, 1}, [](int) { return 0.; }, HitType::XZ);
    AddLine(zeroX, 2, 5, {10, 0, 0}, {1, 0, 1}, [](int) { return 0.; }, HitType::XZ);
    AddLine(zeroX, 3, 5, {0, 0, 0}, {0, 1, 1}, [](int i) { return 1. + i; }, HitType::YZ);  // E = 15
    ASSERT_TRUE(process.ProcessEvent(zeroX, zeroXOutput));
    ASSERT_EQ(zeroXOutput.GetNumberOfTracks(), 2);
    EXPECT_EQ(zeroXOutput.GetParentID(0), 1);
    EXPECT_EQ(zeroXOutput.GetParentID(1), 3);
    EXPECT_NEAR(analysis.Get<double>("lineAna_Energy"), 15, 1e-4);
    EXPECT_NEAR(analysis.Get<double>("lineAna_TrackBalance"), 1, 1e-9);
    EXPECT_EQ(analysis.Get<double>("lineAna_TrackBalance_XZ"), 0);  // no energy in XZ: 0
    EXPECT_NEAR(analysis.Get<double>("lineAna_TrackBalance_YZ"), 1, 1e-9);
}

// A copied event (copy constructor and assignment) has its own storage: changing the original after the
// copy does not change the copy (its track views do not point to the storage of the original)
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

// Drawing in a canvas in batch mode: one row of pads per option
TEST(TrackEvent, DrawEvent) {
    BatchCanvas batch;
    TRestTrackEvent event;
    event.SetID(7);
    EXPECT_EQ(event.DrawEvent(), nullptr);  // no tracks

    AddLine(event, 1, 5, {0, 0, 0}, {1, 1, 1}, Constant);
    AddLine(event, 2, 5, {10, 0, 0}, {0, 1, 2}, [](int i) { return 1. + i; });

    // Default tracks: the XZ, YZ and XY projections and the 3D view, a marker per hit and a line per track
    TPad* pad = event.DrawEvent();
    ASSERT_NE(pad, nullptr);
    EXPECT_EQ(gPad, batch.canvas);  // the current pad is restored
    ASSERT_EQ(NumberOfPads(pad), 1u);
    EXPECT_EQ(NumberOfPads(pad->GetPad(1)), 4u);
    const auto markers = Drawn<TMarker>(pad);
    ASSERT_EQ(markers.size(), 30u);
    EXPECT_EQ(markers.front()->GetMarkerColor(), 2);  // a colour per track
    EXPECT_EQ(markers.back()->GetMarkerColor(), 3);
    EXPECT_EQ(Drawn<TGraph>(pad).size(), 6u);
    EXPECT_EQ(Drawn<TPolyMarker3D>(pad).size(), 10u);
    EXPECT_EQ(Drawn<TPolyLine3D>(pad).size(), 2u);

    // tracks and hits: the hits of all the tracks as histograms weighted by energy (5 + 15)
    pad = event.DrawEvent("tracks:print:hits(colz)");
    EXPECT_EQ(NumberOfPads(pad), 2u);
    TH1* xz = nullptr;
    for (auto* hist : Drawn<TH1>(pad->GetPad(2))) {
        if (std::string(hist->GetName()) == "XZ") xz = hist;
    }
    ASSERT_NE(xz, nullptr);
    EXPECT_DOUBLE_EQ(xz->Integral(), 20);

    // An unknown option keeps its (empty) row
    pad = event.DrawEvent("unknown");
    EXPECT_EQ(NumberOfPads(pad), 1u);
    EXPECT_TRUE(Drawn<TMarker>(pad).empty());

    // Strips: only the XZ and YZ projections, no 3D view
    event.Initialize();
    AddLine(event, 1, 5, {0, 0, 0}, {1, 0, 1}, Constant, HitType::XZ);
    AddLine(event, 2, 5, {0, 0, 0}, {0, 1, 1}, Constant, HitType::YZ);
    pad = event.DrawEvent();
    EXPECT_EQ(NumberOfPads(pad->GetPad(1)), 2u);
    EXPECT_EQ(Drawn<TMarker>(pad).size(), 10u);
    EXPECT_EQ(Drawn<TGraph>(pad).size(), 2u);
    EXPECT_TRUE(Drawn<TPolyMarker3D>(pad).empty());

    // 1D hits: the energy against the defined coordinate
    event.Initialize();
    AddLine(event, 1, 5, {0, 0, 0}, {1, 0, 0}, Constant, HitType::X);
    pad = event.DrawEvent();
    EXPECT_EQ(NumberOfPads(pad->GetPad(1)), 1u);
    EXPECT_EQ(Drawn<TMarker>(pad).size(), 5u);
    const auto frames = Drawn<TH1>(pad);
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_STREQ(frames[0]->GetYaxis()->GetTitle(), "Energy");
}

TEST(TrackEvent, CopyHasItsOwnStorage) {
    TRestTrackEvent original;
    original.AddTrack(1, 0);
    original.AddHitToTrack({1, 2, 3}, 10, 0, TRestHitsData::XYZ);
    TRestTrackEvent copy(original);
    TRestTrackEvent assigned;
    assigned = original;
    original.Initialize();
    original.AddTrack(5, 0);
    original.AddHitToTrack({100, 200, 300}, 1000, 0, TRestHitsData::XYZ);
    for (const auto* event : {&copy, &assigned}) {
        ASSERT_EQ(event->GetNumberOfTracks(), 1);
        const TRestHits hits = event->GetTrack(0).GetHits();
        ASSERT_EQ(hits.GetNumberOfHits(), 1u);
        EXPECT_DOUBLE_EQ(hits.GetX(0), 1);
        EXPECT_DOUBLE_EQ(hits.GetEnergy(0), 10);
    }
}
