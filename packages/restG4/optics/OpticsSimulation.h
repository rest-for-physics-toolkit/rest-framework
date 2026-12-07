#ifndef RESTG4OPTICS_OPTICSSIMULATION_H
#define RESTG4OPTICS_OPTICSSIMULATION_H

#include <yaml-cpp/yaml.h>

#include <string>

#include "TRestGeant4OpticsManager.h"

/// \brief Simulation of the optical response of a TRestGeant4OpticsManager with the optical physics of
/// Geant4 (restG4Optics, packages/restG4/README.md):
///
/// - The volumes are found in the geometry as TRestGDMLReadout does (TGeo, the resolved GDML): a regular
///   expression searched in the paths of the nodes, exactly one match (for readoutVolume, exactly one in
///   the parent of the scintillator); the distance to the readout is to the origin of the readout volume.
/// - The emission points: for `fibre`, at the distances TRestGeant4OpticsFibre::GetDistances from the axis
///   of the fibre (a tube), along its local x axis at its middle; for `scintillator`, uniform in the volume
///   (its daughters excluded), drawn with TRandom3 from the seed. A Geant4 event emits the photons of a point
///   (for `fibre`, in events of at most 1000 photons), isotropic, randomly polarised, with the emission
///   spectrum (SCINTILLATIONCOMPONENT1) of the material at the point; the random engine of Geant4 is
///   re-seeded at each event with TRestGeant4OpticsManager::GetSeed(event): the same result with any number
///   of threads.
/// - A photon is detected (and killed) when, for `fibre`, a step from inside the fibre ends on one of its
///   end faces; for `scintillator`, it enters the readout volume (or a daughter of it). The arrival time is
///   the global time of Geant4 (with the re-emission delays of the wavelength shifters).
///
/// \param manager configuration
/// \param gdmlFile the GDML file (path from the launch directory)
/// \param threads worker threads of Geant4 (0: serial)
/// \param geometry filled with what was taken from the geometry (paths, fibre radius and half length,
/// readout position, events)
/// \return the response (photons emitted and detected per bin of the distance)
TRestGeant4OpticsResponse SimulateOpticalResponse(const TRestGeant4OpticsManager& manager,
                                                  const std::string& gdmlFile, int threads,
                                                  YAML::Node& geometry);

#endif
