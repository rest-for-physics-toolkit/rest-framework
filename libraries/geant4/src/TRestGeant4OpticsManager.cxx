/// \class TRestGeant4OpticsManager
/// Configuration and result of restG4Optics (packages/restG4), the optical response tables computed with
/// the optical physics of Geant4, without depending on Geant4:
///
/// - TRestGeant4OpticsManager: the top section, with the geometry (`gdml`, with the optical properties of
///   the materials and the optical surfaces), the `responseFile`, the `seed`, the `timeBins` of the arrival
///   time histogram, `overwrite`, and one response, `fibre` or `scintillator` (keys without class).
/// - TRestGeant4OpticsFibre (`fibre`): the probability that a photon produced at a distance r from the axis
///   of a fibre leaves it by one of its ends (captured and guided), versus r: the captureProbability of
///   TRestDetectorLightCollectionProcess (localCapture, with wlsMedium the medium of the fibre).
/// - TRestGeant4OpticsScintillator (`scintillator`): the probability that a photon produced in a
///   scintillator enters its readout volume, versus the distance to the origin of the readout volume (the
///   distance of TRestGDMLReadout::GetDistanceToReadout): the collectionProbability of
///   TRestDetectorLightCollectionProcess (attenuation), for a veto bar, a NaI crystal or any other shape.
/// - TRestGeant4OpticsResponse: the photons emitted and detected per bin of the distance and the arrival
///   times, written to the response file.
///
/// Response file: the TGraphErrors `<name>` (probability versus distance in mm, binomial errors), the
/// TH2D `<name>_time` (arrival time in us versus distance) and, in RESTMetadataStore/`<name>`, the
/// configuration, the response kind, the geometry quantities used (e.g. the radius of the fibre) and the
/// generator (program, date, code version), as the files of restGarfield. The name is `responseName` or,
/// without it, that of the volume: the last level of its expression without the characters of regular
/// expressions (GetResponseName).
///
///    optics:
///      class: "TRestGeant4OpticsManager"
///      gdml: "FibreCell.gdml"
///      responseFile: "Y11_capture.root"
///      fibre:
///        volume: "fibreVolume"
///        maxDistance: 30 mm
///
///    lightCollection:   # in the restManager pipeline
///      class: "TRestDetectorLightCollectionProcess"
///      model: "localCapture"
///      captureProbability: "Y11_capture.root:fibreVolume"
///      maxDistance: 30 mm
///      wlsMedium: "Y11"
///
/// \author JuanAn García <juanangp@unizar.es>

#include "TRestGeant4OpticsManager.h"

#include <TFile.h>
#include <TGraphErrors.h>
#include <TH2D.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <stdexcept>

static const bool TRestGeant4OpticsManager_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    using M = TRestGeant4OpticsManager;
    reg.RegisterField<M>("gdml", &M::fGdml);
    reg.RegisterField<M>("responseFile", &M::fResponseFile);
    reg.RegisterField<M>("responseName", &M::fResponseName);
    reg.RegisterField<M>("seed", &M::fSeed);
    reg.RegisterField<M>("timeBins", &M::fTimeBins);
    reg.RegisterField<M>("overwrite", &M::fOverwrite);
    reg.RegisterField<M>("fibre", &M::fFibreNode);
    reg.RegisterField<M>("scintillator", &M::fScintillatorNode);
    using F = TRestGeant4OpticsFibre;
    reg.RegisterField<F>("volume", &F::fVolume);
    reg.RegisterField<F>("maxDistance", &F::fMaxDistance);
    reg.RegisterField<F>("nodes", &F::fNodes);
    reg.RegisterField<F>("photons", &F::fPhotons);
    using S = TRestGeant4OpticsScintillator;
    reg.RegisterField<S>("volume", &S::fVolume);
    reg.RegisterField<S>("readoutVolume", &S::fReadoutVolume);
    reg.RegisterField<S>("points", &S::fPoints);
    reg.RegisterField<S>("photons", &S::fPhotons);
    reg.RegisterField<S>("distanceBins", &S::fDistanceBins);
    return true;
}();

namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestGeant4OpticsManager", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestGeant4OpticsManager>(instanceName, params);
        });
    return true;
}();
}  // namespace

// ============================================================
// TRestGeant4OpticsFibre
// ============================================================

TRestGeant4OpticsFibre::TRestGeant4OpticsFibre() : TRestMetadata() { fName = "TRestGeant4OpticsFibre"; }

TRestGeant4OpticsFibre::TRestGeant4OpticsFibre(const std::string& instanceName, const YAML::Node& node)
    : TRestMetadata(instanceName, node) {
    LoadConfig();
}

void TRestGeant4OpticsFibre::LoadConfig() {
    UpdateParamsFromYAML<TRestGeant4OpticsFibre>(fNode);
    const std::string prefix = "TRestGeant4OpticsFibre: ";
    if (fVolume.empty()) throw std::runtime_error(prefix + "volume is needed");
    if (!(fMaxDistance > 0)) throw std::runtime_error(prefix + "maxDistance must be > 0");
    if (fNodes <= 0) throw std::runtime_error(prefix + "nodes must be > 0");
    if (fPhotons <= 0) throw std::runtime_error(prefix + "photons must be > 0");
    UpdateYAMLFromParams<TRestGeant4OpticsFibre>(fNode);
}

std::vector<double> TRestGeant4OpticsFibre::GetDistances(double radius) const {
    if (!(radius >= 0 && radius < fMaxDistance)) {
        throw std::runtime_error("TRestGeant4OpticsFibre: the radius of the fibre (" +
                                 std::to_string(radius) + " mm) must be in [0, maxDistance)");
    }
    const double step = (fMaxDistance - radius) / fNodes;
    std::vector<double> distances(fNodes);
    for (int i = 0; i < fNodes; i++) distances[i] = radius + (i + 0.5) * step;
    return distances;
}

// ============================================================
// TRestGeant4OpticsScintillator
// ============================================================

TRestGeant4OpticsScintillator::TRestGeant4OpticsScintillator() : TRestMetadata() {
    fName = "TRestGeant4OpticsScintillator";
}

TRestGeant4OpticsScintillator::TRestGeant4OpticsScintillator(const std::string& instanceName,
                                                             const YAML::Node& node)
    : TRestMetadata(instanceName, node) {
    LoadConfig();
}

void TRestGeant4OpticsScintillator::LoadConfig() {
    UpdateParamsFromYAML<TRestGeant4OpticsScintillator>(fNode);
    const std::string prefix = "TRestGeant4OpticsScintillator: ";
    if (fVolume.empty() || fReadoutVolume.empty()) {
        throw std::runtime_error(prefix + "volume and readoutVolume are needed");
    }
    if (fVolume == fReadoutVolume) throw std::runtime_error(prefix + "volume and readoutVolume must differ");
    if (fPoints <= 0) throw std::runtime_error(prefix + "points must be > 0");
    if (fPhotons <= 0) throw std::runtime_error(prefix + "photons must be > 0");
    if (fDistanceBins <= 0) throw std::runtime_error(prefix + "distanceBins must be > 0");
    UpdateYAMLFromParams<TRestGeant4OpticsScintillator>(fNode);
}

// ============================================================
// TRestGeant4OpticsResponse
// ============================================================

TRestGeant4OpticsResponse::TRestGeant4OpticsResponse(double minDistance, double maxDistance, int bins)
    : fMinDistance(minDistance), fMaxDistance(maxDistance) {
    if (bins <= 0 || !(minDistance < maxDistance)) {
        throw std::runtime_error("TRestGeant4OpticsResponse: bins must be > 0 and minDistance < maxDistance");
    }
    fBins.resize(bins);
}

int TRestGeant4OpticsResponse::GetBin(double distance) const {
    if (!(distance >= fMinDistance && distance <= fMaxDistance)) return -1;
    const int bins = static_cast<int>(fBins.size());
    const int bin = static_cast<int>((distance - fMinDistance) / (fMaxDistance - fMinDistance) * bins);
    return std::min(bin, bins - 1);
}

