#include "TRestDataSetTimeCorrection.h"

#include <TDirectory.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

#include "TRestDataSet.h"
#include "TRestPeakFit.h"
#include "TRestTools.h"

/// \class TRestDataSetTimeCorrection
///
/// Correction of the drift in time of an observable, a process of TRestDataSetProcessManager: e.g. the
/// energy of a detector whose gain changes along a run. The entries of the reference (referenceFileName
/// with the cuts, see TRestDataSetProcess; e.g. the events of a line of known energy in a fiducial region)
/// with the observable in `range` are ordered by `timeObservable` and split in blocks of `entriesPerBlock`
/// entries (the last one takes the remaining entries, or is a block of its own if they are at least half
/// of entriesPerBlock). The position of the line in each block is the mean of a gaussian fit of its
/// spectrum in `range` (TRestPeakFit), or the median of the spectrum (`peakEstimator: median`, or when
/// the fit gives no finite position or one at the edge of the range). A block without a valid position
/// (at the edge of the range with both estimators) takes the position interpolated in time between its
/// valid neighbours (that of the nearest valid block at the start and the end), and is listed in
/// rejectedBlocks. It throws if no block is valid.
///
/// Each event of the dataset processed belongs to the last block started before its time (the first block
/// before all of them, the last one after them), and its observable is corrected to the scale of the first
/// block (the start of the run): the columns `<name>_<correctedObservable>` = observable * factor and
/// `<name>_Factor` = referencePosition / position of its block are added. Blocks of the same statistics
/// follow a rate that changes in time (e.g. a decaying source); the precision of the position of each block
/// is in positionErrors (for a gaussian line of relative width s, about s / sqrt(entriesPerBlock)).
///
/// ### Parameters
/// * observable: the observable corrected, whose line is measured in the reference.
/// * timeObservable: the time of the events ("timeSeconds").
/// * correctedObservable: name of the corrected observable, the column `<name>_<correctedObservable>`
///   ("Energy": timeCorrection_Energy for a process named timeCorrection).
/// * entriesPerBlock: entries of the reference (the cuts applied, the observable in range) in each block
///   (2000).
/// * range: range of the observable of the spectra of the blocks, where the line is measured (required).
/// * nBins: number of bins of the spectra (100).
/// * peakEstimator: "fit" (default: a gaussian; the median if the fit fails) or "median".
/// * referenceFileName, cuts: see TRestDataSetProcess.
///
/// ### Results
/// * blockStarts: time of the first entry of each block (units of timeObservable).
/// * blockTimes: mean time of the entries of each block.
/// * blockEntries: entries of each block.
/// * positions: position of the line in each block (interpolated for the rejected ones).
/// * positionErrors: error of the position of each block (NaN for the rejected ones).
/// * rejectedBlocks, rejectionReasons: the blocks without a valid position and why.
/// * referencePosition: position of the first block, the reference of the correction.
/// * referenceUsed, parametersFileName: see TRestDataSetProcess.
///
/// Objects (folder RESTDataSetStore/TRestDataSetTimeCorrection/<name> of the output dataset): `spectrum_<k>`
/// of each block k (with the fit or the median of the line, g0) and `drift` (position of the line against
/// the time of the valid blocks, with their errors).
///
/// Example (in a TRestDataSetProcessManager; the line of Po218 of the vertical alphas, with TRestCut
/// `po218` of the manager):
///
///    timeCorrection:
///      class: "TRestDataSetTimeCorrection"
///      observable: "tckLineAna_Energy"
///      cuts: ["po218"]
///      entriesPerBlock: 2000
///      range: [300000, 600000]

