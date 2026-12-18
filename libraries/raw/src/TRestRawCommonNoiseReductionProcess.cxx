/// \class TRestRawCommonNoiseReductionProcess
/// Subtracts common-mode noise per block of signals that share a noise
/// source. If no blocks are configured, treats the whole event as one block.
///
/// For each block (TRestCommonNoiseBlock), the signals whose ID is in `channelRange` and with the same
/// number of points as the first one are taken. Signals with a baseline sigma below
/// `baselineSigmaThreshold` are left untouched. Among the others, those with any point beyond
/// `signalSigmaThreshold` times their baseline sigma (real signal; searched in `signalRange`, by default
/// the whole signal) are corrected but not used to estimate the noise. In each time bin, the common
/// noise is the median (mode 0) or the average of a window around the median (mode 1) of the remaining
/// signals, and every corrected signal is shifted by the mean baseline minus that value (clamped to the
/// short range), in all the bins. Nothing is done if fewer than
/// `minSignalsRequired` signals are available. The event is never dropped; no observables. A mode other
/// than 0 or 1, centerWidth out of [0, 100], minSignalsRequired < 1 or a baselineRange without
/// 0 <= first < second throw at configuration; a warning at the end of the run if no signal was corrected.
///
/// Example (one block per AGET chip):
/// \code
/// commonNoiseReduction:
///   class: "TRestRawCommonNoiseReductionProcess"
///   channels:
///     - channelRange: [[4320, 4391]]
///       mode: 1
///       centerWidth: 10
///       minSignalsRequired: 20
///       baselineRange: [20, 150]
///       baselineSigmaThreshold: 2.3
///       signalSigmaThreshold: 7
///       signalRange: [10, 500]
///     - channelRange: [[4392, 4463]]
///       mode: 0
/// \endcode

#include "TRestRawCommonNoiseReductionProcess.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

#include "TRestPulseShapeAnalysis.h"
#include "TRestRawSignalEvent.h"

using namespace TRestPulseShapeAnalysis;

// --- TRestCommonNoiseBlock ---
//
// Example
//
//    commonNoiseReduction:
//      class: "TRestRawCommonNoiseReductionProcess"
//      channels:
//        - channelRange: [[4320, 4391]]
//          mode: 1
//          centerWidth: 10
//        - channelRange: [[4392, 4463]]
//          mode: 1
//          centerWidth: 10
//        - channelRange: [[4464, 4535]]
//          mode: 1
//          centerWidth: 10
//        - channelRange: [[4536, 4607]]
//          mode: 1
//          centerWidth: 10

static const bool TRestCommonNoiseBlock_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestCommonNoiseBlock>("channelRange", &TRestCommonNoiseBlock::fChannelRange);
    reg.RegisterField<TRestCommonNoiseBlock>("mode", &TRestCommonNoiseBlock::fMode);
    reg.RegisterField<TRestCommonNoiseBlock>("centerWidth", &TRestCommonNoiseBlock::fCenterWidth);
    reg.RegisterField<TRestCommonNoiseBlock>("minSignalsRequired",
                                             &TRestCommonNoiseBlock::fMinSignalsRequired);
    reg.RegisterField<TRestCommonNoiseBlock>("baselineRange", &TRestCommonNoiseBlock::fBaselineRange);
    reg.RegisterField<TRestCommonNoiseBlock>("baselineSigmaThreshold",
                                             &TRestCommonNoiseBlock::fBaselineSigmaThreshold);
    reg.RegisterField<TRestCommonNoiseBlock>("signalSigmaThreshold",
                                             &TRestCommonNoiseBlock::fSignalSigmaThreshold);
    reg.RegisterField<TRestCommonNoiseBlock>("signalRange", &TRestCommonNoiseBlock::fSignalRange);
    return true;
}();

TRestCommonNoiseBlock::TRestCommonNoiseBlock() : TRestMetadata() { fName = "TRestCommonNoiseBlock"; }

TRestCommonNoiseBlock::TRestCommonNoiseBlock(const std::string& name, const YAML::Node& node)
    : TRestMetadata(name, node) {
    LoadConfig();
}

