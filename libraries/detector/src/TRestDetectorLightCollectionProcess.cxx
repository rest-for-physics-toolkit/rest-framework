/// \class TRestDetectorLightCollectionProcess
/// Collection of the scintillation photons of the hits of a TRestDetectorHitsEvent (energies in photons,
/// from TRestDetectorScintillationProcess) by the readout channels and their detection by the photosensor of
/// each channel (SiPM, PMT): the photons reaching it give Binomial(N, quantumEfficiency) photoelectrons.
/// Each photoelectron is an output hit, at a position that the readout assigns to its channel (so
/// TRestDetectorHitsToSignalProcess puts it in that channel), with the particle of the input hit, the
/// charge 1 (one photoelectron) and the time its photon reaches the photosensor
///
///     t = t_hit + t_transport + t_scintillation + t_wls
///
/// - t_transport: the delay to the photosensor of the model (below);
/// - t_scintillation: emission time of the photon, sampled from the scintillation profile of the particle
///   of the hit (TRestDetectorLightResponse::GetScintillationTime of the medium with `light`; the default
///   profile for unknown particles, 0 without profiles or without such a medium);
/// - t_wls: re-emission delay of the fibres, Exp(decayTime) of the `wls` response of wlsMedium.
///
/// TRestDetectorPhotosensorProcess then gives the response of the photosensor (time jitter, gain spread,
/// dark counts, crosstalk, afterpulses, saturation) and TRestDetectorHitsToSignalProcess the signals in
/// photoelectrons (its sampling bins the times);
/// the pulse of a photoelectron and the mean gain of the photosensor go into
/// TRestDetectorSignalShapingProcess (e.g. `exponential` or `gaus` with a shapingTime of a few ns for a PMT),
/// so the pulse of an event is the scintillation profile convolved with the single photoelectron response,
/// and the electronics into TRestDetectorSignalToRawSignalProcess. The way the light reaches the channels
/// depends on the scintillator (`model`):
///
/// - `localCapture`, opaque scintillator (e.g. LiquidO: the light stays near where it is produced and the
///   fibres around it capture it): the channels closer than maxDistance to the hit
///   (TRestDetectorReadout::GetChannelsInRange, e.g. the fibres of a TRestFibreReadout, in the plane
///   transverse to them) capture each photon with probability captureProbability(r), r the distance to the
///   channel; the photons of the hit are distributed among them with a multinomial (a photon is captured by
///   one channel at most; the probabilities of the channels of a position must add up to 1 at most,
///   checked at InitProcess around the centre of the channels and at each hit).
///   captureProbability includes the transport in the medium and the trapping of the channel towards its
///   photosensor (for a fibre read at both ends, each end is a channel with its own probability): a ROOT
///   formula of x = r in mm (e.g. a Gaussian light ball) or a graph or histogram of a ROOT file
///   ("file.root:name", e.g. from an optical simulation of Geant4). With wlsMedium (the medium of the fibres
///   with a `wls` response), captureProbability is the capture by the fibre and the photons are guided half
///   in each direction along it (TRestDetectorReadout::GetGuidedLightPaths of the channel): a fibre read at
///   both ends gives half to each channel; read at one end, half go directly to it, a distance d, and half
///   to the other end, where a fraction endReflectivity of them is reflected back, a distance 2 L - d (L the
///   length of the fibre). Of the photons on a path of length d, Binomial(N, R exp(-d / attenuationLength))
///   arrive (R = 1 for the direct path), at t + d / lightSpeed. Without wlsMedium the captured photons
///   arrive at once (the transport in the fibre is then part of captureProbability, per channel). The output
///   hits are at the position given by the readout (for a fibre, its read end); their time is that of the
///   hit plus the delay in the fibre. Capture, transport and quantum efficiency are drawn together: the
///   photoelectrons of the hit are one binomial of its photons, each assigned to a channel and path with
///   its probability (the same distribution as drawing them one after the other, with a draw per
///   photoelectron instead of several per channel in range, most of which get none).
/// - `attenuation`, transparent scintillator read by a photosensor (e.g. a veto with a light guide and a PMT,
///   or a NaI crystal):
///   all the light goes to the channel of the hit (TRestDetectorReadout::GetChannelFromPosition), a photon
///   reaches its readout with probability P = collectionEfficiency exp(-d / attenuationLength) (arrival and
///   detection drawn together: Binomial(N, P quantumEfficiency) photoelectrons) and the photons arrive at
///   t + d / effectiveLightSpeed, with d the distance to the readout of the channel
///   (TRestDetectorReadout::GetDistanceToReadout, e.g. to the readoutVolume of a TRestGDMLReadout) and the
///   `light` response of the medium (attenuationLength 0: no attenuation; effectiveLightSpeed 0: no delay). A
///   channel without distance to its readout is an error. The output hits are at the position of the hit.
///   collectionEfficiency (1 by default) is the fraction of the photons that reach the photosensor apart
///   from the attenuation: the losses at the walls of the scintillator (reflections, wrapping) and in the
///   coupling to the photosensor (light guide); in localCapture they are part of captureProbability.
///   collectionProbability replaces collectionEfficiency exp(-d / attenuationLength) by a function of d,
///   the probability that a photon produced at that distance from the readout reaches it (attenuation,
///   walls and coupling together, for any shape of the scintillator): a ROOT formula of x = d in mm or a
///   graph or histogram of a ROOT file ("file.root:name", e.g. from restG4Optics, which uses the same
///   distance to the readout volume), interpolated linearly between its points and constant beyond them;
///   the attenuationLength of the medium is then not used.
///   channelResponses gives other collection probabilities to some channels, by the path of their volume
///   (e.g. a response of restG4Optics for each length of the vetoes, with a TRestGDMLReadout):
///   a list of {volume, collectionProbability}, the first regular expression found in the path of the
///   channel volume wins; the other channels use collectionProbability or collectionEfficiency.
///
/// Each probability read from a file is written to the metadata of the process, `responses`: its key,
/// source and volume, the points read (distance in mm, probability) and the generator of the file
/// (restG4Optics: program, date and code), so a processed run keeps the curves it used even if the response
/// file is computed again.
///
/// Hits without any channel collecting their light are counted in the observable NHitsWithoutChannel
/// (their photons are lost); NPhotoelectrons is the total of the event. Events without photoelectrons are
/// rejected.
///
/// Parameters: model (localCapture), readout (empty: the data readout of the TRestDetectorReadoutManager),
/// medium (name of the TRestDetectorMedium with `light`; empty: the only one with `light`, needed for
/// attenuation), captureProbability, maxDistance and wlsMedium (localCapture), collectionEfficiency (1) and
/// collectionProbability (attenuation, not together), channelResponses (attenuation), quantumEfficiency (1),
/// seed
/// (0: random seed; otherwise the generator is re-seeded at each event from the seed, the process name and
/// the event and subevent IDs).
///
/// Differences with the previous version of restv2: the times and charges of the photoelectrons were given
/// by TRestDetectorLightToSignalProcess (removed), now TRestDetectorHitsToSignalProcess as for the charge;
/// with wlsMedium captureProbability was per channel and all the captured light went to its read end, now it
/// is per fibre, half in each direction (the reflected half needs endReflectivity); timeJitter and
/// gainSpread were parameters of this process, now of TRestDetectorPhotosensorProcess.
///
/// Examples:
///
///    # LiquidO (TRestFibreReadout): Gaussian light ball of 10 mm, SiPMs
///    lightCollection:
///      class: "TRestDetectorLightCollectionProcess"
///      model: "localCapture"
///      captureProbability: "0.03*exp(-x*x/(2*10*10))"
///      maxDistance: 30 mm
///      wlsMedium: "Y11"         # medium of the fibres with a `wls` response
///      quantumEfficiency: 0.4   # SiPMs
///      observables: ["NPhotoelectrons", "NHitsWithoutChannel"]
///    photosensor:
///      class: "TRestDetectorPhotosensorProcess"
///      timeJitter: 0.2 ns
///      gainSpread: 0.1
///    hitsToSignal:
///      class: "TRestDetectorHitsToSignalProcess"
///      sampling: 0.04 us
///
///    # Vetoes (TRestGDMLReadout with readoutVolume), medium with attenuationLength and effectiveLightSpeed
///    lightCollection:
///      class: "TRestDetectorLightCollectionProcess"
///      model: "attenuation"
///      readout: "Veto_Readout"
///      medium: "BC408"
///      collectionEfficiency: 0.05  # losses at the walls and in the light guide
///      quantumEfficiency: 0.25  # PMT
///
///    # NaI crystal with a PMT, collection probability versus the distance to the PMT from restG4Optics
///    lightCollection:
///      class: "TRestDetectorLightCollectionProcess"
///      model: "attenuation"
///      medium: "NaI"
///      collectionProbability: "NaI_collection.root:crystal"
///      quantumEfficiency: 0.25
///
///    # Vetoes of two lengths, a response of restG4Optics for each
///    lightCollection:
///      class: "TRestDetectorLightCollectionProcess"
///      model: "attenuation"
///      collectionProbability: "VetoOptics.root:scintillatorVolume-1500mm"
///      channelResponses:
///        - volume: "scintillatorVolume-800mm"
///          collectionProbability: "VetoOptics.root:scintillatorVolume-800mm"
///      quantumEfficiency: 0.25
///
/// The attenuation model replaces the legacy TRestDetectorLightAttenuationProcess (energy E exp(-d/λ) of the
/// veto hits), now with photons; its parameters (vetoLightAttenuationLength, vetoEffectiveLightSpeed) are
/// the light response of the medium and the distance is to the readout volume of the channel.