static const bool TRestDataSetTimeCorrection_FieldsRegistered = []() {
    using C = TRestDataSetTimeCorrection;
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<C>("observable", &C::fObservable);
    reg.RegisterField<C>("timeObservable", &C::fTimeObservable);
    reg.RegisterField<C>("correctedObservable", &C::fCorrectedObservable);
    reg.RegisterField<C>("entriesPerBlock", &C::fEntriesPerBlock);
    reg.RegisterField<C>("range", &C::fRange);
    reg.RegisterField<C>("nBins", &C::fNBins);
    reg.RegisterField<C>("peakEstimator", &C::fPeakEstimator);
    reg.RegisterField<C>("blockStarts", &C::fBlockStarts);
    reg.RegisterField<C>("blockTimes", &C::fBlockTimes);
    reg.RegisterField<C>("blockEntries", &C::fBlockEntries);
    reg.RegisterField<C>("positions", &C::fPositions);
    reg.RegisterField<C>("positionErrors", &C::fPositionErrors);
    reg.RegisterField<C>("rejectedBlocks", &C::fRejectedBlocks);
    reg.RegisterField<C>("rejectionReasons", &C::fRejectionReasons);
    reg.RegisterField<C>("referencePosition", &C::fReferencePosition);
    return true;
}();

namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestDataSetTimeCorrection", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestDataSetTimeCorrection>(instanceName, params);
        });
    return true;
}();

/// Ways to obtain the position of the line in a block (peakEstimator)
const std::vector<std::string> kPeakEstimators = {"fit", "median"};

std::string SpectrumName(size_t block) { return "spectrum_" + std::to_string(block); }

/// Whether the position of a line estimated in [start, end] of a spectrum is usable: finite and not at
/// the edge of the window (the mean of a fit is bounded to it)
bool IsUsable(const TH1D& spectrum, const TRestPeakFit::Peak& peak, double start, double end) {
    return std::isfinite(peak.mean) && !TRestPeakFit::IsAtWindowEdge(spectrum, peak.mean, start, end);
}
}  // namespace

TRestDataSetTimeCorrection::TRestDataSetTimeCorrection() : TRestDataSetProcess() {
    fName = "TRestDataSetTimeCorrection";
}

TRestDataSetTimeCorrection::TRestDataSetTimeCorrection(const std::string& instanceName,
                                                       const YAML::Node& node)
    : TRestDataSetProcess(instanceName, node) {
    LoadConfig();
}

TRestDataSetTimeCorrection::~TRestDataSetTimeCorrection() = default;

void TRestDataSetTimeCorrection::LoadConfig() {
    UpdateParamsFromYAML<TRestDataSetTimeCorrection>(fNode);
    CheckBaseConfig();
    const std::string context = "TRestDataSetTimeCorrection '" + fName + "'";
    if (fObservable.empty()) throw std::runtime_error(context + ": no observable");
    if (fTimeObservable.empty()) throw std::runtime_error(context + ": no timeObservable");
    if (fCorrectedObservable.empty()) throw std::runtime_error(context + ": no correctedObservable");
    if (fEntriesPerBlock <= 0) throw std::runtime_error(context + ": entriesPerBlock must be positive");
    if (fNBins <= 0) throw std::runtime_error(context + ": nBins must be positive");
    if (!(fRange.first < fRange.second))
        throw std::runtime_error(context + ": range must be given, [min, max] with min < max");
    fPeakEstimator = TRestTools::NormalizeOption("peakEstimator", fPeakEstimator, kPeakEstimators);
    UpdateYAMLFromParams<TRestDataSetTimeCorrection>(fNode);
}

size_t TRestDataSetTimeCorrection::BlockIndex(const std::vector<double>& blockStarts, double time) {
    const auto after = std::upper_bound(blockStarts.begin(), blockStarts.end(), time);
    return after == blockStarts.begin() ? 0 : static_cast<size_t>(after - blockStarts.begin()) - 1;
}

