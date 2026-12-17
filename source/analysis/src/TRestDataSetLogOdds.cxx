#include "TRestDataSetLogOdds.h"

#include <TDirectory.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "TRestDataSet.h"

/// \class TRestDataSetLogOdds
///
/// Log odds of observables, a process of TRestDataSetProcessManager. The probability density function
/// (PDF) of each observable is built in the reference (referenceFileName with the cuts, see
/// TRestDataSetProcess), a histogram in its range normalized to 1; for each entry of the dataset, with p the
/// probability of the bin of its value and w the bin width, the column `<name>_<observable>` = -log(p / w),
/// minus the logarithm of the probability density, is added (1000 if p is 0: outside the range or in an
/// empty bin), and `<name>_total` with their sum. The lower the value, the more likely the entry is in the
/// distribution of the reference.
///
/// The bins: `nBins` in the range, or, without nBins, computed from the entries of the reference in the
/// range (n entries) by the Freedman-Diaconis rule, a bin width of 2 IQR / n^(1/3) with IQR the
/// interquartile range: finer with more statistics, coarser for a broad distribution, without a number of
/// bins to tune. If the IQR is 0 (more than half of the entries at one value) the Scott rule,
/// 3.49 sigma / n^(1/3), is used; a single bin if all the entries are equal; at most 10000 bins (with a range
/// much wider than the distribution, the entries far from it are in empty bins: 1000 as out of the range).
/// The automatic binning suits continuous observables; for a discrete one (e.g. a number of hits) give
/// nBins with bins of the spacing of its values. As a density, the value of an entry does not depend on the
/// bin width, only on the shape of the PDF (with p instead of the density each term would shift by log w).
///
/// ### Parameters
/// * observables: list of `observable` (column), `range` of the PDF and `nBins` (0 or absent: automatic).
///   The range is also a hard cut (1000 outside): it must hold the reference and not much more.
/// * referenceFileName, cuts: see TRestDataSetProcess.
///
/// ### Results
/// * observables: `pdf`, the probability of each bin (as many as bins used), and `binWidth`.
/// * referenceUsed, parametersFileName: see TRestDataSetProcess.
///
/// Objects (folder RESTDataSetStore/TRestDataSetLogOdds/<name> of the output dataset): the PDF of each
/// observable, `pdf_<observable>` (the probability of each bin).
///
/// Example (in a TRestDataSetProcessManager, the energy cut defined in the manager):
///
///    odds:
///      class: "TRestDataSetLogOdds"
///      referenceFileName: "Dataset_Calibration_Calibrated.root"
///      cuts: ["energy"]
///      observables:
///        - {observable: "trackAnalysis_MaxTrackSigmaZ", range: [0, 5.5]}
///        - {observable: "trackAnalysis_EnergyBalance_XZ_YZ", range: [-1, 1]}
///        - {observable: "trackAnalysis_MaxTrack_XZ_NHits", range: [0, 20], nBins: 20}
///
/// Differences with legacy (TRestDataSetOdds): a process of a dataset pipeline (no ComputeLogOdds nor
/// dataSetName/outputFileName); oddsFile replaced by referenceFileName (a dataset processed by this process
/// reuses its PDFs, stored in its configuration, otherwise they are built); the cut is TRestCut of the
/// manager by name (`cuts`) instead of a TRestCut inside; `observables` with `observable` instead of the
/// `observable` elements with `name`; each term is -log(p / w) instead of log(1 - p) - log(p) (the same
/// order of the entries but for the small log(1 - p), independent of the bin width); nBins optional
/// (automatic binning) instead of 100 by default.

static const bool TRestDataSetLogOddsObservable_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestDataSetLogOddsObservable>("observable",
                                                     &TRestDataSetLogOddsObservable::fObservable);
    reg.RegisterField<TRestDataSetLogOddsObservable>("range", &TRestDataSetLogOddsObservable::fRange);
    reg.RegisterField<TRestDataSetLogOddsObservable>("nBins", &TRestDataSetLogOddsObservable::fNBins);
    reg.RegisterField<TRestDataSetLogOddsObservable>("pdf", &TRestDataSetLogOddsObservable::fPDF);
    reg.RegisterField<TRestDataSetLogOddsObservable>("binWidth", &TRestDataSetLogOddsObservable::fBinWidth);
    return true;
}();

static const bool TRestDataSetLogOdds_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestDataSetLogOdds>("observables", &TRestDataSetLogOdds::fObservables);
    return true;
}();

namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestDataSetLogOdds", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestDataSetLogOdds>(instanceName, params);
        });
    return true;
}();

/// -log(density), finite: 1000 for a density <= 0 (out of the range or an empty bin) instead of infinity
double LogOdds(double density) {
    if (!(density > 0)) return 1000.;
    return -std::log(density);
}

/// Quantile of sorted values (not empty), linear interpolation between the closest ones
double Quantile(const std::vector<double>& sorted, double fraction) {
    const double position = fraction * static_cast<double>(sorted.size() - 1);
    const auto index = static_cast<size_t>(std::floor(position));
    if (index + 1 >= sorted.size()) return sorted.back();
    const double weight = position - static_cast<double>(index);
    return sorted[index] + weight * (sorted[index + 1] - sorted[index]);
}
}  // namespace

TRestDataSetLogOddsObservable::TRestDataSetLogOddsObservable() : TRestMetadata() {
    fName = "TRestDataSetLogOddsObservable";
}

TRestDataSetLogOddsObservable::TRestDataSetLogOddsObservable(const std::string& name, const YAML::Node& node)
    : TRestMetadata(name, node) {
    LoadConfig();
}

void TRestDataSetLogOddsObservable::LoadConfig() {
    UpdateParamsFromYAML<TRestDataSetLogOddsObservable>(fNode);
    if (fObservable.empty()) throw std::runtime_error("TRestDataSetLogOddsObservable: no observable");
    const std::string context = "TRestDataSetLogOddsObservable '" + fObservable + "'";
    if (!(fRange.first < fRange.second)) throw std::runtime_error(context + ": range [min, max] is needed");
    if (fNBins < 0) throw std::runtime_error(context + ": nBins must be positive (0: automatic)");
    if (fNBins > 0 && !fPDF.empty() && static_cast<int>(fPDF.size()) != fNBins)
        throw std::runtime_error(context + ": the pdf has not nBins values");
    UpdateYAMLFromParams<TRestDataSetLogOddsObservable>(fNode);
}

int TRestDataSetLogOddsObservable::GetAutomaticBins(std::vector<double>& values,
                                                    std::pair<double, double> range) {
    values.erase(std::remove_if(values.begin(), values.end(),
                                [range](double v) { return !(v >= range.first && v < range.second); }),
                 values.end());
    if (values.empty()) return 1;
    std::sort(values.begin(), values.end());
    if (values.front() == values.back()) return 1;
    const double n = static_cast<double>(values.size());
    double width = 2 * (Quantile(values, 0.75) - Quantile(values, 0.25)) / std::cbrt(n);
    if (!(width > 0)) {
        // Scott: the standard deviation (more than half of the entries at one value)
        double mean = 0;
        for (double v : values) mean += v;
        mean /= n;
        double variance = 0;
        for (double v : values) variance += (v - mean) * (v - mean);
        width = 3.49 * std::sqrt(variance / n) / std::cbrt(n);
    }
    if (!(width > 0)) return 1;
    const double bins = std::ceil((range.second - range.first) / width);
    return bins >= kMaxBins ? kMaxBins : std::max(1, static_cast<int>(bins));
}

double TRestDataSetLogOddsObservable::GetProbability(double value) const {
    if (fPDF.empty() || !(value >= fRange.first && value < fRange.second)) return 0;
    const auto bin = static_cast<size_t>((value - fRange.first) / (fRange.second - fRange.first) *
                                         static_cast<double>(fPDF.size()));
    return bin < fPDF.size() ? fPDF[bin] : 0;
}

double TRestDataSetLogOddsObservable::GetDensity(double value) const {
    if (fPDF.empty()) return 0;
    return GetProbability(value) * static_cast<double>(fPDF.size()) / (fRange.second - fRange.first);
}

std::unique_ptr<TH1D> TRestDataSetLogOddsObservable::GetHistogram(const std::string& name) const {
    const int bins = std::max<int>(1, static_cast<int>(fPDF.size()));
    auto histogram = std::make_unique<TH1D>(name.c_str(), (";" + fObservable + ";Probability").c_str(), bins,
                                            fRange.first, fRange.second);
    histogram->SetDirectory(nullptr);
    for (size_t i = 0; i < fPDF.size(); i++) histogram->SetBinContent(i + 1, fPDF[i]);
    return histogram;
}

TRestDataSetLogOdds::TRestDataSetLogOdds() : TRestDataSetProcess() { fName = "TRestDataSetLogOdds"; }

