#include "TRestDataSetGainMap.h"

#include <TCanvas.h>
#include <TDirectory.h>
#include <TF1.h>
#include <TH2D.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <stdexcept>
#include <tuple>

#include "TRestDataSet.h"
#include "TRestDetectorReadout.h"
#include "TRestDetectorReadoutManager.h"
#include "TRestPeakFit.h"
#include "TRestTools.h"

/// \class TRestDataSetGainMap
///
/// Gain map of a readout, a process of TRestDataSetProcessManager: corrects the gain inhomogeneities of
/// big readouts (e.g. TREX-DM) by calibrating each segment. The extent of the readout in the two axes of its
/// plane (the bounding box of its channels, TRestDetectorReadout::GetChannelsBoundingBox; the normal is the
/// axis of smallest extent, X and Y of the map the two others in cyclic order: X and Y for a plane XY, Y
/// and Z for a normal X, Z and X for a normal Y) is divided in `segments`,
/// and the events of a segment are those with the spatial observables inside it. The readout is the one
/// of the reference dataset (its TRestDetectorReadoutManager, TRestDataSet::GetMetadataOfType). In the
/// reference (referenceFileName with the cuts, see TRestDataSetProcess), the peaks of known energy are
/// fitted in the spectrum of `observable` of each segment and of the whole readout, and the energy against
/// their position is fitted with a line. The columns added, for all the events, are:
/// * `<name>_<calibratedObservable>` (e.g. gainMap_Energy): calibrated with the segment of the event,
///   slope * observable + intercept (keV); NaN (not calibrated) if a spatial observable of the event is not
///   finite (e.g. no position); outside the edges, the first or last segment;
/// * `<name>_<calibratedObservable>NoSegmentation`: calibrated with the whole readout.
///
/// A detector with several readouts (e.g. the two sides of TREX-DM) has a gain map per readout, each one
/// on its own dataset (generated with the cuts of the events of that readout).
///
/// The fit window of each peak is its `range` if it is given; otherwise ±window (20%) of its position
/// estimated from the maximum of the spectrum, which should be the first peak (position = energy *
/// maximum / first energy). The fits are made with TRestPeakFit (RooFit): a gaussian (as legacy) or a
/// Crystal Ball, optionally with a constant or linear background under the peak. With `peakEstimator:
/// median` the position of a peak is instead the median of the counts in its window
/// (TRestPeakFit::MedianPeak, kept and drawn as a gaussian of that mean and of the width of its central
/// 68 %): robust for segments of few entries or asymmetric peaks (e.g. alphas), where the fits fluctuate.
///
/// ### Parameters
/// * observable: the observable calibrated.
/// * calibratedObservable: name of the calibrated observable in the columns ("Energy", as
///   TRestDataSetCalibration).
/// * spatialObservableX, spatialObservableY: observables of the position of the segmentation, in the frame
///   of the readout.
/// * spatialObservableXSecondary, spatialObservableYSecondary (optional): an event of a segment of the
///   fit must also have them inside the segment.
/// * readout: the readout (instance in the TRestDetectorReadoutManager of the reference); empty: the data
///   readout of the manager (its `readout`, or the only one).
/// * peaks: `energy` (keV by default) and optionally `range` of each peak, or its own relative `window`
///   [below, above] (e.g. [0.2, 0.05] fits the low energy side of the peak; TRestDataSetCalibrationPeak);
///   the first one should be the maximum of the spectrum.
/// * range: range of the observable of the spectra; automatic if not given (up to where the last 1% of the
///   spectrum starts, as legacy).
/// * nBins: number of bins of the spectra (100).
/// * segments: number of segments in X and Y ([1, 1]), of equal size in the extent of the readout.
/// * splitX, splitY: edges of the segments (instead of segments and the readout), e.g. [0, 50, 246].
/// * zeroPoint: add the point (0, 0) to the linear fits (false; added anyway if there is only one peak).
/// * peakModel: "gaussian" (default, as legacy) or "crystalBall" (low energy tail).
/// * background: "none" (default, as legacy), "constant" or "linear" under each peak.
/// * peakEstimator: "fit" (default: peakModel and background) or "median" (the median of the counts in the
///   window of each peak; e.g. a single peak with a `range` covering the spectrum: the median of the
///   segment).
/// * window: half width of the fit window of the peaks without range, relative to their estimated
///   position (0.2).
/// * peakSearch: search each peak in its range (or its estimated window) and fit it in ±window around the
///   peak found, inside the range (false); useful when the gain of the segments differs. The search
///   (TRestPeakFit::FindPeak) only accepts significant peaks (prominence over 3 times the statistical
///   fluctuation, smoothed spectrum): if there is none, the peak is fitted in the whole range.
/// * minEntries: a segment whose spectrum has fewer entries is not fitted, and one with fewer in the fit
///   window of a peak is rejected (0, no limit; e.g. 500).
/// * maxGainDeviation: a segment whose gain relative to the whole readout (fullSlope / slope) differs from 1
///   by more than this is rejected (0, no limit; e.g. 0.3).
/// * fillRejected: a rejected segment takes the mean slope and intercept of its valid neighbours (the 8
///   around it), the whole readout if it has none (false). For gains that differ much between regions,
///   where the calibration of the whole readout is far from that of the segment.
/// * referenceFileName, cuts: see TRestDataSetProcess.
///
/// A segment with fewer than minEntries (in its spectrum or in the window of a peak), a peak fitted at the
/// edge of its window (the mean of the fit is bounded to it), no calibration line or a gain beyond
/// maxGainDeviation is rejected, with a warning giving the reason (only warned: a fit status other than 0,
/// which RooFit gives to good fits, and no significant peak with peakSearch, as the maximum of a wide peak
/// may be at the edge of its search zone). Its events are calibrated with the whole readout (its slope and
/// intercept are fullSlope and fullIntercept), so the gain map does not spoil the resolution with the
/// segments of low statistics or bad fits; with fillRejected, with the mean of its valid neighbours
/// ("filled with N neighbours" added to its reason; still rejected, 0 in the gain map). A refit of a segment
/// (Refit) that gives a calibration line accepts it again, one that does not rejects it; the rejected
/// segments are calibrated again after each refit (also of the whole readout, RefitFull). An empty spectrum
/// or a failed line fit is not calibrated (NaN slope and intercept): without a calibration of the whole
/// readout every energy column is NaN.
///
/// ### Results
/// splitX, splitY (edges of the segments), slope and intercept of each segment ([x][y]), fullSlope and
/// fullIntercept of the whole readout, rejected (the segments [x, y] calibrated with the whole readout or
/// their neighbours) and rejectionReasons (the reason of each one, GetRejection; their spectra drawn with
/// "rejected" in the title and without fits); referenceUsed and parametersFileName (see
/// TRestDataSetProcess).
///
/// Objects (folder RESTDataSetStore/TRestDataSetGainMap/<name> of the output dataset): `spectrum` and
/// `spectrum_<x>_<y>` (with the peak fits g0, g1..., drawn with them), `linearFit` and `linearFit_<x>_<y>`,
/// and `relativeGain_<peak>` (TH2D, a bin per segment with the edges of the segments: the position of the
/// peak in the segment over the one of the whole readout, 0 for a rejected segment, GetGainMap; draw it with
/// "colz text").
///
/// ### Review and refit (restRoot)
/// The gain map of a dataset processed by it is loaded with ReadFromFile; after a refit, UpdateFile saves
/// it in the dataset (its configuration and objects; the columns are not recomputed: run again the pipeline
/// with this dataset as referenceFileName, the gain map is read from it):
///
///    TRestDataSetGainMap gainMap;
///    gainMap.ReadFromFile("Dataset_Calibration_Calibrated.root", "gainMap");
///    gainMap.DrawSpectrum();
///    gainMap.DrawGainMap();
///    gainMap.Refit(0, 0, 0, {100000, 200000});  // segment [0][0], first peak, new range
///    gainMap.DrawSegmentSpectrum(0, 0);
///    gainMap.UpdateFile("Dataset_Calibration_Calibrated.root");
///
/// Example (in a TRestDataSetProcessManager):
///
///    gainMap:
///      class: "TRestDataSetGainMap"
///      referenceFileName: "Dataset_Calibration.root"
///      observable: "rawAnalysis_ThresholdIntegral"
///      spatialObservableX: "trackAnalysis_MaxTrack_XZ_MeanX"
///      spatialObservableY: "trackAnalysis_MaxTrack_YZ_MeanY"
///      segments: [5, 5]
///      peaks:
///        - {energy: "22.5 keV", range: [250000, 370000]}
///        - {energy: "8 keV"}
///
/// Differences with legacy (TRestDataSetGainMap): a process of a dataset pipeline (no GenerateGainMap,
/// CalibrateDataSet, Import/Export nor calibFileName/outputFileName: referenceFileName, ReadFromFile and
/// UpdateFile); the input is a dataset (not run files); a single readout, without modules (no planeId,
/// moduleId nor definitionCut: a gain map per readout, each one on its dataset), whose extent comes from
/// the readout of the dataset (legacy: readoutRange, default [-1, 246.24]); the columns are
/// `<name>_<calibratedObservable>` and `<name>_<calibratedObservable>NoSegmentation` (legacy:
/// `<name>_<observable>`, `_NoSegmentation` and `<name>_pmID`);
/// the segment of the column is clamped silently to the first or last segment (legacy warned for every
/// event); the zero point is kept in the refits; the gain map is drawn with the edges of the segments; no
/// REST_RefitGainMap macro nor excludeColumns (all the columns are written); no peak search with TSpectrum
/// (a legacy ROOT interface) nor autoRangePeaks: windows from the maximum of the spectrum (the first peak
/// instead of the highest energy) or the ranges, and the peaks fitted with RooFit (TRestPeakFit), optionally
/// with a Crystal Ball and a background.

