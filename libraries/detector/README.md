# The detector library

This library is used to define the detector: the readout topology (Micromegas planes or GDML volumes) that
maps positions to channels, and the medium with its charge and light response. It also implements the
processes of event reconstruction from real detector data (signal shaping, recovery, peak finding, signals
to hits, drift coordinate from the time) and of emulation of the physical response of the detector
(electron drift and diffusion, avalanche, smearing, scintillation, light collection, photosensors, spatial
transformations, hits to signals).

The detector library (`RestDetector`) describes the detector of rest-for-physics-toolkit and the processing of
its events in physical units: the hits (energy deposits, drifted electrons or reconstructed positions) and the
signals of the readout channels, the readouts that map positions to channels, the medium with its charge and
light responses and the transport and gain tables computed by restGarfield, the processes that go from hits to
signals (simulation) and from signals to hits (reconstruction), and the gain map of datasets. The conversions
from and to other libraries (Geant4 events, raw signals, tracks) are in the [connectors
library](../connectors/README.md).

## Events

| Class | Description |
| --- | --- |
| `TRestDetectorHitsEvent` | Event with a flat list of hits: position, energy, time and type (the coordinates each hit defines: XYZ, XZ, YZ...), with the hit analysis of `TRestHits` (branches `fHitX`, `fHitY`, `fHitZ`, `fHitTime`, `fHitEnergy`, `fHitType`, `fHitParticleID`: PDG code of the Geant4 track, 0 if unknown). |
| `TRestDetectorSignalEvent` | Event with the signals of the readout channels: (time, amplitude) points in double precision, identified by the DAQ channel (branches `fSigTime`, `fSigAmplitude`, `fSigIDs`, `fSigOffsets`). |
| `TRestDetectorSignal` | Lightweight view of one signal of a `TRestDetectorSignalEvent` (points, graph, sort, addition, scaling). |
| `TRestDetectorSignalData` | Contiguous storage of the points, IDs and offsets shared by the signal views. |

## Readouts

A readout gives the channel of a position and the position of a channel, the distance to the readout
(drift) and the adjacent channels. It is built once from its YAML (geometry and a decoding file of
`daqChannel physicalID` rows) and exported to a ROOT file with a macro; the pipelines import it with a
`TRestDetectorReadoutManager`, which also stores it in the output files.

| Class | Description |
| --- | --- |
| `TRestDetectorReadout` | Abstract base: ROOT `TGeoManager` geometry, decoding physical ID ↔ DAQ ID, position lookup (in the geometry, from several threads at the same time when its shapes allow it), distance to the readout, export/import to ROOT files, 3D views. |
| `TRestMicromegasReadout` | Micromegas strip plane (X and Y strips of interleaved pixels) with `nChannels`, `pitch`, position (`positionRelative`, the centre of the strips), normal along an axis (X, Y or Z; the strips measure the two other axes), rotation about the normal through that centre and the drift volume (`gasThickness`, the cathode). |
| `TRestMicromegasReadoutParameters` | The `readoutParameters` of a `TRestMicromegasReadout`. |
| `TRestGDMLReadout` | Readout taken from the GDML geometry of the simulation (e.g. vetoes): channels selected by regular expressions on the volume paths, with an optional readout volume (light guide) for the light attenuation. |
| `TRestGDMLReadoutParameters`, `TRestGDMLReadoutInfo` | The `readoutParameters` of a `TRestGDMLReadout` and each group of channels (`volume`, `readoutVolume`, `offset`, `multiplier`). |
| `TRestFibreReadout` | Scintillator crossed by families of parallel fibres (e.g. LiquidO): box (`size`, `position`) and, per family, axis, pitch, offset, GDML volume and `readoutEnd` (`+`, `-` or `both`: a channel per read end; `+-` or `-+` with `alternateAxis`: one end, alternating by whole rows or columns); the closest fibre to a position, the fibres within a distance, the read end of a channel, the distance along the fibre to it and the guided light paths (direct, and reflected at the end not read), and the placements of the fibres for the GDML of the simulation. |
| `TRestFibreReadoutParameters`, `TRestFibreFamily` | The `readoutParameters` of a `TRestFibreReadout` and each family of fibres (`fibres`). |
| `TRestDetectorReadoutManager` | Imports the readouts of a run or dataset from their ROOT files and selects the readout of the data (`readout`); used by the processes and the gain map. |
| `TRestReadoutInfo` | One readout to import: `instanceName`, `decodingName`, `inputFileName`. |

