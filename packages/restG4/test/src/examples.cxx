/// The restG4 examples as tests (GoogleTest, BUILD_TESTING): each test copies examples/ into its own work
/// directory, runs the restG4 (restG4Optics, restManager) executables there as a user would (from the
/// directory of the example, with fewer events than the example) and checks the output with the REST classes.
/// The statistical checks use the legacy Validate*.C references with tolerances for the number of events.

#include <TFile.h>
#include <TGraph.h>
#include <TH2D.h>
#include <TROOT.h>
#include <TRestGeant4Event.h>
#include <TRestGeant4Metadata.h>
#include <TRestGeant4Track.h>
#include <TRestRun.h>
#include <gtest/gtest.h>

#include <ROOT/RDataFrame.hxx>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "REST_Geant4_ListIsotopes.C"

namespace fs = std::filesystem;
using ROOT::Math::XYZVector;

namespace {

/// Copy of examples/ for the current test (work/<test name>/examples), created again for each test
fs::path Examples() {
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    const fs::path directory = fs::path(TESTS_WORK_DIR) / test->name() / "examples";
    static std::string copied;
    if (copied != test->name()) {
        fs::remove_all(directory.parent_path());
        fs::create_directories(directory.parent_path());
        fs::copy(EXAMPLES_SOURCE_DIR, directory,
                 fs::copy_options::recursive | fs::copy_options::copy_symlinks);
        copied = test->name();
    }
    return directory;
}

/// Runs a command from the directory of an example; true if it succeeds
bool Run(const std::string& example, const std::string& command) {
    const std::string line = "cd '" + (Examples() / example).string() + "' && " + command;
    std::cout << "Running: " << line << std::endl;
    return std::system(line.c_str()) == 0;
}

/// restG4 with a configuration of an example and options (e.g. "-n 1000 -o output.root")
bool RestG4(const std::string& example, const std::string& config, const std::string& options = "") {
    return Run(example, std::string(RESTG4_EXECUTABLE) + " " + config + " " + options);
}

/// restG4Optics with a configuration of an example and options (e.g. "--set photons=500")
bool RestG4Optics(const std::string& example, const std::string& config, const std::string& options = "") {
    return Run(example, std::string(RESTG4OPTICS_EXECUTABLE) + " " + config + " " + options);
}

/// restManager with a configuration of an example, its input and its output
bool RestManager(const std::string& example, const std::string& config, const std::string& input,
                 const std::string& output = "") {
    return Run(example, std::string(RESTMANAGER_EXECUTABLE) + " --c " + config + " --i '" + input + "'" +
                            (output.empty() ? "" : " --o " + output));
}

std::string Path(const std::string& example, const std::string& file) {
    return (Examples() / example / file).string();
}

/// Writes `output`, a copy of the configuration `config` of an example with `added` after the line
/// `anchor`; false if the configuration has no such line
bool WriteConfigWith(const std::string& example, const std::string& config, const std::string& output,
                     const std::string& anchor, const std::string& added) {
    std::ifstream input(Path(example, config));
    std::stringstream text;
    text << input.rdbuf();
    std::string content = text.str();
    const auto position = content.find(anchor);
    if (position == std::string::npos) return false;
    content.insert(position + anchor.size(), added);
    std::ofstream(Path(example, output)) << content;
    return true;
}

/// A restG4 output: its run, metadata and event
struct Simulation {
    TRestRun run;
    const TRestGeant4Metadata* metadata = nullptr;
    TRestGeant4Event* event = nullptr;

    explicit Simulation(const std::string& fileName) : run(fileName) {
        const auto metadataList = run.GetMetadataOfType<TRestGeant4Metadata>();
        if (!metadataList.empty()) metadata = metadataList.front();
        if (run.HasEvent("TRestGeant4Event")) {
            event = &run.GetEvent<TRestGeant4Event>("TRestGeant4Event");
            event->SetRestRun(&run);
        }
    }

    /// Calls function for each event
    void ForEachEvent(const std::function<void(const TRestGeant4Event&)>& function) {
        ASSERT_NE(event, nullptr) << "no TRestGeant4Event";
        for (long long entry = 0; entry < run.GetEntries(); entry++) {
            ASSERT_TRUE(run.GetEntry(entry));
            function(*event);
        }
    }
};

/// Angle (deg) between two directions
double AngleDeg(const XYZVector& a, const XYZVector& b) {
    const double cosine = a.Dot(b) / std::sqrt(a.Mag2() * b.Mag2());
    return std::acos(std::max(-1.0, std::min(1.0, cosine))) * 180.0 / M_PI;
}

/// Statistics of the primary of each event: angle to a direction (deg) and energy (keV)
struct Primaries {
    double thetaMin = std::numeric_limits<double>::infinity(), thetaMax = 0, thetaMean = 0;
    double energyMin = std::numeric_limits<double>::infinity(), energyMax = 0, energyMean = 0;
    long long entries = 0;
};

Primaries PrimaryStatistics(Simulation& simulation, const XYZVector& direction) {
    Primaries primaries;
    simulation.ForEachEvent([&](const TRestGeant4Event& event) {
        const double theta = AngleDeg(direction, event.GetPrimaryDirection(0));
        const double energy = event.GetPrimaryEnergy(0);
        primaries.thetaMin = std::min(primaries.thetaMin, theta);
        primaries.thetaMax = std::max(primaries.thetaMax, theta);
        primaries.thetaMean += theta;
        primaries.energyMin = std::min(primaries.energyMin, energy);
        primaries.energyMax = std::max(primaries.energyMax, energy);
        primaries.energyMean += energy;
        primaries.entries++;
    });
    if (primaries.entries > 0) {
        primaries.thetaMean /= primaries.entries;
        primaries.energyMean /= primaries.entries;
    }
    return primaries;
}

/// Relative difference
double Relative(double value, double reference) { return std::abs(value - reference) / std::abs(reference); }

}  // namespace

// --- 01.NLDBD: Decay0 events (Xe136 0vbb) in the gas, and the geometry and physics information ---
TEST(restG4Examples, NLDBD) {
    ASSERT_TRUE(RestG4("01.NLDBD", "NLDBD.yaml", "-o NLDBD.root"));
    Simulation simulation(Path("01.NLDBD", "NLDBD.root"));
    EXPECT_EQ(simulation.run.GetRunNumber(), 1);
    EXPECT_EQ(simulation.run.GetRunType(), "restG4");
    EXPECT_EQ(simulation.run.GetRunTag(), "NLDBD");
    EXPECT_EQ(simulation.run.GetEntries(), 100);
    ASSERT_NE(simulation.metadata, nullptr);
    EXPECT_EQ(simulation.metadata->GetNumberOfSensitiveVolumes(), 1u);

    const auto& geometry = simulation.metadata->GetGeant4GeometryInfo();
    EXPECT_EQ(geometry.GetAllLogicalVolumes().size(), 4u);
    EXPECT_EQ(geometry.GetAllPhysicalVolumes().size(), 4u);
    const auto gasVolumes = geometry.GetAllPhysicalVolumesFromLogical("gasVolume");
    ASSERT_EQ(gasVolumes.size(), 1u);
    EXPECT_EQ(gasVolumes[0], "gas");

    // Decay0 gives the electrons; the gammas come from them
    const auto particles = simulation.metadata->GetGeant4PhysicsInfo().GetAllParticles();
    EXPECT_EQ(particles, (std::set<std::string>{"e-", "gamma"}));
    const auto processes = simulation.metadata->GetGeant4PhysicsInfo().GetAllProcesses();
    EXPECT_TRUE(processes.count("Transportation"));
    EXPECT_TRUE(processes.count("compt"));

    // Q value 2458 keV, part of the energy escapes the gas (legacy 2237 keV)
    double sensitiveEnergy = 0;
    simulation.ForEachEvent([&](const TRestGeant4Event& event) {
        sensitiveEnergy += event.GetSensitiveVolumeEnergy() / simulation.run.GetEntries();
    });
    EXPECT_GT(sensitiveEnergy, 1800);
    EXPECT_LT(sensitiveEnergy, 2460);

    // The run goes from the generation of the first event to that of the last one; the event times (unix
    // time with nanoseconds) are taken when the event is stored, after its generation
    const double start = simulation.run.GetStartTime();
    const double end = simulation.run.GetEndTime();
    EXPECT_GT(start, 1.7e9);
    EXPECT_GE(end, start);
    bool nanoseconds = false;
    simulation.ForEachEvent([&](const TRestGeant4Event& event) {
        EXPECT_GE(event.GetTime(), start);
        EXPECT_LT(event.GetTime(), end + 60);
        if (event.GetTime() != std::floor(event.GetTime())) nanoseconds = true;
    });
    EXPECT_TRUE(nanoseconds);
}

