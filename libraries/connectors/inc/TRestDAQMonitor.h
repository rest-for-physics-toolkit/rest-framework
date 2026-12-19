#ifndef TRESTDAQMONITOR_H
#define TRESTDAQMONITOR_H

#include <RtypesCore.h>
#include <yaml-cpp/yaml.h>

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "TRestDetectorReadoutManager.h"
#include "TRestRawSignalAnalysisProcess.h"

class TGraph;
class TH1F;
class TH1S;
class TH2F;
class TH2Poly;
class THStack;
class TVirtualPad;

/// \class TRestDAQMonitor
/// \brief Histograms of the online event display TRestDAQViewer, without GUI: for each readout, the
/// amplitude spectrum, the hit map and the signals of the last event, plus the rate; and the next file of a
/// run being written.
///
/// The configuration is a YAML of restv2, e.g. the one of the analysis with restManager; it takes from it
/// (at any depth):
///
/// * **TRestDetectorReadoutManager**: the readouts (inputFileName, instanceName, decodingName). Each readout
///   is a view with the signals of its decoding. Its hit map, chosen automatically:
///   - strips on two axes (TRestDetectorReadout::GetPositionFromChannel gives a single coordinate, e.g. x or
///     y of a Micromegas, not necessarily X and Y): the amplitude-weighted mean of the strips of each axis.
///   - otherwise, the volumes of the channels in the geometry of the readout (e.g. the scintillators of a
///     veto readout, TRestGDMLReadout): their projections on the XY, XZ and YZ planes, each volume a bin
///     with the number of events with a signal in its channel (volumes overlapping in a projection are
///     drawn one over the other).
///
///   Without readouts, all the signals in a single view without hit map.
/// * **TRestRawSignalAnalysisProcess**: baselineRange, baselineOption, integralRange, pointsThreshold,
///   signalThreshold, pointsOverThreshold, nPointsFlat and maxOption. The amplitude of a signal is its
///   AmpSgnMaxMethod (a signal with at least 2 points over threshold); the spectrum of a readout is the sum
///   of the amplitudes of its signals in the event. Without it, the default values of the process.
/// * **parameters** (the section `parameters` of restv2, also with --set): the binning of the spectra,
///   `spectrumBins`, `spectrumMin` and `spectrumMax` (default 2048, 0 and 100000), and for a readout
///   `spectrumBins_<instanceName>`, `spectrumMin_<instanceName>` and `spectrumMax_<instanceName>` (the
///   others by default); `drawAllPulses` (default true): all the signals of the event are drawn, or with
///   false only those with an amplitude (over threshold; with data without zero suppression, hundreds of
///   lines of noise per event slow the display). A parameter not used (e.g. a readout misspelt) is warned.
///
/// The readout files are relative to the current directory.
///
/// \author JuanAn García <juanangp@unizar.es>
class TRestDAQMonitor {
   public:
    /// One readout: its histograms and the signals of the last event drawn
    struct ReadoutView {
        std::string name;
        /// nullptr: all the signals (no readout loaded)
        TRestDetectorReadout* readout = nullptr;
        TH1F* spectrum = nullptr;
        /// Readouts with strips on two axes: the hit map, and its axes (0 X, 1 Y, 2 Z)
        TH2F* hitmap = nullptr;
        int stripAxes[2] = {-1, -1};
        /// Other readouts with geometry: projections XY, XZ and YZ of the volumes of the channels
        TH2Poly* projections[3] = {nullptr, nullptr, nullptr};
        /// Signals of the last event drawn, nullptr if none in the readout
        THStack* pulses = nullptr;
    };

    /// Binning of an amplitude spectrum
    struct SpectrumBinning {
        int bins = 2048;
        double min = 0;
        double max = 100000;
    };

    /// \brief Next file of a run (FindNextFile): its name, empty if none, and whether it is a subrun of the
    /// same run.
    struct NextFile {
        std::string name;
        bool subrun = false;
    };

    /// \brief A single view with all the signals, default pulse parameters, empty rate.
    TRestDAQMonitor();
    /// \brief Deletes the histograms and the signals.
    ~TRestDAQMonitor();
    TRestDAQMonitor(const TRestDAQMonitor&) = delete;
    TRestDAQMonitor& operator=(const TRestDAQMonitor&) = delete;

    /// \brief Reads the readouts, the pulse parameters and the parameters of a configuration file and builds
    /// the views again (empty histograms).
    /// \param fileName YAML configuration.
    /// \throws std::runtime_error if the file is missing or not valid; then nothing is changed.
    void LoadConfig(const std::string& fileName);

    /// \brief Index of the view of a signal ID, -1 if it is in no readout (0 for every signal without
    /// readouts).
    int GetViewOfSignal(int signalID) const;
    /// \brief Amplitude of a signal (AmpSgnMaxMethod of TRestRawSignalAnalysisProcess), 0 if it is not a
    /// signal (less than 2 points over threshold).
    double GetAmplitude(const std::vector<short>& pulse) const;

