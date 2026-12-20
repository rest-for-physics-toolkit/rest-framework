/// \class TRestAnalysisPlot
/// Combined canvas with the observables of the analysis tree of one or several files (a pattern, e.g.
/// R*_ANA.root): first one pad per panel (text) and then one pad per plot (histograms). The analysis trees
/// are read with an RDataFrame: all the histograms and statistics are filled in a single loop.
/// The input is its inputFileName: a run file, a dataset or a pattern of them (all run files or all
/// datasets), from which a TRestDataSet is generated in memory (TRestDataSet::Generate, nothing written:
/// the same reading of the runs, a run twice or a run file without TRestRun is an error), so the run times
/// and run.key are those of its runs; a manager with only plots has no TRestRun nor
/// TRestDataSet section (`restManager --c plots.yaml --i "R*_ANA.root"`: --i is the inputFileName of every
/// plot). Without inputFileName, TRestManager runs it after the pipeline, on its output file (also the
/// dataset generated or processed by the manager). From
/// restRoot, PlotCombinedCanvas(fileName, manager), or PlotCombinedCanvas(dataSet, manager) with the data
/// frame of a TRestDataSet (e.g. with columns added with Define).
///
/// ### Parameters
/// * inputFileName: a run file, a dataset or a pattern of files (e.g. R*_ANA.root). Empty (default): the
///   output of the pipeline of the manager.
/// * cuts: names of the TRestCut (defined in the manager) applied to all the data. The input is read as a
///   dataset: the cuts can use run parameters, dates and units as those of TRestDataSet.
/// * outputFileName: ROOT file of the combined canvas and the histograms, its own (not the one of the
///   TRestRun); [parameter] of the run (the first run of the input) (e.g. "R[runNumber]_[runTag]_plots.root")
///   and {expressions} are replaced. A data file (with analysis tree, e.g. the output of the pipeline) is
///   updated, keeping its data; otherwise the file is created with the metadata of the manager (the following
///   plots of the same manager update it). Empty (default): not written.
/// * save: image of the combined canvas (pdf, png...; {expressions} are replaced, e.g.
///   "Plots_{run.runTag}.pdf"). Empty: not saved.
/// * previewPlot: if true the canvas is shown, scaled to fit in the screen, and the files are saved
///   when Enter is pressed (changes to the histograms are kept, changes to the pads are not).
/// * canvasSize: size in pixels of the saved files (the preview window keeps its aspect ratio).
/// * paletteStyle (57), canvasSize ([800, 600]), canvasDivisions ([2, 2]), canvasDivisionMargins
///   ([0.01, 0.01]), legendPosition ([x1, y1, x2, y2] = [0.7, 0.75, 0.88, 0.88]).
///
/// ### Panels
/// `panels`: list of panels, with textSize (0.05), precision (significant digits, 3), cuts (TRestCut
/// names, besides the global ones), enabled (true) and `labels`: list of text and position ([x, y] in
/// pad coordinates). In the text, each {expression|format} is replaced by its value; the format is
/// optional, printf style (a single conversion of a number: %.2f, %e, %g, %a, with text around it) or a
/// number of significant digits; another format (%d, %s) is ignored with a warning. In the expression:
/// * entries, allEntries (with the global cuts only, e.g. {entries/allEntries} is the fraction of the
///   events that pass the cuts of the panel), runLength (hours, from the start and end time of each run,
///   not affected by the cuts; without them, from the first and last timeSeconds), exposureTime (hours,
///   the real time the simulations represent, not their computing time: TRestRunInfo::fExposureTime of the
///   runs, e.g. of the cosmic rays of restG4, 0 for data), meanRate (Hz), startTime and endTime (dates),
///   cuts (expression of the cuts of the panel);
/// * run.key (TRestRunInfo of the first run, e.g. run.runTag, and its runInfo, e.g. run.runInfo.meshVoltage)
///   and instance.key... (any metadata of the first file, e.g. medium.charge.driftField);
/// * mean(obs), sigma(obs), min(obs), max(obs): of an observable with the cuts of the panel (only its
///   finite values: NaN, e.g. a line observable not defined, are ignored); an observable that is not a
///   column or not a number gives a warning and is written as ?;
/// * any arithmetic of them (TFormula), e.g. {entries/runLength|%.1f}.
/// A single reference to a text (e.g. run.runTag, run.runInfo.meshVoltage: 300 V) is written as it is.
///
/// ### Plots
/// `plots`: list of plots, with name, title, xLabel, yLabel, logX/logY/logZ, gridX/gridY, legend,
/// timeDisplay (X axis as dates, e.g. timeSeconds), marginLeft/Right/Top/Bottom, stackOption ("nostack"),
/// normalize (integral of each histogram), scale (each histogram divided by this expression of binSize,
/// the bin width or its area for a 2D histogram, entries, integral, runLength and exposureTime, e.g.
/// "binSize*runLength*3600" for a rate), save (file of
/// the pad alone), enabled (true) and `histos`: list of histograms with
/// * name (legend and name in outputFileName; default the plot name for a plot of a single histogram, and
///   plotName_index in `histos`), option (draw option), cuts (TRestCut names), stats (only for plots of a
///   single histogram),
///   lineColor, lineWidth, lineStyle, fillColor, fillStyle (numbers or names: colors as red or kRed+2
///   or #rrggbb, line styles solid, dashed, dotted, dashDotted, fill styles as legacy);
/// * variables: one (1D) or two (2D, X and Y) of {name, range: [min, max], nBins (100)}; without range
///   (or min >= max) the range is automatic (with timeDisplay, the X axis is the run: from its start to its
///   end time). The name is an observable or an expression of them (C++, as the cuts), e.g.
///   "sqrt(hitsAna_MeanX*hitsAna_MeanX + hitsAna_MeanY*hitsAna_MeanY)" or, for a time with nanoseconds,
///   "timeSeconds + 1e-9*timeNanoSecs". Vector observables fill one entry per element, and can be selected
///   element by element, e.g.
///   "rawToSignal_SignalsPhysicalID[rawToSignal_SignalsMaxAmplitude > 25]" (the channels of the signals
///   over 25); the cuts select events, e.g. "Sum(rawToSignal_SignalsMaxAmplitude > 25) == 1".
/// A plot with a single histogram can give its keys directly, without `histos`.
///
/// Example:
///
///    fiducial:
///      class: "TRestCut"
///      conditions:
///        originX: "trackLineAnalysis_OriginX > 20 && trackLineAnalysis_OriginX < 225"
///    upwards:
///      class: "TRestCut"
///      conditions:
///        downwards: "trackLineAnalysis_Downwards < 0"
///    plots:
///      class: "TRestAnalysisPlot"
///      canvasSize: [1200, 1200]
///      canvasDivisions: [2, 2]
///      save: "Plots_{run.runTag}.pdf"
///      cuts: ["fiducial"]
///      panels:
///        - labels:
///            - {text: "Run tag: {run.runTag}", position: [0.1, 0.82]}
///            - {text: "Mesh: {run.runInfo.meshVoltage}", position: [0.1, 0.74]}
///            - {text: "Rate: {entries/runLength|%.1f} per hour", position: [0.1, 0.66]}
///            - {text: "Mean angle: {mean(trackLineAnalysis_Angle)} rad", position: [0.1, 0.58]}
///      plots:
///        - name: "Spectra"
///          xLabel: "Energy (ADC)"
///          legend: true
///          histos:
///            - name: "All"
///              variables: [{name: "trackLineAnalysis_Energy", range: [0, 1e6], nBins: 200}]
///            - name: "Upwards"
///              variables: [{name: "trackLineAnalysis_Energy", range: [0, 1e6], nBins: 200}]
///              cuts: ["upwards"]
///              lineColor: "kRed+2"
///        - name: "Origin"
///          option: "colz"
///          variables:
///            - {name: "trackLineAnalysis_OriginX", range: [0, 250 mm], nBins: 125}
///            - {name: "trackLineAnalysis_OriginY", range: [0, 250 mm], nBins: 125}
///
/// Migrated from legacy TRestDataSetPlot (JuanAn Garcia, Álvaro Ezquerro), without a TRestDataSet section:
/// it generates one in memory from its inputFileName. Differences: the cuts are TRestCut of the manager
/// referenced by name; the panel keys variable, metadata, observable and expression are a single label text
/// with {expressions} (observables with mean(...) etc. instead of names with '_', metadata by instance and
/// key, also the runInfo of the run as run.runInfo.key); YAML lists instead of elements; the TApplication
/// preview waits for Enter.