// --- 02.TREXDM: full chain decays from the readout surface, and its analysis ---
TEST(restG4Examples, TREXDM) {
    ASSERT_TRUE(RestG4("02.TREXDM", "FullChainFromReadout.yaml", "-n 20 -o TREXDM.root"));
    ASSERT_TRUE(RestManager("02.TREXDM", "g4Analysis.yaml", "TREXDM.root", "TREXDM_g4Analysis.root"));
    Simulation simulation(Path("02.TREXDM", "TREXDM.root"));
    EXPECT_EQ(simulation.run.GetRunTag(), "Rn222_readout_surface_1um");
    EXPECT_GT(simulation.run.GetEntries(), 0);

    // A source particle unknown to Geant4 (mass number before the element) stops restG4 before simulating
    EXPECT_FALSE(RestG4("02.TREXDM", "FullChainFromReadout.yaml", "-n 20 --set isotope=222Rn -o Wrong.root"));
    // Events near the limit of int, aborted by Geant4 at the end of the run, rejected before simulating
    EXPECT_FALSE(RestG4("02.TREXDM", "FullChainFromReadout.yaml", "-n 2147483647 -o Wrong.root"));
    // Option values that are not integers or out of range: an error, not std::terminate (stoi); wrong
    // options and a second configuration file: an exception caught in main, exit code 1
    for (const std::string options : {"-t abc", "-s 0", "-s 99999999999999999999", "--runNumber 1x",
                                      "--bogus", "--set noValue", "Other.yaml"}) {
        EXPECT_FALSE(RestG4("02.TREXDM", "FullChainFromReadout.yaml", "-n 20 " + options + " -o Wrong.root"))
            << options;
    }
}

// --- 03.Fluorescence: copper fluorescences (8.05 keV) of 30 keV gammas ---
TEST(restG4Examples, Fluorescence) {
    constexpr int events = 10000;
    ASSERT_TRUE(RestG4("03.Fluorescence", "gamma.yaml", "-n " + std::to_string(events) + " -o gamma.root"));
    ASSERT_TRUE(RestManager("03.Fluorescence", "g4Analysis.yaml", "gamma.root", "gamma_analysis.root"));
    ROOT::RDataFrame frame("AnalysisTree", Path("03.Fluorescence", "gamma_analysis.root"));
    auto peak = frame.Filter("g4Ana_totalEdep > 1 && g4Ana_totalEdep < 10");
    const double mean = *peak.Mean("g4Ana_totalEdep");
    EXPECT_GT(mean, 7.5);
    EXPECT_LT(mean, 8.5);
    // Legacy: more than 8000 of 30000
    EXPECT_GT(*peak.Count(), 0.24 * events);
}

// --- 04.MuonScan: muons from a point, a wall, a circle and the cosmic generator ---
TEST(restG4Examples, MuonsFromPoint) {
    constexpr int events = 1000;
    ASSERT_TRUE(
        RestG4("04.MuonScan", "MuonsFromPoint.yaml", "-n " + std::to_string(events) + " -o point.root"));
    Simulation simulation(Path("04.MuonScan", "point.root"));
    EXPECT_EQ(simulation.run.GetRunNumber(), 111);
    EXPECT_EQ(simulation.run.GetRunType(), "restG4");
    EXPECT_EQ(simulation.run.GetRunTag(), "MuonsFromPoint");
    EXPECT_EQ(simulation.run.GetEntries(), events);
    ASSERT_NE(simulation.metadata, nullptr);
    EXPECT_EQ(simulation.metadata->GetNumberOfActiveVolumes(), 2u);
    // The Geant4 version, e.g. "11.3.2" (it was stored as "4.11.3.2")
    EXPECT_GE(simulation.metadata->GetGeant4VersionMajor(), 10u) << simulation.metadata->GetGeant4Version();
    double totalEnergy = 0, sensitiveEnergy = 0;
    simulation.ForEachEvent([&](const TRestGeant4Event& event) {
        totalEnergy += event.GetTotalDepositedEnergy() / simulation.run.GetEntries();
        sensitiveEnergy += event.GetSensitiveVolumeEnergy() / simulation.run.GetEntries();
    });
    // Gas Argon1%Isobutane1bar of materials.xml (legacy: Ar_ISO of rest.xml, 18.281 and 8.71483)
    EXPECT_LT(Relative(totalEnergy, 30.8638), 0.2) << totalEnergy;
    EXPECT_LT(Relative(sensitiveEnergy, 14.6071), 0.2) << sensitiveEnergy;
}

TEST(restG4Examples, MuonsFromPointInMagneticField) {
    // MuonsFromPoint with a field of 100 T along X, with two threads (the field is set in every thread):
    // the 100 GeV mu- (radius 3.3 m) bends towards -Y, about 6 mm at the lower detector and 100 mm at the
    // upper one; without field the hits stay within a few mm of the Z axis
    const std::string example = "04.MuonScan";
    std::ifstream input(Path(example, "MuonsFromPoint.yaml"));
    std::stringstream text;
    text << input.rdbuf();
    std::string config = text.str();
    const std::string anchor = "    saveAllEvents: false\n";
    const auto position = config.find(anchor);
    ASSERT_NE(position, std::string::npos);
    config.insert(position + anchor.size(), "    magneticField: [100, 0, 0]\n");
    std::ofstream(Path(example, "MuonsInField.yaml")) << config;

    constexpr int events = 20;
    ASSERT_TRUE(RestG4(example, "MuonsInField.yaml", "-n " + std::to_string(events) + " -o field.root -t 2"));
    Simulation simulation(Path(example, "field.root"));
    ASSERT_NE(simulation.metadata, nullptr);
    EXPECT_DOUBLE_EQ(simulation.metadata->GetMagneticField().X(), 100);
    EXPECT_EQ(simulation.run.GetEntries(), events);
    double meanY = 0;
    simulation.ForEachEvent([&](const TRestGeant4Event& event) {
        meanY += event.GetEventHits().GetMeanPositionY() / simulation.run.GetEntries();
    });
    EXPECT_LT(meanY, -20) << meanY;
}

