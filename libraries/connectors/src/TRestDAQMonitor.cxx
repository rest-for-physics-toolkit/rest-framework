#include "TRestDAQMonitor.h"

#include <TAxis.h>
#include <TGeoBBox.h>
#include <TGeoMatrix.h>
#include <TGraph.h>
#include <TH1.h>
#include <TH2.h>
#include <TH2Poly.h>
#include <THStack.h>
#include <TObjArray.h>
#include <TObjString.h>
#include <TPRegexp.h>
#include <TSystem.h>
#include <TVirtualPad.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>

#include "TRestDetectorReadout.h"
#include "TRestLogManager.h"
#include "TRestPulseShapeAnalysis.h"
#include "TRestYAMLUtils.h"

using namespace TRestPulseShapeAnalysis;

namespace {
/// Rows of each view: spectrum, hit map, signals of the event
constexpr int kRows = 3;
/// Names of the axes, and the axes of the projections XY, XZ, YZ
constexpr const char* kAxisNames[3] = {"X", "Y", "Z"};
constexpr int kProjectionAxes[3][2] = {{0, 1}, {0, 2}, {1, 2}};
}  // namespace

TRestDAQMonitor::TRestDAQMonitor() : fPulseParameters(std::make_unique<TRestRawSignalAnalysisProcess>()) {
    fRateGraph = new TGraph();
    fRateGraph->SetTitle("Rate;Time [s];Rate [Hz]");
    fRateGraph->SetMarkerStyle(20);
    fRateGraph->SetMarkerSize(0.6);
    fRateGraph->SetLineColor(kAzure + 1);
    fRateGraph->GetXaxis()->SetTimeDisplay(1);
    BuildViews();
}

TRestDAQMonitor::~TRestDAQMonitor() {
    DeleteViews();
    delete fRateGraph;
}

std::pair<std::string, YAML::Node> TRestDAQMonitor::FindSection(const YAML::Node& node,
                                                                const std::string& className) {
    if (!node.IsMap()) return {};
    for (const auto& element : node) {
        const YAML::Node value = element.second;
        if (!value.IsMap()) continue;
        if (value["class"] && value["class"].IsScalar() && value["class"].Scalar() == className)
            return {element.first.as<std::string>(), value};
        // Not found: an empty (null) node, which is true as a bool in yaml-cpp, so checked as a map
        auto found = FindSection(value, className);
        if (found.second.IsMap()) return found;
    }
    return {};
}

void TRestDAQMonitor::LoadConfig(const std::string& fileName) {
    if (gSystem->AccessPathName(fileName.c_str()))
        throw std::runtime_error("configuration file " + fileName + " not found");

    // Everything read first, the monitor changed only if the whole configuration is valid
    const YAML::Node config = TRestYAMLUtils::OpenConfigFile(fileName);

    // Binning of the spectra: parameters spectrumBins/Min/Max, and with _<readout> for a readout
    const auto parameters = TRestYAMLUtils::GetParameters();
    auto readBinning = [&](const std::string& suffix, const SpectrumBinning& defaults) {
        SpectrumBinning binning = defaults;
        auto read = [&](const std::string& name, double& value) {
            const auto it = parameters.find(name + suffix);
            if (it == parameters.end()) return;
            TRestYAMLUtils::MarkParameterUsed(it->first);
            value = std::stod(it->second);
        };
        double bins = binning.bins;
        read("spectrumBins", bins);
        read("spectrumMin", binning.min);
        read("spectrumMax", binning.max);
        binning.bins = static_cast<int>(bins);
        if (binning.bins <= 0 || !std::isfinite(binning.min) || !std::isfinite(binning.max) ||
            binning.max <= binning.min)
            throw std::runtime_error("spectrum" + suffix + ": finite bounds, bins > 0 and max > min needed");
        return binning;
    };
    const SpectrumBinning defaultSpectrum = readBinning("", SpectrumBinning());

    // Pulse parameters, the defaults of the process if not given
    std::unique_ptr<TRestRawSignalAnalysisProcess> pulseParameters;
    const auto analysis = FindSection(config, "TRestRawSignalAnalysisProcess");
    if (analysis.second.IsMap())
        pulseParameters = std::make_unique<TRestRawSignalAnalysisProcess>(analysis.first, analysis.second);
    else
        pulseParameters = std::make_unique<TRestRawSignalAnalysisProcess>();

    std::unique_ptr<TRestDetectorReadoutManager> readoutManager;
    std::map<std::string, SpectrumBinning> spectrumOfReadout;
    const auto readouts = FindSection(config, "TRestDetectorReadoutManager");
    if (readouts.second.IsMap()) {
        readoutManager = std::make_unique<TRestDetectorReadoutManager>(readouts.first, readouts.second);
        readoutManager->LoadReadout();
        for (const auto& info : readoutManager->fReadoutInfo) {
            if (!readoutManager->GetReadout(info.fInstanceName))
                throw std::runtime_error("readout '" + info.fInstanceName + "' could not be loaded");
            spectrumOfReadout[info.fInstanceName] = readBinning("_" + info.fInstanceName, defaultSpectrum);
        }
    }

    // Pulses drawn: all (default) or only the signals
    bool drawAllPulses = true;
    const auto drawAll = parameters.find("drawAllPulses");
    if (drawAll != parameters.end()) {
        TRestYAMLUtils::MarkParameterUsed(drawAll->first);
        drawAllPulses = drawAll->second != "false";
    }

    // A parameter not used, e.g. the name of a readout misspelt: warned, the configuration is used
    try {
        TRestYAMLUtils::CheckParametersUsed();
    } catch (const std::exception& e) {
        RESTWarning << "TRestDAQMonitor: " << e.what() << RESTendl;
    }

    // The views point to the readouts: deleted before the readouts are replaced
    DeleteViews();
    fPulseParameters = std::move(pulseParameters);
    fReadoutManager = std::move(readoutManager);
    fDefaultSpectrum = defaultSpectrum;
    fSpectrumOfReadout = spectrumOfReadout;
    fDrawAllPulses = drawAllPulses;
    BuildViews();
}