#include "TRestAnalysisPlot.h"

#include <TApplication.h>
#include <TAttFill.h>
#include <TAttLine.h>
#include <TColor.h>
#include <TFile.h>
#include <TFormula.h>
#include <TH1D.h>
#include <TH2D.h>
#include <TKey.h>
#include <TROOT.h>
#include <TStyle.h>
#include <TSystem.h>
#include <TTree.h>
#include <TVirtualX.h>

#include <ROOT/RDataFrame.hxx>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>

#include "TRestCut.h"
#include "TRestDataSet.h"
#include "TRestManager.h"
#include "TRestPlotTools.h"
#include "TRestRun.h"
#include "TRestSystemOfUnits.h"
#include "TRestTools.h"
#include "TRestYAMLUtils.h"

using TRestPlotTools::Evaluator;
using TRestPlotTools::kFillStyles;
using TRestPlotTools::kLineStyles;
using TRestPlotTools::kScalarTypes;
using TRestPlotTools::kStatistic;
using TRestPlotTools::ParseColor;
using TRestPlotTools::ParseStyle;
using TRestTools::Trim;
using TRestYAMLUtils::CheckKeys;
using TRestYAMLUtils::GetList;
using TRestYAMLUtils::GetParam;

namespace {
const bool kFieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    using P = TRestAnalysisPlot;
    reg.RegisterField<P>("inputFileName", &P::fInputFileName);
    reg.RegisterField<P>("cuts", &P::fCutNames);
    reg.RegisterField<P>("save", &P::fSave);
    reg.RegisterField<P>("outputFileName", &P::fOutputFileName);
    reg.RegisterField<P>("previewPlot", &P::fPreviewPlot);
    reg.RegisterField<P>("paletteStyle", &P::fPaletteStyle);
    reg.RegisterField<P>("canvasSize", &P::fCanvasSize);
    reg.RegisterField<P>("canvasDivisions", &P::fCanvasDivisions);
    reg.RegisterField<P>("canvasDivisionMargins", &P::fCanvasDivisionMargins);
    reg.RegisterField<P>("legendPosition", &P::fLegendPosition);
    reg.RegisterField<P>("panels", &P::fPanelsConfig);
    reg.RegisterField<P>("plots", &P::fPlotsConfig);
    return true;
}();