// MuonsFromPoint with the upper detector a kill volume, or with a storage chance of 0.5. Killed: every muon
// stops where it enters it, with a hit of the kill process and no energy there. Chance: its hits are stored
// in about half of the events. The lower (sensitive) detector, crossed first, has energy in every event
TEST(restG4Examples, KillVolumesAndChance) {
    const std::string example = "04.MuonScan";
    ASSERT_TRUE(WriteConfigWith(example, "MuonsFromPoint.yaml", "Kill.yaml", "    saveAllEvents: false\n",
                                "    killVolumes: [\"det_up_01\"]\n"));
    ASSERT_TRUE(WriteConfigWith(example, "MuonsFromPoint.yaml", "Chance.yaml",
                                "      - name: \"det_up_01\"\n", "        chance: 0.5\n"));
    constexpr int events = 200;
    for (const std::string config : {"Kill", "Chance"}) {
        ASSERT_TRUE(RestG4(example, config + ".yaml",
                           "-n " + std::to_string(events) + " -o " + config + ".root -t 2"));
    }

    Simulation kill(Path(example, "Kill.root"));
    ASSERT_NE(kill.metadata, nullptr);
    EXPECT_TRUE(kill.metadata->IsKillVolume("det_up_01"));
    EXPECT_EQ(kill.run.GetEntries(), events);
    const int killID = kill.metadata->GetGeant4GeometryInfo().GetIDFromVolume("det_up_01");
    ASSERT_GE(killID, 0);
    int killedMuons = 0;
    kill.ForEachEvent([&](const TRestGeant4Event& event) {
        EXPECT_GT(event.GetSensitiveVolumeEnergy(), 0);
        EXPECT_DOUBLE_EQ(event.GetEnergyInVolume(killID), 0);
        for (const auto& track : event.GetTracks()) {
            if (track.GetParentID() != 0 || track.GetNumberOfHits() == 0) continue;
            const size_t last = track.GetNumberOfHits() - 1;
            if (track.GetHitVolumeID(last) == killID &&
                track.GetLastProcessName() == "REST-for-physics-kill") {
                killedMuons++;
            }
        }
    });
    EXPECT_EQ(killedMuons, events);

    Simulation chance(Path(example, "Chance.root"));
    ASSERT_NE(chance.metadata, nullptr);
    EXPECT_DOUBLE_EQ(chance.metadata->GetStorageChance("det_up_01"), 0.5);
    EXPECT_EQ(chance.run.GetEntries(), events);
    const int chanceID = chance.metadata->GetGeant4GeometryInfo().GetIDFromVolume("det_up_01");
    ASSERT_GE(chanceID, 0);
    double stored = 0;
    chance.ForEachEvent([&](const TRestGeant4Event& event) {
        EXPECT_GT(event.GetSensitiveVolumeEnergy(), 0);
        if (event.GetEnergyInVolume(chanceID) > 0) stored += 1.0 / events;
    });
    EXPECT_NEAR(stored, 0.5, 0.15);
}

TEST(restG4Examples, CosmicMuonsFromWall) {
    ASSERT_TRUE(RestG4("04.MuonScan", "CosmicMuonsFromWall.yaml", "-o wall.root"));
    Simulation simulation(Path("04.MuonScan", "wall.root"));
    EXPECT_EQ(simulation.run.GetRunTag(), "MuonsFromWall");
    // 2500 muons, about 1000 through both detectors
    EXPECT_GE(simulation.run.GetEntries(), 900);
    EXPECT_LE(simulation.run.GetEntries(), 1050);
    double radius2 = 0;
    simulation.ForEachEvent([&](const TRestGeant4Event& event) {
        const auto origin = event.GetPrimaryPosition();
        radius2 += (origin.X() * origin.X() + origin.Y() * origin.Y()) / simulation.run.GetEntries();
    });
    EXPECT_GT(radius2, 10000);
    EXPECT_LT(radius2, 20000);
}

TEST(restG4Examples, CosmicMuonsFromCircle) {
    ASSERT_TRUE(RestG4("04.MuonScan", "CosmicMuonsFromCircle.yaml", "-o circle.root"));
    Simulation simulation(Path("04.MuonScan", "circle.root"));
    EXPECT_EQ(simulation.run.GetRunTag(), "MuonsFromCircle");
    EXPECT_GE(simulation.run.GetEntries(), 1300);
    EXPECT_LE(simulation.run.GetEntries(), 1450);
    double radiusMean = 0, radiusMax = 0;
    simulation.ForEachEvent([&](const TRestGeant4Event& event) {
        const auto origin = event.GetPrimaryPosition();
        const double radius = std::hypot(origin.X(), origin.Z());
        radiusMean += radius / simulation.run.GetEntries();
        radiusMax = std::max(radiusMax, radius);
    });
    // Circle of 400 mm, the muons through the detectors (legacy mean 292 mm)
    EXPECT_LE(radiusMax, 400 + 1e-3);
    EXPECT_GT(radiusMean, 250);
    EXPECT_LT(radiusMean, 330);
}

TEST(restG4Examples, CosmicMuons) {
    ASSERT_TRUE(RestG4("04.MuonScan", "CosmicMuons.yaml", "-e 1000 -o cosmic.root"));
    Simulation simulation(Path("04.MuonScan", "cosmic.root"));
    EXPECT_EQ(simulation.run.GetRunTag(), "CosmicMuons");
    EXPECT_GE(simulation.run.GetEntries(), 1000);
    double totalEnergy = 0, sensitiveEnergy = 0;
    simulation.ForEachEvent([&](const TRestGeant4Event& event) {
        totalEnergy += event.GetTotalDepositedEnergy() / simulation.run.GetEntries();
        sensitiveEnergy += event.GetSensitiveVolumeEnergy() / simulation.run.GetEntries();
    });
    // Gas Argon1%Isobutane1bar of materials.xml (legacy: Ar_ISO of rest.xml, 15.244 and 14.8731)
    EXPECT_LT(Relative(totalEnergy, 23.9010), 0.2) << totalEnergy;
    EXPECT_LT(Relative(sensitiveEnergy, 23.4667), 0.2) << sensitiveEnergy;

    // With threads the output depends only on the seed: the primaries seeded per event, Geant4 seeding each
    // event and the events written in event ID order, the same with 2 and 3 threads
    for (const std::string threads : {"2", "3"}) {
        ASSERT_TRUE(RestG4("04.MuonScan", "CosmicMuons.yaml",
                           "-n 300 --seed 17 -t " + threads + " -o threads" + threads + ".root"));
    }
    Simulation two(Path("04.MuonScan", "threads2.root")), three(Path("04.MuonScan", "threads3.root"));
    ASSERT_GT(two.run.GetEntries(), 0);
    ASSERT_EQ(two.run.GetEntries(), three.run.GetEntries());
    int previousID = -1;
    for (long long entry = 0; entry < two.run.GetEntries(); entry++) {
        ASSERT_TRUE(two.run.GetEntry(entry));
        ASSERT_TRUE(three.run.GetEntry(entry));
        EXPECT_EQ(two.event->GetID(), three.event->GetID());
        EXPECT_GT(two.event->GetID(), previousID);
        previousID = two.event->GetID();
        EXPECT_DOUBLE_EQ(two.event->GetPrimaryEnergy(0), three.event->GetPrimaryEnergy(0));
        EXPECT_DOUBLE_EQ(two.event->GetTotalDepositedEnergy(), three.event->GetTotalDepositedEnergy());
        EXPECT_EQ(two.event->GetNumberOfTracks(), three.event->GetNumberOfTracks());
    }

    // -e with threads: the run stops when the events finished reach the requested entries, and every event
    // simulated is written (the events running then add entries) in event ID order and counted
    ASSERT_TRUE(RestG4("04.MuonScan", "CosmicMuons.yaml", "-e 50 --seed 17 -t 3 -o entries3.root"));
    Simulation entries(Path("04.MuonScan", "entries3.root"));
    ASSERT_NE(entries.metadata, nullptr);
    ASSERT_GE(entries.run.GetEntries(), 50);
    int lastID = -1;
    for (long long entry = 0; entry < entries.run.GetEntries(); entry++) {
        ASSERT_TRUE(entries.run.GetEntry(entry));
        EXPECT_GE(entries.event->GetID(), lastID);
        lastID = entries.event->GetID();
    }
    EXPECT_GE(entries.metadata->GetNumberOfEvents(), lastID + 1);
}

// --- 05.PandaXIII: Decay0 events in the gas of the PandaX-III geometry ---
TEST(restG4Examples, PandaXIII) {
    ASSERT_TRUE(RestG4("05.PandaXIII", "Xe136bb0n.yaml", "-n 100 -o Xe136bb0n.root"));
    Simulation simulation(Path("05.PandaXIII", "Xe136bb0n.root"));
    EXPECT_EQ(simulation.run.GetRunNumber(), 1);
    EXPECT_EQ(simulation.run.GetRunType(), "restG4");
    EXPECT_EQ(simulation.run.GetRunTag(), "Xe136bb0n");
    EXPECT_EQ(simulation.run.GetEntries(), 100);
    ASSERT_NE(simulation.metadata, nullptr);
    EXPECT_EQ(simulation.metadata->GetNumberOfActiveVolumes(), 1u);
}

