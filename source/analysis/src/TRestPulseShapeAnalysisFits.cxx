/// TRestPulseShapeAnalysis: fits of the signal maximum (gaussian, landau, AGET response), with a
/// least-squares fit of Minuit2 per thread

#include <Math/Functor.h>
#include <Minuit2/Minuit2Minimizer.h>
#include <TF1.h>
#include <TMath.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <sstream>

#include "TRestLogManager.h"
#include "TRestPulseShapeAnalysis.h"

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
/// the pulse is in the time window. Returns the maximum of the fitted model, {time, value}, with the time
/// position + peakOffset * width; the maximum point if the top has less than 4 points or the fit fails (with
/// a warning); {-1, -1} for an empty graph.
std::pair<double, double> FitAroundMaximum(TGraph& signal, const char* label, double amplitudeScale,
                                           double peakOffset, const Model& model) {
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
        // With the verbose level of the process running (TRestLogScope); repeated ones suppressed
        std::ostringstream failed;
        for (const auto& parameter : parameters) failed << " " << parameter.value;
        RESTWarning << "TRestPulseShapeAnalysis: bad " << label << " fit with maximum at time = " << maxTime
                    << ". Failed parameters:" << failed.str() << ". The maximum point is used" << RESTendl;
        return {maxTime, maxValue};
    }
    const double p[3] = {parameters[0].value, parameters[1].value, parameters[2].value};
    const double peakTime = p[1] + peakOffset * p[2];
    return {peakTime, model(peakTime, p)};
}

}  // namespace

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
    return FitAroundMaximum(signal, "gaussian", 1.0, 0.0, [](double x, const double* p) {
        const double u = (x - p[1]) / p[2];
        return p[0] * std::exp(-0.5 * u * u);
    });
}

///////////////////////////////////////////////
/// \brief It performs a landau fit to the top of the signal
/// which is stored inside a TGraph (the points over half its
/// maximum and one more on each side). It returns (time, value) of
/// the maximum of the fitted function, as the other options of
/// GetMax: not the location parameter and the constant of ROOT's
/// landau (its maximum is at location - 0.22278 sigma and ~0.18
/// times the constant); the maximum point if the top has less than
/// 4 points or the fit fails; (-1, -1) for an empty graph.
///
std::pair<double, double> TRestPulseShapeAnalysis::GetMaxLandau(TGraph& signal) {
    // landau(location, sigma) has its maximum at location - 0.22278 sigma, ~0.18 times the constant
    // ROOT's "landau" as C++ code (GetMaxGauss)
    return FitAroundMaximum(signal, "landau", 1 / 0.1806, -0.22278298,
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
    const int maxBin = TMath::LocMax(n, signal.GetY());
    // A free baseline starts at the lowest point before the maximum and is limited by the values of the
    // signal: [min - (max - min), max]
    const double minY = TMath::MinElement(n, signal.GetY()), maxY = signal.GetPointY(maxBin);
    double baselineStart = signal.GetPointY(0);
    for (int i = 1; i < maxBin; i++) baselineStart = std::min(baselineStart, signal.GetPointY(i));
    const double baseline0 = fixedBaseline.value_or(baselineStart);
    const double baselineSpan = std::max(maxY - minY, 1.0);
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
    std::vector<FitParameter> parameters = {{baseline0, minY - baselineSpan, maxY},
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
        RESTWarning << "TRestPulseShapeAnalysis: bad AGET fit with maximum at time = " << maxTime
                    << ". The maximum point is used" << RESTendl;
        return {maxTime, maxValue};
    }
    return {fit->GetParameter(2), fit->GetParameter(1)};
}
