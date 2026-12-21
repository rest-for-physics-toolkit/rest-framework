#include "OpticsSimulation.h"

#include <TGeoBBox.h>
#include <TGeoManager.h>
#include <TGeoMatrix.h>
#include <TGeoNode.h>
#include <TGeoTube.h>
#include <TGeoVolume.h>
#include <TROOT.h>
#include <TRandom3.h>
#include <TRestGDMLParser.h>
#include <TRestTools.h>

#include <G4DecayPhysics.hh>
#include <G4EmStandardPhysics.hh>
#include <G4Event.hh>
#include <G4GDMLParser.hh>
#include <G4LogicalVolume.hh>
#include <G4Material.hh>
#include <G4MaterialPropertiesTable.hh>
#include <G4Navigator.hh>
#include <G4OpticalPhoton.hh>
#include <G4OpticalPhysics.hh>
#include <G4PrimaryParticle.hh>
#include <G4PrimaryVertex.hh>
#include <G4RunManager.hh>
#include <G4Step.hh>
#include <G4SystemOfUnits.hh>
#include <G4TouchableHistory.hh>
#include <G4Track.hh>
#include <G4TransportationManager.hh>
#include <G4UserEventAction.hh>
#include <G4UserSteppingAction.hh>
#include <G4VModularPhysicsList.hh>
#include <G4VUserActionInitialization.hh>
#include <G4VUserDetectorConstruction.hh>
#include <G4VUserPrimaryGeneratorAction.hh>
#include <G4Version.hh>
#include <Randomize.hh>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <memory>
#include <regex>
#include <stdexcept>
#include <vector>

#ifndef GEANT4_VERSION_LESS_11_0_0
#include <G4OpticalParameters.hh>
#endif
#ifndef GEANT4_WITHOUT_G4RunManagerFactory
#include <G4RunManagerFactory.hh>
#endif

namespace {

/// Photons of an event of the fibre response (a node is split in events of at most this many photons)
constexpr int kPhotonsPerEvent = 1000;
/// Tolerance (mm) of the positions on the surfaces of the fibre
constexpr double kTolerance = 1e-6;
/// Name of the emission spectrum in the material properties (SCINTILLATIONCOMPONENT1 since Geant4 10.7, the
/// name of rest-common-materials)
#if G4VERSION_NUMBER < 1070
const char* const kSpectrumProperty = "FASTCOMPONENT";
#else
const char* const kSpectrumProperty = "SCINTILLATIONCOMPONENT1";
#endif

/// A level of the placement of a volume in the Geant4 geometry, from the world
struct Level {
    const G4VPhysicalVolume* volume = nullptr;
    int copy = 0;
};

/// Emission spectrum of a material: photon energies sampled from the property, a piecewise linear density
class Spectrum {
   public:
    Spectrum(const G4MaterialPropertyVector& property, const std::string& material) {
        const size_t n = property.GetVectorLength();
        for (size_t i = 0; i < n; i++) {
            fEnergies.push_back(property.Energy(i));
            fValues.push_back(std::max(0.0, property[i]));
        }
        fCumulative.assign(n, 0);
        for (size_t i = 1; i < n; i++) {
            fCumulative[i] =
                fCumulative[i - 1] + 0.5 * (fValues[i - 1] + fValues[i]) * (fEnergies[i] - fEnergies[i - 1]);
        }
        if (n < 2 || !(fCumulative.back() > 0)) {
            throw std::runtime_error("restG4Optics: the emission spectrum (" +
                                     std::string(kSpectrumProperty) + ") of the material " + material +
                                     " is empty");
        }
    }

    /// An energy (Geant4 units): the segment from the cumulative distribution, then the linear density in it
    double Sample() const {
        const double u = G4UniformRand() * fCumulative.back();
        const size_t i = std::min<size_t>(
            std::upper_bound(fCumulative.begin(), fCumulative.end(), u) - fCumulative.begin(),
            fCumulative.size() - 1);
        const double width = fEnergies[i] - fEnergies[i - 1];
        const double a = fValues[i - 1], b = fValues[i];
        const double v = G4UniformRand();
        // Inverse of the cumulative of a density linear from a to b over the segment
        double fraction = v;
        if (std::abs(b - a) > 1e-12 * std::max(a, b)) {
            fraction = (std::sqrt(a * a + v * (b * b - a * a)) - a) / (b - a);
        }
        return fEnergies[i - 1] + fraction * width;
    }