// --- 06.IonRecoils: F20 recoils in the gas ---
TEST(restG4Examples, IonRecoils) {
    ASSERT_TRUE(RestG4("06.IonRecoils", "recoils.yaml", "-o recoils.root"));
    Simulation simulation(Path("06.IonRecoils", "recoils.root"));
    EXPECT_EQ(simulation.run.GetRunTag(), "F20");
    EXPECT_EQ(simulation.run.GetEntries(), 2);
    EXPECT_GT(simulation.run.GetEndTime(), simulation.run.GetStartTime());
    simulation.ForEachEvent([&](const TRestGeant4Event& event) {
        EXPECT_EQ(event.GetPrimaryParticleName(0), "F20");
        // The recoil (up to 10 keV) and the beta decay of the F20 primary (11 s), in the same event as in
        // legacy (only the secondary nuclei go to a sub-event): the energy range stored, (0, 30) keV
        EXPECT_GT(event.GetSensitiveVolumeEnergy(), 0);
        EXPECT_LE(event.GetSensitiveVolumeEnergy(), 30 + 1e-6);
        // maxStep (5 um) of the gas applies to the recoil (an ion of the process manager of GenericIon): its
        // steps in the gas (a hit per step, at its end) at most 5 um long
        for (const auto& track : event.GetTracks()) {
            if (track.GetParentID() != 0) continue;
            for (size_t hit = 1; hit < track.GetNumberOfHits(); hit++) {
                const double step = (track.GetHitPosition(hit) - track.GetHitPosition(hit - 1)).R();
                EXPECT_LE(step, 0.005 + 1e-9) << "event " << event.GetID() << " hit " << hit;
            }
        }
    });
}

// --- 07.FullChainDecay: the isotopes decaying in the full chain of U238 (16) and in a single decay ---
namespace {
std::set<std::string> DecayingIsotopes(Simulation& simulation) {
    std::set<std::string> isotopes;
    simulation.ForEachEvent([&](const TRestGeant4Event& event) {
        isotopes.insert(event.IsSubEvent() ? event.GetSubEventParticleName()
                                           : event.GetPrimaryParticleName(0));
    });
    return isotopes;
}
}  // namespace

TEST(restG4Examples, FullChainDecay) {
    ASSERT_TRUE(RestG4("07.FullChainDecay", "fullChain.yaml", "-o fullChain.root"));
    Simulation fullChain(Path("07.FullChainDecay", "fullChain.root"));
    // The main U238 chain, and some isotopes of its rare branches (they appear or not with the random
    // numbers, which differ between platforms in Geant4). Th234 decays to the metastable Pa234 (Geant4
    // name with its level, Pa234[73.920]): its ground state, by isomeric transition (0.16%), is a rare branch
    const auto chain = DecayingIsotopes(fullChain);
    std::string found;
    for (const auto& isotope : chain) found += " " + isotope;
    for (const std::string isotope : {"U238", "Th234", "U234", "Th230", "Ra226", "Rn222", "Po218", "Pb214",
                                      "Bi214", "Po214", "Pb210", "Bi210", "Po210"}) {
        EXPECT_TRUE(chain.count(isotope)) << isotope << " not in:" << found;
    }
    EXPECT_TRUE(std::any_of(
        chain.begin(), chain.end(),
        [](const std::string& isotope) { return isotope.size() > 5 && isotope.rfind("Pa234", 0) == 0; }))
        << "Metastable Pa234 not in:" << found;
    // The 13 isotopes and the metastable Pa234 above; the rare branches (Pa234 ground state 0.16 %, At218 and
    // Tl210 about 0.02 % of the 1000 decays) add 0 to a few, depending on the random numbers
    EXPECT_GE(chain.size(), 14u) << found;
    EXPECT_LE(chain.size(), 18u) << found;

    // REST_Geant4_ListIsotopes: the particles but e-, e+ and gamma, as counted here from the tracks, by
    // decreasing count and equal counts by name (the isotopes of the main chain, once per chain)
    std::map<std::string, long long> counts;
    fullChain.ForEachEvent([&](const TRestGeant4Event& event) {
        for (const auto& track : event.GetTracks()) {
            const std::string particle = track.GetParticleName();
            if (particle != "gamma" && particle != "e-" && particle != "e+") counts[particle]++;
        }
    });
    gROOT->SetBatch(true);
    const std::string list = Path("07.FullChainDecay", "isotopes.txt");
    ASSERT_EQ(REST_Geant4_ListIsotopes(Path("07.FullChainDecay", "fullChain.root"), list), 0);
    std::ifstream listed(list);
    std::vector<std::pair<std::string, long long>> lines;
    std::string particle;
    long long count = 0;
    while (listed >> particle >> count) lines.emplace_back(particle, count);
    ASSERT_EQ(lines.size(), counts.size());
    bool ties = false;
    for (size_t i = 0; i < lines.size(); i++) {
        const auto counted = counts.find(lines[i].first);
        ASSERT_NE(counted, counts.end()) << lines[i].first;
        EXPECT_EQ(lines[i].second, counted->second) << lines[i].first;
        if (i == 0) continue;
        EXPECT_GE(lines[i - 1].second, lines[i].second) << lines[i].first;
        if (lines[i - 1].second == lines[i].second) {
            ties = true;
            EXPECT_LT(lines[i - 1].first, lines[i].first);
        }
    }
    EXPECT_TRUE(ties);

    ASSERT_TRUE(RestG4("07.FullChainDecay", "singleDecay.yaml", "-n 1000 -o singleDecay.root"));
    Simulation singleDecay(Path("07.FullChainDecay", "singleDecay.root"));
    EXPECT_EQ(DecayingIsotopes(singleDecay), (std::set<std::string>{"U238"}));

    // Another isotope with --set (parameter isotope)
    ASSERT_TRUE(RestG4("07.FullChainDecay", "singleDecay.yaml", "-n 1000 --set isotope=Be7 -o Be7.root"));
    Simulation be7(Path("07.FullChainDecay", "Be7.root"));
    EXPECT_EQ(be7.run.GetRunTag(), "Be7");
    EXPECT_EQ(DecayingIsotopes(be7), (std::set<std::string>{"Be7"}));
}

// resetGlobalTime (default true): the products of the decay of U238 (mean life 6.4e9 years, a global time
// beyond the precision of 1 us) start at time 0 with the time of the decay as their offset; without it,
// their global time is the one of the decay and there is no offset
TEST(restG4Examples, ResetGlobalTime) {
    const std::string example = "07.FullChainDecay";
    ASSERT_TRUE(WriteConfigWith(example, "singleDecay.yaml", "noReset.yaml", "    fullChain: false\n",
                                "    resetGlobalTime: false\n"));
    ASSERT_TRUE(RestG4(example, "singleDecay.yaml", "-n 100 -o reset.root"));
    ASSERT_TRUE(RestG4(example, "noReset.yaml", "-n 100 -o noReset.root"));
    for (const bool reset : {true, false}) {
        Simulation simulation(Path(example, reset ? "reset.root" : "noReset.root"));
        ASSERT_NE(simulation.metadata, nullptr);
        EXPECT_EQ(simulation.metadata->isGlobalTimeReset(), reset);
        ASSERT_GT(simulation.run.GetEntries(), 0);
        double maxTime = 0, maxOffset = 0;  // us
        simulation.ForEachEvent([&](const TRestGeant4Event& event) {
            for (const auto& track : event.GetTracks()) {
                maxTime = std::max(maxTime, track.GetGlobalTime());
                maxOffset = std::max(maxOffset, track.GetTimeOffset());
            }
        });
        if (reset) {
            EXPECT_LT(maxTime, 1e6) << maxTime;
            EXPECT_GT(maxOffset, 1e12) << maxOffset;
        } else {
            EXPECT_GT(maxTime, 1e12) << maxTime;
            EXPECT_DOUBLE_EQ(maxOffset, 0);
        }
    }
}

