/// \class TRestBrowser
/// Event browser of REST files: a ROOT TBrowser with a control panel (entry, event ID and subID, event
/// type, plot option, open file, exit) on the left, the event viewer (TRestEventViewer or a derived viewer)
/// on the right, and a selection box with previous/next buttons at the bottom.
///
/// The file is opened with a TRestRun; the selected event type is the last saved event of the file
/// (TRestRun::GetOutputEvent). The selection is an expression of the analysis tree observables
/// (TTreeFormula) used to jump to the previous/next entry passing it. Opened, e.g., with the macro
/// REST_ViewEvents.
///
/// History of developments:
///
/// 2014-june: First concept. As part of conceptualization of previous REST code (REST v2), Igor G.
/// Irastorza.
///
/// 2017-Aug: Major change: added for multi-thread capability, Kaixiang Ni.

#include "TRestBrowser.h"

#include <TGeoManager.h>
#include <TRestEventViewer.h>
#include <TRestRun.h>
#include <TRestTools.h>
#include <TTreeFormula.h>

#include <stdexcept>

TRestBrowser::TRestBrowser() {
    if ((TDirectory*)gDirectory != nullptr && gDirectory->GetFile() != nullptr) {
        Initialize();
        SetViewer("TRestEventViewer");
        OpenFile(gDirectory->GetFile()->GetName());
        RESTInfo << "TRestBrowser: loaded file " << fInputFileName << RESTendl;
    } else {
        // Plain ROOT browser: the control panels are added by OpenFile (Initialize) when a file is opened
        fBrowser = new TBrowser("Browser", nullptr, "REST Browser");
        fRestRun = new TRestRun();
    }
}

TRestBrowser::TRestBrowser(const std::string& viewerName, double geomScale) {
    Initialize("I");
    SetViewer(viewerName, geomScale);
}

TRestBrowser::TRestBrowser(TRestEventViewer* viewer, double geomScale) {
    try {
        Initialize("I");
    } catch (...) {
        delete viewer;  // owned by the browser
        throw;
    }
    if (viewer == nullptr) viewer = new TRestEventViewer();
    SetViewer(viewer, geomScale);
}

TRestBrowser::~TRestBrowser() {
    // The widgets of both control panels (deep cleanup) are deleted, and with them their connections to the
    // slots of this object: a click on the window of the ROOT browser, which may outlive this object, does
    // not call a deleted object
    if (frmMain != nullptr) frmMain->Cleanup();
    if (frmBot != nullptr) frmBot->Cleanup();
    // The viewer (created by the browser or given to it) and the run (created by the browser) are owned;
    // the viewer is deleted first, as its event belongs to the run
    delete fEventViewer;
    fEventViewer = nullptr;
    delete fRestRun;
    fRestRun = nullptr;
}

void TRestBrowser::Initialize(const std::string& opt) {
    pureAnalysis = kFALSE;

    // A plain ROOT browser already created (default constructor without file) gets the control panels
    if (fBrowser == nullptr) fBrowser = new TBrowser("Browser", 0, "REST Browser", opt.c_str());
    TGMainFrame* fr = fBrowser->GetBrowserImp()->GetMainFrame();
    if (fr == nullptr) {
        throw std::runtime_error(
            "TRestBrowser::Initialize: no X11 interface is available, cannot open the browser window");
    }
    fr->DontCallClose();

    if (fRestRun == nullptr) fRestRun = new TRestRun();

    fBrowser->StartEmbedding(0, -1);
    frmMain = new TGMainFrame(gClient->GetRoot(), 300);
    frmMain->SetCleanup(kDeepCleanup);
    frmMain->SetWindowName("Controller1");
    SetLeftPanelButtons();
    fBrowser->StopEmbedding();

    fBrowser->StartEmbedding(1, -1);
    fCanDefault = new TCanvas();
    fBrowser->StopEmbedding();

    fBrowser->StartEmbedding(2, -1);
    frmBot = new TGMainFrame(gClient->GetRoot(), 300);
    frmBot->SetCleanup(kDeepCleanup);
    frmBot->SetWindowName("Controller2");
    SetBottomPanelButtons();
    fBrowser->StopEmbedding();

    //// frmMain->DontCallClose();
    // frmMain->MapSubwindows();
    //// frmMain->Resize();
    // frmMain->Layout();
    // frmMain->MapWindow();
}

