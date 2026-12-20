#ifndef TRESGEANT4QUENCHINGPROCESS_H
#define TRESGEANT4QUENCHINGPROCESS_H

#include <set>
#include <string>
#include <vector>

#include "TRestEventProcess.h"
class TRestGeant4Event;
class TRestGeant4Metadata;

/// \class TRestGeant4QuenchingInfo
/// \brief An entry of the `volume` list of TRestGeant4QuenchingProcess: the volumes (`name`, a regular
/// expression) and their quenching `model`, with the Birks parameters (0: the ones of the process).
class TRestGeant4QuenchingInfo : public TRestMetadata {
   public:
    /// `name`: regular expression of physical volume names (or, if none matches, of logical ones)
    std::string fVolume = "";
    /// `model`: lindhard or birks, required
    std::string fModel = "";
    /// `birksConstant` (mm/keV, 0: the process one)
    TRestWithUnits<REST_Units::Length / REST_Units::Energy> fBirksConstant = 0;
    /// `birksFallbackStepLength` (mm, 0: the process one)
    TRestWithUnits<REST_Units::Length> fBirksFallbackStepLength = 0;

    /// \brief Entry with the default values.
    TRestGeant4QuenchingInfo();
    /// \brief Entry configured from an element of `volume`.
    TRestGeant4QuenchingInfo(const std::string& name, const YAML::Node& node);
    /// \brief Reads the fields, checks `model` and writes them back.
    void LoadConfig() override;
    /// \brief No-op.
    void Initialize() override {}
    /// \brief Returns "TRestGeant4QuenchingInfo".
    std::string GetClassName() const override { return "TRestGeant4QuenchingInfo"; }
};

/// \class TRestGeant4QuenchingProcess
/// \brief Quenching of the energy deposits of a TRestGeant4Event: the energy of the hits in the selected
/// volumes is replaced by the visible one, and the deposited energies of the event (total, per volume,
/// per volume, particle and process, per track and in the sensitive volumes) are recomputed from the
/// hits.
///
/// Models, per volume:
/// - `lindhard`: nuclear recoils. The hits of a nucleus track (PDG 10LZZZAAAI, alphas included) or of a
///   proton are multiplied by the Lindhard factor of the track: the one of its initial kinetic energy, with
///   its own A and Z (A = Z = 1 for a proton), the same for all its hits. The other particles (electrons,
///   gammas, neutrons...) are not quenched. A stopped-recoil approximation: the energy the recoil gives to
///   explicit secondaries (delta electrons) is not quenched, a recoil leaving the volume keeps the factor
///   of its full energy, and an energy deposited by Geant4 at the hadronic step without a recoil track is
///   not quenched.
/// - `birks`: Birks law, factor 1 / (1 + kB dE/dx) with dE/dx the hit energy over the step length (the
///   distance to the previous hit of the track in the same volume, birksFallbackStepLength for the first
///   one). Not applied to gamma, opticalphoton, geantino, chargedgeantino and neutrinos.
///
/// Only the volumes given are quenched, each one with its model (required): those of `volume` and, with
/// `model`, all the other volumes of the geometry; the rest keep their energy. The expressions are resolved
/// to volume IDs at InitProcess as in TRestGeant4AnalysisProcess, also the volumes inside an assembly
/// (Geant4 name av_<n>_impr_<n>_<logical>_pv_<n>) whose logical volume matches; a later entry overrides an
/// earlier one. A `volume` expression that matches no volume of the geometry throws at InitProcess.
///
///     quenching:
///       class: "TRestGeant4QuenchingProcess"
///       birksConstant: 0.000126            # mm/keV, default of the volumes
///       birksFallbackStepLength: 0.5 mm    # default of the volumes
///       applyToHitEnergies: true           # false: the hits keep their energy
///       model: "lindhard"                  # optional: the other volumes of the geometry
///       volume:
///         - name: "gasVolume"
///           model: "lindhard"
///         - name: "^scintillatorVolume"
///           model: "birks"
///           birksConstant: 0.0001      # mm/keV
///       observables: ["all"]
///
/// Observables: sensitiveVolumeEnergyBefore and sensitiveVolumeEnergyAfter (keV, energy in the sensitive
/// volumes before and after the quenching) and sensitiveQuenched (1 if they differ by more than 0.01 keV,
/// 0 otherwise). It throws at initialization if the run has no TRestGeant4Metadata or if the simulation
/// was made with storeTracks: false (the event energies are recomputed from the hits); a volume entry
/// without model is a configuration error; an expression without matching volume is reported as an error
/// and skipped.
///
/// \author Luis Obis <luis.antonio.obis@gmail.com>
/// \author JuanAn García <juanangp@unizar.es>
class TRestGeant4QuenchingProcess : public TRestEventProcess {
   private:
    struct QuenchingObservables {
        double sensitiveQuenched = 0.0;
        double sensitiveVolumeEnergyBefore = 0.0;
        double sensitiveVolumeEnergyAfter = 0.0;