## Medium, responses and tables

| Class | Description |
| --- | --- |
| `TRestDetectorMedium` | A material (gas, liquid or solid) at its pressure and temperature, with its medium file (tables of restGarfield) and its responses (`charge`, `light`, `wls`: wavelength shifting with `attenuationLength`, `lightSpeed`, `decayTime` and `endReflectivity` of the ends not read, e.g. WLS fibres). |
| `TRestDetectorChargeResponse` | Ionisation (W-value, Fano factor), electron transport at the drift field (from the tables or fixed parameters) and avalanche gain tables of a medium. |
| `TRestDetectorScintillationProfile` | One entry of the `scintillation` list of a light response: the particles it applies to (`particles`, REST_Particles names or `ion`; none: the default profile) and its `components`. |
| `TRestDetectorScintillationComponent` | One component of a scintillation profile: `fraction` of the photons, `riseTime` and `decayTime` of their emission. |
| `TRestDetectorWLSResponse` | The `wls` response of a medium (wavelength shifter, e.g. the fibres of LiquidO): `attenuationLength` and `lightSpeed` of the guided light, `decayTime` of the re-emission and `endReflectivity` of the ends not read; used by `TRestDetectorLightCollectionProcess` (`wlsMedium`). |
| `TRestDetectorLightResponse` | Scintillation light of a medium: light yield (photons per keV), `scintillation` time profiles per particle (components with `fraction`, `riseTime`, `decayTime`; the one without `particles` is the default) and propagation to the readout in a transparent scintillator (attenuation length and effective light speed). |
| `TRestDetectorTransportTable` | Drift velocity, diffusion, Townsend and attachment coefficients versus the field (configuration of restGarfield and one table of the medium file), scaled with E/p for gases. |
| `TRestDetectorGainTable` | Transparency (fraction of the avalanches reaching the anode), mean avalanche gain and Polya parameter of those avalanches versus the amplification field for a gap (configuration of restGarfield and one table of the medium file). |
| `TRestDetectorDriftResponse` | Drift response in a non-uniform field computed by restGarfield from a field map (`drift` section): on a grid of start points, the fraction of electrons reaching the plane above the readout and the histograms of their displacement on the readout plane and of their drift time; interpolated and sampled by `TRestDetectorHitsDriftProcess` (`responseFile`). |
| `TRestDetectorAmplificationResponse` | Amplification response in the field maps of a unit cell (e.g. a microbulk Micromegas) computed by restGarfield (`amplification` section): the transparency (fraction of the electrons amplified) and the histograms of the avalanche size and of the time to the anode, the map of the transparency and mean size versus the start point in the cell (`cellBins`) and the sigma of the charge sharing between pads (`GetSharingSigma`); sampled by `TRestDetectorAvalancheProcess` (`responseFile`). |
| `TRestDetectorTransportManager` | Top section of a restGarfield configuration: a medium, the transport and gain tables and the drift responses to compute for it. |

## Processes

Hits processes (`TRestDetectorHitsEvent` to `TRestDetectorHitsEvent`):