#include "TRestDetectorLightCollectionProcess.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <regex>
#include <set>
#include <stdexcept>
#include <string>

#include "TF1.h"
#include "TFile.h"
#include "TGraph.h"
#include "TH1.h"
#include "TRestDetectorHitsEvent.h"
#include "TRestDetectorMedium.h"
#include "TRestDetectorReadout.h"
#include "TRestDetectorReadoutManager.h"
#include "TRestManager.h"
#include "TRestTools.h"

using ROOT::Math::XYZVector;

namespace {
/// Binomial(n, p) drawn from a TRandom in about constant time: TRandom::Binomial draws n uniform numbers,
/// too slow for the photons of a hit (thousands, for each channel around it). Not
/// std::binomial_distribution, whose algorithm depends on the standard library (the same seed would give
/// other numbers on another platform). For a mean below 10, inversion of the distribution function; above,
/// rejection from a Lorentzian envelope, as TRandom::Poisson.
int Binomial(TRandom& random, int n, double p) {
    if (n <= 0 || !(p > 0)) return 0;
    if (p >= 1) return n;
    if (p > 0.5) return n - Binomial(random, n, 1 - p);
    const double q = 1 - p;
    const double mean = n * p;
    if (mean < 10) {
        // The first k whose cumulated probability exceeds the uniform (P(0) = q^n >= exp(-20))
        double u = random.Rndm();
        double probability = std::pow(q, n);
        int k = 0;
        while (u > probability && k < n) {
            u -= probability;
            probability *= (n - k) * p / ((k + 1) * q);
            k++;
        }
        return k;
    }
    const double pi = std::acos(-1.0);
    const double logFactorialN = std::lgamma(n + 1.0);
    const double logP = std::log(p);
    const double logQ = std::log(q);
    const double width = std::sqrt(2 * mean * q);
    while (true) {
        double y, k;
        do {
            y = std::tan(pi * random.Rndm());
            k = width * y + mean;
        } while (k < 0 || k >= n + 1);
        k = std::floor(k);
        // Probability of k over the envelope (at most 1)
        const double ratio =
            1.2 * width * (1 + y * y) *
            std::exp(logFactorialN - std::lgamma(k + 1) - std::lgamma(n - k + 1) + k * logP + (n - k) * logQ);
        if (random.Rndm() <= ratio) return static_cast<int>(k);
    }
}
}  // namespace