static const bool TRestDataSetGainMap_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    using G = TRestDataSetGainMap;
    reg.RegisterField<G>("observable", &G::fObservable);
    reg.RegisterField<G>("calibratedObservable", &G::fCalibratedObservable);
    reg.RegisterField<G>("spatialObservableX", &G::fSpatialObservableX);
    reg.RegisterField<G>("spatialObservableY", &G::fSpatialObservableY);
    reg.RegisterField<G>("spatialObservableXSecondary", &G::fSpatialObservableXSecondary);
    reg.RegisterField<G>("spatialObservableYSecondary", &G::fSpatialObservableYSecondary);
    reg.RegisterField<G>("readout", &G::fReadout);
    reg.RegisterField<G>("peaks", &G::fPeaks);
    reg.RegisterField<G>("range", &G::fRange);
    reg.RegisterField<G>("nBins", &G::fNBins);
    reg.RegisterField<G>("segments", &G::fSegments);
    reg.RegisterField<G>("splitX", &G::fSplitX);
    reg.RegisterField<G>("splitY", &G::fSplitY);
    reg.RegisterField<G>("zeroPoint", &G::fZeroPoint);
    reg.RegisterField<G>("peakModel", &G::fPeakModel);
    reg.RegisterField<G>("background", &G::fBackground);
    reg.RegisterField<G>("peakEstimator", &G::fPeakEstimator);
    reg.RegisterField<G>("window", &G::fWindow);
    reg.RegisterField<G>("peakSearch", &G::fPeakSearch);
    reg.RegisterField<G>("minEntries", &G::fMinEntries);
    reg.RegisterField<G>("maxGainDeviation", &G::fMaxGainDeviation);
    reg.RegisterField<G>("fillRejected", &G::fFillRejected);
    reg.RegisterField<G>("rejected", &G::fRejected);
    reg.RegisterField<G>("rejectionReasons", &G::fRejectionReasons);
    reg.RegisterField<G>("slope", &G::fSlope);
    reg.RegisterField<G>("intercept", &G::fIntercept);
    reg.RegisterField<G>("fullSlope", &G::fFullSlope);
    reg.RegisterField<G>("fullIntercept", &G::fFullIntercept);
    return true;
}();

namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestDataSetGainMap", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestDataSetGainMap>(instanceName, params);
        });
    return true;
}();