void TRestBrowser::SetViewer(TRestEventViewer* eV, double geomScale) {
    if (fEventViewer != nullptr) {
        RESTWarning << "TRestBrowser: the event viewer has already been set" << RESTendl;
        // The given viewer is owned by the browser: deleted if it is not the current one
        if (eV != fEventViewer) delete eV;
        return;
    }
    if (eV != nullptr) {
        fEventViewer = eV;
        fEventViewer->SetGeomScale(geomScale);
        // b->StartEmbedding(1, -1);
        eV->Embed(fBrowser);
        // b->StopEmbedding();
    }
}

void TRestBrowser::SetViewer(const std::string& viewerName, double geomScale) {
    if (TRestTools::CountString((std::string)viewerName, "Viewer") > 0) {
        TClass* cl = TClass::GetClass(viewerName.c_str());
        if (!cl) {
            throw std::runtime_error("TRestBrowser::SetViewer: the class '" + viewerName +
                                     "' is not registered in ROOT (is its library loaded?)");
        }
        if (!cl->InheritsFrom("TRestEventViewer")) {
            throw std::invalid_argument("TRestBrowser::SetViewer: the class '" + viewerName +
                                        "' is not a TRestEventViewer");
        }

        std::unique_ptr<TRestEventViewer> viewer(static_cast<TRestEventViewer*>(cl->New()));
        if (viewer != nullptr) {
            viewer->SetGeomScale(geomScale);
            SetViewer(viewer.release(), geomScale);
        } else {
            RESTError << viewerName << " not recognized! Did you install the corresponding library?"
                      << RESTendl;
            RESTError << "Also check EVE feature is turned on in REST for 3d event viewing." << RESTendl;
            RESTWarning << "Using default event viewer" << RESTendl;
        }
    } else {
        throw std::invalid_argument("TRestBrowser::SetViewer: illegal viewer '" + viewerName +
                                    "' (its class name must contain \"Viewer\")");
    }
}