const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestAnalysisPlot", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestAnalysisPlot>(instanceName, params);
        });
    return true;
}();

/// Pad style, histograms (or stack), axis titles and legend of a plot in `pad`
void DrawPlot(TVirtualPad* pad, TRestAnalysisPlot::Plot& plot) {
    pad->cd();
    pad->SetLogx(plot.logX);
    pad->SetLogy(plot.logY);
    pad->SetLogz(plot.logZ);
    pad->SetGridx(plot.gridX);
    pad->SetGridy(plot.gridY);
    pad->SetLeftMargin(plot.marginLeft);
    pad->SetRightMargin(plot.marginRight);
    pad->SetTopMargin(plot.marginTop);
    pad->SetBottomMargin(plot.marginBottom);

    TAxis* xAxis = nullptr;
    TAxis* yAxis = nullptr;
    // A single histogram is drawn directly (statistics box and 2D options), several in a stack (all empty:
    // the first one, for the frame)
    if (plot.stack && plot.stack->GetNhists() > 0) {
        plot.stack->Draw(plot.stackOption.c_str());
        pad->Update();  // the stack has axes once painted
        xAxis = plot.stack->GetXaxis();
        yAxis = plot.stack->GetYaxis();
    } else if (!plot.histos.empty() && plot.histos.front().histo) {
        auto& histo = plot.histos.front();
        histo.histo->Draw(histo.drawOption.c_str());
        xAxis = histo.histo->GetXaxis();
        yAxis = histo.histo->GetYaxis();
    }
    if (xAxis && yAxis) {
        xAxis->SetTitle(plot.xLabel.c_str());
        yAxis->SetTitle(plot.yLabel.c_str());
        if (plot.timeDisplay) {
            xAxis->SetTimeDisplay(1);
            xAxis->SetTimeFormat("%d/%m %H:%M%F1970-01-01 00:00:00");
        }
    }
    if (plot.legendBox) plot.legendBox->Draw();
    pad->Modified();
    pad->Update();
}

/// Processes the GUI events (the canvas can be modified) until Enter is pressed in the terminal
void WaitForEnter() {
    std::cout << "TRestAnalysisPlot: press Enter to continue" << std::endl;
    std::atomic<bool> pressed{false};
    std::thread reader([&pressed] {
        std::cin.get();
        pressed = true;
    });
    while (!pressed) {
        gSystem->ProcessEvents();
        gSystem->Sleep(20);
    }
    reader.join();
}
}  // namespace

TRestAnalysisPlot::TRestAnalysisPlot() : TRestMetadata() { fName = "TRestAnalysisPlot"; }

TRestAnalysisPlot::TRestAnalysisPlot(const std::string& instanceName, const YAML::Node& node)
    : TRestMetadata(instanceName, node) {
    LoadConfig();
}

TRestAnalysisPlot::TRestAnalysisPlot(const std::string& fileName, const std::string& sectionName)
    : TRestMetadata(fileName, sectionName) {
    LoadConfig();
}

TRestAnalysisPlot::~TRestAnalysisPlot() {
    if (fCanvas && gROOT->GetListOfCanvases()->FindObject(fCanvas)) delete fCanvas;
}

void TRestAnalysisPlot::LoadConfig() {
    if (!fNode || fNode.IsNull()) {
        RESTError << "TRestAnalysisPlot::LoadConfig - YAML node is missing" << RESTendl;
        return;
    }
    UpdateParamsFromYAML<TRestAnalysisPlot>(fNode);
    if (fCanvasSize.size() != 2 || fCanvasDivisions.size() != 2 || fCanvasDivisionMargins.size() != 2 ||
        fLegendPosition.size() != 4) {
        throw std::runtime_error("TRestAnalysisPlot '" + fName +
                                 "': canvasSize, canvasDivisions and canvasDivisionMargins need 2 values, "
                                 "legendPosition 4");
    }
    ReadPanels();
    ReadPlots();
    UpdateYAMLFromParams<TRestAnalysisPlot>(fNode);
}

void TRestAnalysisPlot::ReadPanels() {
    fPanels.clear();
    if (!fPanelsConfig || fPanelsConfig.IsNull()) return;
    const std::string context = "TRestAnalysisPlot '" + fName + "', panel";
    for (const auto& node : fPanelsConfig) {
        CheckKeys(node, {"enabled", "textSize", "precision", "cuts", "labels"}, context);
        if (!GetParam<bool>(node, "enabled", true)) continue;
        Panel panel;
        panel.textSize = GetParam<double>(node, "textSize", panel.textSize);
        panel.precision = GetParam<int>(node, "precision", panel.precision);
        panel.cuts = GetList(node, "cuts");
        if (node["labels"]) {
            for (const auto& labelNode : node["labels"]) {
                CheckKeys(labelNode, {"text", "position"}, context + " label");
                Label label;
                label.text = GetParam<std::string>(labelNode, "text");
                if (labelNode["position"]) {
                    const auto position = labelNode["position"].as<std::vector<double>>();
                    if (position.size() != 2) {
                        throw std::runtime_error("TRestAnalysisPlot '" + fName +
                                                 "': label position needs [x, y]");
                    }
                    label.x = position[0];
                    label.y = position[1];
                }
                panel.labels.push_back(label);
            }
        }
        fPanels.push_back(std::move(panel));
    }
}

