/// Unit tests of TRestPeakFit (GoogleTest, BUILD_TESTING): peak fits (RooFit) of synthetic gaussian peaks
/// in histograms filled with a fixed seed, the function of the fit kept in the histogram (its scale, the
/// Crystal Ball tail and the linear background), the peak search (FindPeak, FindPeakWindow), the fit window
/// estimate and the linear fit of the calibration (FitLine).

#include <TF1.h>
#include <TGraph.h>
#include <TH1D.h>
#include <TRandom3.h>
#include <gtest/gtest.h>

#include <cmath>
#include <stdexcept>
#include <string>

#include "TRestPeakFit.h"

namespace {

/// Histogram of 100 bins in [0, 100] not attached to any directory
TH1D MakeHistogram(const std::string& name) {
    TH1D histogram(name.c_str(), "", 100, 0, 100);
    histogram.SetDirectory(nullptr);
    return histogram;
}

/// Histogram with `n` entries of a gaussian (mean, sigma), and `background` entries uniform in [0, 100]
TH1D GaussianSpectrum(const std::string& name, int n, double mean, double sigma, int background = 0,
                      unsigned seed = 1234) {
    TH1D histogram = MakeHistogram(name);
    TRandom3 random(seed);
    for (int i = 0; i < n; i++) histogram.Fill(random.Gaus(mean, sigma));
    for (int i = 0; i < background; i++) histogram.Fill(random.Uniform(0, 100));
    return histogram;
}

/// Histogram with two gaussian peaks (at 30 and 70, sigma 3 bins) over a flat level of 10, no fluctuations
TH1D TwoPeaks(const std::string& name) {
    TH1D histogram = MakeHistogram(name);
    for (int bin = 1; bin <= histogram.GetNbinsX(); bin++) {
        const double x = histogram.GetBinCenter(bin);
        histogram.SetBinContent(bin, 10 + 1000 * std::exp(-(x - 30) * (x - 30) / 18.) +
                                         400 * std::exp(-(x - 70) * (x - 70) / 18.));
    }
    return histogram;
}

}  // namespace

TEST(PeakFit, ModelAndBackgroundFromString) {
    EXPECT_EQ(TRestPeakFit::ModelFromString("gaussian"), TRestPeakFit::Model::Gaussian);
    EXPECT_EQ(TRestPeakFit::ModelFromString("crystalBall"), TRestPeakFit::Model::CrystalBall);
    EXPECT_THROW(TRestPeakFit::ModelFromString("lorentzian"), std::runtime_error);
    EXPECT_EQ(TRestPeakFit::BackgroundFromString("none"), TRestPeakFit::Background::None);
    EXPECT_EQ(TRestPeakFit::BackgroundFromString("constant"), TRestPeakFit::Background::Constant);
    EXPECT_EQ(TRestPeakFit::BackgroundFromString("linear"), TRestPeakFit::Background::Linear);
    EXPECT_THROW(TRestPeakFit::BackgroundFromString("quadratic"), std::runtime_error);
}

TEST(PeakFit, GaussianPeak) {
    TH1D histogram = GaussianSpectrum("gaussianPeak", 10000, 50, 5);
    const auto peak = TRestPeakFit::FitPeak(histogram, 30, 70, "g0");

    EXPECT_TRUE(peak.valid);
    EXPECT_EQ(peak.status, 0);
    EXPECT_GE(peak.covQual, 2);
    EXPECT_NEAR(peak.mean, 50, 0.3);
    EXPECT_NEAR(peak.sigma, 5, 0.3);
    EXPECT_GT(peak.meanError, 0);
    EXPECT_LT(peak.meanError, 0.2);
    // Practically all the entries are within 4 sigma
    EXPECT_NEAR(peak.signal, 10000, 300);
    EXPECT_EQ(peak.background, 0);
    EXPECT_NEAR(peak.GetRelativeFWHM(), 2.35482 * 5 / 50 * 100, 1.5);
    // Free parameters of a gaussian without background
    EXPECT_EQ(peak.parameters.count("mean"), 1u);
    EXPECT_EQ(peak.parameters.count("sigma"), 1u);
    EXPECT_EQ(peak.parameters.count("signalCounts"), 1u);
    EXPECT_EQ(peak.parameters.count("backgroundCounts"), 0u);

    // The fit is kept in the histogram, with the same mean
    ASSERT_NE(histogram.GetFunction("g0"), nullptr);
    EXPECT_DOUBLE_EQ(TRestPeakFit::GetPeakMean(histogram, "g0"), peak.mean);
    EXPECT_TRUE(std::isnan(TRestPeakFit::GetPeakMean(histogram, "missing")));
}

