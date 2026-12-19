/// \class TRestDataSetChannelGain
///
/// Relative gain of each readout channel, a process of TRestDataSetProcessManager: measures the gain
/// differences between channels (e.g. the strips of a Micromegas) with the events of a peak of known
/// energy, e.g. a 55Fe calibration. The gains are given to the simulation by
/// TRestDetectorHitsToSignalProcess (`channelGains`, the dataset processed by this process), which
/// multiplies the charge of each channel by its gain; the data are not corrected for them (the energy of
/// the events is corrected by position with a gain map, TRestDataSetGainMap).
///
/// The reference (referenceFileName with the cuts, see TRestDataSetProcess) must contain the DAQ channel
/// and the amplitude of each signal of the event (`idColumn`, `amplitudeColumn`: the observables SignalsID
/// and SignalsMaxAmplitude of TRestRawToDetectorSignalProcess), and the cuts should select the events of
/// the peak (e.g. the calibrated energy around 5.9 keV in a fiducial region).
///
/// ### Fit
/// The channels are grouped by the coordinates of their position that are defined (ChannelGroup): the X
/// strips and the Y strips of a Micromegas form two groups, the pixels of a pixelated readout one; a single
/// group without readout in the reference. In an event of the peak each group collects on average the
/// same charge (the electrons reach the X or the Y pixels with the same probability), so the gain
/// corrections c_i minimize, over the events with signals in every group,
///
///     sum over events and groups g of (sum over the channels i of g of c_i a_i - K / G)^2
///
/// with a_i the amplitudes, G the number of groups and K the mean total amplitude of the events in the
/// channels of the readout (linear least squares, the normal equations solved by a Cholesky
/// decomposition). The channels in
/// `excludeChannels` (e.g. dead ones), not in the readout or with fewer than `minEntries` events keep the
/// gain 1. The corrections are then scaled so that the mean corrected total amplitude is K, and the gain of
/// each channel is the inverse of its correction (its amplitudes are proportional to it): a simulation
/// with the gains keeps its energy scale.
///
/// ### Parameters
/// * idColumn ("rawToSignal_SignalsID"), amplitudeColumn ("rawToSignal_SignalsMaxAmplitude"): the
///   columns with the channels (RVec<int>) and the amplitudes (RVec<double>) of the signals.
/// * readout: the readout grouping the channels (instance in the TRestDetectorReadoutManager of the
///   reference); empty: the data readout of the manager (its `readout`, or the only one).
/// * excludeChannels: DAQ channels not fitted (gain 1).
/// * minEntries: minimum number of events with a signal of a channel to fit it (100).
/// * referenceFileName, cuts: see TRestDataSetProcess.
///
/// ### Results
/// channels (DAQ channels, sorted), gains (the relative gain of each one: its amplitudes are proportional
/// to it), entries (events of the fit with a signal of each one), events (events of the fit);
/// referenceUsed and parametersFileName (see TRestDataSetProcess).
///
/// The column added, for all the events, is `<name>_Amplitudes`: the amplitudes divided by the gains of
/// their channels (corrected), e.g. to check the balance of the groups.
///
/// Example (in a TRestDataSetProcessManager), the gains of a calibration:
///
///    peak:
///      class: "TRestCut"
///      conditions:
///        energy: "calib_Energy > 5.2 && calib_Energy < 6.6"
///    ...
///    channelGain:
///      class: "TRestDataSetChannelGain"
///      cuts: ["fiducial", "peak"]
///      excludeChannels: [4443, 4476, 4602]
///
/// and in the simulation of the response:
///
///    hitsToSignal:
///      class: "TRestDetectorHitsToSignalProcess"
///      channelGains: "Dataset_Calibration_MM_ChannelGain.root"
///
/// Replaces the legacy TRestDetectorSingleChannelAnalysisProcess (the relative gain of each channel from
/// the spectrum of the events where it is the largest, applied to the signals of the data): a dataset
/// process, a least squares fit of all the channels together, the groups balanced, and the gains given to
/// the simulation instead of correcting the data.

#include "TRestDataSetChannelGain.h"

#include <TDecompChol.h>
#include <TMatrixDSym.h>
#include <TVectorD.h>

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <string>

#include "TRestDataSet.h"
#include "TRestDetectorReadout.h"
#include "TRestDetectorReadoutManager.h"

static const bool TRestDataSetChannelGain_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    using C = TRestDataSetChannelGain;
    reg.RegisterField<C>("idColumn", &C::fIdColumn);
    reg.RegisterField<C>("amplitudeColumn", &C::fAmplitudeColumn);
    reg.RegisterField<C>("readout", &C::fReadout);
    reg.RegisterField<C>("excludeChannels", &C::fExcludeChannels);
    reg.RegisterField<C>("minEntries", &C::fMinEntries);
    reg.RegisterField<C>("channels", &C::fChannels);
    reg.RegisterField<C>("gains", &C::fGains);
    reg.RegisterField<C>("entries", &C::fEntries);
    reg.RegisterField<C>("events", &C::fEvents);
    return true;
}();

namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestDataSetChannelGain", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestDataSetChannelGain>(instanceName, params);
        });
    return true;
}();
}  // namespace