// --- 08.Alphas: alphas from a foil (energy and thickness as parameters), analysis and plots ---
TEST(restG4Examples, Alphas) {
    constexpr int events = 2000;
    const std::string n = "-n " + std::to_string(events);
    fs::create_directories(Examples() / "08.Alphas" / "data");
    // Fraction of the alphas leaving the foil with energy in the gas (legacy: 1926, 7487 and 9432 of 10000)
    const std::vector<std::tuple<std::string, std::string, double>> runs = {
        {"1", "5", 0.1926}, {"5", "5", 0.7487}, {"5", "1", 0.9432}};
    for (const auto& [energy, foil, fraction] : runs) {
        const std::string tag = energy + "MeV_" + foil + "um";
        ASSERT_TRUE(
            RestG4("08.Alphas", "alphas.yaml", n + " --set energy=" + energy + " --set foil=" + foil));
        ASSERT_TRUE(RestManager("08.Alphas", "analysis.yaml", "data/Run_" + tag + ".root"));
        Simulation simulation(Path("08.Alphas", "data/Run_" + tag + ".root"));
        EXPECT_EQ(simulation.run.GetRunTag(), tag);
        EXPECT_NEAR(double(simulation.run.GetEntries()) / events, fraction, 0.04) << tag;

        // maxStep (0.5 mm) of the gas applies to the alphas: each step of a primary alpha in the gas (a hit
        // per step, at its end; the volume of a hit is the one of the step) at most 0.5 mm long. Without the
        // step limiter the first steps of a 5 MeV alpha are ~10% of its range in argon (~4 mm). A gas hit
        // ending at a boundary (Transportation) is not followed by the next step: the alpha crossed the
        // source (not stored) before its next gas hit, e.g. an alpha grazing the foil
        double maxStep = 0;
        size_t steps = 0;
        simulation.ForEachEvent([&](const TRestGeant4Event& event) {
            for (const auto& track : event.GetTracks()) {
                if (track.GetParentID() != 0 || track.GetParticleName() != "alpha") continue;
                for (size_t hit = 1; hit < track.GetNumberOfHits(); hit++) {
                    if (track.GetHitVolumeName(hit) != "gas" || track.GetHitVolumeName(hit - 1) != "gas" ||
                        track.GetProcessName(track.GetHitProcess(hit - 1)) == "Transportation") {
                        continue;
                    }
                    const double step = (track.GetHitPosition(hit) - track.GetHitPosition(hit - 1)).R();
                    maxStep = std::max(maxStep, step);
                    steps++;
                }
            }
        });
        EXPECT_GT(steps, 0u) << tag;
        EXPECT_LE(maxStep, 0.5 + 1e-6) << tag;

        // Isotropic: mean theta pi/2, mean phi 0
        ROOT::RDataFrame frame("AnalysisTree", Path("08.Alphas", "data/Run_g4Analysis_" + tag + ".root"));
        EXPECT_NEAR(*frame.Mean("g4Ana_thetaPrimary"), M_PI / 2, 0.1) << tag;
        EXPECT_NEAR(*frame.Mean("g4Ana_phiPrimary"), 0, 0.2) << tag;
    }
    ASSERT_TRUE(RestManager("08.Alphas", "plots.yaml", "data/Run_g4Analysis_*_5um.root"));
    EXPECT_TRUE(fs::exists(Path("08.Alphas", "plots.root")));

    // --update-gdml writes the parameter in the constant of the GDML, without simulating
    ASSERT_TRUE(RestG4("08.Alphas", "alphas.yaml", "--set foil=1 --update-gdml"));
    std::ifstream gdml(Path("08.Alphas", "geometry/setup.gdml"));
    std::stringstream text;
    text << gdml.rdbuf();
    EXPECT_NE(text.str().find(R"(<constant name="foil" value="1"/>)"), std::string::npos);
}

// --- 09.Pb210_Shield: Pb210 chain in the lead, events with (0, 10) keV in the xenon ---
TEST(restG4Examples, Pb210Shield) {
    constexpr int events = 20000;
    ASSERT_TRUE(RestG4("09.Pb210_Shield", "Pb210.yaml", "-n " + std::to_string(events) + " -o Pb210.root"));
    Simulation simulation(Path("09.Pb210_Shield", "Pb210.root"));
    // Legacy: 252 of 100000
    const double expected = 252.0 * events / 100000;
    EXPECT_NEAR(simulation.run.GetEntries(), expected, 4 * std::sqrt(expected));
}

// --- 09.Pb210_Shield: volume biasing of gammas from a wall, two nested virtual volumes ---
TEST(restG4Examples, Biasing) {
    constexpr int events = 2000;
    ASSERT_TRUE(
        RestG4("09.Pb210_Shield", "Biasing.yaml", "-n " + std::to_string(events) + " -o Biasing.root"));
    Simulation simulation(Path("09.Pb210_Shield", "Biasing.root"));
    ASSERT_NE(simulation.metadata, nullptr);
    const auto& metadata = *simulation.metadata;
    EXPECT_EQ(metadata.GetNumberOfEvents(), events);
    EXPECT_DOUBLE_EQ(metadata.GetBiasingTotalFactor(), 100);
    ASSERT_EQ(metadata.GetNumberOfBiasingStages(), 3u);
    EXPECT_EQ(metadata.GetBiasingStageEvents(0), events);
    // Each particle stored is simulated biasingFactor (10) times by the next stage
    EXPECT_GT(metadata.GetBiasingStageParticles(0), 0);
    EXPECT_EQ(metadata.GetBiasingStageEvents(1), 10 * metadata.GetBiasingStageParticles(0));
    EXPECT_GT(metadata.GetBiasingStageParticles(1), 0);
    EXPECT_EQ(metadata.GetBiasingStageEvents(2), 10 * metadata.GetBiasingStageParticles(1));
    EXPECT_DOUBLE_EQ(metadata.GetBiasingCompletedFraction(), 1);
    EXPECT_DOUBLE_EQ(metadata.GetEquivalentNumberOfEvents(), 100.0 * events);
    // The primaries of the output events start on the surface of the innermost volume (box of 12 cm side)
    EXPECT_GT(simulation.run.GetEntries(), 0);
    simulation.ForEachEvent([](const TRestGeant4Event& event) {
        const auto position = event.GetPrimaryPosition();
        const double extent =
            std::max({std::abs(position.X()), std::abs(position.Y()), std::abs(position.Z())});
        EXPECT_NEAR(extent, 60, 1e-3);
    });
}

// --- 10.Geometries: geantinos through the assemblies of the IAXO geometry, straight at the speed of light
// ---
TEST(restG4Examples, Geometries) {
    ASSERT_TRUE(RestG4("10.Geometries", "Assembly.yaml", "-n 100 -o Assembly.root"));
    Simulation simulation(Path("10.Geometries", "Assembly.root"));
    EXPECT_EQ(simulation.run.GetEntries(), 100);
    ASSERT_TRUE(simulation.run.GetEntry(0));
    ASSERT_NE(simulation.event, nullptr);
    constexpr double speedOfLight = 299792.458;  // mm/us (REST time unit)
    for (const auto& track : simulation.event->GetTracks()) {
        const auto hits = track.GetHits();
        for (size_t i = 0; i + 1 < hits.GetNumberOfHits(); i++) {
            const XYZVector step = hits.GetPosition(i + 1) - hits.GetPosition(i);
            const double time = hits.GetTime(i + 1) - hits.GetTime(i);
            if (step.R() == 0 || time <= 0) continue;
            EXPECT_LT(Relative(step.R() / time, speedOfLight), 1e-4);
            EXPECT_LT(AngleDeg(track.GetHitMomentumDirection(i), step), 1e-2);
            EXPECT_NEAR(track.GetHitMomentumDirection(i).R(), 1, 1e-4);
        }
    }
}