void TRestDAQMonitor::DeleteViews() {
    ClearEvent();
    for (auto& view : fViews) {
        delete view.spectrum;
        delete view.hitmap;
        for (auto projection : view.projections) delete projection;
    }
    fViews.clear();
    fViewOfSignal.clear();
    fStripPosition.clear();
    fChannelBins.clear();
}

void TRestDAQMonitor::BuildViews() {
    DeleteViews();

    auto addView = [&](const std::string& name, TRestDetectorReadout* readout) {
        ReadoutView view;
        view.name = name;
        view.readout = readout;
        const int n = fViews.size();
        const auto binning = fSpectrumOfReadout.find(name);
        const SpectrumBinning& spectrum =
            binning == fSpectrumOfReadout.end() ? fDefaultSpectrum : binning->second;
        view.spectrum = new TH1F(Form("hSpec%d", n), Form("%s;Amplitude (sum);Counts", name.c_str()),
                                 spectrum.bins, spectrum.min, spectrum.max);
        view.spectrum->SetDirectory(nullptr);
        fViews.push_back(view);
    };

    if (fReadoutManager) {
        for (const auto& info : fReadoutManager->fReadoutInfo) {
            auto readout = fReadoutManager->GetReadout(info.fInstanceName);
            if (readout) addView(info.fInstanceName, readout);
        }
    }
    // No readout: all the signals together
    if (fViews.empty()) addView("All signals", nullptr);

    // Hit map of each readout, from the channels of its decoding: strips on two axes (a single coordinate
    // of GetPositionFromChannel), otherwise the projections of the volumes of the channels
    for (size_t n = 0; n < fViews.size(); n++) {
        auto& view = fViews[n];
        if (!view.readout) continue;
        std::map<int, int> physicalToDAQ;
        std::map<int, std::pair<int, double>> strips;
        std::set<double> stripPositions[3];
        std::istringstream decoding(view.readout->GetDecodingAsString());
        std::string line;
        while (std::getline(decoding, line)) {
            if (line.empty() || line[0] == '#') continue;
            std::istringstream fields(line);
            int daqID, physicalID;
            if (!(fields >> daqID >> physicalID)) continue;
            fViewOfSignal[daqID] = n;
            physicalToDAQ[physicalID] = daqID;
            const auto position = view.readout->GetPositionFromChannel(daqID);
            const double coordinates[3] = {position.X(), position.Y(), position.Z()};
            int axis = -1, nFinite = 0;
            for (int a = 0; a < 3; a++)
                if (std::isfinite(coordinates[a])) {
                    axis = a;
                    nFinite++;
                }
            if (nFinite != 1) continue;  // Not a strip
            strips[daqID] = {axis, coordinates[axis]};
            stripPositions[axis].insert(coordinates[axis]);
        }

        // The (first) two axes with strips
        int nAxes = 0;
        for (int a = 0; a < 3 && nAxes < 2; a++)
            if (!stripPositions[a].empty()) view.stripAxes[nAxes++] = a;
        if (nAxes < 2) {
            view.stripAxes[0] = view.stripAxes[1] = -1;
            BuildProjections(view, n, physicalToDAQ);
            continue;
        }

        // Bins centred on the strips
        auto range = [](const std::set<double>& values) {
            const double pitch =
                values.size() > 1 ? (*values.rbegin() - *values.begin()) / (values.size() - 1) : 1;
            return std::make_pair(*values.begin() - pitch / 2, *values.rbegin() + pitch / 2);
        };
        const auto& positionsA = stripPositions[view.stripAxes[0]];
        const auto& positionsB = stripPositions[view.stripAxes[1]];
        const auto [minA, maxA] = range(positionsA);
        const auto [minB, maxB] = range(positionsB);
        view.hitmap = new TH2F(Form("hHit%zu", n),
                               Form("%s hit map;%s [mm];%s [mm]", view.name.c_str(),
                                    kAxisNames[view.stripAxes[0]], kAxisNames[view.stripAxes[1]]),
                               positionsA.size(), minA, maxA, positionsB.size(), minB, maxB);
        view.hitmap->SetDirectory(nullptr);
        for (const auto& [daqID, strip] : strips)
            if (strip.first == view.stripAxes[0] || strip.first == view.stripAxes[1])
                fStripPosition[daqID] = strip;
    }
}

