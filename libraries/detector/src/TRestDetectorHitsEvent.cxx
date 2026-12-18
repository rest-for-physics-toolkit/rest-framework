#include "TRestDetectorHitsEvent.h"

#include "TPad.h"
#include "TRestSystemOfUnits.h"
#include "TRestTools.h"

namespace {
const bool kRegistered = []() {
    EventRegistry::Instance().Register("TRestDetectorHitsEvent",
                                       []() { return std::make_unique<TRestDetectorHitsEvent>(); });
    return true;
}();
}  // namespace

void TRestDetectorHitsEvent::AddHit(double x, double y, double z, double en, double t, REST_HitType type,
                                    int particleID) {
    fHitsData.push_back(x, y, z, t, en, (int)type);
    fParticleIDs.push_back(particleID);
    RebuildHitsView();
}

void TRestDetectorHitsEvent::AddHit(const XYZVector& position, double energy, double time, REST_HitType type,
                                    int particleID) {
    AddHit(position.X(), position.Y(), position.Z(), energy, time, type, particleID);
}

void TRestDetectorHitsEvent::Sort(std::function<bool(int, int)> compareCondition) {
    const int n = static_cast<int>(GetNumberOfHits());
    if (n < 2) return;
    const auto order = TRestHitsUtils::BuildSortOrder(
        n, compareCondition, [this](int a, int b) { return GetEnergy(a) > GetEnergy(b); });
    TRestHitsUtils::ApplyPermutation(order, 0, fHitsData.x, fHitsData.y, fHitsData.z, fHitsData.time,
                                     fHitsData.energy, fHitsData.type, fParticleIDs);
    RebuildHitsView();
}

TRestHits* TRestDetectorHitsEvent::CopyHitsOfType(REST_HitType type, TRestHitsData& data, TRestHits& view) {
    data.clear();
    for (unsigned int i = 0; i < GetNumberOfHits(); i++) {
        if (GetType(i) == type) {
            data.x.push_back((float)GetX(i));
            data.y.push_back((float)GetY(i));
            data.z.push_back((float)GetZ(i));
            data.time.push_back(GetTime(i));
            data.energy.push_back((float)GetEnergy(i));
            data.type.push_back((int)type);
        }
    }
    view = TRestHits(&data, 0, (int)data.x.size());
    return &view;
}

TRestHits* TRestDetectorHitsEvent::GetXZHits() {
    return CopyHitsOfType(REST_HitType::XZ, fXZData, fXZHitsView);
}

TRestHits* TRestDetectorHitsEvent::GetYZHits() {
    return CopyHitsOfType(REST_HitType::YZ, fYZData, fYZHitsView);
}

TRestHits* TRestDetectorHitsEvent::GetXYZHits() {
    return CopyHitsOfType(REST_HitType::XYZ, fXYZData, fXYZHitsView);
}

void TRestDetectorHitsEvent::PrintDetectorHitsEvent(int nHits) const {
    TRestEvent::PrintEvent();

    std::cout << "Total energy : " << GetTotalEnergy() << std::endl;
    std::cout << "Mean position : ( " << REST_Units::FormatAs(GetMeanPosition(), REST_Units::Length)
              << std::endl;
    std::cout << "Number of hits : " << GetNumberOfHits() << std::endl;
    if (nHits != -1) {
        std::cout << "+++++++++++++++++++++++" << std::endl;
        std::cout << "Printing " << nHits << "out of  " << GetNumberOfHits() << " hits" << std::endl;
    }

    fHits.PrintHits(nHits);
}

TPad* TRestDetectorHitsEvent::DrawEvent(const std::string& option) const {
    std::vector<std::string> options;
    for (const auto& opt : TRestTools::Split(option, ':')) {
        if (opt == "print") {
            PrintEvent();
        } else if (!opt.empty()) {
            options.push_back(opt);
        }
    }
    if (options.empty()) options.push_back("hist(Cont1,col)");

    if (GetNumberOfHits() == 0) {
        std::cout << "Empty event " << std::endl;
        return nullptr;
    }

    TVirtualPad* safePad = gPad;

    delete fPad;
    fPad = new TPad(Form("pad_hits_event_%d", GetID()), "REST Detector Hits Viewer", 0, 0, 1, 1);
    fPad->Divide(1, options.size());
    fPad->Draw();

    for (size_t i = 0; i < options.size(); i++) {
        // name(rootOption)[pitch]
        const auto [name, histOption, pitch] = ParseDrawOption(options[i]);

        TVirtualPad* optionPad = fPad->cd(i + 1);
        if (name == "graph") {
            fHits.DrawGraphs(optionPad, Form("Event ID %d", GetID()));
        } else if (name == "hist" || name == "markers") {
            fHits.DrawHistograms(optionPad, histOption, pitch, name == "markers");
        } else {
            std::cout << "TRestDetectorHitsEvent::DrawEvent: unknown option '" << options[i] << "'"
                      << std::endl;
        }
    }

    fPad->Modified();
    if (safePad) safePad->cd();
    return fPad;
}
