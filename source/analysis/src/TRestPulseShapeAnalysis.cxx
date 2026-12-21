/// TRestPulseShapeAnalysis: pulse features (derivative, points over threshold, integrals, graphs, peaks,
/// maxima, rise time and slopes). The baseline, the fits and the noise and shaping are in
/// TRestPulseShapeAnalysisBaseline.cxx, TRestPulseShapeAnalysisFits.cxx and TRestPulseShapeAnalysisNoise.cxx

#include "TRestPulseShapeAnalysis.h"

#include <TMath.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <stdexcept>

///////////////////////////////////////////////
/// \brief Return derivative of a vector of data
/// points
///
template <typename T>
std::vector<float> TRestPulseShapeAnalysis::GetDerivative(const std::vector<T>& signal) {
    std::vector<float> derivative(signal.size() > 1 ? signal.size() - 1 : 0, 0);
    if (signal.size() < 2) return derivative;

    for (size_t i = 0; i + 1 < signal.size(); i++) {
        derivative[i] = signal[i + 1] - signal[i];
    }

    return derivative;
}

template std::vector<float> TRestPulseShapeAnalysis::GetDerivative(const std::vector<float>& signal);
template std::vector<float> TRestPulseShapeAnalysis::GetDerivative(const std::vector<short>& signal);

///////////////////////////////////////////////
/// \brief It returns a vector of the data points
/// that are found over threshold.
/// The parameters provided to this method are
/// used to identify those points.
///
/// \param thrPar A std::pair defining two parameters: *pointThreshold* and
/// *signalThreshold*. Both numbers
/// define the number of sigmas over the baseline fluctuation, stored in
/// baseLineSigma. The first parameter,
/// *pointThreshold*, serves to identify if a single point is over threshold by
/// satisfying the condition that
/// is above the baseline by the number of sigmas given in *pointThreshold*.
/// Once a certain number of
/// consecutive points have been identified, the parameter *signalThreshold*
/// will serve to reject the signals
/// (consecutive points over threshold) that their standard deviation is lower
/// that *signalThreshold* times
/// the baseline fluctuation.
///
/// \param nPointsOver Only data points with at least *nPointsOver* consecutive
/// points will be considered.
///
/// \param nPointsFlat It will serve to terminate the points over threshold
/// identification in signals where
/// we find an overshoot, being the baseline not returning to zero (or its
/// original value) at the signal tail.
///
/// \param baseLineSigma value of the baseline fluctuation calculated beforehand
///

template <typename T>
std::vector<std::pair<int, float>> TRestPulseShapeAnalysis::GetPointsOverThreshold(
    const std::vector<T>& signal, std::pair<int, int>& range, const std::pair<double, double>& thrPar,
    int nPointsOver, int nPointsFlat, double baseLineSigma) {
    if (signal.empty()) return {};

    if (range.first < 0) range.first = 0;
    if (range.second <= 0 || range.second > (int)signal.size()) range.second = signal.size();

    const int start = std::max(0, (int)range.first);
    const int stop = std::min((int)signal.size(), (int)range.second);
    if (start >= stop) return {};

    std::vector<std::pair<int, float>> pointsOverThreshold;

    double pointTh = thrPar.first;
    double signalTh = thrPar.second;

    double threshold = pointTh * baseLineSigma;

    for (int i = start; i < stop; i++) {
        // Filling a pulse with consecutive points that are over threshold
        if (signal[i] > threshold) {
            int pos = i;
            std::vector<double> pulse;
            pulse.push_back(signal[i]);
            i++;

            // If the pulse ends in a flat end above the threshold, the parameter
            // nPointsFlat will serve to artificially end the pulse.
            // If nPointsFlat is big enough, this parameter will not affect the
            // decision to cut this anomalous behaviour. And all points over threshold
            // will be added to the pulse vector.
            int flatN = 0;
            while (i < stop && signal[i] > threshold) {
                if (TMath::Abs(signal[i] - signal[i - 1]) > threshold) {
                    flatN = 0;
                } else {
                    flatN++;
                }

                if (flatN < nPointsFlat) {
                    pulse.push_back(signal[i]);
                    i++;
                } else {
                    break;
                }
            }

            if (pulse.size() >= (unsigned int)nPointsOver) {
                double mean = std::accumulate(pulse.begin(), pulse.end(), 0.0) / pulse.size();
                double sq_sum = std::inner_product(pulse.begin(), pulse.end(), pulse.begin(), 0.0);
                double stdev = std::sqrt(sq_sum / pulse.size() - mean * mean);

                if (stdev > signalTh * baseLineSigma)
                    for (unsigned int j = 0; j < pulse.size(); j++)
                        pointsOverThreshold.push_back(std::make_pair(pos + j, pulse[j]));
            }
        }
    }

    return pointsOverThreshold;
}
template std::vector<std::pair<int, float>> TRestPulseShapeAnalysis::GetPointsOverThreshold<short>(
    const std::vector<short>& signal, std::pair<int, int>& range, const std::pair<double, double>& thrPar,
    int nPointsOver, int nPointsFlat, double baseLineSigma);