| Class | Description |
| --- | --- |
| `TRestDetectorHitsDriftProcess` | Converts the energy of the hits into ionisation electrons (Fano or Poisson fluctuations) and drifts them to the readout with the diffusion and attachment of the medium: hits on the readout plane at their arrival time (drift velocity of the medium). Every electron by default; `maxHits` > 0: at most that many per event, macro-electrons with the charge of several above it (faster, but the charge of each channel fluctuates more). `transSpread`/`longSpread`: constant gaussian spreads (mm) of each electron along the readout plane and along the drift (in its arrival time), added to the diffusion (widths that do not depend on the drift distance, e.g. avalanche, electronics). `diffusion: false`: each hit projected whole on the readout at its drift time (charge fluctuation and mean attachment kept). Special simulations with a field map: `responseFile`, a `TRestDetectorDriftResponse` instead of the drift field of the medium (each electron survives with the arrived fraction at its position and reaches the readout plane with a displacement and a drift time sampled from the response; hits outside its grid removed). `driftVelocity`, `longDiff`, `transDiff`, `attachment`: those of the medium unless given (written with the values used). Observable `NHitsOutside` (hits removed out of the drift volume or of the response grid). |
| `TRestDetectorHitsTimeProjectionProcess` | Inverse of the drift: the coordinate along the readout normal from the time of the hits (`driftVelocity`, or the one of the medium), e.g. after `TRestDetectorSignalToHitsProcess`; an X strip hit becomes XZ. Observable `NHitsWithoutDrift`. |
| `TRestDetectorAvalancheProcess` | Multiplies the drifted electrons by the avalanche gain of the amplification gap, with Polya fluctuations, from a gain table of the medium, each electron amplified with the transparency of the table (`gain`, `theta` and `transparency` given: used instead; `gain` and `theta` given without a table). Special simulations with a field map: `responseFile`, a `TRestDetectorAmplificationResponse` (each electron amplified with its transparency, its gain and the time to the anode sampled from the response; with the map of the cell, the transparency and the mean gain of the position of the hit in its pixel of the readout, `TRestDetectorReadout::GetPixelPosition`, whatever the rotations of the readout; charge sharing between pads, each hit displaced in the readout plane by the Gaussian `GetSharingSigma` of the response; `transparency` and `sharingSigma` given: used instead of those of the response). |
| `TRestDetectorHitsSmearingProcess` | Applies the energy resolution of the detector (one gaussian gain per event): a square root law pivoting on `energyReference`/`resolutionReference` (FWHM %), optionally without the Fano part, plus `constantTerm` (FWHM % independent of the energy, e.g. the non-uniformity of the gain, in quadrature). |
| `TRestDetectorHitsTransformationProcess` | Scales the energy and mirrors, rotates and translates the hit positions. |
| `TRestDetectorScintillationProcess` | Primary scintillation: the energy of each hit becomes scintillation photons, Poisson(E · lightYield of the medium). Observable `NPhotons`. |
| `TRestDetectorLightCollectionProcess` | Collection of the photons by the readout channels and their photoelectrons (`quantumEfficiency` of the photosensors, binomial), with a model per scintillator: `localCapture` (opaque, e.g. LiquidO: the channels within `maxDistance` capture them with `captureProbability(r)`, a formula or a graph of an optical simulation, multinomial, the probabilities of the channels of a position adding up to 1 at most, checked at InitProcess; with `wlsMedium`, `captureProbability` is the capture by the fibre and the light goes half in each direction, attenuated and delayed along the fibre to its read end by the `wls` response of the fibres, the half going to an end not read reflected with `endReflectivity`) or `attenuation` (transparent, e.g. vetoes: the photons reach the readout of their channel attenuated and delayed with the distance, light response of the medium, and a fraction `collectionEfficiency` of them, the losses at the walls and in the light guide; or `collectionProbability`, a formula or a graph of the distance to the readout, e.g. from restG4Optics, for any shape such as a NaI crystal, instead of both; `channelResponses` gives another one to the channels of some volumes, e.g. each length of the vetoes). The curves read from files, with the generator of the file, are written to the metadata of the process (`responses`). Each photoelectron is a hit of charge 1 with its time (the arrival time plus the emission time sampled from the scintillation profile of its particle, `scintillation` of the medium with `light`, and the re-emission delay of the `wls` response of `wlsMedium`); `TRestDetectorPhotosensorProcess` gives the response of the photosensor, `TRestDetectorHitsToSignalProcess` the signals and `TRestDetectorSignalShapingProcess` (single photoelectron response, e.g. `exponential` of a few ns for a PMT) the pulses with the decay of the scintillation. Observables `NPhotoelectrons`, `NHitsWithoutChannel`. Replaces legacy `TRestDetectorLightAttenuationProcess`. |
| `TRestDetectorPhotosensorProcess` | Response of the photosensors (SiPM, PMT) to the photoelectrons of `TRestDetectorLightCollectionProcess`: a hit per avalanche, with the Gaussian `timeJitter` (transit time spread) and the charge Gauss(1, `gainSpread`), plus the dark counts of every channel (`darkCountRate` in `darkCountWindow`), the optical crosstalk of a SiPM (`crosstalkProbability`, chained), the afterpulses (`afterpulseProbability`, delay exponential of `afterpulseDelay` for a SiPM or Gaussian with `afterpulseSpread` for the ions of a PMT) and the saturation of the `cells` of a SiPM (an avalanche on a cell that fired less than `cellRecoveryTime` before is lost). The effects left at 0 are off. Observables `NAvalanches`, `NDarkCounts`, `NCrosstalk`, `NAfterpulses`, `NSaturationLosses`. |
| `TRestDetectorHitsAnalysisProcess` | Observables of the hits: number, energy, mean position, sigma, skewness, gaussian sigma, fiducial energy, and per projection with balances. |

