/// Unit tests of the geant4 library (GoogleTest, BUILD_TESTING), without Geant4: TRestGeant4Event and its
/// tracks filled by hand (as restG4 fills its TRestGeant4EventData), TRestGeant4Metadata, the generator
/// (also the cry one, with a CRY engine for the tests) and the physics lists from YAML strings, the biasing
/// volumes, and the quenching (Birks and Lindhard factors on known values) and analysis processes with a
/// small TGeoManager geometry built in memory. The event is also drawn (DrawEvent) in a canvas in batch
/// mode.

#include <TCanvas.h>
#include <TF2.h>
#include <TFile.h>
#include <TGeoManager.h>
#include <TGeoMaterial.h>
#include <TGeoMatrix.h>
#include <TGeoMedium.h>
#include <TGeoNode.h>
#include <TGeoVolume.h>
#include <TGraphErrors.h>
#include <TH1D.h>
#include <TH2D.h>
#include <TLegend.h>
#include <TMarker.h>
#include <TPad.h>
#include <TROOT.h>
#include <TRandom3.h>
#include <TRestGeant4AnalysisProcess.h>
#include <TRestGeant4BiasingVolume.h>
#include <TRestGeant4CRY.h>
#include <TRestGeant4EnergyDistribution.h>
#include <TRestGeant4Event.h>
#include <TRestGeant4EventViewer.h>
#include <TRestGeant4Manager.h>
#include <TRestGeant4Metadata.h>
#include <TRestGeant4OpticsManager.h>
#include <TRestGeant4ParticleSource.h>
#include <TRestGeant4PhysicsLists.h>
#include <TRestGeant4PrimaryGenerator.h>
#include <TRestGeant4PrimaryGeneratorInfo.h>
#include <TRestGeant4PrimaryGeneratorTypes.h>
#include <TRestGeant4QuenchingProcess.h>
#include <TRestGeant4SpatialGenerator.h>
#include <TRestGeant4Track.h>
#include <TRestRun.h>
#include <TTree.h>
#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using ROOT::Math::XYZVector;

namespace {

// IDs of the tables of the metadata of the tests
constexpr int kGas = 0, kScint = 1;
constexpr int kElectron = 11, kGamma = 22, kNeutron = 2112, kAr40 = 1000180400;
constexpr int kInit = 0, kIonisation = 2002, kHadElastic = 4111;

const std::string kTables =
    "volumeNameMap: {0: gas, 1: scint}\n"
    "particleNamesMap: {11: e-, 22: gamma, 2112: neutron, 1000180400: Ar40}\n"
    "processNamesMap: {0: Init, 2002: eIoni, 4111: hadElastic}\n";

/// A hit of a track: position, deposited energy, volume, process and hadronic target nucleus (A = 0: none)
struct Hit {
    XYZVector position;
    double energy;
    int volume;
    int process;
    int isotopeA = 0;
    int isotopeZ = 0;
};

/// Appends a track to the event as restG4 stores it (all the per track and per hit vectors), adding its
/// energy to the volumes. RebuildSecondaries must be called after the last track.
void AddTrack(TRestGeant4Event& event, int trackID, int parentID, int particleID,
              const std::vector<Hit>& hits) {
    auto& data = event.fEventData;
    double deposited = 0;
    for (const auto& hit : hits) deposited += hit.energy;
    data.trackIDs.push_back(trackID);
    data.parentIDs.push_back(parentID);
    data.trackParticleIDs.push_back(particleID);
    data.trackCreatorProcessIDs.push_back(kInit);
    data.trackDepositedEnergy.push_back(deposited);
    data.trackInitialEnergies.push_back(100);
    data.trackStartIndices.push_back(static_cast<int>(data.hitsStorage.x.size()));
    data.trackNHits.push_back(static_cast<int>(hits.size()));
    data.trackGlobalTimestamps.push_back(0);
    data.trackTimeOffsets.push_back(0);
    data.trackTimeLengths.push_back(0);
    data.trackLengths.push_back(0);
    data.trackWeights.push_back(1);
    const XYZVector start = hits.empty() ? XYZVector() : hits.front().position;
    data.trackInitialPositionX.push_back(start.X());
    data.trackInitialPositionY.push_back(start.Y());
    data.trackInitialPositionZ.push_back(start.Z());
    for (const auto& hit : hits) {
        data.hitsStorage.x.push_back(hit.position.X());
        data.hitsStorage.y.push_back(hit.position.Y());
        data.hitsStorage.z.push_back(hit.position.Z());
        data.hitsStorage.time.push_back(0);
        data.hitsStorage.energy.push_back(hit.energy);
        data.hitsStorage.type.push_back(TRestHitsData::XYZ);
        data.hitProcessID.push_back(hit.process);
        data.hitVolumeID.push_back(hit.volume);
        data.hitKineticEnergy.push_back(0);
        data.hitMomentumDirectionX.push_back(0);
        data.hitMomentumDirectionY.push_back(0);
        data.hitMomentumDirectionZ.push_back(1);
        data.hitHadronicTargetIsotopeA.push_back(hit.isotopeA);
        data.hitHadronicTargetIsotopeZ.push_back(hit.isotopeZ);
        event.AddEnergyInVolumeForParticleForProcess(hit.energy, hit.volume, particleID, hit.process);
    }
}

/// A neutron (track 1) in the gas, with an argon recoil (2) and an electron (3) in the scintillator, which
/// emits a gamma (4) absorbed in the scintillator. Gas: 15 keV, scintillator: 67 keV.
TRestGeant4Event MakeEvent() {
    TRestGeant4Event event;
    event.SetID(12);
    auto& data = event.fEventData;
    data.primaryParticleIDs = {kNeutron};
    data.primaryEnergies = {1000};
    data.primaryDirectionX = {0};
    data.primaryDirectionY = {0};
    data.primaryDirectionZ = {1};
    data.primaryPositionX = 50;
    AddTrack(event, 1, 0, kNeutron,
             {{{50, 0, 0}, 0, kGas, kInit}, {{51, 0, 0}, 10, kGas, kHadElastic, 40, 18}});
    AddTrack(event, 2, 1, kAr40, {{{51, 0, 0}, 5, kGas, kIonisation}});
    AddTrack(event, 3, 1, kElectron,
             {{{-50, 0, 0}, 10, kScint, kIonisation},
              {{-49, 0, 0}, 20, kScint, kIonisation},
              {{-47, 0, 0}, 30, kScint, kIonisation}});
    AddTrack(event, 4, 3, kGamma, {{{-45, 0, 0}, 7, kScint, kIonisation}});
    event.RebuildSecondaries();
    event.RebuildTrackIndex();
    data.sensitiveVolumeEnergy = event.GetEnergyInVolume(kGas);
    return event;
}

/// World with two boxes whose physical volumes (TGeo nodes) are named gas and scint, as the GDML physvols
struct Geometry {
    TGeoManager* geometry = nullptr;

    Geometry() {
        gGeoManager = nullptr;  // the constructor must not delete another geometry
        geometry = new TGeoManager("geant4Test", "geant4Test");
        auto* material = new TGeoMaterial("Vacuum", 0, 0, 0);
        auto* medium = new TGeoMedium("Vacuum", 1, material);
        TGeoVolume* world = geometry->MakeBox("World", medium, 200, 200, 200);
        geometry->SetTopVolume(world);
        TGeoVolume* scint = geometry->MakeBox("scintVolume", medium, 10, 10, 10);
        TGeoVolume* gas = geometry->MakeBox("gasVolume", medium, 10, 10, 10);
        world->AddNode(scint, 1, new TGeoTranslation(-50, 0, 0))->SetName("scint");
        world->AddNode(gas, 1, new TGeoTranslation(50, 0, 0))->SetName("gas");
        geometry->CloseGeometry();
    }
    ~Geometry() { delete geometry; }
};

/// Analysis tree in memory (no file) given to the processes through a TRestRun, to read their observables
struct AnalysisTree {
    TRestRun run;
    std::unique_ptr<TTree> tree;

    AnalysisTree() : tree(std::make_unique<TTree>("AnalysisTree", "AnalysisTree")) {
        tree->SetDirectory(nullptr);
        run.SetOutputAnalysisTree(tree.get());
    }
    ~AnalysisTree() { run.SetOutputAnalysisTree(nullptr); }
};

/// Lindhard quenching factor (as TRestGeant4QuenchingProcess), recoil energy in keV
double Lindhard(double energy, int A, int Z) {
    const double epsilon = 11.5 * energy * std::pow(Z, -7. / 3);
    const double g = 3 * std::pow(epsilon, 0.15) + 0.7 * std::pow(epsilon, 0.6) + epsilon;
    const double k = 0.133 * std::pow(Z, 2. / 3) / std::sqrt(A);
    return k * g / (1 + k * g);
}

}  // namespace

// ============================================================================
// Event and tracks
// ============================================================================

TEST(Geant4Event, TracksHitsAndEnergies) {
    TRestGeant4Event event = MakeEvent();

    EXPECT_EQ(event.GetID(), 12);
    EXPECT_EQ(event.GetNumberOfPrimaries(), 1u);
    EXPECT_DOUBLE_EQ(event.GetPrimaryEnergy(0), 1000);
    EXPECT_NEAR(event.GetPrimaryDirection(0).Z(), 1, 1e-6);
    EXPECT_NEAR(event.GetPrimaryPosition().X(), 50, 1e-6);
    EXPECT_FALSE(event.IsSubEvent());

    ASSERT_EQ(event.GetNumberOfTracks(), 4u);
    EXPECT_EQ(event.GetEventHits().GetNumberOfHits(), 7u);
    EXPECT_NEAR(event.GetTotalDepositedEnergy(), 82, 1e-6);
    EXPECT_NEAR(event.GetSensitiveVolumeEnergy(), 15, 1e-6);
    EXPECT_EQ(event.GetNumberOfActiveVolumes(), 2);
    EXPECT_NEAR(event.GetEnergyInVolume(kGas), 15, 1e-6);
    EXPECT_NEAR(event.GetEnergyInVolume(kScint), 67, 1e-6);
    EXPECT_DOUBLE_EQ(event.GetEnergyInVolume(99), 0);
    // Without metadata the names are those of REST_Particles
    EXPECT_EQ(event.GetParticleName(kNeutron), "neutron");
    EXPECT_DOUBLE_EQ(event.GetEnergyInVolume("gas"), 0);

    const auto electron = event.GetTrackByID(3);
    EXPECT_EQ(electron.GetTrackID(), 3);
    EXPECT_EQ(electron.GetParentID(), 1);
    EXPECT_EQ(electron.GetParticleID(), kElectron);
    EXPECT_EQ(electron.GetNumberOfHits(), 3u);
    EXPECT_EQ(electron.GetNumberOfHits(kScint), 3u);
    EXPECT_EQ(electron.GetNumberOfHits(kGas), 0u);
    EXPECT_NEAR(electron.GetTotalEnergy(), 60, 1e-6);
    EXPECT_NEAR(electron.GetDepositedEnergy(), 60, 1e-6);
    EXPECT_NEAR(electron.GetEnergyInVolume(kScint), 60, 1e-6);
    EXPECT_NEAR(electron.GetMeanPositionInVolume(kScint).X(), (-50 * 10 - 49 * 20 - 47 * 30) / 60., 1e-5);
    EXPECT_NEAR(electron.GetFirstPositionInVolume(kScint).X(), -50, 1e-6);
    EXPECT_NEAR(electron.GetLastPositionInVolume(kScint).X(), -47, 1e-6);
    EXPECT_TRUE(std::isnan(electron.GetMeanPositionInVolume(kGas).X()));
    EXPECT_NEAR(electron.GetInitialPosition().X(), -50, 1e-6);
    EXPECT_NEAR(electron.GetHitEnergy(2), 30, 1e-6);
    EXPECT_EQ(electron.GetHitVolumeID(0), kScint);

    // Hits with energy and processes
    const auto neutron = event.GetTrack(0);
    EXPECT_EQ(neutron.GetNumberOfHits(), 2u);
    EXPECT_EQ(neutron.GetNumberOfPhysicalHits(), 1u);
    EXPECT_TRUE(neutron.ContainsProcess(kHadElastic));
    EXPECT_FALSE(neutron.ContainsProcessInVolume(kHadElastic, kScint));
    EXPECT_EQ(neutron.GetHitHadronicTargetIsotopeA(1), 40);
    EXPECT_EQ(neutron.GetHitHadronicTargetIsotopeZ(1), 18);
    EXPECT_TRUE(neutron.GetHadronicOk());

    EXPECT_THROW(event.GetTrackByID(99), std::runtime_error);
    EXPECT_THROW(event.GetTrack(10), std::out_of_range);

    // Times in double precision (a radioactive decay, ~1e13 us) and the first deposit as time origin: the
    // earliest hit with energy (the hits without energy do not count)
    auto& hits = event.fEventData.hitsStorage;
    for (size_t h = 0; h < hits.time.size(); h++) hits.time[h] = 4e13 + 0.25 * h;
    size_t firstWithEnergy = 0;
    while (hits.energy[firstWithEnergy] <= 0) firstWithEnergy++;
    hits.time[firstWithEnergy] = 4e13 - 1;
    EXPECT_DOUBLE_EQ(event.GetFirstDepositTime(), 4e13 - 1);
    const size_t last = hits.time.size() - 1;
    EXPECT_DOUBLE_EQ(hits.time[last] - hits.time[last - 1], 0.25);  // not lost as with float
    TRestGeant4Event empty;
    EXPECT_DOUBLE_EQ(empty.GetFirstDepositTime(), 0);
}