template std::vector<std::pair<int, float>> TRestPulseShapeAnalysis::GetPointsOverThreshold<float>(
    const std::vector<float>& signal, std::pair<int, int>& range, const std::pair<double, double>& thrPar,
    int nPointsOver, int nPointsFlat, double baseLineSigma);

///////////////////////////////////////////////
/// \brief It returns the integral of the signal in the
/// range passed as argument
///
template <typename T>
double TRestPulseShapeAnalysis::GetIntegral(const std::vector<T>& signal, int startBin, int endBin) {
    double sum = 0;
    for (int i = startBin; i < endBin; i++)
        if (i >= 0 && i < (int)signal.size()) sum += signal[i];

    return sum;
}
template double TRestPulseShapeAnalysis::GetIntegral(const std::vector<short>& signal, int startBin,
                                                     int endBin);
template double TRestPulseShapeAnalysis::GetIntegral(const std::vector<float>& signal, int startBin,
                                                     int endBin);

template <typename T>
TGraph TRestPulseShapeAnalysis::GetGraph(const std::vector<T>& signal, const std::string& title) {
    size_t nPoints = signal.size();
    if (nPoints <= 0) return TGraph();  // return empty TGraph

    TGraph graph(nPoints);

    for (size_t i = 0; i < nPoints; ++i) {
        graph.SetPoint(i, i, signal[i]);
    }
    graph.SetTitle(title.c_str());
    return graph;
}

template TGraph TRestPulseShapeAnalysis::GetGraph<short>(const std::vector<short>& signal,
                                                         const std::string& title);
template TGraph TRestPulseShapeAnalysis::GetGraph<float>(const std::vector<float>& signal,
                                                         const std::string& title);

template <typename T, typename U>
TGraph TRestPulseShapeAnalysis::GetGraphPair(const std::vector<std::pair<T, U>>& points,
                                             const std::string& title) {
    size_t nPoints = points.size();
    if (nPoints <= 0) return TGraph();  // return empty TGraph

    TGraph graph(nPoints);

    for (size_t i = 0; i < nPoints; ++i) {
        graph.SetPoint(i, points[i].first, points[i].second);
    }
    graph.SetTitle(title.c_str());
    return graph;
}

template TGraph TRestPulseShapeAnalysis::GetGraphPair<int, float>(
    const std::vector<std::pair<int, float>>& points, const std::string& title);

template TGraph TRestPulseShapeAnalysis::GetGraphPair<float, float>(
    const std::vector<std::pair<float, float>>& points, const std::string& title);

template TGraph TRestPulseShapeAnalysis::GetGraphPair<double, double>(
    const std::vector<std::pair<double, double>>& points, const std::string& title);

