/// \class TRestRawSignalTimeShiftProcess
/// Time offsets of the acquisition between blocks of channels (e.g. AGET chips of one card that
/// stop sampling a clock cycle apart): measures the time of each block in each event and delays the
/// signals of each block by a whole number of samples.
///
/// **Measurement.** In each event, the time of a block is the mean peak time (in samples, the maximum
/// of the points over threshold interpolated with its neighbours) of its signals with points over threshold,
/// weighted by their amplitudes (that maximum over the baseline), before any shift: the observable
/// `BlockTimes` (a value per block of `channels`, -1 without signals). The points over threshold are found
/// as in the zero suppression of TRestRawToDetectorSignalProcess, with the same keys (`baselineRange`,
/// `baselineOption`, `integralRange`, `pointsThreshold`, `signalThreshold`, `pointsOverThreshold`,
/// `nPointsFlat`): with the values of the analysis, the noise of the channels without charge is not taken
/// as a signal. The blocks of different `group` see the same charge at the same time (e.g. the X and the Y
/// strips of a Micromegas), so the times of a pair of them differ by their offsets.
///
/// **Correction.** The shift of each block is its `shift`, or, with `shiftsFile`, measured on that file: a
/// run processed by this process with the observable BlockTimes, e.g. a calibration (instance
/// `shiftsName`, this one if empty; its events selected by `shiftsCut`, an expression of its analysis
/// tree). For each pair of blocks a, b of different groups, the median m_ab of T_a - T_b over the n_ab
/// events with signals in both (robust to the events with noise or a second pulse in a block); the offsets
/// o (samples) minimize sum n_ab (m_ab - (o_a - o_b))^2 (the offset of the first block with entries 0); the
/// shift of a block is minus its offset rounded (a warning when an offset is more than `maxResidual`
/// samples from a whole number, e.g. events with and without the offset mixed). The same shifts are applied
/// to all the events of the run processed: the calibration again and the background of its period. Sample
/// i of a shifted signal becomes sample i + shift, the samples moved out of the window are lost and the
/// ones left empty take the value of the first (or last) sample. A channel in no block is not changed; a
/// channel in two blocks or an inverted range is an error. The event is never dropped.
///
/// The offsets, shifts and entries used are stored in the configuration of the process (`channels`). With
/// nThreads > 1 the file is measured once, by the first thread, for all of them (a file written again is
/// measured again).
///
/// Example (the four AGET chips of a Micromegas: measured on a calibration processed with the observable
/// BlockTimes, then applied with shiftsFile: "<that calibration>.root"):
/// \code
/// chipTimeShift:
///   class: "TRestRawSignalTimeShiftProcess"
///   shiftsFile: ""                   # the output of the calibration processed by this process
///   baselineRange: [20, 140]        # the zero suppression of the analysis
///   integralRange: [150, 450]
///   pointsThreshold: 3
///   signalThreshold: 7
///   pointsOverThreshold: 7
///   channels:
///     - {channelRange: [[4320, 4391]], group: 0}   # X strips
///     - {channelRange: [[4392, 4463]], group: 0}
///     - {channelRange: [[4464, 4535]], group: 1}   # Y strips
///     - {channelRange: [[4536, 4607]], group: 1}
///   observables: ["BlockTimes"]
/// \endcode

#include "TRestRawSignalTimeShiftProcess.h"

#include <TDecompChol.h>
#include <TMatrixDSym.h>
#include <TVectorD.h>

#include <ROOT/RDataFrame.hxx>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>

#include "TRestPulseShapeAnalysis.h"
#include "TRestRawSignalEvent.h"
#include "TRestStatistics.h"
#include "TRestTools.h"

// --- TRestTimeShiftBlock ---

static const bool TRestTimeShiftBlock_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    using B = TRestTimeShiftBlock;
    reg.RegisterField<B>("channelRange", &B::fChannelRange);
    reg.RegisterField<B>("group", &B::fGroup);
    reg.RegisterField<B>("shift", &B::fShift);
    reg.RegisterField<B>("offset", &B::fOffset);
    reg.RegisterField<B>("entries", &B::fEntries);
    return true;
}();

TRestTimeShiftBlock::TRestTimeShiftBlock() : TRestMetadata() { fName = "TRestTimeShiftBlock"; }

