#include "TRestPulseShapeAnalysis.h"

#include <Math/Functor.h>
#include <Minuit2/Minuit2Minimizer.h>
#include <TF1.h>
#include <TRandom.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <type_traits>

namespace {

constexpr double kAgetPeakU = 1.1664;  // u where u^3 e^{-3u} sin(u) is maximum

/// A fitted function of x and its parameters
using Model = std::function<double(double x, const double* p)>;

/// A parameter of FitLeastSquares: its initial (then fitted) value, its limits (infinite: none) and
/// whether it is fixed
struct FitParameter {
    double value;
    double low = -std::numeric_limits<double>::infinity();
    double high = std::numeric_limits<double>::infinity();
    bool fixed = false;
    double error = 0;  ///< Fitted
};

/// Least-squares fit of the model to the points of the graph with x in [xLow, xHigh], all with weight 1, as
/// TGraph::Fit of a graph without errors and with the same settings: Minuit2 Migrad (the default minimizer of
/// ROOT), strategy 1, tolerance 0.01, at most 1000 + 100 n + 5 n^2 calls (FitConfig), initial steps as HFit
/// (30 % of the value, 0.3 if 0; with two limits 0.1 of their range, less near a limit). A minimizer per
/// thread, reused: TGraph::Fit creates one per fit through the plugin manager and reads the default options
/// under the global lock of ROOT, which serialized the threads of restManager (one fit per signal). Returns
/// whether the minimum is valid; the parameters get the fitted values.
bool FitLeastSquares(const TGraph& signal, double xLow, double xHigh, const Model& model,
                     std::vector<FitParameter>& parameters, int printLevel = 0) {
    std::vector<double> xs, ys;
    for (int i = 0; i < signal.GetN(); i++) {
        const double x = signal.GetPointX(i);
        if (x < xLow || x > xHigh) continue;
        xs.push_back(x);
        ys.push_back(signal.GetPointY(i));
    }
    const auto chi2 = [&](const double* p) {
        double sum = 0;
        for (size_t i = 0; i < xs.size(); i++) {
            const double residual = ys[i] - model(xs[i], p);
            sum += residual * residual;
        }
        return sum;
    };
    const int n = static_cast<int>(parameters.size());
    const ROOT::Math::Functor function(chi2, n);

    thread_local ROOT::Minuit2::Minuit2Minimizer minimizer(ROOT::Minuit2::kMigrad);
    minimizer.Clear();
    minimizer.SetPrintLevel(printLevel);
    minimizer.SetStrategy(1);
    minimizer.SetTolerance(0.01);
    minimizer.SetErrorDef(1);  // before SetFunction, which takes it
    minimizer.SetMaxFunctionCalls(1000 + 100 * n + 5 * n * n);
    minimizer.SetMaxIterations(0);
    minimizer.SetFunction(function);
    for (int i = 0; i < n; i++) {
        const FitParameter& par = parameters[i];
        const std::string name = "p" + std::to_string(i);
        if (par.fixed) {
            minimizer.SetFixedVariable(i, name, par.value);
            continue;
        }
        const bool hasLow = std::isfinite(par.low), hasHigh = std::isfinite(par.high);
        double step = par.value != 0 ? 0.3 * std::abs(par.value) : 0.3;
        if (hasLow && hasHigh) {
            step = 0.1 * (par.high - par.low);
            if (par.value < par.high && par.high - par.value < 2 * step) {
                step = (par.high - par.value) / 2;
            } else if (par.value > par.low && par.value - par.low < 2 * step) {
                step = (par.value - par.low) / 2;
            }
            minimizer.SetLimitedVariable(i, name, par.value, step, par.low, par.high);
        } else if (hasLow) {
            minimizer.SetLowerLimitedVariable(i, name, par.value, step, par.low);
        } else if (hasHigh) {
            minimizer.SetUpperLimitedVariable(i, name, par.value, step, par.high);
        } else {
            minimizer.SetVariable(i, name, par.value, step);
        }
    }
    const bool valid = minimizer.Minimize();
    for (int i = 0; i < n; i++) {
        parameters[i].value = minimizer.X()[i];
        parameters[i].error = minimizer.Errors() ? minimizer.Errors()[i] : 0;
    }
    return valid;
}

/// Fraction of the maximum of the points fitted by GetMaxAget: the rise, the top and the start of the fall
constexpr double kAgetWindowFraction = 0.2;

/// Indices {left, right} of the points around the maximum (maxBin) over fraction times its value, and one
/// more on each side: a window built from the pulse, not from its position in the time window
std::pair<int, int> WindowAroundMaximum(const TGraph& signal, int maxBin, double fraction) {
    const int n = signal.GetN();
    const double threshold = fraction * signal.GetPointY(maxBin);
    int left = maxBin, right = maxBin;
    while (left > 0 && signal.GetPointY(left - 1) >= threshold) left--;
    while (right < n - 1 && signal.GetPointY(right + 1) >= threshold) right++;
    return {std::max(0, left - 1), std::min(n - 1, right + 1)};
}

/// Fits the model (parameter 0 = amplitude, 1 = position, 2 = width) to the top of the pulse: the points
/// over half the maximum around it and one more on each side. The initial values come from the pulse (the
/// amplitude is the maximum value times amplitudeScale, the position the time of the maximum, the width from
/// the width at half maximum) and the position is limited to the window, so the fit does not depend on where
/// the pulse is in the time window. Returns {position, amplitude}; the maximum point if the top has less
/// than 4 points or the fit fails (with a warning); {-1, -1} for an empty graph.
std::pair<double, double> FitAroundMaximum(TGraph& signal, const char* label, double amplitudeScale,
                                           const Model& model) {
    const int n = signal.GetN();
    if (n == 0) return {-1, -1};

    const int maxBin = TMath::LocMax(n, signal.GetY());
    const double maxTime = signal.GetPointX(maxBin);
    const double maxValue = signal.GetPointY(maxBin);

    const auto [left, right] = WindowAroundMaximum(signal, maxBin, 0.5);
    const double lower = signal.GetPointX(left), upper = signal.GetPointX(right);
    if (right - left + 1 < 4 || !(upper > lower)) return {maxTime, maxValue};

    const double width = (upper - lower) / 2.355;  // FWHM (plus a point on each side) to sigma
    std::vector<FitParameter> parameters = {
        {maxValue * amplitudeScale}, {maxTime, lower, upper}, {width, width / 20, width * 20}};
    if (!FitLeastSquares(signal, lower, upper, model, parameters)) {
        std::cout << "WARNING: bad " << label << " fit with maximum at time = " << maxTime
                  << ". Failed parameters:";
        for (const auto& parameter : parameters) std::cout << " " << parameter.value;
        std::cout << ". The maximum point is used" << std::endl;
        return {maxTime, maxValue};
    }
    return {parameters[1].value, parameters[0].value};
}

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

