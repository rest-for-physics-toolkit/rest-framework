/// TRestPulseShapeAnalysis: baseline and its sigma (standard deviation, robust, without outliers),
/// averages and smoothing

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

#include "TRestPulseShapeAnalysis.h"
#include "TRestStatistics.h"

namespace {

template <typename T>
std::vector<float> SubtractBaseline(const std::vector<T>& signal, double baseLine) {
    std::vector<float> data(signal.size());
    for (size_t i = 0; i < signal.size(); i++) data[i] = signal[i] - baseLine;
    return data;
}

///////////////////////////////////////////////
/// \brief This method is used to determine the value
/// of the baseline as average (arithmetic mean) of the
/// data in the range defined between startBin and endBin.
/// The baseline sigma is determined as the standard deviation
/// of the baseline in range provided.
template <typename T>
bool BaselineSigmaSD(const std::vector<T>& signal, int startBin, int endBin, double& baseLine,
                     double& baseLineSigma) {
    baseLine = 0;
    baseLineSigma = 0;

    double sum = 0, sum2 = 0;
    int nPoints = 0;
    for (int i = startBin; i < endBin; i++) {
        if (i < 0 || i >= (int)signal.size()) continue;
        const double v = signal[i];
        sum += v;
        sum2 += v * v;
        nPoints++;
    }

    if (nPoints > 0) {
        baseLine = sum / nPoints;
        baseLineSigma = std::sqrt(std::max(0.0, sum2 / nPoints - baseLine * baseLine));
    }
    return true;
}

///////////////////////////////////////////////
/// \brief This method is used to determine the value
/// of the baseline as the median of the data in
/// the range defined between startBin and endBin.
/// The baseline sigma is determined as the interquartile
/// range (IQR) in the baseline range provided. The IQR
/// is more robust towards outliers than the standard deviation.
template <typename T>
bool BaselineSigmaIQR(const std::vector<T>& signal, int startBin, int endBin, double& baseLine,
                      double& baseLineSigma) {
    baseLine = 0;
    baseLineSigma = 0;

    // [startBin, endBin) clamped to the signal, as the default option; an empty range gives 0 and 0
    if (startBin < 0) startBin = 0;
    if (endBin > (int)signal.size()) endBin = signal.size();
    if (endBin <= startBin) return true;

    std::vector<T> v(signal.begin() + startBin, signal.begin() + endBin);

    baseLine = TRestStatistics::Median(v);

    std::sort(v.begin(), v.end());
    const size_t q1 = static_cast<size_t>(0.25 * (v.size() - 1));
    const size_t q3 = static_cast<size_t>(0.75 * (v.size() - 1));
    baseLineSigma = (v[q3] - v[q1]) / 1.349;  // IQR/1.349 = sigma for gaussian data
    return true;
}

template <typename T>
bool BaselineSigmaExcludeOutliers(const std::vector<T>& signal, int startBin, int endBin, double& baseLine,
                                  double& baseLineSigma) {
    baseLine = 0;
    baseLineSigma = 0;

    // [startBin, endBin) clamped to the signal, as the default option; an empty range gives 0 and 0
    if (startBin < 0) startBin = 0;
    if (endBin > (int)signal.size()) endBin = signal.size();
    if (endBin <= startBin) return true;

    std::vector<double> v;
    for (int i = startBin; i < endBin; ++i) v.emplace_back(signal[i]);

    std::sort(v.begin(), v.end());
    const size_t q1 = static_cast<size_t>(0.25 * (v.size() - 1));
    const size_t q3 = static_cast<size_t>(0.75 * (v.size() - 1));

    std::vector<double> filteredData;
    for (const auto& value : v) {
        if (value >= v[q1] && value <= v[q3]) filteredData.emplace_back(value);
    }

    if (filteredData.empty()) return false;

    baseLine = TRestStatistics::Median(filteredData);

    double mean = std::accumulate(filteredData.begin(), filteredData.end(), 0.0) / filteredData.size();
    double variance = 0.0;
    for (const auto& value : filteredData) variance += std::pow(value - mean, 2);
    baseLineSigma = std::sqrt(variance / filteredData.size());

    return true;
}
}  // namespace

template <typename T>
bool TRestPulseShapeAnalysis::GetBaselineSigma(const std::vector<T>& signal, int startBin, int endBin,
                                               double& baseLine, double& baseLineSigma, std::string option) {
    if (option == "robust") return BaselineSigmaIQR(signal, startBin, endBin, baseLine, baseLineSigma);
    if (option == "outliers")
        return BaselineSigmaExcludeOutliers(signal, startBin, endBin, baseLine, baseLineSigma);
    return BaselineSigmaSD(signal, startBin, endBin, baseLine, baseLineSigma);
}

