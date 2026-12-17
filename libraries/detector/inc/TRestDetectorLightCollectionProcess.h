#ifndef TRESTDETECTORLIGHTCOLLECTIONPROCESS_H
#define TRESTDETECTORLIGHTCOLLECTIONPROCESS_H

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "Math/Vector3D.h"
#include "TRandom3.h"
#include "TRestEventProcess.h"

class TRestDetectorHitsEvent;
class TRestDetectorLightResponse;
class TRestDetectorWLSResponse;
class TRestDetectorReadout;

/// \class TRestDetectorLightChannelResponse
/// \brief An entry of `channelResponses` of TRestDetectorLightCollectionProcess (keys volume and
/// collectionProbability): the collection probability of the channels of some volumes.
class TRestDetectorLightChannelResponse : public TRestMetadata {
   public:
    /// `volume`: regular expression of the paths of the volumes of the channels
    std::string fVolume = "";
    /// `collectionProbability`: probability versus the distance (mm), a formula or "file.root:name"
    std::string fCollectionProbability = "";

    /// \brief Builds an empty entry.
    TRestDetectorLightChannelResponse();
    /// \brief Builds the entry from its YAML node (LoadConfig).
    TRestDetectorLightChannelResponse(const std::string& name, const YAML::Node& node);
    /// \brief Reads the entry keys.
    void LoadConfig() override;
    /// \brief Nothing to initialise.
    void Initialize() override {}
    /// \brief Returns the class name, "TRestDetectorLightChannelResponse".
    std::string GetClassName() const override { return "TRestDetectorLightChannelResponse"; }
};

/// \class TRestDetectorLightCollectionProcess
/// \brief Collection of the scintillation photons of the hits (TRestDetectorScintillationProcess) by the
/// readout channels and their detection: one hit per photoelectron, with its time (scintillation profile of
/// the particle, transport and re-emission in the fibres), for the response of the photosensor
/// (TRestDetectorPhotosensorProcess) and TRestDetectorHitsToSignalProcess. A model for each kind of
/// scintillator: `localCapture` (opaque scintillator, the channels near the photons
/// capture them with a probability that depends on the distance, e.g. the fibres of LiquidO) or
/// `attenuation` (transparent scintillator, the photons reach the readout of their channel attenuated and
/// delayed with the distance, e.g. a veto or a NaI crystal with its PMT).
///
/// The parameters (YAML keys), the observables and an example are described in the class documentation
/// (TRestDetectorLightCollectionProcess.cxx).
///
/// \author Luis Obis <luis.antonio.obis@gmail.com>
/// \author JuanAn García <juanangp@unizar.es>
class TRestDetectorLightCollectionProcess : public TRestEventProcess {
   private:
    const TRestDetectorReadout* fReadout = nullptr;
    const TRestDetectorLightResponse* fLight = nullptr;
    const TRestDetectorWLSResponse* fWLS = nullptr;
    /// Capture probability versus the distance (mm), built from captureProbability (localCapture)
    std::function<double(double)> fCapture;  //!
    /// Collection probability versus the distance (mm), built from collectionProbability (attenuation)
    std::function<double(double)> fCollection;  //!
    /// An entry of channelResponses: the collection probability of the channels of some volumes
    struct ChannelResponse {
        std::string volume;                      ///< Regular expression of the paths of the channel volumes
        std::function<double(double)> function;  ///< Probability versus the distance (mm)
    };
    std::vector<ChannelResponse> fChannelResponses;  //!
    /// Entry of fChannelResponses of each physical ID matched by one (InitProcess); the others use
    /// collectionProbability or collectionEfficiency
    std::map<int, size_t> fResponseOfChannel;  //!
    TRandom3 fRandom;                          //!

    /// Observables
    double fNPhotoelectrons = 0;   //!
    int fNHitsWithoutChannel = 0;  //!