///////////////////////////////////////////////
/// \brief It returns the width of the pulses
/// as the number of bins between the half of the
/// maximum
///
template <typename T>
double TRestPulseShapeAnalysis::GetMaxPeakWidth(const std::vector<T>& signal) {
    if (signal.empty()) return 0;

    int maxIndex = GetMaxBin(signal);
    double maxValue = signal[maxIndex];

    const int signalSize = signal.size();

    int rightIndex = maxIndex;
    while (rightIndex + 1 < signalSize && signal[rightIndex] > maxValue / 2.) {
        rightIndex++;
    }

    int leftIndex = maxIndex;
    while (leftIndex - 1 >= 0 && signal[leftIndex] > maxValue / 2.) {
        leftIndex--;
    }

    return rightIndex - leftIndex;
}
template double TRestPulseShapeAnalysis::GetMaxPeakWidth(const std::vector<short>& signal);
template double TRestPulseShapeAnalysis::GetMaxPeakWidth(const std::vector<float>& signal);

///////////////////////////////////////////////
/// \brief It returns the (time, amplitude) of all
/// the peaks found in the signal, see the header
/// for the definition of peak
///
std::vector<std::pair<double, double>> TRestPulseShapeAnalysis::GetPeaks(
    const std::vector<std::pair<double, double>>& points, double threshold, double distance, int halfWindow,
    int maxGreaterEqual, bool refineMaximum, int amplitudeHalfWindow) {
    std::vector<std::pair<double, double>> peaks;
    const int nPoints = points.size();
    if (nPoints == 0) return peaks;

    halfWindow = std::max(1, halfWindow);
    amplitudeHalfWindow = std::max(0, amplitudeHalfWindow);

    std::vector<double> values(nPoints);
    for (int i = 0; i < nPoints; i++) values[i] = points[i].second;
    const auto smoothed = GetMovingAverage(values, halfWindow);

    int lastPeak = -1;
    for (int i = halfWindow; i < nPoints - halfWindow; i++) {
        if (smoothed[i] <= threshold) continue;
        if (lastPeak >= 0 && points[i].first - points[lastPeak].first < distance) continue;

        int nGreaterEqual = 0;
        for (int j = i - halfWindow; j <= i + halfWindow && nGreaterEqual <= maxGreaterEqual; j++) {
            if (j != i && smoothed[i] <= smoothed[j]) nGreaterEqual++;
        }
        if (nGreaterEqual > maxGreaterEqual) continue;

        // On flat tops the candidate is at the left of the actual maximum
        int maxBin = i;
        for (int j = i + 1; refineMaximum && j < nPoints && points[j].first - points[i].first <= distance;
             j++) {
            if (smoothed[j] > smoothed[maxBin]) maxBin = j;
        }

        const int startBin = std::max(0, maxBin - amplitudeHalfWindow);
        const int endBin = std::min(nPoints - 1, maxBin + amplitudeHalfWindow);
        double amplitude = 0;
        for (int j = startBin; j <= endBin; j++) amplitude += points[j].second;
        amplitude /= endBin - startBin + 1;

        peaks.emplace_back(points[maxBin].first, amplitude);
        lastPeak = maxBin;
    }

    return peaks;
}

///////////////////////////////////////////////
/// \brief It averages the pulse inside the time window
/// passed as argument. It returns a vector of pairs
/// with the integrated window time and energy (charge).
/// The windows are [k * intWindow, (k + 1) * intWindow) for any integer k (also negative times).
/// Throws std::invalid_argument if intWindow is not positive.
///
std::vector<std::pair<double, double>> TRestPulseShapeAnalysis::GetIntWindow(TGraph& signal,
                                                                             double intWindow) {
    if (!(intWindow > 0) || !std::isfinite(intWindow)) {
        throw std::invalid_argument("GetIntWindow: the integration window must be positive (" +
                                    std::to_string(intWindow) + ")");
    }
    const int nPoints = signal.GetN();

    // long long: the times of delayed decays (up to ~1e13 us) over a short window overflow an int
    std::map<long long, std::pair<int, double>> windowMap;
    for (int j = 0; j < nPoints; j++) {
        const auto index = static_cast<long long>(std::floor(signal.GetPointX(j) / intWindow));
        auto it = windowMap.find(index);
        if (it != windowMap.end()) {
            it->second.first++;
            it->second.second += signal.GetPointY(j);
        } else {
            windowMap[index] = std::make_pair(1, signal.GetPointY(j));
        }
    }

    std::vector<std::pair<double, double>> result;

    for (const auto& [index, pair] : windowMap) {
        double hitTime = static_cast<double>(index) * intWindow + intWindow / 2.;
        double energy = pair.second / pair.first;
        result.push_back(std::make_pair(hitTime, energy));
    }

    return result;
}