   private:
    std::vector<double> fEnergies;
    std::vector<double> fValues;
    std::vector<double> fCumulative;
};

/// The photons of a Geant4 event: where they are emitted, their distance (mm) and number, the spectrum
struct Emission {
    G4ThreeVector position;
    double distance = 0;
    int photons = 0;
    size_t spectrum = 0;
};

/// What the threads read (built before the run, not changed during it) and the arrival times they write
/// (each event in its own entry)
struct Setup {
    const TRestGeant4OpticsManager* manager = nullptr;
    std::vector<Emission> emissions;
    std::vector<Spectrum> spectra;
    bool fibre = false;
    // Fibre: its centre, axis, radius and half length (mm)
    G4ThreeVector centre, axis;
    double radius = 0, halfLength = 0;
    // Fibre: the placement of its volume (its daughters, core and claddings, are inside it)
    std::vector<Level> fibreVolume;
    // Scintillator: the placement of the readout volume
    std::vector<Level> readout;
    // Arrival times (us) of the photons detected in each event
    std::vector<std::vector<double>> arrivals;

    /// Whether a step from pre to post (positions) reaches an end face of the fibre from inside it: the step
    /// starts inside the fibre and not on an end face, so that a photon of the surrounding medium reflected
    /// on the face (its next step starts on the face, in the volume of either side) is not counted; the
    /// volume of the pre step point is also checked (InFibre)
    bool LeavesFibreByAnEnd(const G4ThreeVector& pre, const G4ThreeVector& post) const {
        auto local = [this](const G4ThreeVector& p, double& z, double& rho) {
            const G4ThreeVector v = p - centre;
            z = v.dot(axis);
            rho = (v - z * axis).mag();
        };
        double zPre, rhoPre, zPost, rhoPost;
        local(pre, zPre, rhoPre);
        local(post, zPost, rhoPost);
        const bool inside = rhoPre <= radius + kTolerance && std::abs(zPre) < halfLength - kTolerance;
        return inside && std::abs(zPost) >= halfLength - kTolerance && rhoPost <= radius + kTolerance;
    }

    /// Whether a touchable is the readout volume or inside it
    bool InReadout(const G4VTouchable* touchable) const { return Within(touchable, readout); }
    /// Whether a touchable is the fibre volume or inside it
    bool InFibre(const G4VTouchable* touchable) const { return Within(touchable, fibreVolume); }

