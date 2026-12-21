#include "TRestHaloEvent.h"

#include <TGraphErrors.h>
#include <TPad.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

#include "TRestLogManager.h"
#include "TRestTools.h"

// ---------------------------------------------------------------------------
// Self-registration in EventRegistry (no macro)
// ---------------------------------------------------------------------------
namespace {
const bool kRegistered = []() {
    EventRegistry::Instance().Register("TRestHaloEvent", []() { return std::make_unique<TRestHaloEvent>(); });
    return true;
}();
}  // namespace

TRestHaloEvent::TRestHaloEvent(const TRestHaloEvent& other)
    : TRestEvent(other),
      fStartFrequency(other.fStartFrequency),
      fFrequencyStep(other.fFrequencyStep),
      fValues(other.fValues),
      fUncertainties(other.fUncertainties),
      fUnit(other.fUnit) {}

TRestHaloEvent& TRestHaloEvent::operator=(const TRestHaloEvent& other) {
    if (this != &other) {
        TRestEvent::operator=(other);
        fStartFrequency = other.fStartFrequency;
        fFrequencyStep = other.fFrequencyStep;
        fValues = other.fValues;
        fUncertainties = other.fUncertainties;
        fUnit = other.fUnit;
    }
    return *this;
}

void TRestHaloEvent::Initialize() {
    TRestEvent::Initialize();
    fStartFrequency = 0;
    fFrequencyStep = 0;
    fValues.clear();
    fUncertainties.clear();
    fUnit = W;
}

void TRestHaloEvent::CreateBranches(TTree* tree) {
    TRestEvent::CreateBranches(tree);
    tree->Branch("fHaloStartFrequency", &fStartFrequency, "fHaloStartFrequency/D");
    tree->Branch("fHaloFrequencyStep", &fFrequencyStep, "fHaloFrequencyStep/D");
    tree->Branch("fHaloValues", &fValues);
    tree->Branch("fHaloUncertainties", &fUncertainties);
    tree->Branch("fHaloUnit", &fUnit, "fHaloUnit/I");
}

void TRestHaloEvent::SetBranchAddresses(TTree* tree) {
    TRestEvent::SetBranchAddresses(tree);
    fPtrValues = &fValues;
    fPtrUncertainties = &fUncertainties;
    BindBranch(tree, "fHaloStartFrequency", &fStartFrequency);
    BindBranch(tree, "fHaloFrequencyStep", &fFrequencyStep);
    BindBranch(tree, "fHaloValues", &fPtrValues);
    BindBranch(tree, "fHaloUncertainties", &fPtrUncertainties);
    BindBranch(tree, "fHaloUnit", &fUnit);
}

void TRestHaloEvent::CopyFrom(const TRestEvent* other) {
    TRestEvent::CopyFrom(other);
    const auto* source = dynamic_cast<const TRestHaloEvent*>(other);
    if (!source) return;
    fStartFrequency = source->fStartFrequency;
    fFrequencyStep = source->fFrequencyStep;
    fValues = source->fValues;
    fUncertainties = source->fUncertainties;
    fUnit = source->fUnit;
}

void TRestHaloEvent::MoveFrom(TRestEvent* other) {
    TRestEvent::MoveFrom(other);
    auto* source = dynamic_cast<TRestHaloEvent*>(other);
    if (!source) return;
    fStartFrequency = source->fStartFrequency;
    fFrequencyStep = source->fFrequencyStep;
    fValues = std::move(source->fValues);
    fUncertainties = std::move(source->fUncertainties);
    fUnit = source->fUnit;
    source->fValues.clear();
    source->fUncertainties.clear();
}

void TRestHaloEvent::SetSpectrum(double startFrequency, double frequencyStep,
                                 const std::vector<double>& values, EValueUnit unit,
                                 const std::vector<double>& uncertainties) {
    if (values.size() > 1 && !(frequencyStep > 0)) {
        throw std::invalid_argument("TRestHaloEvent::SetSpectrum: the frequency step must be positive");
    }
    if (!uncertainties.empty() && uncertainties.size() != values.size()) {
        throw std::invalid_argument("TRestHaloEvent::SetSpectrum: " + std::to_string(uncertainties.size()) +
                                    " uncertainties for " + std::to_string(values.size()) + " values");
    }
    fStartFrequency = startFrequency;
    fFrequencyStep = frequencyStep;
    fValues = values;
    fUncertainties = uncertainties;
    fUnit = unit;
}

void TRestHaloEvent::SetUncertainties(const std::vector<double>& uncertainties) {
    if (!uncertainties.empty() && uncertainties.size() != fValues.size()) {
        throw std::invalid_argument(
            "TRestHaloEvent::SetUncertainties: " + std::to_string(uncertainties.size()) +
            " uncertainties for " + std::to_string(fValues.size()) + " bins");
    }
    fUncertainties = uncertainties;
}

void TRestHaloEvent::SetStdDevUncertainties() {
    const size_t n = fValues.size();
    if (n == 0) {
        fUncertainties.clear();
        return;
    }
    double sigma = 0;
    if (n > 1) {
        double mean = 0;
        for (const double value : fValues) mean += value;
        mean /= n;
        double sum2 = 0;
        for (const double value : fValues) sum2 += (value - mean) * (value - mean);
        sigma = std::sqrt(sum2 / (n - 1));
    }
    fUncertainties.assign(n, sigma);
}

void TRestHaloEvent::Crop(size_t first, size_t count) {
    const size_t n = fValues.size();
    if (first >= n) {
        fStartFrequency = GetFrequency(first);
        fValues.clear();
        fUncertainties.clear();
        return;
    }
    const size_t last = std::min(n, first + count);  // excluded
    fStartFrequency = GetFrequency(first);
    fValues = std::vector<double>(fValues.begin() + first, fValues.begin() + last);
    if (!fUncertainties.empty()) {
        fUncertainties = std::vector<double>(fUncertainties.begin() + first, fUncertainties.begin() + last);
    }
}