template bool TRestPulseShapeAnalysis::GetBaselineSigma<short>(const std::vector<short>& signal, int startBin,
                                                               int endBin, double& baseLine,
                                                               double& baseLineSigma, std::string option);
template bool TRestPulseShapeAnalysis::GetBaselineSigma<float>(const std::vector<float>& signal, int startBin,
                                                               int endBin, double& baseLine,
                                                               double& baseLineSigma, std::string option);

template <typename T>
std::vector<float> TRestPulseShapeAnalysis::CalculateBaselineAndSigma(const std::vector<T>& signal,
                                                                      int startBin, int endBin,
                                                                      double& baseLine, double& baseLineSigma,
                                                                      std::string option) {
    if (!GetBaselineSigma(signal, startBin, endBin, baseLine, baseLineSigma, option)) return {};
    return SubtractBaseline(signal, baseLine);
}

template std::vector<float> TRestPulseShapeAnalysis::CalculateBaselineAndSigma<short>(
    const std::vector<short>& signal, int startBin, int endBin, double& baseLine, double& baseLineSigma,
    std::string option);
template std::vector<float> TRestPulseShapeAnalysis::CalculateBaselineAndSigma<float>(
    const std::vector<float>& signal, int startBin, int endBin, double& baseLine, double& baseLineSigma,
    std::string option);

template <typename T>
std::vector<float> TRestPulseShapeAnalysis::CalculateBaselineAndSigmaSD(const std::vector<T>& signal,
                                                                        int startBin, int endBin,
                                                                        double& baseLine,
                                                                        double& baseLineSigma) {
    BaselineSigmaSD(signal, startBin, endBin, baseLine, baseLineSigma);
    return SubtractBaseline(signal, baseLine);
}
template std::vector<float> TRestPulseShapeAnalysis::CalculateBaselineAndSigmaSD<short>(
    const std::vector<short>& signal, int startBin, int endBin, double& baseLine, double& baseLineSigma);
template std::vector<float> TRestPulseShapeAnalysis::CalculateBaselineAndSigmaSD<float>(
    const std::vector<float>& signal, int startBin, int endBin, double& baseLine, double& baseLineSigma);

template <typename T>
std::vector<float> TRestPulseShapeAnalysis::CalculateBaselineAndSigmaIQR(const std::vector<T>& signal,
                                                                         int startBin, int endBin,
                                                                         double& baseLine,
                                                                         double& baseLineSigma) {
    if (!BaselineSigmaIQR(signal, startBin, endBin, baseLine, baseLineSigma)) return {};
    return SubtractBaseline(signal, baseLine);
}
template std::vector<float> TRestPulseShapeAnalysis::CalculateBaselineAndSigmaIQR<short>(
    const std::vector<short>& signal, int startBin, int endBin, double& baseLine, double& baseLineSigma);
template std::vector<float> TRestPulseShapeAnalysis::CalculateBaselineAndSigmaIQR<float>(
    const std::vector<float>& signal, int startBin, int endBin, double& baseLine, double& baseLineSigma);

template <typename T>
std::vector<float> TRestPulseShapeAnalysis::CalculateBaselineAndSigmaExcludeOutliers(
    const std::vector<T>& signal, int startBin, int endBin, double& baseLine, double& baseLineSigma) {
    if (!BaselineSigmaExcludeOutliers(signal, startBin, endBin, baseLine, baseLineSigma)) return {};
    return SubtractBaseline(signal, baseLine);
}
template std::vector<float> TRestPulseShapeAnalysis::CalculateBaselineAndSigmaExcludeOutliers<short>(
    const std::vector<short>& signal, int startBin, int endBin, double& baseLine, double& baseLineSigma);
template std::vector<float> TRestPulseShapeAnalysis::CalculateBaselineAndSigmaExcludeOutliers<float>(
    const std::vector<float>& signal, int startBin, int endBin, double& baseLine, double& baseLineSigma);

///////////////////////////////////////////////
/// \brief This method performs the average of
/// the data points in a given range defined
/// between startBin and endBin
template <typename T>
double TRestPulseShapeAnalysis::GetAverage(const std::vector<T>& signal, int startBin, int endBin) {
    if (signal.empty()) return 0;

    int nPoints = 0;
    double avg = 0;

    for (int i = startBin; i < endBin; i++) {
        if (i < 0 || i >= (int)signal.size()) continue;
        avg += signal[i];
        nPoints++;
    }

    if (nPoints > 0) avg /= (double)nPoints;

    return avg;
}

template double TRestPulseShapeAnalysis::GetAverage<short>(const std::vector<short>& signal, int startBin,
                                                           int endBin);
template double TRestPulseShapeAnalysis::GetAverage<float>(const std::vector<float>& signal, int startBin,
                                                           int endBin);