    /// Whether a touchable is the volume of a placement (from the world) or inside it
    static bool Within(const G4VTouchable* touchable, const std::vector<Level>& placement) {
        if (!touchable || placement.empty()) return false;
        const int depth = touchable->GetHistoryDepth();
        const int levels = static_cast<int>(placement.size());
        if (depth < levels - 1) return false;
        for (int level = 0; level < levels; level++) {
            const int up = depth - level;
            if (touchable->GetVolume(up) != placement[level].volume ||
                touchable->GetReplicaNumber(up) != placement[level].copy) {
                return false;
            }
        }
        return true;
    }
};

// ---------------------------------------------------------------------------
// Geometry (TGeo), as TRestGDMLReadout
// ---------------------------------------------------------------------------

/// Paths of the nodes (not assemblies) matching a regular expression
std::vector<std::string> MatchingPaths(TGeoManager* geometry, const std::string& expression,
                                       const std::string& key) {
    std::regex regex;
    try {
        regex = std::regex(expression);
    } catch (const std::regex_error& error) {
        throw std::runtime_error("restG4Optics: invalid regular expression " + key + " '" + expression +
                                 "': " + error.what());
    }
    std::vector<std::string> paths;
    TGeoIterator iterator(geometry->GetTopVolume());
    TGeoNode* node = nullptr;
    while ((node = iterator())) {
        if (!node->GetVolume() || node->GetVolume()->IsAssembly()) continue;
        TString path;
        iterator.GetPath(path);
        const std::string nodePath = path.Data();
        if (!std::regex_search(nodePath, regex) || !geometry->cd(nodePath.c_str())) continue;
        const std::string canonical = geometry->GetPath();
        if (std::find(paths.begin(), paths.end(), canonical) == paths.end()) paths.push_back(canonical);
    }
    return paths;
}

/// The only path matching an expression (among `candidates` if given)
std::string SinglePath(const std::vector<std::string>& paths, const std::string& expression,
                       const std::string& key, const std::string& where = "") {
    if (paths.size() != 1) {
        throw std::runtime_error("restG4Optics: " + std::to_string(paths.size()) + " volumes match " + key +
                                 " '" + expression + "'" + where + " (exactly one needed)");
    }
    return paths.front();
}

/// Path of the node at a position (mm)
std::string PathAt(TGeoManager* geometry, const G4ThreeVector& position) {
    geometry->FindNode(position.x(), position.y(), position.z());
    if (geometry->IsOutside()) return "";
    return geometry->GetPath();
}

/// A point (mm) uniform in a node, its daughters excluded (rejection in its bounding box)
G4ThreeVector SamplePoint(TGeoManager* geometry, const std::string& path, TRandom3& random) {
    geometry->cd(path.c_str());
    const TGeoHMatrix matrix(*geometry->GetCurrentMatrix());
    const auto* shape = geometry->GetCurrentVolume()->GetShape();
    // The shapes of ROOT derive from TGeoBBox, their bounding box (composite shapes too); checked anyway
    const auto* box = dynamic_cast<const TGeoBBox*>(shape);
    if (!box) {
        throw std::runtime_error("restG4Optics: the shape of " + path + " (" + shape->ClassName() +
                                 ") has no bounding box to sample points in");
    }
    const double* origin = box->GetOrigin();
    const double half[3] = {box->GetDX(), box->GetDY(), box->GetDZ()};
    for (int attempt = 0; attempt < 100000; attempt++) {
        double local[3];
        for (int i = 0; i < 3; i++) {
            const double u = random.Rndm();
            local[i] = origin[i] + (2 * u - 1) * half[i];
        }
        if (!shape->Contains(local)) continue;
        double global[3];
        matrix.LocalToMaster(local, global);
        const G4ThreeVector point(global[0], global[1], global[2]);
        if (PathAt(geometry, point) == path) return point;
    }
    throw std::runtime_error("restG4Optics: no point found inside " + path +
                             " (out of its daughters) after 100000 attempts");
}

/// Origin (mm) of a node in the global frame
G4ThreeVector NodeOrigin(TGeoManager* geometry, const std::string& path) {
    geometry->cd(path.c_str());
    const double local[3] = {0, 0, 0};
    double global[3];
    geometry->GetCurrentMatrix()->LocalToMaster(local, global);
    return {global[0], global[1], global[2]};
}

/// The emission points of the fibre response and its frame; returns the path of the fibre volume (TGeo)
std::string SetUpFibre(TGeoManager* geometry, const TRestGeant4OpticsFibre& fibre, Setup& setup,
                       YAML::Node& info) {
    const std::string path =
        SinglePath(MatchingPaths(geometry, fibre.fVolume, "volume"), fibre.fVolume, "volume");
    geometry->cd(path.c_str());
    const auto* tube = dynamic_cast<const TGeoTube*>(geometry->GetCurrentVolume()->GetShape());
    if (!tube) throw std::runtime_error("restG4Optics: the fibre " + path + " is not a tube");
    const TGeoHMatrix matrix(*geometry->GetCurrentMatrix());
    double local[3] = {0, 0, 0}, global[3];
    matrix.LocalToMaster(local, global);
    setup.centre = G4ThreeVector(global[0], global[1], global[2]);
    const double zAxis[3] = {0, 0, 1}, xAxis[3] = {1, 0, 0};
    double axis[3], transverse[3];
    matrix.LocalToMasterVect(zAxis, axis);
    matrix.LocalToMasterVect(xAxis, transverse);
    setup.axis = G4ThreeVector(axis[0], axis[1], axis[2]).unit();
    const G4ThreeVector direction = G4ThreeVector(transverse[0], transverse[1], transverse[2]).unit();
    setup.radius = tube->GetRmax();
    setup.halfLength = tube->GetDz();
    setup.fibre = true;

    const int events = (fibre.fPhotons + kPhotonsPerEvent - 1) / kPhotonsPerEvent;
    for (const double distance : fibre.GetDistances(setup.radius)) {
        const G4ThreeVector position = setup.centre + distance * direction;
        const std::string at = PathAt(geometry, position);
        if (at.empty() || at.rfind(path, 0) == 0) {
            throw std::runtime_error("restG4Optics: the emission point at " + std::to_string(distance) +
                                     " mm from the axis of the fibre is " +
                                     (at.empty() ? "outside the world" : "inside the fibre"));
        }
        for (int event = 0; event < events; event++) {
            const int photons = std::min(kPhotonsPerEvent, fibre.fPhotons - event * kPhotonsPerEvent);
            setup.emissions.push_back({position, distance, photons, 0});
        }
    }
    info["volumePath"] = path;
    info["radius"] = setup.radius;
    info["halfLength"] = setup.halfLength;
    return path;
}

/// The emission points of the scintillator response and the path of its readout volume (TGeo)
std::string SetUpScintillator(TGeoManager* geometry, const TRestGeant4OpticsScintillator& scintillator,
                              unsigned long seed, Setup& setup, YAML::Node& info) {
    const std::string path =
        SinglePath(MatchingPaths(geometry, scintillator.fVolume, "volume"), scintillator.fVolume, "volume");
    // The readout volume in the same parent volume, as TRestGDMLReadout
    auto parentOf = [](const std::string& p) { return p.substr(0, p.rfind('/')); };
    std::vector<std::string> readouts;
    for (const auto& candidate : MatchingPaths(geometry, scintillator.fReadoutVolume, "readoutVolume")) {
        if (parentOf(candidate) == parentOf(path)) readouts.push_back(candidate);
    }
    const std::string readoutPath = SinglePath(readouts, scintillator.fReadoutVolume, "readoutVolume",
                                               " in the parent volume of " + path);
    const G4ThreeVector readoutOrigin = NodeOrigin(geometry, readoutPath);

    TRandom3 random(seed);
    for (int point = 0; point < scintillator.fPoints; point++) {
        const G4ThreeVector position = SamplePoint(geometry, path, random);
        setup.emissions.push_back({position, (position - readoutOrigin).mag(), scintillator.fPhotons, 0});
    }
    info["volumePath"] = path;
    info["readoutPath"] = readoutPath;
    info["readoutPosition"] = std::vector<double>{readoutOrigin.x(), readoutOrigin.y(), readoutOrigin.z()};
    return readoutPath;
}

// ---------------------------------------------------------------------------
// Geant4
// ---------------------------------------------------------------------------

class DetectorConstruction : public G4VUserDetectorConstruction {
   public:
    explicit DetectorConstruction(const std::string& gdml) : fGdml(gdml) {}
    G4VPhysicalVolume* Construct() override {
        fParser.Read(fGdml, false);
        G4VPhysicalVolume* world = fParser.GetWorldVolume();
        if (!world) throw std::runtime_error("restG4Optics: Geant4 could not read the world of " + fGdml);
        return world;
    }