        void clear() {
            sensitiveQuenched = 0.0;
            sensitiveVolumeEnergyBefore = 0.0;
            sensitiveVolumeEnergyAfter = 0.0;
        }
    };

    QuenchingObservables fObs;

   public:
    /// The quenching of a volume ID: its model and Birks parameters
    struct VolumeQuenching {
        enum Model { kNone, kLindhard, kBirks };
        Model model = kNone;
        double birksConstant = 0;            ///< mm/keV
        double birksFallbackStepLength = 0;  ///< mm
    };

   private:
    /// The quenching of each volume ID (indexed by the ID), resolved from the expressions (InitProcess)
    std::vector<VolumeQuenching> fVolumeQuenching;  //!
    /// The volume IDs of the sensitive volumes of the metadata (InitProcess)
    std::set<int> fSensitiveVolumeIDs;  //!

   public:
    std::vector<TRestGeant4QuenchingInfo> fUserVolumes;  ///< `volume`: the volume entries

    std::set<std::string> fVolumes;  ///< The names of the volumes quenched (InitProcess)

    /// `birksConstant`: default Birks constant of the volumes (mm/keV, equivalent to 0.126 mm/MeV)
    TRestWithUnits<REST_Units::Length / REST_Units::Energy> fBirksConstant = 0.000126;
    /// mm, the Birks step length of a hit is its distance to the previous hit of the track; this one if
    /// there is none in the same volume (first hit of the track)
    TRestWithUnits<REST_Units::Length> fBirksFallbackStepLength = 0.5;
    /// `model`: lindhard or birks for all the volumes of the geometry not given in `volume` (with the
    /// Birks parameters of the process); empty: only the volumes of `volume` are quenched
    std::string fModel = "";
    /// `applyToHitEnergies`: if true the hit energies are replaced by the visible ones (the event energies
    /// are recomputed in any case)
    bool fApplyToHitEnergies = true;

    /// The simulation metadata: that of the run (InitProcess) or, without one, the one given
    TRestGeant4Metadata* fGeant4Metadata = nullptr;

    /// \brief The names of the volumes quenched
    std::set<std::string> GetVolumes() const { return fVolumes; }
    /// \brief The quenching of a volume ID (model kNone if the volume is not quenched)
    const VolumeQuenching& GetVolumeQuenching(int volumeID) const;

    /// \brief Process without configuration.
    TRestGeant4QuenchingProcess();
    /// \brief Process configured from a YAML node (the pipeline section).
    TRestGeant4QuenchingProcess(const std::string& instanceName, const YAML::Node& node);
    /// \brief Process configured from the section `sectionName` of a YAML file.
    TRestGeant4QuenchingProcess(const std::string& fileName, const std::string& sectionName);

    /// \brief Reads the common process keys, `volume`, `birksConstant`, `birksFallbackStepLength` and
    /// `applyToHitEnergies`; the volume entries without Birks parameters take the process ones.
    virtual void LoadConfig() override;
    /// \brief Gets the TRestGeant4Metadata of the run, registers the observables and resolves the volume
    /// expressions with its geometry (model and Birks parameters of each volume). Throws without metadata
    /// or if the simulation has no tracks (storeTracks: false).
    void InitProcess() override;
    /// \brief Copies the input event to the output, quenches the energy of its hits in the selected
    /// volumes and recomputes the event energies.
    /// \return Always true (the event is not rejected).
    bool ProcessEvent(const TRestEvent& input, TRestEvent& output) override;
    /// \brief No-op.
    void EndProcess() override;

    /// \brief Returns "TRestGeant4Event".
    std::string GetInputEvent() const override { return "TRestGeant4Event"; }
    /// \brief Returns "TRestGeant4Event" (the input with the quenched energies).
    std::string GetOutputEvent() const override { return "TRestGeant4Event"; }

    /// \brief Returns "TRestGeant4QuenchingProcess".
    std::string GetClassName() const override { return "TRestGeant4QuenchingProcess"; }
    // void PrintMetadata() override;
};

#endif
