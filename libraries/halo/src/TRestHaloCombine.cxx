#include "TRestHaloCombine.h"

#include <cmath>
#include <stdexcept>
#include <string>

void TRestHaloCombine::AddEvent(const TRestHaloEvent& event) {
    const size_t n = event.GetNumberOfBins();
    const std::string which = "TRestHaloCombine::AddEvent: the event " + std::to_string(event.GetID());
    if (n < 2) throw std::invalid_argument(which + " has fewer than 2 bins");
    if (!event.HasUncertainties()) throw std::invalid_argument(which + " has no uncertainties");
    const auto& values = event.GetValues();
    const auto& uncertainties = event.GetUncertainties();
    for (size_t i = 0; i < n; i++) {
        if (!(uncertainties[i] > 0) || !std::isfinite(uncertainties[i]) || !std::isfinite(values[i])) {
            throw std::invalid_argument(which + " has a value not finite or an uncertainty not positive" +
                                        " in the bin " + std::to_string(i));
        }
    }

    // The bin of the accumulated grid where the event starts
    long offset = 0;
    if (fNumberOfEvents == 0) {
        fStartFrequency = event.GetStartFrequency();
        fFrequencyStep = event.GetFrequencyStep();
        fUnit = event.GetUnit();
        fWeightedSum.assign(n, 0);
        fWeightSum.assign(n, 0);
    } else {
        if (event.GetUnit() != fUnit) {
            throw std::invalid_argument(which + " is in " + event.GetUnitName() + ", the others in " +
                                        TRestHaloEvent::UnitName(fUnit));
        }
        if (std::abs(event.GetFrequencyStep() - fFrequencyStep) > 1e-6 * fFrequencyStep) {
            throw std::invalid_argument(which + " has another frequency step");
        }
        const double position = (event.GetStartFrequency() - fStartFrequency) / fFrequencyStep;
        offset = std::lround(position);
        if (std::abs(position - offset) > 1e-3) {
            throw std::invalid_argument(which +
                                        " is not on the frequency grid of the others (start shifted " +
                                        std::to_string(position - offset) + " steps)");
        }
        // Grid extended before and after
        if (offset < 0) {
            fWeightedSum.insert(fWeightedSum.begin(), -offset, 0);
            fWeightSum.insert(fWeightSum.begin(), -offset, 0);
            fStartFrequency += offset * fFrequencyStep;
            offset = 0;
        }
        const size_t end = static_cast<size_t>(offset) + n;
        if (end > fWeightSum.size()) {
            fWeightedSum.resize(end, 0);
            fWeightSum.resize(end, 0);
        }
    }

    const size_t first = static_cast<size_t>(offset);
    for (size_t i = 0; i < n; i++) {
        const double weight = 1 / (uncertainties[i] * uncertainties[i]);
        fWeightedSum[first + i] += values[i] * weight;
        fWeightSum[first + i] += weight;
    }
    fNumberOfEvents++;
}

TRestHaloEvent TRestHaloCombine::Combine() const {
    if (fNumberOfEvents < 2) {
        throw std::runtime_error("TRestHaloCombine::Combine: at least 2 spectra are needed, " +
                                 std::to_string(fNumberOfEvents) + " added");
    }
    std::vector<double> values(fWeightSum.size()), uncertainties(fWeightSum.size());
    for (size_t i = 0; i < fWeightSum.size(); i++) {
        if (fWeightSum[i] <= 0) {
            throw std::runtime_error("TRestHaloCombine::Combine: no spectrum covers the bin at " +
                                     std::to_string(fStartFrequency + i * fFrequencyStep) + " MHz");
        }
        values[i] = fWeightedSum[i] / fWeightSum[i];
        uncertainties[i] = 1 / std::sqrt(fWeightSum[i]);
    }
    TRestHaloEvent combined;
    combined.SetSpectrum(fStartFrequency, fFrequencyStep, values, fUnit, uncertainties);
    return combined;
}

void TRestHaloCombine::Clear() {
    fStartFrequency = 0;
    fFrequencyStep = 0;
    fUnit = TRestHaloEvent::W;
    fWeightedSum.clear();
    fWeightSum.clear();
    fNumberOfEvents = 0;
}