   private:
    std::string fGdml;
    G4GDMLParser fParser;
};

/// Optical photons only: the optical processes (absorption, Rayleigh and Mie scattering, boundaries,
/// wavelength shifting), without Cherenkov and scintillation (the photons are the primaries). G4DecayPhysics
/// only to construct all the particles (otherwise Geant4 warns of the decay channels of particles not
/// defined)
class PhysicsList : public G4VModularPhysicsList {
   public:
    PhysicsList() {
        SetVerboseLevel(0);
        RegisterPhysics(new G4DecayPhysics(0));
        RegisterPhysics(new G4EmStandardPhysics(0));
        auto* optical = new G4OpticalPhysics(0);
#ifdef GEANT4_VERSION_LESS_11_0_0
        optical->Configure(kCerenkov, false);
        optical->Configure(kScintillation, false);
#else
        auto* parameters = G4OpticalParameters::Instance();
        parameters->SetProcessActivation("Cerenkov", false);
        parameters->SetProcessActivation("Scintillation", false);
#endif
        RegisterPhysics(optical);
    }
};

class PrimaryGeneratorAction : public G4VUserPrimaryGeneratorAction {
   public:
    explicit PrimaryGeneratorAction(const Setup& setup) : fSetup(setup) {}
    void GeneratePrimaries(G4Event* event) override {
        const size_t id = event->GetEventID();
        // The numbers of an event depend only on the seed and the event, not on the thread
        G4Random::setTheSeed(static_cast<long>(fSetup.manager->GetSeed(id)));
        const auto& emission = fSetup.emissions.at(id);
        const auto& spectrum = fSetup.spectra.at(emission.spectrum);
        auto* vertex = new G4PrimaryVertex(emission.position, 0);
        for (int i = 0; i < emission.photons; i++) {
            const double cosTheta = 1 - 2 * G4UniformRand();
            const double phi = CLHEP::twopi * G4UniformRand();
            const double psi = CLHEP::twopi * G4UniformRand();
            const double energy = spectrum.Sample();
            const double sinTheta = std::sqrt(std::max(0.0, 1 - cosTheta * cosTheta));
            const G4ThreeVector direction(sinTheta * std::cos(phi), sinTheta * std::sin(phi), cosTheta);
            // Polarisation: random, perpendicular to the direction
            const G4ThreeVector first = direction.orthogonal().unit();
            const G4ThreeVector second = direction.cross(first);
            auto* photon = new G4PrimaryParticle(G4OpticalPhoton::Definition());
            photon->SetMomentumDirection(direction);
            photon->SetPolarization(std::cos(psi) * first + std::sin(psi) * second);
            photon->SetKineticEnergy(energy);
            vertex->SetPrimary(photon);
        }
        event->AddPrimaryVertex(vertex);
    }

