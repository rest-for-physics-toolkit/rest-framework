#include "TRestDetectorSignalEvent.h"

#include <iostream>

#include "TGraph.h"

// ---------------------------------------------------------------------------
// Self-registration in EventRegistry (no macro)
// ---------------------------------------------------------------------------
namespace {
const bool kRegistered = []() {
    EventRegistry::Instance().Register("TRestDetectorSignalEvent",
                                       []() { return std::make_unique<TRestDetectorSignalEvent>(); });
    return true;
}();
}  // namespace

int TRestDetectorSignal::GetTimeIndex(double t) const {
    int start = fData->offsets[fSignalIdx];
    int nPoints = GetNPoints();

    for (int n = 0; n < nPoints; n++) {
        if (t == fData->allSignalsTime[start + n]) {
            return n;
        }
    }
    return -1;
}

void TRestDetectorSignal::Sort() {
    int start = fData->offsets[fSignalIdx];
    int nPoints = GetNPoints();
    if (nPoints <= 1) return;

    std::vector<int> indices(nPoints);
    std::iota(indices.begin(), indices.end(), 0);

    std::stable_sort(indices.begin(), indices.end(), [this, start](int a, int b) {
        return fData->allSignalsTime[start + a] < fData->allSignalsTime[start + b];
    });

    bool alreadySorted = true;
    for (int i = 0; i < nPoints; ++i) {
        if (indices[i] != i) {
            alreadySorted = false;
            break;
        }
    }
    if (alreadySorted) return;

    std::vector<double> sortedTime(nPoints);
    std::vector<double> sortedCharge(nPoints);

    for (int i = 0; i < nPoints; ++i) {
        sortedTime[i] = fData->allSignalsTime[start + indices[i]];
        sortedCharge[i] = fData->allSignalsCharge[start + indices[i]];
    }

    std::copy(sortedTime.begin(), sortedTime.end(), fData->allSignalsTime.begin() + start);
    std::copy(sortedCharge.begin(), sortedCharge.end(), fData->allSignalsCharge.begin() + start);
}

void TRestDetectorSignal::AddOffset(double offset) {
    int start = fData->offsets[fSignalIdx];
    int nPoints = GetNPoints();

    for (int i = 0; i < nPoints; i++) {
        fData->allSignalsCharge[start + i] += offset;
    }
}

void TRestDetectorSignal::MultiplySignalBy(double factor) {
    int start = fData->offsets[fSignalIdx];
    int nPoints = GetNPoints();

    for (int i = 0; i < nPoints; i++) {
        fData->allSignalsCharge[start + i] *= factor;
    }
}

void TRestDetectorSignal::SignalAddition(const TRestDetectorSignal* inSignal) {
    if (this->GetNPoints() != inSignal->GetNPoints()) {
        RESTError << "ERROR : I cannot add two signals with different number of points" << RESTendl;
        return;
    }

    int start = fData->offsets[fSignalIdx];
    int inStart = inSignal->fData->offsets[inSignal->fSignalIdx];
    int nPoints = GetNPoints();
    int badallSignalsTimes = 0;

    for (int i = 0; i < nPoints; i++) {
        if (fData->allSignalsTime[start + i] != inSignal->fData->allSignalsTime[inStart + i]) {
            RESTDebug << "TRestDetectorSignal::SignalAddition: time " << fData->allSignalsTime[start + i]
                      << " != " << inSignal->fData->allSignalsTime[inStart + i] << RESTendl;
            badallSignalsTimes++;
        }
    }

    if (badallSignalsTimes) {
        RESTError << "TRestDetectorSignal::SignalAddition: the times of the signals must be the same ("
                  << badallSignalsTimes << " differ), not added" << RESTendl;
        return;
    }

    for (int i = 0; i < nPoints; i++) {
        fData->allSignalsCharge[start + i] += inSignal->fData->allSignalsCharge[inStart + i];
    }
}

TPad* TRestDetectorSignalEvent::DrawEvent(const std::string& option) const {
    const int nSignals = static_cast<int>(fSignalData.signalIDs.size());
    if (nSignals == 0) {
        std::cout << "Empty event " << std::endl;
        return nullptr;
    }

    if (fPad == nullptr) {
        const std::string padName = "pad_detector_event_" + std::to_string(GetID());
        fPad = new TPad(padName.c_str(), "REST Detector Signal Viewer", 0, 0, 1, 1);
    }

    TVirtualPad* safePad = gPad;

    fPad->cd();
    fPad->Clear();

    std::string optStr = option;
    const int group = TakeGroupOption(optStr);
    std::vector<std::pair<int, TGraph*>> graphs;
    for (int n = 0; n < nSignals; ++n) {
        const auto& signal = GetSignal(n);
        auto* graph = static_cast<TGraph*>(signal.GetGraph().Clone());
        graph->SetLineWidth(1);
        graphs.emplace_back(signal.GetSignalID(), graph);
    }
    DrawSignals(graphs, group, "Event ID " + std::to_string(GetID()), ";Time;Amplitude / Charge");

    fPad->Modified();

    if (safePad) safePad->cd();

    return fPad;
}

void TRestDetectorSignalEvent::PrintEvent() const {
    TRestEvent::PrintEvent();
    RESTLog << "  Signals: " << GetNumberOfSignals() << RESTendl;

    for (int i = 0; i < GetNumberOfSignals(); ++i) {
        TRestDetectorSignal sig = GetSignal(i);

        RESTLog << " SignalID " << sig.GetSignalID() << " (nPoints=" << sig.GetNPoints() << "): ";

        auto points = sig.GetPointsVector();
        for (const auto& [t, a] : points) {
            RESTLog << t << " " << a << RESTendl;
        }
        RESTLog << RESTendl;
    }
}