void TRestHaloEvent::ConvertTo(EValueUnit unit, double impedance) {
    if (unit == GetUnit()) return;
    if (!(impedance > 0)) {
        throw std::invalid_argument("TRestHaloEvent::ConvertTo: the impedance must be positive");
    }
    for (size_t i = 0; i < fValues.size(); i++) {
        const double value = fValues[i];
        if (unit == W) {
            // P = V^2 / R, sigma_P = 2 V sigma_V / R
            fValues[i] = VoltsToWatts(value, impedance);
            if (!fUncertainties.empty())
                fUncertainties[i] = 2 * std::abs(value) * fUncertainties[i] / impedance;
        } else {
            // V = sqrt(P R), sigma_V = R sigma_P / (2 V)
            const double volts = WattsToVolts(value, impedance);
            fValues[i] = volts;
            if (!fUncertainties.empty()) {
                // At V = 0 the derivative diverges: the voltage whose power is sigma_P
                fUncertainties[i] = volts > 0 ? impedance * fUncertainties[i] / (2 * volts)
                                              : std::sqrt(fUncertainties[i] * impedance);
            }
        }
    }
    fUnit = unit;
}

double TRestHaloEvent::GetEndFrequency() const {
    return fValues.empty() ? fStartFrequency : GetFrequency(fValues.size() - 1);
}

std::vector<double> TRestHaloEvent::GetFrequencies() const {
    std::vector<double> frequencies(fValues.size());
    for (size_t i = 0; i < frequencies.size(); i++) frequencies[i] = GetFrequency(i);
    return frequencies;
}

long TRestHaloEvent::GetBin(double frequency) const {
    if (fValues.empty()) return -1;
    if (fValues.size() == 1) return frequency == fStartFrequency ? 0 : -1;
    const double position = (frequency - fStartFrequency) / fFrequencyStep;
    const long bin = std::lround(position);
    if (bin < 0 || bin >= static_cast<long>(fValues.size())) return -1;
    return bin;
}

double TRestHaloEvent::GetValueAtFrequency(double frequency) const {
    const long bin = GetBin(frequency);
    return bin < 0 ? std::numeric_limits<double>::quiet_NaN() : fValues[bin];
}

double TRestHaloEvent::GetValueAtFrequency(double frequency, EValueUnit unit, double impedance) const {
    const double value = GetValueAtFrequency(frequency);
    if (std::isnan(value) || unit == GetUnit()) return value;
    if (!(impedance > 0)) {
        throw std::invalid_argument("TRestHaloEvent::GetValueAtFrequency: the impedance must be positive");
    }
    return unit == W ? VoltsToWatts(value, impedance) : WattsToVolts(value, impedance);
}

double TRestHaloEvent::WattsToVolts(double watts, double impedance) {
    return watts > 0 ? std::sqrt(watts * impedance) : 0;
}

TRestHaloEvent::EValueUnit TRestHaloEvent::UnitFromName(const std::string& name) {
    if (name == "V_RMS") return V_RMS;
    if (name == "W") return W;
    throw std::invalid_argument("TRestHaloEvent: unknown unit '" + name + "' (V_RMS or W)");
}

void TRestHaloEvent::PrintEvent() const {
    TRestEvent::PrintEvent();
    RESTLog << "  Bins: " << GetNumberOfBins() << ", from " << fStartFrequency << " MHz to "
            << GetEndFrequency() << " MHz, step " << fFrequencyStep * 1e6 << " Hz" << RESTendl;
    RESTLog << "  Unit: " << GetUnitName() << (HasUncertainties() ? ", with" : ", without")
            << " uncertainties" << RESTendl;
}

TPad* TRestHaloEvent::DrawEvent(const std::string& option) const {
    if (fValues.empty()) {
        std::cout << "Empty event " << std::endl;
        return nullptr;
    }

    if (fPad == nullptr) {
        const std::string padName = "pad_event_" + std::to_string(GetID());
        fPad = new TPad(padName.c_str(), "REST Event Viewer", 0, 0, 1, 1);
    }
    TVirtualPad* safePad = gPad;
    fPad->cd();
    fPad->Clear();
    SetPadMargins(fPad);
    fPad->SetLogy(TRestTools::ToLower(option).find("logy") != std::string::npos);

    // Only the finite values (a NaN or an infinite value would spoil the axes)
    std::vector<double> x, y, ey;
    for (size_t i = 0; i < fValues.size(); i++) {
        if (!std::isfinite(fValues[i])) continue;
        x.push_back(GetFrequency(i));
        y.push_back(fValues[i]);
        ey.push_back(HasUncertainties() ? fUncertainties[i] : 0);
    }
    if (x.empty()) {
        if (safePad) safePad->cd();
        return fPad;
    }
    auto* graph = new TGraphErrors(static_cast<int>(x.size()), x.data(), y.data(), nullptr,
                                   HasUncertainties() ? ey.data() : nullptr);
    const std::string title = "Event ID " + std::to_string(GetID()) +
                              (GetSubEventTag().empty() ? "" : " (" + GetSubEventTag() + ")");
    graph->SetTitle(title.c_str());
    const std::string yTitle = GetUnit() == W ? "Power (W)" : "Amplitude (V_{RMS})";
    DrawOwned(graph, "AL", "Frequency (MHz)", yTitle.c_str());
    fPad->Modified();

    if (safePad) safePad->cd();
    return fPad;
}