void TRestBrowser::SetLeftPanelButtons() {
    fVFrame = new TGVerticalFrame(frmMain);
    fVFrame->Resize(300, 200);

    // row in the tree
    fEventRowLabel = new TGLabel(fVFrame, "Entry:");
    fVFrame->AddFrame(fEventRowLabel, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));

    fEventRowNumberBox = new TGNumberEntry(fVFrame, fEventRow);
    fEventRowNumberBox->Connect("ValueSet(Long_t)", "TRestBrowser", this, "RowValueChangedAction(long)");
    fVFrame->AddFrame(fEventRowNumberBox, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));

    // event id and sub event id
    auto labelBar = new TGHorizontalFrame(fVFrame);
    {
        fEventIdLabel = new TGLabel(labelBar, "Event ID:");
        labelBar->AddFrame(fEventIdLabel, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));

        fEventSubIdLabel = new TGLabel(labelBar, "Sub ID:");
        labelBar->AddFrame(fEventSubIdLabel, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));
    }
    fVFrame->AddFrame(labelBar, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));

    auto numberBoxBar = new TGHorizontalFrame(fVFrame);
    {
        fEventIdNumberBox = new TGNumberEntry(numberBoxBar, fEventId);
        fEventIdNumberBox->Connect("ValueSet(Long_t)", "TRestBrowser", this, "IdValueChangedAction(long)");
        numberBoxBar->AddFrame(fEventIdNumberBox, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));

        fEventSubIdNumberBox = new TGNumberEntry(numberBoxBar, fEventSubId);
        fEventSubIdNumberBox->Connect("ValueSet(Long_t)", "TRestBrowser", this, "IdValueChangedAction(long)");
        numberBoxBar->AddFrame(fEventSubIdNumberBox, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));
    }
    fVFrame->AddFrame(numberBoxBar, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));

    // event type to choose
    fEventTypeLabel = new TGLabel(fVFrame, "Event Type:");
    fVFrame->AddFrame(fEventTypeLabel, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));

    fEventTypeComboBox = new TGComboBox(fVFrame);
    fEventTypeComboBox->Connect("Selected(Int_t)", "TRestBrowser", this, "EventTypeChangedAction(int)");
    fVFrame->AddFrame(fEventTypeComboBox, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));

    // plot option buttons
    fPlotOptionLabel = new TGLabel(fVFrame, "Plot Options:");
    fVFrame->AddFrame(fPlotOptionLabel, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));

    fPlotOptionTextBox = new TGTextEntry(fVFrame, "");
    fPlotOptionTextBox->SetText("");
    fPlotOptionTextBox->Connect("ReturnPressed()", "TRestBrowser", this, "PlotAction()");
    fVFrame->AddFrame(fPlotOptionTextBox, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));

    auto switchButtonBar = new TGHorizontalFrame(fVFrame);
    {
        fButOptPrev = new TGPictureButton(switchButtonBar, gClient->GetPicture("bld_undo.png"));
        fButOptPrev->Connect("Clicked()", "TRestBrowser", this, "PreviousPlotOptionAction()");
        switchButtonBar->AddFrame(fButOptPrev, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));

        fButOptRefresh = new TGTextButton(switchButtonBar, "Plot");
        fButOptRefresh->Connect("Clicked()", "TRestBrowser", this, "PlotAction()");
        switchButtonBar->AddFrame(fButOptRefresh, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));

        fButOptNext = new TGPictureButton(switchButtonBar, gClient->GetPicture("bld_redo.png"));

        fButOptNext->Connect("Clicked()", "TRestBrowser", this, "NextPlotOptionAction()");
        switchButtonBar->AddFrame(fButOptNext, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));
    }
    fVFrame->AddFrame(switchButtonBar, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));

    // tool buttons
    fMenuOpen = new TGPictureButton(fVFrame, gClient->GetPicture("bld_open.png"));
    fMenuOpen->Connect("Clicked()", "TRestBrowser", this, "LoadFileAction()");
    fVFrame->AddFrame(fMenuOpen, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));

    fExit = new TGPictureButton(fVFrame, gClient->GetPicture("bld_exit.png"));

    fExit->Connect("Clicked()", "TRestBrowser", this, "ExitAction()");
    fVFrame->AddFrame(fExit, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));

    frmMain->Resize(TGDimension(300, frmMain->GetHeight() + fVFrame->GetHeight()));

    frmMain->AddFrame(fVFrame, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));
    // frmMain->DontCallClose();
    frmMain->MapSubwindows();
    // frmMain->Resize();
    frmMain->Layout();
    frmMain->MapWindow();
}

void TRestBrowser::SetBottomPanelButtons() {
    fHFrame = new TGVerticalFrame(frmBot);
    fHFrame->Resize(300, 100);

    fSelectionTextBoxLabel = new TGLabel(fHFrame, "Selection:");
    fHFrame->AddFrame(fSelectionTextBoxLabel, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));

    fSelectionTextBox = new TGTextEntry(fHFrame, "");
    fHFrame->AddFrame(fSelectionTextBox, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));

    auto bottomBar = new TGHorizontalFrame(fHFrame);
    {
        fButEveNext = new TGTextButton(bottomBar, "Previous Event");  ///< Exit button
        fButEveNext->Connect("Clicked()", "TRestBrowser", this, "PreviousEventAction()");
        bottomBar->AddFrame(fButEveNext, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));

        fButEvePrev = new TGTextButton(bottomBar, "Next Event");  ///< Exit button
        fButEvePrev->Connect("Clicked()", "TRestBrowser", this, "NextEventAction()");
        bottomBar->AddFrame(fButEvePrev, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));
    }
    fHFrame->AddFrame(bottomBar, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));

    frmBot->AddFrame(fHFrame, new TGLayoutHints(kLHintsExpandX | kLHintsExpandY));
    frmBot->MapSubwindows();
    frmBot->Layout();
    frmBot->MapWindow();
}