void TRestAnalysisPlot::ReadPlots() {
    fPlots.clear();
    if (!fPlotsConfig || fPlotsConfig.IsNull()) return;
    const std::set<std::string> plotKeys = {
        "enabled",     "name",       "title",       "xLabel",    "yLabel",       "logX",      "logY",
        "logZ",        "gridX",      "gridY",       "legend",    "timeDisplay",  "normalize", "scale",
        "stackOption", "marginLeft", "marginRight", "marginTop", "marginBottom", "save",      "histos"};
    const std::set<std::string> histoKeys = {"name",      "option",    "cuts",      "variables", "lineColor",
                                             "lineWidth", "lineStyle", "fillColor", "fillStyle", "stats"};
    for (const auto& node : fPlotsConfig) {
        // Without histos the plot is also its single histogram
        std::set<std::string> keys = plotKeys;
        if (!node["histos"]) keys.insert(histoKeys.begin(), histoKeys.end());
        CheckKeys(node, keys, "TRestAnalysisPlot '" + fName + "', plot");
        if (!GetParam<bool>(node, "enabled", true)) continue;
        Plot plot;
        plot.name = GetParam<std::string>(node, "name", "plot_" + std::to_string(fPlots.size()));
        plot.title = GetParam<std::string>(node, "title", plot.name);
        plot.xLabel = GetParam<std::string>(node, "xLabel");
        plot.yLabel = GetParam<std::string>(node, "yLabel");
        plot.logX = GetParam<bool>(node, "logX", plot.logX);
        plot.logY = GetParam<bool>(node, "logY", plot.logY);
        plot.logZ = GetParam<bool>(node, "logZ", plot.logZ);
        plot.gridX = GetParam<bool>(node, "gridX", plot.gridX);
        plot.gridY = GetParam<bool>(node, "gridY", plot.gridY);
        plot.legend = GetParam<bool>(node, "legend", plot.legend);
        plot.timeDisplay = GetParam<bool>(node, "timeDisplay", plot.timeDisplay);
        plot.normalize = GetParam<double>(node, "normalize", plot.normalize);
        plot.scale = GetParam<std::string>(node, "scale");
        plot.stackOption = GetParam<std::string>(node, "stackOption", plot.stackOption);
        plot.marginLeft = GetParam<double>(node, "marginLeft", plot.marginLeft);
        plot.marginRight = GetParam<double>(node, "marginRight", plot.marginRight);
        plot.marginTop = GetParam<double>(node, "marginTop", plot.marginTop);
        plot.marginBottom = GetParam<double>(node, "marginBottom", plot.marginBottom);
        plot.save = GetParam<std::string>(node, "save");

        auto readHisto = [&](const YAML::Node& histoNode) {
            if (node["histos"]) {
                CheckKeys(histoNode, histoKeys, "TRestAnalysisPlot '" + fName + "', plot " + plot.name);
            }
            Histo histo;
            // Without name, distinct names for the histograms of a list (legend, outputFileName)
            const std::string defaultName =
                node["histos"] ? plot.name + "_" + std::to_string(plot.histos.size()) : plot.name;
            histo.name = GetParam<std::string>(histoNode, "name", defaultName);
            histo.drawOption = GetParam<std::string>(histoNode, "option");
            histo.cuts = GetList(histoNode, "cuts");
            if (histoNode["variables"]) {
                for (const auto& variableNode : histoNode["variables"]) {
                    CheckKeys(variableNode, {"name", "nBins", "range"},
                              "TRestAnalysisPlot '" + fName + "', plot " + plot.name + " variable");
                    Variable variable;
                    variable.name = GetParam<std::string>(variableNode, "name");
                    variable.nBins = GetParam<int>(variableNode, "nBins", variable.nBins);
                    if (variableNode["range"]) {
                        const auto range = variableNode["range"];
                        if (!range.IsSequence() || range.size() != 2) {
                            throw std::runtime_error("TRestAnalysisPlot '" + fName +
                                                     "': range needs [min, max]");
                        }
                        variable.min = range[0].as<TRestWithUnits<REST_Units::AnyQuantity>>();
                        variable.max = range[1].as<TRestWithUnits<REST_Units::AnyQuantity>>();
                    }
                    histo.variables.push_back(variable);
                }
            }
            if (histo.variables.empty() || histo.variables.size() > 2) {
                throw std::runtime_error("TRestAnalysisPlot '" + fName + "': histogram " + histo.name +
                                         " needs one (1D) or two (2D) variables");
            }
            for (const auto& variable : histo.variables) {
                if (variable.name.empty() || variable.nBins <= 0) {
                    throw std::runtime_error("TRestAnalysisPlot '" + fName + "': histogram " + histo.name +
                                             " has a variable without name or bins");
                }
            }
            histo.lineColor = ParseColor(GetParam<std::string>(histoNode, "lineColor"), histo.lineColor);
            histo.lineWidth = GetParam<int>(histoNode, "lineWidth", histo.lineWidth);
            histo.lineStyle =
                ParseStyle(GetParam<std::string>(histoNode, "lineStyle"), kLineStyles, histo.lineStyle);
            histo.fillColor = ParseColor(GetParam<std::string>(histoNode, "fillColor"), histo.fillColor);
            histo.fillStyle =
                ParseStyle(GetParam<std::string>(histoNode, "fillStyle"), kFillStyles, histo.fillStyle);
            histo.stats = GetParam<bool>(histoNode, "stats", histo.stats);
            plot.histos.push_back(std::move(histo));
        };
        if (node["histos"]) {
            for (const auto& histoNode : node["histos"]) readHisto(histoNode);
        } else {
            readHisto(node);
        }
        fPlots.push_back(std::move(plot));
    }
}