/// \brief (time, value) of the minimum point; (-1, -1) for an empty graph
std::pair<double, double> TRestPulseShapeAnalysis::GetMin(TGraph& signal) {
    if (signal.GetN() == 0) return {-1, -1};
    int minBin = TMath::LocMin(signal.GetN(), signal.GetY());
    double minX = signal.GetX()[minBin];
    double minY = signal.GetY()[minBin];

    return std::pair<double, double>(minX, minY);
}

/// \brief (time, amplitude) of the maximum with an option of kMaxOptions (default onlyMax); (-1, -1) for an
/// empty graph (a failed fit gives the maximum point)
std::pair<double, double> TRestPulseShapeAnalysis::GetMax(TGraph& signal, std::string option) {
    if (option == "onlyMax") return GetMaxAmplitude(signal);
    if (option == "tripleMax") return GetTripleMaxIntegral(signal);
    if (option == "tripleMaxAverage") return GetTripleMaxAverage(signal);
    if (option == "gaussFit") return GetMaxGauss(signal);
    if (option == "landauFit") return GetMaxLandau(signal);
    if (option == "agetFit") return GetMaxAget(signal);

    // Default
    return GetMaxAmplitude(signal);
}

/// \brief (time, value) of the maximum point, also of the fits (GetMaxGauss, GetMaxLandau, GetMaxAget)
/// when they fail; (-1, -1) for an empty graph
std::pair<double, double> TRestPulseShapeAnalysis::GetMaxAmplitude(TGraph& signal) {
    if (signal.GetN() == 0) return {-1, -1};
    int maxBin = TMath::LocMax(signal.GetN(), signal.GetY());

    return std::pair<double, double>(signal.GetX()[maxBin], signal.GetY()[maxBin]);
}

///////////////////////////////////////////////
/// \brief It calculates the triple max over a TGraph
/// and returns an array of pairs with the time and
/// the energy of the maximum and the neighbouring
/// points(three points in total). The three are (-1, -1) for an empty graph.
///
std::array<std::pair<double, double>, 3> TRestPulseShapeAnalysis::GetTripleMax(TGraph& signal) {
    std::array<std::pair<double, double>, 3> tripleMax;
    if (signal.GetN() == 0) {
        tripleMax.fill({-1, -1});
        return tripleMax;
    }

    int maxBin = TMath::LocMax(signal.GetN(), signal.GetY());

    for (int i = 0; i < 3; i++) {
        int index = maxBin + i - 1;
        if (index >= 0 && index < signal.GetN()) {
            tripleMax[i] = std::make_pair(signal.GetPointX(index), signal.GetPointY(index));
        } else {
            tripleMax[i] = std::make_pair(signal.GetPointX(maxBin), signal.GetPointY(maxBin));
        }
    }

    return tripleMax;
}

///////////////////////////////////////////////
/// \brief It calculates the triple max average over
/// a TGraph and returns a std::pair with the average
/// time and energy (charge); (-1, -1) for an empty graph
///
std::pair<double, double> TRestPulseShapeAnalysis::GetTripleMaxAverage(TGraph& signal) {
    if (signal.GetN() == 0) return {-1, -1};
    auto tripleMax = TRestPulseShapeAnalysis::GetTripleMax(signal);
    double eAvg = 0;
    double hitTimeAvg = 0;
    for (const auto& [hitTime, energy] : tripleMax) {
        hitTimeAvg += hitTime * energy;
        eAvg += energy;
    }

    if (eAvg == 0) return std::pair<double, double>(0, 0);

    hitTimeAvg /= eAvg;
    eAvg /= 3.;

    return std::pair<double, double>(hitTimeAvg, eAvg);
}