TEST(PeakFit, RefitReplacesFunction) {
    TH1D histogram = GaussianSpectrum("refit", 5000, 50, 5);
    TRestPeakFit::FitPeak(histogram, 30, 70, "fit");
    TRestPeakFit::FitPeak(histogram, 35, 65, "fit");
    EXPECT_EQ(histogram.GetListOfFunctions()->GetSize(), 1);
}

TEST(PeakFit, GaussianPeakWithConstantBackground) {
    // 5000 uniform entries in [0, 100]: 3000 in the fit range [20, 80]
    TH1D histogram = GaussianSpectrum("constantBackground", 10000, 50, 5, 5000);
    const auto peak = TRestPeakFit::FitPeak(histogram, 20, 80, "g0", TRestPeakFit::Model::Gaussian,
                                            TRestPeakFit::Background::Constant);

    EXPECT_TRUE(peak.valid);
    EXPECT_NEAR(peak.mean, 50, 0.4);
    EXPECT_NEAR(peak.sigma, 5, 0.4);
    EXPECT_NEAR(peak.signal, 10000, 500);
    EXPECT_NEAR(peak.background, 3000, 400);
    EXPECT_EQ(peak.parameters.count("backgroundCounts"), 1u);
}

TEST(PeakFit, CrystalBallModel) {
    TH1D histogram = GaussianSpectrum("crystalBall", 10000, 50, 5);
    const auto peak = TRestPeakFit::FitPeak(histogram, 30, 70, "cb", TRestPeakFit::Model::CrystalBall);
    // A gaussian peak fitted with a Crystal Ball: the same core (the tail parameters may be at their limits)
    EXPECT_NEAR(peak.mean, 50, 0.5);
    EXPECT_NEAR(peak.sigma, 5, 0.5);
    EXPECT_EQ(peak.parameters.count("alpha"), 1u);
    EXPECT_EQ(peak.parameters.count("n"), 1u);
}

TEST(PeakFit, StoredFunctionInCountsPerBin) {
    // The TF1 kept in the histogram has its scale: counts per bin (bins of 1), its integral over the fit
    // range the signal counts, its value at the mean the height of the gaussian
    TH1D histogram = GaussianSpectrum("stored", 10000, 50, 5);
    const auto peak = TRestPeakFit::FitPeak(histogram, 30, 70, "g0");
    TF1* fit = histogram.GetFunction("g0");
    ASSERT_NE(fit, nullptr);
    EXPECT_DOUBLE_EQ(fit->GetXmin(), 30);
    EXPECT_DOUBLE_EQ(fit->GetXmax(), 70);
    EXPECT_NEAR(fit->Integral(30, 70), peak.signal, 1e-4 * peak.signal);
    EXPECT_NEAR(fit->Eval(peak.mean), peak.signal / (std::sqrt(2 * M_PI) * peak.sigma), 1e-3 * peak.signal);
    EXPECT_NEAR(fit->Eval(peak.mean + peak.sigma), fit->Eval(peak.mean) * std::exp(-0.5), 1e-9);
    // The counts of the central bins, as the histogram
    EXPECT_NEAR(fit->Integral(45, 55), histogram.Integral(46, 55), 0.03 * histogram.Integral(46, 55));
}