TRestTimeShiftBlock::TRestTimeShiftBlock(const std::string& name, const YAML::Node& node)
    : TRestMetadata(name, node) {
    LoadConfig();
}

void TRestTimeShiftBlock::LoadConfig() {
    UpdateParamsFromYAML<TRestTimeShiftBlock>(fNode);
    UpdateYAMLFromParams<TRestTimeShiftBlock>(fNode);
}

bool TRestTimeShiftBlock::ContainsID(int signalID) const {
    for (const auto& [lo, hi] : fChannelRange) {
        if (signalID >= lo && signalID <= hi) return true;
    }
    return false;
}

// --- TRestRawSignalTimeShiftProcess ---

static const bool TRestRawSignalTimeShiftProcess_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    using P = TRestRawSignalTimeShiftProcess;
    reg.RegisterField<P>("channels", &P::fBlocks);
    TRestPulseShapeAnalysis::PulseParameters::RegisterFields<P>(&P::fPulse);
    reg.RegisterField<P>("shiftsFile", &P::fShiftsFile);
    reg.RegisterField<P>("shiftsName", &P::fShiftsName);
    reg.RegisterField<P>("shiftsCut", &P::fShiftsCut);
    reg.RegisterField<P>("maxResidual", &P::fMaxResidual);
    return true;
}();

namespace {
/// The results of a measurement on a shiftsFile (MeasureShifts): offset, shift and entries of each block and
/// the events. Not the blocks: their YAML nodes are those of the instance that measured (yaml-cpp nodes
/// share their data), written by each instance when it stores the shifts in its configuration
struct MeasuredShifts {
    struct Block {
        double offset;
        int shift, entries;
    };
    std::vector<Block> blocks;
    int events = 0;
};

/// The measurements of this program, by their input (MeasurementKey): with nThreads > 1 each thread has its
/// own instance of the process and runs InitProcess, the first one measures and the others take its blocks
std::mutex gMeasuredShiftsMutex;
std::map<std::string, MeasuredShifts> gMeasuredShifts;

/// The input of a measurement: the file (with its modification time and size, a file written again is
/// measured again), the column, the cut and the channel ranges and groups of the blocks
std::string MeasurementKey(const std::string& file, const std::string& column, const std::string& cut,
                           const std::vector<TRestTimeShiftBlock>& blocks) {
    std::error_code error;
    const auto time = std::filesystem::last_write_time(file, error);
    const long long ticks = error ? 0 : static_cast<long long>(time.time_since_epoch().count());
    const auto size = std::filesystem::file_size(file, error);
    std::string key = file + "|" + std::to_string(ticks) + "|" + std::to_string(error ? 0 : size) + "|" +
                      column + "|" + cut;
    for (const auto& block : blocks) {
        key += "|" + std::to_string(block.fGroup) + ":";
        for (const auto& [lo, hi] : block.fChannelRange)
            key += std::to_string(lo) + "-" + std::to_string(hi) + ",";
    }
    return key;
}

const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestRawSignalTimeShiftProcess", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestRawSignalTimeShiftProcess>(instanceName, params);
        });
    return true;
}();
}  // namespace

TRestRawSignalTimeShiftProcess::TRestRawSignalTimeShiftProcess() : TRestEventProcess() {
    fName = "TRestRawSignalTimeShiftProcess";
}

TRestRawSignalTimeShiftProcess::TRestRawSignalTimeShiftProcess(const std::string& instanceName,
                                                               const YAML::Node& node)
    : TRestEventProcess(instanceName, node) {
    LoadConfig();
}

TRestRawSignalTimeShiftProcess::TRestRawSignalTimeShiftProcess(const std::string& fileName,
                                                               const std::string& sectionName)
    : TRestEventProcess(fileName, sectionName) {
    LoadConfig();
}