    /// \brief Photoelectrons of the photons reaching a photosensor (Binomial(photons, quantumEfficiency)).
    int Detect(int photons);
    /// \brief Adds a hit per photoelectron at a channel position: the arrival time of its photon plus its
    /// emission time (scintillation profile of the particle) and the re-emission of the wavelength shifter,
    /// with charge 1.
    void AddPhotoelectrons(const ROOT::Math::XYZVector& position, int photoelectrons, double time,
                           int particleID, TRestDetectorHitsEvent& output);

    /// \brief Probability that a photon at `position` is captured by a channel in range (localCapture): the
    /// sum of captureProbability of the channels, with wlsMedium the halves of the paths reaching each one.
    double GetCapturedProbability(const ROOT::Math::XYZVector& position) const;
    /// \brief Throws if the captured probability exceeds 1 at a sample of positions around the centre of the
    /// channels (localCapture), before the event loop.
    void CheckCapturedProbability() const;

    /// \brief The photoelectrons of the photons of a hit captured by the channels in range (localCapture),
    /// with the particle of the hit.
    void CaptureLocally(const ROOT::Math::XYZVector& position, int photons, double time, int particleID,
                        TRestDetectorHitsEvent& output);
    /// \brief The photoelectrons of the photons of a hit reaching the readout of its channel (attenuation),
    /// with the particle of the hit.
    void Attenuate(const ROOT::Math::XYZVector& position, int photons, double time, int particleID,
                   TRestDetectorHitsEvent& output);

   public:
    /// `model`: "localCapture" or "attenuation"
    std::string fModel = "localCapture";

    /// Name of the readout (in TRestDetectorReadoutManager) that collects the light. It can be omitted if
    /// the manager contains a single readout.
    std::string fReadoutName = "";

    /// Name of the TRestDetectorMedium with the light response: the scintillation time profiles and, for
    /// attenuation, attenuationLength and effectiveLightSpeed. Empty: the only medium with `light` (none for
    /// localCapture: no emission time).
    std::string fMediumName = "";

    /// `captureProbability` (localCapture): probability that a photon produced at a distance r (mm) from a
    /// channel is captured by it and reaches its photosensor, a ROOT formula of x = r (e.g.
    /// "0.03*exp(-x*x/200)") or a graph or histogram of a ROOT file, "file.root:name" (e.g. from an optical
    /// simulation of Geant4). With wlsMedium, the probability that the fibre of the channel captures it (the
    /// guiding to the photosensor is then given by the `wls` response)
    std::string fCaptureProbability = "";

    /// `wlsMedium` (localCapture): name of the TRestDetectorMedium of the fibres, whose `wls` response gives
    /// the attenuation and delay of the captured light along the fibre (half in each direction, the end not
    /// read reflecting endReflectivity of it) to its read end and the re-emission time. Empty: none.
    std::string fWLSMediumName = "";

    /// `maxDistance` (localCapture): channels farther than this collect no light
    TRestWithUnits fMaxDistance = 0;

    /// `collectionEfficiency` (attenuation): probability that a photon reaches the readout of its channel
    /// apart from the attenuation in the medium: the losses at the walls of the scintillator (reflections,
    /// wrapping) and in the coupling to the photosensor (e.g. a light guide). In localCapture they are part
    /// of captureProbability.
    double fCollectionEfficiency = 1;

    /// `collectionProbability` (attenuation): probability that a photon produced at a distance d (mm) from
    /// the readout of its channel reaches it, a ROOT formula of x = d or a graph or histogram of a ROOT
    /// file, "file.root:name" (e.g. from restG4Optics). It replaces collectionEfficiency exp(-d /
    /// attenuationLength): the attenuation of the medium is then not applied. Empty: not used.
    std::string fCollectionProbability = "";