// --- 11.Xrays: the Fe55 peak (5.9 keV) and the gammas of the quantum efficiency ---
TEST(restG4Examples, Xrays) {
    constexpr int events = 20000;
    ASSERT_TRUE(RestG4("11.Xrays", "Fe55.yaml", "-n " + std::to_string(events) + " -o Fe55.root"));
    ASSERT_TRUE(RestManager("11.Xrays", "analysis.yaml", "Fe55.root", "Fe55_analysis.root"));
    ROOT::RDataFrame frame("AnalysisTree", Path("11.Xrays", "Fe55_analysis.root"));
    // Legacy: 1600 to 1750 of 100000 in the peak, with Ar_ISO of 1.805 mg/cm3; the gas of materials.xml,
    // Argon1%Isobutane1bar, has 1.619 mg/cm3 (about 10% less absorption): 0.01425 with this seed
    const double fraction =
        double(*frame.Filter("g4Ana_totalEdep > 5.7 && g4Ana_totalEdep < 5.95").Count()) / events;
    EXPECT_GT(fraction, 0.0130);
    EXPECT_LT(fraction, 0.0165);

    ASSERT_TRUE(RestG4("11.Xrays", "xrays.yaml", "-o xrays.root"));
    ASSERT_TRUE(RestManager("11.Xrays", "analysis.yaml", "xrays.root", "xrays_analysis.root"));
    EXPECT_GT(*ROOT::RDataFrame("AnalysisTree", Path("11.Xrays", "xrays_analysis.root")).Count(), 0u);
}

// --- 12.Generators: the distributions of the primaries ---
TEST(restG4Examples, CosineSquaredCircle) {
    ASSERT_TRUE(RestG4("12.Generators", "CosineSquaredCircle.yaml", "-n 20000"));
    Simulation simulation(Path("12.Generators", "CosineSquaredCircle.root"));
    EXPECT_EQ(simulation.run.GetRunTag(), "CosineSquaredCircle");
    EXPECT_EQ(simulation.run.GetEntries(), 20000);
    double radiusMean = 0, radiusMax = 0;
    simulation.ForEachEvent([&](const TRestGeant4Event& event) {
        const double radius = std::hypot(event.GetPrimaryPosition().X(), event.GetPrimaryPosition().Z());
        radiusMean += radius / simulation.run.GetEntries();
        radiusMax = std::max(radiusMax, radius);
    });
    // Uniform in a circle of 400 mm: mean 2/3 R
    EXPECT_LE(radiusMax, 400 + 1e-3);
    EXPECT_LT(Relative(radiusMean, 2.0 / 3 * 400), 0.02);
    const auto primaries = PrimaryStatistics(simulation, {0, -1, 0});
    EXPECT_GE(primaries.energyMin, 5000 - 1e-6);
    EXPECT_LE(primaries.energyMax, 150000 + 1e-6);
    EXPECT_LT(Relative(primaries.energyMean, 53818.8), 0.1);
    // Density cos^2 in [0, 90] deg: mean (pi^2/16 - 1/4) / (pi/4) rad
    EXPECT_LE(primaries.thetaMax, 90 + 1e-6);
    EXPECT_LT(Relative(primaries.thetaMean, (M_PI * M_PI / 16 - 0.25) / (M_PI / 4) * 180 / M_PI), 0.03);
}

TEST(restG4Examples, CosmicGenerator) {
    ASSERT_TRUE(RestG4("12.Generators", "CosmicGenerator.yaml", "-e 20000"));
    Simulation simulation(Path("12.Generators", "CosmicGenerator.root"));
    EXPECT_GE(simulation.run.GetEntries(), 20000);
    ASSERT_NE(simulation.metadata, nullptr);
    // The origins on the sphere of the generation surface (pi R^2)
    const double radius = std::sqrt(simulation.metadata->GetCosmicGeneratorSurfaceCm2() / M_PI) * 10;
    EXPECT_LT(Relative(radius, 173.20508), 0.01);
    // The flux of the Guan formula in its whole range (legacy ValidateCosmicGenerator.C: 0.0172229 counts /
    // s / cm2, ~1 muon / cm2 / min) and the time simulated, N / (flux * surface)
    const double flux = simulation.metadata->GetGeant4PrimaryGeneratorInfo().GetCosmicFlux();
    EXPECT_LT(Relative(flux, 0.0172229), 0.02);
    const double events = simulation.metadata->GetEquivalentNumberOfEvents();
    EXPECT_LT(Relative(simulation.metadata->GetEquivalentExposureTime(),
                       events / (flux * simulation.metadata->GetCosmicGeneratorSurfaceCm2()) * 1e6),
              1e-9);
    // Stored in the run (s), for the rates of the files processed from it
    const double seconds = simulation.metadata->GetEquivalentExposureTime() / 1e6;
    EXPECT_LT(Relative(simulation.run.GetExposureTime(), seconds), 1e-9);
    simulation.ForEachEvent([&](const TRestGeant4Event& event) {
        EXPECT_LT(Relative(event.GetPrimaryPosition().R(), radius), 1e-3);
    });
    const auto primaries = PrimaryStatistics(simulation, {0.1, -0.5, 1.25});
    EXPECT_LE(primaries.thetaMax, 90 + 1e-6);
    EXPECT_LT(Relative(primaries.thetaMean, 37.8595), 0.05);
    EXPECT_GE(primaries.energyMin, 2e5 - 1);
    EXPECT_LE(primaries.energyMax, 5e9);
}

// A tube world (the cosmic sphere circumscribes the box around it) given with -g from the launch directory,
// not the directory of the configuration
TEST(restG4Examples, CosmicGeneratorTubeWorld) {
    const fs::path launch = Examples() / "12.Generators" / "launch";
    fs::create_directories(launch);
    std::ofstream(launch / "tube.gdml")
        << "<?xml version=\"1.0\" encoding=\"utf-8\" standalone=\"no\" ?>\n"
           "<!DOCTYPE gdml [\n"
           "  <!ENTITY materials SYSTEM \"https://github.com/rest-for-physics-toolkit/rest-common-materials/"
           "releases/download/v1.0/materials.xml\">\n"
           "]>\n"
           "<gdml xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" "
           "xsi:noNamespaceSchemaLocation=\"http://service-spi.web.cern.ch/service-spi/app/releases/GDML/"
           "schema/gdml.xsd\">\n"
           "  &materials;\n"
           "  <solids>\n"
           "    <tube name=\"WorldSolid\" startphi=\"0\" deltaphi=\"360\" rmin=\"0\" rmax=\"100\" z=\"200\" "
           "aunit=\"deg\" lunit=\"mm\"/>\n"
           "    <tube name=\"gasSolid\" startphi=\"0\" deltaphi=\"360\" rmin=\"0\" rmax=\"50\" z=\"30\" "
           "aunit=\"deg\" lunit=\"mm\"/>\n"
           "  </solids>\n"
           "  <structure>\n"
           "    <volume name=\"gasVolume\">\n"
           "      <materialref ref=\"Argon2%Isobutane1bar\"/>\n"
           "      <solidref ref=\"gasSolid\"/>\n"
           "    </volume>\n"
           "    <volume name=\"World\">\n"
           "      <materialref ref=\"Vacuum\"/>\n"
           "      <solidref ref=\"WorldSolid\"/>\n"
           "      <physvol name=\"gas\">\n"
           "        <volumeref ref=\"gasVolume\"/>\n"
           "        <position name=\"gasPos\" unit=\"mm\" x=\"0\" y=\"0\" z=\"0\"/>\n"
           "      </physvol>\n"
           "    </volume>\n"
           "  </structure>\n"
           "  <setup name=\"Default\" version=\"1.0\">\n"
           "    <world ref=\"World\"/>\n"
           "  </setup>\n"
           "</gdml>\n";
    ASSERT_TRUE(::Run("12.Generators", "cd launch && " + std::string(RESTG4_EXECUTABLE) +
                                           " ../CosmicGenerator.yaml -g tube.gdml -e 200 -o tube.root"));
    Simulation simulation((launch / "tube.root").string());
    EXPECT_GE(simulation.run.GetEntries(), 200);
    ASSERT_NE(simulation.metadata, nullptr);
    EXPECT_EQ(fs::path(simulation.metadata->GetGdmlFilename()).filename().string(), "tube.gdml");
    // The box around the tube: half sizes 100 mm, as the box world of the example
    const double radius = std::sqrt(simulation.metadata->GetCosmicGeneratorSurfaceCm2() / M_PI) * 10;
    EXPECT_LT(Relative(radius, 173.20508), 1e-6);
}