/// Index of the segment of a value in the edges `split`: the first or last segment outside them
int SegmentIndex(const std::vector<double>& split, double value) {
    const int last = static_cast<int>(split.size()) - 2;
    if (last < 0) return 0;
    const auto upper = std::upper_bound(split.begin(), split.end(), value);
    if (upper == split.end()) return last;
    return std::max(static_cast<int>(std::distance(split.begin(), upper)) - 1, 0);
}

/// Edges of `segments` segments of equal size in [first, last]
std::vector<double> EqualSplit(int segments, double first, double last) {
    std::vector<double> split;
    for (int i = 0; i <= segments; i++) split.push_back(first + (last - first) / segments * i);
    return split;
}

std::string FitName(size_t peak) { return "g" + std::to_string(peak); }

/// Ways to obtain the position of a peak (peakEstimator)
const std::vector<std::string> kPeakEstimators = {"fit", "median"};

/// Position of a peak in [start, end] of a spectrum, kept in it as the function `name`: fitted (model and
/// background) or the median of its counts
TRestPeakFit::Peak EstimatePeak(TH1& spectrum, double start, double end, const std::string& name,
                                const std::string& estimator, const std::string& model,
                                const std::string& background) {
    if (estimator == "median") return TRestPeakFit::MedianPeak(spectrum, start, end, name);
    return TRestPeakFit::FitPeak(spectrum, start, end, name, TRestPeakFit::ModelFromString(model),
                                 TRestPeakFit::BackgroundFromString(background));
}
std::string SegmentName(const std::string& prefix, int x, int y) {
    return prefix + "_" + std::to_string(x) + "_" + std::to_string(y);
}

/// Canvas for the segments: the one given (divided as the readout, or not divided) or a new one
TCanvas* SegmentsCanvas(TCanvas* canvas, const std::string& name, int nX, int nY) {
    if (!canvas) canvas = new TCanvas(name.c_str(), name.c_str());
    int pads = 0;
    for (const auto* object : *canvas->GetListOfPrimitives())
        if (object->InheritsFrom(TVirtualPad::Class())) ++pads;
    if (pads == 0) {
        canvas->Divide(nX, nY);
    } else if (pads != nX * nY) {
        throw std::runtime_error("TRestDataSetGainMap: the canvas " + std::string(canvas->GetName()) +
                                 " has " + std::to_string(pads) + " pads, " + std::to_string(nX * nY) +
                                 " needed");
    }
    return canvas;
}

/// Pad of the segment [x][y]: bottom left is the lowest x and y
int SegmentPad(int x, int y, int nX, int nY) { return nX * (nY - 1 - y) + x + 1; }

/// The peak fits are drawn with the spectrum (its functions): shown or hidden, in basic colors 2, 3...
/// skipping the one of the spectrum
void SetFitsDrawn(const TH1D& spectrum, size_t nPeaks, bool drawn) {
    const int spectrumColor = spectrum.GetLineColor();
    for (size_t i = 0; i < nPeaks; i++) {
        auto* fit = spectrum.GetFunction(FitName(i).c_str());
        if (!fit) continue;
        int color = static_cast<int>(i) + 2;
        if (color >= spectrumColor) color++;
        fit->SetLineColor(color);
        fit->SetBit(TF1::kNotDraw, !drawn);
    }
}
}  // namespace

TRestDataSetGainMap::TRestDataSetGainMap() : TRestDataSetProcess() { fName = "TRestDataSetGainMap"; }

TRestDataSetGainMap::TRestDataSetGainMap(const std::string& instanceName, const YAML::Node& node)
    : TRestDataSetProcess(instanceName, node) {
    LoadConfig();
}

void TRestDataSetGainMap::LoadConfig() {
    UpdateParamsFromYAML<TRestDataSetGainMap>(fNode);
    CheckBaseConfig();
    const std::string context = "TRestDataSetGainMap '" + fName + "'";
    if (fObservable.empty()) throw std::runtime_error(context + ": no observable");
    if (fCalibratedObservable.empty()) throw std::runtime_error(context + ": no calibratedObservable");
    if (fSpatialObservableX.empty() || fSpatialObservableY.empty())
        throw std::runtime_error(context + ": spatialObservableX and spatialObservableY are needed");
    if (fPeaks.empty()) throw std::runtime_error(context + ": no peaks");
    if (fNBins <= 0) throw std::runtime_error(context + ": nBins must be positive");
    if (fWindow <= 0 || fWindow >= 1) throw std::runtime_error(context + ": window must be in (0, 1)");
    if (fMinEntries < 0) throw std::runtime_error(context + ": minEntries must not be negative");
    if (fMaxGainDeviation < 0) throw std::runtime_error(context + ": maxGainDeviation must not be negative");
    fPeakModel = TRestTools::NormalizeOption("peakModel", fPeakModel, TRestPeakFit::kModels);
    fBackground = TRestTools::NormalizeOption("background", fBackground, TRestPeakFit::kBackgrounds);
    fPeakEstimator = TRestTools::NormalizeOption("peakEstimator", fPeakEstimator, kPeakEstimators);
    for (const auto* split : {&fSplitX, &fSplitY}) {
        if (split->empty()) continue;
        if (split->size() < 2 || !std::is_sorted(split->begin(), split->end()) ||
            std::adjacent_find(split->begin(), split->end()) != split->end()) {
            throw std::runtime_error(context + ": splitX and splitY need at least 2 increasing edges");
        }
    }
    // Given edges set the number of segments
    if (!fSplitX.empty()) fSegments.first = static_cast<int>(fSplitX.size()) - 1;
    if (!fSplitY.empty()) fSegments.second = static_cast<int>(fSplitY.size()) - 1;
    if (fSegments.first < 1 || fSegments.second < 1)
        throw std::runtime_error(context + ": segments must be at least [1, 1]");
    UpdateYAMLFromParams<TRestDataSetGainMap>(fNode);
}

void TRestDataSetGainMap::PrintMetadata() const {
    TRestMetadata::PrintMetadata();
    RESTMetadata << "Slope [x][y] (bottom row y = 0):" << RESTendl;
    const int nX = static_cast<int>(fSlope.size());
    const int nY = nX > 0 ? static_cast<int>(fSlope[0].size()) : 0;
    for (int j = nY - 1; j >= 0; j--) {
        std::string row;
        for (int i = 0; i < nX; i++) row += TRestTools::Format("%11.3e", fSlope[i][j]);
        RESTMetadata << row << RESTendl;
    }
    RESTMetadata << "Full slope " << fFullSlope << ", full intercept " << fFullIntercept << RESTendl;
}

