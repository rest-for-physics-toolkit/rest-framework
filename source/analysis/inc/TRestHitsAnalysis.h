#ifndef TRESTHITSANALYSIS_H
#define TRESTHITSANALYSIS_H

#include <array>
#include <cstddef>
#include <vector>

#include "Math/Vector3D.h"

/// This namespace defines generic functions to analyse sets of hits (or track nodes), given as positions
/// and, when needed, their energies (same order), so they can be used with any hits container (e.g.
/// TRestHits::GetPoints and TRestHits::GetEnergies).
///
/// 2D (or 1D) hits: the distances are computed with the three coordinates, so the undefined ones must
/// have the same value in all the points (TRestHits::GetPoints sets them to 0), which gives the distance
/// in the projection the hits define. FindClusters instead takes the coordinates to use.
///
/// \author Javier Galán <javier.galan@unizar.es>
/// \author JuanAn García <juanangp@unizar.es>
/// \author Cristina Margalejo <cmargalejo@unizar.es>
namespace TRestHitsAnalysis {

/// Position of a hit or node
using XYZVector = ROOT::Math::XYZVector;

/// \brief Groups the points in clusters: two points closer than `distance` belong to the same cluster,
/// and so do the points connected through a chain of such pairs. The distance only uses the coordinates
/// enabled in `coordinates` (e.g. {true, false, true} for XZ hits), the others are ignored (they can be
/// NaN, as in the hit positions). The points are placed in cells of side `distance`, so each point is only
/// compared with those of its cell and the adjacent ones (time growing with the number of points, not with
/// its square).
/// \return The clusters as indices of `points`, each one in increasing order, ordered by their first
/// index. With distance <= 0 every point is a cluster.
std::vector<std::vector<size_t>> FindClusters(const std::vector<XYZVector>& points, double distance,
                                              const std::array<bool, 3>& coordinates = {true, true, true});

/// \brief Order of the points along the shortest path through all of them (travelling salesman), open
/// (from any point to any other) or, with `cyclic`, closed (back to the first point). Exact (Held-Karp
/// dynamic programming) up to `maxExactPoints` points (at most 16, time and memory grow as 2^n);
/// with more points, nearest neighbour paths (from every point, or from the farthest point from the
/// centroid with more than 200 points) improved with 2-opt (reversing segments while the path gets
/// shorter), which is not always the shortest one.
/// \return Indices of `points` in the order of the path (the input order with less than 3 points).
std::vector<size_t> GetShortestPath(const std::vector<XYZVector>& points, bool cyclic = false,
                                    size_t maxExactPoints = 12);

/// \brief A point with energy, e.g. a node of a reduced track.
struct Node {
    XYZVector position;  ///< Energy weighted mean position of its points
    double energy = 0;   ///< Sum of the energies of its points
    XYZVector sigma;     ///< Energy weighted spread (standard deviation) of its points in each coordinate
};

/// \brief Reduces the points to nodes with k-means, starting from the given nodes (`centroids`), as legacy
/// TRestVolumeHits::kMeansClustering: each node is the energy weighted mean of the points closest to it,
/// its energy their sum and its sigma their energy weighted spread, including their own `sigmas` (if given,
/// same order as the points, as MergePoints). With `fixBoundaries`, the first and last nodes stay where
/// they are, with no points, energy nor sigma.
/// \return The nodes in order, without the empty ones (except the fixed boundaries). Empty if there are
/// less than two centroids, no points, or not an energy per point.
std::vector<Node> KMeansClustering(const std::vector<XYZVector>& points, const std::vector<double>& energies,
                                   const std::vector<XYZVector>& centroids, int maxIt = 100,
                                   bool fixBoundaries = false, const std::vector<XYZVector>& sigmas = {});

/// \brief Reduces the points to nodes merging the close ones, as legacy TRestTrackReductionProcess: the
/// pairs of nodes closer than a distance are merged (energy weighted position, summed energy) until
/// there are none, starting with `startingDistance` and multiplying it by `distanceStepFactor` while it is
/// below `minimumDistance` or there are more than `maxNodes` nodes (at least 1). The sigma of each node is
/// the energy weighted spread of its points, including their own `sigmas` (if given, same order as the
/// points), e.g. for points that are already nodes. The points with a non-finite coordinate or energy are
/// left out (in no node).
/// \return The nodes, in the order of their first point. Empty without (finite) points. Throws if
/// startingDistance <= 0 or distanceStepFactor <= 1.
std::vector<Node> MergePoints(const std::vector<XYZVector>& points, const std::vector<double>& energies,
                              double startingDistance, double minimumDistance, double distanceStepFactor,
                              size_t maxNodes, const std::vector<XYZVector>& sigmas = {});

/// \brief Segment of the line that best fits the points: through their energy weighted mean, along the
/// direction of largest spread (principal axis of the energy weighted covariance, i.e. the line
/// minimizing the squared distances to it), between the extreme projections of the points on it. Works
/// for 1D, 2D and 3D points: the coordinates the points do not define must have the same value in all of
/// them (TRestHits::GetPoints sets them to 0), the line then stays in the projection they define.
/// \return False (first and last unchanged) if there are no points or no energy. Both at the mean for a
/// single point.
bool GetLine(const std::vector<XYZVector>& points, const std::vector<double>& energies, XYZVector& first,
             XYZVector& last);

/// \brief `nodes` equally spaced points along the line that best fits the points (GetLine), from one
/// extreme to the other.
/// \return The nodes in order along the line. Empty if nodes < 2, there are no points or no energy.
std::vector<XYZVector> GetLineNodes(const std::vector<XYZVector>& points, const std::vector<double>& energies,
                                    int nodes);

/// \brief How far the points are from a line: energy weighted RMS distance of the points to the line that
/// best fits them (GetLine), 0 for a line. Same conditions on the undefined coordinates as GetLine.
/// \return -1 if there are no points or no energy.
double GetLineResidual(const std::vector<XYZVector>& points, const std::vector<double>& energies);

/// \brief Origin and end of a track given by its points in order: the end is the extreme (first or last
/// point) on the half of the track with more energy (the Bragg peak), the origin the other one. The halves
/// split the projections of the points on the segment from the first to the last point (the point order
/// for a single point or coinciding extremes). Using the energy of each half instead of the most
/// energetic point (legacy) keeps a single noisy point from reversing the track.
/// \return The energy asymmetry of the halves, (E_end - E_origin) / (E_end + E_origin), from 0 (no
/// preferred direction, origin = first point) to 1: how reliable the direction is. 0 without energy, or
/// without an energy per point.
double GetTrackEnds(const std::vector<XYZVector>& points, const std::vector<double>& energies,
                    XYZVector& origin, XYZVector& end);

/// \brief Size of the distribution of one coordinate of the points (`values`, e.g. strip positions) from
/// a gaussian fit of their energy, with the total energy as integral: centre and sigma are fitted by least
/// squares.
/// * Strips (`resolution` 0): the energy of each position (the hits at the same one added) is the gaussian
///   integrated over its strip, of width the smallest distance between positions (the pitch), including
///   the strips without energy between the first and last position and one beyond each; only the strips
///   within 9 sigmas of the centre are evaluated (the others expect no energy). A gaussian evaluated at the
///   strip centres (legacy) has no well defined minimum with a few strips; integrated over them, three
///   strips with energy determine it (with two, any sigma below the pitch fits).
/// * Continuous (`resolution` > 0, e.g. the drift distance, from the time of each pulse): each position is
///   a point; the points and the gaussian are both smoothed with a gaussian of width `resolution` (without
///   it, strips of width -> 0, a point with a third of the energy is fitted by sigma -> 0) and their least
///   squares minimized, in a time that depends on the number of points. sigma is the width of the
///   distribution without the resolution.
///
/// The minimization is deterministic (scans in log(sigma), from the pitch or the resolution / 100 to the
/// extent, and in the centre, refined by golden section searches), without Minuit, so the result is the
/// same on every platform.
/// \return The fitted sigma, 0 without points, -1 without result: fewer than three positions with more
/// than 1% of the energy of the largest one, no positive total energy, or the best sigma at the extent of
/// the points (the energy does not decrease away from the centre).
double GetGaussSigma(const std::vector<double>& values, const std::vector<double>& energies,
                     double resolution = 0);

/// \brief Mean twist of the points [n, m) in order (m = 0 or beyond them: up to the last one), as legacy
/// TRestHits::GetHitsTwist: (1 - cos(angle)) / 2 at each inner point, from the directions to the next
/// point. 0 with less than 2 points, -1 with no inner points.
double GetTwist(const std::vector<XYZVector>& points, size_t n = 0, size_t m = 0);

/// \brief GetTwist weighted at each inner point with the energy differences with its neighbours, as
/// legacy TRestHits::GetHitsTwistWeighted. 0 without an energy per point.
double GetTwistWeighted(const std::vector<XYZVector>& points, const std::vector<double>& energies,
                        size_t n = 0, size_t m = 0);

}  // namespace TRestHitsAnalysis

#endif