   private:
    const Setup& fSetup;
};

class EventAction : public G4UserEventAction {
   public:
    explicit EventAction(Setup& setup) : fSetup(setup) {}
    void BeginOfEventAction(const G4Event*) override { fTimes.clear(); }
    // Each event writes only its own entry
    void EndOfEventAction(const G4Event* event) override { fSetup.arrivals.at(event->GetEventID()) = fTimes; }
    void Detected(double time) { fTimes.push_back(time); }

   private:
    Setup& fSetup;
    std::vector<double> fTimes;
};

class SteppingAction : public G4UserSteppingAction {
   public:
    SteppingAction(const Setup& setup, EventAction& event) : fSetup(setup), fEvent(event) {}
    void UserSteppingAction(const G4Step* step) override {
        G4Track* track = step->GetTrack();
        if (track->GetDefinition() != G4OpticalPhoton::Definition()) return;
        const auto* post = step->GetPostStepPoint();
        const auto* pre = step->GetPreStepPoint();
        const bool detected = fSetup.fibre
                                  ? fSetup.InFibre(pre->GetTouchable()) &&
                                        fSetup.LeavesFibreByAnEnd(pre->GetPosition(), post->GetPosition())
                                  : fSetup.InReadout(post->GetTouchable());
        if (!detected) return;
        fEvent.Detected(post->GetGlobalTime() / CLHEP::microsecond);
        track->SetTrackStatus(fStopAndKill);
    }

   private:
    const Setup& fSetup;
    EventAction& fEvent;
};

class ActionInitialization : public G4VUserActionInitialization {
   public:
    explicit ActionInitialization(Setup& setup) : fSetup(setup) {}
    void Build() const override {
        SetUserAction(new PrimaryGeneratorAction(fSetup));
        auto* event = new EventAction(fSetup);
        SetUserAction(event);
        SetUserAction(new SteppingAction(fSetup, *event));
    }

   private:
    Setup& fSetup;
};

/// The Geant4 placement (from the world) of the volume at a position (mm)
std::vector<Level> PlacementAt(G4Navigator& navigator, const G4ThreeVector& position) {
    navigator.LocateGlobalPointAndSetup(position, nullptr, false, true);
    std::unique_ptr<G4TouchableHistory> touchable(navigator.CreateTouchableHistory());
    std::vector<Level> levels;
    const int depth = touchable->GetHistoryDepth();
    for (int level = 0; level <= depth; level++) {
        const int up = depth - level;
        levels.push_back({touchable->GetVolume(up), touchable->GetReplicaNumber(up)});
    }
    return levels;
}

}  // namespace