static const bool TRestDetectorLightChannelResponse_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    using R = TRestDetectorLightChannelResponse;
    reg.RegisterField<R>("volume", &R::fVolume);
    reg.RegisterField<R>("collectionProbability", &R::fCollectionProbability);
    return true;
}();

TRestDetectorLightChannelResponse::TRestDetectorLightChannelResponse() : TRestMetadata() {
    fName = "TRestDetectorLightChannelResponse";
}

TRestDetectorLightChannelResponse::TRestDetectorLightChannelResponse(const std::string& name,
                                                                     const YAML::Node& node)
    : TRestMetadata(name, node) {
    LoadConfig();
}

void TRestDetectorLightChannelResponse::LoadConfig() {
    UpdateParamsFromYAML<TRestDetectorLightChannelResponse>(fNode);
    UpdateYAMLFromParams<TRestDetectorLightChannelResponse>(fNode);
}

static const bool TRestDetectorLightCollectionProcess_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    using P = TRestDetectorLightCollectionProcess;
    reg.RegisterField<P>("model", &P::fModel);
    reg.RegisterField<P>("readout", &P::fReadoutName);
    reg.RegisterField<P>("medium", &P::fMediumName);
    reg.RegisterField<P>("wlsMedium", &P::fWLSMediumName);
    reg.RegisterField<P>("captureProbability", &P::fCaptureProbability);
    reg.RegisterField<P>("maxDistance", &P::fMaxDistance);
    reg.RegisterField<P>("collectionEfficiency", &P::fCollectionEfficiency);
    reg.RegisterField<P>("collectionProbability", &P::fCollectionProbability);
    reg.RegisterField<P>("channelResponses", &P::fChannelResponseConfigs);
    reg.RegisterField<P>("responses", &P::fResponses);
    reg.RegisterField<P>("quantumEfficiency", &P::fQuantumEfficiency);
    reg.RegisterField<P>("seed", &P::fSeed);
    return true;
}();

namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestDetectorLightCollectionProcess", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestDetectorLightCollectionProcess>(instanceName, params);
        });
    return true;
}();

/// The record of a probability read from a file (`responses`): source, points and generator of the file
YAML::Node MakeRecord(const std::string& key, const std::string& source, const std::vector<double>& distances,
                      const std::vector<double>& probabilities, TFile& file, const std::string& objectName) {
    YAML::Node record;
    record["key"] = key;
    record["source"] = source;
    record["distance"] = distances;
    record["distance"].SetStyle(YAML::EmitterStyle::Flow);
    record["probability"] = probabilities;
    record["probability"].SetStyle(YAML::EmitterStyle::Flow);
    // restG4Optics writes the metadata of the response (RESTMetadataStore/<name>)
    const YAML::Node metadata = TRestMetadata::ReadMetadata(&file, objectName);
    if (metadata.IsMap() && metadata["generator"]) record["generator"] = metadata["generator"];
    return record;
}

/// Function of the distance (mm) from "file.root:name" (graph or histogram) or a formula of x, given by the
/// parameter key (captureProbability or collectionProbability); for a file, record (a new node: assigning
/// to a node of yaml-cpp changes the node it refers to) becomes its `responses` entry. A graph or a
/// histogram is interpolated linearly between its points (bin centres) and constant beyond them.
std::function<double(double)> MakeDistanceFunction(const std::string& key, const std::string& text,
                                                   double maxDistance, const std::string& prefix,
                                                   YAML::Node& record) {
    const auto separator = text.rfind(':');
    const auto extension = text.find(".root");
    if (separator != std::string::npos && extension != std::string::npos && separator > extension) {
        const std::string fileName = text.substr(0, separator);
        const std::string objectName = text.substr(separator + 1);
        std::unique_ptr<TFile> file(TFile::Open(fileName.c_str()));
        if (!file || file->IsZombie()) throw std::runtime_error(prefix + "cannot open " + fileName);
        TObject* object = file->Get(objectName.c_str());
        if (auto* graph = dynamic_cast<TGraph*>(object)) {
            if (graph->GetN() == 0) throw std::runtime_error(prefix + "the graph " + text + " has no points");
            std::shared_ptr<TGraph> copy(static_cast<TGraph*>(graph->Clone()));
            copy->Sort();
            const std::vector<double> x(copy->GetX(), copy->GetX() + copy->GetN());
            const std::vector<double> y(copy->GetY(), copy->GetY() + copy->GetN());
            record = MakeRecord(key, text, x, y, *file, objectName);
            // Constant beyond its points, as a histogram (Eval extrapolates the slope of its ends)
            return [copy, first = x.front(), last = x.back()](double r) {
                return copy->Eval(std::clamp(r, first, last));
            };
        }
        if (auto* histogram = dynamic_cast<TH1*>(object)) {
            std::shared_ptr<TH1> copy(static_cast<TH1*>(histogram->Clone()));
            copy->SetDirectory(nullptr);
            std::vector<double> x, y;
            for (int bin = 1; bin <= copy->GetNbinsX(); bin++) {
                x.push_back(copy->GetBinCenter(bin));
                y.push_back(copy->GetBinContent(bin));
            }
            record = MakeRecord(key, text, x, y, *file, objectName);
            return [copy](double r) { return copy->Interpolate(r); };
        }
        throw std::runtime_error(prefix + "no graph or histogram '" + objectName + "' in " + fileName);
    }
    // Not added to the list of functions of ROOT (several processes may have the same formula)
    auto function =
        std::make_shared<TF1>(("light_" + key).c_str(), text.c_str(), 0, maxDistance, TF1::EAddToList::kNo);
    if (!function->IsValid()) {
        throw std::runtime_error(prefix + key + " '" + text + "' is not a valid formula of x");
    }
    return [function](double r) { return function->Eval(r); };
}
}  // namespace

TRestDetectorLightCollectionProcess::TRestDetectorLightCollectionProcess() : TRestEventProcess() {
    fName = "TRestDetectorLightCollectionProcess";
}