bool TRestBrowser::LoadEventEntry(int n) {
    if (!fRestRun->IsOpen()) {
        RESTWarning << "TRestBrowser::LoadEventEntry. No File..." << RESTendl;
        return kFALSE;
    }
    if (pureAnalysis) {
        RESTWarning << "TRestBrowser::LoadEventEntry. This is a pure analysis file..." << RESTendl;
        return kFALSE;
    }

    if (fRestRun->GetAnalysisTree() != nullptr && n < fRestRun->GetAnalysisTree()->GetEntries() && n >= 0) {
        fRestRun->GetEntry(n);
        TRestEvent* ev = fRestRun->GetEvent();
        if (!ev) {
            RESTError << "internal error!" << RESTendl;
            return kFALSE;
        } else {
            fEventRow = fRestRun->GetCurrentEntry();
            fEventId = ev->GetID();
            fEventSubId = ev->GetSubID();

            fEventRowNumberBox->SetIntNumber(fEventRow);
            fEventIdNumberBox->SetIntNumber(fEventId);
            fEventSubIdNumberBox->SetIntNumber(fEventSubId);
            fRestRun->PrintObservables();
        }
    } else {
        RESTWarning << "TRestBrowser::LoadEventEntry. Event out of limits" << RESTendl;
        return kFALSE;
    }

    if (fEventViewer != nullptr) {
        TRestEvent* inputEvent = (fRestRun->GetEvent());
        inputEvent->SetRestRun(fRestRun);
        fEventViewer->AddEvent(inputEvent);
        fEventViewer->Plot(fPlotOptionTextBox->GetText());
        std::cout << std::endl;
    }

    fCanDefault->cd();
    return kTRUE;
}

bool TRestBrowser::LoadEventId(int eventID, int subEventID) {
    if (!fRestRun->IsOpen()) {
        RESTWarning << "TRestBrowser::LoadEventEntry. No File..." << RESTendl;
        return kFALSE;
    }
    if (pureAnalysis) {
        RESTWarning << "TRestBrowser::LoadEventEntry. This is a pure analysis file..." << RESTendl;
        return kFALSE;
    }

    if (fRestRun->GetAnalysisTree() != nullptr && fRestRun->GetEntries() > 0) {
        auto entry = fRestRun->GetEntryWithID(eventID, subEventID);
        if (entry < 0) {
            RESTWarning << "Event ID : " << eventID << " with sub ID : " << subEventID << " not found!"
                        << RESTendl;
            return kFALSE;
        } else {
            fEventRow = entry;
            fEventId = eventID;
            fEventSubId = subEventID;

            fEventRowNumberBox->SetIntNumber(fEventRow);
            fEventIdNumberBox->SetIntNumber(fEventId);
            fEventSubIdNumberBox->SetIntNumber(fEventSubId);
            fRestRun->PrintObservables();
        }
    } else {
        RESTWarning << "TRestBrowser::LoadEventEntry. Event out of limits" << RESTendl;
        return kFALSE;
    }

    if (fEventViewer != nullptr) {
        TRestEvent* inputEvent = (fRestRun->GetEvent());
        inputEvent->SetRestRun(fRestRun);
        fEventViewer->AddEvent(inputEvent);
        fEventViewer->Plot(fPlotOptionTextBox->GetText());
        std::cout << std::endl;
    }

    fCanDefault->cd();
    return kTRUE;
}