void TRestAnalysisPlot::PlotCombinedCanvas(const std::string& fileName, const TRestManager* manager) {
    // A dataset of the files in memory (run files, or datasets merged), nothing written
    TRestDataSet dataSet;
    dataSet.SetName(fName);
    dataSet.fFilePattern = fileName;
    dataSet.Generate();
    PlotCombinedCanvas(dataSet, manager);
}

void TRestAnalysisPlot::PlotCombinedCanvas(TRestDataSet& dataSet, const TRestManager* manager) {
    // Metadata: those of the (first) input file and the configuration of the dataset if it has one; run:
    // its first run; times of all its runs
    std::map<std::string, YAML::Node> metadata;
    for (const auto& entry : dataSet.GetInputMetadata())
        metadata[entry.first.as<std::string>()] = entry.second;
    const YAML::Node config = dataSet.GetConfig();
    if (config && config.IsMap()) metadata[dataSet.GetName()] = config;
    YAML::Node run;
    if (!dataSet.GetRuns().empty()) run.reset(dataSet.GetRuns().front().run->GetYAMLNode());
    DrawFrame(dataSet, metadata, run, dataSet.GetStartTime(), dataSet.GetEndTime(), dataSet.GetTotalTime(),
              dataSet.GetTotalExposureTime(), manager);
}

/// The results of DrawFrame: booked before the loop over the data (run once, when the first one is read)
/// and the values of the expressions without panel
struct TRestAnalysisPlot::Results {
    /// Entries and statistics of the labels of a panel, with its cuts
    struct PanelResult {
        ROOT::RDF::RResultPtr<unsigned long long> entries;
        std::map<std::string, ROOT::RDF::RResultPtr<double>> statistics;
        std::string cuts;
    };
    /// The histogram of a plot (1D or 2D)
    struct HistoResult {
        ROOT::RDF::RResultPtr<TH1D> histo1D;
        ROOT::RDF::RResultPtr<TH2D> histo2D;
    };

    /// The global cuts (fCutNames) and the entries after them
    std::string globalCuts;
    ROOT::RDF::RResultPtr<unsigned long long> totalEntries;
    /// Files without start and end times (e.g. not from raw data): time of the first and last event
    bool eventTimes = false;
    ROOT::RDF::RResultPtr<double> firstEventTime, lastEventTime;
    std::vector<PanelResult> panels;
    /// Per plot, per histogram
    std::vector<std::vector<HistoResult>> histos;
    /// Values of the expressions without panel (output file names, scales)
    Evaluator global;
};

void TRestAnalysisPlot::DrawFrame(const TRestDataSet& dataSet,
                                  const std::map<std::string, YAML::Node>& metadata, const YAML::Node& run,
                                  double startTime, double endTime, double duration, double exposureTime,
                                  const TRestManager* manager) {
    Results results;
    BookResults(dataSet, manager, startTime, endTime, duration, results);

    // The loop over the data runs here
    RESTInfo << "TRestAnalysisPlot '" << fName << "': " << *results.totalEntries << " entries"
             << (results.globalCuts.empty() ? "" : " after the cuts " + results.globalCuts) << RESTendl;

    if (results.eventTimes && *results.lastEventTime > *results.firstEventTime) {
        startTime = *results.firstEventTime;
        endTime = *results.lastEventTime;
        duration = endTime - startTime;
        RESTWarning << "TRestAnalysisPlot: no start and end times in the files, runLength from timeSeconds"
                    << RESTendl;
    }

    Evaluator& global = results.global;
    global.metadata = &metadata;
    global.run.reset(run);
    global.numbers["entries"] = *results.totalEntries;
    global.numbers["allEntries"] = *results.totalEntries;
    global.numbers["runLength"] = duration / 3600.;
    global.numbers["exposureTime"] = exposureTime / 3600.;
    global.numbers["meanRate"] = duration > 0 ? *results.totalEntries / duration : 0;
    global.texts["startTime"] = TRestTools::GetTimeStampFromUnixTime(startTime);
    global.texts["endTime"] = TRestTools::GetTimeStampFromUnixTime(endTime);
    global.texts["cuts"] = results.globalCuts;

    const int nPads = fCanvasDivisions[0] * fCanvasDivisions[1];
    if (fPanels.size() + fPlots.size() > static_cast<size_t>(nPads)) {
        RESTWarning << "TRestAnalysisPlot '" << fName << "': more panels and plots than pads, the last ones "
                    << "are not drawn" << RESTendl;
    }

    BuildPanels(results, duration);
    BuildPlots(results);

    gStyle->SetPalette(fPaletteStyle);
    Preview();
    Save(results, run, manager);
}