Signal processes:

| Class | Input → output | Description |
| --- | --- | --- |
| `TRestDetectorHitsToSignalProcess` | hits → signals | Generic: adds the energy of each hit to the signal of the channel at its position, at its time (no drift: the hits are already on the readout, e.g. after `TRestDetectorHitsDriftProcess`); `deadChannels` (DAQ IDs, e.g. floating strips) collect no charge, a fraction `deadChannelTransfer` of it going to the live channels around (the rest lost); `channelGains` (a dataset of `TRestDataSetChannelGain`) multiplies the charge of each channel by its relative gain measured in the data; observables `NHitsRejected`, `NHitsDead`. |
| `TRestDetectorSignalShapingProcess` | signals → signals | Convolves the signals with the response of the electronics in physical time units (gaus, exponential, shaper, shaperSin). |
| `TRestDetectorSignalRecoveryProcess` | signals → signals | Recovers the signals of dead channels from their adjacent channels, preserving the charge. |
| `TRestDetectorSignalPeaksFinderProcess` | signals → signals | Finds the peaks of all the signals and groups them in time coincidence windows (observables of the peaks and windows). |
| `TRestDetectorSignalToHitsProcess` | signals → hits | Generic: hits at the channel positions with the energy and time of the pulses (methods `tripleMaxAverage`, `gaussFit`, `integral`, `intWindow`...); the drift coordinate is added by `TRestDetectorHitsTimeProjectionProcess`. Observable `NSignalsWithoutChannel` (signals of channels not in the readout, no hits). |

The configuration keys, the observables and a YAML example of each process are given in its class
documentation.

### Chains

`TRestDetectorHitsToSignalProcess` and `TRestDetectorSignalToHitsProcess` are generic (channel, energy and
time, the same for charge and light); the physics of each detector is in its own processes, which find
the medium by the response they use (`charge`, `light` or `wls`): with `medium` (or `wlsMedium`) that
one, without it the only medium with that response, so a gas, a scintillator and its fibres need no names
unless two media have the same response.

