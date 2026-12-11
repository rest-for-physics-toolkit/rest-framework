#include "TRestRawSignalTimeShiftProcess.h"

#include <TDecompChol.h>
#include <TMatrixDSym.h>
#include <TVectorD.h>

#include <ROOT/RDataFrame.hxx>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

#include "TRestPulseShapeAnalysis.h"
#include "TRestRawSignalEvent.h"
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
    reg.RegisterField<P>("baselineRange", &P::fBaselineRange);
    reg.RegisterField<P>("baselineOption", &P::fBaselineOption);
    reg.RegisterField<P>("integralRange", &P::fIntegralRange);
    reg.RegisterField<P>("pointsThreshold", &P::fPointsThreshold);
    reg.RegisterField<P>("signalThreshold", &P::fSignalThreshold);
    reg.RegisterField<P>("pointsOverThreshold", &P::fPointsOverThreshold);
    reg.RegisterField<P>("nPointsFlat", &P::fNPointsFlat);
    reg.RegisterField<P>("shiftsFile", &P::fShiftsFile);
    reg.RegisterField<P>("shiftsName", &P::fShiftsName);
    reg.RegisterField<P>("shiftsCut", &P::fShiftsCut);
    reg.RegisterField<P>("maxResidual", &P::fMaxResidual);
    return true;
}();

namespace {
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
    fBaselineOption = TRestTools::NormalizeOption("baselineOption", fBaselineOption,
                                                  TRestPulseShapeAnalysis::kBaselineOptions);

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
    if (fBaselineRange.first < 0 || fBaselineRange.second <= fBaselineRange.first)
        throw std::runtime_error(context + ": baselineRange must be [first, second), 0 <= first < second");
    if (fMaxResidual <= 0 || fMaxResidual > 0.5)
        throw std::runtime_error(context + ": maxResidual must be in (0, 0.5]");
    UpdateYAMLFromParams<TRestRawSignalTimeShiftProcess>(fNode);
}

void TRestRawSignalTimeShiftProcess::InitProcess() {
    RegisterObservable("BlockTimes", fBlockTimes);
    if (fShiftsFile.empty()) return;

    const int events = MeasureShifts();
    const std::string context = "TRestRawSignalTimeShiftProcess '" + fName + "'";
    if (events == 0) {
        throw std::runtime_error(context + ": no events of " + fShiftsFile +
                                 " with signals in blocks of two groups");
    }
    for (size_t b = 0; b < fBlocks.size(); b++) {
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
    const std::string column = (fShiftsName.empty() ? fName : fShiftsName) + "_BlockTimes";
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
            std::sort(values.begin(), values.end());
            const size_t half = values.size() / 2;
            const double median =
                values.size() % 2 == 1 ? values[half] : 0.5 * (values[half - 1] + values[half]);
            pairs.push_back({a, b, median, static_cast<double>(values.size())});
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
            signal.GetData(), fBaselineRange.first, fBaselineRange.second, baseline, sigma, fBaselineOption);
        if (data.empty()) continue;
        auto range = fIntegralRange;  // clamped to the signal size by GetPointsOverThreshold
        const auto points = TRestPulseShapeAnalysis::GetPointsOverThreshold(
            data, range, {fPointsThreshold, fSignalThreshold}, fPointsOverThreshold, fNPointsFlat, sigma);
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