void TRestRawSignalTimeShiftProcess::LoadConfig() {
    TRestEventProcess::LoadConfig();
    UpdateParamsFromYAML<TRestRawSignalTimeShiftProcess>(fNode);
    fPulse.Normalize();

    const std::string context = "TRestRawSignalTimeShiftProcess '" + fName + "'";
    for (size_t b = 0; b < fBlocks.size(); b++) {
        for (const auto& [lo, hi] : fBlocks[b].fChannelRange) {
            if (lo > hi) {
                throw std::runtime_error(context + ": inverted channel range [" + std::to_string(lo) + ", " +
                                         std::to_string(hi) + "]");
            }
            // A channel in two blocks: the ranges of the later blocks overlapping this one
            for (size_t other = b + 1; other < fBlocks.size(); other++) {
                for (const auto& [otherLo, otherHi] : fBlocks[other].fChannelRange) {
                    if (otherLo > hi || lo > otherHi) continue;
                    const std::string first = std::to_string(std::max(lo, otherLo));
                    const std::string last = std::to_string(std::min(hi, otherHi));
                    throw std::runtime_error(context + ": the channels " + first + " to " + last +
                                             " are in two blocks");
                }
            }
        }
    }
    if (fPulse.fBaselineRange.first < 0 || fPulse.fBaselineRange.second <= fPulse.fBaselineRange.first)
        throw std::runtime_error(context + ": baselineRange must be [first, second), 0 <= first < second");
    if (fMaxResidual <= 0 || fMaxResidual > 0.5)
        throw std::runtime_error(context + ": maxResidual must be in (0, 0.5]");
    UpdateYAMLFromParams<TRestRawSignalTimeShiftProcess>(fNode);
}

void TRestRawSignalTimeShiftProcess::InitProcess() {
    RegisterObservable("BlockTimes", fBlockTimes);
    if (fShiftsFile.empty()) return;

    // Measured once for the instances of the threads (the others wait for it and take its blocks)
    const std::string key = MeasurementKey(fShiftsFile, GetShiftsColumn(), fShiftsCut, fBlocks);
    int events = 0;
    bool measured = false;
    {
        std::lock_guard<std::mutex> lock(gMeasuredShiftsMutex);
        const auto found = gMeasuredShifts.find(key);
        if (found != gMeasuredShifts.end()) {
            for (size_t b = 0; b < fBlocks.size(); b++) {
                fBlocks[b].fOffset = found->second.blocks[b].offset;
                fBlocks[b].fShift = found->second.blocks[b].shift;
                fBlocks[b].fEntries = found->second.blocks[b].entries;
            }
            events = found->second.events;
        } else {
            events = MeasureShifts();
            auto& result = gMeasuredShifts[key];
            for (const auto& block : fBlocks)
                result.blocks.push_back({block.fOffset, block.fShift, block.fEntries});
            result.events = events;
            measured = true;
        }
    }
    const std::string context = "TRestRawSignalTimeShiftProcess '" + fName + "'";
    if (events == 0) {
        throw std::runtime_error(context + ": no events of " + fShiftsFile +
                                 " with signals in blocks of two groups");
    }
    for (size_t b = 0; measured && b < fBlocks.size(); b++) {
        const auto& block = fBlocks[b];
        RESTInfo << context << ": block " << b << " offset " << block.fOffset << " samples, shift "
                 << block.fShift << " (" << block.fEntries << " events of " << fShiftsFile << ")" << RESTendl;
        if (block.fEntries == 0) {
            RESTWarning << context << ": block " << b << " without events in " << fShiftsFile << ", shift 0"
                        << RESTendl;
        } else if (std::abs(block.fOffset + block.fShift) > fMaxResidual) {
            RESTWarning << context << ": the offset " << block.fOffset << " of the block " << b
                        << " is not a whole number of samples (events with and without the offset?)"
                        << RESTendl;
        }
    }
    // The offsets and shifts used, in the stored configuration
    UpdateYAMLFromParams<TRestRawSignalTimeShiftProcess>(fNode);
}

int TRestRawSignalTimeShiftProcess::MeasureShifts() {
    const std::string context = "TRestRawSignalTimeShiftProcess '" + fName + "'";
    const std::string column = GetShiftsColumn();
    std::vector<ROOT::RVec<double>> times;
    try {
        ROOT::RDataFrame frame("AnalysisTree", fShiftsFile);
        ROOT::RDF::RNode selected = frame;
        if (!fShiftsCut.empty()) selected = frame.Filter(fShiftsCut);
        times = *selected.Take<ROOT::RVec<double>>(column);
    } catch (const std::exception& e) {
        throw std::runtime_error(context + ": the observable " + column + " of the analysis tree of " +
                                 fShiftsFile + " is needed (shiftsCut \"" + fShiftsCut + "\"): " + e.what());
    }
    std::vector<std::vector<double>> blockTimes;
    blockTimes.reserve(times.size());
    for (const auto& event : times) {
        if (event.size() != fBlocks.size()) {
            throw std::runtime_error(context + ": " + column + " of " + fShiftsFile + " has " +
                                     std::to_string(event.size()) + " blocks, " +
                                     std::to_string(fBlocks.size()) + " configured");
        }
        blockTimes.emplace_back(event.begin(), event.end());
    }
    return FitOffsets(blockTimes, fBlocks);
}

