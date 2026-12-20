#ifndef TRESTGEANT4OPTICSMANAGER_H
#define TRESTGEANT4OPTICSMANAGER_H

#include <memory>
#include <string>
#include <vector>

#include "TRestMetadata.h"

class TFile;
class TGraphErrors;
class TH2D;

/// \class TRestGeant4OpticsFibre
/// \brief The `fibre` response of a TRestGeant4OpticsManager (restG4Optics): the probability that a photon
/// produced in the scintillator at a distance r from the axis of a fibre is captured by it (it leaves the
/// fibre by one of its ends), versus r. It is the captureProbability of TRestDetectorLightCollectionProcess
/// (localCapture with wlsMedium: the transport along the fibre is given by its `wls` response).
///
/// restG4Optics takes the axis, the length and the radius of the fibre from its solid in the GDML; the
/// photons are emitted at `nodes` distances from the axis, the middles of equal steps from the radius of
/// the fibre to maxDistance, along a line transverse to the fibre at its middle.
///
///    fibre:
///      volume: "fibreVolume"   # physical volume of the fibre in the GDML
///      maxDistance: 30 mm
///      nodes: 30               # default
///      photons: 100000         # per node, default
///
/// \author JuanAn García <juanangp@unizar.es>
class TRestGeant4OpticsFibre : public TRestMetadata {
   public:
    /// `volume`: physical volume of the fibre in the GDML
    std::string fVolume = "";
    /// `maxDistance`: largest distance (mm) of the emission points from the axis of the fibre
    TRestWithUnits<REST_Units::Length> fMaxDistance = 0;
    /// `nodes`: number of emission distances
    int fNodes = 30;
    /// `photons`: photons emitted at each node
    int fPhotons = 100000;

    /// \brief Builds an empty configuration.
    TRestGeant4OpticsFibre();
    /// \brief Builds the configuration from a `fibre` node (LoadConfig).
    TRestGeant4OpticsFibre(const std::string& instanceName, const YAML::Node& node);

    /// \brief Returns the class name, "TRestGeant4OpticsFibre".
    std::string GetClassName() const override { return "TRestGeant4OpticsFibre"; }
    /// \brief Reads the configuration; throws without volume, or if maxDistance, nodes or photons are not
    /// > 0.
    void LoadConfig() override;
    /// \brief Nothing to initialise.
    void Initialize() override {}

    /// \brief Emission distances (mm) from the axis of a fibre of a radius (mm): the middles of `nodes`
    /// equal steps from the radius to maxDistance. Throws if the radius is not in [0, maxDistance).
    std::vector<double> GetDistances(double radius) const;
};

/// \class TRestGeant4OpticsScintillator
/// \brief The `scintillator` response of a TRestGeant4OpticsManager (restG4Optics): the probability that a
/// photon produced in a scintillator reaches its photosensor, versus the distance of the emission point to
/// the origin of the readout volume (as TRestGDMLReadout::GetDistanceToReadout). It is the
/// collectionProbability of TRestDetectorLightCollectionProcess (attenuation), for any shape: a veto bar,
/// a NaI crystal...
///
/// restG4Optics emits `photons` photons from each of `points` points uniform in the volume, and counts
/// those entering readoutVolume; the points are grouped in `distanceBins` equal bins of the distance, from
/// the closest to the farthest point of the volume.
///
///    scintillator:
///      volume: "scintillator"        # as the volume and readoutVolume of the TRestGDMLReadout
///      readoutVolume: "lightGuide"
///      points: 10000                 # default
///      photons: 100                  # per point, default
///      distanceBins: 30              # default
///
/// \author JuanAn García <juanangp@unizar.es>
class TRestGeant4OpticsScintillator : public TRestMetadata {
   public:
    /// `volume`: physical volume of the scintillator in the GDML
    std::string fVolume = "";
    /// `readoutVolume`: physical volume of the photosensor (or of the light guide to it)
    std::string fReadoutVolume = "";
    /// `points`: emission points, uniform in the volume
    int fPoints = 10000;
    /// `photons`: photons emitted at each point
    int fPhotons = 100;
    /// `distanceBins`: bins of the distance to the readout volume
    int fDistanceBins = 30;

    /// \brief Builds an empty configuration.
    TRestGeant4OpticsScintillator();
    /// \brief Builds the configuration from a `scintillator` node (LoadConfig).
    TRestGeant4OpticsScintillator(const std::string& instanceName, const YAML::Node& node);

    /// \brief Returns the class name, "TRestGeant4OpticsScintillator".
    std::string GetClassName() const override { return "TRestGeant4OpticsScintillator"; }
    /// \brief Reads the configuration; throws without volume or readoutVolume, if they are the same, or if
    /// points, photons or distanceBins are not > 0.
    void LoadConfig() override;
    /// \brief Nothing to initialise.
    void Initialize() override {}
};

/// \class TRestGeant4OpticsResponse
/// \brief The result of restG4Optics: photons emitted and detected (and the arrival times of the detected
/// ones) in equal bins of the distance, written to the response file as a graph of the probability versus
/// the distance and a histogram of the arrival time versus the distance. Without Geant4: restG4Optics fills
/// it (Add), one response per thread merged in a fixed order (Merge).
class TRestGeant4OpticsResponse {
   public:
    /// \brief A bin of the distance
    struct Bin {
        double fDistanceSum = 0;     ///< Sum of the distances (mm) of the photons emitted
        long long fEmitted = 0;      ///< Photons emitted
        long long fDetected = 0;     ///< Photons detected
        std::vector<double> fTimes;  ///< Arrival times (us) of the detected photons
    };

    /// \brief Bins of a response: `bins` equal bins from minDistance to maxDistance (mm). Throws if not
    /// bins > 0 and minDistance < maxDistance.
    TRestGeant4OpticsResponse(double minDistance, double maxDistance, int bins);