void TRestDataSetTimeCorrection::ComputeParameters(const TRestDataSet&, ROOT::RDF::RNode frame) {
    const std::string context = "TRestDataSetTimeCorrection '" + fName + "'";
    const std::string time = AsDouble(frame, fTimeObservable);
    const std::string observable = AsDouble(frame, fObservable);
    const double low = fRange.first, high = fRange.second;
    auto inRange = frame.Filter(
        [low, high](double t, double value) { return std::isfinite(t) && value >= low && value <= high; },
        {time, observable});
    auto timesTaken = inRange.Take<double>(time);
    auto valuesTaken = inRange.Take<double>(observable);
    const std::vector<double>& times = *timesTaken;
    const std::vector<double>& values = *valuesTaken;
    const size_t entries = times.size();
    if (entries == 0) {
        throw std::runtime_error(context + ": no entry of the reference with " + fObservable + " in (" +
                                 std::to_string(low) + ", " + std::to_string(high) + ")");
    }

    // The entries in time (stable: equal times keep the order of the dataset)
    std::vector<size_t> order(entries);
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(),
                     [&times](size_t a, size_t b) { return times[a] < times[b]; });

    // Blocks of entriesPerBlock entries; the remaining ones are a block of their own if they are at least
    // half of it, otherwise they join the last block
    const size_t perBlock = static_cast<size_t>(fEntriesPerBlock);
    size_t blocks = std::max<size_t>(1, entries / perBlock);
    if (entries >= perBlock && entries - blocks * perBlock >= (perBlock + 1) / 2) blocks++;
    if (entries < perBlock) {
        RESTWarning << context << ": " << entries << " entries, fewer than entriesPerBlock (" << perBlock
                    << "): a single block, no correction" << RESTendl;
    }

    fBlockStarts.clear();
    fBlockTimes.clear();
    fBlockEntries.clear();
    fPositions.clear();
    fPositionErrors.clear();
    fRejectedBlocks.clear();
    fRejectionReasons.clear();
    fSpectra.clear();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    std::vector<bool> valid(blocks, false);
    for (size_t k = 0; k < blocks; k++) {
        const size_t begin = k * perBlock;
        const size_t end = k + 1 == blocks ? entries : std::min(entries, (k + 1) * perBlock);
        auto spectrum = std::make_unique<TH1D>(SpectrumName(k).c_str(), "", fNBins, low, high);
        spectrum->SetDirectory(nullptr);
        double timeSum = 0;
        for (size_t i = begin; i < end; i++) {
            spectrum->Fill(values[order[i]]);
            timeSum += times[order[i]];
        }
        fBlockStarts.push_back(times[order[begin]]);
        fBlockTimes.push_back(timeSum / static_cast<double>(end - begin));
        fBlockEntries.push_back(static_cast<int>(end - begin));
        spectrum->SetTitle(TRestTools::Format("Block %zu (%d entries);%s;Counts", k, fBlockEntries.back(),
                                              fObservable.c_str())
                               .c_str());

        TRestPeakFit::Peak peak;
        if (fPeakEstimator == "fit") {
            peak = TRestPeakFit::FitPeak(*spectrum, low, high, "g0");
            if (!IsUsable(*spectrum, peak, low, high)) {
                RESTWarning << context << ": block " << k << ": gaussian fit at " << peak.mean
                            << ", the median used" << RESTendl;
                peak = TRestPeakFit::MedianPeak(*spectrum, low, high, "g0");
            }
        } else {
            peak = TRestPeakFit::MedianPeak(*spectrum, low, high, "g0");
        }
        if (IsUsable(*spectrum, peak, low, high)) {
            valid[k] = true;
            fPositions.push_back(peak.mean);
            fPositionErrors.push_back(peak.meanError);
        } else {
            fPositions.push_back(nan);
            fPositionErrors.push_back(nan);
            fRejectedBlocks.push_back(static_cast<int>(k));
            fRejectionReasons.push_back(
                TRestTools::Format("position %g at the edge of the range (%g, %g)", peak.mean, low, high));
            RESTWarning << context << ": block " << k << " rejected: " << fRejectionReasons.back()
                        << RESTendl;
        }
        fSpectra.push_back(std::move(spectrum));
    }

    std::vector<size_t> validBlocks;
    for (size_t k = 0; k < blocks; k++)
        if (valid[k]) validBlocks.push_back(k);
    if (validBlocks.empty()) throw std::runtime_error(context + ": no block with a valid position");

    // The rejected blocks: interpolated in time between their valid neighbours, the nearest one at the ends
    for (size_t k = 0; k < blocks; k++) {
        if (valid[k]) continue;
        const auto next = std::lower_bound(validBlocks.begin(), validBlocks.end(), k);
        if (next == validBlocks.begin()) {
            fPositions[k] = fPositions[*next];
        } else if (next == validBlocks.end()) {
            fPositions[k] = fPositions[validBlocks.back()];
        } else {
            const size_t a = *(next - 1), b = *next;
            const double fraction = (fBlockTimes[k] - fBlockTimes[a]) / (fBlockTimes[b] - fBlockTimes[a]);
            fPositions[k] = fPositions[a] + fraction * (fPositions[b] - fPositions[a]);
        }
    }
    fReferencePosition = fPositions.front();

    fDrift = std::make_unique<TGraphErrors>();
    fDrift->SetName("drift");
    fDrift->SetTitle((";" + fTimeObservable + ";Position of the line (" + fObservable + ")").c_str());
    for (const size_t k : validBlocks) {
        const int point = fDrift->GetN();
        fDrift->SetPoint(point, fBlockTimes[k], fPositions[k]);
        fDrift->SetPointError(point, 0, std::isfinite(fPositionErrors[k]) ? fPositionErrors[k] : 0);
    }
    UpdateYAMLFromParams<TRestDataSetTimeCorrection>(fNode);

    const auto [minimum, maximum] = std::minmax_element(fPositions.begin(), fPositions.end());
    RESTInfo << context << ": " << blocks << " blocks (" << fRejectedBlocks.size() << " rejected), position "
             << fReferencePosition << " in the first one, from " << *minimum / fReferencePosition << " to "
             << *maximum / fReferencePosition << " of it" << RESTendl;
}