TRestGeant4OpticsResponse SimulateOpticalResponse(const TRestGeant4OpticsManager& manager,
                                                  const std::string& gdmlFile, int threads,
                                                  YAML::Node& geometry) {
    Setup setup;
    setup.manager = &manager;

    // The emission points from the geometry as REST reads it (TGeo, the paths of TRestGDMLReadout)
    gGeoManager = nullptr;
    const TRestTools::GeometryPtr geoManager(TRestGDMLParser::Import(gdmlFile));
    if (!geoManager) throw std::runtime_error("restG4Optics: ROOT could not read the geometry " + gdmlFile);
    TGeoManager::SetVerboseLevel(0);
    std::string readoutPath, fibrePath;
    if (manager.fFibre) {
        fibrePath = SetUpFibre(geoManager.get(), *manager.fFibre, setup, geometry);
    } else {
        readoutPath =
            SetUpScintillator(geoManager.get(), *manager.fScintillator, manager.fSeed, setup, geometry);
    }
    // A point inside the readout volume, or the fibre (out of its daughters), to find it in the Geant4
    // geometry
    G4ThreeVector readoutPoint, fibrePoint;
    if (!readoutPath.empty()) {
        TRandom3 random(manager.fSeed);
        readoutPoint = SamplePoint(geoManager.get(), readoutPath, random);
    }
    if (!fibrePath.empty()) {
        TRandom3 random(manager.fSeed);
        fibrePoint = SamplePoint(geoManager.get(), fibrePath, random);
    }

    // Geant4
#ifndef GEANT4_WITHOUT_G4RunManagerFactory
    const auto type = threads > 0 ? G4RunManagerType::MTOnly : G4RunManagerType::SerialOnly;
    std::unique_ptr<G4RunManager> runManager(G4RunManagerFactory::CreateRunManager(type));
    if (threads > 0) {
        ROOT::EnableThreadSafety();
        runManager->SetNumberOfThreads(threads);
    }
#else
    if (threads > 0) throw std::runtime_error("restG4Optics: threads need Geant4 with G4RunManagerFactory");
    auto runManager = std::make_unique<G4RunManager>();
#endif
    const std::string resolved = TRestGDMLParser::WriteResolved(gdmlFile);
    runManager->SetUserInitialization(new DetectorConstruction(resolved));
    runManager->SetUserInitialization(new PhysicsList());
    runManager->SetUserInitialization(new ActionInitialization(setup));
    runManager->Initialize();
    std::filesystem::remove(resolved);

    // The material of each emission point (its spectrum) and the readout volume in the Geant4 geometry
    G4Navigator navigator;
    navigator.SetWorldVolume(
        G4TransportationManager::GetTransportationManager()->GetNavigatorForTracking()->GetWorldVolume());
    std::map<const G4Material*, size_t> spectra;
    for (auto& emission : setup.emissions) {
        const auto placement = PlacementAt(navigator, emission.position);
        const G4Material* material = placement.back().volume->GetLogicalVolume()->GetMaterial();
        auto found = spectra.find(material);
        if (found == spectra.end()) {
            const auto* properties = material->GetMaterialPropertiesTable();
            const G4MaterialPropertyVector* spectrum =
                properties ? properties->GetProperty(kSpectrumProperty) : nullptr;
            if (!properties || !properties->GetProperty("RINDEX") || !spectrum) {
                throw std::runtime_error("restG4Optics: the material " + material->GetName() +
                                         " of the emission volume needs the optical properties RINDEX and " +
                                         kSpectrumProperty + " (emission spectrum) in the GDML");
            }
            setup.spectra.emplace_back(*spectrum, material->GetName());
            found = spectra.emplace(material, setup.spectra.size() - 1).first;
        }
        emission.spectrum = found->second;
    }
    if (!readoutPath.empty()) setup.readout = PlacementAt(navigator, readoutPoint);
    if (!fibrePath.empty()) setup.fibreVolume = PlacementAt(navigator, fibrePoint);

    setup.arrivals.assign(setup.emissions.size(), {});
    runManager->SetPrintProgress(std::max<int>(1, setup.emissions.size() / 10));
    runManager->BeamOn(static_cast<int>(setup.emissions.size()));
    geometry["events"] = setup.emissions.size();

    // The response, filled in the order of the events (independent of the threads)
    double minDistance = 0, maxDistance = 0;
    int bins = 0;
    if (manager.fFibre) {
        minDistance = setup.radius;
        maxDistance = manager.fFibre->fMaxDistance;
        bins = manager.fFibre->fNodes;
    } else {
        const auto [low, high] =
            std::minmax_element(setup.emissions.begin(), setup.emissions.end(),
                                [](const Emission& a, const Emission& b) { return a.distance < b.distance; });
        minDistance = low->distance;
        maxDistance = high->distance;
        if (!(maxDistance > minDistance)) maxDistance = minDistance + 1e-3;
        bins = manager.fScintillator->fDistanceBins;
    }
    TRestGeant4OpticsResponse response(minDistance, maxDistance, bins);
    for (size_t event = 0; event < setup.emissions.size(); event++) {
        response.Add(setup.emissions[event].distance, setup.emissions[event].photons, setup.arrivals[event]);
    }
    return response;
}