TEST(Geant4Event, ParentsAndSecondaries) {
    TRestGeant4Event event = MakeEvent();

    const auto neutron = event.GetTrackByID(1);
    EXPECT_EQ(neutron.GetSecondaryTrackIDs(), (std::vector<int>{2, 3}));
    EXPECT_EQ(neutron.GetSecondaryTracks().size(), 2u);
    EXPECT_FALSE(neutron.GetParentTrack().has_value());

    const auto gamma = event.GetTrackByID(4);
    const auto parent = gamma.GetParentTrack();
    ASSERT_TRUE(parent.has_value());
    EXPECT_EQ(parent->GetTrackID(), 3);
    EXPECT_TRUE(gamma.GetSecondaryTrackIDs().empty());
    EXPECT_EQ(event.GetTracks().size(), 4u);
}

TEST(Geant4Event, InvalidTracksAndTrackIndex) {
    TRestGeant4Event event = MakeEvent();

    // A hit out of the track is not read from the next track
    const auto argon = event.GetTrackByID(2);
    EXPECT_NEAR(argon.GetHitPosition(0).X(), 51, 1e-6);
    EXPECT_THROW(argon.GetHitPosition(1), std::out_of_range);
    EXPECT_THROW(argon.GetHitEnergy(1), std::out_of_range);
    auto writable = event.GetTrackByID(2);
    EXPECT_THROW(writable.SetHitEnergy(1, 0), std::out_of_range);

    // Without event or with an index out of the tracks: the values throw, the counts and lists are empty
    for (const auto& track : {TRestGeant4Track(), TRestGeant4Track(&event, 10)}) {
        EXPECT_THROW(track.GetTrackID(), std::out_of_range);
        EXPECT_THROW(track.GetGlobalTime(), std::out_of_range);
        EXPECT_THROW(track.GetHitPosition(0), std::out_of_range);
        EXPECT_EQ(track.GetNumberOfHits(), 0u);
        EXPECT_EQ(track.GetHits().GetNumberOfHits(), 0u);
        EXPECT_DOUBLE_EQ(track.GetEnergyInVolume(kGas), 0);
        EXPECT_TRUE(track.GetSecondaryTrackIDs().empty());
        EXPECT_TRUE(track.GetSecondaryTracks().empty());
        EXPECT_FALSE(track.GetParentTrack().has_value());
    }
    EXPECT_FALSE(TRestGeant4Track().GetHadronicOk());

    // The const index of the track IDs follows a track added after it was built
    const TRestGeant4Event& constEvent = event;
    EXPECT_EQ(constEvent.GetTrackIDToTrackIndex().size(), 4u);
    AddTrack(event, 5, 4, kElectron, {{{-44, 0, 0}, 1, kScint, kIonisation}});
    event.RebuildSecondaries();
    ASSERT_EQ(constEvent.GetTrackIDToTrackIndex().count(5), 1u);
    EXPECT_EQ(constEvent.GetTrackIDToTrackIndex().at(5), 4);
    EXPECT_EQ(constEvent.GetTrackByID(5).GetParentTrack()->GetTrackID(), 4);
}

TEST(Geant4Event, CopyAndRemoveTrackHits) {
    TRestGeant4Event event = MakeEvent();

    TRestGeant4Event copy;
    copy.CopyFrom(&event);
    EXPECT_EQ(copy.GetID(), 12);
    EXPECT_EQ(copy.GetNumberOfTracks(), 4u);
    EXPECT_NEAR(copy.GetEnergyInVolume(kScint), 67, 1e-6);
    EXPECT_EQ(copy.GetTrackByID(4).GetParentID(), 3);

    // The hits of the first track are removed, those of the others keep their track
    event.RemoveTrackHits(0);
    EXPECT_EQ(event.GetTrack(0).GetNumberOfHits(), 0u);
    EXPECT_EQ(event.GetEventHits().GetNumberOfHits(), 5u);
    EXPECT_NEAR(event.GetTrack(1).GetHitPosition(0).X(), 51, 1e-6);
    EXPECT_NEAR(event.GetTrack(2).GetHitEnergy(0), 10, 1e-6);
    EXPECT_NEAR(event.GetTrack(3).GetHitPosition(0).X(), -45, 1e-6);
    // The copy is independent
    EXPECT_EQ(copy.GetTrack(0).GetNumberOfHits(), 2u);

    // KeepTracks: the other tracks and their hits removed in one pass, the track ID index rebuilt
    copy.KeepTracks({2, 4});
    ASSERT_EQ(copy.GetNumberOfTracks(), 2u);
    EXPECT_EQ(copy.GetEventHits().GetNumberOfHits(), 2u);
    EXPECT_EQ(copy.GetTrack(0).GetTrackID(), 2);
    EXPECT_NEAR(copy.GetTrack(0).GetHitPosition(0).X(), 51, 1e-6);
    EXPECT_EQ(copy.GetTrackIDToTrackIndex().at(4), 1);
    EXPECT_EQ(copy.GetTrackByID(4).GetParentID(), 3);
    EXPECT_NEAR(copy.GetTrackByID(4).GetHitPosition(0).X(), -45, 1e-6);
    EXPECT_NEAR(copy.GetTrackByID(4).GetHitEnergy(0), 7, 1e-6);
    copy.KeepTracks({});
    EXPECT_EQ(copy.GetNumberOfTracks(), 0u);
    EXPECT_EQ(copy.GetEventHits().GetNumberOfHits(), 0u);

    event.Initialize();
    EXPECT_EQ(event.GetNumberOfTracks(), 0u);
    EXPECT_DOUBLE_EQ(event.GetTotalDepositedEnergy(), 0);
    EXPECT_DOUBLE_EQ(event.GetEnergyInVolume(kScint), 0);
}