TRestDataSetChannelGain::TRestDataSetChannelGain() : TRestDataSetProcess() {
    fName = "TRestDataSetChannelGain";
}

TRestDataSetChannelGain::TRestDataSetChannelGain(const std::string& instanceName, const YAML::Node& node)
    : TRestDataSetProcess(instanceName, node) {
    LoadConfig();
}

void TRestDataSetChannelGain::LoadConfig() {
    UpdateParamsFromYAML<TRestDataSetChannelGain>(fNode);
    CheckBaseConfig();
    const std::string context = "TRestDataSetChannelGain '" + fName + "'";
    if (fIdColumn.empty() || fAmplitudeColumn.empty())
        throw std::runtime_error(context + ": idColumn and amplitudeColumn are needed");
    if (fMinEntries < 1) throw std::runtime_error(context + ": minEntries must be at least 1");
    if (fChannels.size() != fGains.size() || fChannels.size() != fEntries.size())
        throw std::runtime_error(context + ": channels, gains and entries must have the same size");
    UpdateYAMLFromParams<TRestDataSetChannelGain>(fNode);
}

int TRestDataSetChannelGain::ChannelGroup(const TRestDetectorReadout* readout, int daqID) {
    if (!readout) return 0;
    if (!readout->IsChannelConnected(daqID)) return -1;
    const auto position = readout->GetPositionFromChannel(daqID);
    return (std::isfinite(position.X()) ? 1 : 0) | (std::isfinite(position.Y()) ? 2 : 0) |
           (std::isfinite(position.Z()) ? 4 : 0);
}

TRestDataSetChannelGain::Gains TRestDataSetChannelGain::FitGains(
    const std::vector<ROOT::RVec<int>>& ids, const std::vector<ROOT::RVec<double>>& amplitudes,
    const TRestDetectorReadout* readout, const std::vector<int>& exclude, int minEntries) {
    if (ids.size() != amplitudes.size())
        throw std::runtime_error("TRestDataSetChannelGain: channels and amplitudes of different events");

    // The group of each channel (-1: not in the readout, not fitted) and the groups present
    std::map<int, int> group;
    std::set<int> groups;
    for (size_t e = 0; e < ids.size(); e++) {
        if (ids[e].size() != amplitudes[e].size())
            throw std::runtime_error("TRestDataSetChannelGain: channels and amplitudes of different sizes");
        for (const int id : ids[e]) {
            if (group.count(id)) continue;
            group[id] = ChannelGroup(readout, id);
            if (group[id] >= 0) groups.insert(group[id]);
        }
    }

    // The events with signals in every group, the entries of each channel and the mean total amplitude of
    // the channels in the readout (the others are not in the group sums: they would bias the target)
    std::vector<size_t> used;
    std::map<int, int> entries;
    double total = 0;
    for (size_t e = 0; e < ids.size(); e++) {
        std::set<int> present;
        for (const int id : ids[e])
            if (group[id] >= 0) present.insert(group[id]);
        if (present.size() != groups.size() || groups.empty()) continue;
        used.push_back(e);
        for (size_t s = 0; s < ids[e].size(); s++) {
            entries[ids[e][s]]++;
            if (group[ids[e][s]] >= 0) total += amplitudes[e][s];
        }
    }

    Gains result;
    result.events = static_cast<int>(used.size());
    for (const auto& [id, g] : group) {
        result.channels.push_back(id);
        result.gains.push_back(1);
        result.entries.push_back(entries.count(id) ? entries[id] : 0);
    }
    if (used.empty()) return result;
    const double target = total / used.size() / groups.size();

    // The fitted channels: in the readout, not excluded and with enough entries
    const std::set<int> excluded(exclude.begin(), exclude.end());
    std::map<int, int> index;
    for (const auto& [id, g] : group) {
        if (g >= 0 && !excluded.count(id) && entries[id] >= minEntries) {
            const int n = static_cast<int>(index.size());
            index[id] = n;
        }
    }
    const int n = static_cast<int>(index.size());
    if (n == 0) return result;

    // Normal equations: sum over events and groups of (sum c_i a_i + fixed - target)^2
    TMatrixDSym matrix(n);
    TVectorD vector(n);
    for (const size_t e : used) {
        std::map<int, std::vector<std::pair<int, double>>> fitted;  // group: (index, amplitude)
        std::map<int, double> fixed;                                // group: amplitudes with gain 1
        for (size_t s = 0; s < ids[e].size(); s++) {
            const int id = ids[e][s], g = group[id];
            if (g < 0) continue;
            const auto it = index.find(id);
            if (it == index.end()) {
                fixed[g] += amplitudes[e][s];
            } else {
                fitted[g].emplace_back(it->second, amplitudes[e][s]);
            }
        }
        for (const auto& [g, terms] : fitted) {
            const double rest = target - fixed[g];
            for (const auto& [i, ai] : terms) {
                vector(i) += ai * rest;
                for (const auto& [j, aj] : terms) matrix(i, j) += ai * aj;
            }
        }
    }
    TDecompChol cholesky(matrix);
    if (!cholesky.Decompose())
        throw std::runtime_error("TRestDataSetChannelGain: the least squares matrix is singular");
    bool ok = false;
    const TVectorD solution = cholesky.Solve(vector, ok);
    if (!ok) throw std::runtime_error("TRestDataSetChannelGain: the least squares fit failed");

    // Scale of the fitted gains: the mean corrected total amplitude (in the readout) is the uncorrected one
    double fittedSum = 0, fixedSum = 0;
    for (const size_t e : used) {
        for (size_t s = 0; s < ids[e].size(); s++) {
            if (group[ids[e][s]] < 0) continue;
            const auto it = index.find(ids[e][s]);
            if (it == index.end()) {
                fixedSum += amplitudes[e][s];
            } else {
                fittedSum += solution(it->second) * amplitudes[e][s];
            }
        }
    }
    const double scale = fittedSum > 0 ? (total - fixedSum) / fittedSum : 1;
    for (size_t c = 0; c < result.channels.size(); c++) {
        const auto it = index.find(result.channels[c]);
        if (it == index.end()) continue;
        const double correction = scale * solution(it->second);
        if (!(correction > 0)) {
            throw std::runtime_error("TRestDataSetChannelGain: correction " + std::to_string(correction) +
                                     " of the channel " + std::to_string(result.channels[c]) +
                                     " (more events or a larger minEntries)");
        }
        result.gains[c] = 1 / correction;  // the amplitudes are proportional to the gain
    }
    return result;
}