void TRestAnalysisPlot::BookResults(const TRestDataSet& dataSet, const TRestManager* manager,
                                    double startTime, double endTime, double duration,
                                    Results& results) const {
    ROOT::RDF::RNode frame = dataSet.GetDataFrame();
    const std::vector<TRestCut*> managerCuts =
        manager ? manager->GetMetadataOfType<TRestCut>() : std::vector<TRestCut*>{};
    auto cutExpression = [&](const std::vector<std::string>& names) {
        return TRestCut::JoinExpressions(managerCuts, names,
                                         "TRestAnalysisPlot '" + fName + "' (cuts of the manager)");
    };
    // The cuts as in TRestDataSet: run parameters (columns defined in `node`), dates and units
    auto filter = [&](ROOT::RDF::RNode node, const std::vector<std::string>& names) -> ROOT::RDF::RNode {
        const std::string expression = cutExpression(names);
        if (expression.empty()) return node;
        const std::string expanded = dataSet.ExpandExpression(node, expression);
        return node.Filter(expanded);
    };

    // All the results are booked before the loop, run once when the first one is read
    results.globalCuts = cutExpression(fCutNames);
    ROOT::RDF::RNode all = filter(frame, fCutNames);
    auto withCuts = [&](const std::vector<std::string>& names) { return filter(all, names); };
    results.totalEntries = all.Count();
    results.eventTimes = duration <= 0 && frame.HasColumn("timeSeconds");
    if (results.eventTimes) {
        results.firstEventTime = frame.Min("timeSeconds");
        results.lastEventTime = frame.Max("timeSeconds");
    }

    for (const auto& panel : fPanels) {
        auto node = withCuts(panel.cuts);
        Results::PanelResult panelResults;
        panelResults.entries = node.Count();
        std::vector<std::string> cuts = fCutNames;
        cuts.insert(cuts.end(), panel.cuts.begin(), panel.cuts.end());
        panelResults.cuts = cutExpression(cuts);
        for (const auto& label : panel.labels) {
            // Only the expressions between braces are evaluated: the statistics of the rest of the text
            // are not computed
            std::string expressions;
            TRestTools::ReplaceDelimited(label.text, '{', '}', [&](const std::string& content) {
                expressions += content + "\n";
                return std::optional<std::string>();
            });
            for (auto it = std::sregex_iterator(expressions.begin(), expressions.end(), kStatistic);
                 it != std::sregex_iterator(); ++it) {
                const std::string function = (*it)[1].str();
                const std::string column = (*it)[2].str();
                const std::string key = function + "(" + column + ")";
                if (panelResults.statistics.count(key)) continue;
                // Checked before booking: a jitted filter fails at the event loop, for every plot
                if (!node.HasColumn(column) || !kScalarTypes.count(node.GetColumnType(column))) {
                    RESTWarning << "TRestAnalysisPlot: " << key << ": "
                                << (node.HasColumn(column)
                                        ? "the column is not a number (" + node.GetColumnType(column) + ")"
                                        : std::string("no such column"))
                                << ", not computed" << RESTendl;
                    continue;
                }
                try {
                    // Only the defined values (e.g. the line observables are NaN when not defined)
                    auto finite = node.Filter("std::isfinite(" + column + ")");
                    if (function == "mean") panelResults.statistics[key] = finite.Mean(column);
                    if (function == "sigma") panelResults.statistics[key] = finite.StdDev(column);
                    if (function == "min") panelResults.statistics[key] = finite.Min(column);
                    if (function == "max") panelResults.statistics[key] = finite.Max(column);
                } catch (const std::exception& error) {
                    RESTWarning << "TRestAnalysisPlot: " << key << ": " << error.what() << RESTendl;
                }
            }
        }
        results.panels.push_back(std::move(panelResults));
    }

    int nExpressions = 0;
    for (const auto& plot : fPlots) {
        auto& plotResults = results.histos.emplace_back();
        for (const auto& histo : plot.histos) {
            auto node = withCuts(histo.cuts);
            // A variable that is not a column is an expression of the columns, defined as a new one
            auto column = [&](const std::string& name) {
                if (node.HasColumn(name)) return name;
                const std::string defined = "plotExpression" + std::to_string(nExpressions++);
                node = node.Define(defined, name);
                return defined;
            };
            // A time axis without range: the run (the automatic range of ROOT goes beyond it, the rate of
            // the bins out of the run would be 0), the last event (at the end time) included
            auto x = histo.variables.front();
            if (plot.timeDisplay && x.min >= x.max && duration > 0) {
                x.min = startTime;
                x.max = std::nextafter(endTime, std::numeric_limits<double>::infinity());
            }
            Results::HistoResult result;
            if (histo.variables.size() == 1) {
                const ROOT::RDF::TH1DModel model(histo.name.c_str(), plot.title.c_str(), x.nBins, x.min,
                                                 x.max);
                result.histo1D = node.Histo1D(model, column(x.name));
            } else {
                const auto& y = histo.variables.back();
                const ROOT::RDF::TH2DModel model(histo.name.c_str(), plot.title.c_str(), x.nBins, x.min,
                                                 x.max, y.nBins, y.min, y.max);
                const std::string xColumn = column(x.name);
                result.histo2D = node.Histo2D(model, xColumn, column(y.name));
            }
            plotResults.push_back(result);
        }
    }
}

