/// TRestPulseShapeAnalysis: noise generation (white, sinusoidal, shaped) and the shaping responses

#include <TMath.h>
#include <TRandom.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <type_traits>

#include "TRestPulseShapeAnalysis.h"

namespace {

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
    // exp(-5) is 0.7 % of the integral of the exponential, the shapers fall faster
    if (type == "exponential") return {0, 10};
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