    /// `channelResponses` (attenuation): a list of {volume, collectionProbability}, the collection
    /// probability of the channels whose volume path (TRestDetectorReadout::fPathToPhysicalIDMap, e.g. of a
    /// TRestGDMLReadout) matches the regular expression `volume` (the first entry matching wins), e.g. a
    /// response of restG4Optics for each length of the vetoes. The other channels use collectionProbability
    /// or collectionEfficiency. Each entry must match a channel.
    std::vector<TRestDetectorLightChannelResponse> fChannelResponseConfigs;

    /// `responses`, written by the process (not an input): each probability read from a file
    /// ("file.root:name"), with its key, its volume (channelResponses), the points read (`distance` in mm,
    /// `probability`) and the `generator` of the file (restG4Optics: program, date, code), so the stored
    /// metadata of a run keeps the curve it used
    YAML::Node fResponses;

    /// `quantumEfficiency`: probability that a photon reaching the photosensor (SiPM, PMT) of a channel gives
    /// a photoelectron
    double fQuantumEfficiency = 1;

    /// Seed of the random generator (0: random seed). Otherwise the generator is re-seeded at each event
    /// with TRestEvent::EventSeed (seed, process name, event and subevent IDs): independent of the threads.
    unsigned long fSeed = 0;

    /// \brief Default constructor (no configuration).
    TRestDetectorLightCollectionProcess();
    /// \brief Builds the process from an in-memory YAML section (LoadConfig).
    TRestDetectorLightCollectionProcess(const std::string& instanceName, const YAML::Node& node);
    /// \brief Builds the process from the section sectionName of a YAML file (LoadConfig).
    TRestDetectorLightCollectionProcess(const std::string& fileName, const std::string& sectionName);

    /// \brief Reads the parameters; throws if the model is unknown, quantumEfficiency or
    /// collectionEfficiency is not in [0, 1], for localCapture if maxDistance is not positive,
    /// captureProbability is not a valid formula or graph, or collectionEfficiency, collectionProbability or
    /// channelResponses is given, and for attenuation if collectionProbability or an entry of
    /// channelResponses is not a valid formula or graph, or collectionProbability is given with
    /// collectionEfficiency.
    void LoadConfig() override;
    /// \brief Gets the readout, the light response of the medium (needed for attenuation) and the wls
    /// response of wlsMedium, assigns the entries of channelResponses to the channels (throws if the readout
    /// has no channel volumes or an entry matches none), and registers the observables NPhotoelectrons and
    /// NHitsWithoutChannel.
    void InitProcess() override;
    /// \brief Distributes the photons of each hit among the channels collecting them and converts them into
    /// photoelectrons, a hit each.
    /// \return false if the event has no photoelectrons.
    bool ProcessEvent(const TRestEvent& input, TRestEvent& output) override;
    /// \brief Nothing to do at the end of the processing.
    void EndProcess() override {}

    /// \brief Capture probability at a distance (mm) from a channel (localCapture; 0 beyond maxDistance).
    double GetCaptureProbability(double distance) const;
    /// \brief Probability that a photon at a distance (mm) from the readout of its channel reaches it
    /// (attenuation): collectionProbability, else collectionEfficiency exp(-distance / attenuationLength)
    /// with the light response of the medium (known after InitProcess). In [0, 1].
    double GetCollectionProbability(double distance) const;
    /// \brief The same for a DAQ channel: its entry of channelResponses if any (after InitProcess), else
    /// GetCollectionProbability(distance). In [0, 1].
    double GetCollectionProbability(int daqID, double distance) const;

    /// \brief Input event type, "TRestDetectorHitsEvent".
    std::string GetInputEvent() const override { return "TRestDetectorHitsEvent"; }
    /// \brief Output event type, "TRestDetectorHitsEvent".
    std::string GetOutputEvent() const override { return "TRestDetectorHitsEvent"; }

    /// \brief Returns the class name, "TRestDetectorLightCollectionProcess".
    std::string GetClassName() const override { return "TRestDetectorLightCollectionProcess"; }
};

#endif