    /// \brief Adds an event: its total amplitude to the spectrum of each view, the weighted mean of the
    /// strips to the hit maps, one count to the volumes of the channels with a signal in the projections.
    /// \param eventID Event ID, in the title of the signals.
    /// \param signalIDs Signal IDs (branch fSigIDs).
    /// \param samples Samples of all the signals (branch fSigSamples).
    /// \param offsets First sample of each signal (branch fSigOffsets); signals out of the samples skipped.
    /// \param draw If true, the signals of the event replace those drawn (all, or only those with an
    /// amplitude with drawAllPulses false).
    void AddEvent(int eventID, const std::vector<int>& signalIDs, const std::vector<short>& samples,
                  const std::vector<int>& offsets, bool draw);
    /// \brief Rate: the first entry starts it (a point at 0), then every `step` entries a point at the mean
    /// time with step / (time since the previous point).
    /// \param entry Entry of the file.
    /// \param timestamp Time of the event (s).
    /// \param step Entries per point.
    void AddRatePoint(Long64_t entry, double timestamp, int step);
    /// \brief Resets the spectra, the hit maps, the projections and the rate.
    void Reset();
    /// \brief Deletes the signals of the event drawn.
    void ClearEvent();

    /// \brief Divides a pad: one column per view (spectrum, hit map, signals) plus one for the rate, the hit
    /// map pad of the views with projections divided in three.
    void DivideCanvas(TVirtualPad* pad) const;
    /// \brief Draws the histograms of the views and the rate in a pad divided by DivideCanvas.
    void Draw(TVirtualPad* pad) const;

    /// \brief The views, one per readout.
    const std::vector<ReadoutView>& GetViews() const { return fViews; }
    /// \brief Rate graph (owned).
    const TGraph* GetRateGraph() const { return fRateGraph; }
    /// \brief Pulse parameters (of a TRestRawSignalAnalysisProcess) used for the amplitudes.
    const TRestPulseShapeAnalysis::PulseParameters& GetPulseParameters() const {
        return fPulseParameters->fPulse;
    }
    /// \brief Whether all the signals of an event are drawn (parameter drawAllPulses).
    bool DrawsAllPulses() const { return fDrawAllPulses; }

    /// \brief Run and subrun numbers of a file name `Run<run>..._<subrun>.root`.
    /// \return false (run and subrun not modified) if it does not match.
    static bool ParseRunSubrun(const std::string& fileName, int& run, int& subrun);
    /// \brief Next file of a run among the names of a directory: the next subrun of the run
    /// (`Run<run>_..._<subrun + 1>.root`) or, if there is none, the first subrun of the run `run + offset`
    /// (`Run<run + offset>_..._<subrun>.root` with the lowest subrun: 001 for restDAQ, 000 for files of older
    /// versions). With offset 0 the next subrun is not looked for (the current run from its first subrun).
    static NextFile FindNextFile(const std::vector<std::string>& fileNames, int run, int subrun, int offset);

   private:
    /// Readouts of the configuration (owned), and the pulse parameters
    std::unique_ptr<TRestDetectorReadoutManager> fReadoutManager;
    std::unique_ptr<TRestRawSignalAnalysisProcess> fPulseParameters;

    /// Spectrum of the readouts without their own binning, and the binning of each readout (instanceName)
    SpectrumBinning fDefaultSpectrum;
    std::map<std::string, SpectrumBinning> fSpectrumOfReadout;
    /// Signals drawn: all (true, the default), or only those over the threshold of the pulse parameters
    bool fDrawAllPulses = true;

    std::vector<ReadoutView> fViews;
    /// View of each signal ID, from the decodings
    std::map<int, int> fViewOfSignal;
    /// Strips of the readouts with hit map: (axis, position) of each signal ID
    std::map<int, std::pair<int, double>> fStripPosition;
    /// Bins of the projections of each signal ID (the same in the three), its volumes
    std::map<int, std::vector<int>> fChannelBins;
    /// Histograms of the signals drawn (owned)
    std::vector<TH1S*> fHistos;

    TGraph* fRateGraph = nullptr;
    double fTimeRateStart = -1;
    int fRatePoints = 0;

    /// \brief First section with `class: className` of the node, at any depth: (key, section)
    static std::pair<std::string, YAML::Node> FindSection(const YAML::Node& node,
                                                          const std::string& className);
    /// \brief Builds the views of the readouts, empty histograms
    void BuildViews();
    /// \brief Projections of the volumes of the channels of a readout (fChannelBins), for its hit map
    void BuildProjections(ReadoutView& view, int index, const std::map<int, int>& physicalToDAQ);
    /// \brief Deletes the histograms of the views
    void DeleteViews();
};

#endif
