#include "TRestDAQViewer.h"

#include <TApplication.h>
#include <TCanvas.h>
#include <TFile.h>
#include <TGButton.h>
#include <TGClient.h>
#include <TGFileDialog.h>
#include <TGLabel.h>
#include <TGNumberEntry.h>
#include <TGTextEntry.h>
#include <TRootEmbeddedCanvas.h>
#include <TSystem.h>
#include <TTimer.h>
#include <TTree.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>
#include <vector>

#include "TRestLogManager.h"
#include "TRestTools.h"

std::string TRestDAQViewer::GetSettingsFileName() {
    return TRestTools::GetRESTUserDirectory() + "/DAQViewer_settings";
}

TRestDAQViewer::TRestDAQViewer(const std::string& configFile, const std::string& dataFile)
    : TGMainFrame(gClient->GetRoot(), 1200, 900) {
    fTimer = new TTimer();
    fTimer->Connect("Timeout()", "TRestDAQViewer", this, "NextEvent()");
    fWatchdogTimer = new TTimer();
    fWatchdogTimer->Connect("Timeout()", "TRestDAQViewer", this, "CheckForNewData()");

    TGHorizontalFrame* mainFrame = new TGHorizontalFrame(this, 1200, 900);
    AddFrame(mainFrame, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));

    TGVerticalFrame* leftFrame = new TGVerticalFrame(mainFrame, 240, 900);
    mainFrame->AddFrame(leftFrame, new TGLayoutHints(kLHintsLeft | kLHintsExpandY, 5, 5, 5, 5));

    auto btnL = new TGLayoutHints(kLHintsExpandX, 5, 5, 2, 2);
    auto labL = new TGLayoutHints(kLHintsLeft, 5, 5, 2, 0);

    // UI Controls
    TGTextButton* btnExit = new TGTextButton(leftFrame, "&Exit");
    btnExit->Connect("Clicked()", "TRestDAQViewer", this, "DoExit()");
    leftFrame->AddFrame(btnExit, btnL);

    leftFrame->AddFrame(new TGLabel(leftFrame, "Data File:"), labL);
    fDataPathEntry = new TGTextEntry(leftFrame, "");
    fDataPathEntry->SetEnabled(kFALSE);
    leftFrame->AddFrame(fDataPathEntry, btnL);

    leftFrame->AddFrame(new TGLabel(leftFrame, "Config File:"), labL);
    fConfigPathEntry = new TGTextEntry(leftFrame, "");
    fConfigPathEntry->SetEnabled(kFALSE);
    leftFrame->AddFrame(fConfigPathEntry, btnL);

    fStatusLabel = new TGLabel(leftFrame, "Status: Waiting");
    leftFrame->AddFrame(fStatusLabel, labL);

    leftFrame->AddFrame(new TGLabel(leftFrame, "Step Size"), labL);
    // At least one event per step (0 would freeze the live mode)
    fStepSize = new TGNumberEntry(leftFrame, 100, 5, -1, TGNumberFormat::kNESInteger,
                                  TGNumberFormat::kNEAPositive, TGNumberFormat::kNELLimitMin, 1);
    leftFrame->AddFrame(fStepSize, btnL);

    fCheckNextRun = new TGCheckButton(leftFrame, "Auto-load Next Run");
    leftFrame->AddFrame(fCheckNextRun, labL);

    // --- Action Buttons ---
    TGTextButton* btnOpen = new TGTextButton(leftFrame, "&Open Data");
    btnOpen->Connect("Clicked()", "TRestDAQViewer", this, "OpenFile()");
    leftFrame->AddFrame(btnOpen, btnL);

    TGTextButton* btnConfig = new TGTextButton(leftFrame, "Load &Config");
    btnConfig->Connect("Clicked()", "TRestDAQViewer", this, "OpenConfig()");
    leftFrame->AddFrame(btnConfig, btnL);

    TGTextButton* btnReloadConfig = new TGTextButton(leftFrame, "Reload Con&fig");
    btnReloadConfig->Connect("Clicked()", "TRestDAQViewer", this, "ReloadConfig()");
    leftFrame->AddFrame(btnReloadConfig, btnL);

    TGTextButton* btnReload = new TGTextButton(leftFrame, "&Reload Run");
    btnReload->Connect("Clicked()", "TRestDAQViewer", this, "ReloadRun()");
    leftFrame->AddFrame(btnReload, btnL);

    TGTextButton* btnReset = new TGTextButton(leftFrame, "Reset &Histos");
    btnReset->Connect("Clicked()", "TRestDAQViewer", this, "ManualReset()");
    leftFrame->AddFrame(btnReset, btnL);

    TGTextButton* btnSave = new TGTextButton(leftFrame, "&Save Plots");
    btnSave->Connect("Clicked()", "TRestDAQViewer", this, "SavePlots()");
    leftFrame->AddFrame(btnSave, btnL);

    TGTextButton* btnNext = new TGTextButton(leftFrame, "&Next Event");
    btnNext->Connect("Clicked()", "TRestDAQViewer", this, "NextEvent()");
    leftFrame->AddFrame(btnNext, btnL);

    TGTextButton* btnAuto = new TGTextButton(leftFrame, "&DAQ Live Mode");
    btnAuto->Connect("Clicked()", "TRestDAQViewer", this, "ToggleAuto()");
    leftFrame->AddFrame(btnAuto, btnL);

    fMainCanvas = new TRootEmbeddedCanvas("MainCanvas", mainFrame, 950, 850);
    mainFrame->AddFrame(fMainCanvas, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY, 0, 5, 5, 5));

    // The files given, otherwise those of the last session; the readouts before the data
    std::string lastData, lastConfig;
    LoadSettings(lastData, lastConfig);
    const std::string config = configFile.empty() ? lastConfig : configFile;
    const std::string data = dataFile.empty() ? lastData : dataFile;
    if (!config.empty()) LoadConfigFile(config.c_str());
    // Without a valid configuration, the monitor has a single view with all the signals
    if (fConfigFile.IsNull()) UpdateCanvasLayout();
    if (!data.empty()) LoadDataFile(data.c_str());

    MapSubwindows();
    Resize(GetDefaultSize());
    MapWindow();

    Connect("CloseWindow()", "TRestDAQViewer", this, "DoExit()");
    DontCallClose();
}