void TRestDataSetTimeCorrection::Apply(TRestDataSet& dataSet) const {
    ROOT::RDF::RNode frame = dataSet.GetDataFrame();
    if (fPositions.empty() || fPositions.size() != fBlockStarts.size()) {
        throw std::runtime_error("TRestDataSetTimeCorrection '" + fName +
                                 "': no blocks (the parameters are not obtained)");
    }

    // The blocks copied: the data frame can be used after this process
    const std::vector<double> starts = fBlockStarts;
    std::vector<double> factors;
    for (const double position : fPositions) factors.push_back(fReferencePosition / position);
    const std::string time = AsDouble(frame, fTimeObservable);
    const std::string observable = AsDouble(frame, fObservable);
    auto factor = [starts, factors](double t) {
        if (!std::isfinite(t)) return std::numeric_limits<double>::quiet_NaN();
        return factors[BlockIndex(starts, t)];
    };
    frame = DefineColumn(frame, GetFactorColumn(), factor, {time});
    frame = DefineColumn(frame, GetCorrectedColumn(), [](double value, double f) { return value * f; },
                         {observable, GetFactorColumn()});
    dataSet.SetDataFrame(frame, {GetCorrectedColumn(), GetFactorColumn()});
}

TH1D* TRestDataSetTimeCorrection::GetSpectrum(size_t block) const {
    return block < fSpectra.size() ? fSpectra[block].get() : nullptr;
}

void TRestDataSetTimeCorrection::WriteObjects(TDirectory* directory) const {
    for (const auto& spectrum : fSpectra)
        if (spectrum) directory->WriteObject(spectrum.get(), spectrum->GetName());
    if (fDrift) directory->WriteObject(fDrift.get(), "drift");
}

void TRestDataSetTimeCorrection::ReadObjects(TDirectory* directory) {
    if (!directory) return;
    fSpectra.clear();
    for (size_t k = 0; k < fBlockStarts.size(); k++) {
        auto* spectrum = directory->Get<TH1D>(SpectrumName(k).c_str());
        if (!spectrum) {
            fSpectra.push_back(nullptr);
            continue;
        }
        // Owned once read: detached from the directory
        spectrum->SetDirectory(nullptr);
        fSpectra.emplace_back(spectrum);
    }
    if (auto* graph = directory->Get<TGraphErrors>("drift")) fDrift.reset(graph);
}
