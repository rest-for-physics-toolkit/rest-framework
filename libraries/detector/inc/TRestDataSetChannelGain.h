#ifndef TRESTDATASETCHANNELGAIN_H
#define TRESTDATASETCHANNELGAIN_H

#include <ROOT/RVec.hxx>
#include <map>
#include <string>
#include <vector>

#include "TRestDataSetProcess.h"

class TRestDetectorReadout;

/// \class TRestDataSetChannelGain
/// \brief Relative gain of each readout channel from the events of a peak (e.g. 55Fe), a process of
/// TRestDataSetProcessManager; the gains are given to the simulation by TRestDetectorHitsToSignalProcess
/// (`channelGains`).
///
/// The parameters (YAML keys), the fit and an example are described in the class documentation
/// (TRestDataSetChannelGain.cxx).
///
/// \author JuanAn García <juanangp@unizar.es>
class TRestDataSetChannelGain : public TRestDataSetProcess {
   protected:
    /// \brief Fits the gains on the events of the reference (FitGains), with the readout of the reference
    /// to group the channels.
    void ComputeParameters(const TRestDataSet& reference, ROOT::RDF::RNode frame) override;

   public:
    /// Column with the DAQ channel of each signal of the event (RVec<int>)
    std::string fIdColumn = "rawToSignal_SignalsID";
    /// Column with the amplitude of each signal of the event (RVec<double>), in the order of fIdColumn
    std::string fAmplitudeColumn = "rawToSignal_SignalsMaxAmplitude";
    /// Readout (instance in the TRestDetectorReadoutManager of the reference) grouping the channels; empty:
    /// the data readout of the manager
    std::string fReadout = "";
    /// DAQ channels not fitted (gain 1), e.g. dead channels
    std::vector<int> fExcludeChannels = {};
    /// Minimum number of events with a signal of a channel to fit its gain (otherwise 1)
    int fMinEntries = 100;
    /// Result: DAQ channels, sorted
    std::vector<int> fChannels = {};
    /// Result: relative gain of each channel of fChannels (its amplitudes are proportional to it)
    std::vector<double> fGains = {};
    /// Result: events of the fit with a signal of each channel of fChannels
    std::vector<int> fEntries = {};
    /// Result: number of events of the fit
    int fEvents = 0;

    /// \brief Result of FitGains.
    struct Gains {
        std::vector<int> channels;  ///< DAQ channels with a signal in the events of the fit, sorted
        std::vector<double> gains;  ///< Relative gain of each channel (1 if it is not fitted)
        std::vector<int> entries;   ///< Events of the fit with a signal of each channel
        int events = 0;             ///< Events of the fit
    };

    /// \brief Group of a channel (FitGains): the coordinates of its position (GetPositionFromChannel) that
    /// are defined, as bits (1: x, 2: y, 4: z), e.g. the X strips (x only) and the Y strips (y only) of a
    /// Micromegas; 0 without readout; -1 if the channel is not in the readout.
    static int ChannelGroup(const TRestDetectorReadout* readout, int daqID);

    /// \brief Least squares fit of the gains: in each event (with signals in every group) the amplitudes
    /// of each group of channels divided by their gains should add up to the same value, the mean total
    /// amplitude of the events divided by the number of groups.
    /// \param ids DAQ channels of the signals of each event
    /// \param amplitudes Amplitudes of the signals of each event, in the order of ids
    /// \param readout Readout grouping the channels (ChannelGroup); nullptr: a single group
    /// \param exclude Channels not fitted (gain 1)
    /// \param minEntries Minimum number of events with a signal of a channel to fit it
    /// \return The gains, normalized so that the mean corrected total amplitude is the uncorrected one;
    /// throws if a fitted gain is not positive
    static Gains FitGains(const std::vector<ROOT::RVec<int>>& ids,
                          const std::vector<ROOT::RVec<double>>& amplitudes,
                          const TRestDetectorReadout* readout, const std::vector<int>& exclude = {},
                          int minEntries = 1);

    TRestDataSetChannelGain();  ///< Default constructor.
    /// \brief Constructs from a YAML node (LoadConfig).
    TRestDataSetChannelGain(const std::string& instanceName, const YAML::Node& node);

    /// \brief Returns the class name, "TRestDataSetChannelGain".
    std::string GetClassName() const override { return "TRestDataSetChannelGain"; }
    /// \brief Reads and checks the parameters.
    void LoadConfig() override;

    /// \brief Adds the column `<name>_Amplitudes`: the amplitudes of fAmplitudeColumn divided by the gain
    /// of their channel (GetGain), to check the fit on the dataset.
    void Apply(TRestDataSet& dataSet) const override;

    /// \brief Relative gain of a DAQ channel, 1 if it is not in fChannels.
    double GetGain(int daqID) const;
    /// \brief The relative gains by DAQ channel.
    std::map<int, double> GetGains() const;
    /// \brief Name of the column added by Apply, `<name>_Amplitudes`.
    std::string GetAmplitudesColumn() const { return fName + "_Amplitudes"; }
};

#endif