    baseLine = TMath::Median((int)v.size(), v.data());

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

    baseLine = TMath::Median(filteredData.size(), filteredData.data());

    double mean = std::accumulate(filteredData.begin(), filteredData.end(), 0.0) / filteredData.size();
    double variance = 0.0;
    for (const auto& value : filteredData) variance += std::pow(value - mean, 2);
    baseLineSigma = std::sqrt(variance / filteredData.size());

    return true;
}

/// A noise value as a sample of type T: for an integer type rounded to the nearest integer and clamped to
/// its range (a cast truncates toward zero, which narrows the noise: a gaussian of sigma 5 would have an
/// rms of 4.6), for a floating point type as it is
template <typename T>
T ToNoiseSample(double value) {
    if constexpr (std::is_integral_v<T>) {
        constexpr double kMin = std::numeric_limits<T>::min(), kMax = std::numeric_limits<T>::max();
        return static_cast<T>(std::clamp(std::round(value), kMin, kMax));
    } else {
        return static_cast<T>(value);
    }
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
/// \brief It performs a gaussian fit to the top of the signal
/// which is stored inside a TGraph (the points over half its
/// maximum and one more on each side). It returns (mean, amplitude)
/// of the gaussian fit; the maximum point if the top has less
/// than 4 points or the fit fails; (-1, -1) for an empty graph.
///
std::pair<double, double> TRestPulseShapeAnalysis::GetMaxGauss(TGraph& signal) {
    // The function of ROOT's "gaus" as C++ code, without TF1: a TF1 of a formula is parsed by TFormula and
    // listed in gROOT under the global lock of ROOT, which serialized the threads of restManager
    return FitAroundMaximum(signal, "gaussian", 1.0, [](double x, const double* p) {
        const double u = (x - p[1]) / p[2];
        return p[0] * std::exp(-0.5 * u * u);
    });
}

///////////////////////////////////////////////
/// \brief It performs a landau fit to the top of the signal
/// which is stored inside a TGraph (the points over half its
/// maximum and one more on each side). It returns (most probable
/// value, constant) of the landau fit (the constant is ~5.5 times the
/// maximum); the maximum point if the top has less than 4 points or
/// the fit fails; (-1, -1) for an empty graph.
///
std::pair<double, double> TRestPulseShapeAnalysis::GetMaxLandau(TGraph& signal) {
    // landau(mpv, sigma) has its maximum ~0.18 times the constant
    // ROOT's "landau" as C++ code (GetMaxGauss)
    return FitAroundMaximum(signal, "landau", 1 / 0.1806,
                            [](double x, const double* p) { return p[0] * TMath::Landau(x, p[1], p[2]); });
}

///////////////////////////////////////////////
/// \brief Fits the AGET response to all the points of the graph. Initial values are taken from the graph
/// itself: the maximum point and the half-maximum point of the rise.
///
std::unique_ptr<TF1> TRestPulseShapeAnalysis::FitAget(TGraph& signal, bool withSine,
                                                      std::optional<double> fixedBaseline, bool verbose) {
    const int n = signal.GetN();
    if (n < 4) return nullptr;

    const double peakU = withSine ? kAgetPeakU : 1.0;
    const double baseline0 = fixedBaseline.value_or(0.0);
    const int maxBin = TMath::LocMax(n, signal.GetY());
    const double maxTime = signal.GetPointX(maxBin);
    const double maxAbove = std::max(1.0, signal.GetPointY(maxBin) - baseline0);
    const double xMin = signal.GetPointX(0), xMax = signal.GetPointX(n - 1);

    // The half maximum of the rise is ~0.4 widths before the maximum
    double width = (xMax - xMin) * 0.2;
    for (int i = 0; i < maxBin; i++) {
        if (signal.GetPointY(i) - baseline0 > maxAbove / 2) {
            if (maxTime > signal.GetPointX(i)) width = (maxTime - signal.GetPointX(i)) / 0.4;
            break;
        }
    }
    width = std::max(width, 1e-3);

    const auto model = [withSine, peakU](double x, const double* p) {
        const double u = (x - p[2]) / p[3] + peakU;
        if (u <= 0) return p[0];
        return p[0] + p[1] * AgetShape(u, withSine) / AgetShape(peakU, withSine);
    };
    std::vector<FitParameter> parameters = {{0, -100, 350.0},
                                            {maxAbove, 0, maxAbove * 100},
                                            {maxTime, xMin, xMax + (xMax - xMin)},
                                            {width, width * 1e-3, width * 1e3}};
    if (fixedBaseline) {
        parameters[0] = FitParameter{*fixedBaseline};
        parameters[0].fixed = true;
    }
    // Fitted without TF1 (FitLeastSquares: a TF1 per signal and TGraph::Fit serialize the threads)
    if (!FitLeastSquares(signal, xMin, xMax, model, parameters, verbose ? 1 : 0)) return nullptr;

    auto f = std::make_unique<TF1>(
        "agetFit", [model](const double* x, const double* p) { return model(x[0], p); }, xMin, xMax, 4, 1,
        TF1::EAddToList::kNo);
    f->SetParNames("Baseline", "Amplitude", "Time", "Width");
    for (int i = 0; i < 4; i++) {
        f->SetParameter(i, parameters[i].value);
        f->SetParError(i, parameters[i].error);
    }
    if (fixedBaseline) f->FixParameter(0, *fixedBaseline);
    if (verbose) {
        std::cout << "FitAget:";
        for (int i = 0; i < 4; i++) {
            std::cout << " " << f->GetParName(i) << " = " << parameters[i].value << " +- "
                      << parameters[i].error;
        }
        std::cout << std::endl;
    }
    return f;
}

///////////////////////////////////////////////
/// \brief Fits the AGET response (baseline 0) to the points around the maximum over 20 % of it and one
/// more on each side (the rise, the top and the start of the fall; the window does not depend on where the
/// pulse is in the time window, also at negative times). Returns {time of the maximum, amplitude}; the
/// maximum point if the window has less than 4 points or the fit fails (with a warning); {-1, -1} for an
/// empty graph.
///
std::pair<double, double> TRestPulseShapeAnalysis::GetMaxAget(TGraph& signal) {
    if (signal.GetN() == 0) return {-1, -1};
    const int maxBin = TMath::LocMax(signal.GetN(), signal.GetY());
    const double maxTime = signal.GetPointX(maxBin), maxValue = signal.GetPointY(maxBin);

    const auto [left, right] = WindowAroundMaximum(signal, maxBin, kAgetWindowFraction);
    if (right - left + 1 < 4) return {maxTime, maxValue};
    TGraph window;
    for (int i = left; i <= right; i++) window.AddPoint(signal.GetPointX(i), signal.GetPointY(i));

    const auto fit = FitAget(window, true, 0.0);
    if (!fit) {
        std::cout << "WARNING: bad AGET fit with maximum at time = " << maxTime
                  << ". The maximum point is used" << std::endl;
        return {maxTime, maxValue};
    }
    return {fit->GetParameter(2), fit->GetParameter(1)};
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

    std::map<int, std::pair<int, double>> windowMap;
    for (int j = 0; j < nPoints; j++) {
        const int index = static_cast<int>(std::floor(signal.GetPointX(j) / intWindow));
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
        double hitTime = index * intWindow + intWindow / 2.;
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

template <typename T>
void TRestPulseShapeAnalysis::GetWhiteNoise(std::vector<T>& noise, double amplitude, TRandom* random) {
    if (!random) random = gRandom;
    const size_t size = noise.size();
    for (size_t i = 0; i < size; ++i) {
        noise[i] = ToNoiseSample<T>(random->Gaus(0.0, amplitude));
    }
}

template void TRestPulseShapeAnalysis::GetWhiteNoise(std::vector<short>& noise, double amplitude,
                                                     TRandom* random);
template void TRestPulseShapeAnalysis::GetWhiteNoise(std::vector<float>& noise, double amplitude,
                                                     TRandom* random);
template void TRestPulseShapeAnalysis::GetWhiteNoise(std::vector<double>& noise, double amplitude,
                                                     TRandom* random);

template <typename T>
void TRestPulseShapeAnalysis::GetSinNoise(std::vector<T>& noise, double maxAmplitude, double period,
                                          double phase, TRandom* random) {
    if (!random) random = gRandom;
    const size_t size = noise.size();
    if (size == 0 || period <= 0 || maxAmplitude <= 0.0) {
        if (size > 0) std::fill(noise.begin(), noise.end(), static_cast<T>(0));
        return;
    }

    double uBase = random->Uniform(0.0, 1.0);
    double sinBase = std::sin(uBase * TMath::Pi() / 2.0);
    double baseAmplitude = maxAmplitude * (sinBase * sinBase);

    double slowFreq = period * random->Uniform(4.0, 8.0);
    double slowPhase = random->Uniform(0.0, 2.0 * TMath::Pi());

    for (size_t i = 0; i < size; ++i) {
        double angle = (2.0 * TMath::Pi() * i / period) + phase;

        double slowAngle = (2.0 * TMath::Pi() * i / slowFreq) + slowPhase;
        double dynamicAmp = baseAmplitude * std::abs(std::sin(slowAngle));

        if (dynamicAmp > maxAmplitude) dynamicAmp = maxAmplitude;

        noise[i] = ToNoiseSample<T>(dynamicAmp * std::sin(angle));
    }
}

template void TRestPulseShapeAnalysis::GetSinNoise(std::vector<short>& noise, double maxAmplitude,
                                                   double period, double phase, TRandom* random);
template void TRestPulseShapeAnalysis::GetSinNoise(std::vector<float>& noise, double maxAmplitude,
                                                   double period, double phase, TRandom* random);
template void TRestPulseShapeAnalysis::GetSinNoise(std::vector<double>& noise, double maxAmplitude,
                                                   double period, double phase, TRandom* random);

template <typename T>
void TRestPulseShapeAnalysis::GetShapedNoise(std::vector<T>& noise, double amplitude,
                                             const std::vector<double>& response, TRandom* random) {
    if (!random) random = gRandom;
    const size_t size = noise.size(), length = response.size();
    double norm = 0;  // variance of the convolution of white noise of sigma 1
    for (double r : response) norm += r * r;
    if (size == 0 || length == 0 || !(amplitude > 0) || !(norm > 0)) {
        std::fill(noise.begin(), noise.end(), static_cast<T>(0));
        return;
    }
    const double scale = amplitude / std::sqrt(norm);
    // White noise from length - 1 samples before the first one: every output sample is a full sum
    std::vector<double> white(size + length - 1);
    for (double& w : white) w = random->Gaus(0.0, 1.0);
    for (size_t i = 0; i < size; ++i) {
        double sum = 0;
        for (size_t k = 0; k < length; ++k) sum += response[k] * white[i + length - 1 - k];
        noise[i] = ToNoiseSample<T>(scale * sum);
    }
}

template void TRestPulseShapeAnalysis::GetShapedNoise(std::vector<short>& noise, double amplitude,
                                                      const std::vector<double>& response, TRandom* random);
template void TRestPulseShapeAnalysis::GetShapedNoise(std::vector<float>& noise, double amplitude,
                                                      const std::vector<double>& response, TRandom* random);
template void TRestPulseShapeAnalysis::GetShapedNoise(std::vector<double>& noise, double amplitude,
                                                      const std::vector<double>& response, TRandom* random);

double TRestPulseShapeAnalysis::ShapingFunction(const std::string& type, double u) {
    if (type == "gaus") return std::exp(-0.5 * u * u);
    if (type != "exponential" && type != "shaper" && type != "shaperSin") {
        throw std::runtime_error("TRestPulseShapeAnalysis: unknown shaping type '" + type +
                                 "' (gaus, exponential, shaper or shaperSin)");
    }
    if (u < 0) return 0;
    if (type == "exponential") return std::exp(-u);
    return AgetShape(u, type == "shaperSin");
}

std::pair<double, double> TRestPulseShapeAnalysis::ShapingSupport(const std::string& type) {
    if (type == "gaus") return {-3.5, 3.5};
    return {0, 5};
}

std::vector<double> TRestPulseShapeAnalysis::BuildResponse(const std::string& type, double shapingTime,
                                                           double gain, int& center) {
    center = 0;
    if (!(shapingTime > 0)) return {};
    if (type != "gaus" && type != "exponential" && type != "shaper" && type != "shaperSin") return {};

    std::vector<double> r;
    if (type == "gaus") {
        const int cBin = (int)(shapingTime * 3.5);
        r.resize(2 * cBin);
        center = cBin;
        for (int i = 0; i < 2 * cBin; ++i) r[i] = ShapingFunction(type, (i - cBin) / shapingTime);
    } else {
        r.resize((int)(5 * shapingTime));
        for (size_t i = 0; i < r.size(); ++i) r[i] = ShapingFunction(type, (double)i / shapingTime);
    }

    const double sum = std::accumulate(r.begin(), r.end(), 0.0);
    if (!(sum > 0)) return {};
    for (double& v : r) v *= gain / sum;
    return r;
}

std::vector<double> TRestPulseShapeAnalysis::Convolve(const std::vector<double>& in,
                                                      const std::vector<double>& response, int center,
                                                      bool ignoreNegative) {
    const int nBins = (int)in.size();
    const int nr = (int)response.size();
    std::vector<double> out(nBins, 0.0);

    for (int m = 0; m < nBins; ++m) {
        const double v = in[m];
        if (v == 0 || (ignoreNegative && v < 0)) continue;

        const int kMin = std::max(0, center - m);
        const int kMax = std::min(nr, nBins - m + center);
        for (int k = kMin; k < kMax; ++k) out[m + k - center] += response[k] * v;
    }
    return out;
}