TEST(PeakFit, StoredCrystalBallContinuous) {
    // A gaussian peak (50, 3) with a shoulder below it (2000 entries in [35, 47]): a Crystal Ball tail
    TH1D histogram = GaussianSpectrum("crystalBallTail", 10000, 50, 3);
    TRandom3 random(4321);
    for (int i = 0; i < 2000; i++) histogram.Fill(random.Uniform(35, 47));
    const auto peak = TRestPeakFit::FitPeak(histogram, 30, 60, "cb", TRestPeakFit::Model::CrystalBall);
    TF1* fit = histogram.GetFunction("cb");
    ASSERT_NE(fit, nullptr);
    EXPECT_NEAR(fit->Integral(30, 60), peak.signal, 1e-4 * peak.signal);
    EXPECT_NEAR(fit->GetParameter("Alpha"), peak.parameters.at("alpha").first, 1e-12);
    EXPECT_NEAR(fit->GetParameter("N"), peak.parameters.at("n").first, 1e-12);
    // The tail starts inside the window, the function continuous there and above the gaussian below it
    const double start = peak.mean - fit->GetParameter("Alpha") * peak.sigma;
    ASSERT_GT(start, 31);
    const double atStart = fit->Eval(start);
    EXPECT_NEAR(fit->Eval(start - 1e-7), atStart, 1e-5 * atStart);
    EXPECT_NEAR(fit->Eval(start + 1e-7), atStart, 1e-5 * atStart);
    const double below = start - peak.sigma;
    const double t = (below - peak.mean) / peak.sigma;
    const double gaussian = fit->Eval(peak.mean) * std::exp(-0.5 * t * t);
    EXPECT_GT(fit->Eval(below), gaussian);
}

TEST(PeakFit, StoredLinearBackground) {
    // A gaussian peak over a background rising as 1 + 0.5 (x - 50) / 50 (accept-reject): in the fit range
    // [20, 80], 1 + 0.3 u with u from -1 to 1
    TH1D histogram = GaussianSpectrum("linearBackground", 10000, 50, 5);
    TRandom3 random(5678);
    for (int i = 0; i < 40000; i++) {
        const double x = random.Uniform(0, 100);
        const double accept = random.Uniform(0, 1.5);
        if (accept < 1 + 0.5 * (x - 50) / 50) histogram.Fill(x);
    }
    const auto peak = TRestPeakFit::FitPeak(histogram, 20, 80, "g0", TRestPeakFit::Model::Gaussian,
                                            TRestPeakFit::Background::Linear);
    EXPECT_TRUE(peak.valid);
    EXPECT_NEAR(peak.mean, 50, 0.4);
    ASSERT_EQ(peak.parameters.count("backgroundSlope"), 1u);
    EXPECT_NEAR(peak.parameters.at("backgroundSlope").first, 0.3, 0.1);
    TF1* fit = histogram.GetFunction("g0");
    ASSERT_NE(fit, nullptr);
    // Its integral the peak and the background; far from the peak, the background of the histogram
    EXPECT_NEAR(fit->Integral(20, 80), peak.signal + peak.background, 1e-4 * (peak.signal + peak.background));
    EXPECT_NEAR(fit->Eval(25), histogram.Integral(22, 29) / 8, 0.1 * histogram.Integral(22, 29) / 8);
    EXPECT_NEAR(fit->Eval(75), histogram.Integral(72, 79) / 8, 0.1 * histogram.Integral(72, 79) / 8);
    EXPECT_GT(fit->Eval(75), fit->Eval(25));
}

TEST(PeakFit, NotFittedWithoutBinsOrCounts) {
    TH1D histogram = GaussianSpectrum("fewBins", 1000, 50, 5);
    // A single bin (center 50.5) in [50, 51]
    const auto narrow = TRestPeakFit::FitPeak(histogram, 50, 51, "g0");
    EXPECT_FALSE(narrow.valid);
    EXPECT_EQ(narrow.status, -1);
    EXPECT_TRUE(std::isnan(narrow.mean));

    // All the counts in one bin: the sigma goes to its lower limit (a tenth of a bin), not a good fit
    TH1D spike = MakeHistogram("spike");
    spike.SetBinContent(spike.FindFixBin(50.5), 1000);
    const auto single = TRestPeakFit::FitPeak(spike, 30, 70, "g0");
    EXPECT_FALSE(single.valid);
    EXPECT_NEAR(single.mean, 50.5, 0.5);

    TH1D empty = MakeHistogram("empty");
    const auto noCounts = TRestPeakFit::FitPeak(empty, 20, 80, "g0");
    EXPECT_FALSE(noCounts.valid);
    EXPECT_TRUE(std::isnan(noCounts.mean));
}