bool TRestBrowser::OpenFile(const std::string& filename) {
    if (filename.find("http") != std::string::npos || TRestTools::fileExists(filename)) {
        // Browser created without file (default constructor): the control panels are created now
        if (frmMain == nullptr) Initialize();
        // A file already open: a new run (deleting the events of the previous one), the viewer without
        // event and the event types of the new file
        if (fRestRun->GetInputFile() != nullptr) {
            if (fEventViewer != nullptr) fEventViewer->SetEvent(nullptr);
            delete fRestRun;
            fRestRun = new TRestRun();
            if (fEventTypeComboBox != nullptr) fEventTypeComboBox->RemoveAll();
            fEventRow = 0;
            if (fEventRowNumberBox != nullptr) fEventRowNumberBox->SetIntNumber(0);
            pureAnalysis = kTRUE;
            if (fEventViewer != nullptr) fEventViewer->Plot("");
        }

        try {
            fRestRun->OpenInputFile(filename);
        } catch (const std::exception& error) {
            RESTError << "TRestBrowser: cannot open " << filename << ": " << error.what() << RESTendl;
            return false;
        }
        if (!fRestRun->IsOpen()) {
            RESTError << "TRestBrowser: cannot open " << filename << RESTendl;
            return false;
        }
        fInputFileName = filename;
        fRestRun->GetInputFile()->cd();

        // The geometry of this file (nullptr if it has none), not gGeoManager: it may be the one of a
        // previous file
        TGeoManager* geometry = TRestTools::ReadGeometry(fRestRun->GetInputFile());

        auto eventMap = fRestRun->GetEventMap();
        if (!eventMap.empty()) {
            // Selected: the event of the run, the last saved event type of the file
            // (TRestRun::GetOutputEvent) if it has one
            for (auto& [eventType, eventObj] : eventMap) {
                fEventTypeComboBox->AddEntry(eventType.c_str(), fEventTypeComboBox->GetNumberOfEntries());
                if (eventObj == fRestRun->GetEvent())
                    fEventTypeComboBox->Select(fEventTypeComboBox->GetNumberOfEntries() - 1, false);
            }

            // init viewer
            pureAnalysis = kFALSE;
            if (fEventViewer == nullptr) SetViewer("TRestEventViewer");
            if (fEventViewer != nullptr) fEventViewer->SetGeometry(geometry);
            RowValueChangedAction(0);
        } else {
            pureAnalysis = kTRUE;
        }

        TRestEvent* ev = fRestRun->GetEvent();
        if (!ev) {
            RESTError << "internal error!" << RESTendl;
        } else {
            fEventRowNumberBox->SetIntNumber(fRestRun->GetCurrentEntry());
            fEventIdNumberBox->SetIntNumber(ev->GetID());
            fEventSubIdNumberBox->SetIntNumber(ev->GetSubID());
        }
        return true;
    } else {
        RESTError << "file: " << filename << " does not exist!" << RESTendl;
    }
    return false;
}

void TRestBrowser::SetEvent(const std::string& eventType) {
    if (fRestRun != nullptr) {
        fRestRun->SetEvent(eventType);
    }
    // The shown entry is plotted again with the new event type, also selected in the combo box
    if (fEventTypeComboBox != nullptr) {
        if (auto* entry = fEventTypeComboBox->FindEntry(eventType.c_str())) {
            fEventTypeComboBox->Select(entry->EntryId(), false);
        }
    }
    if (fRestRun != nullptr && fRestRun->IsOpen() && !pureAnalysis) LoadEventEntry(fEventRow);
}

void TRestBrowser::SetPlotOption(const std::string& option) {
    if (fPlotOptionTextBox == nullptr) return;
    fPlotOptionTextBox->SetText(option.c_str());
    PlotAction();
}

void TRestBrowser::NextPlotOptionAction() {
    std::string text = fPlotOptionTextBox->GetText();
    if (text.empty()) {
        text = "0";
    } else if (TRestTools::isANumber(text)) {
        text = std::to_string(TRestTools::StringToInteger(text) + 1);
    }

    fPlotOptionTextBox->SetText(text.c_str());
    PlotAction();
}

void TRestBrowser::PreviousPlotOptionAction() {
    std::string text = fPlotOptionTextBox->GetText();
    if (text.empty()) {
        text = "0";
    } else if (TRestTools::isANumber(text)) {
        text = std::to_string(TRestTools::StringToInteger(text) - 1);
    }

    fPlotOptionTextBox->SetText(text.c_str());
    PlotAction();
}

void TRestBrowser::PlotAction() {
    if (fEventViewer != nullptr) {
        fEventViewer->Plot(fPlotOptionTextBox->GetText());
    }
}