const TRestDetectorReadout& TRestDataSetGainMap::FindReadout(const TRestDataSet& dataSet) const {
    const auto managers = dataSet.GetMetadataOfType<TRestDetectorReadoutManager>();
    const std::string user = "TRestDataSetGainMap '" + fName + "'";
    if (managers.size() != 1) {
        throw std::runtime_error(user + ": the dataset " + dataSet.fInputFileName + " has " +
                                 std::to_string(managers.size()) +
                                 " TRestDetectorReadoutManager (one expected); give splitX and splitY");
    }
    std::string name = fReadout;
    return *managers.front()->SelectReadout(name, user);
}

std::pair<int, int> TRestDataSetGainMap::GetSegment(double x, double y) const {
    return {SegmentIndex(fSplitX, x), SegmentIndex(fSplitY, y)};
}

double TRestDataSetGainMap::GetSlope(double x, double y) const {
    const auto [i, j] = GetSegment(x, y);
    if (i >= static_cast<int>(fSlope.size()) || j >= static_cast<int>(fSlope[i].size())) return 0;
    return fSlope[i][j];
}

double TRestDataSetGainMap::GetIntercept(double x, double y) const {
    const auto [i, j] = GetSegment(x, y);
    if (i >= static_cast<int>(fIntercept.size()) || j >= static_cast<int>(fIntercept[i].size())) return 0;
    return fIntercept[i][j];
}

namespace {
// Linear fit of the calibration points (intercept, slope); NaN (the segment not calibrated) if it fails, e.g.
// a segment where no peak could be fitted
std::pair<double, double> FitLineOrNaN(TGraph& graph, const std::string& name) {
    try {
        return TRestPeakFit::FitLine(graph);
    } catch (const std::exception& e) {
        RESTWarning << "TRestDataSetGainMap: no calibration for " << name << ": " << e.what() << RESTendl;
        const double nan = std::numeric_limits<double>::quiet_NaN();
        return {nan, nan};
    }
}
}  // namespace

std::pair<double, double> TRestDataSetGainMap::FitPeaks(TH1D& spectrum, TGraph& graph,
                                                        std::string* problem) const {
    graph.Set(0);
    if (spectrum.Integral() <= 0) {
        if (problem) *problem = "empty spectrum";
        RESTError << "TRestDataSetGainMap '" << fName << "': empty spectrum " << spectrum.GetName()
                  << RESTendl;
        // Not calibrated (NaN): a calibration (0, 0) would give 0 keV, a valid energy, to its events
        const double nan = std::numeric_limits<double>::quiet_NaN();
        return {nan, nan};
    }
    // The first problem of the fits of the peaks (empty: none)
    std::string first;
    auto report = [&](const std::string& message) {
        RESTWarning << "TRestDataSetGainMap '" << fName << "': " << spectrum.GetName() << ": " << message
                    << RESTendl;
        if (first.empty()) first = message;
    };

    // The position of the peaks from the maximum of the spectrum, the first peak
    const double maximumEnergy = fPeaks.front().fEnergy;
    for (size_t c = 0; c < fPeaks.size(); c++) {
        const double energy = fPeaks[c].fEnergy;
        const auto fractions = fPeaks[c].GetWindow(fWindow);
        const auto zone = fPeaks[c].HasRange()
                              ? fPeaks[c].fRange
                              : TRestPeakFit::EstimateWindow(spectrum, maximumEnergy, energy, fractions);
        auto window = zone;
        if (fPeakSearch) {
            if (const auto found = TRestPeakFit::FindPeakWindow(spectrum, zone, fractions)) {
                window = *found;
            } else {
                // Not a reason to reject: a wide peak may have its maximum at the edge of the zone; a fit
                // on something else is caught by its mean at the edge of the window or by its gain
                RESTWarning << "TRestDataSetGainMap '" << fName << "': " << spectrum.GetName()
                            << ": no significant peak of " << energy << " keV in (" << zone.first << ", "
                            << zone.second << "), fitted in it" << RESTendl;
            }
        }
        const auto [start, end] = window;
        const auto fit =
            EstimatePeak(spectrum, start, end, FitName(c), fPeakEstimator, fPeakModel, fBackground);
        const double counts = spectrum.Integral(spectrum.FindFixBin(start), spectrum.FindFixBin(end));
        if (counts < fMinEntries) {
            report(TRestTools::Format("%g counts in the window of %g keV (%g, %g), minEntries %d", counts,
                                      energy, start, end, fMinEntries));
        } else if (TRestPeakFit::IsAtWindowEdge(spectrum, fit.mean, start, end)) {
            // The mean of the fit is bounded to the window: at its edge (within a bin), not a peak
            report(TRestTools::Format("the peak of %g keV fitted at %g, at the edge of its window (%g, %g)",
                                      energy, fit.mean, start, end));
        } else if (!fit.valid && fPeakEstimator == "fit") {
            // Not a reason to reject: RooFit gives a status other than 0 for good fits (HESSE warnings)
            RESTWarning << "TRestDataSetGainMap '" << fName << "': " << spectrum.GetName() << ": fit of "
                        << energy << " keV not good (status " << fit.status << ", covariance quality "
                        << fit.covQual << ", sigma " << fit.sigma << ")" << RESTendl;
        }
        RESTDebug << "  " << spectrum.GetName() << ": peak " << energy << " keV fitted in (" << start << ", "
                  << end << "): " << fit.mean << RESTendl;
        graph.SetPoint(graph.GetN(), fit.mean, energy);
    }
    if (fZeroPoint) graph.SetPoint(graph.GetN(), 0, 0);
    if (problem) *problem = first;
    return FitLineOrNaN(graph, spectrum.GetName());
}