///////////////////////////////////////////////
/// \brief It calculates the triple max integral over
/// a TGraph and returns the addition of the maximum plus
/// the neigbouring bins; (-1, -1) for an empty graph.
///
std::pair<double, double> TRestPulseShapeAnalysis::GetTripleMaxIntegral(TGraph& signal) {
    if (signal.GetN() == 0) return {-1, -1};
    auto tripleMax = TRestPulseShapeAnalysis::GetTripleMax(signal);
    double totEn = 0;
    double hitTimeAvg = 0;
    for (const auto& [hitTime, energy] : tripleMax) {
        hitTimeAvg += hitTime * energy;
        totEn += energy;
    }

    if (totEn == 0) return std::pair<double, double>(0, 0);

    hitTimeAvg /= totEn;

    return std::pair<double, double>(hitTimeAvg, totEn);
}

///////////////////////////////////////////////
/// \brief It returns the integral of the first positive
/// rise (risetime) over a vector of pairs, that should
/// correspond to the points over threshold for a given signal.
///
template <typename T>
double TRestPulseShapeAnalysis::GetSlopeIntegral(const std::vector<std::pair<T, float>>& signal) {
    double sum = 0;
    double pVal = 0;
    for (const auto& [index, val] : signal) {
        if (val - pVal < 0) {
            break;
        }
        sum += val;
        pVal = val;
    }
    /*    auto max = std::max_element(std::begin(signal), std::end(signal),
                                    [](const auto& p1, const auto& p2) { return p1.second < p2.second; });

        for (auto it = signal.begin(); it != max; ++it) sum += it->second;
    */
    return sum;
}
template double TRestPulseShapeAnalysis::GetSlopeIntegral(const std::vector<std::pair<int, float>>& signal);
template double TRestPulseShapeAnalysis::GetSlopeIntegral(const std::vector<std::pair<float, float>>& signal);

///////////////////////////////////////////////
/// \brief It returns the slope of the first positive
/// rise (risetime) over a vector of pairs, that should
/// correspond to the points over threshold for a given signal.
///
template <typename T>
double TRestPulseShapeAnalysis::GetRiseSlope(const std::vector<std::pair<T, float>>& signal) {
    if (signal.size() < 2) return 0;

    auto max = std::max_element(std::begin(signal), std::end(signal),
                                [](const auto& p1, const auto& p2) { return p1.second < p2.second; });

    auto maxBin = max->first;
    auto startBin = signal.front().first;
    double hP = max->second;
    double lP = signal.front().second;

    if (maxBin == startBin) return 0;
    return (hP - lP) / (maxBin - startBin);
}
template double TRestPulseShapeAnalysis::GetRiseSlope(const std::vector<std::pair<int, float>>& signal);
template double TRestPulseShapeAnalysis::GetRiseSlope(const std::vector<std::pair<float, float>>& signal);

///////////////////////////////////////////////
/// \brief It returns the time of the first positive
/// rise or risetime over a vector of pairs, that should
/// correspond to the points over threshold for a given signal.
///
template <typename T>
double TRestPulseShapeAnalysis::GetRiseTime(const std::vector<std::pair<T, float>>& signal) {
    if (signal.size() < 2) {
        return 0;
    }

    auto max = std::max_element(std::begin(signal), std::end(signal),
                                [](const auto& p1, const auto& p2) { return p1.second < p2.second; });

    auto maxBin = max->first;
    auto startBin = signal.front().first;
    return maxBin - startBin;
}
template double TRestPulseShapeAnalysis::GetRiseTime(const std::vector<std::pair<int, float>>& signal);
template double TRestPulseShapeAnalysis::GetRiseTime(const std::vector<std::pair<float, float>>& signal);