void TRestAnalysisPlot::BuildPanels(Results& results, double duration) {
    for (size_t p = 0; p < fPanels.size(); p++) {
        auto& panel = fPanels[p];
        Evaluator evaluator = results.global;
        evaluator.precision = panel.precision;
        const double entries = *results.panels[p].entries;
        evaluator.numbers["entries"] = entries;
        evaluator.numbers["meanRate"] = duration > 0 ? entries / duration : 0;
        evaluator.texts["cuts"] = results.panels[p].cuts;
        for (auto& [key, value] : results.panels[p].statistics) evaluator.statistics[key] = *value;

        panel.texts.clear();
        for (const auto& label : panel.labels) {
            auto text = std::make_unique<TLatex>(label.x, label.y, evaluator.Replace(label.text).c_str());
            text->SetTextSize(panel.textSize);
            panel.texts.push_back(std::move(text));
        }
    }
}

void TRestAnalysisPlot::BuildPlots(Results& results) {
    for (size_t p = 0; p < fPlots.size(); p++) {
        auto& plot = fPlots[p];
        plot.stack.reset();
        if (plot.histos.size() > 1) {
            plot.stack = std::make_unique<THStack>(plot.name.c_str(), plot.title.c_str());
        }
        plot.legendBox.reset();
        if (plot.legend) {
            plot.legendBox = std::make_unique<TLegend>(fLegendPosition[0], fLegendPosition[1],
                                                       fLegendPosition[2], fLegendPosition[3]);
        }
        for (size_t h = 0; h < plot.histos.size(); h++) {
            auto& histo = plot.histos[h];
            auto& result = results.histos[p][h];
            TH1* source = histo.variables.size() == 1 ? static_cast<TH1*>(result.histo1D.GetPtr())
                                                      : static_cast<TH1*>(result.histo2D.GetPtr());
            histo.histo.reset(static_cast<TH1*>(source->Clone(histo.name.c_str())));
            histo.histo->SetDirectory(nullptr);
            // With automatic range the entries are in the buffer until the axis limits are computed
            histo.histo->BufferEmpty(1);
            histo.histo->SetLineColor(histo.lineColor);
            histo.histo->SetLineWidth(histo.lineWidth);
            histo.histo->SetLineStyle(histo.lineStyle);
            histo.histo->SetFillColor(histo.fillColor);
            histo.histo->SetFillStyle(histo.fillStyle);
            histo.histo->SetStats(histo.stats);

            // Empty (e.g. exclusive cuts): nothing to scale, and without range its axis has no width (it
            // stays in the legend)
            const bool empty = histo.histo->GetEntries() == 0;
            if (empty) {
                RESTWarning << "TRestAnalysisPlot: plot " << plot.name << ", histogram " << histo.name
                            << " has no entries after the cuts" << RESTendl;
            }
            if (plot.normalize > 0) {
                const double integral = histo.histo->Integral();
                if (integral > 0) histo.histo->Scale(plot.normalize / integral);
            }
            if (!plot.scale.empty() && !empty) {
                Evaluator evaluator = results.global;
                // The bin width, its area for a 2D histogram (a density per unit of X and Y)
                double binSize = histo.histo->GetXaxis()->GetBinWidth(1);
                if (histo.histo->GetDimension() == 2) binSize *= histo.histo->GetYaxis()->GetBinWidth(1);
                evaluator.numbers["binSize"] = binSize;
                evaluator.numbers["entries"] = histo.histo->GetEntries();
                evaluator.numbers["integral"] = histo.histo->Integral("width");
                const auto scale = evaluator.Evaluate(plot.scale);
                if (scale && *scale != 0) {
                    histo.histo->Scale(1. / *scale);
                } else {
                    RESTWarning << "TRestAnalysisPlot: plot " << plot.name << ", cannot evaluate scale "
                                << plot.scale << RESTendl;
                }
            }
            // Not in the stack if empty: without range its axis is [0, 0], and the axis of the stack (union
            // of those of its histograms) would hide the others (e.g. timeSeconds from 0)
            if (plot.stack && !empty) plot.stack->Add(histo.histo.get(), histo.drawOption.c_str());
            if (plot.legendBox) plot.legendBox->AddEntry(histo.histo.get(), histo.name.c_str(), "lf");
        }
        if (plot.histos.size() > 1 && std::any_of(plot.histos.begin(), plot.histos.end(),
                                                  [](const Histo& histo) { return histo.stats; })) {
            RESTWarning << "TRestAnalysisPlot: plot " << plot.name
                        << ", stats only for plots of a single histogram" << RESTendl;
        }
    }
}

void TRestAnalysisPlot::DrawCanvas(TCanvas* canvas) {
    // Panels first, then plots, one per pad
    const int nPads = fCanvasDivisions[0] * fCanvasDivisions[1];
    canvas->Divide(fCanvasDivisions[0], fCanvasDivisions[1], fCanvasDivisionMargins[0],
                   fCanvasDivisionMargins[1]);
    int padIndex = 1;
    for (auto& panel : fPanels) {
        if (padIndex > nPads) break;
        canvas->cd(padIndex++);
        for (auto& text : panel.texts) text->Draw();
    }
    for (auto& plot : fPlots) {
        if (padIndex > nPads) break;
        DrawPlot(canvas->cd(padIndex++), plot);
    }
    canvas->cd();
    canvas->Modified();
    canvas->Update();
}