std::string TRestDataSetGainMap::Rejection(double entries, const std::string& problem, double slope) const {
    if (entries <= 0) return "empty spectrum";
    if (entries < fMinEntries) return TRestTools::Format("%g entries, minEntries %d", entries, fMinEntries);
    if (!problem.empty()) return problem;
    if (!std::isfinite(slope) || slope <= 0) return "no calibration line";
    const double gain = fFullSlope / slope;
    if (fMaxGainDeviation > 0 && std::isfinite(gain) && std::abs(gain - 1) > fMaxGainDeviation)
        return TRestTools::Format("relative gain %.3f, maxGainDeviation %g", gain, fMaxGainDeviation);
    return "";
}

std::string TRestDataSetGainMap::GetRejection(int x, int y) const {
    const auto found = std::find(fRejected.begin(), fRejected.end(), std::vector<int>{x, y});
    if (found == fRejected.end()) return "";
    const size_t index = std::distance(fRejected.begin(), found);
    return index < fRejectionReasons.size() ? fRejectionReasons[index] : "rejected";
}

bool TRestDataSetGainMap::IsRejected(int x, int y) const {
    return std::find(fRejected.begin(), fRejected.end(), std::vector<int>{x, y}) != fRejected.end();
}

std::pair<double, double> TRestDataSetGainMap::UpdateLinearFit(TH1D& spectrum, TGraph& graph) const {
    graph.Set(0);
    for (size_t i = 0; i < fPeaks.size(); i++) {
        const double mean = TRestPeakFit::GetPeakMean(spectrum, FitName(i));
        if (std::isnan(mean)) {
            RESTWarning << "TRestDataSetGainMap '" << fName << "': no fit " << FitName(i) << " of the peak "
                        << static_cast<double>(fPeaks[i].fEnergy) << " keV in " << spectrum.GetName()
                        << RESTendl;
            continue;
        }
        graph.SetPoint(graph.GetN(), mean, static_cast<double>(fPeaks[i].fEnergy));
    }
    if (fZeroPoint) graph.SetPoint(graph.GetN(), 0, 0);
    return FitLineOrNaN(graph, spectrum.GetName());
}

void TRestDataSetGainMap::ComputeParameters(const TRestDataSet& reference, ROOT::RDF::RNode frame) {
    // The extent of the readout, divided in segments
    if (fSplitX.empty() || fSplitY.empty()) {
        const auto [minimum, maximum] = FindReadout(reference).GetChannelsBoundingBox();
        const double low[3] = {minimum.X(), minimum.Y(), minimum.Z()};
        const double high[3] = {maximum.X(), maximum.Y(), maximum.Z()};
        // The plane of the readout: its normal is the axis of smallest extent (Z for a plane XY), X and Y
        // of the map the two other axes in cyclic order (those of the strips of a Micromegas)
        int normal = 2;
        for (int a = 0; a < 3; a++)
            if (high[a] - low[a] < high[normal] - low[normal]) normal = a;
        const int axisX = (normal + 1) % 3, axisY = (normal + 2) % 3;
        if (!std::isfinite(low[axisX]) || !std::isfinite(high[axisX])) {
            throw std::runtime_error("TRestDataSetGainMap '" + fName +
                                     "': the readout has no channels (give splitX and splitY)");
        }
        if (fSplitX.empty()) fSplitX = EqualSplit(fSegments.first, low[axisX], high[axisX]);
        if (fSplitY.empty()) fSplitY = EqualSplit(fSegments.second, low[axisY], high[axisY]);
        const char* names = "xyz";
        RESTInfo << "TRestDataSetGainMap '" << fName << "': readout extent " << names[axisX] << " ["
                 << low[axisX] << ", " << high[axisX] << "], " << names[axisY] << " [" << low[axisY] << ", "
                 << high[axisY] << "]" << RESTendl;
    }

    // Automatic range: up to where the last 1% of the spectrum starts (as legacy)
    if (!(fRange.first < fRange.second)) {
        auto automatic = frame.Histo1D({"automatic", "", fNBins, 0, 0}, fObservable);
        const TH1D& histogram = *automatic;
        const double integral = histogram.Integral();
        const double xMax = histogram.GetXaxis()->GetXmax();
        double fraction = 1, atEnd = 0;
        const double step = 0.66;
        while (integral > 0 && atEnd / integral < 0.01 && fraction > 0.001) {
            fraction *= step;
            atEnd = histogram.Integral(histogram.FindFixBin(xMax * fraction), histogram.FindFixBin(xMax));
        }
        fRange.second = xMax * fraction / step;
        RESTDebug << "TRestDataSetGainMap '" << fName << "': range (" << fRange.first << ", " << fRange.second
                  << ")" << RESTendl;
    }

    // All the spectra booked before the event loop
    auto full = frame.Histo1D({"spectrum", "", fNBins, fRange.first, fRange.second}, fObservable);
    const int nX = GetNumberOfSegmentsX(), nY = GetNumberOfSegmentsY();
    std::vector<std::vector<ROOT::RDF::RResultPtr<TH1D>>> segments(nX);
    auto inside = [](const std::string& column, double lower, double upper) {
        return TRestTools::Format("%s >= %.17g && %s < %.17g", column.c_str(), lower, column.c_str(), upper);
    };
    for (int i = 0; i < nX; i++) {
        for (int j = 0; j < nY; j++) {
            std::string cut = inside(fSpatialObservableX, fSplitX[i], fSplitX[i + 1]) + " && " +
                              inside(fSpatialObservableY, fSplitY[j], fSplitY[j + 1]);
            if (!fSpatialObservableXSecondary.empty())
                cut += " && " + inside(fSpatialObservableXSecondary, fSplitX[i], fSplitX[i + 1]);
            if (!fSpatialObservableYSecondary.empty())
                cut += " && " + inside(fSpatialObservableYSecondary, fSplitY[j], fSplitY[j + 1]);
            const std::string name = SegmentName("spectrum", i, j);
            segments[i].push_back(frame.Filter(cut).Histo1D(
                {name.c_str(), "", fNBins, fRange.first, fRange.second}, fObservable));
        }
    }

    auto keep = [this](const TH1D& histogram) {
        std::unique_ptr<TH1D> copy(static_cast<TH1D*>(histogram.Clone()));
        copy->SetDirectory(nullptr);
        copy->SetTitle((";" + fObservable + ";Counts").c_str());
        return copy;
    };
    auto newGraph = [this](const std::string& name) {
        auto graph = std::make_unique<TGraph>();
        graph->SetName(name.c_str());
        graph->SetTitle((";" + fObservable + ";Energy (keV)").c_str());
        return graph;
    };

    fFullSpectrum = keep(*full);
    fFullLinearFit = newGraph("linearFit");
    std::tie(fFullIntercept, fFullSlope) = FitPeaks(*fFullSpectrum, *fFullLinearFit);

    fSegmentSpectra.clear();
    fSegmentSpectra.resize(nX);
    fSegmentLinearFits.clear();
    fSegmentLinearFits.resize(nX);
    fSlope.assign(nX, std::vector<double>(nY, 0));
    fIntercept.assign(nX, std::vector<double>(nY, 0));
    fRejected.clear();
    fRejectionReasons.clear();
    for (int i = 0; i < nX; i++) {
        for (int j = 0; j < nY; j++) {
            fSegmentSpectra[i].push_back(keep(*segments[i][j]));
            fSegmentLinearFits[i].push_back(newGraph(SegmentName("linearFit", i, j)));
            TH1D& spectrum = *fSegmentSpectra[i][j];
            std::string problem;
            if (spectrum.GetEntries() >= fMinEntries) {
                std::tie(fIntercept[i][j], fSlope[i][j]) =
                    FitPeaks(spectrum, *fSegmentLinearFits[i][j], &problem);
            }
            const std::string reason = Rejection(spectrum.GetEntries(), problem, fSlope[i][j]);
            if (!reason.empty()) {
                RESTWarning << "TRestDataSetGainMap '" << fName << "': segment [" << i << "][" << j
                            << "] rejected (" << reason << "): calibrated with "
                            << (fFillRejected ? "its valid neighbours (or the whole readout)"
                                              : "the whole readout")
                            << RESTendl;
                fRejected.push_back({i, j});
                fRejectionReasons.push_back(reason);
            }
        }
    }
    RESTInfo << "TRestDataSetGainMap '" << fName << "': " << fRejected.size() << " of " << nX * nY
             << " segments rejected" << RESTendl;
    CalibrateRejected();
    UpdateYAMLFromParams<TRestDataSetGainMap>(fNode);
}

