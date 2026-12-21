#ifndef TRESTDAQVIEWER_H
#define TRESTDAQVIEWER_H

#include <TGFrame.h>
#include <TString.h>
#include <TTreeReader.h>
#include <TTreeReaderValue.h>

#include <string>
#include <vector>

#include "TRestDAQMonitor.h"

class TFile;
class TTree;
class TGCheckButton;
class TGLabel;
class TGNumberEntry;
class TGTextEntry;
class TRootEmbeddedCanvas;
class TTimer;

/// \class TRestDAQViewer
/// \brief Online event display of raw signal files (formerly the EventDisplay macro of FEMDAQ): for each
/// readout, the amplitude spectrum, the hit map and the signals of the event, plus the rate.
///
/// It reads the tree TRestRawSignalEvent of a REST file (e.g. written by femclient, package restDAQ) and,
/// in the live mode, follows the file while it is written (TTree::Refresh, it sees the events of the last
/// AutoSave of femclient) and opens the next subrun or run (`Run<run>_..._<subrun>.root`, first subrun the
/// lowest one: 001 for restDAQ) when "Auto-load Next Run" is checked. Launched with the macro
/// REST_DAQViewer(configFile, dataFile) of restRoot.
///
/// The histograms, and what the viewer takes from the configuration (readouts, pulse parameters, binning of
/// the spectra, drawAllPulses), are those of TRestDAQMonitor; the window reads the files, follows the runs
/// and draws the monitor. The settings of the window (files, step) are kept in
/// $REST_HOME/.rest/DAQViewer_settings (~/.rest without REST_HOME); a setting that cannot be read is ignored
/// with a warning. The step (events per refresh in the live mode) is at least 1.
///
/// \author JuanAn García <juanangp@unizar.es>
class TRestDAQViewer : public TGMainFrame {
   private:
    TRootEmbeddedCanvas* fMainCanvas;
    TGTextEntry* fDataPathEntry;
    TGTextEntry* fConfigPathEntry;
    TGLabel* fStatusLabel;
    TGCheckButton* fCheckNextRun;
    TGNumberEntry* fStepSize;

    /// File being read (a single subrun) and its tree TRestRawSignalEvent, refreshed (TTree::Refresh) to
    /// read the events written after it was opened
    TFile* fFile = nullptr;
    TTree* fTree = nullptr;
    TTreeReader* fReader = nullptr;
    TTimer* fTimer;
    TTimer* fWatchdogTimer;

    // Branches of the TRestRawSignalEvent tree
    TTreeReaderValue<std::vector<int>>* fReaderSignalsID = nullptr;
    TTreeReaderValue<std::vector<short>>* fReaderPulses = nullptr;
    TTreeReaderValue<std::vector<int>>* fReaderOffsets = nullptr;
    TTreeReaderValue<int>* fReaderEventID = nullptr;
    TTreeReaderValue<Long64_t>* fReaderSeconds = nullptr;
    TTreeReaderValue<int>* fReaderNanoSeconds = nullptr;

    Long64_t fEntry = 0;
    bool fIsRunning = false;

    int fCurrentRun = -1;
    int fCurrentSubrun = -1;
    int fCumulativeEntries = 0;
    TString fBaseFileName = "";
    /// newRun of the last LoadDataFile that found no tree yet, for its retry
    bool fPendingNewRun = true;
    TString fConfigFile = "";

    /// Histograms of the readouts and the rate
    TRestDAQMonitor fMonitor;  //!

    /// \brief File of the settings of the viewer, in TRestTools::GetRESTUserDirectory()
    static std::string GetSettingsFileName();

    /// \brief Entries of the tree, with those written since the last call (TTree::Refresh)
    Long64_t RefreshEntries();
    /// \brief Deletes the readers and closes the file
    void CloseDataFile();

   public:
    /// \param configFile YAML with the TRestDetectorReadoutManager and the TRestRawSignalAnalysisProcess
    /// (empty: the last one used)
    /// \param dataFile REST file to open (empty: the last one used)
    TRestDAQViewer(const std::string& configFile = "", const std::string& dataFile = "");
    /// \brief Closes the data file and deletes the timers.
    virtual ~TRestDAQViewer();

    /// \brief Saves the settings and terminates the application (button Exit, or closing the window).
    void DoExit();
    /// \brief Saves the settings of the window (auto-load next run, data and configuration files, step size)
    /// in the settings file.
    void SaveSettings();
    /// \brief Reads the settings of the last session; its data and configuration files are returned
    void LoadSettings(std::string& dataPath, std::string& configPath);
    /// \brief Reads the readouts and the pulse parameters of a configuration file
    /// (TRestDAQMonitor::LoadConfig; an error is printed and the previous configuration kept if it is not
    /// valid)
    void LoadConfigFile(const char* path);
    /// \brief Opens a REST file with a TRestRawSignalEvent tree and shows its first event.
    /// \param path File to open (nothing is done if it does not exist).
    /// \param newRun If true, the histograms and the rate are reset (false for the next subrun of a run).
    void LoadDataFile(const char* path, bool newRun = true);
    /// \brief Divides the canvas: one column per readout (spectrum, hit map, signals) plus the rate.
    void UpdateCanvasLayout();
    /// \brief Draws the histograms of the views and the rate in the canvas.
    void DrawCanvas();
    /// \brief Reads and draws the next event (button Next Event) or, in the live mode, the next `step`
    /// events; at the end of the file the status shows that it waits for the DAQ or the end of file.
    void NextEvent();
    /// \brief Resets the spectra, hit maps and the rate (button Reset Histos).
    void ManualReset();
    /// \brief Saves the canvas as `Plots_Run<run>_Ev<entry>.pdf` in the current directory (button Save
    /// Plots).
    void SavePlots();
    /// \brief Opens a data file chosen in a file dialog (button Open Data).
    void OpenFile();
    /// \brief Loads a configuration file chosen in a file dialog (button Load Config).
    void OpenConfig();
    /// \brief Loads again the current configuration file, e.g. after editing it (button Reload Config).
    void ReloadConfig();
    /// \brief Button Reload Run: CheckNewFile(0), i.e. reloads the current run from its first subrun (the
    /// lowest one), with the histograms reset as for a new run.
    void ReloadRun();
    /// \brief Starts or stops the live mode (button DAQ Live Mode): NextEvent every 100 ms and
    /// CheckForNewData every 5 s.
    void ToggleAuto();
    /// \brief In the live mode: opens the current file again while it has no tree yet (a run or subrun
    /// just started); with Auto-load Next Run checked, once all the events of the file are read, looks for
    /// the next subrun or run (CheckNewFile).
    void CheckForNewData();
    /// \brief Opens, in the directory of the current file, the next file of the run
    /// (TRestDAQMonitor::FindNextFile): the next subrun, or the first subrun of the run `run + offset`
    /// (histograms reset). With offset 0 (ReloadRun) the current run is reloaded from its first subrun.
    void CheckNewFile(int offset = 1);

    ClassDefOverride(TRestDAQViewer, 0);
};

#endif