void TRestDAQViewer::DoExit() {
    SaveSettings();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    gApplication->Terminate(0);
}

void TRestDAQViewer::SaveSettings() {
    std::ofstream cfg(GetSettingsFileName(), std::ios::out | std::ios::trunc);
    if (cfg.is_open()) {
        cfg << (fCheckNextRun->GetState() == kButtonDown ? 1 : 0) << "\n";
        cfg << fBaseFileName.Data() << "\n" << fConfigFile.Data() << "\n";
        cfg << (int)fStepSize->GetNumber() << "\n";
    }
}

void TRestDAQViewer::LoadSettings(std::string& dataPath, std::string& configPath) {
    std::ifstream cfg(GetSettingsFileName());
    if (!cfg.is_open()) return;

    // An integer setting; a line that is not one is ignored with a warning (the default kept)
    auto readInteger = [](const std::string& line, const std::string& setting, int& value) {
        try {
            size_t end = 0;
            const int read = std::stoi(line, &end);
            if (line.find_first_not_of(" \t\r", end) == std::string::npos) {
                value = read;
                return true;
            }
        } catch (const std::exception&) {
        }
        RESTWarning << "TRestDAQViewer: the " << setting << " '" << line << "' of the settings file "
                    << GetSettingsFileName() << " is not an integer, ignored" << RESTendl;
        return false;
    };

    std::string line;
    int value = 0;
    if (std::getline(cfg, line) && !line.empty() && readInteger(line, "auto-load next run", value))
        fCheckNextRun->SetState(value ? kButtonDown : kButtonUp);

    std::getline(cfg, dataPath);
    std::getline(cfg, configPath);

    if (std::getline(cfg, line) && !line.empty() && readInteger(line, "step size", value))
        fStepSize->SetNumber(std::max(1, value));
}

void TRestDAQViewer::LoadConfigFile(const char* path) {
    try {
        fMonitor.LoadConfig(path);
    } catch (const std::exception& e) {
        RESTError << "TRestDAQViewer: error reading " << path << ": " << e.what() << RESTendl;
        return;
    }

    fConfigFile = path;
    fConfigPathEntry->SetText(gSystem->BaseName(path));
    fConfigPathEntry->SetToolTipText(path);
    const auto& p = fMonitor.GetPulseParameters();
    RESTInfo << "TRestDAQViewer: pulse parameters: baselineRange [" << p.fBaselineRange.first << ", "
             << p.fBaselineRange.second << "], integralRange [" << p.fIntegralRange.first << ", "
             << p.fIntegralRange.second << "], pointsThreshold " << p.fPointsThreshold << ", signalThreshold "
             << p.fSignalThreshold << ", pointsOverThreshold " << p.fPointsOverThreshold << RESTendl;

    UpdateCanvasLayout();
}