void TRestDAQMonitor::BuildProjections(ReadoutView& view, int index,
                                       const std::map<int, int>& physicalToDAQ) {
    std::vector<TRestDetectorReadout::ViewItem> items;
    view.readout->GetViewItems(items);

    // Bounding box (global frame) of each volume of a channel of the decoding
    struct Box {
        int daqID;
        double minimum[3], maximum[3];
    };
    std::vector<Box> boxes;
    double minimum[3] = {INFINITY, INFINITY, INFINITY}, maximum[3] = {-INFINITY, -INFINITY, -INFINITY};
    for (const auto& item : items) {
        const auto channel = physicalToDAQ.find(item.physicalID);
        if (channel == physicalToDAQ.end()) continue;
        auto* bbox = dynamic_cast<TGeoBBox*>(item.shape);
        if (!bbox || !item.matrix) continue;
        Box box{channel->second, {INFINITY, INFINITY, INFINITY}, {-INFINITY, -INFINITY, -INFINITY}};
        const double* origin = bbox->GetOrigin();
        for (int sx = -1; sx <= 1; sx += 2)
            for (int sy = -1; sy <= 1; sy += 2)
                for (int sz = -1; sz <= 1; sz += 2) {
                    const double local[3] = {origin[0] + sx * bbox->GetDX(), origin[1] + sy * bbox->GetDY(),
                                             origin[2] + sz * bbox->GetDZ()};
                    double global[3];
                    item.matrix->LocalToMaster(local, global);
                    for (int a = 0; a < 3; a++) {
                        box.minimum[a] = std::min(box.minimum[a], global[a]);
                        box.maximum[a] = std::max(box.maximum[a], global[a]);
                    }
                }
        for (int a = 0; a < 3; a++) {
            minimum[a] = std::min(minimum[a], box.minimum[a]);
            maximum[a] = std::max(maximum[a], box.maximum[a]);
        }
        boxes.push_back(box);
    }
    if (boxes.empty()) return;

    // The same bins (one per volume) in the three projections
    for (int p = 0; p < 3; p++) {
        const int a = kProjectionAxes[p][0], b = kProjectionAxes[p][1];
        const double marginA = 0.05 * (maximum[a] - minimum[a]), marginB = 0.05 * (maximum[b] - minimum[b]);
        auto projection = new TH2Poly(Form("hProj%d_%d", index, p),
                                      Form("%s %s%s;%s [mm];%s [mm]", view.name.c_str(), kAxisNames[a],
                                           kAxisNames[b], kAxisNames[a], kAxisNames[b]),
                                      minimum[a] - marginA, maximum[a] + marginA, minimum[b] - marginB,
                                      maximum[b] + marginB);
        projection->SetDirectory(nullptr);
        projection->SetStats(false);
        for (const auto& box : boxes) {
            const int bin =
                projection->AddBin(box.minimum[a], box.minimum[b], box.maximum[a], box.maximum[b]);
            if (p == 0) fChannelBins[box.daqID].push_back(bin);
        }
        view.projections[p] = projection;
    }
}