/// \brief Reads the registered keys of the block and checks them (std::runtime_error otherwise): mode 0 or
/// 1, centerWidth in [0, 100], minSignalsRequired >= 1 and 0 <= baselineRange.first < baselineRange.second.
void TRestCommonNoiseBlock::LoadConfig() {
    UpdateParamsFromYAML<TRestCommonNoiseBlock>(fNode);
    const std::string context = "TRestCommonNoiseBlock '" + fName + "'";
    if (fMode != 0 && fMode != 1) {
        throw std::runtime_error(context + ": mode " + std::to_string(fMode) +
                                 " (0 = median, 1 = average around the median)");
    }
    if (fCenterWidth < 0 || fCenterWidth > 100) {
        throw std::runtime_error(context + ": centerWidth " + std::to_string(fCenterWidth) +
                                 " out of [0, 100] (percentage of the signals)");
    }
    if (fMinSignalsRequired < 1) {
        throw std::runtime_error(context + ": minSignalsRequired " + std::to_string(fMinSignalsRequired) +
                                 " must be at least 1");
    }
    if (fBaselineRange.first < 0 || fBaselineRange.second <= fBaselineRange.first) {
        throw std::runtime_error(context + ": baselineRange [" + std::to_string(fBaselineRange.first) + ", " +
                                 std::to_string(fBaselineRange.second) +
                                 "] must satisfy 0 <= first < second");
    }
    UpdateYAMLFromParams<TRestCommonNoiseBlock>(fNode);
}

bool TRestCommonNoiseBlock::ContainsID(int signalID) const {
    if (fChannelRange.empty()) return true;
    for (const auto& [lo, hi] : fChannelRange) {
        if (signalID >= lo && signalID <= hi) return true;
    }
    return false;
}

// --- TRestRawCommonNoiseReductionProcess ---

static const bool TRestRawCommonNoiseReductionProcess_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestRawCommonNoiseReductionProcess>("channels",
                                                           &TRestRawCommonNoiseReductionProcess::fBlocks);
    return true;
}();

namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestRawCommonNoiseReductionProcess", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestRawCommonNoiseReductionProcess>(instanceName, params);
        });
    return true;
}();
}  // namespace

TRestRawCommonNoiseReductionProcess::TRestRawCommonNoiseReductionProcess() : TRestEventProcess() {
    fName = "TRestRawCommonNoiseReductionProcess";
}

TRestRawCommonNoiseReductionProcess::TRestRawCommonNoiseReductionProcess(const std::string& instanceName,
                                                                         const YAML::Node& node)
    : TRestEventProcess(instanceName, node) {
    LoadConfig();
}

TRestRawCommonNoiseReductionProcess::TRestRawCommonNoiseReductionProcess(const std::string& fileName,
                                                                         const std::string& sectionName)
    : TRestEventProcess(fileName, sectionName) {
    LoadConfig();
}

void TRestRawCommonNoiseReductionProcess::LoadConfig() {
    TRestEventProcess::LoadConfig();

    UpdateParamsFromYAML<TRestRawCommonNoiseReductionProcess>(fNode);
    UpdateYAMLFromParams<TRestRawCommonNoiseReductionProcess>(fNode);
}