TEST(PeakFit, MedianPeak) {
    // The median and the half width of the central 68 % of a gaussian, its errors those of a gaussian
    TH1D histogram = GaussianSpectrum("median", 20000, 50, 5);
    const auto peak = TRestPeakFit::MedianPeak(histogram, 20, 80, "g0");
    EXPECT_TRUE(peak.valid);
    EXPECT_NEAR(peak.mean, 50, 0.15);
    EXPECT_NEAR(peak.sigma, 5, 0.15);
    EXPECT_NEAR(peak.meanError, std::sqrt(M_PI / 2) * peak.sigma / std::sqrt(20000.), 1e-9);
    EXPECT_NEAR(peak.signal, 20000, 5);
    // Kept in the histogram as a fit: a gaussian in counts per bin (width 1) with the counts of the window
    EXPECT_DOUBLE_EQ(TRestPeakFit::GetPeakMean(histogram, "g0"), peak.mean);
    TF1* stored = histogram.GetFunction("g0");
    ASSERT_NE(stored, nullptr);
    EXPECT_NEAR(stored->Integral(20, 80), 20000, 50);

    // A low energy tail shifts the median less than the mean of the window
    TH1D tail = GaussianSpectrum("tail", 20000, 50, 5);
    TRandom3 random(99);
    for (int i = 0; i < 2000; i++) tail.Fill(random.Uniform(25, 45));
    const auto withTail = TRestPeakFit::MedianPeak(tail, 20, 80, "g0");
    EXPECT_GT(withTail.mean, tail.GetMean() + 0.5);
    EXPECT_NEAR(withTail.mean, 50, 1.5);

    // Not computed with less than 3 bins or no counts
    const auto narrow = TRestPeakFit::MedianPeak(histogram, 50, 51, "g1");
    EXPECT_FALSE(narrow.valid);
    EXPECT_TRUE(std::isnan(narrow.mean));
    TH1D empty = MakeHistogram("emptyMedian");
    const auto noCounts = TRestPeakFit::MedianPeak(empty, 20, 80, "g0");
    EXPECT_FALSE(noCounts.valid);
    EXPECT_TRUE(std::isnan(noCounts.mean));
    EXPECT_EQ(empty.GetFunction("g0"), nullptr);
}

TEST(PeakFit, EstimateWindow) {
    TH1D histogram = MakeHistogram("window");
    histogram.SetBinContent(51, 100);  // maximum at 50.5
    // The peak of 5 keV when the maximum is the peak of 10 keV: at 25.25, +- 10%
    const auto [start, end] = TRestPeakFit::EstimateWindow(histogram, 10, 5, 0.1);
    EXPECT_DOUBLE_EQ(start, 25.25 * 0.9);
    EXPECT_DOUBLE_EQ(end, 25.25 * 1.1);
    // Asymmetric: 20% below and 5% above
    const auto [low, high] = TRestPeakFit::EstimateWindow(histogram, 10, 5, {0.2, 0.05});
    EXPECT_DOUBLE_EQ(low, 25.25 * 0.8);
    EXPECT_DOUBLE_EQ(high, 25.25 * 1.05);
}

TEST(PeakFit, FindPeak) {
    const TH1D histogram = TwoPeaks("twoPeaks");
    // The most prominent one in the whole range, the other one in its half
    const auto highest = TRestPeakFit::FindPeak(histogram, 0, 100);
    ASSERT_TRUE(highest.has_value());
    EXPECT_NEAR(*highest, 30, 1);
    const auto second = TRestPeakFit::FindPeak(histogram, 50, 100);
    ASSERT_TRUE(second.has_value());
    EXPECT_NEAR(*second, 70, 1);
    // Less than 3 bins
    EXPECT_FALSE(TRestPeakFit::FindPeak(histogram, 50, 51).has_value());

    // A flat spectrum has no peaks
    TH1D flat = MakeHistogram("flat");
    for (int bin = 1; bin <= flat.GetNbinsX(); bin++) flat.SetBinContent(bin, 100);
    EXPECT_FALSE(TRestPeakFit::FindPeak(flat, 0, 100).has_value());
}