TRestDetectorLightCollectionProcess::TRestDetectorLightCollectionProcess(const std::string& instanceName,
                                                                         const YAML::Node& node)
    : TRestEventProcess(instanceName, node) {
    LoadConfig();
}

TRestDetectorLightCollectionProcess::TRestDetectorLightCollectionProcess(const std::string& fileName,
                                                                         const std::string& sectionName)
    : TRestEventProcess(fileName, sectionName) {
    LoadConfig();
}

void TRestDetectorLightCollectionProcess::LoadConfig() {
    TRestEventProcess::LoadConfig();
    if (!fNode || fNode.IsNull()) {
        RESTError << "TRestDetectorLightCollectionProcess::LoadConfig - YAML node is missing" << RESTendl;
        return;
    }
    UpdateParamsFromYAML<TRestDetectorLightCollectionProcess>(fNode);
    const std::string prefix = "TRestDetectorLightCollectionProcess: ";
    fModel = TRestTools::NormalizeOption("model", fModel, {"localCapture", "attenuation"});
    if (fQuantumEfficiency < 0 || fQuantumEfficiency > 1) {
        throw std::runtime_error(prefix + "quantumEfficiency must be in [0, 1]");
    }
    if (fCollectionEfficiency < 0 || fCollectionEfficiency > 1) {
        throw std::runtime_error(prefix + "collectionEfficiency must be in [0, 1]");
    }
    fCapture = nullptr;
    fCollection = nullptr;
    fChannelResponses.clear();
    // Written here from the files read, never taken from the configuration (reset: not assigned, so the
    // node read from the configuration is not changed)
    fResponses.reset(YAML::Node(YAML::NodeType::Sequence));
    fNode.remove("responses");
    const bool hasChannelResponses = !fChannelResponseConfigs.empty();
    if (fModel == "localCapture") {
        if (fCollectionEfficiency != 1 || !fCollectionProbability.empty() || hasChannelResponses) {
            throw std::runtime_error(prefix +
                                     "collectionEfficiency, collectionProbability and channelResponses are "
                                     "for attenuation (in localCapture the losses are part of "
                                     "captureProbability)");
        }
        if (fMaxDistance <= 0) throw std::runtime_error(prefix + "localCapture needs maxDistance > 0");
        if (fCaptureProbability.empty()) {
            throw std::runtime_error(prefix + "localCapture needs captureProbability");
        }
        YAML::Node record;
        fCapture =
            MakeDistanceFunction("captureProbability", fCaptureProbability, fMaxDistance, prefix, record);
        if (record.IsMap()) fResponses.push_back(record);
    } else {
        if (!fCollectionProbability.empty()) {
            if (fCollectionEfficiency != 1) {
                throw std::runtime_error(prefix +
                                         "collectionEfficiency and collectionProbability cannot be given "
                                         "together (collectionProbability includes the losses)");
            }
            // The range of a formula only matters for drawing it: any distance to the readout
            YAML::Node record;
            fCollection =
                MakeDistanceFunction("collectionProbability", fCollectionProbability, 1e9, prefix, record);
            if (record.IsMap()) fResponses.push_back(record);
        }
        // The keys of each entry are checked by the field registry (an unknown key is an error)
        for (const auto& entry : fChannelResponseConfigs) {
            if (entry.fVolume.empty() || entry.fCollectionProbability.empty()) {
                throw std::runtime_error(prefix +
                                         "each entry of channelResponses needs volume and "
                                         "collectionProbability");
            }
            ChannelResponse response;
            YAML::Node record;
            response.volume = entry.fVolume;
            try {
                std::regex test(response.volume);
            } catch (const std::regex_error& error) {
                throw std::runtime_error(prefix + "channelResponses: invalid regular expression '" +
                                         response.volume + "': " + error.what());
            }
            response.function = MakeDistanceFunction("collectionProbability", entry.fCollectionProbability,
                                                     1e9, prefix, record);
            if (record.IsMap()) {
                record["volume"] = response.volume;
                fResponses.push_back(record);
            }
            fChannelResponses.push_back(response);
        }
    }
    if (fResponses.size() == 0) fResponses.reset();
    UpdateYAMLFromParams<TRestDetectorLightCollectionProcess>(fNode);
}

double TRestDetectorLightCollectionProcess::GetCaptureProbability(double distance) const {
    if (!fCapture || distance > fMaxDistance) return 0;
    return std::max(0.0, fCapture(distance));
}