TEST(restG4Examples, MaxFileSize) {
    // The cosmic generator (with an exposure) with maxFileSize: the subruns split.root, split_1.root...,
    // whose events, entries and exposure add up to those of the same simulation in a single file. Small
    // baskets: the bytes written grow by baskets
    const std::string example = "12.Generators";
    std::ifstream input(Path(example, "CosmicGenerator.yaml"));
    std::stringstream text;
    text << input.rdbuf();
    std::string config = text.str();
    for (const auto& [key, added] : std::vector<std::pair<std::string, std::string>>{
             {"    saveAllEvents: true\n", "    maxFileSize: \"100kB\"\n"},
             {"    outputFileName: \"CosmicGenerator.root\"\n", "    outputBasketSize: 16000\n"}}) {
        const auto position = config.find(key);
        ASSERT_NE(position, std::string::npos) << key;
        config.insert(position + key.size(), added);
    }
    std::ofstream(Path(example, "MaxFileSize.yaml")) << config;
    const std::string options = "-n 5000 --seed 7 -t 2 -o ";
    ASSERT_TRUE(RestG4(example, "CosmicGenerator.yaml", options + "whole.root"));
    ASSERT_TRUE(RestG4(example, "MaxFileSize.yaml", options + "split.root"));

    Simulation whole(Path(example, "whole.root"));
    ASSERT_NE(whole.metadata, nullptr);
    std::vector<std::string> files = {Path(example, "split.root")};
    while (fs::exists(Path(example, "split_" + std::to_string(files.size()) + ".root"))) {
        files.push_back(Path(example, "split_" + std::to_string(files.size()) + ".root"));
    }
    ASSERT_GE(files.size(), 2u);
    long long entries = 0;
    int64_t events = 0;
    double exposure = 0;
    int nextID = 0;
    for (size_t i = 0; i < files.size(); i++) {
        Simulation subRun(files[i]);
        ASSERT_NE(subRun.metadata, nullptr) << files[i];
        EXPECT_EQ(subRun.run.GetSubRunNumber(), static_cast<int>(i));
        EXPECT_EQ(subRun.run.GetEntriesSaved(), subRun.run.GetEntries());
        // saveAllEvents: every event stored, the events of a subrun are its entries, with consecutive IDs
        EXPECT_EQ(subRun.metadata->GetNumberOfEvents(), subRun.run.GetEntries()) << files[i];
        subRun.ForEachEvent([&](const TRestGeant4Event& event) {
            EXPECT_EQ(event.GetID(), nextID++);
            EXPECT_EQ(event.GetSubRunOrigin(), static_cast<int>(i));
        });
        EXPECT_LT(Relative(subRun.run.GetExposureTime(), subRun.metadata->GetEquivalentExposureTime() / 1e6),
                  1e-9);
        entries += subRun.run.GetEntries();
        events += subRun.metadata->GetNumberOfEvents();
        exposure += subRun.run.GetExposureTime();
    }
    EXPECT_EQ(entries, whole.run.GetEntries());
    EXPECT_EQ(events, whole.metadata->GetNumberOfEvents());
    EXPECT_LT(Relative(exposure, whole.run.GetExposureTime()), 1e-9);
}

TEST(restG4Examples, CosmicMuonsEnergyAngularCorrelated) {
    ASSERT_TRUE(RestG4("12.Generators", "CosmicMuonsEnergyAngularCorrelated.yaml", "-n 20000"));
    Simulation simulation(Path("12.Generators", "CosmicMuonsEnergyAngularCorrelated.root"));
    EXPECT_EQ(simulation.run.GetEntries(), 20000);
    const auto primaries = PrimaryStatistics(simulation, {0, -1, 0});
    EXPECT_GE(primaries.thetaMin, 20 - 1e-6);
    EXPECT_LE(primaries.thetaMax, 50 + 1e-6);
    EXPECT_LT(Relative(primaries.thetaMean, 34.0558), 0.03);
    EXPECT_GE(primaries.energyMin, 1e5 - 1e-6);
    EXPECT_LE(primaries.energyMax, 8.5e5 + 1e-6);
    EXPECT_LT(Relative(primaries.energyMean, 507020), 0.05);
}

TEST(restG4Examples, EnergyAndAngularRange) {
    ASSERT_TRUE(RestG4("12.Generators", "EnergyAndAngularRange.yaml", "-n 20000"));
    Simulation simulation(Path("12.Generators", "EnergyAndAngularRange.root"));
    EXPECT_EQ(simulation.run.GetEntries(), 20000);
    const auto primaries = PrimaryStatistics(simulation, {0, -1, 0});
    EXPECT_LE(primaries.thetaMax, 55 + 1e-6);
    EXPECT_LT(Relative(primaries.thetaMean, 23.1283), 0.03);
    EXPECT_LE(primaries.energyMax, 15000 + 1e-6);
    EXPECT_LT(Relative(primaries.energyMean, 2915.84), 0.1);
}

TEST(restG4Examples, IsotropicWithRange) {
    ASSERT_TRUE(RestG4("12.Generators", "IsotropicWithRange.yaml", "-n 20000"));
    Simulation simulation(Path("12.Generators", "IsotropicWithRange.root"));
    EXPECT_EQ(simulation.run.GetEntries(), 20000);
    const auto primaries = PrimaryStatistics(simulation, {0, -1, 0});
    // Isotropic in a cone of 15 deg: density sin(theta), mean about 2/3 of the half angle
    EXPECT_LE(primaries.thetaMax, 15 + 1e-6);
    EXPECT_LT(Relative(primaries.thetaMean, 10.0), 0.02);
    EXPECT_NEAR(primaries.energyMin, 10000, 1e-6);
    EXPECT_NEAR(primaries.energyMax, 10000, 1e-6);
}

#ifdef REST_CRY
// The cry generator (restG4 built with CRY): showers of CRY over the 15 cm square, their particles from
// where they enter the world (a box of 200 mm), the showers used and their exposure stored
TEST(restG4Examples, CRYSimulation) {
    constexpr int showers = 200;
    ASSERT_TRUE(
        RestG4("12.Generators", "CRYSimulation.yaml", "-n " + std::to_string(showers) + " -o cry.root"));
    Simulation simulation(Path("12.Generators", "cry.root"));
    ASSERT_NE(simulation.metadata, nullptr);
    EXPECT_TRUE(simulation.metadata->GetGeant4PrimaryGeneratorInfo().IsCRY());
    EXPECT_GE(simulation.metadata->GetCRYShowersUsed(), showers);
    // Some seconds of showers on 225 cm2, far from maxExposureTime (1 day)
    EXPECT_GT(simulation.metadata->GetCRYExposureTime(), 0);
    EXPECT_LT(simulation.metadata->GetCRYExposureTime(), 86400e6);
    EXPECT_GT(simulation.run.GetEntries(), 0);
    simulation.ForEachEvent([](const TRestGeant4Event& event) {
        EXPECT_GT(event.GetSensitiveVolumeEnergy(), 0);
        ASSERT_GT(event.GetNumberOfPrimaries(), 0u);
        const auto position = event.GetPrimaryPosition();
        EXPECT_LE(std::max({std::abs(position.X()), std::abs(position.Y()), std::abs(position.Z())}),
                  100 + 1e-6);
    });
}
#endif