int TRestDAQMonitor::GetViewOfSignal(int signalID) const {
    // Without readouts, a single view with all the signals
    if (fViews.size() == 1 && !fViews[0].readout) return 0;
    const auto it = fViewOfSignal.find(signalID);
    return it == fViewOfSignal.end() ? -1 : it->second;
}

double TRestDAQMonitor::GetAmplitude(const std::vector<short>& pulse) const {
    const auto& p = GetPulseParameters();
    double baseline = 0, baselineSigma = 0;
    const auto data = CalculateBaselineAndSigma(pulse, p.fBaselineRange.first, p.fBaselineRange.second,
                                                baseline, baselineSigma, p.fBaselineOption);
    auto range = p.fIntegralRange;
    const auto points = GetPointsOverThreshold(data, range, p.GetThresholds(), p.fPointsOverThreshold,
                                               p.fNPointsFlat, baselineSigma);
    // A signal: at least 2 points over threshold (NGoodSignals of TRestRawSignalAnalysisProcess)
    if (points.size() < 2) return 0;
    auto graph = GetGraphPair(points);
    const auto maxPeak = GetMax(graph, fPulseParameters->fMaxOption);
    if (maxPeak.first < 0 || maxPeak.first >= pulse.size()) return 0;
    return maxPeak.second;
}

void TRestDAQMonitor::AddEvent(int eventID, const std::vector<int>& signalIDs,
                               const std::vector<short>& samples, const std::vector<int>& offsets,
                               bool draw) {
    if (draw) ClearEvent();

    // Per view: total amplitude, and the amplitude and weighted position of the strips of each axis
    struct ViewSums {
        double total = 0, amplitude[3] = {0, 0, 0}, position[3] = {0, 0, 0};
    };
    std::vector<ViewSums> sums(fViews.size());
    std::vector<short> pulse;

    for (size_t s = 0; s < signalIDs.size() && s < offsets.size(); s++) {
        const int sID = signalIDs[s];
        const int view = GetViewOfSignal(sID);
        if (view < 0) continue;

        // Samples of the signal s: from its offset to the next one
        const int first = offsets[s];
        const int last = s + 1 < offsets.size() ? offsets[s + 1] : (int)samples.size();
        if (first < 0 || last > (int)samples.size() || first >= last) continue;
        pulse.assign(samples.begin() + first, samples.begin() + last);
        const double amplitude = GetAmplitude(pulse);

        // All the pulses, or only the signals (drawAllPulses false: data without zero suppression, a few
        // signals among hundreds of channels of noise, each drawn line slows the display)
        if (draw && (fDrawAllPulses || amplitude > 0)) {
            auto& stack = fViews[view].pulses;
            if (!stack)
                stack =
                    new THStack(Form("hs%d", view), Form("%s, event %d", fViews[view].name.c_str(), eventID));
            const int nPoints = pulse.size();
            TH1S* h = new TH1S(Form("h_s%d", sID), "", nPoints, 0, nPoints);
            h->SetDirectory(nullptr);
            for (int p = 0; p < nPoints; p++) h->SetBinContent(p + 1, pulse[p]);
            h->SetLineColor((sID % 72) + 1);
            fHistos.push_back(h);
            stack->Add(h);
        }

        if (amplitude <= 0) continue;
        auto& sum = sums[view];
        sum.total += amplitude;
        const auto strip = fStripPosition.find(sID);
        if (strip != fStripPosition.end()) {
            sum.position[strip->second.first] += amplitude * strip->second.second;
            sum.amplitude[strip->second.first] += amplitude;
        }
        // Projections: one more event with a signal in the volumes of the channel
        const auto bins = fChannelBins.find(sID);
        if (bins != fChannelBins.end()) {
            for (auto projection : fViews[view].projections)
                for (int bin : bins->second)
                    projection->SetBinContent(bin, projection->GetBinContent(bin) + 1);
        }
    }

    for (size_t n = 0; n < fViews.size(); n++) {
        const auto& sum = sums[n];
        const auto& view = fViews[n];
        if (sum.total > 0) view.spectrum->Fill(sum.total);
        if (!view.hitmap) continue;
        const int a = view.stripAxes[0], b = view.stripAxes[1];
        if (sum.amplitude[a] > 0 && sum.amplitude[b] > 0)
            view.hitmap->Fill(sum.position[a] / sum.amplitude[a], sum.position[b] / sum.amplitude[b]);
    }
}

