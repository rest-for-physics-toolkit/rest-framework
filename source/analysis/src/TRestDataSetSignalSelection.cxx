#include "TRestDataSetSignalSelection.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "TRestDataSet.h"

/// \class TRestDataSetSignalSelection
///
/// Selection of signal-like entries, a process of TRestDataSetProcessManager. The range of an `observable`
/// between two quantiles of its distribution in the reference (the signal, e.g. a calibration:
/// referenceFileName with the cuts, see TRestDataSetProcess) is computed, and only the entries of the
/// dataset processed (e.g. a background) that pass the same cuts and have the observable in that range are
/// kept: the signal efficiency is fixed, within the cuts (e.g. an energy window and a fiducial region), and
/// applied to the background. The kept entries of each run are its `selectedEntries` in the output dataset.
///
/// The observable is any column, e.g. the log odds of TRestDataSetLogOdds (`logOdds_total`, lower values
/// for the signal) or the score of TRestDataSetTMVA (`bdt_score`, higher values for the signal); the
/// `quantiles` tell which part of the signal is kept:
/// * [0, 0.8]: the 80% of the signal with the lowest values (observable <= max), e.g. log odds.
/// * [0.2, 1]: the 80% with the highest values (observable >= min), e.g. the score of a BDT.
/// * [0.1, 0.9]: the central 80% (min <= observable <= max).
///
/// The entries with the observable NaN (e.g. the score of TRestDataSetTMVA of an entry out of its ranges)
/// are never selected, and count in the reference as entries out of the range: the efficiency is relative
/// to all the entries of the reference.
///
/// `selectionCuts` are cuts that belong to the selection itself, e.g. a hard cut on an observable instead of
/// a term of the log odds: they select the dataset processed, always, and the reference entries that do
/// not pass them are treated as the NaN ones (never selected, out of the range). The quantiles, and so the
/// efficiency, are then those of the selection with these cuts: [0, 0.8] keeps 80% of the reference (within
/// `cuts`), the cut included, as long as the entries failing it are fewer than the 20% cut away.
///
/// ### Folds
/// With a score of TRestDataSetTMVA trained in `folds` (a method per fold of `foldColumn` modulo folds, each
/// scoring the entries of its fold), the score scales of the methods may differ slightly, and one range for
/// all the folds gives them different efficiencies. With the same `folds` and `foldColumn`, the range is
/// computed in each fold with the reference entries of that fold, and each entry of the dataset processed is
/// selected with the range of its fold: the same efficiency in every fold.
///
/// ### Parameters
/// * observable: column of the datasets.
/// * quantiles: [lower, upper] quantiles of the reference kept, 0 <= lower < upper <= 1 (0 and 1: no limit
///   on that side). The efficiency is upper - lower (up to ties of the values).
/// * referenceFileName, cuts: the signal, see TRestDataSetProcess.
/// * applyCuts (false): the cuts of the reference also select the entries of the dataset processed. By
///   default the dataset processed is selected by the observable alone, e.g. a background in the whole
///   readout and at any energy, while the efficiency is that of the calibration in its fiducial region and
///   energy window. When the reference is the dataset processed itself (referenceFileName empty or the same
///   file) the cuts are always applied: the efficiency is then that of the entries kept.
/// * selectionCuts: names of the TRestCut of the manager that are part of the selection (see above).
/// * folds (1), foldColumn ("eventID"): a range per fold, foldColumn modulo folds (see Folds), as the
///   `folds` of the TRestDataSetTMVA that computed the observable.
///
/// ### Results
/// * range: [min, max] of the observable kept (-.inf and .inf: no limit on that side); with folds, the
///   lowest min and the highest max of the ranges.
/// * efficiency: fraction of the reference in the range (with folds, in the range of the fold of each entry).
/// * ranges, efficiencies: with folds, the range of each fold and the fraction of the reference entries of
///   the fold in it.
/// * referenceUsed, parametersFileName: see TRestDataSetProcess.
///
/// Example (in a TRestDataSetProcessManager, the energy and fiducial cuts defined in the manager):
///
///    bdtSelection:
///      class: "TRestDataSetSignalSelection"
///      referenceFileName: "Dataset_Calibration_TMVA.root"
///      cuts: ["energy", "fiducial"]
///      observable: "bdt_score"
///      quantiles: [0.2, 1]
///      folds: 2  # the folds of the TRestDataSetTMVA (foldColumn eventID)

static const bool TRestDataSetSignalSelection_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestDataSetSignalSelection>("observable", &TRestDataSetSignalSelection::fObservable);
    reg.RegisterField<TRestDataSetSignalSelection>("quantiles", &TRestDataSetSignalSelection::fQuantiles);
    reg.RegisterField<TRestDataSetSignalSelection>("applyCuts", &TRestDataSetSignalSelection::fApplyCuts);
    reg.RegisterField<TRestDataSetSignalSelection>("selectionCuts",
                                                   &TRestDataSetSignalSelection::fSelectionCuts);
    reg.RegisterField<TRestDataSetSignalSelection>("folds", &TRestDataSetSignalSelection::fFolds);
    reg.RegisterField<TRestDataSetSignalSelection>("foldColumn", &TRestDataSetSignalSelection::fFoldColumn);
    reg.RegisterField<TRestDataSetSignalSelection>("range", &TRestDataSetSignalSelection::fRange);
    reg.RegisterField<TRestDataSetSignalSelection>("efficiency", &TRestDataSetSignalSelection::fEfficiency);
    reg.RegisterField<TRestDataSetSignalSelection>("ranges", &TRestDataSetSignalSelection::fRanges);
    reg.RegisterField<TRestDataSetSignalSelection>("efficiencies",
                                                   &TRestDataSetSignalSelection::fEfficiencies);
    return true;
}();

namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestDataSetSignalSelection", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestDataSetSignalSelection>(instanceName, params);
        });
    return true;
}();

/// The range between the quantiles of the values of a fold (the NaN ones placed at nanValue, nNaN of them)
/// and the number of values in it, the NaN ones not counted
std::pair<std::pair<double, double>, size_t> QuantileRange(std::vector<double> values,
                                                           const std::pair<double, double>& quantiles,
                                                           double nanValue, size_t nNaN) {
    constexpr double infinity = std::numeric_limits<double>::infinity();
    std::pair<double, double> range = {-infinity, infinity};
    const size_t n = values.size();
    if (n == 0) return {range, 0};
    std::sort(values.begin(), values.end());
    // The lowest value above the lower fraction of the entries, the highest below the upper one
    if (quantiles.first > 0) {
        const auto index = static_cast<size_t>(std::floor(quantiles.first * n));
        range.first = values[std::min(index, n - 1)];
    }
    if (quantiles.second < 1) {
        const auto index = static_cast<size_t>(std::ceil(quantiles.second * n));
        range.second = values[index > 0 ? index - 1 : 0];
    }
    const auto first = std::lower_bound(values.begin(), values.end(), range.first);
    const auto last = std::upper_bound(values.begin(), values.end(), range.second);
    if (!(last > first)) return {range, 0};
    // The NaN entries in the range (only if they are more than the part cut away) are not selected
    const auto nanInRange = std::min(nNaN, static_cast<size_t>(std::count(first, last, nanValue)));
    return {range, static_cast<size_t>(last - first) - nanInRange};
}
}  // namespace

TRestDataSetSignalSelection::TRestDataSetSignalSelection() : TRestDataSetProcess() {
    fName = "TRestDataSetSignalSelection";
}

TRestDataSetSignalSelection::TRestDataSetSignalSelection(const std::string& instanceName,
                                                         const YAML::Node& node)
    : TRestDataSetProcess(instanceName, node) {
    LoadConfig();
}

void TRestDataSetSignalSelection::LoadConfig() {
    UpdateParamsFromYAML<TRestDataSetSignalSelection>(fNode);
    CheckBaseConfig();
    const std::string context = "TRestDataSetSignalSelection '" + fName + "'";
    if (fObservable.empty()) throw std::runtime_error(context + ": no observable");
    if (!(fQuantiles.first >= 0 && fQuantiles.first < fQuantiles.second && fQuantiles.second <= 1))
        throw std::runtime_error(context + ": quantiles [lower, upper] with 0 <= lower < upper <= 1 needed");
    if (fFolds < 1) throw std::runtime_error(context + ": folds " + std::to_string(fFolds) + " (at least 1)");
    if (fFolds > 1 && fFoldColumn.empty()) throw std::runtime_error(context + ": folds without foldColumn");
    UpdateYAMLFromParams<TRestDataSetSignalSelection>(fNode);
}

std::string TRestDataSetSignalSelection::GetFoldExpression() const {
    if (fFolds == 1) return "0";
    // Non-negative also for a negative value of the column (as TRestDataSetTMVA)
    const std::string n = std::to_string(fFolds) + "LL";
    return "static_cast<int>((static_cast<long long>(" + fFoldColumn + ") % " + n + " + " + n + ") % " + n +
           ")";
}