void TRestDataSetGainMap::CalibrateRejected() {
    const int nX = static_cast<int>(fSlope.size());
    const int nY = nX > 0 ? static_cast<int>(fSlope[0].size()) : 0;
    std::vector<std::vector<bool>> valid(nX, std::vector<bool>(nY, true));
    for (const auto& segment : fRejected) valid[segment[0]][segment[1]] = false;
    const std::string filledWith = "; filled with ";
    int filled = 0;
    for (size_t r = 0; r < fRejected.size(); r++) {
        const int i = fRejected[r][0], j = fRejected[r][1];
        // The valid neighbours (their calibrations are not changed here)
        double slopeSum = 0, interceptSum = 0;
        int neighbours = 0;
        for (int a = std::max(i - 1, 0); fFillRejected && a <= std::min(i + 1, nX - 1); a++) {
            for (int b = std::max(j - 1, 0); b <= std::min(j + 1, nY - 1); b++) {
                if (!valid[a][b]) continue;
                slopeSum += fSlope[a][b];
                interceptSum += fIntercept[a][b];
                neighbours++;
            }
        }
        fSlope[i][j] = neighbours > 0 ? slopeSum / neighbours : fFullSlope;
        fIntercept[i][j] = neighbours > 0 ? interceptSum / neighbours : fFullIntercept;
        if (neighbours > 0) filled++;
        if (r < fRejectionReasons.size()) {
            // The filling of a previous call (before a refit) replaced
            std::string& reason = fRejectionReasons[r];
            reason = reason.substr(0, reason.find(filledWith));
            if (neighbours > 0) reason += filledWith + std::to_string(neighbours) + " neighbours";
        }
    }
    if (fFillRejected) {
        RESTInfo << "TRestDataSetGainMap '" << fName << "': " << filled
                 << " rejected segments filled with their valid neighbours" << RESTendl;
    }
}

void TRestDataSetGainMap::Apply(TRestDataSet& dataSet) const {
    ROOT::RDF::RNode frame = dataSet.GetDataFrame();

    // The calibration copied: the data frame can be used after this process
    const std::vector<double> splitX = fSplitX, splitY = fSplitY;
    const std::vector<std::vector<double>> slope = fSlope, intercept = fIntercept;
    const std::string observable = AsDouble(frame, fObservable);
    const std::string x = AsDouble(frame, fSpatialObservableX);
    const std::string y = AsDouble(frame, fSpatialObservableY);
    auto calibrate = [splitX, splitY, slope, intercept](double value, double posX, double posY) {
        // Without position (NaN) the event cannot be calibrated with a segment
        if (!std::isfinite(posX) || !std::isfinite(posY)) return std::numeric_limits<double>::quiet_NaN();
        const size_t i = SegmentIndex(splitX, posX), j = SegmentIndex(splitY, posY);
        if (i >= slope.size() || j >= slope[i].size()) return std::numeric_limits<double>::quiet_NaN();
        return slope[i][j] * value + intercept[i][j];
    };
    frame = DefineColumn(frame, GetEnergyColumn(), calibrate, {observable, x, y});
    // A function, not an expression: a NaN calibration (empty spectrum) is not a C++ literal
    const double fullSlope = fFullSlope, fullIntercept = fFullIntercept;
    frame = DefineColumn(
        frame, GetEnergyNoSegmentationColumn(),
        [fullSlope, fullIntercept](double value) { return fullSlope * value + fullIntercept; }, {observable});

    dataSet.SetDataFrame(frame, {GetEnergyColumn(), GetEnergyNoSegmentationColumn()});
}

TH1D* TRestDataSetGainMap::GetSegmentSpectrum(int x, int y) const {
    if (x < 0 || y < 0 || x >= static_cast<int>(fSegmentSpectra.size()) ||
        y >= static_cast<int>(fSegmentSpectra[x].size()))
        return nullptr;
    return fSegmentSpectra[x][y].get();
}

