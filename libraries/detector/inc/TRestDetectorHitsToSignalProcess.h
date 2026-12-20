#ifndef TRESTDETECTORHITSTOSIGNALPROCESS_H
#define TRESTDETECTORHITSTOSIGNALPROCESS_H

#include <map>
#include <set>
#include <string>
#include <vector>

#include "Math/Vector3D.h"
#include "TRestEventProcess.h"

class TRestDetectorReadout;

/// \class TRestDetectorHitsToSignalProcess
/// \brief Collects the hits of a TRestDetectorHitsEvent in the readout channels: a TRestDetectorSignalEvent
/// with the charge (energy) of each channel versus the time of its hits (generic: no drift).
///
/// The parameters (YAML keys), the observables and an example are described in the class documentation
/// (TRestDetectorHitsToSignalProcess.cxx).
///
/// \author Javier Galán <javier.galan@unizar.es>
/// \author JuanAn García <juanangp@unizar.es>
class TRestDetectorHitsToSignalProcess : public TRestEventProcess {
   private:
    const TRestDetectorReadout* fReadout = nullptr;
    /// Hits without channel in the event
    int fNHitsRejected = 0;  //!
    /// Hits on a dead channel in the event
    int fNHitsDead = 0;  //!
    /// fDeadChannels, for the lookup
    std::set<int> fDeadSet;  //!
    /// Gain of each DAQ channel read from fChannelGains (1 for the others)
    std::map<int, double> fChannelGainOf;  //!

    /// \brief The live channels around a position on a dead channel: the channels of 8 points in the plane of
    /// the readout at the smallest distance (steps of 1/20 of the pixel, up to 5 pixels) where any of them is
    /// live, a channel repeated once per point (its share of the transferred charge). Empty if none is found.
    std::vector<int> GetLiveChannelsAround(const ROOT::Math::XYZVector& position) const;

   public:
    /// Name of the readout (in TRestDetectorReadoutManager). It can be omitted if the manager contains a
    /// single readout.
    std::string fReadoutName = "";
    /// Time bin of the signals: the times are rounded down to multiples of it (0: exact times)
    TRestWithUnits<REST_Units::Time> fSampling = 0;  // us
    /// DAQ channels that collect no charge (e.g. a strip disconnected from the detector, floating)
    std::vector<int> fDeadChannels;
    /// Fraction of the charge of a hit on a dead channel collected by the live channels around it (the rest
    /// is lost)
    double fDeadChannelTransfer = 0;
    /// Dataset processed by a TRestDataSetChannelGain (e.g. the gains of the strips measured in a
    /// calibration): the charge of each channel is multiplied by its relative gain; empty: none
    std::string fChannelGains = "";
    /// Name of the TRestDataSetChannelGain in fChannelGains; empty: the first one
    std::string fChannelGainsName = "";

    /// \brief Default constructor (no configuration).
    TRestDetectorHitsToSignalProcess();
    /// \brief Builds the process from an in-memory YAML section (LoadConfig).
    TRestDetectorHitsToSignalProcess(const std::string& instanceName, const YAML::Node& node);
    /// \brief Builds the process from the section sectionName of a YAML file (LoadConfig).
    TRestDetectorHitsToSignalProcess(const std::string& fileName, const std::string& sectionName);

    /// \brief Reads the parameters from the YAML node.
    void LoadConfig() override;
    /// \brief Gets the readout, checks sampling (>= 0), the dead channels (in the readout) and
    /// deadChannelTransfer (in [0, 1]), reads the gains of channelGains and registers the observables
    /// NHitsRejected and NHitsDead.
    void InitProcess() override;
    /// \brief Adds the energy of each hit to the signal of its channel at its time (see the class
    /// description).
    /// \return false if the event has no signals.
    bool ProcessEvent(const TRestEvent& input, TRestEvent& output) override;
    /// \brief Nothing to do at the end of the processing.
    void EndProcess() override {}

    /// \brief Input event type, "TRestDetectorHitsEvent".
    std::string GetInputEvent() const override { return "TRestDetectorHitsEvent"; }
    /// \brief Output event type, "TRestDetectorSignalEvent".
    std::string GetOutputEvent() const override { return "TRestDetectorSignalEvent"; }

    /// \brief Returns the class name, "TRestDetectorHitsToSignalProcess".
    std::string GetClassName() const override { return "TRestDetectorHitsToSignalProcess"; }
};

#endif