// --- 13.IAXO: cosmic neutrons and muons on the IAXO-D1 geometry ---
TEST(restG4Examples, IAXO) {
    for (const std::string config : {"Neutrons", "Muons"}) {
        ASSERT_TRUE(RestG4("13.IAXO", config + ".yaml", "-e 1 -o " + config + ".root"));
        Simulation simulation(Path("13.IAXO", config + ".root"));
        EXPECT_GE(simulation.run.GetEntries(), 1) << config;
        ASSERT_NE(simulation.metadata, nullptr);
        const auto& geometry = simulation.metadata->GetGeant4GeometryInfo();
        EXPECT_EQ(geometry.GetAllPhysicalVolumes().size(), 97u) << config;  // Unique TGeo names
        EXPECT_EQ(geometry.GetAllLogicalVolumes().size(), 46u)
            << config;  // All TGeo volumes (assemblies too)
    }

    // Optical response of the vetoes (restG4Optics): one response per length in the same file (overwrite: a
    // VetoOptics.root of the source directory is copied with the example)
    ASSERT_TRUE(RestG4Optics("13.IAXO", "VetoOptics.yaml", "--set points=100 --set overwrite=true"));
    ASSERT_TRUE(
        RestG4Optics("13.IAXO", "VetoOptics.yaml", "--set points=100 --set veto=800mm --set overwrite=true"));
    TFile file(Path("13.IAXO", "VetoOptics.root").c_str());
    for (const std::string name : {"veto1500mm", "veto800mm"}) {
        const auto* response = file.Get<TGraph>(name.c_str());
        ASSERT_NE(response, nullptr) << name;
        ASSERT_GT(response->GetN(), 0) << name;
        double mean = 0;
        for (int i = 0; i < response->GetN(); i++) {
            EXPECT_GE(response->GetY()[i], 0) << name;
            EXPECT_LE(response->GetY()[i], 1) << name;
            mean += response->GetY()[i] / response->GetN();
        }
        // The wrapped bar guides a good part of its light to the light guide
        EXPECT_GT(mean, 0.05) << name;
        const YAML::Node metadata = TRestMetadata::ReadMetadata(&file, name);
        EXPECT_EQ(metadata["response"].as<std::string>(), "scintillator") << name;
        const std::string path = metadata["geometry"]["volumePath"].as<std::string>();
        EXPECT_NE(path.find(name == "veto1500mm" ? "scintillatorVolume-1500" : "scintillatorVolume-800"),
                  std::string::npos)
            << path;
    }
}

// --- 14.DetectorResponse: efficiency of a Xe-Ne detector to (0, 15) keV gammas ---
TEST(restG4Examples, DetectorResponse) {
    constexpr int events = 20000;
    ASSERT_TRUE(RestG4("14.DetectorResponse", "DetectorResponse.yaml",
                       "-n " + std::to_string(events) + " -o response.root"));
    ASSERT_TRUE(
        RestManager("14.DetectorResponse", "analysis.yaml", "response.root", "response_analysis.root"));
    ROOT::RDataFrame frame("AnalysisTree", Path("14.DetectorResponse", "response_analysis.root"));
    // Legacy: 0.91 (150000 events)
    const double efficiency = double(*frame.Filter("g4Ana_totalEdep > 0").Count()) / events;
    EXPECT_NEAR(efficiency, 0.91, 0.03);
}

TEST(restG4Examples, OpticalResponse) {
    const std::string example = "15.OpticalResponse";

    // Fibre: a node every (30 - 0.5) / 30 mm from the surface of the fibre, the capture decreasing with the
    // distance
    ASSERT_TRUE(RestG4Optics(example, "FibreCapture.yaml", "--set photons=500"));
    {
        TFile file(Path(example, "FibreCapture.root").c_str());
        const auto* capture = file.Get<TGraph>("fibreVolume");
        ASSERT_NE(capture, nullptr);
        ASSERT_EQ(capture->GetN(), 30);
        EXPECT_NEAR(capture->GetX()[0], 0.5 + 0.5 * 29.5 / 30, 1e-9);
        double near = 0, far = 0;
        for (int i = 0; i < 5; i++) {
            near += capture->GetY()[i];
            far += capture->GetY()[25 + i];
        }
        EXPECT_GT(near, 0);
        EXPECT_GT(near, far);
        for (int i = 0; i < capture->GetN(); i++) {
            EXPECT_GE(capture->GetY()[i], 0);
            EXPECT_LE(capture->GetY()[i], 1);
        }
        EXPECT_NE(file.Get<TH2D>("fibreVolume_time"), nullptr);
        const YAML::Node metadata = TRestMetadata::ReadMetadata(&file, "fibreVolume");
        EXPECT_EQ(metadata["response"].as<std::string>(), "fibre");
        EXPECT_DOUBLE_EQ(metadata["geometry"]["radius"].as<double>(), 0.5);
    }

    // The same capture with 2 threads (seeds per event), in another response file
    {
        std::ifstream input(Path(example, "FibreCapture.yaml"));
        std::stringstream text;
        text << input.rdbuf();
        std::string config = text.str();
        const std::string file = "responseFile: \"FibreCapture.root\"";
        const auto position = config.find(file);
        ASSERT_NE(position, std::string::npos);
        config.replace(position, file.size(), "responseFile: \"FibreThreads.root\"");
        std::ofstream(Path(example, "FibreThreads.yaml")) << config;
    }
    ASSERT_TRUE(RestG4Optics(example, "FibreThreads.yaml", "--set photons=500 --threads 2"));
    {
        TFile serialFile(Path(example, "FibreCapture.root").c_str());
        TFile threadsFile(Path(example, "FibreThreads.root").c_str());
        const auto* serial = serialFile.Get<TGraph>("fibreVolume");
        const auto* threads = threadsFile.Get<TGraph>("fibreVolume");
        ASSERT_NE(serial, nullptr);
        ASSERT_NE(threads, nullptr);
        ASSERT_EQ(serial->GetN(), threads->GetN());
        for (int i = 0; i < serial->GetN(); i++) {
            EXPECT_DOUBLE_EQ(serial->GetX()[i], threads->GetX()[i]) << i;
            EXPECT_DOUBLE_EQ(serial->GetY()[i], threads->GetY()[i]) << i;
        }
    }

    // NaI crystal: the same response serial and with 2 threads (seeds per event)
    ASSERT_TRUE(RestG4Optics(example, "NaICollection.yaml", "--set points=200"));
    ASSERT_TRUE(RestG4Optics(example, "NaICollection.yaml",
                             "--set points=200 --set responseFile=NaIThreads.root --threads 2"));
    {
        TFile serialFile(Path(example, "NaICollection.root").c_str());
        TFile threadsFile(Path(example, "NaIThreads.root").c_str());
        const auto* serial = serialFile.Get<TGraph>("crystal");
        const auto* threads = threadsFile.Get<TGraph>("crystal");
        ASSERT_NE(serial, nullptr);
        ASSERT_NE(threads, nullptr);
        ASSERT_GT(serial->GetN(), 0);
        ASSERT_EQ(serial->GetN(), threads->GetN());
        double mean = 0;
        for (int i = 0; i < serial->GetN(); i++) {
            EXPECT_DOUBLE_EQ(serial->GetX()[i], threads->GetX()[i]);
            EXPECT_DOUBLE_EQ(serial->GetY()[i], threads->GetY()[i]);
            mean += serial->GetY()[i] / serial->GetN();
        }
        // A wrapped crystal collects a good part of its light
        EXPECT_GT(mean, 0.05);
        EXPECT_LE(mean, 1);
    }

    // A response already in the response file is not computed again
    const auto written = fs::last_write_time(Path(example, "NaICollection.root"));
    ASSERT_TRUE(RestG4Optics(example, "NaICollection.yaml", "--set points=200"));
    EXPECT_EQ(fs::last_write_time(Path(example, "NaICollection.root")), written);
}