void TRestGeant4OpticsResponse::Add(double distance, long long emitted,
                                    const std::vector<double>& arrivalTimes) {
    const int bin = GetBin(distance);
    if (bin < 0) {
        throw std::runtime_error("TRestGeant4OpticsResponse: the distance " + std::to_string(distance) +
                                 " mm is out of the range of the response");
    }
    if (emitted < 0 || static_cast<long long>(arrivalTimes.size()) > emitted) {
        throw std::runtime_error("TRestGeant4OpticsResponse: more photons detected than emitted");
    }
    auto& entry = fBins[bin];
    entry.fDistanceSum += distance * emitted;
    entry.fEmitted += emitted;
    entry.fDetected += arrivalTimes.size();
    entry.fTimes.insert(entry.fTimes.end(), arrivalTimes.begin(), arrivalTimes.end());
}

void TRestGeant4OpticsResponse::Merge(const TRestGeant4OpticsResponse& other) {
    if (other.fBins.size() != fBins.size() || other.fMinDistance != fMinDistance ||
        other.fMaxDistance != fMaxDistance) {
        throw std::runtime_error("TRestGeant4OpticsResponse: responses with other bins cannot be merged");
    }
    for (size_t i = 0; i < fBins.size(); i++) {
        fBins[i].fDistanceSum += other.fBins[i].fDistanceSum;
        fBins[i].fEmitted += other.fBins[i].fEmitted;
        fBins[i].fDetected += other.fBins[i].fDetected;
        fBins[i].fTimes.insert(fBins[i].fTimes.end(), other.fBins[i].fTimes.begin(),
                               other.fBins[i].fTimes.end());
    }
}

std::unique_ptr<TGraphErrors> TRestGeant4OpticsResponse::MakeGraph(const std::string& name) const {
    auto graph = std::make_unique<TGraphErrors>();
    graph->SetName(name.c_str());
    graph->SetTitle((name + ";Distance (mm);Probability").c_str());
    for (const auto& bin : fBins) {
        if (bin.fEmitted <= 0) continue;
        const double emitted = static_cast<double>(bin.fEmitted);
        const double probability = bin.fDetected / emitted;
        const int point = graph->GetN();
        graph->SetPoint(point, bin.fDistanceSum / emitted, probability);
        graph->SetPointError(point, 0, std::sqrt(probability * (1 - probability) / emitted));
    }
    return graph;
}

std::unique_ptr<TH2D> TRestGeant4OpticsResponse::MakeTimeHistogram(const std::string& name,
                                                                   int timeBins) const {
    if (timeBins <= 0) throw std::runtime_error("TRestGeant4OpticsResponse: timeBins must be > 0");
    double latest = 0;
    for (const auto& bin : fBins) {
        for (const double time : bin.fTimes) latest = std::max(latest, time);
    }
    // The latest arrival inside the last bin
    const double maxTime = latest > 0 ? latest * (1 + 1e-9) : 1;
    auto histogram = std::make_unique<TH2D>(name.c_str(), (name + ";Distance (mm);Arrival time (us)").c_str(),
                                            static_cast<int>(fBins.size()), fMinDistance, fMaxDistance,
                                            timeBins, 0, maxTime);
    histogram->SetDirectory(nullptr);
    const double width = (fMaxDistance - fMinDistance) / fBins.size();
    for (size_t i = 0; i < fBins.size(); i++) {
        const double centre = fMinDistance + (i + 0.5) * width;
        for (const double time : fBins[i].fTimes) histogram->Fill(centre, time);
    }
    return histogram;
}

void TRestGeant4OpticsResponse::Write(TFile* file, const std::string& name, const YAML::Node& metadata,
                                      int timeBins) const {
    if (!file || file->IsZombie() || !file->IsWritable()) {
        throw std::runtime_error("TRestGeant4OpticsResponse: the response file is not writable");
    }
    TRestMetadata::WriteMetadata(file, name, metadata);
    file->cd();
    MakeGraph(name)->Write(name.c_str(), TObject::kOverwrite);
    MakeTimeHistogram(name + "_time", timeBins)->Write((name + "_time").c_str(), TObject::kOverwrite);
}

