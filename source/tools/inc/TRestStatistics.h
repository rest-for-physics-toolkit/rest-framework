#ifndef REST_TRestStatistics
#define REST_TRestStatistics

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

/// \brief Small numeric helpers shared by the processes, each with one documented convention: the median,
/// a quantile with linear interpolation and a linear interpolation in a table. Header only.
///
/// \author JuanAn García <juanangp@unizar.es>
namespace TRestStatistics {

/// \brief Median of the values: the middle one, or the mean of the two middle ones for an even number, as
/// TMath::Median (`0.5 * (a + b)` with the type of the values, so a sum of two floats is a float); 0 without
/// values. The values are taken by copy (partially sorted).
template <typename T>
double Median(std::vector<T> values) {
    const size_t n = values.size();
    if (n == 0) return 0;
    const size_t half = n / 2;
    std::nth_element(values.begin(), values.begin() + half, values.end());
    if (n % 2 == 1) return values[half];
    // The lower middle: the largest of the values before the upper one
    const T lower = *std::max_element(values.begin(), values.begin() + half);
    return 0.5 * (lower + values[half]);
}

/// \brief Quantile of sorted values (not empty) for a fraction in [0, 1], with linear interpolation between
/// the closest values (the position fraction * (n - 1), the default of R and numpy).
inline double Quantile(const std::vector<double>& sorted, double fraction) {
    const double position = fraction * static_cast<double>(sorted.size() - 1);
    const auto index = static_cast<size_t>(std::floor(position));
    if (index + 1 >= sorted.size()) return sorted.back();
    const double weight = position - static_cast<double>(index);
    return sorted[index] + weight * (sorted[index + 1] - sorted[index]);
}

/// \brief Linear interpolation of the table (xs increasing, ys of the same size, not empty) at x, the first
/// or last value out of the range of xs.
inline double InterpolateLinear(const std::vector<double>& xs, const std::vector<double>& ys, double x) {
    if (xs.size() == 1 || x <= xs.front()) return ys.front();
    if (x >= xs.back()) return ys.back();
    const size_t i = std::upper_bound(xs.begin(), xs.end(), x) - xs.begin() - 1;
    const double t = (x - xs[i]) / (xs[i + 1] - xs[i]);
    return ys[i] + t * (ys[i + 1] - ys[i]);
}

}  // namespace TRestStatistics

#endif