void TRestDAQViewer::LoadDataFile(const char* path, bool newRun) {
    if (gSystem->AccessPathName(path)) return;
    fBaseFileName = path;
    TRestDAQMonitor::ParseRunSubrun(fBaseFileName.Data(), fCurrentRun, fCurrentSubrun);

    RESTLog << "TRestDAQViewer: opening " << path << RESTendl;

    fDataPathEntry->SetText(gSystem->BaseName(path));
    fDataPathEntry->SetToolTipText(path);

    CloseDataFile();

    // A single file (not a TChain, whose number of entries is fixed when it is opened): its tree is
    // refreshed to read the events written after it was opened
    fFile = TFile::Open(fBaseFileName, "READ");
    if (fFile && !fFile->IsZombie()) fFile->GetObject("TRestRawSignalEvent", fTree);
    if (!fTree) {
        // The tree is in the file after the first AutoSave of the DAQ
        RESTInfo << "TRestDAQViewer: no TRestRawSignalEvent tree in the file yet (opened again every 5 s in "
                 << "the live mode): " << fBaseFileName << RESTendl;
        CloseDataFile();
        // Tried again by CheckForNewData in live mode
        fPendingNewRun = newRun;
        fStatusLabel->SetText("Status: Waiting for DAQ initialization...");
        fDataPathEntry->SetText("");
        return;
    }
    // No read cache: its baskets would not follow the refreshes
    fTree->SetCacheSize(0);

    fEntry = 0;

    if (newRun) {
        ManualReset();
    }

    fReader = new TTreeReader(fTree);
    fReaderSignalsID = new TTreeReaderValue<std::vector<int>>(*fReader, "fSigIDs");
    fReaderPulses = new TTreeReaderValue<std::vector<short>>(*fReader, "fSigSamples");
    fReaderOffsets = new TTreeReaderValue<std::vector<int>>(*fReader, "fSigOffsets");
    fReaderEventID = new TTreeReaderValue<int>(*fReader, "eventID");
    fReaderSeconds = new TTreeReaderValue<Long64_t>(*fReader, "timeSeconds");
    fReaderNanoSeconds = new TTreeReaderValue<int>(*fReader, "timeNanoSecs");

    SetWindowName(Form("DAQ Viewer - %s", gSystem->BaseName(path)));
    NextEvent();
}

void TRestDAQViewer::UpdateCanvasLayout() {
    TCanvas* c = fMainCanvas->GetCanvas();
    c->Clear();
    fMonitor.DivideCanvas(c);
    DrawCanvas();
}

void TRestDAQViewer::DrawCanvas() {
    TCanvas* c = fMainCanvas->GetCanvas();
    fMonitor.Draw(c);
    c->Modified();
    c->Update();
}

void TRestDAQViewer::CloseDataFile() {
    delete fReaderSignalsID;
    fReaderSignalsID = nullptr;
    delete fReaderPulses;
    fReaderPulses = nullptr;
    delete fReaderOffsets;
    fReaderOffsets = nullptr;
    delete fReaderEventID;
    fReaderEventID = nullptr;
    delete fReaderSeconds;
    fReaderSeconds = nullptr;
    delete fReaderNanoSeconds;
    fReaderNanoSeconds = nullptr;
    delete fReader;
    fReader = nullptr;
    fTree = nullptr;  // Owned by the file
    delete fFile;
    fFile = nullptr;
}

Long64_t TRestDAQViewer::RefreshEntries() {
    if (!fTree) return 0;
    // Only at the end of the entries known: the header of the tree is read from the file again
    if (fEntry >= fTree->GetEntries()) fTree->Refresh();
    return fTree->GetEntries();
}

void TRestDAQViewer::NextEvent() {
    if (!fReader || !fTree) return;

    const Long64_t totalEntries = RefreshEntries();

    if (fEntry >= totalEntries) {
        if (fIsRunning) {
            fStatusLabel->SetText(Form("Status: Waiting DAQ... (Processed: %lld/%lld)",
                                       fCumulativeEntries + fEntry, fCumulativeEntries + totalEntries));
        } else {
            fStatusLabel->SetText(Form("Status: End of File (%lld/%lld)", fCumulativeEntries + fEntry,
                                       fCumulativeEntries + totalEntries));
        }
        return;
    }

    const int stepSize = std::max(1, static_cast<int>(fStepSize->GetNumber()));

    int eventsToProcess = (fIsRunning) ? stepSize : 1;
    if (fEntry + eventsToProcess >= totalEntries) eventsToProcess = totalEntries - fEntry;

    for (int i = 0; i < eventsToProcess; ++i) {
        // Check if we reached the end of the available data
        if (fEntry >= totalEntries) break;

        if (fReader->SetEntry(fEntry) != TTreeReader::kEntryValid) break;

        const double timestamp = **fReaderSeconds + **fReaderNanoSeconds * 1e-9;
        fMonitor.AddRatePoint(fEntry, timestamp, stepSize);

        // Only the last event of the step is drawn
        const bool shouldDraw = (i == eventsToProcess - 1);
        if (shouldDraw) {
            fStatusLabel->SetText(Form("Status: Running (Ev: %lld / %lld)", fCumulativeEntries + fEntry,
                                       fCumulativeEntries + totalEntries));
        }
        fMonitor.AddEvent(**fReaderEventID, **fReaderSignalsID, **fReaderPulses, **fReaderOffsets,
                          shouldDraw);

        fEntry++;
    }

    // Update the canvas to show the latest processed data
    DrawCanvas();
}

