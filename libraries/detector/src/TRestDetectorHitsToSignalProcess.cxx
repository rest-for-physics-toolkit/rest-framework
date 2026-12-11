/// \class TRestDetectorHitsToSignalProcess
/// Converts a TRestDetectorHitsEvent into a TRestDetectorSignalEvent: the energy of each hit is added to the
/// signal of the readout channel at its position (TRestDetectorReadout::GetChannelFromPosition), at the
/// time of the hit. It is generic: the hits must already be where and when they are collected, e.g. the
/// electrons drifted to the readout plane at their arrival time (TRestDetectorHitsDriftProcess) or the
/// deposits of a scintillator read as a whole. Hits without channel are rejected and counted in the
/// observable NHitsRejected.
///
/// With sampling > 0 the times are rounded down to multiples of it (fewer points per signal); otherwise the
/// times are exact. Events without signals are rejected.
///
/// Dead channels (deadChannels, DAQ IDs) collect no charge, e.g. a strip disconnected from the detector,
/// floating (its electronics may still read a small induced signal, not simulated). A fraction
/// deadChannelTransfer of the charge of a hit on a dead channel is collected by the live channels around it,
/// the rest is lost: the charge goes to the channels of 8 points around the hit in the plane of the readout,
/// at the smallest distance where any of them is live (in steps of a tenth of the pixel), shared by the
/// points of live channels. The hits on dead channels are counted in the observable NHitsDead.
///
/// With channelGains, a dataset processed by a TRestDataSetChannelGain (the relative gain of each channel
/// measured in a calibration of the data), the charge of each channel is multiplied by its gain (1 for the
/// channels not in it), so the simulation has the gain differences between the channels of the detector;
/// channelGainsName chooses the process in the dataset (the first one if empty). The data are not
/// corrected for them (the energy is corrected by position with TRestDataSetGainMap).
///
/// Differences with legacy: the drift (projection on the readout, drift time and drift volume cuts) is done
/// by TRestDetectorHitsDriftProcess, there is no light-speed time for veto channels (they go in their own
/// pipeline; the light has its own processes), no readout planes loop and the sampling is optional.
///
/// Parameters: readout (empty: the data readout of the TRestDetectorReadoutManager), sampling (0),
/// deadChannels (none), deadChannelTransfer (0, in [0, 1]), channelGains (none), channelGainsName.
///
/// Example:
///
///    hitsToSignal:
///      class: "TRestDetectorHitsToSignalProcess"
///      deadChannels: [4443, 4476, 4602]
///      deadChannelTransfer: 0.1
///      channelGains: "Dataset_Calibration_MM_ChannelGain.root"  # optional
///      observables:
///        - "NHitsRejected"
///        - "NHitsDead"

#include "TRestDetectorHitsToSignalProcess.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <string>

#include "TRestDataSetChannelGain.h"
#include "TRestDetectorHitsEvent.h"
#include "TRestDetectorReadout.h"
#include "TRestDetectorReadoutManager.h"
#include "TRestDetectorSignalEvent.h"
#include "TRestManager.h"
#include "TRestRun.h"

using ROOT::Math::XYZVector;

static const bool TRestDetectorHitsToSignalProcess_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    using P = TRestDetectorHitsToSignalProcess;
    reg.RegisterField<P>("readout", &P::fReadoutName);
    reg.RegisterField<P>("sampling", &P::fSampling);
    reg.RegisterField<P>("deadChannels", &P::fDeadChannels);
    reg.RegisterField<P>("deadChannelTransfer", &P::fDeadChannelTransfer);
    reg.RegisterField<P>("channelGains", &P::fChannelGains);
    reg.RegisterField<P>("channelGainsName", &P::fChannelGainsName);
    return true;
}();

namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestDetectorHitsToSignalProcess", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestDetectorHitsToSignalProcess>(instanceName, params);
        });
    return true;
}();
}  // namespace

TRestDetectorHitsToSignalProcess::TRestDetectorHitsToSignalProcess() : TRestEventProcess() {
    fName = "TRestDetectorHitsToSignalProcess";
}

TRestDetectorHitsToSignalProcess::TRestDetectorHitsToSignalProcess(const std::string& instanceName,
                                                                   const YAML::Node& node)
    : TRestEventProcess(instanceName, node) {
    LoadConfig();
}

TRestDetectorHitsToSignalProcess::TRestDetectorHitsToSignalProcess(const std::string& fileName,
                                                                   const std::string& sectionName)
    : TRestEventProcess(fileName, sectionName) {
    LoadConfig();
}

void TRestDetectorHitsToSignalProcess::LoadConfig() {
    TRestEventProcess::LoadConfig();
    if (!fNode || fNode.IsNull()) {
        RESTError << "TRestDetectorHitsToSignalProcess::LoadConfig - YAML node is missing" << RESTendl;
        return;
    }
    UpdateParamsFromYAML<TRestDetectorHitsToSignalProcess>(fNode);
    UpdateYAMLFromParams<TRestDetectorHitsToSignalProcess>(fNode);
}