TEST(PeakFit, FindPeakWindow) {
    const TH1D histogram = TwoPeaks("peakWindow");
    const auto window = TRestPeakFit::FindPeakWindow(histogram, {50, 100}, 0.1);
    ASSERT_TRUE(window.has_value());
    EXPECT_NEAR(window->first, 70 * 0.9, 1);
    EXPECT_NEAR(window->second, 70 * 1.1, 1.2);
    // Asymmetric
    const auto asymmetric = TRestPeakFit::FindPeakWindow(histogram, {50, 100}, {0.2, 0.05});
    ASSERT_TRUE(asymmetric.has_value());
    EXPECT_NEAR(asymmetric->first, 70 * 0.8, 1);
    EXPECT_NEAR(asymmetric->second, 70 * 1.05, 1);
    // Limited to the zone
    const auto limited = TRestPeakFit::FindPeakWindow(histogram, {60, 80}, 0.5);
    ASSERT_TRUE(limited.has_value());
    EXPECT_DOUBLE_EQ(limited->first, 60);
    EXPECT_DOUBLE_EQ(limited->second, 80);

    // A negative peak: the window is still [below, above] it
    TH1D negative("negativeWindow", "", 100, -100, 0);
    for (int i = 0; i < 1000; i++) negative.Fill(-50.5);
    const auto negativeWindow = TRestPeakFit::FindPeakWindow(negative, {-100, 0}, 0.1);
    ASSERT_TRUE(negativeWindow.has_value());
    EXPECT_NEAR(negativeWindow->first, -50.5 * 1.1, 0.5);
    EXPECT_NEAR(negativeWindow->second, -50.5 * 0.9, 0.5);
    EXPECT_LT(negativeWindow->first, negativeWindow->second);

    TH1D flat = MakeHistogram("flatWindow");
    for (int bin = 1; bin <= flat.GetNbinsX(); bin++) flat.SetBinContent(bin, 100);
    EXPECT_FALSE(TRestPeakFit::FindPeakWindow(flat, {0, 100}, 0.1).has_value());
}

TEST(PeakFit, FitLine) {
    TGraph graph;
    graph.SetName("line");
    for (double x : {1., 2., 3., 4.}) graph.AddPoint(x, 2 * x + 1);
    const auto [intercept, slope] = TRestPeakFit::FitLine(graph);
    EXPECT_NEAR(intercept, 1, 1e-6);
    EXPECT_NEAR(slope, 2, 1e-6);
    EXPECT_NE(graph.GetFunction("linearFit"), nullptr);
}

TEST(PeakFit, FitLineRemovesNotFinitePoints) {
    TGraph graph;
    graph.SetName("withNaN");
    graph.AddPoint(1, 3);
    graph.AddPoint(std::nan(""), 4);
    graph.AddPoint(3, 7);
    const auto [intercept, slope] = TRestPeakFit::FitLine(graph);
    EXPECT_EQ(graph.GetN(), 2);
    EXPECT_NEAR(intercept, 1, 1e-6);
    EXPECT_NEAR(slope, 2, 1e-6);
}

TEST(PeakFit, FitLineSinglePointThroughOrigin) {
    // A single point: (0, 0) is added
    TGraph graph;
    graph.SetName("single");
    graph.AddPoint(2, 4);
    const auto [intercept, slope] = TRestPeakFit::FitLine(graph);
    EXPECT_EQ(graph.GetN(), 2);
    EXPECT_NEAR(intercept, 0, 1e-6);
    EXPECT_NEAR(slope, 2, 1e-6);
}

TEST(PeakFit, FitLineErrors) {
    TGraph empty;
    empty.SetName("empty");
    EXPECT_THROW(TRestPeakFit::FitLine(empty), std::runtime_error);

    TGraph onlyNaN;
    onlyNaN.SetName("onlyNaN");
    onlyNaN.AddPoint(std::nan(""), 1);
    EXPECT_THROW(TRestPeakFit::FitLine(onlyNaN), std::runtime_error);

    TGraph sameX;
    sameX.SetName("sameX");
    sameX.AddPoint(1, 1);
    sameX.AddPoint(1, 2);
    EXPECT_THROW(TRestPeakFit::FitLine(sameX), std::runtime_error);
}