| Detector | Simulation (Geant4 hits → signals) | Analysis (signals → hits; data and simulated raw signals) |
| --- | --- | --- |
| Charge (TPC, Micromegas) | `TRestDetectorHitsDriftProcess` (electrons on the readout plane at their arrival time), `TRestDetectorHitsSmearingProcess` or `TRestDetectorAvalancheProcess`, `TRestDetectorHitsToSignalProcess`, `TRestDetectorSignalShapingProcess` | `TRestDetectorSignalToHitsProcess`, `TRestDetectorHitsTimeProjectionProcess` (drift coordinate from the time) |
| Light (scintillators, fibres) | `TRestDetectorScintillationProcess`, `TRestDetectorLightCollectionProcess` (photoelectrons with their time), `TRestDetectorPhotosensorProcess` (time jitter and charge of the avalanche), `TRestDetectorHitsToSignalProcess`, `TRestDetectorSignalShapingProcess` | `TRestDetectorSignalToHitsProcess` (e.g. `integral` or `onlyMax`) |

The conversions to raw signals and back (`TRestDetectorSignalToRawSignalProcess`,
`TRestRawToDetectorSignalProcess`) are in the [connectors library](../connectors/README.md).

## Datasets

| Class | Description |
| --- | --- |
| `TRestDataSetTardis` | Dataset process (`TRestDataSetProcessManager`): adds `<name>_timeDelay`, the time since the previous event in chronological order across the runs, or with `channels` since the previous event in the same channels of the readout (neighbours within `channelTolerance`, each group of channels: X and Y strips, fibre families), optionally only since the events with `previousObservable` over `previousThreshold` (e.g. high energy events); its `cuts` filter the dataset. |
| `TRestDataSetChannelGain` | Dataset process (`TRestDataSetProcessManager`): relative gain of each channel from the events of a peak (the amplitudes of the signals, `rawToSignal_SignalsID` and `rawToSignal_SignalsMaxAmplitude`), least squares with the corrected amplitudes of each group of channels (X and Y strips, from the readout of the reference) adding up to the same value; `excludeChannels` (e.g. dead), `minEntries`; results `channels`, `gains` (amplitudes proportional to them); column `<name>_Amplitudes` (divided by the gains). Given to the simulation by `TRestDetectorHitsToSignalProcess` (`channelGains`); the data are not corrected for them (`TRestDataSetGainMap` corrects the energy by position). Replaces legacy `TRestDetectorSingleChannelAnalysisProcess`. |
| `TRestDataSetGainMap` | Dataset process (`TRestDataSetProcessManager`): divides the extent of the readout in segments, fits the calibration peaks of each segment and adds the columns of the energy calibrated per segment and with the whole readout; segments with few entries (`minEntries`), no peak, bad fits or a gain beyond `maxGainDeviation` rejected (calibrated with the whole readout, result `rejected`); the relative gain of the segments (TH2D `relativeGain_<peak>`, `GetGainMap`) stored in the dataset; refits and drawings in restRoot. `peakEstimator: median` (the median of the window of each peak instead of a fit, for segments of few entries or asymmetric peaks) and `fillRejected` (a rejected segment calibrated with its valid neighbours). Applied to the hits of the tracks by `TRestTrackGainMapProcess` (connectors library). |

## Macros

The macros are compiled and available in `restRoot` (called directly, without `.L`).