TEST(Geant4Event, NamesFromMetadata) {
    TRestGeant4Metadata metadata("geant4Metadata", YAML::Load("seed: 1\n" + kTables));
    TRestGeant4Event event = MakeEvent();
    event.SetGeant4Metadata(&metadata);

    EXPECT_EQ(event.GetPrimaryParticleName(0), "neutron");
    EXPECT_EQ(event.GetParticleName(kAr40), "Ar40");
    EXPECT_EQ(event.GetProcessName(kHadElastic), "hadElastic");
    EXPECT_EQ(event.GetVolumeName(kScint), "scint");
    EXPECT_NEAR(event.GetEnergyInVolume("gas"), 15, 1e-6);
    EXPECT_DOUBLE_EQ(event.GetEnergyInVolume("unknown"), 0);

    const auto neutron = event.GetTrackByID(1);
    EXPECT_EQ(neutron.GetParticleName(), "neutron");
    EXPECT_EQ(neutron.GetCreatorProcess(), "Init");
    EXPECT_EQ(neutron.GetInitialVolume(), "gas");
    EXPECT_EQ(neutron.GetHitVolumeName(1), "gas");
    EXPECT_TRUE(neutron.ContainsProcess("hadElastic"));
    EXPECT_EQ(neutron.GetProcessID("hadElastic"), kHadElastic);
    // With the secondaries (all the descendants)
    EXPECT_NEAR(neutron.GetEnergyInVolume("gas"), 10, 1e-6);
    EXPECT_NEAR(neutron.GetEnergyInVolume("gas", true), 15, 1e-6);
    EXPECT_NEAR(neutron.GetEnergyInVolume("scint", true), 67, 1e-6);

    const auto electron = event.GetTrackByID(3);
    EXPECT_EQ(electron.GetFinalVolume(), "scint");
    EXPECT_EQ(electron.GetLastProcessName(), "eIoni");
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

// Drawing in a canvas in batch mode: one row of pads per option
TEST(Geant4Event, DrawEvent) {
    BatchCanvas batch;
    TRestGeant4Event empty;
    EXPECT_EQ(empty.DrawEvent(), nullptr);  // no hits

    TRestGeant4Metadata metadata("geant4Metadata", YAML::Load("seed: 1\n" + kTables));
    TRestGeant4Event event = MakeEvent();
    event.SetGeant4Metadata(&metadata);
    auto histogram = [](TVirtualPad* pad, const std::string& name) -> TH1* {
        for (auto* hist : Drawn<TH1>(pad)) {
            if (hist->GetName() == name) return hist;
        }
        return nullptr;
    };

    // Default graph:hist(Cont0,colz)
    TPad* pad = event.DrawEvent();
    ASSERT_NE(pad, nullptr);
    EXPECT_EQ(gPad, batch.canvas);  // the current pad is restored
    EXPECT_EQ(NumberOfPads(pad), 2u);
    // graph: a marker per hit (7, also the one without energy) in each of the 3 projections, and a legend
    // with the 4 particles in each
    EXPECT_EQ(Drawn<TMarker>(pad).size(), 21u);
    auto legends = Drawn<TLegend>(pad);
    ASSERT_EQ(legends.size(), 3u);
    EXPECT_EQ(legends[0]->GetListOfPrimitives()->GetSize(), 4);
    // hist: the hits with energy (82 keV), bins of 3 mm by default
    ASSERT_NE(histogram(pad, "XZ"), nullptr);
    EXPECT_NEAR(histogram(pad, "XZ")->Integral(), 82, 1e-4);
    EXPECT_DOUBLE_EQ(histogram(pad, "X")->GetXaxis()->GetBinWidth(1), 3);

    // Marked processes: an open black marker on each hadElastic hit, in the legend; an unknown process is
    // not marked
    pad = event.DrawEvent("graph[hadElastic,unknown]");
    EXPECT_EQ(NumberOfPads(pad), 1u);
    const auto markers = Drawn<TMarker>(pad);
    EXPECT_EQ(markers.size(), 24u);
    const auto isProcessMarker = [](const TMarker* marker) { return marker->GetMarkerStyle() == 24; };
    EXPECT_EQ(std::count_if(markers.begin(), markers.end(), isProcessMarker), 3);
    legends = Drawn<TLegend>(pad);
    ASSERT_EQ(legends.size(), 3u);
    EXPECT_EQ(legends[0]->GetListOfPrimitives()->GetSize(), 5);

    // Bin size in brackets, also as binSize=<value>; print and empty options skipped
    for (const std::string option : {"hist[5]", "print::hist(colz)[binSize=5]"}) {
        pad = event.DrawEvent(option);
        EXPECT_EQ(NumberOfPads(pad), 1u) << option;
        EXPECT_DOUBLE_EQ(histogram(pad, "X")->GetXaxis()->GetBinWidth(1), 5) << option;
    }

    // An unknown option keeps its (empty) row
    pad = event.DrawEvent("unknown");
    EXPECT_EQ(NumberOfPads(pad), 1u);
    EXPECT_TRUE(Drawn<TH1>(pad).empty());
}

// What the 3D viewer draws (its TEve scene needs a display): the tracks with energy and length, nested
// under their parent, coloured by particle, and the hits grouped by process
TEST(Geant4EventViewer, Scene) {
    const std::string types = "processTypesMap: {eIoni: Electromagnetic, hadElastic: Hadronic}\n";
    TRestGeant4Metadata metadata("geant4Metadata", YAML::Load("seed: 1\n" + kTables + types));
    TRestGeant4Event event = MakeEvent();
    event.SetGeant4Metadata(&metadata);  // names of the particles and creator processes in the titles
    auto& data = event.fEventData;
    data.trackLengths = {1, 1, 1, 1};
    data.trackInitialEnergies = {100, 0.5, 100, 1e6};  // the argon recoil below 1 keV is not drawn
    const auto& physicsInfo = metadata.GetGeant4PhysicsInfo();
    // The colours of the event drawings (DrawEvent): gray, without a message, for the argon recoil
    EXPECT_EQ(event.GetTrack(0).GetParticleColor(), kCyan);
    EXPECT_EQ(event.GetTrack(1).GetParticleColor(), kGray);

    auto scene = TRestGeant4EventViewer::GetScene(event, physicsInfo, 0.1);
    ASSERT_EQ(scene.tracks.size(), 3u);
    const auto& neutron = scene.tracks[0];
    EXPECT_EQ(neutron.trackID, 1);
    EXPECT_EQ(neutron.parentID, 0);
    EXPECT_EQ(neutron.title.rfind("ID 1 | neutron | Created by Init | KE: ", 0), 0u) << neutron.title;
    EXPECT_EQ(neutron.color, kOrange);
    EXPECT_EQ(neutron.lineWidth, 1);  // log10(100 / 10)
    ASSERT_EQ(neutron.points.size(), 2u);
    EXPECT_NEAR(neutron.points[1].X(), 5.1, 1e-6);  // geometry units
    EXPECT_EQ(scene.tracks[1].trackID, 3);
    EXPECT_EQ(scene.tracks[1].parentID, 1);
    EXPECT_EQ(scene.tracks[1].color, kRed);
    EXPECT_EQ(scene.tracks[2].parentID, 3);
    EXPECT_EQ(scene.tracks[2].color, kGreen);
    EXPECT_EQ(scene.tracks[2].lineWidth, 5);  // log10(1e6 / 10)

    // Hits of the tracks drawn by process, in the order of their first hit
    ASSERT_EQ(scene.hits.size(), 3u);
    EXPECT_EQ(scene.hits[0].process, "Init");
    EXPECT_EQ(scene.hits[0].color, kWhite);
    EXPECT_EQ(scene.hits[1].process, "hadElastic");
    EXPECT_EQ(scene.hits[1].type, "Hadronic");
    EXPECT_EQ(scene.hits[1].color, kOrange);
    EXPECT_EQ(scene.hits[2].process, "eIoni");
    EXPECT_EQ(scene.hits[2].type, "Electromagnetic");
    EXPECT_EQ(scene.hits[2].color, kRed);
    EXPECT_EQ(scene.hits[2].points.size(), 4u);  // electron and gamma, not the argon recoil

    // Text at the origin of the first track, in mm
    EXPECT_EQ(scene.text, "Event ID: 12 | Primary origin: (50.00, 0.00, 0.00) mm");
    EXPECT_DOUBLE_EQ(scene.textPosition.X(), 50);

    // A track whose parent is not drawn (too short) goes to the top level
    data.trackLengths[2] = 0.05;
    scene = TRestGeant4EventViewer::GetScene(event, physicsInfo);
    ASSERT_EQ(scene.tracks.size(), 2u);
    EXPECT_EQ(scene.tracks[1].trackID, 4);
    EXPECT_EQ(scene.tracks[1].parentID, 0);
    EXPECT_NEAR(scene.tracks[0].points[1].X(), 51, 1e-6);

    EXPECT_EQ(TRestGeant4EventViewer::GetScene(TRestGeant4Event(), physicsInfo).text,
              "Event ID: 0 | No tracks found");
}

// ============================================================================
// Metadata, generator and physics lists
// ============================================================================

// Volumes of an assembly read from a file: the volume ID map has their Geant4 names
// (av_<assembly>_impr_<imprint>_<logical>_pv_<index>), the geometry the physvol names
TEST(Geant4GeometryInfo, AssemblyVolumeIDs) {
    TRestGeant4GeometryInfo info;
    info.InsertVolumeName(0, "av_1_impr_1_gasVolume_pv_0");
    info.InsertVolumeName(1, "av_1_impr_1_chamberBodyVolume_pv_2");
    info.InsertVolumeName(2, "shielding");
    EXPECT_EQ(info.GetVolumeIDsMatchingExpression("gasVolume"), std::set<int>({0}));
    EXPECT_EQ(info.GetVolumeIDsMatchingExpression("^gasVolume"), std::set<int>({0}));
    EXPECT_EQ(info.GetVolumeIDsMatchingExpression("Volume$"), std::set<int>({0, 1}));
    // Not an assembly name: only through the names of the geometry (none here)
    EXPECT_TRUE(info.GetVolumeIDsMatchingExpression("shielding").empty());
    EXPECT_TRUE(info.GetVolumeIDsMatchingExpression("^pv").empty());
}

TEST(Geant4Metadata, FromYAML) {
    const YAML::Node node = YAML::Load(
        "nEvents: 100\n"
        "seed: 17\n"
        "subEventTimeDelay: 100 us\n"
        "energyRangeStored: [0, 5 MeV]\n"
        "storeHadronicTargetInfo: true\n"
        "activeVolumes:\n"
        "  - {name: gas, maxStep: 1 mm, sensitive: true, chance: 0.5}\n"
        "  - {name: vessel}\n"
        "killVolumes: [shield]\n"
        "fullChainStopIsotopes: [Pb210]\n"
        "volumeNameMap: {0: gas, 1: vessel}\n"
        "particleNamesMap: {11: e-, 2112: neutron}\n"
        "processNamesMap: {0: Init, 4111: hadElastic}\n");
    TRestGeant4Metadata metadata("geant4Metadata", node);

    EXPECT_EQ(metadata.GetNumberOfEvents(), 100);
    EXPECT_EQ(metadata.GetSeed(), 17);
    EXPECT_DOUBLE_EQ(metadata.GetSubEventTimeDelay(), 100);
    EXPECT_DOUBLE_EQ(metadata.GetMinimumEnergyStored(), 0);
    EXPECT_DOUBLE_EQ(metadata.GetMaximumEnergyStored(), 5000);
    EXPECT_TRUE(metadata.GetStoreHadronicTargetInfo());
    EXPECT_DOUBLE_EQ(metadata.GetEquivalentNumberOfEvents(), 100);

    EXPECT_EQ(metadata.GetActiveVolumes(), (std::vector<std::string>{"gas", "vessel"}));
    EXPECT_TRUE(metadata.IsActiveVolume("vessel"));
    EXPECT_FALSE(metadata.IsActiveVolume("shield"));
    EXPECT_DOUBLE_EQ(metadata.GetStorageChance("gas"), 0.5);
    EXPECT_DOUBLE_EQ(metadata.GetStorageChance("vessel"), 1);
    EXPECT_DOUBLE_EQ(metadata.GetMaxStepSize("gas"), 1);
    EXPECT_EQ(metadata.GetActiveVolumeID("vessel"), 1);
    EXPECT_EQ(metadata.GetActiveVolumeID("shield"), -1);
    EXPECT_DOUBLE_EQ(metadata.GetStorageChance("shield"), 0);
    EXPECT_DOUBLE_EQ(metadata.GetMaxStepSize("shield"), 0);
    EXPECT_EQ(metadata.GetSensitiveVolumes(), (std::vector<std::string>{"gas"}));
    EXPECT_EQ(metadata.GetSensitiveVolumeExpressions(), (std::vector<std::string>{"gas"}));
    EXPECT_TRUE(metadata.IsKeepTracksVolume("vessel"));
    EXPECT_TRUE(metadata.IsKillVolume("shield"));
    EXPECT_TRUE(metadata.IsIsotopeFullChainStop("Pb210"));

    const auto& geometry = metadata.GetGeant4GeometryInfo();
    EXPECT_EQ(geometry.GetIDFromVolume("vessel"), 1);
    EXPECT_EQ(geometry.GetVolumeFromID(0), "gas");
    EXPECT_EQ(geometry.GetIDFromVolume("unknown"), -1);
    const auto& physics = metadata.GetGeant4PhysicsInfo();
    EXPECT_EQ(physics.GetParticleName(2112), "neutron");
    EXPECT_EQ(physics.GetParticleID("e-"), 11);
    // Particles not in the simulation: REST_Particles
    EXPECT_EQ(physics.GetParticleName(1000020040), "alpha");
    EXPECT_EQ(physics.GetParticleID("Ar40"), 1000180400);
    EXPECT_EQ(physics.GetParticleID("unknown"), -1);
    EXPECT_EQ(physics.GetProcessID("hadElastic"), 4111);
    EXPECT_EQ(physics.GetProcessID("Init"), 0);
    EXPECT_EQ(physics.GetProcessID("unknown"), -1);
    EXPECT_EQ(physics.GetAllParticles(), (std::set<std::string>{"e-", "neutron"}));

    // Processes sharing type and subtype: every name gives the ID, whatever the order in which they are
    // found, and the ID the first name in alphabetical order; stored with the metadata and read back
    TRestGeant4PhysicsInfo shared;
    for (const std::string name : {"hIoni", "muIoni", "eIoni"}) shared.InsertProcessName(2002, name, "EM");
    shared.InsertProcessName(2002, "hIoni", "other");  // already there: nothing changes
    for (const std::string name : {"eIoni", "hIoni", "muIoni"}) {
        EXPECT_EQ(shared.GetProcessID(name), 2002) << name;
        EXPECT_EQ(shared.GetProcessType(name), "EM") << name;
    }
    EXPECT_EQ(shared.GetProcessName(2002), "eIoni");
    EXPECT_EQ(shared.GetAllProcesses(), (std::set<std::string>{"eIoni", "hIoni", "muIoni"}));
    TRestGeant4Metadata stored("stored", YAML::Load("seed: 1\n"));
    stored.fGeant4PhysicsInfo = shared;
    stored.SyncMetadataMapsFromRuntime();
    EXPECT_EQ(stored.fProcessIDsMap.size(), 3u);
    TRestGeant4Metadata read("read", YAML::Load("seed: 1\nprocessNamesMap: {2002: eIoni}\n"
                                                "processIDsMap: {eIoni: 2002, hIoni: 2002, muIoni: 2002}\n"));
    EXPECT_EQ(read.GetGeant4PhysicsInfo().GetProcessID("muIoni"), 2002);
    EXPECT_EQ(read.GetGeant4PhysicsInfo().GetProcessName(2002), "eIoni");

    // An active volume updated in place, a new one added after the others
    metadata.SetActiveVolume("vessel", 0.25, 2);
    metadata.SetActiveVolume("window", 1);
    EXPECT_EQ(metadata.GetActiveVolumes(), (std::vector<std::string>{"gas", "vessel", "window"}));
    EXPECT_DOUBLE_EQ(metadata.GetStorageChance("vessel"), 0.25);
    EXPECT_DOUBLE_EQ(metadata.GetMaxStepSize("vessel"), 2);
    EXPECT_EQ(metadata.GetActiveVolumeID("window"), 2);
    EXPECT_TRUE(metadata.IsActiveVolume("window"));

    EXPECT_THROW(TRestGeant4Metadata("m", YAML::Load("{seed: 1, activeVolumes: [{name: gas, chance: 1.5}]}")),
                 std::runtime_error);
}

TEST(Geant4Metadata, PointGenerator) {
    const YAML::Node node = YAML::Load(
        "seed: 1\n"
        "generator:\n"
        "  type: point\n"
        "  position: [0, 0, -200 mm]\n"
        "  source:\n"
        "    particle: e-\n"
        "    angular: {type: flux, direction: [0, 0, 2]}\n"
        "    energy: {type: mono, energy: 30 keV}\n");
    TRestGeant4Metadata metadata("geant4Metadata", node);

    auto& generator = metadata.GetGeant4PrimaryGeneratorInfo();
    ASSERT_EQ(generator.GetNumberOfSources(), 1u);
    EXPECT_EQ(metadata.GetNumberOfSources(), 1);
    ASSERT_NE(generator.GetSpatialGenerator(), nullptr);
    EXPECT_EQ(generator.GetSpatialGenerator()->GetClassName(), "TRestGeant4SpatialGeneratorPoint");
    EXPECT_NEAR(generator.GetSpatialGenerator()->GetCenter().Z(), -200, 1e-9);
    EXPECT_FALSE(generator.IsCosmic());
    EXPECT_FALSE(generator.IsCRY());
    EXPECT_FALSE(generator.IsGdml());
    EXPECT_FALSE(generator.HasDecay0Sources());

    auto& source = generator.fSources[0];
    EXPECT_EQ(source.fParticleName, "e-");
    EXPECT_FALSE(source.IsDecay0());
    EXPECT_EQ(source.GetEnergyDistribution()->GetClassName(), "TRestGeant4EnergyDistributionMono");
    EXPECT_EQ(source.GetAngularDistribution()->GetClassName(), "TRestGeant4AngularDistributionFlux");

    generator.LoadDistributions();
    TRandom3 random(1);
    const XYZVector origin = generator.GetSpatialGenerator()->GetCenter();
    const auto particles = source.Generate(random, origin, origin, false);
    ASSERT_EQ(particles.size(), 1u);
    EXPECT_EQ(particles[0].GetParticleName(), "e-");
    EXPECT_DOUBLE_EQ(particles[0].GetEnergy(), 30);
    EXPECT_NEAR(particles[0].GetDirection().Z(), 1, 1e-12);
    EXPECT_NEAR(particles[0].GetOrigin().Z(), -200, 1e-12);

    // The primaries of an event depend only on the seed and the event ID (SeedEvent): two generators
    // (threads) give the same event whatever they generated before; another event or seed, others
    TRestGeant4Metadata box("geant4Metadata",
                            YAML::Load("seed: 1\n"
                                       "generator:\n"
                                       "  type: volume\n"
                                       "  shape: box\n"
                                       "  size: [10 mm, 10 mm, 10 mm]\n"
                                       "  source:\n"
                                       "    particle: gamma\n"
                                       "    angular: {type: isotropic}\n"
                                       "    energy: {type: flat, range: [1 keV, 2 keV]}\n"));
    auto& boxInfo = box.GetGeant4PrimaryGeneratorInfo();
    boxInfo.LoadDistributions();
    TRestGeant4PrimaryGenerator first(boxInfo, 1), second(boxInfo, 1), otherSeed(boxInfo, 2);
    const auto event = [](TRestGeant4PrimaryGenerator& generator, int eventID) {
        generator.SeedEvent(eventID);
        return generator.Generate().at(0);
    };
    const auto a = event(first, 3);
    event(first, 4);
    const auto b = event(second, 3);
    EXPECT_DOUBLE_EQ(a.GetEnergy(), b.GetEnergy());
    EXPECT_DOUBLE_EQ((a.GetOrigin() - b.GetOrigin()).R(), 0);
    EXPECT_DOUBLE_EQ((a.GetDirection() - b.GetDirection()).R(), 0);
    EXPECT_NE(a.GetEnergy(), event(first, 5).GetEnergy());
    EXPECT_NE(a.GetEnergy(), event(otherSeed, 3).GetEnergy());
}

namespace {
/// The seeds given to the FakeCRYEngine (SetSeed)
std::vector<long> gFakeCRYSeeds;

/// A CRY engine for the tests (no CRY): a muon per shower at (100, 0, 0) mm going down, 1 s per shower
class FakeCRYEngine : public TRestGeant4CRYEngine {
   public:
    std::vector<TRestGeant4ParticleState> Generate() override {
        fShowers++;
        TRestGeant4ParticleState muon;
        muon.SetParticleName("mu-");
        muon.SetEnergy(1e6);
        muon.SetOrigin({100, 0, 0});
        muon.SetDirection({0, 0, -1});
        return {muon};
    }
    double GetTimeSimulated() const override { return fShowers * 1e6; }
    void SetSeed(long seed) override { gFakeCRYSeeds.push_back(seed); }

   private:
    int fShowers = 0;
};

/// A CRY engine for the tests: 1 s per shower; the even showers (0, 2...) a muon at (100, 0, 0) mm and an
/// electron at (5 m, 0, 0) going down, the odd ones a muon at (5 m, 0, 0) going down
class FakeCRYShowersEngine : public TRestGeant4CRYEngine {
   public:
    std::vector<TRestGeant4ParticleState> Generate() override {
        auto particle = [](const std::string& name, double x) {
            TRestGeant4ParticleState state;
            state.SetParticleName(name);
            state.SetEnergy(1e6);
            state.SetOrigin({x, 0, 0});
            state.SetDirection({0, 0, -1});
            return state;
        };
        const bool even = fShowers++ % 2 == 0;
        if (even) return {particle("mu-", 100), particle("e-", 5000)};
        return {particle("mu-", 5000)};
    }
    double GetTimeSimulated() const override { return fShowers * 1e6; }
    void SetSeed(long) override {}

   private:
    int fShowers = 0;
};
}  // namespace

TEST(Geant4Metadata, CRYGenerator) {
    // The options of CRY in their own section of the manager, linked to the cry generator
    const std::string metadataSection =
        "geant4Metadata:\n"
        "  class: TRestGeant4Metadata\n"
        "  seed: 5\n"
        "  generator:\n"
        "    type: cry\n"
        "    position: [0, 1 m, 0]\n"
        "    verticalAxis: [0, 1, 0]\n";
    const std::string crySection =
        "cry:\n"
        "  class: TRestGeant4CRY\n"
        "  subBoxLength: 2 m\n"
        "  latitude: 42\n"
        "  maxExposureTime: 3 s\n";
    TRestGeant4Manager manager("g4Manager", YAML::Load(metadataSection + crySection));
    ASSERT_NE(manager.GetGeant4Metadata(), nullptr);
    ASSERT_NE(manager.GetCRY(), nullptr);
    TRestGeant4Metadata& metadata = *manager.GetGeant4Metadata();
    auto& info = metadata.GetGeant4PrimaryGeneratorInfo();
    EXPECT_TRUE(info.IsCRY());
    EXPECT_EQ(metadata.GetNumberOfSources(), 0);

    // The CRY square, from y = 1 m (verticalAxis +Y)
    const auto corners = info.GetCRYPlaneCorners();
    ASSERT_EQ(corners.size(), 4u);
    for (const auto& corner : corners) {
        EXPECT_NEAR(corner.Y(), 1000, 1e-9);
        EXPECT_NEAR(std::abs(corner.X()), 1000, 1e-9);
        EXPECT_NEAR(std::abs(corner.Z()), 1000, 1e-9);
    }

    // Without engine (restG4 without CRY): an error
    TRestGeant4SpatialGeneratorCRY::SetEngineFactory(nullptr);
    EXPECT_FALSE(TRestGeant4SpatialGeneratorCRY::HasEngine());
    EXPECT_THROW(info.LoadDistributions(metadata.GetSeed()), std::runtime_error);

    std::string setup;
    std::vector<long> seeds;
    TRestGeant4SpatialGeneratorCRY::SetEngineFactory([&](const std::string& s, long engineSeed) {
        setup = s;
        seeds.push_back(engineSeed);
        return std::unique_ptr<TRestGeant4CRYEngine>(std::make_unique<FakeCRYEngine>());
    });
    EXPECT_TRUE(TRestGeant4SpatialGeneratorCRY::HasEngine());
    info.LoadDistributions(metadata.GetSeed());
    EXPECT_TRUE(seeds.empty());  // each generator (thread) creates its CRY at its first shower

    // Two generators (threads), each with its own CRY (seeds 5 and 6) and the exposure of both: the CRY +Z
    // is +Y, the plane at y = 1 m. The seed of an event (SeedEvent) re-seeds the CRY of the generator once
    TRestGeant4PrimaryGenerator first(info, 1), second(info, 2);
    gFakeCRYSeeds.clear();
    first.SeedEvent(7);
    for (auto* generator : {&first, &second, &first}) {
        const auto particles = generator->Generate();
        ASSERT_EQ(particles.size(), 1u);
        EXPECT_EQ(particles[0].GetParticleName(), "mu-");
        EXPECT_NEAR(particles[0].GetOrigin().X(), 100, 1e-9);
        EXPECT_NEAR(particles[0].GetOrigin().Y(), 1000, 1e-9);
        EXPECT_NEAR(particles[0].GetOrigin().Z(), 0, 1e-9);
        EXPECT_NEAR(particles[0].GetDirection().Y(), -1, 1e-12);
    }
    EXPECT_EQ(seeds, (std::vector<long>{5, 6}));
    EXPECT_EQ(gFakeCRYSeeds, (std::vector<long>{static_cast<long>(TRestEvent::EventSeed(1, 7, 0, "CRY"))}));
    EXPECT_NE(setup.find("latitude 42"), std::string::npos);
    EXPECT_NE(setup.find("subboxLength 2"), std::string::npos);
    // maxExposureTime (3 s: 2 of the first CRY and 1 of the second) reached: no more showers
    EXPECT_TRUE(second.Generate().empty());
    EXPECT_TRUE(first.Generate().empty());

    info.UpdateCRYExposure();
    EXPECT_EQ(metadata.GetCRYShowersUsed(), 3);
    EXPECT_NEAR(metadata.GetCRYExposureTime(), 3e6, 1e-6);
    TRestGeant4SpatialGeneratorCRY::SetEngineFactory(nullptr);

    // The cry generator needs the CRY section; with another generator the section is not used
    EXPECT_THROW(TRestGeant4Manager("g4Manager", YAML::Load(metadataSection)), std::runtime_error);
    const std::string pointSection =
        "geant4Metadata:\n"
        "  class: TRestGeant4Metadata\n"
        "  generator:\n"
        "    type: point\n"
        "    source: {particle: gamma, angular: {type: flux}, energy: {type: mono, energy: 1}}\n";
    const TRestGeant4Manager pointManager("g4Manager", YAML::Load(pointSection + crySection));
    EXPECT_EQ(pointManager.GetCRY(), nullptr);
    // Two sections of a class kept by the manager: an error (the second would replace the first)
    const std::string secondSection =
        "other:\n"
        "  class: TRestGeant4Metadata\n"
        "  generator:\n"
        "    type: point\n"
        "    source: {particle: gamma, angular: {type: flux}, energy: {type: mono, energy: 1}}\n";
    EXPECT_THROW(TRestGeant4Manager("g4Manager", YAML::Load(pointSection + secondSection)),
                 std::runtime_error);

    // Only some particles: CRY returns only them
    const TRestGeant4CRY muons("cry", YAML::Load("{subBoxLength: 1 m, particles: [muons, neutrons]}"));
    EXPECT_TRUE(muons.Returns("muons"));
    EXPECT_TRUE(muons.Returns("neutrons"));
    EXPECT_FALSE(muons.Returns("gammas"));
    EXPECT_NE(muons.GetCRYSetup().find("returnMuons 1 returnPions 0"), std::string::npos);
    EXPECT_TRUE(manager.GetCRY()->Returns("electrons"));  // all by default
    // subBoxLength is needed, the particles known, the altitude one of the CRY tables
    EXPECT_THROW(TRestGeant4CRY("cry", YAML::Load("{latitude: 42}")), std::runtime_error);
    EXPECT_THROW(TRestGeant4CRY("cry", YAML::Load("{subBoxLength: 1 m, particles: [muon]}")),
                 std::runtime_error);
    EXPECT_THROW(TRestGeant4CRY("cry", YAML::Load("{subBoxLength: 1 m, altitude: 5 m}")), std::runtime_error);
}

TEST(Geant4Metadata, CRYGeneratorWorld) {
    // The CRY square (10 m, at y = 1 m) larger than the world (1 m, half size 500 mm): only the particles
    // crossing the world, from where they enter it; the showers without any are skipped
    const std::string config =
        "geant4Metadata:\n"
        "  class: TRestGeant4Metadata\n"
        "  seed: 5\n"
        "  generator: {type: cry, position: [0, 1 m, 0], verticalAxis: [0, 1, 0]}\n"
        "cry: {class: TRestGeant4CRY, subBoxLength: 10 m, maxExposureTime: 3 s}\n";
    TRestGeant4Manager manager("g4Manager", YAML::Load(config));
    ASSERT_NE(manager.GetGeant4Metadata(), nullptr);
    TRestGeant4Metadata& metadata = *manager.GetGeant4Metadata();
    auto& info = metadata.GetGeant4PrimaryGeneratorInfo();
    info.SetCRYWorld({500, 500, 500});
    TRestGeant4SpatialGeneratorCRY::SetEngineFactory([](const std::string&, long) {
        return std::unique_ptr<TRestGeant4CRYEngine>(std::make_unique<FakeCRYShowersEngine>());
    });
    info.LoadDistributions(metadata.GetSeed());
    TRestGeant4PrimaryGenerator generator(info, 1);

    // The muon from (100, 1000, 0) mm enters the world at y = 500 mm (1 um inside it), 500 mm later
    const double mass = 105658.3755, kinetic = 1e6;
    const double beta = std::sqrt(kinetic * (kinetic + 2 * mass)) / (kinetic + mass);
    for (int i = 0; i < 2; i++) {
        const auto particles = generator.Generate();
        ASSERT_EQ(particles.size(), 1u);  // the electron at x = 5 m misses the world
        EXPECT_EQ(particles[0].GetParticleName(), "mu-");
        EXPECT_NEAR(particles[0].GetOrigin().X(), 100, 1e-9);
        EXPECT_NEAR(particles[0].GetOrigin().Y(), 500 - 1e-3, 1e-9);
        EXPECT_NEAR(particles[0].GetTime(), (500 + 1e-3) / (beta * 299792.458), 1e-12);
    }
    // The odd shower between them was skipped: three showers, 3 s, the end of the exposure
    EXPECT_TRUE(generator.Generate().empty());
    info.UpdateCRYExposure();
    EXPECT_EQ(metadata.GetCRYShowersUsed(), 3);
    EXPECT_NEAR(metadata.GetCRYExposureTime(), 3e6, 1e-6);
    EXPECT_NEAR(metadata.GetEquivalentExposureTime(), 3e6, 1e-6);
    TRestGeant4SpatialGeneratorCRY::SetEngineFactory(nullptr);
}

TEST(Geant4Metadata, GeneratorErrors) {
    const std::string source =
        "source: {particle: gamma, angular: {type: flux}, energy: {type: mono, energy: 1}}";
    EXPECT_NO_THROW(
        TRestGeant4PrimaryGeneratorInfo("generator", YAML::Load("{type: point, " + source + "}")));
    // No source, unknown type, a source without energy, a volume without shape
    EXPECT_THROW(TRestGeant4PrimaryGeneratorInfo("generator", YAML::Load("{type: point}")),
                 std::runtime_error);
    EXPECT_THROW(TRestGeant4PrimaryGeneratorInfo("generator", YAML::Load("{type: unknown, " + source + "}")),
                 std::runtime_error);
    EXPECT_THROW(
        TRestGeant4PrimaryGeneratorInfo(
            "generator", YAML::Load("{type: point, source: {particle: gamma, angular: {type: flux}}}")),
        std::runtime_error);
    EXPECT_THROW(TRestGeant4PrimaryGeneratorInfo("generator", YAML::Load("{type: volume, " + source + "}")),
                 std::runtime_error);
}

TEST(Geant4Generator, VolumeShapesAndEnergy) {
    TRandom3 random(3);
    auto box = TRestGeant4SpatialGenerator::Create(
        "generator",
        YAML::Load("{type: volume, shape: box, size: [10 mm, 2 mm, 4 mm], position: [1, 2, 3]}"));
    ASSERT_NE(box, nullptr);
    EXPECT_NEAR((box->GetCenter() - XYZVector(1, 2, 3)).R(), 0, 1e-12);
    for (int i = 0; i < 1000; i++) {
        const auto p = box->Sample(random);
        EXPECT_LE(std::abs(p.X() - 1), 5 + 1e-9);
        EXPECT_LE(std::abs(p.Y() - 2), 1 + 1e-9);
        EXPECT_LE(std::abs(p.Z() - 3), 2 + 1e-9);
    }

    // Rotated 90 deg around Z: the long side along Y
    auto rotated = TRestGeant4SpatialGenerator::Create(
        "generator",
        YAML::Load(
            "{type: volume, shape: box, size: [10, 2, 4], rotationAxis: [0, 0, 1], rotationValue: 90 deg}"));
    double maxX = 0, maxY = 0;
    for (int i = 0; i < 1000; i++) {
        const auto p = rotated->Sample(random);
        maxX = std::max(maxX, std::abs(p.X()));
        maxY = std::max(maxY, std::abs(p.Y()));
    }
    EXPECT_LE(maxX, 1 + 1e-9);
    EXPECT_GT(maxY, 4);
    EXPECT_LE(maxY, 5 + 1e-9);

    auto sphere = TRestGeant4SpatialGenerator::Create(
        "generator", YAML::Load("{type: surface, shape: sphere, size: [7, 0, 0]}"));
    for (int i = 0; i < 100; i++) EXPECT_NEAR(sphere->Sample(random).R(), 7, 1e-9);

    EXPECT_THROW(TRestGeant4SpatialGenerator::Create("generator", YAML::Load("{type: volume}")),
                 std::runtime_error);
    EXPECT_THROW(TRestGeant4SpatialGenerator::Create("generator", YAML::Load("{position: [0, 0, 0]}")),
                 std::runtime_error);

    // Flat energy in a range given with units
    auto flat =
        TRestGeant4EnergyDistribution::Create("energy", YAML::Load("{type: Flat, range: [1 MeV, 2 MeV]}"));
    EXPECT_EQ(flat->GetClassName(), "TRestGeant4EnergyDistributionFlat");
    double sum = 0;
    const int n = 2000;
    for (int i = 0; i < n; i++) {
        const double energy = flat->Sample(random);
        EXPECT_GE(energy, 1000);
        EXPECT_LE(energy, 2000);
        sum += energy;
    }
    EXPECT_NEAR(sum / n, 1500, 25);
    EXPECT_THROW(TRestGeant4EnergyDistribution::Create("energy", YAML::Load("{type: unknown}")),
                 std::runtime_error);
}

// The surfaces other than the sphere against their distributions (uniform in area) and their flux areas;
// the origin of the cosmic generator, a uniform point of the disk normal to the direction moved back to the
// sphere of the radius
TEST(Geant4Generator, SurfaceShapesAndCosmicDisk) {
    TRandom3 random(5);
    constexpr int n = 20000;
    const auto surface = [](const std::string& config) {
        auto generator = TRestGeant4SpatialGenerator::Create("generator", YAML::Load(config));
        auto* shape = dynamic_cast<TRestGeant4SpatialGeneratorSurface*>(generator.release());
        EXPECT_NE(shape, nullptr) << config;
        return std::unique_ptr<TRestGeant4SpatialGeneratorSurface>(shape);
    };

    // Lateral surface of a cylinder (radius 3 mm, length 8 mm, axis Z) centred at (1, 0, 0): z uniform in
    // the length, the azimuth uniform
    const auto cylinder = surface("{type: surface, shape: cylinder, size: [3, 8, 0], position: [1, 0, 0]}");
    ASSERT_NE(cylinder, nullptr);
    double z2 = 0, cosine = 0, upper = 0;
    for (int i = 0; i < n; i++) {
        const auto p = cylinder->Sample(random);
        EXPECT_NEAR(std::hypot(p.X() - 1, p.Y()), 3, 1e-9);
        EXPECT_LE(std::abs(p.Z()), 4 + 1e-9);
        z2 += p.Z() * p.Z() / n;
        cosine += (p.X() - 1) / 3 / n;
        if (p.Z() > 0) upper += 1.0 / n;
    }
    EXPECT_NEAR(z2, 64.0 / 12, 0.15);
    EXPECT_NEAR(cosine, 0, 0.025);
    EXPECT_NEAR(upper, 0.5, 0.02);
    EXPECT_NEAR(cylinder->GetFluxSurfaceCm2(), 2 * M_PI * 3 * 8 * 0.01, 1e-12);

    // Circle (radius 5 mm, XY plane): the square of the radius uniform
    const auto circle = surface("{type: surface, shape: circle, size: [5, 0, 0]}");
    ASSERT_NE(circle, nullptr);
    double rho2 = 0, inner = 0;
    for (int i = 0; i < n; i++) {
        const auto p = circle->Sample(random);
        EXPECT_DOUBLE_EQ(p.Z(), 0);
        EXPECT_LE(p.Rho(), 5 + 1e-9);
        rho2 += p.Perp2() / n;
        if (p.Rho() < 2.5) inner += 1.0 / n;
    }
    EXPECT_NEAR(rho2, 12.5, 0.25);
    EXPECT_NEAR(inner, 0.25, 0.02);
    EXPECT_NEAR(circle->GetFluxSurfaceCm2(), M_PI * 25 * 0.01, 1e-12);

    // Wall (4 mm x 10 mm, XY plane): each side uniform
    const auto wall = surface("{type: surface, shape: wall, size: [4, 10, 0]}");
    ASSERT_NE(wall, nullptr);
    double x2 = 0, y2 = 0;
    for (int i = 0; i < n; i++) {
        const auto p = wall->Sample(random);
        EXPECT_DOUBLE_EQ(p.Z(), 0);
        EXPECT_LE(std::abs(p.X()), 2 + 1e-9);
        EXPECT_LE(std::abs(p.Y()), 5 + 1e-9);
        x2 += p.X() * p.X() / n;
        y2 += p.Y() * p.Y() / n;
    }
    EXPECT_NEAR(x2, 16.0 / 12, 0.04);
    EXPECT_NEAR(y2, 100.0 / 12, 0.25);
    EXPECT_NEAR(wall->GetFluxSurfaceCm2(), 40 * 0.01, 1e-12);
    const auto sphere = surface("{type: surface, shape: sphere, size: [7, 0, 0]}");
    ASSERT_NE(sphere, nullptr);
    EXPECT_NEAR(sphere->GetFluxSurfaceCm2(), M_PI * 49 * 0.01, 1e-12);

    // Cosmic: on the sphere of radius 50 mm, before the disk (opposite to the direction), the point where
    // the particle crosses the disk uniform on it; directions far from and close to Z (the two references
    // of the vectors normal to the direction)
    auto generator =
        TRestGeant4SpatialGenerator::Create("generator", YAML::Load("{type: cosmic, radius: 50}"));
    const auto* cosmic = dynamic_cast<const TRestGeant4SpatialGeneratorCosmic*>(generator.get());
    ASSERT_NE(cosmic, nullptr);
    EXPECT_THROW(generator->Sample(random), std::runtime_error);
    for (const XYZVector& direction : {XYZVector(1, 2, -3).Unit(), XYZVector(0, 0, -1)}) {
        double q2 = 0, central = 0;
        XYZVector mean;
        for (int i = 0; i < n; i++) {
            const auto p = cosmic->SampleFromDirection(random, direction);
            EXPECT_NEAR(p.R(), 50, 1e-9);
            EXPECT_LE(p.Dot(direction), 1e-9);
            const XYZVector onDisk = p - p.Dot(direction) * direction;
            q2 += onDisk.Mag2() / n;
            mean += onDisk / n;
            if (onDisk.R() < 25) central += 1.0 / n;
        }
        EXPECT_NEAR(q2, 1250, 25) << direction;
        EXPECT_LT(mean.R(), 1) << direction;
        EXPECT_NEAR(central, 0.25, 0.02) << direction;
    }
    auto noRadius = TRestGeant4SpatialGenerator::Create("generator", YAML::Load("{type: cosmic}"));
    EXPECT_THROW(dynamic_cast<const TRestGeant4SpatialGeneratorCosmic&>(*noRadius).SampleFromDirection(
                     random, XYZVector(0, 0, -1)),
                 std::runtime_error);
}

// formula2 (CosmicMuons): the flux is the integral of the formula in the ranges, and the energies and zenith
// angles sampled follow the joint distribution (computed here on a fine grid)
TEST(Geant4Generator, JointFormula) {
    TRestGeant4ParticleSource source(
        "source",
        YAML::Load("{particle: mu-, energy: {type: formula2, formula: CosmicMuons, range: [1 GeV, 3 GeV],"
                   " formulaNPoints: 200}, angular: {type: formula2, direction: [0, 0, -1],"
                   " range: [0, 60 deg], formulaNPoints: 120}}"));
    ASSERT_NO_THROW(source.LoadDistributions());

    // The formula on a midpoint grid: integral, mean energy, region E < 1.5 GeV and zenith < 30 deg, mean
    // energy below and above 30 deg
    const TF2 formula = TRestGeant4PrimaryGeneratorTypes::EnergyAndAngularDistributionFormulasToRootFormula(
        TRestGeant4PrimaryGeneratorTypes::EnergyAndAngularDistributionFormulas::COSMIC_MUONS);
    const int nx = 2000, ny = 600;
    const double xMin = 1e6, xMax = 3e6, yMax = M_PI / 3, dx = (xMax - xMin) / nx, dy = yMax / ny;
    double integral = 0, energySum = 0, region = 0;
    double lowWeight = 0, lowEnergy = 0, highWeight = 0, highEnergy = 0;
    for (int i = 0; i < nx; i++) {
        const double x = xMin + (i + 0.5) * dx;
        for (int j = 0; j < ny; j++) {
            const double y = (j + 0.5) * dy;
            const double w = formula.Eval(x, y) * dx * dy;
            integral += w;
            energySum += w * x;
            const bool low = y < M_PI / 6;
            if (low && x < 1.5e6) region += w;
            (low ? lowWeight : highWeight) += w;
            (low ? lowEnergy : highEnergy) += w * x;
        }
    }
    EXPECT_NEAR(source.GetFlux() / integral, 1, 1e-5);

    TRandom3 random(11);
    constexpr int n = 20000;
    const XYZVector origin(0, 0, 0);
    double meanEnergy = 0, inRegion = 0, lowCount = 0, lowSum = 0, highCount = 0, highSum = 0;
    for (int i = 0; i < n; i++) {
        const auto particles = source.Generate(random, origin, origin, false);
        ASSERT_EQ(particles.size(), 1u);
        const double energy = particles[0].GetEnergy();
        const double zenith = std::acos(-particles[0].GetDirection().Z());
        ASSERT_GE(energy, xMin);
        ASSERT_LE(energy, xMax);
        ASSERT_LE(zenith, yMax + 1e-9);
        meanEnergy += energy / n;
        if (zenith < M_PI / 6) {
            lowCount++;
            lowSum += energy;
            if (energy < 1.5e6) inRegion += 1.0 / n;
        } else {
            highCount++;
            highSum += energy;
        }
    }
    // Statistical tolerances: the energy spread is about 0.55 GeV
    EXPECT_NEAR(meanEnergy, energySum / integral, 2e4);
    EXPECT_NEAR(inRegion, region / integral, 0.02);
    EXPECT_NEAR(lowCount / n, lowWeight / integral, 0.02);
    EXPECT_NEAR(lowSum / lowCount, lowEnergy / lowWeight, 3e4);
    EXPECT_NEAR(highSum / highCount, highEnergy / highWeight, 3e4);

    // A range outside the one of the formula (energies from 200 MeV)
    TRestGeant4ParticleSource outside(
        "source", YAML::Load("{particle: mu-, energy: {type: formula2, formula: CosmicMuons,"
                             " range: [1 keV, 10 keV]}, angular: {type: formula2, direction: [0, 0, -1]}}"));
    EXPECT_THROW(outside.LoadDistributions(), std::runtime_error);
}

// Decay0 files in both formats (bxdecay0 and the old one of Decay0): the particles of the Geant3 IDs, the
// kinetic energies from the momenta, the events chosen at random; files without header, with less events or
// truncated, and an ID not supported, are errors
TEST(Geant4Generator, Decay0Files) {
    namespace fs = std::filesystem;
    const fs::path directory = fs::path(TESTS_WORK_DIR) / "restGeant4Decay0";
    fs::create_directories(directory);
    const auto write = [&](const std::string& name, const std::string& text) {
        const std::string fileName = (directory / name).string();
        std::ofstream(fileName) << text;
        return fileName;
    };
    const auto load = [](const std::string& fileName) {
        auto source =
            std::make_unique<TRestGeant4ParticleSource>("source", YAML::Load("{use: '" + fileName + "'}"));
        source->LoadDistributions();
        return source;
    };
    // The events of a source by their number of particles (all of them differ)
    const auto events = [](TRestGeant4ParticleSource& source) {
        TRandom3 random(2);
        std::map<size_t, std::vector<TRestGeant4ParticleState>> found;
        const XYZVector origin(1, 2, 3);
        for (int i = 0; i < 200; i++) {
            const auto particles = source.Generate(random, origin, origin, false);
            for (const auto& particle : particles) EXPECT_NEAR((particle.GetOrigin() - origin).R(), 0, 1e-12);
            found[particles.size()] = particles;
        }
        return found;
    };
    const auto kinetic = [](double momentum, double mass) {
        return 1000 * (std::sqrt(momentum * momentum + mass * mass) - mass);
    };

    const std::string bxdecay0 =
        "#!bxdecay0 1.0.0\n#@nevents=2\n"
        "@event_start\n0 0 Bi214\n2\n"
        "3 0 0 0 1 e-\n"
        "1 0.5 0.3 0 0 gamma\n"
        "@event_stop\n"
        "@event_start\n1 0 Bi214\n1\n"
        "1 0 0 0.1 0 gamma\n"
        "@event_stop\n";
    const auto newFormat = load(write("bxdecay0.d0t", bxdecay0));
    auto found = events(*newFormat);
    ASSERT_EQ(found.size(), 2u);
    ASSERT_EQ(found[2].size(), 2u);
    EXPECT_EQ(found[2][0].GetParticleName(), "e-");
    EXPECT_EQ(found[2][0].GetParticleCharge(), -1);
    EXPECT_NEAR(found[2][0].GetEnergy(), kinetic(1, 0.511), 1e-9);
    EXPECT_NEAR(found[2][0].GetDirection().Z(), 1, 1e-12);
    EXPECT_EQ(found[2][1].GetParticleName(), "gamma");
    EXPECT_NEAR(found[2][1].GetEnergy(), 300, 1e-9);
    EXPECT_NEAR(found[2][1].GetDirection().X(), 1, 1e-12);
    EXPECT_NEAR(found[1][0].GetEnergy(), 100, 1e-9);

    // Old format: event number, time, number of particles; per particle ID, momentum (MeV/c) and time
    const std::string old =
        " Decay0 header\n First event and full number of events:\n 0 2\n"
        " 0 0.0 2\n 3 0.0 0.0 1.0 0.0\n 1 0.3 0.0 0.0 0.0\n"
        " 1 0.0 5\n 2 0.0 1.0 0.0 0.0\n 5 0.0 0.0 200 0.0\n 6 0.0 0.0 -200 0.0\n"
        " 14 100 0 0 0.0\n 47 0 100 0 0.0\n";
    const auto oldFormat = load(write("old.dat", old));
    found = events(*oldFormat);
    ASSERT_EQ(found.size(), 2u);
    ASSERT_EQ(found[2].size(), 2u);
    EXPECT_EQ(found[2][0].GetParticleName(), "e-");
    EXPECT_NEAR(found[2][0].GetEnergy(), kinetic(1, 0.511), 1e-9);
    EXPECT_NEAR(found[2][1].GetEnergy(), 300, 1e-9);
    ASSERT_EQ(found[5].size(), 5u);
    const std::vector<std::tuple<std::string, int, double>> expected = {{"e+", 1, kinetic(1, 0.511)},
                                                                        {"mu+", 1, kinetic(200, 105.658)},
                                                                        {"mu-", -1, kinetic(200, 105.658)},
                                                                        {"proton", 1, kinetic(100, 938.272)},
                                                                        {"alpha", 2, kinetic(100, 3727.379)}};
    for (size_t i = 0; i < expected.size(); i++) {
        const auto& [name, charge, energy] = expected[i];
        EXPECT_EQ(found[5][i].GetParticleName(), name);
        EXPECT_EQ(found[5][i].GetParticleCharge(), charge) << name;
        EXPECT_NEAR(found[5][i].GetEnergy(), energy, 1e-9) << name;
    }
    EXPECT_NEAR(found[5][2].GetDirection().Z(), -1, 1e-12);

    // Errors: no file, no header, an ID not supported (4, a neutrino), less events than in the header; a
    // file cut before a particle, in its momentum or in the name of its last particle (they were read as a
    // particle of ID 0, an alpha without momentum, or accepted)
    EXPECT_THROW(load((directory / "missing.dat").string()), std::runtime_error);
    EXPECT_THROW(load(write("noHeader.dat", " 0 0.0 1\n 1 0.3 0.0 0.0 0.0\n")), std::runtime_error);
    EXPECT_THROW(load(write("neutrino.dat",
                            " First event and full number of events:\n 0 1\n"
                            " 0 0.0 1\n 4 0.3 0.0 0.0 0.0\n")),
                 std::runtime_error);
    EXPECT_THROW(load(write("lessEvents.d0t", bxdecay0.substr(0, bxdecay0.find("@event_start\n1")))),
                 std::runtime_error);
    for (const auto& [name, text] : std::vector<std::pair<std::string, std::string>>{
             {"cutParticles.dat", old.substr(0, old.find(" 2 0.0 1.0"))},
             {"cutMomentum.dat", old.substr(0, old.find(" 47 0") + 5)},
             {"cutMomentum.d0t", bxdecay0.substr(0, bxdecay0.find("3 0 0 0 1") + 5)},
             {"cutName.d0t", bxdecay0.substr(0, bxdecay0.rfind("gamma"))}}) {
        try {
            load(write(name, text));
            ADD_FAILURE() << name << " read";
        } catch (const std::runtime_error& error) {
            EXPECT_NE(std::string(error.what()).find("truncated"), std::string::npos)
                << name << ": " << error.what();
        }
    }
}

// A histogram file relative to the directory of the first LoadDistributions (restG4: that of the
// configuration) is found by the clones (the generator of each thread) loaded from another directory, and
// loading it keeps the current ROOT directory
TEST(Geant4Generator, HistogramFileOfClones) {
    namespace fs = std::filesystem;
    const fs::path launchDirectory = fs::current_path();
    const fs::path configDirectory = fs::path(TESTS_WORK_DIR) / "restGeant4HistogramFileOfClones";
    fs::create_directories(configDirectory);
    {
        TFile file((configDirectory / "spectrum.root").string().c_str(), "RECREATE");
        TH1D spectrum("spectrum", "Spectrum;Energy (keV)", 10, 0, 10);
        spectrum.SetBinContent(6, 1);  // 5 to 6 keV
        spectrum.Write();
    }

    fs::current_path(configDirectory);
    TRestGeant4ParticleSource source(
        "source", YAML::Load("{particle: gamma, angular: {type: isotropic},"
                             " energy: {type: TH1D, filename: spectrum.root, nameInFile: spectrum}}"));
    EXPECT_NO_THROW(source.LoadDistributions());
    fs::current_path(launchDirectory);
    // Stored by the field of the distribution as an absolute path
    const fs::path stored = source.GetYAMLNode()["energy"]["filename"].as<std::string>();
    EXPECT_TRUE(stored.is_absolute());
    EXPECT_TRUE(fs::equivalent(stored, configDirectory / "spectrum.root"));

    // The current directory (restG4: its output file, where the geometry is written) is kept
    TFile output((configDirectory / "output.root").string().c_str(), "RECREATE");
    output.cd();
    auto clone = source.Clone();
    EXPECT_NO_THROW(clone.LoadDistributions());
    const TDirectory* current = gDirectory;
    EXPECT_EQ(current, static_cast<TDirectory*>(&output));
    output.Close();
    TRandom3 random(4);
    const auto particles = clone.Generate(random, {0, 0, 0}, {0, 0, 0}, false);
    ASSERT_EQ(particles.size(), 1u);
    EXPECT_GE(particles[0].GetEnergy(), 5);
    EXPECT_LE(particles[0].GetEnergy(), 6);
    fs::remove_all(configDirectory);
}

TEST(Geant4PhysicsLists, ListsOptionsAndCuts) {
    const YAML::Node node = YAML::Load(
        "cutForGamma: 1 mm\n"
        "cutForElectron: 2 cm\n"
        "maxEnergyRangeProductionCuts: 1 GeV\n"
        "physicsList:\n"
        "  - name: G4EmLivermorePhysics\n"
        "    option:\n"
        "      - {name: pixe, value: \"true\"}\n"
        "  - name: G4DecayPhysics\n");
    TRestGeant4PhysicsLists lists("physics", node);

    EXPECT_DOUBLE_EQ(lists.GetCutForGamma(), 1);
    EXPECT_DOUBLE_EQ(lists.GetCutForElectron(), 20);
    EXPECT_DOUBLE_EQ(lists.GetCutForPositron(), 1);  // default
    EXPECT_DOUBLE_EQ(lists.GetMaximumEnergyProductionCuts(), 1e6);

    ASSERT_EQ(lists.fPhysicsLists.size(), 2u);
    EXPECT_EQ(lists.FindPhysicsList("G4DecayPhysics"), 1);
    EXPECT_EQ(lists.FindPhysicsList("G4EmPenelopePhysics"), -1);  // valid, not used
    EXPECT_TRUE(lists.PhysicsListExists("G4EmPenelopePhysics"));
    EXPECT_FALSE(lists.PhysicsListExists("NotAList"));
    EXPECT_EQ(lists.GetPhysicsListOptionValue("G4EmLivermorePhysics", "pixe"), "true");
    EXPECT_EQ(lists.GetPhysicsListOptionValue("G4EmLivermorePhysics", "auger", "false"), "false");
    EXPECT_EQ(lists.GetPhysicsListOptionValue("G4DecayPhysics", "pixe"), "NotDefined");
    // The very long decay time threshold of the radioactive decay: not given (every nuclide decays) or a time
    EXPECT_DOUBLE_EQ(lists.GetVeryLongDecayTimeThreshold(), -1);
    const TRestGeant4PhysicsLists threshold(
        "physics", YAML::Load("{physicsList: [{name: G4RadioactiveDecay, option: [{name: "
                              "thresholdForVeryLongDecayTime, value: \"2 s\"}]}]}"));
    EXPECT_DOUBLE_EQ(threshold.GetVeryLongDecayTimeThreshold(), 2e6);

    EXPECT_THROW(
        TRestGeant4PhysicsLists("physics", YAML::Load("{physicsList: [{name: G4EmLivermorePhysicz}]}")),
        std::runtime_error);
    // Options not read by restG4 (a typo, an option of another list), repeated options and lists, and two
    // electromagnetic lists (were ignored)
    for (const std::string lists :
         {"[{name: G4EmLivermorePhysics, option: [{name: pxie, value: \"true\"}]}]",
          "[{name: G4DecayPhysics, option: [{name: pixe, value: \"true\"}]}]",
          "[{name: G4RadioactiveDecay, option: [{name: ARM, value: \"true\"}, {name: ARM, value: \"0\"}]}]",
          "[{name: G4DecayPhysics}, {name: G4DecayPhysics}]",
          "[{name: G4RadioactiveDecay, option: [{name: thresholdForVeryLongDecayTime, value: \"1 keV\"}]}]",
          "[{name: G4RadioactiveDecay, option: [{name: thresholdForVeryLongDecayTime, value: \"long\"}]}]",
          "[{name: G4EmLivermorePhysics}, {name: G4EmStandardPhysics_option4}]"}) {
        EXPECT_THROW(TRestGeant4PhysicsLists("physics", YAML::Load("{physicsList: " + lists + "}")),
                     std::runtime_error)
            << lists;
    }
    EXPECT_NO_THROW(TRestGeant4PhysicsLists(
        "physics", YAML::Load("{physicsList: [{name: G4EmStandardPhysics_option4}, {name: G4EmExtraPhysics}, "
                              "{name: G4HadronElasticPhysicsHP, option: [{name: verbose, value: \"0\"}]}"
                              "]}")));
    // ionLimitStepList removed in the configuration version 2 (maxStep applies to every charged particle):
    // ignored with a warning in an older configuration, an unknown key in a new one
    const YAML::Node old = YAML::Load("{ionLimitStepList: [F20, Ne20]}");
    EXPECT_NO_THROW(MetadataClassRegistry::Instance().Create("TRestGeant4PhysicsLists", "physics", old));
    EXPECT_FALSE(old["ionLimitStepList"]);
    EXPECT_EQ(old["configVersion"].as<int>(), 2);
    EXPECT_ANY_THROW(MetadataClassRegistry::Instance().Create(
        "TRestGeant4PhysicsLists", "physics",
        YAML::Load("{configVersion: 2, ionLimitStepList: [F20, Ne20]}")));
}

TEST(Geant4Metadata, BiasingVolumes) {
    const YAML::Node node = YAML::Load(
        "nEvents: 10\n"
        "seed: 1\n"
        "biasingVolumes:\n"
        "  - {type: virtualBox, size: 100 mm, biasingFactor: 2}\n"
        "  - {type: virtualSphere, size: 2 cm, biasingFactor: 3}\n");
    TRestGeant4Metadata metadata("geant4Metadata", node);

    ASSERT_EQ(metadata.GetNumberOfBiasingVolumes(), 2u);
    EXPECT_NO_THROW(metadata.CheckBiasingVolumes());
    const auto box = metadata.GetBiasingVolume(0);
    const auto sphere = metadata.GetBiasingVolume(1);
    EXPECT_EQ(sphere.GetBiasingVolumeType(), "virtualSphere");
    EXPECT_DOUBLE_EQ(sphere.GetBiasingVolumeSize(), 20);
    EXPECT_TRUE(box.Contains(sphere));
    EXPECT_FALSE(sphere.Contains(box));
    EXPECT_EQ(box.isInside(40, 0, 0), 1);
    EXPECT_EQ(sphere.isInside(30, 0, 0), 0);
    // Entry point of a segment as the fraction of its length, -1 if it starts inside or does not enter
    EXPECT_NEAR(box.GetEntryFraction({-100, 0, 0}, {100, 0, 0}), 0.25, 1e-12);
    EXPECT_NEAR(sphere.GetEntryFraction({0, -40, 0}, {0, 40, 0}), 0.25, 1e-12);
    EXPECT_DOUBLE_EQ(box.GetEntryFraction({0, 0, 0}, {100, 0, 0}), -1);
    EXPECT_DOUBLE_EQ(box.GetEntryFraction({-100, 80, 0}, {100, 80, 0}), -1);

    metadata.InitializeBiasingStages();
    EXPECT_DOUBLE_EQ(metadata.GetBiasingTotalFactor(), 6);
    EXPECT_DOUBLE_EQ(metadata.GetBiasingEventWeight(), 1. / 6);
    EXPECT_EQ(metadata.GetNumberOfBiasingStages(), 3u);
    EXPECT_DOUBLE_EQ(metadata.GetEquivalentNumberOfEvents(), 60);
    // Stage 1 simulated 8 of the 5 x 2 particles planned, stage 2 all of them
    metadata.SetBiasingStageParticles(0, 5);
    metadata.SetBiasingStageEvents(1, 8);
    metadata.SetBiasingStageParticles(1, 4);
    metadata.SetBiasingStageEvents(2, 12);
    EXPECT_DOUBLE_EQ(metadata.GetBiasingCompletedFraction(), 0.8);
    EXPECT_DOUBLE_EQ(metadata.GetEquivalentNumberOfEvents(), 48);

    // Not nested from the outermost to the innermost
    TRestGeant4Metadata reversed(
        "geant4Metadata", YAML::Load("{seed: 1, biasingVolumes: [{type: virtualSphere, size: 20, "
                                     "biasingFactor: 2}, {type: virtualBox, size: 100, biasingFactor: 2}]}"));
    EXPECT_THROW(reversed.CheckBiasingVolumes(), std::runtime_error);
    EXPECT_THROW(TRestGeant4BiasingVolume("b", YAML::Load("{size: 10, biasingFactor: 1.5}")),
                 std::runtime_error);
    EXPECT_THROW(TRestGeant4BiasingVolume("b", YAML::Load("{size: 0}")), std::runtime_error);
}

// ============================================================================
// Quenching process
// ============================================================================

TEST(Geant4QuenchingProcess, BirksAndLindhard) {
    Geometry geometry;
    TRestGeant4Metadata metadata(
        "geant4Metadata", YAML::Load("seed: 1\nactiveVolumes: [{name: gas, sensitive: true}]\n" + kTables));
    metadata.fGeant4GeometryInfo.LoadGeometry(geometry.geometry);
    EXPECT_EQ(metadata.GetSensitiveVolumes(), (std::vector<std::string>{"gas"}));

    TRestGeant4QuenchingProcess process(
        "quenching", YAML::Load("{volume: [{name: '^scint$', model: birks, birksConstant: 0.01, "
                                "birksFallbackStepLength: 0.5}, {name: '^gas$', model: Lindhard}]}"));
    // Without a run (no input file), the metadata is given directly
    process.fGeant4Metadata = &metadata;
    process.Initialize();
    using Quenching = TRestGeant4QuenchingProcess::VolumeQuenching;
    EXPECT_EQ(process.GetVolumes(), (std::set<std::string>{"gas", "scint"}));
    EXPECT_EQ(process.GetVolumeQuenching(kScint).model, Quenching::kBirks);
    EXPECT_EQ(process.GetVolumeQuenching(kGas).model, Quenching::kLindhard);
    EXPECT_DOUBLE_EQ(process.GetVolumeQuenching(kScint).birksConstant, 0.01);
    EXPECT_EQ(process.GetVolumeQuenching(-1).model, Quenching::kNone);
    EXPECT_EQ(process.GetVolumeQuenching(7).model, Quenching::kNone);

    const TRestGeant4Event input = MakeEvent();
    TRestGeant4Event output;
    ASSERT_TRUE(process.ProcessEvent(input, output));
    ASSERT_EQ(output.GetNumberOfTracks(), 4u);

    // Birks: E / (1 + kB E / step), the step from the previous hit of the track (fallback for the first)
    const auto electron = output.GetTrackByID(3);
    EXPECT_NEAR(electron.GetHitEnergy(0), 10 / (1 + 0.01 * 10 / 0.5), 1e-4);
    EXPECT_NEAR(electron.GetHitEnergy(1), 20 / (1 + 0.01 * 20 / 1), 1e-4);
    EXPECT_NEAR(electron.GetHitEnergy(2), 30 / (1 + 0.01 * 30 / 2), 1e-4);
    // Neutral particles are not quenched by Birks
    EXPECT_NEAR(output.GetTrackByID(4).GetHitEnergy(0), 7, 1e-5);

    // Lindhard: the factor of the argon recoil track (A = 40, Z = 18) from its initial kinetic energy
    // (100 keV) on all its hits; the neutron hit with the hadronic target is not quenched
    const double factor = Lindhard(100, 40, 18);
    EXPECT_NEAR(factor, 0.435, 2e-3);
    EXPECT_NEAR(output.GetTrackByID(2).GetHitEnergy(0), 5 * factor, 1e-4);
    EXPECT_NEAR(output.GetTrackByID(1).GetHitEnergy(1), 10, 1e-5);

    // The energies of the event are recomputed from the quenched hits
    const double scint = 10 / 1.2 + 20 / 1.2 + 30 / 1.15 + 7;
    const double gas = 10 + 5 * factor;
    EXPECT_NEAR(output.GetEnergyInVolume(kScint), scint, 1e-3);
    EXPECT_NEAR(output.GetEnergyInVolume(kGas), gas, 1e-3);
    EXPECT_NEAR(output.GetTotalDepositedEnergy(), scint + gas, 1e-3);
    EXPECT_NEAR(output.GetSensitiveVolumeEnergy(), gas, 1e-3);
    EXPECT_NEAR(electron.GetDepositedEnergy(), 10 / 1.2 + 20 / 1.2 + 30 / 1.15, 1e-3);
    // The input is not modified
    EXPECT_NEAR(input.GetEnergyInVolume(kScint), 67, 1e-6);

    // `model`: the volumes not in `volume`, with the Birks parameters of the process
    TRestGeant4QuenchingProcess others(
        "quenching",
        YAML::Load("{model: birks, birksConstant: 0.02, volume: [{name: '^gas$', model: lindhard}]}"));
    others.fGeant4Metadata = &metadata;
    others.Initialize();
    EXPECT_EQ(others.GetVolumes(), (std::set<std::string>{"gas", "scint"}));
    EXPECT_EQ(others.GetVolumeQuenching(kGas).model, Quenching::kLindhard);
    EXPECT_EQ(others.GetVolumeQuenching(kScint).model, Quenching::kBirks);
    EXPECT_DOUBLE_EQ(others.GetVolumeQuenching(kScint).birksConstant, 0.02);

    // A volume inside an assembly: its Geant4 name (the one of the volume ID map) holds its logical volume,
    // not the physvol name of the geometry; the volume is matched by its logical volume, also as sensitive
    TRestGeant4Metadata assembly(
        "geant4Metadata",
        YAML::Load("seed: 1\nactiveVolumes: [{name: gasVolume, sensitive: true}]\n"
                   "volumeNameMap: {0: av_1_impr_1_gasVolume_pv_0, 1: scint}\n"
                   "particleNamesMap: {11: e-, 22: gamma, 2112: neutron, 1000180400: Ar40}\n"
                   "processNamesMap: {0: Init, 2002: eIoni, 4111: hadElastic}\n"));
    assembly.fGeant4GeometryInfo.LoadGeometry(geometry.geometry);
    TRestGeant4QuenchingProcess inAssembly("quenching",
                                           YAML::Load("{volume: [{name: '^gasVolume$', model: lindhard}]}"));
    inAssembly.fGeant4Metadata = &assembly;
    inAssembly.Initialize();
    EXPECT_EQ(inAssembly.GetVolumeQuenching(kGas).model, Quenching::kLindhard);
    EXPECT_EQ(inAssembly.GetVolumeQuenching(kScint).model, Quenching::kNone);
    TRestGeant4Event assemblyOutput;
    ASSERT_TRUE(inAssembly.ProcessEvent(input, assemblyOutput));
    EXPECT_NEAR(assemblyOutput.GetTrackByID(2).GetHitEnergy(0), 5 * factor, 1e-4);
    EXPECT_NEAR(assemblyOutput.GetTrackByID(3).GetHitEnergy(0), 10, 1e-5);
    // The sensitive energy of the event (it was 0: the sensitive volume was looked for by name)
    EXPECT_NEAR(assemblyOutput.GetSensitiveVolumeEnergy(), gas, 1e-3);

    // The event energies are recomputed from the hits: a simulation without tracks is an error
    TRestGeant4Metadata noTracks("geant4Metadata", YAML::Load("seed: 1\nstoreTracks: false\n" + kTables));
    noTracks.fGeant4GeometryInfo.LoadGeometry(geometry.geometry);
    TRestGeant4QuenchingProcess lindhard("quenching", YAML::Load("{volume: [{name: gas, model: lindhard}]}"));
    lindhard.fGeant4Metadata = &noTracks;
    EXPECT_THROW(lindhard.Initialize(), std::runtime_error);

    // An expression matching no volume (was only logged: that volume not quenched)
    TRestGeant4QuenchingProcess unmatched("quenching",
                                          YAML::Load("{volume: [{name: '^notAVolume$', model: birks}]}"));
    unmatched.fGeant4Metadata = &metadata;
    EXPECT_THROW(unmatched.Initialize(), std::runtime_error);

    // A volume without model (the error of the entry, wrapped by the field registry)
    EXPECT_THROW(TRestGeant4QuenchingProcess("quenching", YAML::Load("{volume: [{name: gas}]}")),
                 std::runtime_error);
}

TEST(Geant4AnalysisProcess, GlobalAndSelectionObservables) {
    Geometry geometry;
    TRestGeant4Metadata metadata(
        "geant4Metadata", YAML::Load("seed: 1\nactiveVolumes: [{name: gas, sensitive: true}]\n" + kTables));
    metadata.fGeant4GeometryInfo.LoadGeometry(geometry.geometry);

    // The observables are read from an in-memory analysis tree given through a run without metadata
    AnalysisTree analysis;
    TRestRun& run = analysis.run;
    auto get = [&run](const std::string& name) { return run.GetObservable<double>("g4Ana_" + name); };
    auto getInt = [&run](const std::string& name) { return run.GetObservable<int>("g4Ana_" + name); };
    auto getString = [&run](const std::string& name) {
        return run.GetObservable<std::string>("g4Ana_" + name);
    };

    // The sensitive volume (gas, without volumes, with the entering particle), the scintillator per
    // particle and volume, and the elastic scatterings of the neutron in the gas
    TRestGeant4AnalysisProcess process(
        "g4Ana", YAML::Load("{observables: [all], selections: [{name: gas, entering: true},"
                            "{name: scint, volumes: ['^scint$'], splitByParticle: [e-, gamma], "
                            "entering: true, perVolume: true},"
                            "{name: elastic, volumes: [gas], particles: [neutron], processes: [hadElastic], "
                            "interactions: true}]}"));
    process.SetRunInfo(&run);
    process.fGeant4Metadata = &metadata;
    process.Initialize();

    const TRestGeant4Event input = MakeEvent();
    TRestGeant4Event output;
    ASSERT_TRUE(process.ProcessEvent(input, output));
    EXPECT_EQ(output.GetNumberOfTracks(), 4u);

    // Global and primary observables
    EXPECT_NEAR(get("totalEdep"), 82, 1e-6);
    EXPECT_NEAR(get("sensitiveVolumeEnergy"), 15, 1e-6);
    EXPECT_EQ(getInt("nTracks"), 4);
    EXPECT_NEAR(get("boundingSize"), 101, 1e-6);  // hits with energy from x = -50 to x = 51
    EXPECT_NEAR(get("energyPrimary"), 1000, 1e-9);
    EXPECT_NEAR(get("xOriginPrimary"), 50, 1e-6);
    EXPECT_NEAR(get("zDirectionPrimary"), 1, 1e-12);
    EXPECT_NEAR(get("thetaPrimary"), 0, 1e-12);
    EXPECT_EQ(getString("eventPrimaryParticleName"), "neutron");
    EXPECT_EQ(getString("subEventPrimaryParticleName"), "generator");

    // Scintillator: the electron and the gamma; the neutron, out of it, is the particle entering it
    EXPECT_NEAR(get("scint_Energy"), 67, 1e-6);
    EXPECT_EQ(getInt("scint_NTracks"), 2);
    EXPECT_NEAR(get("scint_MeanPosX"), (10 * -50. + 20 * -49. + 30 * -47. + 7 * -45.) / 67, 1e-6);
    EXPECT_NEAR(get("scint_FirstHitTime"), 0, 1e-12);
    EXPECT_NEAR(get("scint_eMinus_Energy"), 60, 1e-6);
    EXPECT_NEAR(get("scint_gamma_Energy"), 7, 1e-6);
    EXPECT_NEAR(get("scint_scint_Energy"), 67, 1e-6);
    EXPECT_NEAR(get("scint_MaxVolumeEnergy"), 67, 1e-6);
    EXPECT_EQ(getInt("scint_NEntering"), 1);
    EXPECT_EQ(getString("scint_EntryParticle"), "neutron");

    // Gas: the neutron and the argon recoil; nothing enters it, the neutron is the
    // primary created in it: its first and last hits in the gas
    EXPECT_NEAR(get("gas_Energy"), 15, 1e-6);
    EXPECT_EQ(getInt("gas_NTracks"), 2);
    EXPECT_NEAR(get("gas_MeanPosX"), 51, 1e-6);
    EXPECT_EQ(getInt("gas_NEntering"), 0);
    EXPECT_EQ(getString("gas_EntryParticle"), "neutron");
    EXPECT_EQ(getString("gas_EntryParentParticle"), "");
    EXPECT_NEAR(get("gas_EntryX"), 50, 1e-6);
    EXPECT_NEAR(get("gas_EndX"), 51, 1e-6);
    EXPECT_NEAR(get("gas_InitialEnergy"), 100, 1e-9);

    // Interactions: the elastic scattering of the neutron, whose track and descendants deposit 82 keV
    EXPECT_NEAR(get("elastic_Energy"), 10, 1e-6);
    EXPECT_EQ(getInt("elastic_NInteractions"), 1);
    const auto& x = run.GetObservable<std::vector<double>>("g4Ana_elastic_InteractionX");
    ASSERT_EQ(x.size(), 1u);
    EXPECT_NEAR(x[0], 51, 1e-6);
    const auto& edep = run.GetObservable<std::vector<double>>("g4Ana_elastic_InteractionTrackEdep");
    ASSERT_EQ(edep.size(), 1u);
    EXPECT_NEAR(edep[0], 82, 1e-6);

    // Without selections, one per sensitive entry of activeVolumes, named as it
    TRestGeant4AnalysisProcess byDefault("g4Default", YAML::Load("{observables: [gas_Energy]}"));
    byDefault.SetRunInfo(&run);
    byDefault.fGeant4Metadata = &metadata;
    byDefault.Initialize();
    ASSERT_TRUE(byDefault.ProcessEvent(input, output));
    EXPECT_NEAR(run.GetObservable<double>("g4Default_gas_Energy"), 15, 1e-6);

    // Errors: no metadata, a volume, particle or process not in the simulation, a duplicated name
    TRestGeant4AnalysisProcess noMetadata("g4Ana", YAML::Load("{}"));
    EXPECT_THROW(noMetadata.Initialize(), std::runtime_error);
    for (const std::string selection : {"{name: a, volumes: ['^pmt$']}", "{name: a, particles: [alpha]}",
                                        "{name: a, processes: [nCapture]}", "{name: gas}, {name: gas}"}) {
        TRestGeant4AnalysisProcess wrong("g4Ana", YAML::Load("{selections: [" + selection + "]}"));
        wrong.fGeant4Metadata = &metadata;
        EXPECT_THROW(wrong.Initialize(), std::runtime_error) << selection;
    }
}

// The units of the content of a histogram from the title of its axis
TEST(Geant4Generator, HistogramContentUnits) {
    using TRestGeant4PrimaryGeneratorTypes::ParseHistogramContentUnits;
    const auto perBin = ParseHistogramContentUnits("Counts / s / cm2");
    EXPECT_TRUE(perBin.known);
    EXPECT_TRUE(perBin.flux);
    EXPECT_EQ(perBin.perEnergy, 0);
    const auto perKeV = ParseHistogramContentUnits("c/keV/cm2/s");
    EXPECT_TRUE(perKeV.flux);
    EXPECT_EQ(perKeV.perEnergy, 1);
    EXPECT_EQ(ParseHistogramContentUnits("Counts / MeV / s / cm^{2}").perEnergy, 1000);
    EXPECT_EQ(ParseHistogramContentUnits("counts eV^-1 s^-1 cm^-2").perEnergy, 1e-3);
    EXPECT_TRUE(ParseHistogramContentUnits("counts eV^-1 s^-1 cm^-2").flux);
    // Not a flux: no title, events, per solid angle
    EXPECT_FALSE(ParseHistogramContentUnits("").known);
    EXPECT_FALSE(ParseHistogramContentUnits("#Events").known);
    EXPECT_FALSE(ParseHistogramContentUnits("Counts / s / cm2 / sr").flux);
    EXPECT_FALSE(ParseHistogramContentUnits("Counts / keV").flux);
    EXPECT_EQ(ParseHistogramContentUnits("Counts / keV").perEnergy, 1);
}

// The flux of a distribution of energy and angle from the units of its content: per bin, per keV (each bin
// times its width), or not a flux (no title of its z axis: 0, the exposure is not computed)
TEST(Geant4Generator, HistogramFlux) {
    namespace fs = std::filesystem;
    const fs::path directory = fs::path(TESTS_WORK_DIR) / "restGeant4HistogramFlux";
    fs::create_directories(directory);
    const std::string fileName = (directory / "flux.root").string();
    {
        TFile file(fileName.c_str(), "RECREATE");
        const double edges[] = {0, 1, 3};  // MeV: bins of 1 and 2 MeV
        const std::vector<std::pair<std::string, std::string>> titles = {
            {"perBin", "Counts / s / cm2"}, {"perKeV", "Counts / keV / s / cm2"}, {"noTitle", ""}};
        for (const auto& [name, title] : titles) {
            TH2D histogram(name.c_str(), "", 2, edges, 1, 0, 90);  // zenith angle in deg
            histogram.GetZaxis()->SetTitle(title.c_str());
            histogram.SetBinContent(1, 1, 1);
            histogram.SetBinContent(2, 1, 1);
            histogram.Write();
        }
        // The units of the axes from their titles: keV and rad (one bin of zenith angle, centred at 0.75 rad)
        TH2D units("keVAndRad", "", 2, edges, 1, 0, 1.5);
        units.GetXaxis()->SetTitle("Energy (keV)");
        units.GetYaxis()->SetTitle("Zenith angle (rad)");
        units.GetZaxis()->SetTitle("Counts / keV / s / cm2");
        units.SetBinContent(1, 1, 1);
        units.SetBinContent(2, 1, 1);
        units.Write();
    }
    auto flux = [&](const std::string& name, const std::string& angularRange = "") {
        const std::string section = "{type: TH2D, filename: \"" + fileName + "\", nameInFile: " + name;
        TRestGeant4ParticleSource source(
            "source", YAML::Load("{particle: gamma, energy: " + section + "}, angular: " + section +
                                 angularRange + "}}"));
        source.LoadDistributions();
        return source.GetFlux();
    };
    EXPECT_NEAR(flux("perBin"), 2, 1e-9);
    EXPECT_NEAR(flux("perKeV"), 1000 + 2000, 1e-6);
    EXPECT_EQ(flux("noTitle"), 0);
    EXPECT_NEAR(flux("keVAndRad"), 1 + 2, 1e-9);  // bins of 1 and 2 keV, not MeV
    // The bin at 0.75 rad (43 deg), inside [0, 60 deg] and outside [0, 30 deg] (in degrees it would be
    // inside)
    EXPECT_NEAR(flux("keVAndRad", ", range: [0 deg, 60 deg]"), 3, 1e-9);
    EXPECT_THROW(flux("keVAndRad", ", range: [0 deg, 30 deg]"), std::runtime_error);
    fs::remove_all(directory);
}

// The exposure of a source with an activity: the primaries over the activity
TEST(Geant4Metadata, ActivityExposure) {
    const std::string source =
        "  source: {particle: gamma, angular: {type: isotropic}, energy: {type: mono, energy: 1 MeV}}\n";
    TRestGeant4Metadata metadata("geant4Metadata", YAML::Load("generator:\n"
                                                              "  type: point\n"
                                                              "  activity: 10 mBq\n" +
                                                              source));
    metadata.SetNumberOfEvents(1000);
    EXPECT_NEAR(metadata.GetEquivalentExposureTime() / 1e6, 1e5, 1e-6);  // 1000 / 0.01 Bq = 1e5 s
    // Without activity, not computed
    TRestGeant4Metadata none("geant4Metadata", YAML::Load("generator:\n  type: point\n" + source));
    none.SetNumberOfEvents(1000);
    EXPECT_EQ(none.GetEquivalentExposureTime(), 0);
    // The cosmic generator computes its own
    EXPECT_THROW(TRestGeant4Metadata("geant4Metadata",
                                     YAML::Load("generator:\n  type: cosmic\n  activity: 1 Bq\n" + source)),
                 std::runtime_error);
}

TEST(Geant4Metadata, SurfaceFluxExposure) {
    const std::string source =
        "  source: {particle: gamma, angular: {type: formula, formula: Sin2theta}, energy: {type: mono, "
        "energy: 1 MeV}}\n";
    const auto generator = [&source](const std::string& fields) {
        return YAML::Load("generator:\n  type: surface\n" + fields + source);
    };
    // Sphere of 1 m: the flux times its cross section, 2 / s / cm2 x pi 1e4 cm2
    TRestGeant4Metadata sphere("geant4Metadata",
                               generator("  shape: sphere\n  size: [1 m, 0, 0]\n  flux: 2\n"));
    sphere.SetNumberOfEvents(1000000);
    EXPECT_NEAR(sphere.GetEquivalentExposureTime() / 1e6, 1e6 / (2 * M_PI * 1e4), 1e-9);
    // Wall of 10 x 20 cm2: the flux through it
    TRestGeant4Metadata wall("geant4Metadata",
                             generator("  shape: wall\n  size: [10 cm, 20 cm, 0]\n  flux: 0.5\n"));
    wall.SetNumberOfEvents(1000);
    EXPECT_NEAR(wall.GetEquivalentExposureTime() / 1e6, 1000 / (0.5 * 200), 1e-9);
    // Not with the activity, nor on a GDML surface, nor negative
    const std::string wallShape = "  shape: wall\n  size: [1 m, 1 m, 0]\n";
    EXPECT_THROW(
        TRestGeant4Metadata("geant4Metadata", generator(wallShape + "  flux: 1\n  activity: 1 Bq\n")),
        std::runtime_error);
    EXPECT_THROW(TRestGeant4Metadata("geant4Metadata", generator("  from: gas\n  flux: 1\n")),
                 std::runtime_error);
    EXPECT_THROW(TRestGeant4Metadata("geant4Metadata", generator(wallShape + "  flux: -1\n")),
                 std::runtime_error);
}

TEST(Geant4Optics, ManagerConfiguration) {
    TRestGeant4OpticsManager fibre("optics",
                                   YAML::Load("{gdml: FibreCell.gdml, responseFile: capture.root,"
                                              " fibre: {volume: fibreVolume, maxDistance: 3 cm, nodes: 4}}"));
    ASSERT_TRUE(fibre.fFibre);
    EXPECT_FALSE(fibre.fScintillator);
    EXPECT_EQ(fibre.GetResponseName(), "fibreVolume");
    EXPECT_EQ(fibre.fFibre->fPhotons, 100000);  // default
    // The middles of 4 equal steps from the radius (2 mm) to maxDistance (30 mm)
    const auto distances = fibre.fFibre->GetDistances(2);
    ASSERT_EQ(distances.size(), 4u);
    EXPECT_DOUBLE_EQ(distances[0], 5.5);
    EXPECT_DOUBLE_EQ(distances[3], 26.5);
    EXPECT_ANY_THROW(fibre.fFibre->GetDistances(30));

    TRestGeant4OpticsManager scintillator(
        "optics", YAML::Load("{gdml: NaI.gdml, responseFile: NaI.root, seed: 7,"
                             " scintillator: {volume: crystal, readoutVolume: pmt}}"));
    ASSERT_TRUE(scintillator.fScintillator);
    EXPECT_EQ(scintillator.GetResponseName(), "crystal");
    EXPECT_EQ(scintillator.fScintillator->fPoints, 10000);
    EXPECT_EQ(scintillator.fScintillator->fDistanceBins, 30);
    // The name of a response from a regular expression: its last level without the special characters
    TRestGeant4OpticsManager veto("optics", YAML::Load("{gdml: a.gdml, responseFile: r.root, scintillator:"
                                                       " {volume: \"veto([0-9])/scintillator$\","
                                                       " readoutVolume: \"lightGuide$\"}}"));
    EXPECT_EQ(veto.GetResponseName(), "scintillator");
    // responseName instead (e.g. one per length of the vetoes in a file), readable by "file.root:name"
    TRestGeant4OpticsManager named("optics", YAML::Load("{gdml: a.gdml, responseFile: r.root, responseName: "
                                                        "veto800mm, scintillator: {volume: s, readoutVolume: "
                                                        "p}}"));
    EXPECT_EQ(named.GetResponseName(), "veto800mm");
    EXPECT_ANY_THROW(TRestGeant4OpticsManager(
        "o", YAML::Load("{gdml: a.gdml, responseFile: r.root, responseName: \"veto:800\", scintillator: "
                        "{volume: s, readoutVolume: p}}")));

    // Seeds per node or point: positive, different, a function of the seed and the index only
    EXPECT_GT(scintillator.GetSeed(0), 0u);
    EXPECT_NE(scintillator.GetSeed(0), scintillator.GetSeed(1));
    EXPECT_NE(scintillator.GetSeed(0), fibre.GetSeed(0));
    EXPECT_EQ(scintillator.GetSeed(5), scintillator.GetSeed(5));
    EXPECT_LT(scintillator.GetSeed(12345), 2147483648ul);

    // One response per file; required keys and values
    const std::string files = "gdml: a.gdml, responseFile: r.root";
    EXPECT_ANY_THROW(TRestGeant4OpticsManager("o", YAML::Load("{" + files + "}")));
    EXPECT_ANY_THROW(TRestGeant4OpticsManager(
        "o", YAML::Load("{" + files +
                        ", fibre: {volume: f, maxDistance: 1}, scintillator: {volume: s,"
                        " readoutVolume: p}}")));
    EXPECT_ANY_THROW(TRestGeant4OpticsManager(
        "o", YAML::Load("{responseFile: r.root, fibre: {volume: f, maxDistance: 1}}")));
    EXPECT_ANY_THROW(TRestGeant4OpticsManager(
        "o", YAML::Load("{" + files + ", seed: 0, fibre: {volume: f, maxDistance: 1}}")));
    EXPECT_ANY_THROW(TRestGeant4OpticsManager("o", YAML::Load("{" + files + ", fibre: {volume: f}}")));
    EXPECT_ANY_THROW(TRestGeant4OpticsManager(
        "o", YAML::Load("{" + files + ", scintillator: {volume: s, readoutVolume: s}}")));
    EXPECT_ANY_THROW(TRestGeant4OpticsManager(
        "o", YAML::Load("{" + files + ", scintillator: {volume: \"veto/$\", readoutVolume: p}}")));
    EXPECT_ANY_THROW(TRestGeant4OpticsManager(
        "o", YAML::Load("{" + files + ", scintillator: {volume: s, readoutVolume: p, points: 0}}")));
    // Unknown keys: readoutVolume is not a key of fibre; nor bar of the manager
    EXPECT_ANY_THROW(TRestGeant4OpticsManager(
        "o", YAML::Load("{" + files + ", fibre: {volume: f, maxDistance: 1, readoutVolume: p}}")));
    EXPECT_ANY_THROW(MetadataClassRegistry::Instance().Create(
        "TRestGeant4OpticsManager", "o",
        YAML::Load("{" + files +
                   ", fibre: {volume: f, maxDistance: 1}, bar: {volume: s, readoutVolume: p}}")));
}

TEST(Geant4Optics, ResponseGraphAndFile) {
    TRestGeant4OpticsResponse response(0, 100, 4);
    EXPECT_EQ(response.GetBin(0), 0);
    EXPECT_EQ(response.GetBin(30), 1);
    EXPECT_EQ(response.GetBin(100), 3);  // the end of the range in the last bin
    EXPECT_EQ(response.GetBin(-1), -1);
    EXPECT_EQ(response.GetBin(101), -1);

    // Two points in the first bin (10 and 20 mm), one in the third; none in the others
    response.Add(10, 100, std::vector<double>(40, 0.002));
    response.Add(20, 100, std::vector<double>(20, 0.004));
    TRestGeant4OpticsResponse thread(0, 100, 4);
    thread.Add(60, 200, std::vector<double>(50, 0.01));
    response.Merge(thread);
    EXPECT_ANY_THROW(response.Add(150, 10, {}));
    EXPECT_ANY_THROW(response.Add(10, 1, {0.1, 0.2}));
    EXPECT_ANY_THROW(response.Merge(TRestGeant4OpticsResponse(0, 100, 5)));

    auto graph = response.MakeGraph("crystal");
    ASSERT_EQ(graph->GetN(), 2);             // bins without photons emitted are not points
    EXPECT_DOUBLE_EQ(graph->GetX()[0], 15);  // mean distance of the photons of the bin
    EXPECT_DOUBLE_EQ(graph->GetY()[0], 0.3);
    EXPECT_NEAR(graph->GetEY()[0], std::sqrt(0.3 * 0.7 / 200), 1e-12);
    EXPECT_DOUBLE_EQ(graph->GetX()[1], 60);
    EXPECT_DOUBLE_EQ(graph->GetY()[1], 0.25);

    auto times = response.MakeTimeHistogram("crystal_time", 10);
    EXPECT_DOUBLE_EQ(times->GetEntries(), 110);
    EXPECT_DOUBLE_EQ(times->GetXaxis()->GetXmax(), 100);
    EXPECT_GE(times->GetYaxis()->GetXmax(), 0.01);

    // Read back as captureProbability or collectionProbability ("file.root:crystal")
    const std::string fileName =
        (std::filesystem::path(TESTS_WORK_DIR) / "restGeant4OpticsResponse.root").string();
    {
        std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "RECREATE"));
        ASSERT_TRUE(file && !file->IsZombie());
        response.Write(file.get(), "crystal", YAML::Load("{kind: scintillator}"), 10);
    }
    std::unique_ptr<TFile> file(TFile::Open(fileName.c_str()));
    ASSERT_TRUE(file && !file->IsZombie());
    auto* stored = dynamic_cast<TGraph*>(file->Get("crystal"));
    ASSERT_NE(stored, nullptr);
    EXPECT_NEAR(stored->Eval(15), 0.3, 1e-12);
    EXPECT_NE(dynamic_cast<TH2D*>(file->Get("crystal_time")), nullptr);
    EXPECT_EQ(TRestMetadata::ReadMetadata(file.get(), "crystal")["kind"].as<std::string>(), "scintillator");
    file->Close();
    std::filesystem::remove(fileName);
}