/// \brief Corrects one block's signals in place inside signalEvent: computes each
/// signal's baseline, keeps only the ones above the sigma threshold as "to be
/// corrected" (the rest are passed through untouched), and for each time bin
/// estimates the common-mode value from the block's own signals (median, or an
/// average window around it) and subtracts it.
/// \return Number of signals corrected (0 if the block had too few signals).
int TRestRawCommonNoiseReductionProcess::ProcessBlock(TRestRawSignalEvent& signalEvent,
                                                      const TRestCommonNoiseBlock& block) {
    std::vector<int> members;
    int nBins = -1;
    for (int s = 0; s < signalEvent.GetNumberOfSignals(); s++) {
        const auto& sig = signalEvent.GetSignal(s);
        if (!block.ContainsID(sig.GetSignalID())) continue;
        const int n = sig.GetNPoints();
        if (nBins < 0) nBins = n;
        if (n != nBins) continue;
        members.push_back(s);
    }
    if (nBins <= 0 || (int)members.size() < block.fMinSignalsRequired) return 0;

    std::vector<int> active;
    std::vector<double> activeBaseline;
    std::vector<std::vector<short>> activeData;
    std::vector<size_t> cleanIdx;

    // The bins where real signal is searched: signalRange, or the whole signal
    int signalBegin = 0, signalEnd = nBins;
    if (block.fSignalRange.second > block.fSignalRange.first) {
        signalBegin = std::clamp(block.fSignalRange.first, 0, nBins);
        signalEnd = std::clamp(block.fSignalRange.second, signalBegin, nBins);
    }

    for (int pos : members) {
        std::vector<short> data = signalEvent.GetSignal(pos).GetData();

        double baseline = 0, sigma = 0;
        GetBaselineSigma(data, block.fBaselineRange.first, block.fBaselineRange.second, baseline, sigma);

        if (sigma < block.fBaselineSigmaThreshold) continue;

        bool hasSignal = false;
        if (sigma > 0) {
            const double limit = block.fSignalSigmaThreshold * sigma;
            const double hi = baseline + limit, lo = baseline - limit;
            for (int b = signalBegin; b < signalEnd; b++) {
                if (data[b] > hi || data[b] < lo) {
                    hasSignal = true;
                    break;
                }
            }
        }

        if (!hasSignal) cleanIdx.push_back(active.size());
        active.push_back(pos);
        activeBaseline.push_back(baseline);
        activeData.push_back(std::move(data));
    }

    const int nClean = (int)cleanIdx.size();
    if (nClean < block.fMinSignalsRequired) return 0;

    double baselineMean = 0;
    for (double b : activeBaseline) baselineMean += b;
    baselineMean /= (double)active.size();

    std::vector<short> matrix((size_t)nBins * nClean);
    for (int k = 0; k < nClean; k++) {
        const auto& d = activeData[cleanIdx[k]];
        for (int b = 0; b < nBins; b++) matrix[(size_t)b * nClean + k] = d[b];
    }

    int begin = nClean / 2, end = nClean / 2;
    if (block.fMode == 1) {
        const int middle = nClean / 2;
        const int half = (int)(nClean * block.fCenterWidth * 0.01);
        begin = std::max(0, middle - half);
        end = std::min(nClean - 1, middle + half);
    }
    const double norm = (double)(end - begin + 1);

    std::vector<int> deltas(nBins);
    for (int b = 0; b < nBins; b++) {
        short* row = matrix.data() + (size_t)b * nClean;

        std::nth_element(row, row + begin, row + nClean);
        double binCorrection;
        if (end == begin) {
            binCorrection = row[begin];
        } else {
            std::nth_element(row + begin + 1, row + end, row + nClean);
            double sum = 0;
            for (int i = begin; i <= end; i++) sum += row[i];
            binCorrection = sum / norm;
        }

        deltas[b] = (int)std::lround(baselineMean - binCorrection);
    }

    for (int pos : active) {
        auto& sig = signalEvent.GetSignal(pos);
        for (int b = 0; b < nBins; b++) sig.IncreaseBinByClamped(b, deltas[b]);
    }
    return (int)active.size();
}

bool TRestRawCommonNoiseReductionProcess::ProcessEvent(const TRestEvent& input, TRestEvent& output) {
    output.CopyFrom(&input);

    const auto* inEvent = dynamic_cast<const TRestRawSignalEvent*>(&input);
    auto* outEvent = dynamic_cast<TRestRawSignalEvent*>(&output);
    if (!inEvent || !outEvent) {
        throw std::runtime_error(
            "TRestRawCommonNoiseReductionProcess: input/output is not a TRestRawSignalEvent");
    }

    fEvents++;
    if (fBlocks.empty()) {
        fCorrectedSignals += ProcessBlock(*outEvent, fDefaultBlock);
    } else {
        for (const auto& block : fBlocks) {
            fCorrectedSignals += ProcessBlock(*outEvent, block);
        }
    }

    return true;
}

void TRestRawCommonNoiseReductionProcess::InitProcess() {
    fEvents = 0;
    fCorrectedSignals = 0;
}

/// \brief Warns if no signal was corrected in the whole run (e.g. a baselineRange out of the signals gives
/// a baseline sigma 0, below baselineSigmaThreshold, or the blocks never have minSignalsRequired signals).
void TRestRawCommonNoiseReductionProcess::EndProcess() {
    if (fEvents > 0 && fCorrectedSignals == 0) {
        RESTWarning << "TRestRawCommonNoiseReductionProcess '" << fName << "': no signal corrected in "
                    << fEvents
                    << " events (check baselineRange, baselineSigmaThreshold and minSignalsRequired)"
                    << RESTendl;
    }
}