std::string TRestRawSignalTimeShiftProcess::GetShiftsColumn() const {
    return (fShiftsName.empty() ? fName : fShiftsName) + "_BlockTimes";
}

int TRestRawSignalTimeShiftProcess::FitOffsets(const std::vector<std::vector<double>>& blockTimes,
                                               std::vector<TRestTimeShiftBlock>& blocks) {
    const int nBlocks = static_cast<int>(blocks.size());
    for (auto& block : blocks) {
        block.fOffset = 0;
        block.fShift = 0;
        block.fEntries = 0;
    }

    // The differences T_a - T_b of each pair of blocks of different groups with signals, a < b
    std::vector<std::vector<std::vector<double>>> differences(nBlocks,
                                                              std::vector<std::vector<double>>(nBlocks));
    int events = 0;
    for (const auto& times : blockTimes) {
        if (static_cast<int>(times.size()) != nBlocks) {
            throw std::runtime_error(
                "TRestRawSignalTimeShiftProcess: block times of a different number of blocks");
        }
        std::vector<bool> paired(nBlocks, false);
        for (int a = 0; a < nBlocks; a++) {
            for (int b = a + 1; b < nBlocks; b++) {
                if (times[a] < 0 || times[b] < 0 || blocks[a].fGroup == blocks[b].fGroup) continue;
                differences[a][b].push_back(times[a] - times[b]);
                paired[a] = paired[b] = true;
            }
        }
        bool any = false;
        for (int b = 0; b < nBlocks; b++) {
            if (paired[b]) blocks[b].fEntries++;
            any = any || paired[b];
        }
        if (any) events++;
    }

    // The median of each pair (robust to the events with noise or a second pulse in a block) and its events
    struct Pair {
        int a, b;
        double difference, weight;
    };
    std::vector<Pair> pairs;
    for (int a = 0; a < nBlocks; a++) {
        for (int b = a + 1; b < nBlocks; b++) {
            auto& values = differences[a][b];
            if (values.empty()) continue;
            pairs.push_back({a, b, TRestStatistics::Median(values), static_cast<double>(values.size())});
        }
    }

    // The unknowns: the offsets of the blocks with entries but the reference (the first one)
    int reference = -1, n = 0;
    std::vector<int> index(nBlocks, -1);
    for (int b = 0; b < nBlocks; b++) {
        if (blocks[b].fEntries == 0) continue;
        if (reference < 0) {
            reference = b;
        } else {
            index[b] = n++;
        }
    }
    if (n == 0) return events;

    // Normal equations of sum weight ((o_a - o_b) - difference)^2, o_reference = 0
    TMatrixDSym matrix(n);
    TVectorD vector(n);
    for (const auto& pair : pairs) {
        const int i = index[pair.a], j = index[pair.b];
        const double w = pair.weight;
        if (i >= 0) {
            matrix(i, i) += w;
            vector(i) += w * pair.difference;
        }
        if (j >= 0) {
            matrix(j, j) += w;
            vector(j) -= w * pair.difference;
        }
        if (i >= 0 && j >= 0) {
            matrix(i, j) -= w;
            matrix(j, i) -= w;
        }
    }
    TDecompChol cholesky(matrix);
    if (!cholesky.Decompose()) {
        throw std::runtime_error(
            "TRestRawSignalTimeShiftProcess: the offsets cannot be fitted (blocks not linked to the "
            "reference by pairs of blocks of different groups)");
    }
    bool ok = false;
    const TVectorD solution = cholesky.Solve(vector, ok);
    if (!ok) throw std::runtime_error("TRestRawSignalTimeShiftProcess: the least squares fit failed");
    for (int b = 0; b < nBlocks; b++) {
        if (index[b] < 0) continue;
        blocks[b].fOffset = solution(index[b]);
        blocks[b].fShift = -static_cast<int>(std::lround(blocks[b].fOffset));
    }
    return events;
}