double TRestDetectorLightCollectionProcess::GetCollectionProbability(int daqID, double distance) const {
    if (!fResponseOfChannel.empty() && fReadout) {
        const auto it = fResponseOfChannel.find(fReadout->GetPhysicalID(daqID));
        if (it != fResponseOfChannel.end()) {
            return std::clamp(fChannelResponses[it->second].function(distance), 0.0, 1.0);
        }
    }
    return GetCollectionProbability(distance);
}

double TRestDetectorLightCollectionProcess::GetCollectionProbability(double distance) const {
    if (fCollection) return std::clamp(fCollection(distance), 0.0, 1.0);
    const double attenuationLength = fLight ? fLight->GetAttenuationLength() : 0;
    const double attenuation = attenuationLength > 0 ? std::exp(-distance / attenuationLength) : 1.0;
    return std::clamp(fCollectionEfficiency * attenuation, 0.0, 1.0);
}

void TRestDetectorLightCollectionProcess::InitProcess() {
    const std::string user = "TRestDetectorLightCollectionProcess";
    if (!fManager) throw std::runtime_error(user + ": no TRestManager");

    fReadout = TRestDetectorReadoutManager::FindReadout(fManager, fReadoutName, user);

    // The light response: scintillation profiles, and the attenuation of the attenuation model
    fLight = nullptr;
    const auto* medium = TRestDetectorMedium::Find(*fManager, fMediumName, "light", user);
    if (medium) {
        fLight = &medium->GetLightResponse(user);
        fMediumName = medium->GetName();
    } else if (fModel == "attenuation") {
        throw std::runtime_error(user + ": the attenuation model needs a TRestDetectorMedium with light");
    }
    fWLS = nullptr;
    if (!fWLSMediumName.empty()) {
        if (fModel != "localCapture") throw std::runtime_error(user + ": wlsMedium is for localCapture");
        const auto* wlsMedium =
            TRestDetectorMedium::Find(*fManager, fWLSMediumName, "wls", user, "wlsMedium");
        fWLS = &wlsMedium->GetWLSResponse(user);
    }
    // The entry of channelResponses of each channel, by the path of its volume (the first entry matching)
    fResponseOfChannel.clear();
    if (!fChannelResponses.empty()) {
        if (fReadout->fPathToPhysicalIDMap.empty()) {
            throw std::runtime_error(user +
                                     ": channelResponses needs a readout with the volumes of its channels "
                                     "(e.g. a TRestGDMLReadout), not " +
                                     fReadout->GetName());
        }
        std::vector<std::regex> volumes;
        for (const auto& response : fChannelResponses) volumes.emplace_back(response.volume);
        std::set<size_t> used;
        for (const auto& [path, physicalID] : fReadout->fPathToPhysicalIDMap) {
            for (size_t i = 0; i < volumes.size(); i++) {
                if (!std::regex_search(path, volumes[i])) continue;
                fResponseOfChannel[physicalID] = i;
                used.insert(i);
                break;
            }
        }
        for (size_t i = 0; i < fChannelResponses.size(); i++) {
            if (used.count(i) == 0) {
                throw std::runtime_error(user + ": the volume '" + fChannelResponses[i].volume +
                                         "' of channelResponses matches no channel of " +
                                         fReadout->GetName());
            }
        }
    }
    // The stored metadata keeps the readout and medium used
    UpdateYAMLFromParams<TRestDetectorLightCollectionProcess>(fNode);

    if (fModel == "localCapture") CheckCapturedProbability();

    // Seed 0: random seed. Otherwise re-seeded at each event in ProcessEvent
    InitRandom();

    RegisterObservable("NPhotoelectrons", fNPhotoelectrons);
    RegisterObservable("NHitsWithoutChannel", fNHitsWithoutChannel);
}

void TRestDetectorLightCollectionProcess::AddPhotoelectrons(const XYZVector& position, int photoelectrons,
                                                            double time, int particleID,
                                                            TRestDetectorHitsEvent& output) {
    if (photoelectrons <= 0) return;
    const auto* profile = fLight ? fLight->GetScintillationProfile(particleID) : nullptr;
    for (int p = 0; p < photoelectrons; p++) {
        double t = time;
        if (profile) t += profile->SampleTime(fRandom);
        if (fWLS) t += fWLS->GetReemissionTime(fRandom);
        output.AddHit(position, 1.0, t, TRestDetectorHitsEvent::REST_HitType::XYZ, particleID);
    }
    fNPhotoelectrons += photoelectrons;
}