void TRestAnalysisPlot::Preview() {
    const bool batch = gROOT->IsBatch();
    if (fCanvas && gROOT->GetListOfCanvases()->FindObject(fCanvas)) delete fCanvas;
    fCanvas = nullptr;
    if (!fPreviewPlot || batch) return;
    if (!gApplication) new TApplication("TRestAnalysisPlot", nullptr, nullptr);
    // The window is scaled (same aspect ratio) to fit in the screen, so all the pads are visible
    double factor = 1;
    if (gVirtualX) {
        int screenX = 0, screenY = 0;
        unsigned int screenWidth = 0, screenHeight = 0;
        gVirtualX->GetGeometry(-1, screenX, screenY, screenWidth, screenHeight);
        if (screenWidth > 0 && screenHeight > 0) {
            factor = std::min({1., 0.9 * screenWidth / fCanvasSize[0], 0.9 * screenHeight / fCanvasSize[1]});
        }
    }
    fCanvas = new TCanvas(fName.c_str(), fName.c_str(), static_cast<int>(factor * fCanvasSize[0]),
                          static_cast<int>(factor * fCanvasSize[1]));
    DrawCanvas(fCanvas);
    WaitForEnter();
}

void TRestAnalysisPlot::Save(const Results& results, const YAML::Node& run, const TRestManager* manager) {
    const Evaluator& global = results.global;
    // Files are drawn without window, at canvasSize; the batch mode is restored also on exceptions
    struct BatchGuard {
        bool previous;
        explicit BatchGuard(bool batchMode) : previous(gROOT->IsBatch()) { gROOT->SetBatch(batchMode); }
        ~BatchGuard() { gROOT->SetBatch(previous); }
        BatchGuard(const BatchGuard&) = delete;
        BatchGuard& operator=(const BatchGuard&) = delete;
    } batchGuard(true);
    for (auto& plot : fPlots) {
        if (plot.save.empty()) continue;
        TCanvas canvas(("save_" + plot.name).c_str(), plot.title.c_str(), fCanvasSize[0], fCanvasSize[1]);
        DrawPlot(&canvas, plot);
        canvas.Print(global.Replace(plot.save).c_str());
    }
    std::string outputFileName = fOutputFileName;
    if (!outputFileName.empty()) {
        if (fRunInfo) {
            outputFileName = fRunInfo->ResolveFilePattern(outputFileName);
        } else if (run && run.IsMap()) {
            outputFileName = TRestRunInfo::FromConfig("run", run)->ResolveFilePattern(outputFileName);
        }
        outputFileName = global.Replace(outputFileName);
        if (fRunInfo) outputFileName = fRunInfo->PrefixMainDataPath(outputFileName);
    }
    if (!fSave.empty() || !outputFileName.empty()) {
        TCanvas canvas(("save_" + fName).c_str(), fName.c_str(), fCanvasSize[0], fCanvasSize[1]);
        canvas.SetName(fName.c_str());  // name in a root file; no clash with the preview canvas when built
        DrawCanvas(&canvas);
        if (!fSave.empty()) {
            const std::string saveFileName = global.Replace(fSave);
            canvas.Print(saveFileName.c_str());
            RESTInfo << "TRestAnalysisPlot '" << fName << "': saved " << saveFileName << RESTendl;
        }
        if (!outputFileName.empty()) WriteOutput(canvas, outputFileName, manager);
    }
}

void TRestAnalysisPlot::WriteOutput(TCanvas& canvas, const std::string& outputFileName,
                                    const TRestManager* manager) {
    // A data file (e.g. the output of the pipeline or the input file) or a file already written by a plot of
    // the same manager is updated; otherwise a new file with the metadata of the manager
    std::set<std::string> withoutManager;
    std::set<std::string>& createdFiles = manager ? manager->GetPlotOutputFiles() : withoutManager;
    bool update = createdFiles.count(outputFileName) > 0;
    if (!update && !gSystem->AccessPathName(outputFileName.c_str())) {
        std::unique_ptr<TFile> existing(TFile::Open(outputFileName.c_str()));
        update = existing && !existing->IsZombie() && existing->Get<TTree>("AnalysisTree");
    }
    std::unique_ptr<TFile> file(TFile::Open(outputFileName.c_str(), update ? "UPDATE" : "RECREATE"));
    if (!file || file->IsZombie()) {
        throw std::runtime_error("TRestAnalysisPlot '" + fName + "': cannot open " + outputFileName);
    }
    if (!update) {
        createdFiles.insert(outputFileName);
        if (manager) {
            for (auto* meta : manager->GetMetadataOfType<TRestMetadata>()) {
                meta->WriteMetadata(file.get());
            }
        }
    }
    file->cd();
    canvas.Write("", TObject::kOverwrite);
    // Each histogram with its name, or plotName_name if several have the same name
    // (plotName_name_index if they are in the same plot), so they do not overwrite each other
    std::map<std::string, int> nameCount;
    for (const auto& plot : fPlots) {
        for (const auto& histo : plot.histos) nameCount[histo.name]++;
    }
    std::set<std::string> written;
    for (auto& plot : fPlots) {
        for (size_t h = 0; h < plot.histos.size(); h++) {
            auto& histo = plot.histos[h];
            std::string name = histo.name;
            if (nameCount[name] > 1) name = plot.name + "_" + histo.name;
            if (written.count(name)) name += "_" + std::to_string(h);
            written.insert(name);
            histo.histo->Write(name.c_str(), TObject::kOverwrite);
        }
    }
    RESTInfo << "TRestAnalysisPlot '" << fName << "': written in " << outputFileName << RESTendl;
}