void TRestDAQMonitor::AddRatePoint(Long64_t entry, double timestamp, int step) {
    if (entry == 0) {
        fTimeRateStart = timestamp;
        fRateGraph->SetPoint(fRatePoints, timestamp, 0.);
    } else if (step > 0 && entry % step == 0) {
        const double dt = timestamp - fTimeRateStart;
        if (dt > 0) fRateGraph->SetPoint(fRatePoints++, (timestamp + fTimeRateStart) / 2., step / dt);
        fTimeRateStart = timestamp;
    }
}

void TRestDAQMonitor::Reset() {
    for (auto& view : fViews) {
        view.spectrum->Reset();
        if (view.hitmap) view.hitmap->Reset();
        for (auto projection : view.projections)
            if (projection) projection->ClearBinContents();
    }

    fRateGraph->Set(0);
    fRateGraph->SetPoint(0, 0, 0);
    fRatePoints = 0;
    fTimeRateStart = -1;
}

void TRestDAQMonitor::ClearEvent() {
    for (auto& view : fViews) {
        delete view.pulses;
        view.pulses = nullptr;
    }
    for (auto h : fHistos) delete h;
    fHistos.clear();
}

void TRestDAQMonitor::DivideCanvas(TVirtualPad* pad) const {
    // A column per view, plus the rate
    pad->Divide(fViews.size() + 1, kRows);
    // The hit map of the views with projections: a pad for each one
    for (size_t n = 0; n < fViews.size(); n++) {
        if (!fViews[n].projections[0]) continue;
        pad->cd((fViews.size() + 1) + n + 1);
        gPad->Divide(3, 1);
    }
}

void TRestDAQMonitor::Draw(TVirtualPad* pad) const {
    const int nCols = fViews.size() + 1;
    auto padIndex = [&](int row, int col) { return row * nCols + col + 1; };

    for (size_t n = 0; n < fViews.size(); n++) {
        const auto& view = fViews[n];
        pad->cd(padIndex(0, n));
        view.spectrum->Draw("HIST");
        pad->cd(padIndex(1, n));
        if (view.hitmap) view.hitmap->Draw("COLZ");
        if (view.projections[0]) {
            TVirtualPad* hitPad = gPad;
            for (int p = 0; p < 3; p++) {
                hitPad->cd(p + 1);
                view.projections[p]->Draw("COLZ");
            }
        }
        pad->cd(padIndex(2, n));
        // No pulse drawn: no signal in the readout in this event
        if (view.pulses)
            view.pulses->Draw("nostack,l");
        else
            gPad->Clear();
    }

    pad->cd(padIndex(0, nCols - 1));
    if (fRateGraph->GetN() > 0) fRateGraph->Draw("ALP");
}

bool TRestDAQMonitor::ParseRunSubrun(const std::string& fileName, int& run, int& subrun) {
    // Matches "Run" + digits + anything + "_" + digits + ".root"
    TPRegexp pattern("Run(\\d+).+_(\\d+)\\.root$");
    TObjArray* matches = pattern.MatchS(gSystem->BaseName(fileName.c_str()));
    const bool found = matches && matches->GetEntries() > 2;
    if (found) {
        run = ((TObjString*)matches->At(1))->GetString().Atoi();
        subrun = ((TObjString*)matches->At(2))->GetString().Atoi();
    }
    delete matches;
    return found;
}

TRestDAQMonitor::NextFile TRestDAQMonitor::FindNextFile(const std::vector<std::string>& fileNames, int run,
                                                        int subrun, int offset) {
    TPRegexp nextSubrun(Form("^Run%05d_.*_%03d\\.root$", run, subrun + 1));
    // The first subrun of a run: the lowest one (restDAQ numbers them from 1, files of older versions from 0)
    TPRegexp runFiles(Form("^Run%05d_.*_(\\d+)\\.root$", run + offset));

    NextFile next;
    int firstSubrun = -1;
    for (const auto& fileName : fileNames) {
        TString name = fileName;
        // TPRegexp::Match returns the number of matches. With offset 0 the current run is reloaded from its
        // first subrun, the next subrun is not looked for; a subrun takes priority over a run
        if (offset != 0 && nextSubrun.Match(name) > 0) return {fileName, true};
        TObjArray* matches = runFiles.MatchS(name);
        if (matches && matches->GetEntries() > 1) {
            const int fileSubrun = ((TObjString*)matches->At(1))->GetString().Atoi();
            if (firstSubrun < 0 || fileSubrun < firstSubrun) {
                firstSubrun = fileSubrun;
                next.name = fileName;
            }
        }
        delete matches;
    }
    return next;
}