| Macro | Description |
| --- | --- |
| `REST_Detector_GenerateMicromegasReadout(yamlFile, outputFile, decodingName, checkOverlaps)` | Builds a `TRestMicromegasReadout` from the `readout` section of a YAML file and exports it (decoding `decodingName`, `nominal_decoding` by default) to a ROOT file. With `checkOverlaps`, nothing is written if the geometry has overlaps. Returns 0, or 1 on any error. |
| `REST_Detector_GenerateFibreReadout(yamlFile, outputFile, gdmlFile, decodingName, checkOverlaps)` | Same for a `TRestFibreReadout` (identity decoding without `decodingFile`); with `gdmlFile`, also writes the placements of the fibres to include in the GDML of the simulation as an external entity. |
| `REST_Detector_GenerateGDMLReadout(yamlFile, outputFile, decodingName, checkOverlaps)` | Same for a `TRestGDMLReadout` (decoding `veto_decoding` by default; default files those of `libraries/detector/examples`, from the repository root). |
| `REST_Detector_GenerateReadouts(yamlFile, outputFile, decodingName, checkOverlaps)` | Builds every readout section of a YAML file (`TRestMicromegasReadout`, `TRestGDMLReadout`, `TRestFibreReadout`, e.g. the planes of a detector) and exports them all to the same ROOT file (a single readout file per project; the manager has one entry per readout with the same `inputFileName`). The fibre placements go to `<readout name>_fibres.xml` next to the output. The `decodings` of a readout (name and decoding file) are stored besides the one of `decodingFile`. Returns 0, or 1 on any error (the output file is then removed). |
| `REST_Detector_AddDecoding(readoutFile, readoutName, decodingFile, decodingName)` | Adds (or replaces) a decoding of a readout already in a readout file without rewriting its geometry, e.g. to update the decoding of a detector (its physical IDs must be among those of the decodings already stored). The readout manager chooses it with `decodingName`. Returns 0, or 1 on any error. |
| `REST_Detector_ViewMicromegasReadout(instanceName, decodingName, inputFile)` | Imports a readout from its ROOT file (closed after the import), tests the position lookup and draws it with some channels highlighted. |
| `REST_Detector_ViewGDMLReadout(instanceName, decodingName, inputFile)` | Same for the veto readout. |
| `REST_Detector_TimeWalk(fileName, method, selection, nEntries, refFraction, smoothingPoints, outputFileName)` | Time walk diagnostic of the pulses of a `TRestDetectorSignalEvent` file: delay against the relative amplitude, the amplitude and the strip distance (strips of the data readout of the file). |

## Examples

The files of `examples/` are run from that directory, except `GDMLReadout.yaml`, whose decoding and GDML paths
are relative to the repository root. The pipelines read the readouts of
[rest-common-data](https://github.com/rest-for-physics-toolkit/rest-common-data) by URL (`IAXO.root`
with `IAXO_D1_Readout`, `AlphaCAMM.root` with `AlphaCAMM_Readout`; downloaded once and cached); the veto one
is generated here.

| File | Contents |
| --- | --- |
| `MicromegasReadout.yaml`, `iaxo_d1_iaxolab.dec` | Micromegas readout of IAXO-D1 (120 strips per axis, rotated 45 degrees) and its decoding: an example of the generation of a readout (the one used by the pipelines is `IAXO.root` of rest-common-data). |
| `GDMLReadout.yaml`, `veto.dec` | Veto readout from the GDML of the IAXO restG4 example, with the light guides as readout volumes. |
| `ReadoutManager.yaml` | `TRestDetectorReadoutManager` section loading both readouts (IAXO-D1 of rest-common-data and the veto), the Micromegas one as data readout. |
| `iaxo_readout_output.root`, `veto_readout_output.root` | Readout files generated by the macros. |
| `SignalToHits.yaml` | Pipeline `TRestDetectorSignalEvent` → `TRestDetectorHitsEvent` with the IAXO-D1 readout and the drift reconstruction. |
| `SignalRecovery.yaml` | Recovery of dead channels of the IAXO-D1 readout. |
| `SignalPeaks.yaml` | Peaks and coincidence windows of the signals. |
| `DataSetCalibration.yaml` | Energy calibration of datasets with `TRestDataSetCalibration` and a `TRestDataSetGainMap`, with plots; its outputs are the inputs of `examples/DataSetLogOdds.yaml` and `examples/DataSetTMVA.yaml`. |

Generate and view the readouts (in restRoot):

```
REST_Detector_GenerateMicromegasReadout("MicromegasReadout.yaml", "iaxo_readout_output.root")
REST_Detector_ViewMicromegasReadout("IAXO_D1_Readout", "nominal_decoding", "iaxo_readout_output.root")
REST_Detector_ViewGDMLReadout("Veto_Readout", "veto_decoding", "veto_readout_output.root")
```

In a CI, with the overlaps checked and the value of the macro as exit code (`-e` and `gSystem->Exit`:
`restRoot` does not run a bare function call given as argument):