TGraph* TRestDataSetGainMap::GetSegmentLinearFit(int x, int y) const {
    if (x < 0 || y < 0 || x >= static_cast<int>(fSegmentLinearFits.size()) ||
        y >= static_cast<int>(fSegmentLinearFits[x].size()))
        return nullptr;
    return fSegmentLinearFits[x][y].get();
}

void TRestDataSetGainMap::Refit(int x, int y, size_t peak, const std::pair<double, double>& range) {
    TH1D* spectrum = GetSegmentSpectrum(x, y);
    TGraph* graph = GetSegmentLinearFit(x, y);
    if (!spectrum || !graph) {
        RESTError << "TRestDataSetGainMap '" << fName << "': no segment [" << x << "][" << y
                  << "] (fitted or read?)" << RESTendl;
        return;
    }
    if (peak >= fPeaks.size()) {
        RESTError << "TRestDataSetGainMap '" << fName << "': no peak " << peak << RESTendl;
        return;
    }
    EstimatePeak(*spectrum, range.first, range.second, FitName(peak), fPeakEstimator, fPeakModel,
                 fBackground);
    std::tie(fIntercept[x][y], fSlope[x][y]) = UpdateLinearFit(*spectrum, *graph);
    // A refit giving a calibration line accepts a rejected segment; otherwise it is rejected
    const auto found = std::find(fRejected.begin(), fRejected.end(), std::vector<int>{x, y});
    if (std::isfinite(fSlope[x][y]) && fSlope[x][y] > 0) {
        if (found != fRejected.end()) {
            const size_t index = std::distance(fRejected.begin(), found);
            fRejected.erase(found);
            if (index < fRejectionReasons.size()) fRejectionReasons.erase(fRejectionReasons.begin() + index);
        }
    } else if (found == fRejected.end()) {
        fRejected.push_back({x, y});
        fRejectionReasons.push_back("no calibration line after a refit");
    }
    // The segment if it is rejected, and those filled with it
    CalibrateRejected();
    UpdateYAMLFromParams<TRestDataSetGainMap>(fNode);
}

void TRestDataSetGainMap::RefitAt(double x, double y, double energy, const std::pair<double, double>& range) {
    for (size_t i = 0; i < fPeaks.size(); i++) {
        if (std::abs(static_cast<double>(fPeaks[i].fEnergy) - energy) <= 1e-9 * std::abs(energy)) {
            const auto [indexX, indexY] = GetSegment(x, y);
            Refit(indexX, indexY, i, range);
            return;
        }
    }
    RESTError << "TRestDataSetGainMap '" << fName << "': no peak of " << energy << " keV" << RESTendl;
}

void TRestDataSetGainMap::RefitFull(size_t peak, const std::pair<double, double>& range) {
    if (!fFullSpectrum || !fFullLinearFit) {
        RESTError << "TRestDataSetGainMap '" << fName << "': no spectrum (fitted or read?)" << RESTendl;
        return;
    }
    if (peak >= fPeaks.size()) {
        RESTError << "TRestDataSetGainMap '" << fName << "': no peak " << peak << RESTendl;
        return;
    }
    EstimatePeak(*fFullSpectrum, range.first, range.second, FitName(peak), fPeakEstimator, fPeakModel,
                 fBackground);
    std::tie(fFullIntercept, fFullSlope) = UpdateLinearFit(*fFullSpectrum, *fFullLinearFit);
    CalibrateRejected();
    UpdateYAMLFromParams<TRestDataSetGainMap>(fNode);
}

void TRestDataSetGainMap::DrawSegmentSpectrum(int x, int y, bool drawFits, int color) const {
    TH1D* spectrum = GetSegmentSpectrum(x, y);
    if (!spectrum) {
        RESTError << "TRestDataSetGainMap '" << fName << "': no segment [" << x << "][" << y << "]"
                  << RESTendl;
        return;
    }
    // A rejected segment: marked, its fits not drawn
    const bool rejected = IsRejected(x, y);
    spectrum->SetTitle(TRestTools::Format("x=[%g, %g) y=[%g, %g)%s;%s;Counts", fSplitX[x], fSplitX[x + 1],
                                          fSplitY[y], fSplitY[y + 1], rejected ? " rejected" : "",
                                          fObservable.c_str())
                           .c_str());
    if (color >= 0) spectrum->SetLineColor(color);
    SetFitsDrawn(*spectrum, fPeaks.size(), drawFits && !rejected);
    spectrum->Draw("same");
}

void TRestDataSetGainMap::DrawSpectrum(bool drawFits, int color, TCanvas* canvas) const {
    const int nX = static_cast<int>(fSegmentSpectra.size());
    if (nX == 0) {
        RESTError << "TRestDataSetGainMap '" << fName << "': no spectra (fitted or read?)" << RESTendl;
        return;
    }
    const int nY = static_cast<int>(fSegmentSpectra[0].size());
    canvas = SegmentsCanvas(canvas, fName + "_spectra", nX, nY);
    for (int i = 0; i < nX; i++) {
        for (int j = 0; j < nY; j++) {
            canvas->cd(SegmentPad(i, j, nX, nY));
            DrawSegmentSpectrum(i, j, drawFits, color);
        }
    }
}

void TRestDataSetGainMap::DrawFullSpectrum(bool drawFits, int color, TCanvas* canvas) const {
    if (!fFullSpectrum) {
        RESTError << "TRestDataSetGainMap '" << fName << "': no spectrum (fitted or read?)" << RESTendl;
        return;
    }
    if (!canvas) canvas = new TCanvas((fName + "_fullSpectrum").c_str(), fName.c_str());
    canvas->cd();
    fFullSpectrum->SetTitle(("Full spectrum;" + fObservable + ";Counts").c_str());
    if (color >= 0) fFullSpectrum->SetLineColor(color);
    SetFitsDrawn(*fFullSpectrum, fPeaks.size(), drawFits);
    fFullSpectrum->Draw("same");
}

void TRestDataSetGainMap::DrawSegmentLinearFit(int x, int y) const {
    TGraph* graph = GetSegmentLinearFit(x, y);
    if (!graph) {
        RESTError << "TRestDataSetGainMap '" << fName << "': no segment [" << x << "][" << y << "]"
                  << RESTendl;
        return;
    }
    graph->SetTitle(TRestTools::Format("Linear fit x=[%g, %g) y=[%g, %g);%s;Energy (keV)", fSplitX[x],
                                       fSplitX[x + 1], fSplitY[y], fSplitY[y + 1], fObservable.c_str())
                        .c_str());
    graph->Draw("AL*");
}

