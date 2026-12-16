#ifndef TRESTDETECTORHITSDRIFTPROCESS_H
#define TRESTDETECTORHITSDRIFTPROCESS_H

#include <memory>
#include <string>
#include <vector>

#include "TRandom3.h"
#include "TRestDetectorDriftResponse.h"
#include "TRestEventProcess.h"

class TRestDetectorChargeResponse;
class TRestDetectorReadout;

/// \class TRestDetectorHitsDriftProcess
/// \brief Converts the energy deposits of a TRestDetectorHitsEvent into ionization electrons and drifts
/// them to the readout (position on the readout, arrival time) through a TRestDetectorMedium at its drift
/// field, or with a drift response computed by restGarfield in a field map (TRestDetectorDriftResponse,
/// `responseFile`; replaces the legacy TRestDetectorElectronDiffusionProcess and
/// TRestDetectorGarfieldDriftProcess).
///
/// The parameters (YAML keys), the observables and an example are described in the class documentation
/// (TRestDetectorHitsDriftProcess.cxx).
///
/// \author Javier Galán <javier.galan@unizar.es>
/// \author Damien Neyret
/// \author JuanAn García <juanangp@unizar.es>
class TRestDetectorHitsDriftProcess : public TRestEventProcess {
   private:
    const TRestDetectorReadout* fReadout = nullptr;
    const TRestDetectorChargeResponse* fCharge = nullptr;
    std::shared_ptr<const TRestDetectorDriftResponse> fResponse;  //!
    TRandom3 fRandom;                                             //!
    /// Hits removed in the event: outside the drift volume or the grid of the response (or without a
    /// distance to the readout)
    int fNHitsOutside = 0;  //!

   public:
    /// Values accepted by fFluctuations
    inline static const std::vector<std::string> kFluctuations = {"fano", "poisson", "none"};

    /// Name of the readout (in TRestDetectorReadoutManager) that gives the drift distance. It can be
    /// omitted if the manager contains a single readout.
    std::string fReadoutName = "";

    /// Name of the TRestDetectorMedium (with `charge`). Empty: the only medium with `charge`.
    std::string fMediumName = "";

    /// Fluctuation of the number of electrons: fano (gaussian with the medium Fano factor), poisson or none.
    std::string fFluctuations = "fano";

    /// Maximum number of electrons per event (0: no limit). Above it, each electron carries the energy of
    /// several (as legacy, an effective W-value), to limit the processing time.
    int fMaxHits = 1000;

    /// `responseFile`: file of a drift response in a field map (restGarfield, `drift` key of
    /// TRestDetectorTransportManager). Empty: the uniform drift field of the medium
    std::string fResponseFile = "";

    /// Diffusion of the electrons (default). False: each hit is projected whole on the readout at its drift
    /// time (no electrons nor diffusion; the fluctuation of its charge and the mean attachment are kept)
    bool fDiffusion = true;

    /// Constant gaussian spread (mm, sigma) of each diffused electron along the readout plane, added to the
    /// transversal diffusion (sigma^2 = transSpread^2 + transDiff^2 * distance): a width that does not
    /// depend on the drift distance (e.g. spread of the avalanche). 0: none
    TRestWithUnits fTransSpread = 0;

    /// Constant gaussian spread (mm, sigma) of each diffused electron along the drift, in its arrival time
    /// (spread / drift velocity), added to the longitudinal diffusion: e.g. the spread of the times of the
    /// electronics, independent of the drift distance. 0: none
    TRestWithUnits fLongSpread = 0;

    /// Seed of the random generator (0: random seed). Otherwise the generator is re-seeded at each event
    /// with TRestEvent::EventSeed (seed, process name, event and subevent IDs): independent of the threads.
    unsigned long fSeed = 0;

    /// Transport: given, the value used instead of the one of the medium; negative (default), the one of the
    /// medium at its drift field. Written with the value used (without responseFile, which replaces them).
    /// Longitudinal diffusion (sqrt(cm))
    double fLongitudinalDiffusion = -1;
    /// Transversal diffusion (sqrt(cm)); negative: the one of the medium
    double fTransversalDiffusion = -1;
    /// Attachment (1/cm); negative: the one of the medium
    double fAttachment = -1;
    /// Drift velocity (mm/us), arrival time of each electron; negative: the one of the medium
    TRestWithUnits fDriftVelocity = -1;

    /// \brief Default constructor (no configuration).
    TRestDetectorHitsDriftProcess();
    /// \brief Builds the process from an in-memory YAML section (LoadConfig).
    TRestDetectorHitsDriftProcess(const std::string& instanceName, const YAML::Node& node);
    /// \brief Builds the process from the section sectionName of a YAML file (LoadConfig).
    TRestDetectorHitsDriftProcess(const std::string& fileName, const std::string& sectionName);

    /// \brief Reads the parameters from the YAML node.
    void LoadConfig() override;
    /// \brief Gets the readout and the charge response of the medium (wValue > 0, and fanoFactor > 0 with
    /// fano fluctuations) and either reads the drift response of responseFile or needs a drift velocity of
    /// the medium and writes the transport used to the metadata. Throws if one of them is missing, with
    /// responseFile and diffusion false, or with a negative spread or a spread without the gaussian
    /// diffusion (responseFile or diffusion false). Registers the observable NHitsOutside.
    void InitProcess() override;
    /// \brief Converts the hits into drifted electrons (see the class description).
    /// \return false if no electron survives.
    bool ProcessEvent(const TRestEvent& input, TRestEvent& output) override;
    /// \brief Nothing to do at the end of the processing.
    void EndProcess() override {}

    /// \brief Input event type, "TRestDetectorHitsEvent".
    std::string GetInputEvent() const override { return "TRestDetectorHitsEvent"; }
    /// \brief Output event type, "TRestDetectorHitsEvent".
    std::string GetOutputEvent() const override { return "TRestDetectorHitsEvent"; }

    /// \brief Returns the class name, "TRestDetectorHitsDriftProcess".
    std::string GetClassName() const override { return "TRestDetectorHitsDriftProcess"; }
};

#endif
