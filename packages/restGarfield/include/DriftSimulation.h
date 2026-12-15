#ifndef RESTGARFIELD_DRIFTSIMULATION_H
#define RESTGARFIELD_DRIFTSIMULATION_H

/// \file DriftSimulation.h
/// \brief Drift responses of restGarfield in field maps (TRestDetectorDriftResponse), computed with
/// Garfield++ AvalancheMC.

class TRestDetectorDriftResponse;
class TRestDetectorMedium;
class TRestDetectorReadout;
class TRestDetectorTransportTable;

/// \brief Computes the drift response of a configuration (see TRestDetectorDriftResponse): the field map
/// (LoadCSTFieldMap) with the Garfield gas of the transport table at the pressure of the medium
/// (CreateGasFromTable), the drift region cut at the boundary plane (the readout normal must be along x, y or
/// z), and `electrons` electrons drifted with AvalancheMC from each node of the grid. An electron arrives if
/// it ends on the boundary plane; its displacement from the node projected on that plane (along PlaneAxes of
/// the readout normal) and its drift time fill the histograms of the node. The electrons of a node on or
/// below the boundary plane all arrive at once, without displacement (their drift is the amplification's); a
/// node outside the field map has no arrivals. The random numbers of each node are seeded from `seed` and
/// the node (SeedGarfield; seed 0: a random one, set in the response). Fills the response (nodes, medium,
/// pressure, temperature, transport table and seed); nothing is written.
///
/// \param medium Gas medium of the response (its pressure and temperature).
/// \param table Transport table of the medium (e.g. read from its medium file).
/// \param readout Readout of the detector: distance to the readout and normal.
/// \param response Configuration of the response, filled.
/// \param verbose Print the progress.
/// \param jobs Processes (fork) sharing the nodes, every jobs-th node each (Garfield++ is not thread safe);
/// 1: in this process. The response does not depend on it.
/// \throws std::runtime_error if the field map cannot be loaded, the readout has no distance or its normal
/// is not along an axis, the field map is not above the boundary plane, or a process fails.
void ComputeDriftResponse(const TRestDetectorMedium& medium, const TRestDetectorTransportTable& table,
                          const TRestDetectorReadout& readout, TRestDetectorDriftResponse& response,
                          bool verbose, int jobs = 1);

/// \brief Sets the ranges of the grid not given (xRange, yRange or zRange [0, 0]) along the axes of the
/// readout plane: the extent of the readout channels (TRestDetectorReadout::GetChannelsBoundingBox) plus the
/// `margin` of the response on each side. The range along the readout normal must be given.
///
/// \param response Configuration of the response, its ranges set.
/// \param readout Readout of the detector.
/// \throws std::runtime_error if a range is needed and the readout has no channels, no normal, a normal not
/// along x, y or z, or the range along the normal is not given.
void SetGridOnReadout(TRestDetectorDriftResponse& response, const TRestDetectorReadout& readout);

/// \brief Computes the drift response of a configuration and writes it to its responseFile (skipped if the
/// file exists, unless overwrite): the readout from the TRestDetectorReadoutManager of the `readouts` YAML
/// file (`readout`, or its data readout) and the transport table `transportTable` of the medium file (or its
/// only table), then SetGridOnReadout and ComputeDriftResponse.
///
/// \param medium Gas medium of the response, with its medium file.
/// \param response Configuration of the response (the `drift` section of TRestDetectorTransportManager).
/// \param verbose Print the progress.
/// \param jobs Processes sharing the nodes (`--jobs` of restGarfield).
/// \throws std::runtime_error if there is no readouts file or readout, the medium file has no transport
/// table (or several and no transportTable), or ComputeDriftResponse fails.
void RunDriftResponse(const TRestDetectorMedium& medium, TRestDetectorDriftResponse& response, bool verbose,
                      int jobs = 1);

#endif
