/// \class TRestEventViewer
/// Generic event viewer: draws the current event (TRestEvent::DrawEvent with the plot option of
/// the browser) in a canvas embedded in TRestBrowser.
///
/// Derived viewers (e.g. 3D viewers based on TRestEveEventViewer) override AddEvent and Plot. They are
/// created by TRestBrowser from their class name (ROOT dictionary) or given to it already created.

//______________________________________________________________________________
//______________________________________________________________________________
//______________________________________________________________________________
//
//
//             RESTSoft : Software for Rare Event Searches with TPCs
//
//             TRestEventViewer.cxx
//
//             Generic event viewer
//
//             jul 2015:   First concept
//                 J. Galan
//		nov 2015: Generic class for event visualization
//		    JuanAn Garcia
//
//_______________________________________________________________________________

#include "TRestEventViewer.h"

#include <TBrowser.h>
#include <TCanvas.h>
#include <TPad.h>

#include "TRestEvent.h"

using namespace std;

TRestEventViewer::TRestEventViewer() {
    // TRestEventViewer default constructor
    // Initialize();
    fPad = nullptr;
    fCanvas = nullptr;
}

TRestEventViewer::~TRestEventViewer() {
    // TRestEventViewer destructor
    // DeleteCurrentEvent(  );
}

void TRestEventViewer::Initialize() {
    fPad = nullptr;

    if (fCanvas != nullptr) delete fCanvas;
    // A name per viewer: ROOT deletes a canvas with the same name, which would leave the fCanvas of another
    // viewer dangling
    static int viewers = 0;
    fCanvas = new TCanvas(("EventViewer_" + std::to_string(viewers++)).c_str(), "Event Viewer");

    fCanvas->SetWindowPosition(350, 10);
}

void TRestEventViewer::Embed(TBrowser* b) {
    if (b != nullptr) b->StartEmbedding(1, -1);

    Initialize();

    if (b != nullptr) b->StopEmbedding();
}

void TRestEventViewer::AddEvent(TRestEvent* ev) { fEvent = ev; }

void TRestEventViewer::ClearCanvasSelection() {
    if (fCanvas == nullptr) return;
    fCanvas->SetSelected(nullptr);
    fCanvas->SetClickSelected(nullptr);
    fCanvas->SetSelectedPad(nullptr);
    fCanvas->SetClickSelectedPad(nullptr);
}

void TRestEventViewer::Plot(const char* option) {
    ClearCanvasSelection();
    // The pad is the one of the event (DrawEvent), owned by it: the viewer does not create nor delete it
    if (fEvent != nullptr) {
        fPad = fEvent->DrawEvent(option);
        fCanvas->cd();
        if (fPad != nullptr) {
            fPad->Draw();
            fPad->Update();
        }
        fCanvas->Update();
    } else {
        // Without event the pad of the previous one may be deleted: only the canvas is cleared
        fPad = nullptr;
        fCanvas->cd();
        fCanvas->Clear();
        fCanvas->Update();
    }
}

void TRestEventViewer::DeleteCurrentEvent() {
    // The event is not owned (usually the event of the TRestRun of the browser): it is only forgotten, as
    // the pad drawn by it (owned by the event)
    fEvent = nullptr;
    fPad = nullptr;
}