double TRestDetectorLightCollectionProcess::GetCapturedProbability(const XYZVector& position) const {
    double captured = 0;
    for (const auto& channel : fReadout->GetChannelsInRange(position, fMaxDistance)) {
        const double probability = GetCaptureProbability(channel.distance);
        if (!(probability > 0)) continue;
        if (!fWLS) {
            captured += probability;
            continue;
        }
        // As CaptureLocally: the halves of the paths reaching the photosensor of the channel
        const auto paths = fReadout->GetGuidedLightPaths(channel.daqID, position);
        captured += probability * std::min(1.0, paths.size() / 2.0);
    }
    return captured;
}

/// The worst case of the sum of the capture probabilities, checked before the event loop (it was only found
/// by ProcessEvent, maybe after hours): 21 x 21 x 21 positions in a cube of side 4 maxDistance (at most the
/// size of the channels) at the centre of the channels, where they are densest; for a regular grid of
/// fibres it spans the periods of the grid near the maximum. ProcessEvent still checks every position.
void TRestDetectorLightCollectionProcess::CheckCapturedProbability() const {
    const auto [low, high] = fReadout->GetChannelsBoundingBox();
    const XYZVector centre = 0.5 * (low + high), size = high - low;
    if (!(std::isfinite(size.X()) && std::isfinite(size.Y()) && std::isfinite(size.Z()))) return;
    const XYZVector half(std::min(size.X() / 2, 2 * fMaxDistance), std::min(size.Y() / 2, 2 * fMaxDistance),
                         std::min(size.Z() / 2, 2 * fMaxDistance));
    constexpr int kPoints = 21;
    double worst = 0;
    XYZVector worstPosition;
    for (int i = 0; i < kPoints; i++) {
        for (int j = 0; j < kPoints; j++) {
            for (int k = 0; k < kPoints; k++) {
                const XYZVector fraction(2.0 * i / (kPoints - 1) - 1, 2.0 * j / (kPoints - 1) - 1,
                                         2.0 * k / (kPoints - 1) - 1);
                const XYZVector position(centre.X() + fraction.X() * half.X(),
                                         centre.Y() + fraction.Y() * half.Y(),
                                         centre.Z() + fraction.Z() * half.Z());
                const double captured = GetCapturedProbability(position);
                if (captured > worst) {
                    worst = captured;
                    worstPosition = position;
                }
            }
        }
    }
    if (worst > 1 + 1e-9) {
        const std::string at = "(" + std::to_string(worstPosition.X()) + ", " +
                               std::to_string(worstPosition.Y()) + ", " + std::to_string(worstPosition.Z()) +
                               ") mm";
        throw std::runtime_error("TRestDetectorLightCollectionProcess '" + fName +
                                 "': the capture probabilities of the channels around " + at + " add up to " +
                                 std::to_string(worst) +
                                 ", more than 1 (captureProbability too large for the distance between "
                                 "channels)");
    }
}

void TRestDetectorLightCollectionProcess::CaptureLocally(const XYZVector& position, int photons, double time,
                                                         int particleID, TRestDetectorHitsEvent& output) {
    // The ways a photon can give a photoelectron: captured by a channel in range (multinomial: a photon is
    // captured by one channel at most), guided along one of its paths (with WLS fibres: half of the light in
    // each direction, attenuated, the end not read reflecting endReflectivity) and detected (quantum
    // efficiency). Each photon gives a photoelectron by one of them with the product of these probabilities,
    // so the photoelectrons are Binomial(photons, sum of them), each assigned to one of the ways with its
    // probability: the same distribution as drawing the capture, the transport and the detection one after
    // the other for each channel, with a draw per photoelectron instead of several per channel in range
    // (most channels of a position get none).
    struct Way {
        XYZVector position;
        double time;
        double probability;
    };
    std::vector<Way> ways;
    const double efficiency = std::min(1.0, fQuantumEfficiency);
    double captured = 0;
    for (const auto& channel : fReadout->GetChannelsInRange(position, fMaxDistance)) {
        double probability = GetCaptureProbability(channel.distance);
        if (!(probability > 0)) continue;
        if (!fWLS) {
            captured += probability;
            ways.push_back({channel.position, time, probability * efficiency});
            continue;
        }
        const auto paths = fReadout->GetGuidedLightPaths(channel.daqID, position);
        if (paths.empty()) {
            throw std::runtime_error("TRestDetectorLightCollectionProcess: the channel " +
                                     std::to_string(channel.daqID) + " of readout " + fReadout->GetName() +
                                     " has no distance to its readout (needed by wlsMedium)");
        }
        // The channel takes the halves of the paths reaching its photosensor
        probability *= std::min(1.0, paths.size() / 2.0);
        captured += probability;
        const double attenuationLength = fWLS->GetAttenuationLength();
        const double lightSpeed = fWLS->GetLightSpeed();
        for (const auto& path : paths) {
            double survival = path.reflected ? fWLS->GetEndReflectivity() : 1.0;
            if (attenuationLength > 0) survival *= std::exp(-path.distance / attenuationLength);
            const double arrival = lightSpeed > 0 ? time + path.distance / lightSpeed : time;
            ways.push_back({channel.position, arrival, probability / paths.size() * survival * efficiency});
        }
    }
    if (ways.empty()) {
        fNHitsWithoutChannel++;
        return;
    }
    if (captured > 1 + 1e-9) {
        throw std::runtime_error(
            "TRestDetectorLightCollectionProcess: the capture probabilities of the channels around a "
            "position add up to more than 1 (captureProbability too large for the distance between "
            "channels)");
    }
    // The cumulated probabilities of the ways
    std::vector<double> cumulated(ways.size());
    double total = 0;
    for (size_t k = 0; k < ways.size(); k++) {
        total += ways[k].probability;
        cumulated[k] = total;
    }
    const int photoelectrons = Binomial(fRandom, photons, std::min(1.0, total));
    if (photoelectrons <= 0) return;
    std::vector<int> counts(ways.size(), 0);
    for (int p = 0; p < photoelectrons; p++) {
        const double u = fRandom.Rndm() * total;
        const auto k = std::upper_bound(cumulated.begin(), cumulated.end(), u) - cumulated.begin();
        counts[std::min(static_cast<size_t>(k), ways.size() - 1)]++;
    }
    // In the order of the channels and paths: the output does not depend on the order of the draws
    for (size_t k = 0; k < ways.size(); k++) {
        AddPhotoelectrons(ways[k].position, counts[k], ways[k].time, particleID, output);
    }
}