void TRestDataSetChannelGain::ComputeParameters(const TRestDataSet& reference, ROOT::RDF::RNode frame) {
    const std::string context = "TRestDataSetChannelGain '" + fName + "'";
    // The readout of the reference groups the channels; without it, a single group
    const TRestDetectorReadout* readout = nullptr;
    const auto managers = reference.GetMetadataOfType<TRestDetectorReadoutManager>();
    if (managers.size() == 1) {
        std::string name = fReadout;
        readout = managers.front()->SelectReadout(name, context);
    } else if (!fReadout.empty() || managers.size() > 1) {
        throw std::runtime_error(context + ": the dataset " + reference.fInputFileName + " has " +
                                 std::to_string(managers.size()) +
                                 " TRestDetectorReadoutManager (one expected)");
    } else {
        RESTWarning << context << ": no readout in the reference, the channels in a single group" << RESTendl;
    }

    std::vector<ROOT::RVec<int>> ids;
    std::vector<ROOT::RVec<double>> amplitudes;
    try {
        auto idsResult = frame.Take<ROOT::RVec<int>>(fIdColumn);
        auto amplitudesResult = frame.Take<ROOT::RVec<double>>(fAmplitudeColumn);
        ids = *idsResult;
        amplitudes = *amplitudesResult;
    } catch (const std::exception& e) {
        throw std::runtime_error(context + ": the columns " + fIdColumn + " (RVec<int>) and " +
                                 fAmplitudeColumn + " (RVec<double>) are needed: " + e.what());
    }

    const auto gains = FitGains(ids, amplitudes, readout, fExcludeChannels, fMinEntries);
    fChannels = gains.channels;
    fGains = gains.gains;
    fEntries = gains.entries;
    fEvents = gains.events;
    if (fEvents == 0) throw std::runtime_error(context + ": no events with signals in every group");
    for (size_t c = 0; c < fChannels.size(); c++) {
        if (fGains[c] < 0.5 || fGains[c] > 2) {
            RESTWarning << context << ": gain " << fGains[c] << " of the channel " << fChannels[c] << " ("
                        << fEntries[c] << " events)" << RESTendl;
        }
    }
    UpdateYAMLFromParams<TRestDataSetChannelGain>(fNode);
}

double TRestDataSetChannelGain::GetGain(int daqID) const {
    const auto it = std::lower_bound(fChannels.begin(), fChannels.end(), daqID);
    if (it == fChannels.end() || *it != daqID) return 1;
    return fGains[it - fChannels.begin()];
}

std::map<int, double> TRestDataSetChannelGain::GetGains() const {
    std::map<int, double> gains;
    for (size_t c = 0; c < fChannels.size(); c++) gains[fChannels[c]] = fGains[c];
    return gains;
}

void TRestDataSetChannelGain::Apply(TRestDataSet& dataSet) const {
    ROOT::RDF::RNode frame = dataSet.GetDataFrame();
    // The gains copied: the data frame can be used after this process
    const std::map<int, double> gains = GetGains();
    auto correct = [gains](const ROOT::RVec<int>& ids, const ROOT::RVec<double>& amplitudes) {
        ROOT::RVec<double> corrected(amplitudes.size());
        for (size_t s = 0; s < amplitudes.size() && s < ids.size(); s++) {
            const auto it = gains.find(ids[s]);
            corrected[s] = amplitudes[s] / (it == gains.end() ? 1 : it->second);
        }
        return corrected;
    };
    frame = DefineColumn(frame, GetAmplitudesColumn(), correct, {fIdColumn, fAmplitudeColumn});
    dataSet.SetDataFrame(frame, {GetAmplitudesColumn()});
}