void TRestDetectorHitsToSignalProcess::InitProcess() {
    if (fSampling < 0) throw std::runtime_error("TRestDetectorHitsToSignalProcess: sampling must be >= 0");
    if (!fManager) throw std::runtime_error("TRestDetectorHitsToSignalProcess: no TRestManager");

    auto* readouts =
        dynamic_cast<TRestDetectorReadoutManager*>(fManager->GetMetadataClass("TRestDetectorReadoutManager"));
    if (!readouts) {
        throw std::runtime_error("TRestDetectorHitsToSignalProcess: no TRestDetectorReadoutManager found");
    }
    fReadout = readouts->SelectReadout(fReadoutName, "TRestDetectorHitsToSignalProcess");
    // The stored metadata keeps the readout used
    UpdateYAMLFromParams<TRestDetectorHitsToSignalProcess>(fNode);

    if (!(fDeadChannelTransfer >= 0 && fDeadChannelTransfer <= 1)) {
        throw std::runtime_error("TRestDetectorHitsToSignalProcess: deadChannelTransfer must be in [0, 1]");
    }
    fDeadSet.clear();
    for (const int daqID : fDeadChannels) {
        if (!fReadout->IsChannelConnected(daqID)) {
            throw std::runtime_error("TRestDetectorHitsToSignalProcess: dead channel " +
                                     std::to_string(daqID) + " is not a channel of the readout");
        }
        fDeadSet.insert(daqID);
    }

    fChannelGainOf.clear();
    if (!fChannelGains.empty()) {
        TRestDataSetChannelGain channelGain;
        channelGain.ReadFromFile(fChannelGains, fChannelGainsName);
        fChannelGainOf = channelGain.GetGains();
        RESTInfo << "TRestDetectorHitsToSignalProcess: gains of " << fChannelGainOf.size()
                 << " channels from " << fChannelGains << RESTendl;
    }

    RegisterObservable("NHitsRejected", fNHitsRejected);
    RegisterObservable("NHitsDead", fNHitsDead);
}

std::vector<int> TRestDetectorHitsToSignalProcess::GetLiveChannelsAround(const XYZVector& position) const {
    // Two axes of the plane of the readout at the position (the XY plane if the readout has no normal)
    XYZVector normal = fReadout->GetReadoutNormal(position);
    if (normal.R() == 0) normal = XYZVector(0, 0, 1);
    XYZVector u = normal.Cross(XYZVector(1, 0, 0));
    if (u.R() < 1e-6) u = normal.Cross(XYZVector(0, 1, 0));
    u = u.Unit();
    const XYZVector v = normal.Cross(u).Unit();

    // Steps of a tenth of the pixel containing the position, up to ten pixels
    double step = 0.01;  // mm, if the channel is not a volume of the geometry
    TRestDetectorReadout::PixelPosition pixel;
    if (fReadout->GetPixelPosition(position, pixel)) {
        const double half = std::min(pixel.halfSize.X(), pixel.halfSize.Y());
        if (half > 0) step = 0.1 * half;
    }
    constexpr int kDirections = 8;
    constexpr int kSteps = 100;
    std::vector<int> channels;
    for (int s = 1; s <= kSteps && channels.empty(); s++) {
        for (int k = 0; k < kDirections; k++) {
            const double angle = 2 * M_PI * k / kDirections;
            const XYZVector point = position + s * step * (std::cos(angle) * u + std::sin(angle) * v);
            const int daqID = fReadout->GetChannelFromPosition(point.X(), point.Y(), point.Z());
            if (daqID >= 0 && !fDeadSet.count(daqID)) channels.push_back(daqID);
        }
    }
    return channels;
}

bool TRestDetectorHitsToSignalProcess::ProcessEvent(const TRestEvent& input, TRestEvent& output) {
    const auto* hitsEvent = dynamic_cast<const TRestDetectorHitsEvent*>(&input);
    auto* signalEvent = dynamic_cast<TRestDetectorSignalEvent*>(&output);
    if (!hitsEvent || !signalEvent) {
        throw std::runtime_error(
            "TRestDetectorHitsToSignalProcess: input/output is not a TRestDetectorHitsEvent/"
            "TRestDetectorSignalEvent");
    }

    signalEvent->Initialize();
    signalEvent->SetEventInfo(hitsEvent);

    // Charge of each channel versus the time, sorted
    std::map<int, std::map<double, double>> charges;
    fNHitsRejected = 0;
    fNHitsDead = 0;
    // Consecutive hits at the same position (e.g. the photoelectrons of a channel) share its channel
    XYZVector lastPosition;
    int lastChannel = -1;
    bool hasLast = false;
    for (size_t n = 0; n < hitsEvent->GetNumberOfHits(); n++) {
        const XYZVector position = hitsEvent->GetPosition(n);
        double time = hitsEvent->GetTime(n);
        if (!hasLast || position != lastPosition) {
            lastChannel = fReadout->GetChannelFromPosition(position.X(), position.Y(), position.Z());
            lastPosition = position;
            hasLast = true;
        }
        const int daqID = lastChannel;
        if (daqID < 0) {
            fNHitsRejected++;
            continue;
        }
        if (fSampling > 0) time = std::floor(time / fSampling) * fSampling;
        if (fDeadSet.count(daqID)) {
            fNHitsDead++;
            if (fDeadChannelTransfer > 0) {
                const auto around = GetLiveChannelsAround(position);
                for (const int live : around) {
                    charges[live][time] += fDeadChannelTransfer * hitsEvent->GetEnergy(n) / around.size();
                }
            }
            continue;
        }
        charges[daqID][time] += hitsEvent->GetEnergy(n);
    }

    for (const auto& [daqID, points] : charges) {
        std::vector<std::pair<double, double>> signal(points.begin(), points.end());
        const auto channelGain = fChannelGainOf.find(daqID);
        if (channelGain != fChannelGainOf.end()) {
            for (auto& point : signal) point.second *= channelGain->second;
        }
        signalEvent->AddSignal(daqID, signal);
    }

    RESTDebug << "TRestDetectorHitsToSignalProcess: " << signalEvent->GetNumberOfSignals() << " signals, "
              << fNHitsRejected << " hits rejected, " << fNHitsDead << " on dead channels" << RESTendl;
    return signalEvent->GetNumberOfSignals() > 0;
}