void TRestDetectorLightCollectionProcess::Attenuate(const XYZVector& position, int photons, double time,
                                                    int particleID, TRestDetectorHitsEvent& output) {
    const int channel = fReadout->GetChannelFromPosition(position.X(), position.Y(), position.Z());
    if (channel < 0) {
        fNHitsWithoutChannel++;
        return;
    }
    const double distance = fReadout->GetDistanceToReadout(channel, position);
    if (std::isnan(distance)) {
        throw std::runtime_error("TRestDetectorLightCollectionProcess: the channel " +
                                 std::to_string(channel) + " of readout " + fReadout->GetName() +
                                 " has no distance to its readout (e.g. no readoutVolume)");
    }
    const double lightSpeed = fLight->GetEffectiveLightSpeed();
    // Arrival and detection in one draw: a photon gives a photoelectron with the product of their
    // probabilities (the same distribution as a binomial of the arriving photons)
    const double probability =
        std::min(1.0, GetCollectionProbability(channel, distance)) * fQuantumEfficiency;
    AddPhotoelectrons(position, Binomial(fRandom, photons, probability),
                      lightSpeed > 0 ? time + distance / lightSpeed : time, particleID, output);
}

bool TRestDetectorLightCollectionProcess::ProcessEvent(const TRestEvent& input, TRestEvent& output) {
    const auto* inputEvent = dynamic_cast<const TRestDetectorHitsEvent*>(&input);
    auto* outputEvent = dynamic_cast<TRestDetectorHitsEvent*>(&output);
    if (!inputEvent || !outputEvent) {
        throw std::runtime_error(
            "TRestDetectorLightCollectionProcess: input/output is not a TRestDetectorHitsEvent");
    }

    outputEvent->Initialize();
    outputEvent->SetEventInfo(inputEvent);
    SeedRandom(*inputEvent);
    fNPhotoelectrons = 0;
    fNHitsWithoutChannel = 0;

    for (size_t n = 0; n < inputEvent->GetNumberOfHits(); n++) {
        const int photons = static_cast<int>(std::lround(inputEvent->GetEnergy(n)));
        if (photons <= 0) continue;
        if (fModel == "localCapture") {
            CaptureLocally(inputEvent->GetPosition(n), photons, inputEvent->GetTime(n),
                           inputEvent->GetParticleID(n), *outputEvent);
        } else {
            Attenuate(inputEvent->GetPosition(n), photons, inputEvent->GetTime(n),
                      inputEvent->GetParticleID(n), *outputEvent);
        }
    }

    RESTDebug << "TRestDetectorLightCollectionProcess: event " << inputEvent->GetID() << ", "
              << fNPhotoelectrons << " photoelectrons, " << fNHitsWithoutChannel << " hits without channel"
              << RESTendl;
    return outputEvent->GetNumberOfHits() > 0;
}