```
restRoot -b -q -e 'gSystem->Exit(REST_Detector_GenerateReadouts("TREXDM.yaml", "TREXDM.root", "nominal_decoding", true));'
```

The veto readout is generated from the repository root (`GDMLReadout.yaml` reads the GDML of
`packages/restG4/examples/13.IAXO`):

```
REST_Detector_GenerateGDMLReadout("libraries/detector/examples/GDMLReadout.yaml",
                                  "libraries/detector/examples/veto_readout_output.root")
```

Run the pipelines (the input file holds a `TRestDetectorSignalEvent` tree, or a dataset for the dataset
examples):

```
restManager --c SignalToHits.yaml --i <signals file>
restManager --c SignalRecovery.yaml --i <signals file>
restManager --c SignalPeaks.yaml --i <signals file>
restManager --c DataSetCalibration.yaml --i Dataset_Calibration.root
```

### Processes in the examples

The example configurations using each process of this component (paths from the repository root;
"commented": an optional process of the example, to be uncommented):

| Process | Examples |
| --- | --- |
| `TRestDataSetChannelGain` | `libraries/detector/examples/DataSetCalibration.yaml` (commented) |
| `TRestDataSetGainMap` | `libraries/detector/examples/DataSetCalibration.yaml` |
| `TRestDataSetTardis` | `examples/DataSetTardis.yaml`, `examples/TREXDMTardis.yaml` |
| `TRestDetectorAvalancheProcess` | `libraries/connectors/examples/Geant4ToDriftHits.yaml` (commented) |
| `TRestDetectorHitsAnalysisProcess` | `libraries/connectors/examples/Geant4ToDriftHits.yaml`, `libraries/connectors/examples/HitsToTrack.yaml` |
| `TRestDetectorHitsDriftProcess` | `libraries/connectors/examples/Geant4ToDriftHits.yaml`, `libraries/connectors/examples/Geant4ToRaw.yaml` |
| `TRestDetectorHitsSmearingProcess` | `libraries/connectors/examples/Geant4ToRaw.yaml` |
| `TRestDetectorHitsTimeProjectionProcess` | `examples/FemDAQToTracks.yaml`, `examples/TREXDMToTracks.yaml`, `libraries/connectors/examples/Geant4ToDriftHits.yaml`, `libraries/connectors/examples/RawToHits.yaml`, `libraries/detector/examples/SignalToHits.yaml`, `libraries/raw/examples/FeminosRootToRaw.yaml` |
| `TRestDetectorHitsToSignalProcess` | `libraries/connectors/examples/Geant4ToRawVeto.yaml`, `libraries/connectors/examples/Geant4ToRaw.yaml` |
| `TRestDetectorHitsTransformationProcess` | `libraries/connectors/examples/Geant4ToDriftHits.yaml` (commented) |
| `TRestDetectorLightCollectionProcess` | `libraries/connectors/examples/Geant4ToRawVeto.yaml` |
| `TRestDetectorPhotosensorProcess` | `libraries/connectors/examples/Geant4ToRawVeto.yaml` |
| `TRestDetectorScintillationProcess` | `libraries/connectors/examples/Geant4ToRawVeto.yaml` |
| `TRestDetectorSignalPeaksFinderProcess` | `libraries/detector/examples/SignalPeaks.yaml` |
| `TRestDetectorSignalRecoveryProcess` | `libraries/detector/examples/SignalRecovery.yaml` |
| `TRestDetectorSignalShapingProcess` | `libraries/connectors/examples/Geant4ToRawVeto.yaml`, `libraries/connectors/examples/Geant4ToRaw.yaml` |
| `TRestDetectorSignalToHitsProcess` | `examples/FemDAQToTracks.yaml`, `examples/TREXDMToTracks.yaml`, `libraries/connectors/examples/RawToHits.yaml`, `libraries/detector/examples/SignalToHits.yaml`, `libraries/raw/examples/FeminosRootToRaw.yaml` |