    /// \brief Bin of a distance (mm), -1 out of the range (maxDistance in the last bin).
    int GetBin(double distance) const;
    /// \brief Adds the photons emitted at a point at a distance (mm) and the arrival times (us) of those
    /// detected. Throws if the distance is out of the range or more photons are detected than emitted.
    void Add(double distance, long long emitted, const std::vector<double>& arrivalTimes);
    /// \brief Adds the bins of another response with the same bins (another thread). Throws if the bins
    /// differ.
    void Merge(const TRestGeant4OpticsResponse& other);

    /// \brief The bins.
    const std::vector<Bin>& GetBins() const { return fBins; }
    /// \brief Range of the distance (mm).
    double GetMinDistance() const { return fMinDistance; }
    /// \brief Range of the distance (mm).
    double GetMaxDistance() const { return fMaxDistance; }

    /// \brief Graph of the probability (detected / emitted) versus the mean distance (mm) of the photons of
    /// each bin with photons emitted, with binomial errors: as read by TRestDetectorLightCollectionProcess.
    std::unique_ptr<TGraphErrors> MakeGraph(const std::string& name) const;
    /// \brief Histogram of the arrival time (us, timeBins bins from 0 to the latest arrival) versus the
    /// distance (mm, the bins of the response), counts per photon detected.
    std::unique_ptr<TH2D> MakeTimeHistogram(const std::string& name, int timeBins) const;

    /// \brief Writes the graph `name` and the histogram `name_time` to a file, and its metadata (e.g. the
    /// configuration and the generator) in RESTMetadataStore under `name`.
    void Write(TFile* file, const std::string& name, const YAML::Node& metadata, int timeBins) const;

   private:
    double fMinDistance = 0;
    double fMaxDistance = 0;
    std::vector<Bin> fBins;
};

/// \class TRestGeant4OpticsManager
/// \brief Top section of a restG4Optics configuration (as TRestGeant4Manager for restG4): the geometry,
/// the response file and one response, `fibre` (TRestGeant4OpticsFibre) or `scintillator`
/// (TRestGeant4OpticsScintillator). The response is named as its volume (GetResponseName: the graph
/// `<name>` and the histogram `<name>_time` of the response file, see TRestGeant4OpticsResponse), e.g.
/// `collectionProbability: "NaI_collection.root:crystal"`.
///
/// The GDML has the optical properties of the materials (RINDEX, ABSLENGTH, RAYLEIGH, WLSABSLENGTH,
/// WLSCOMPONENT, WLSTIMECONSTANT, the emission spectrum SCINTILLATIONCOMPONENT1 of the scintillator) and
/// the optical surfaces; the photons are emitted with the spectrum of the material of the emission volume.
///
///    optics:
///      class: "TRestGeant4OpticsManager"
///      gdml: "NaI.gdml"
///      responseFile: "NaI_collection.root"
///      seed: 1             # default
///      timeBins: 100       # default
///      scintillator:
///        volume: "crystal"
///        readoutVolume: "pmt"
///
/// \author JuanAn García <juanangp@unizar.es>
class TRestGeant4OpticsManager : public TRestMetadata {
   public:
    /// `gdml`: geometry with the optical properties
    std::string fGdml = "";
    /// `responseFile`: ROOT file of the response
    std::string fResponseFile = "";
    /// `responseName`: name of the response in the file (letters, digits, _ and -), e.g. one per kind of
    /// veto in the same file. Empty: the last level of the volume (GetResponseName)
    std::string fResponseName = "";
    /// `seed`: seed of the simulation (> 0); each node or point has its own, derived from it
    unsigned long fSeed = 1;
    /// `timeBins`: bins of the arrival time in the histogram of the response
    int fTimeBins = 100;
    /// `overwrite`: compute the response again if it is already in the response file
    bool fOverwrite = false;
    /// `fibre`: a fibre response
    YAML::Node fFibreNode;
    /// `scintillator`: a scintillator response
    YAML::Node fScintillatorNode;

    /// Response created from fFibreNode (nullptr without it)
    std::unique_ptr<TRestGeant4OpticsFibre> fFibre;  //!
    /// Response created from fScintillatorNode (nullptr without it)
    std::unique_ptr<TRestGeant4OpticsScintillator> fScintillator;  //!

    /// \brief Builds the manager from an in-memory YAML section (LoadConfig).
    TRestGeant4OpticsManager(const std::string& instanceName, const YAML::Node& node);
    /// \brief Builds the manager from the section sectionName of a YAML file (LoadConfig).
    TRestGeant4OpticsManager(const std::string& fileName, const std::string& sectionName);
    ~TRestGeant4OpticsManager() override;

    /// \brief Returns the class name, "TRestGeant4OpticsManager".
    std::string GetClassName() const override { return "TRestGeant4OpticsManager"; }
    /// \brief Creates the response; throws without gdml or responseFile, if seed or timeBins are not > 0,
    /// unless exactly one of fibre and scintillator is given, if responseName has other characters than
    /// letters, digits, _ and -, or if without it the volume gives no name.
    void LoadConfig() override;
    /// \brief Nothing to initialise.
    void Initialize() override {}
    /// \brief Prints the configuration and that of the response.
    void PrintMetadata() const override;

    /// \brief Name of the response: responseName, else the last level of the expression of its volume,
    /// only its letters, digits, _ and - (e.g. "scintillator" for "veto([0-9])/scintillator$").
    std::string GetResponseName() const;
    /// \brief Seed of the node or point index: a function of the seed and the index, the same on every
    /// platform and with any number of threads (> 0).
    unsigned long GetSeed(size_t index) const;
};

#endif