void TRestDAQViewer::ManualReset() {
    fMonitor.Reset();
    fMainCanvas->GetCanvas()->Update();
}

void TRestDAQViewer::SavePlots() {
    TString outName = Form("Plots_Run%05d_Ev%lld.pdf", fCurrentRun, fCumulativeEntries + fEntry);
    fMainCanvas->GetCanvas()->SaveAs(outName);
}

void TRestDAQViewer::OpenFile() {
    TGFileInfo fi;
    const char* ft[] = {"ROOT", "*.root", 0, 0};
    fi.fFileTypes = ft;
    new TGFileDialog(gClient->GetRoot(), this, kFDOpen, &fi);
    if (fi.fFilename) {
        fCumulativeEntries = 0;
        LoadDataFile(fi.fFilename);
    }
}

void TRestDAQViewer::OpenConfig() {
    TGFileInfo fi;
    const char* ft[] = {"YAML", "*.yaml", "YAML", "*.yml", "All", "*", 0, 0};
    fi.fFileTypes = ft;
    new TGFileDialog(gClient->GetRoot(), this, kFDOpen, &fi);
    if (fi.fFilename) LoadConfigFile(fi.fFilename);
}

void TRestDAQViewer::ReloadConfig() {
    if (fConfigFile == "") return;
    LoadConfigFile(TString(fConfigFile).Data());
}

void TRestDAQViewer::ReloadRun() {
    if (fBaseFileName == "") return;
    // Offset 0: the first subrun (the lowest one) of the current run, histograms reset
    CheckNewFile(0);
}

void TRestDAQViewer::ToggleAuto() {
    if (!fIsRunning) {
        fIsRunning = true;
        fTimer->Start(100, kFALSE);
        fWatchdogTimer->Start(5000, kFALSE);
        ((TGTextButton*)gTQSender)->SetText("Stop Monitor");
    } else {
        fIsRunning = false;
        fTimer->Stop();
        fWatchdogTimer->Stop();
        ((TGTextButton*)gTQSender)->SetText("&DAQ Live Mode");
    }
}

void TRestDAQViewer::CheckForNewData() {
    if (!fIsRunning) return;
    // A file opened before its tree was written (a run or subrun just started): opened again, otherwise the
    // viewer stopped following the run
    if (!fTree) {
        if (fBaseFileName != "") {
            const TString path = fBaseFileName;
            LoadDataFile(path.Data(), fPendingNewRun);
        }
        return;
    }
    if (fCheckNextRun->GetState() != kButtonDown) return;

    // Events of the current file not read yet
    if (fEntry < RefreshEntries()) return;

    CheckNewFile();
}

void TRestDAQViewer::CheckNewFile(int offset) {
    // The files of the directory of the current one
    TString dirName = gSystem->DirName(fBaseFileName);
    void* dir = gSystem->OpenDirectory(dirName);
    if (!dir) return;
    std::vector<std::string> fileNames;
    while (const char* entry = gSystem->GetDirEntry(dir)) fileNames.emplace_back(entry);
    gSystem->FreeDirectory(dir);

    const auto next = TRestDAQMonitor::FindNextFile(fileNames, fCurrentRun, fCurrentSubrun, offset);
    const TString found = next.name.empty() ? TString("") : dirName + "/" + next.name.c_str();
    const TString foundNextSubrun = next.subrun ? found : TString("");
    const TString foundNextRun = next.subrun ? TString("") : found;

    // Load found files
    if (foundNextSubrun != "") {
        RESTLog << "TRestDAQViewer: new subrun found" << RESTendl;
        fCurrentSubrun++;
        fBaseFileName = foundNextSubrun;
        fCumulativeEntries += fTree ? fTree->GetEntries() : 0;
        LoadDataFile(foundNextSubrun, false);
        fDataPathEntry->SetText(gSystem->BaseName(fBaseFileName));
        fDataPathEntry->SetToolTipText(fBaseFileName);

    } else if (foundNextRun != "") {
        RESTLog << "TRestDAQViewer: new run found" << RESTendl;
        ManualReset();  // Reset histograms for new main Run
        fCurrentRun += offset;
        fCumulativeEntries = 0;
        fCurrentSubrun = 0;
        fBaseFileName = foundNextRun;
        LoadDataFile(foundNextRun);
    }
}

TRestDAQViewer::~TRestDAQViewer() {
    CloseDataFile();
    delete fTimer;
    delete fWatchdogTimer;
}