void TRestDataSetSignalSelection::ComputeParameters(const TRestDataSet& reference, ROOT::RDF::RNode frame) {
    const std::string context = "TRestDataSetSignalSelection '" + fName + "'";
    auto taken = frame.Take<double>(AsDouble(frame, fObservable));
    // Whether each entry passes the selection cuts, and its fold (booked in the same event loop)
    const std::string selection = GetCutExpression(reference, frame, fSelectionCuts);
    ROOT::RDF::RResultPtr<std::vector<bool>> passing;
    if (!selection.empty()) {
        const std::string column = fName + "_selectionCuts";
        passing = frame.Define(column, "static_cast<bool>(" + selection + ")").Take<bool>(column);
    }
    ROOT::RDF::RResultPtr<std::vector<int>> foldsTaken;
    if (fFolds > 1) {
        const std::string column = fName + "_fold";
        foldsTaken = frame.Define(column, GetFoldExpression()).Take<int>(column);
    }
    // Moved: the values are taken only once
    std::vector<double> values = std::move(*taken);
    if (values.empty()) throw std::runtime_error(context + ": no entries in the reference");
    // The entries not passing the selection cuts as NaN: never selected, in the efficiency
    size_t nCut = 0;
    if (passing) {
        for (size_t i = 0; i < values.size(); i++) {
            if ((*passing)[i]) continue;
            values[i] = std::numeric_limits<double>::quiet_NaN();
            nCut++;
        }
    }
    constexpr double infinity = std::numeric_limits<double>::infinity();
    // The NaN entries (e.g. a score of TRestDataSetTMVA out of its ranges) are never selected but count in
    // the efficiency: placed at the side cut away, the low one when only the lower quantile limits
    // (e.g. a score), otherwise the high one (std::sort is undefined with NaN)
    const double nanValue = fQuantiles.second < 1 ? infinity : -infinity;
    // The values and the NaN entries of each fold (with one fold, the values themselves)
    const size_t n = values.size();
    std::vector<std::vector<double>> foldValues(fFolds);
    std::vector<size_t> foldNaN(fFolds, 0);
    size_t nNaN = 0;
    for (size_t i = 0; i < n; i++) {
        const int fold = foldsTaken ? (*foldsTaken)[i] : 0;
        if (std::isnan(values[i])) {
            values[i] = nanValue;
            foldNaN[fold]++;
            nNaN++;
        }
        if (fFolds > 1) foldValues[fold].push_back(values[i]);
    }
    if (fFolds == 1) foldValues[0] = std::move(values);

    fRanges.clear();
    fEfficiencies.clear();
    size_t selected = 0;
    for (int fold = 0; fold < fFolds; fold++) {
        // Moved to QuantileRange, which sorts them
        const size_t foldSize = foldValues[fold].size();
        const auto [range, kept] =
            QuantileRange(std::move(foldValues[fold]), fQuantiles, nanValue, foldNaN[fold]);
        if (fFolds > 1 && foldSize == 0) {
            throw std::runtime_error(context + ": no reference entries in the fold " + std::to_string(fold) +
                                     " of " + fFoldColumn);
        }
        selected += kept;
        if (fFolds == 1) {
            fRange = range;
            continue;
        }
        fRanges.push_back(range);
        fEfficiencies.push_back(static_cast<double>(kept) / foldSize);
        fRange = fold == 0 ? range
                           : std::pair<double, double>{std::min(fRange.first, range.first),
                                                       std::max(fRange.second, range.second)};
        RESTInfo << context << ": fold " << fold << ", " << fObservable << " in [" << range.first << ", "
                 << range.second << "], efficiency " << fEfficiencies.back() << " of " << foldSize
                 << " reference entries" << RESTendl;
    }
    fEfficiency = static_cast<double>(selected) / n;

    RESTInfo << context << ": " << fObservable << " in [" << fRange.first << ", " << fRange.second
             << "], efficiency " << fEfficiency << " of " << n << " reference entries" << RESTendl;
    if (nCut > 0) {
        RESTInfo << context << ": " << nCut << " reference entries not passing the selection cuts"
                 << RESTendl;
    }
    if (nNaN > nCut) {
        RESTInfo << context << ": " << nNaN - nCut << " reference entries with " << fObservable
                 << " NaN, never selected" << RESTendl;
    }
    UpdateYAMLFromParams<TRestDataSetSignalSelection>(fNode);
}

void TRestDataSetSignalSelection::Apply(TRestDataSet& dataSet) const {
    ROOT::RDF::RNode frame = dataSet.GetDataFrame();
    // The cuts of the reference, so that the efficiency applies to the entries kept: with applyCuts, or when
    // the reference is the dataset processed
    std::error_code error;
    const bool ownReference = fReferenceFileName.empty() ||
                              (!dataSet.fInputFileName.empty() &&
                               std::filesystem::equivalent(dataSet.fInputFileName, fReferenceUsed, error));
    const std::string cuts = fApplyCuts || ownReference ? GetCutExpression(dataSet, frame, fCutNames) : "";
    if (!cuts.empty()) frame = frame.Filter(cuts, fName + "_cuts");
    const std::string selection = GetCutExpression(dataSet, frame, fSelectionCuts);
    if (!selection.empty()) frame = frame.Filter(selection, fName + "_selectionCuts");
    const std::string input = AsDouble(frame, fObservable);
    if (fFolds > 1) {
        if (fRanges.size() != static_cast<size_t>(fFolds)) {
            throw std::runtime_error("TRestDataSetSignalSelection '" + fName +
                                     "': " + std::to_string(fRanges.size()) + " ranges for " +
                                     std::to_string(fFolds) + " folds");
        }
        // The fold of each entry in a hidden column (not written)
        const std::string foldColumn = fName + "_fold";
        frame = DefineColumn(frame, foldColumn, GetFoldExpression());
        const auto ranges = fRanges;
        frame = frame.Filter(
            [ranges](double value, int fold) {
                const auto& range = ranges[fold];
                return value >= range.first && value <= range.second;
            },
            {input, foldColumn}, fName);
    } else {
        const auto range = fRange;
        frame = frame.Filter([range](double value) { return value >= range.first && value <= range.second; },
                             {input}, fName);
    }
    dataSet.SetDataFrame(frame, {});
}