void TRestBrowser::RowValueChangedAction(long val) {
    int eventRow = fEventRow;
    fEventRow = (int)fEventRowNumberBox->GetNumber();

    RESTDebug << "TRestBrowser::LoadEventAction. Entry:" << fEventRow << RESTendl;

    bool success = LoadEventEntry(fEventRow);

    if (!success) {
        fEventRow = eventRow;
        fEventRowNumberBox->SetIntNumber(fEventRow);
    }
}

void TRestBrowser::EventTypeChangedAction(int id) {
    std::string eventType = fEventTypeComboBox->GetSelectedEntry()->GetTitle();

    if (!eventType.empty()) {
        fRestRun->SetEvent(eventType);
        RowValueChangedAction(0);
    }
}

void TRestBrowser::IdValueChangedAction(long val) {
    int eventID = fEventId;
    int subEventID = fEventSubId;

    fEventId = (int)fEventIdNumberBox->GetNumber();
    fEventSubId = (int)fEventSubIdNumberBox->GetNumber();

    RESTDebug << "TRestBrowser::LoadEventAction. Event ID: " << fEventId << ", Sub ID: " << fEventSubId
              << RESTendl;

    bool success = LoadEventId(fEventId, fEventSubId);

    if (!success) {
        fEventId = eventID;
        fEventSubId = subEventID;
        fEventIdNumberBox->SetIntNumber(fEventId);
        fEventSubIdNumberBox->SetIntNumber(fEventSubId);
    }
}

namespace {
/// \brief First entry of the tree from `start` (included), in steps of `step`, passing the selection
/// formula (any of its instances not zero); -1 if none.
long long FindSelectedEntry(TTree* tree, TTreeFormula& formula, long long start, int step) {
    const long long entries = tree->GetEntries();
    int treeNumber = -1;
    for (long long row = start; row >= 0 && row < entries; row += step) {
        if (tree->LoadTree(row) < 0) return -1;
        if (tree->GetTreeNumber() != treeNumber) {
            treeNumber = tree->GetTreeNumber();
            formula.UpdateFormulaLeaves();
        }
        const int ndata = formula.GetNdata();
        for (int i = 0; i < ndata; ++i) {
            if (formula.EvalInstance(i) != 0) return row;
        }
    }
    return -1;
}
}  // namespace

void TRestBrowser::SelectEvent(int step) {
    const std::string sel = fSelectionTextBox->GetText();
    if (sel.empty()) {
        // The row changes only if the entry is loaded (LoadEventEntry sets it): at the ends it stays
        LoadEventEntry(fEventRow + step);
        return;
    }
    TTree* tree = fRestRun->GetAnalysisTree();
    if (tree == nullptr) {
        RESTWarning << "TRestBrowser: no analysis tree for the selection" << RESTendl;
        return;
    }
    TTreeFormula formula("Selection", sel.c_str(), tree);
    if (formula.GetNdim() <= 0) {
        RESTWarning << "TRestBrowser: invalid selection \"" << sel << "\"" << RESTendl;
        return;
    }
    const long long row = FindSelectedEntry(tree, formula, fEventRow + step, step);
    if (row < 0) {
        RESTWarning << "TRestBrowser: no " << (step > 0 ? "next" : "previous") << " entry passing \"" << sel
                    << "\"" << RESTendl;
        return;
    }
    LoadEventEntry(row);
}

void TRestBrowser::NextEventAction() { SelectEvent(1); }

void TRestBrowser::PreviousEventAction() { SelectEvent(-1); }

void TRestBrowser::LoadFileAction() {
    TGFileInfo fi;
    new TGFileDialog(gClient->GetRoot(), gClient->GetRoot(), kFDOpen, &fi);

    if (fi.fFilename == nullptr) return;
    const std::string dir = fi.fFilename;

    RESTInfo << "TRestBrowser: opening " << dir << RESTendl;

    OpenFile(dir);
}

void TRestBrowser::ExitAction() { gSystem->Exit(0); }
