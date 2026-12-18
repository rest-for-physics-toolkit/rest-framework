#ifndef RestDetector_TRestDetectorResponseBins
#define RestDetector_TRestDetectorResponseBins

#include <TRandom.h>

#include <algorithm>
#include <cmath>
#include <vector>

/// Internal to the library (not installed): the binned tables of TRestDetectorDriftResponse and
/// TRestDetectorAmplificationResponse.
namespace TRestDetectorResponseBins {

/// Bin of a value in [min, max] with n bins (0 if the range is empty)
inline int Bin(double value, double min, double max, int n) {
    if (!(max > min)) return 0;
    const int bin = static_cast<int>(std::floor((value - min) / (max - min) * n));
    return std::clamp(bin, 0, n - 1);
}

/// A value sampled from counts over [min, max]: a bin with its counts, uniform within it
inline double Sample(const std::vector<int>& counts, double min, double max, TRandom& random) {
    long total = 0;
    for (const int count : counts) total += count;
    if (total <= 0 || !(max > min)) return min;
    long target = static_cast<long>(random.Uniform() * total);
    size_t bin = 0;
    for (; bin + 1 < counts.size(); bin++) {
        if (target < counts[bin]) break;
        target -= counts[bin];
    }
    const double width = (max - min) / counts.size();
    return min + (bin + random.Uniform()) * width;
}

}  // namespace TRestDetectorResponseBins

#endif