TRestDataSetLogOdds::TRestDataSetLogOdds(const std::string& instanceName, const YAML::Node& node)
    : TRestDataSetProcess(instanceName, node) {
    LoadConfig();
}

void TRestDataSetLogOdds::LoadConfig() {
    UpdateParamsFromYAML<TRestDataSetLogOdds>(fNode);
    CheckBaseConfig();
    if (fObservables.empty()) throw std::runtime_error("TRestDataSetLogOdds '" + fName + "': no observables");
    UpdateYAMLFromParams<TRestDataSetLogOdds>(fNode);
}

void TRestDataSetLogOdds::ComputeParameters(const TRestDataSet&, ROOT::RDF::RNode frame) {
    // Booked before the event loop, all filled in one: a histogram for an observable with nBins (memory of
    // its bins), the values in the range only for the automatic binning (it needs their quantiles)
    std::vector<ROOT::RDF::RResultPtr<TH1D>> histograms(fObservables.size());
    std::vector<ROOT::RDF::RResultPtr<std::vector<double>>> taken(fObservables.size());
    for (size_t i = 0; i < fObservables.size(); i++) {
        const auto& observable = fObservables[i];
        const std::string input = AsDouble(frame, observable.fObservable);
        const auto range = observable.fRange;
        if (observable.fNBins > 0) {
            histograms[i] = frame.Histo1D(
                {("pdf_" + observable.fObservable).c_str(), "", observable.fNBins, range.first, range.second},
                input);
        } else {
            auto inRange = [range](double value) { return value >= range.first && value < range.second; };
            taken[i] = frame.Filter(inRange, {input}).Take<double>(input);
        }
    }
    for (size_t i = 0; i < fObservables.size(); i++) {
        auto& observable = fObservables[i];
        const auto range = observable.fRange;
        double entries = 0;
        if (observable.fNBins > 0) {
            const TH1D& histogram = *histograms[i];
            observable.fPDF.assign(observable.fNBins, 0);
            for (int bin = 0; bin < observable.fNBins; bin++) {
                observable.fPDF[bin] = histogram.GetBinContent(bin + 1);
                entries += observable.fPDF[bin];
            }
        } else {
            std::vector<double>& values = *taken[i];
            const int bins = TRestDataSetLogOddsObservable::GetAutomaticBins(values, range);
            // The bin of a value as in GetProbability
            observable.fPDF.assign(bins, 0);
            for (double value : values) {
                const auto bin = static_cast<size_t>((value - range.first) / (range.second - range.first) *
                                                     static_cast<double>(bins));
                if (bin >= observable.fPDF.size()) continue;
                observable.fPDF[bin]++;
                entries++;
            }
            values = {};  // released: only the PDF is kept
        }
        if (entries <= 0) {
            throw std::runtime_error("TRestDataSetLogOdds '" + fName + "': no entries of " +
                                     observable.fObservable + " in its range");
        }
        for (double& probability : observable.fPDF) probability /= entries;
        const auto bins = static_cast<double>(observable.fPDF.size());
        observable.fBinWidth = (range.second - range.first) / bins;
        RESTInfo << "TRestDataSetLogOdds '" << fName << "': PDF of " << observable.fObservable << " from "
                 << entries << " entries, " << observable.fPDF.size() << " bins of " << observable.fBinWidth
                 << (observable.fNBins > 0 ? "" : " (automatic)") << RESTendl;
    }
    UpdateYAMLFromParams<TRestDataSetLogOdds>(fNode);
}

void TRestDataSetLogOdds::Apply(TRestDataSet& dataSet) const {
    ROOT::RDF::RNode frame = dataSet.GetDataFrame();
    std::vector<std::string> columns;
    std::string total;
    for (const auto& observable : fObservables) {
        const std::string column = GetColumn(observable.fObservable);
        // The observable copied: the data frame can be used after this process
        auto logOdds = [observable](double value) { return LogOdds(observable.GetDensity(value)); };
        const std::string input = AsDouble(frame, observable.fObservable);
        frame = DefineColumn(frame, column, logOdds, {input});
        columns.push_back(column);
        if (!total.empty()) total += " + ";
        total += column;
    }
    frame = DefineColumn(frame, GetTotalColumn(), total);
    columns.push_back(GetTotalColumn());
    dataSet.SetDataFrame(frame, columns);
}

void TRestDataSetLogOdds::WriteObjects(TDirectory* directory) const {
    for (const auto& observable : fObservables) {
        const std::string name = "pdf_" + observable.fObservable;
        directory->WriteObject(observable.GetHistogram(name).get(), name.c_str());
    }
}