void TRestDataSetGainMap::DrawLinearFit(TCanvas* canvas) const {
    const int nX = static_cast<int>(fSegmentLinearFits.size());
    if (nX == 0) {
        RESTError << "TRestDataSetGainMap '" << fName << "': no linear fits (fitted or read?)" << RESTendl;
        return;
    }
    const int nY = static_cast<int>(fSegmentLinearFits[0].size());
    canvas = SegmentsCanvas(canvas, fName + "_linearFits", nX, nY);
    for (int i = 0; i < nX; i++) {
        for (int j = 0; j < nY; j++) {
            canvas->cd(SegmentPad(i, j, nX, nY));
            DrawSegmentLinearFit(i, j);
        }
    }
}

std::unique_ptr<TH2D> TRestDataSetGainMap::GetGainMap(size_t peak, bool fullReadoutAsReference) const {
    if (peak >= fPeaks.size()) {
        RESTError << "TRestDataSetGainMap '" << fName << "': no peak " << peak << RESTendl;
        return nullptr;
    }
    const int nX = static_cast<int>(fSegmentSpectra.size());
    if (nX == 0 || !fFullSpectrum) {
        RESTError << "TRestDataSetGainMap '" << fName << "': no spectra (fitted or read?)" << RESTendl;
        return nullptr;
    }
    const int nY = static_cast<int>(fSegmentSpectra[0].size());
    // Position of the peak: mean of its fit
    auto position = [&](const TH1D* spectrum) {
        return spectrum ? TRestPeakFit::GetPeakMean(*spectrum, FitName(peak))
                        : std::numeric_limits<double>::quiet_NaN();
    };
    const double reference = fullReadoutAsReference
                                 ? position(fFullSpectrum.get())
                                 : position(GetSegmentSpectrum((nX - 1) / 2, (nY - 1) / 2));

    const std::string title =
        TRestTools::Format("Gain map for energy %g keV;%s;%s", static_cast<double>(fPeaks[peak].fEnergy),
                           fSpatialObservableX.c_str(), fSpatialObservableY.c_str());
    // Not attached to the current directory (e.g. the output file while the objects are written)
    const bool addDirectory = TH1::AddDirectoryStatus();
    TH1::AddDirectory(false);
    auto map = std::make_unique<TH2D>(("relativeGain_" + std::to_string(peak)).c_str(), title.c_str(), nX,
                                      fSplitX.data(), nY, fSplitY.data());
    TH1::AddDirectory(addDirectory);
    for (int i = 0; i < nX; i++) {
        for (int j = 0; j < nY; j++) {
            map->SetBinContent(i + 1, j + 1,
                               IsRejected(i, j) ? 0 : position(GetSegmentSpectrum(i, j)) / reference);
        }
    }
    map->SetStats(false);
    return map;
}

void TRestDataSetGainMap::DrawGainMap(size_t peak, bool fullReadoutAsReference, bool showText) const {
    std::unique_ptr<TH2D> owned = GetGainMap(peak, fullReadoutAsReference);
    if (!owned) return;
    const std::string name = fName + "_gainMap" + std::to_string(peak);
    auto* canvas = new TCanvas(name.c_str(), name.c_str());
    canvas->cd();
    // Left to the canvas, drawn twice (colz and text): not deleted by it
    TH2D* map = owned.release();
    map->SetName(("h" + name).c_str());
    map->Draw("colz");
    map->SetBarOffset(0.2);
    if (showText) map->Draw("TEXT SAME");
}

void TRestDataSetGainMap::WriteObjects(TDirectory* directory) const {
    if (fFullSpectrum) directory->WriteObject(fFullSpectrum.get(), fFullSpectrum->GetName());
    if (fFullLinearFit) directory->WriteObject(fFullLinearFit.get(), fFullLinearFit->GetName());
    for (const auto& column : fSegmentSpectra)
        for (const auto& spectrum : column)
            if (spectrum) directory->WriteObject(spectrum.get(), spectrum->GetName());
    for (const auto& column : fSegmentLinearFits)
        for (const auto& graph : column)
            if (graph) directory->WriteObject(graph.get(), graph->GetName());
    // The relative gain of the segments for each peak (derived from the spectra: not read back)
    for (size_t peak = 0; peak < fPeaks.size() && fFullSpectrum && !fSegmentSpectra.empty(); peak++) {
        if (auto map = GetGainMap(peak)) directory->WriteObject(map.get(), map->GetName());
    }
}

void TRestDataSetGainMap::ReadObjects(TDirectory* directory) {
    if (!directory) return;
    auto readHistogram = [directory](const std::string& key) -> std::unique_ptr<TH1D> {
        auto* object = directory->Get<TH1D>(key.c_str());
        if (!object) return nullptr;
        std::unique_ptr<TH1D> copy(static_cast<TH1D*>(object->Clone()));
        copy->SetDirectory(nullptr);
        return copy;
    };
    auto readGraph = [directory](const std::string& key) -> std::unique_ptr<TGraph> {
        auto* object = directory->Get<TGraph>(key.c_str());
        return object ? std::unique_ptr<TGraph>(static_cast<TGraph*>(object->Clone())) : nullptr;
    };
    fFullSpectrum = readHistogram("spectrum");
    fFullLinearFit = readGraph("linearFit");
    const int nX = GetNumberOfSegmentsX(), nY = GetNumberOfSegmentsY();
    fSegmentSpectra.clear();
    fSegmentSpectra.resize(std::max(nX, 0));
    fSegmentLinearFits.clear();
    fSegmentLinearFits.resize(std::max(nX, 0));
    for (int i = 0; i < nX; i++) {
        for (int j = 0; j < nY; j++) {
            fSegmentSpectra[i].push_back(readHistogram(SegmentName("spectrum", i, j)));
            fSegmentLinearFits[i].push_back(readGraph(SegmentName("linearFit", i, j)));
        }
    }
}