///////////////////////////////////////////////
/// \brief Return the moving average of 2 * halfWindow + 1
/// points, shrunk at the edges to the existing points
///
template <typename T>
std::vector<double> TRestPulseShapeAnalysis::GetMovingAverage(const std::vector<T>& values, int halfWindow) {
    const int nPoints = values.size();
    halfWindow = std::max(0, halfWindow);

    // Prefix sums, so that the averages do not accumulate rounding errors
    std::vector<double> sum(nPoints + 1, 0);
    for (int i = 0; i < nPoints; i++) sum[i + 1] = sum[i] + values[i];

    std::vector<double> average(nPoints, 0);
    for (int i = 0; i < nPoints; i++) {
        const int startBin = std::max(0, i - halfWindow);
        const int endBin = std::min(nPoints - 1, i + halfWindow);
        average[i] = (sum[endBin + 1] - sum[startBin]) / (endBin - startBin + 1);
    }

    return average;
}
template std::vector<double> TRestPulseShapeAnalysis::GetMovingAverage<short>(
    const std::vector<short>& values, int halfWindow);
template std::vector<double> TRestPulseShapeAnalysis::GetMovingAverage<float>(
    const std::vector<float>& values, int halfWindow);
template std::vector<double> TRestPulseShapeAnalysis::GetMovingAverage<double>(
    const std::vector<double>& values, int halfWindow);

///////////////////////////////////////////////
/// \brief Return smoothing of signal as the
/// moving average of the data
///
/// \param averagingPoints defines the number of
/// neighbouring points used to average the signal
///
template <typename T>
std::vector<float> TRestPulseShapeAnalysis::GetSignalSmoothed(const std::vector<T>& signal,
                                                              int averagingPoints) {
    const int pulseDepth = signal.size();
    if (pulseDepth == 0) return {};

    averagingPoints = std::max(1, averagingPoints);
    if (averagingPoints > pulseDepth) averagingPoints = pulseDepth;
    averagingPoints = (averagingPoints / 2) * 2 + 1;  // make it odd >= averagingPoints
    if (averagingPoints > pulseDepth) averagingPoints -= 1;
    if (averagingPoints <= 0) averagingPoints = 1;

    const int halfWindow = averagingPoints / 2;
    const auto average = GetMovingAverage(signal, halfWindow);

    // The points closer than halfWindow to the edges take the average of the closest full window
    const int first = std::min(halfWindow, pulseDepth - 1);
    const int last = std::max(first, pulseDepth - halfWindow - 1);
    std::vector<float> smoothed(pulseDepth);
    for (int i = 0; i < pulseDepth; i++) smoothed[i] = average[std::clamp(i, first, last)];

    return smoothed;
}
template std::vector<float> TRestPulseShapeAnalysis::GetSignalSmoothed<short>(
    const std::vector<short>& signal, int averagingPoints);
template std::vector<float> TRestPulseShapeAnalysis::GetSignalSmoothed<float>(
    const std::vector<float>& signal, int averagingPoints);
template std::vector<float> TRestPulseShapeAnalysis::GetSignalSmoothed<double>(
    const std::vector<double>& signal, int averagingPoints);

///////////////////////////////////////////////
/// \brief Return smoothing of signal, the points
/// that are too far away from the median baseline
/// will be ignored to improve the smoothing result.
///
/// \param averagingPoints defines the number of
/// neighbouring points used to average the signal
///
template <typename T>
std::vector<float> TRestPulseShapeAnalysis::GetSignalSmoothed_ExcludeOutliers(const std::vector<T>& signal,
                                                                              int averagingPoints,
                                                                              double& baseLine,
                                                                              double& baseLineSigma) {
    const int pulseDepth = signal.size();
    if (pulseDepth == 0) return {};

    CalculateBaselineAndSigmaIQR(signal, 5, int(pulseDepth - 5), baseLine, baseLineSigma);

    // Outliers (more than 3 sigma from the baseline) are replaced by the baseline
    std::vector<double> cleaned(pulseDepth);
    for (int i = 0; i < pulseDepth; i++) {
        cleaned[i] = (std::abs(signal[i] - baseLine) > 3 * baseLineSigma) ? baseLine : signal[i];
    }

    return GetSignalSmoothed(cleaned, averagingPoints);
}

template std::vector<float> TRestPulseShapeAnalysis::GetSignalSmoothed_ExcludeOutliers<short>(
    const std::vector<short>& signal, int averagingPoints, double& baseLine, double& baseLineSigma);
template std::vector<float> TRestPulseShapeAnalysis::GetSignalSmoothed_ExcludeOutliers<float>(
    const std::vector<float>& signal, int averagingPoints, double& baseLine, double& baseLineSigma);