int TRestRawSignalTimeShiftProcess::GetBlock(int signalID) const {
    for (size_t b = 0; b < fBlocks.size(); b++) {
        if (fBlocks[b].ContainsID(signalID)) return static_cast<int>(b);
    }
    return -1;
}

int TRestRawSignalTimeShiftProcess::GetShift(int signalID) const {
    const int block = GetBlock(signalID);
    return block < 0 ? 0 : fBlocks[block].fShift;
}

std::vector<double> TRestRawSignalTimeShiftProcess::GetBlockTimes(const TRestRawSignalEvent& event) const {
    const size_t nBlocks = fBlocks.size();
    std::vector<double> weight(nBlocks, 0), weightedTime(nBlocks, 0);
    for (int s = 0; s < event.GetNumberOfSignals(); s++) {
        const auto& signal = event.GetSignal(s);
        const int block = GetBlock(signal.GetSignalID());
        if (block < 0) continue;
        // The points over threshold as in the zero suppression of TRestRawToDetectorSignalProcess
        double baseline = 0, sigma = 0;
        const std::vector<float> data = TRestPulseShapeAnalysis::CalculateBaselineAndSigma(
            signal.GetData(), fPulse.fBaselineRange.first, fPulse.fBaselineRange.second, baseline, sigma,
            fPulse.fBaselineOption);
        if (data.empty()) continue;
        auto range = fPulse.fIntegralRange;  // clamped to the signal size by GetPointsOverThreshold
        const auto points = TRestPulseShapeAnalysis::GetPointsOverThreshold(
            data, range, fPulse.GetThresholds(), fPulse.fPointsOverThreshold, fPulse.fNPointsFlat, sigma);
        if (points.empty()) continue;
        const auto peak = std::max_element(points.begin(), points.end(),
                                           [](const auto& x, const auto& y) { return x.second < y.second; });
        const double amplitude = peak->second;
        if (amplitude <= 0) continue;
        // The maximum interpolated by the parabola through it and its neighbours
        const size_t m = peak->first;
        double time = static_cast<double>(m);
        if (m > 0 && m + 1 < data.size()) {
            const double y0 = data[m - 1], y1 = data[m], y2 = data[m + 1];
            const double curvature = y0 - 2 * y1 + y2;
            if (curvature < 0) time += 0.5 * (y0 - y2) / curvature;
        }
        weight[block] += amplitude;
        weightedTime[block] += amplitude * time;
    }
    std::vector<double> times(nBlocks, -1);
    for (size_t b = 0; b < nBlocks; b++) {
        if (weight[b] > 0) times[b] = weightedTime[b] / weight[b];
    }
    return times;
}

std::vector<short> TRestRawSignalTimeShiftProcess::Shift(const std::vector<short>& samples, int shift) {
    const int n = static_cast<int>(samples.size());
    if (shift == 0 || n == 0) return samples;
    std::vector<short> shifted(n);
    for (int i = 0; i < n; i++) {
        const int source = i - shift;
        shifted[i] = source < 0 ? samples.front() : (source >= n ? samples.back() : samples[source]);
    }
    return shifted;
}

bool TRestRawSignalTimeShiftProcess::ProcessEvent(const TRestEvent& input, TRestEvent& output) {
    output.CopyFrom(&input);
    auto* event = dynamic_cast<TRestRawSignalEvent*>(&output);
    if (!event) {
        throw std::runtime_error("TRestRawSignalTimeShiftProcess: the event is not a TRestRawSignalEvent");
    }

    // The times before the shifts: the offsets of the acquisition
    fBlockTimes = GetBlockTimes(*event);

    for (int s = 0; s < event->GetNumberOfSignals(); s++) {
        auto& signal = event->GetSignal(s);
        const int shift = GetShift(signal.GetSignalID());
        if (shift == 0) continue;
        const std::vector<short> samples = signal.GetData();
        const std::vector<short> shifted = Shift(samples, shift);
        for (size_t i = 0; i < samples.size(); i++) {
            signal.IncreaseBinByClamped(static_cast<int>(i), shifted[i] - samples[i]);
        }
    }
    return true;
}