// ============================================================
// TRestGeant4OpticsManager
// ============================================================

TRestGeant4OpticsManager::TRestGeant4OpticsManager(const std::string& instanceName, const YAML::Node& node)
    : TRestMetadata(instanceName, node) {
    LoadConfig();
}

TRestGeant4OpticsManager::TRestGeant4OpticsManager(const std::string& fileName,
                                                   const std::string& sectionName)
    : TRestMetadata(fileName, sectionName) {
    LoadConfig();
}

TRestGeant4OpticsManager::~TRestGeant4OpticsManager() = default;

void TRestGeant4OpticsManager::LoadConfig() {
    UpdateParamsFromYAML<TRestGeant4OpticsManager>(fNode);
    const std::string prefix = "TRestGeant4OpticsManager: ";
    if (fGdml.empty()) throw std::runtime_error(prefix + "gdml is needed");
    if (fResponseFile.empty()) throw std::runtime_error(prefix + "responseFile is needed");
    if (fSeed == 0) throw std::runtime_error(prefix + "seed must be > 0");
    if (fTimeBins <= 0) throw std::runtime_error(prefix + "timeBins must be > 0");
    const bool hasFibre = fFibreNode && !fFibreNode.IsNull();
    const bool hasScintillator = fScintillatorNode && !fScintillatorNode.IsNull();
    if (hasFibre == hasScintillator) {
        throw std::runtime_error(prefix + "one response is needed, fibre or scintillator (one per file)");
    }
    fFibre = nullptr;
    fScintillator = nullptr;
    if (hasFibre) {
        if (!fFibreNode.IsMap()) throw std::runtime_error(prefix + "fibre must be a map");
        fFibre = std::make_unique<TRestGeant4OpticsFibre>("fibre", fFibreNode);
        fFibre->CheckConfig();
    } else {
        if (!fScintillatorNode.IsMap()) throw std::runtime_error(prefix + "scintillator must be a map");
        fScintillator = std::make_unique<TRestGeant4OpticsScintillator>("scintillator", fScintillatorNode);
        fScintillator->CheckConfig();
    }
    for (const char c : fResponseName) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') {
            throw std::runtime_error(prefix + "responseName '" + fResponseName +
                                     "': only letters, digits, _ and - (read as \"file.root:name\")");
        }
    }
    if (GetResponseName().empty()) {
        throw std::runtime_error(prefix +
                                 "the volume gives no name to the response (letters, digits, _ or - "
                                 "in its last level)");
    }
    UpdateYAMLFromParams<TRestGeant4OpticsManager>(fNode);
}

void TRestGeant4OpticsManager::PrintMetadata() const {
    RESTMetadata << "=== TRestGeant4OpticsManager ===" << RESTendl;
    RESTMetadata << "gdml: " << fGdml << ", responseFile: " << fResponseFile << ", seed: " << fSeed
                 << ", timeBins: " << fTimeBins << RESTendl;
    if (fFibre) fFibre->PrintMetadata();
    if (fScintillator) fScintillator->PrintMetadata();
}

std::string TRestGeant4OpticsManager::GetResponseName() const {
    if (!fResponseName.empty()) return fResponseName;
    const std::string volume = fFibre ? fFibre->fVolume : (fScintillator ? fScintillator->fVolume : "");
    // The last level of the expression, without the characters of the regular expressions: a name that
    // "file.root:name" reads (e.g. "veto([0-9])/scintillator$" is "scintillator")
    std::string name;
    for (const char c : volume.substr(volume.rfind('/') + 1)) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-') name += c;
    }
    return name;
}

unsigned long TRestGeant4OpticsManager::GetSeed(size_t index) const {
    // SplitMix64 of the seed and the index: fixed integer arithmetic, the same on every platform
    uint64_t z = static_cast<uint64_t>(fSeed) * 0x9E3779B97F4A7C15ULL + static_cast<uint64_t>(index) + 1;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    z ^= z >> 31;
    // A positive seed that fits in the long of the Geant4 random engines on every platform
    return static_cast<unsigned long>(z % 2147483646ULL) + 1;
}
