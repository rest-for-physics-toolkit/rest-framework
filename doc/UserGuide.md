# REST user guide

This guide describes how to use rest-for-physics-toolkit, the new version of the C++/ROOT framework of REST
(Rare Event Searches Toolkit): how to write the YAML configurations, what the events and the REST files
contain, how the processes, cuts, plots and datasets work, and where to find the details of each library and
package. It is written for the users of REST; the build and installation are described in the
[README](../README.md).

## Contents

1. [Overview](#1-overview)
2. [Configuration files (YAML)](#2-configuration-files-yaml)
3. [Events and their format](#3-events-and-their-format)
4. [Processes and the processing chain](#4-processes-and-the-processing-chain)
5. [TRestRun and the REST file](#5-trestrun-and-the-rest-file)
6. [Cuts, selection and plots](#6-cuts-selection-and-plots)
7. [Datasets](#7-datasets)
8. [Detector, simulation and data taking](#8-detector-simulation-and-data-taking)
9. [Logging, restRoot, macros and Python](#9-logging-restroot-macros-and-python)

## 1. Overview

### 1.1 Events, metadata and processes

REST is built on three kinds of objects (`source/core`), from which every library derives its own classes:

| Kind | Base class | What it is | Examples |
|---|---|---|---|
| Event | `TRestEvent` | The data of one event at one stage of the processing. Each event type is written in its own tree. | `TRestRawSignalEvent`, `TRestDetectorHitsEvent`, `TRestTrackEvent`, `TRestGeant4Event`, `TRestHaloEvent` |
| Metadata | `TRestMetadata` | Any object configured from a YAML section: a run, a readout, a medium, a cut, a simulation... It is stored in the output file. | `TRestRun`, `TRestDetectorReadoutManager`, `TRestDetectorMedium`, `TRestCut` |
| Event process | `TRestEventProcess` (a metadata) | Transforms an input event into an output event (possibly of another type) and computes **observables**, values per event written in the analysis tree. | `TRestRawSignalAnalysisProcess`, `TRestDetectorSignalToHitsProcess` |

The processes are chained in a `TRestEventProcessManager` (the *pipeline*). For the high-level analysis the
analysis trees of many runs are joined in a **dataset** (`TRestDataSet`), processed by **dataset processes**
(`TRestDataSetProcess`: calibration, gain map, log odds, TMVA, signal selection).

### 1.2 Executables

| Executable | Package | Use |
|---|---|---|
| `restManager` | core ([source/bin](../source/bin/README.md)) | Runs a YAML configuration with a `TRestManager` section: event processing, dataset generation and processing, plots. |
| `restRoot` | core ([source/bin](../source/bin/README.md)) | ROOT prompt with the REST libraries and macros loaded; opens a REST file given as argument. |
| `restG4` | [restG4](../packages/restG4/README.md) | Geant4 simulation, writes `TRestGeant4Event`. |
| `restGarfield` | [restGarfield](../packages/restGarfield/README.md) | Transport and gain tables of a detector medium with Garfield++, and drift responses in CST field maps. |
| `femclient` | [restDAQ](../packages/restDAQ/README.md) | Data taking with AFTER/AGET electronics, writes REST files. |

```
restManager --c config.yaml [--i input.root] [--o output.root] [--j 4] [--e 1000] [--set name=value]
restRoot [file.root]
```

All the `restManager` options (`--v`, `--r`, `--maxRepeated`...) are listed in
[source/bin/README.md](../source/bin/README.md). Every executable prints the version of the code with
`--version` (the `VERSION` of the project, the commit of the build and whether it had uncommitted changes),
also at its start; the files keep it in their `TRestRun` and datasets in their `TRestDataSet`.

### 1.3 A processing from end to end

1. `restManager` reads the YAML file (its `include` keys expanded, its `parameters` and references resolved,
   the `--set` values applied) and creates the `TRestManager` section: every map with a `class` inside it is
   created as a metadata (run, pipeline, cuts, readouts, media, plots...).
2. The `TRestRun` opens the input file (`--i`, `inputFileName`), completes the run parameters and opens the
   output file (`--o`, `outputFileName`).
3. The `TRestEventProcessManager` initializes the processes, resolves which event each process reads, and
   loops over the entries: each entry is read, passed through the chain and, if no process rejected it (and it
   passes the cuts), written to the output event trees and to the `AnalysisTree`.
4. The configurations actually used (all the metadata, with the values resolved) are written to the
   `RESTMetadataStore` of the output file, together with the metadata of the input file (those replaced by
   a configuration with the same name go to its history, `RESTMetadataStore/history`, section 5.3).
5. The `TRestAnalysisPlot` sections are drawn.

A minimal configuration (raw signal analysis with a cut and a plot; complete examples in
[libraries/raw/examples](../libraries/raw/examples) and the other `examples` directories):

```yaml
manager:
  class: "TRestManager"
  run:
    class: "TRestRun"
    inheritInputRun: true                        # run number, tag... from the input file
    outputFileName: "R[runNumber]_[runTag]_RAWANA.root"
  goodEvents:
    class: "TRestCut"
    conditions:
      signals: "rawAna_NGoodSignals > 0"
  pipeline:
    class: "TRestEventProcessManager"
    nThreads: 4
    rawAna:
      class: "TRestRawSignalAnalysisProcess"
      observables: ["all"]
      cuts: ["goodEvents"]
  plots:
    class: "TRestAnalysisPlot"
    save: "R{run.runNumber}_plots.pdf"
    plots:
      - name: "Integral"
        variables: [{name: "rawAna_ThresholdIntegralSum", nBins: 200}]
```

```
restManager --c rawAnalysis.yaml --i R01234_Calibration.root
```

## 2. Configuration files (YAML)

### 2.1 Sections

A configuration is a YAML file whose sections are metadata: maps with a `class` key. The name of a section
(its YAML key) is the name of the metadata instance, unless it has a `name` key. `restManager` runs the first
section of class `TRestManager` (its key is free); the other executables run their own manager class
(`TRestGeant4Manager` for restG4, `TRestDetectorTransportManager` for restGarfield...).

Every section accepts, besides the keys of its class:

| Key | Meaning |
|---|---|
| `class` | Class of the metadata (required). |
| `name` | Instance name (default: the key of the section). Used to find the metadata (e.g. the `medium` or `readout` of a process), as prefix of the observables of a process and as key in the `RESTMetadataStore`. |
| `verbose` | `silent`, `error`, `warning`, `info` or `debug` (see [section 9](#9-logging-restroot-macros-and-python)). |
| `configVersion` | Version of the keys of the class the configuration was written for (default 1). Written with the stored metadata; not needed in a configuration. |

**Only registered keys are accepted.** Each class reads a fixed list of keys (its registered fields, those of
its base classes included); an unknown key (e.g. a misspelling, or the legacy `verboseLevel`) or a value that
cannot be converted is an error whose message lists the valid keys. The keys of each class are documented in
its class documentation (`.cxx` file, also in the Doxygen pages) and in the READMEs of the libraries.

**Older configurations are still read.** When a class renames or removes a key it increases its
configuration version, and a configuration of an older version (without `configVersion`: version 1) is
upgraded when it is read, with a warning for each old key: a renamed key is read with its new name, a removed
one is ignored with the reason. This applies to YAML files and to the metadata stored in REST files. Update
the configuration when you see the warning. A configuration of a newer version (from a newer
rest-framework) gives a warning, and its keys unknown to this version are an error. Keys renamed or removed:

| Class | Version | Change |
|---|---|---|
| `TRestDetectorSignalRecoveryProcess` | 2 (3.3.0) | `channelIds` renamed `deadChannels` |
| `TRestGeant4PhysicsLists` | 2 (3.3.0) | `ionLimitStepList` removed: `maxStep` limits every charged particle |

**Options are case insensitive.** A text field with a fixed set of values (e.g. `baselineOption`, `method`,
`fluctuations`, `peakModel`) accepts any case and is stored with the spelling of its list of options; an
unknown option is an error that lists the valid ones. Names (files, volumes, particles, observables) keep
their case.

### 2.2 Values with units

REST stores every quantity in its units: energy in keV, time in us, length in mm, mass in kg, voltage in V,
magnetic field in T, pressure in bar, angle in rad and frequency in MHz (1/us). A numerical field of
physical meaning accepts a value with units, converted to the REST units when it is read (and stored
converted):

```yaml
energy: 5.9 keV          # 5.9
shapingTime: 0.2 us      # 0.2
driftField: 100 V/cm     # 10 (V/mm)
gasThickness: 9 cm       # 90
pressure: 1.4 bar
angle: 30 deg
darkCountRate: 100 kHz   # 0.1 (MHz, per us)
```

Units of each quantity: `meV eV keV MeV GeV TeV J kJ`, `ns us ms s hr day yr`, `nm um mm cm m km`,
`mg g kg ton`, `mV V kV`, `mT T G`, `bar mbar atm Pa kPa MPa torr`, `rad deg degree arcmin arcsec`,
`Hz kHz MHz GHz` (activities `uBq mBq Bq kBq MBq`, the same), and expressions of them (`kV/cm`, `mm/us`).
A number without units is taken in REST units. The list is in [TRestSystemOfUnits.h](../source/tools/inc/TRestSystemOfUnits.h).
The units must be of the quantity of the field: `driftField: 1 kV` (a voltage for a field) or
`driftVelocity: 2 mm` is an error that names the field and its REST units (`'driftField': '1 kV' is not in
units of V/mm`). A frequency is the inverse of a time (`kHz*ms` has no dimension).

### 2.3 Parameters (`parameters`, `${PARAM:name}`, `--set`)

Any configuration (restManager, restG4, restGarfield, femclient) can have a `parameters` section at
its root: name: value (a number, with units or not, or a text), used anywhere as `${PARAM:name}`:

```yaml
parameters:
  meshVoltage: 300 V
  tag: "Calibration"

manager:
  class: "TRestManager"
  run:
    class: "TRestRun"
    runTag: "${PARAM:tag}"
    runInfo:
      meshVoltage: "${PARAM:meshVoltage}"
```

- `--set name=value` (repeatable) replaces a value for one execution, without changing the file, e.g.
  `restManager --c config.yaml --i input.root --set meshVoltage=320V`. A name that is not in `parameters` is
  an error.
- A parameter that is not defined is an error, and so is a parameter that is not used (probably a typo; in
  restG4 the parameters can also be used by the GDML geometry, see
  [section 8](#8-detector-simulation-and-data-taking)).
- The `parameters` section is removed when the configuration is resolved: the configurations stored in the
  output files are the resolved ones.

### 2.4 References

| Reference | Replaced by |
|---|---|
| `${ENV:VAR}` | The environment variable `VAR` (empty, with a warning, if it is not defined), e.g. `runUser: "${ENV:USER}"`. Also valid as a parameter value. |
| `${PARAM:name}` | The parameter `name` (above). |
| `${a.b}` | The scalar at the path of keys `a.b` of the configuration. |

A reference that is not found or is not a scalar is an error.

### 2.5 Sections in other files (`include`)

Any map can take its content from another file with the key `include`; its own keys override the included
ones (maps are merged recursively, lists and scalars replaced):

```yaml
run:
  include: "common/run.yaml"          # the content of the section
  runTag: "calib"                     # overrides the one of common/run.yaml
pipeline:
  include: "analysis.yaml:pipeline"   # the section `pipeline` of a file with several
  rawAna:
    signalThreshold: 4                # changes only this key of the included process
```

The path is relative to the including file (absolute paths and `${ENV:VAR}` are accepted, `${PARAM:...}` is
not). Included files can include others; a cycle, a missing file or key is an error. The `parameters` are
those of the main file, resolved after the includes are expanded. Example:
[packages/restG4/examples/04.MuonScan](../packages/restG4/examples/04.MuonScan).

### 2.6 Conditional blocks (`select`)

A map with the keys `select` and `cases` is replaced by the case whose name is the value of `select`
(`default` if none matches; neither is an error), usually a parameter. The other keys of the map are common to
all the cases: the case is merged over them (maps merged recursively, the case wins). A case can also be a
scalar (then the block has no other keys):

```yaml
parameters:
  generator: "Gammas"
  energy: 5.5
...
generator:
  select: "${PARAM:generator}"
  source:                         # common to all the cases
    angular: {type: "flux", direction: [0, 0, 1]}
  cases:
    Gammas:
      type: "point"
      source:
        particle: "gamma"
        energy: {type: "mono", energy: "${PARAM:energy} MeV"}
    Muons:
      type: "cosmic"
      source:
        particle: "mu-"
runTag:
  select: "${PARAM:generator}"
  cases: {Gammas: "gammas_${PARAM:energy}MeV", default: "${PARAM:generator}"}
```

The blocks are resolved after the parameters (`restG4 sim.yaml --set generator=Muons` changes the case), so
the parameters of all the cases must be defined and count as used; only the case chosen remains in the
configuration stored in the output file.

There is no `globals` section: what was global in legacy REST is a parameter, a key of the run, or the
`verbose` of a container (inherited by its sections).

## 3. Events and their format

Each event type is written in its own tree of the REST file, **named as the event class** (e.g. the tree
`TRestDetectorHitsEvent`), one entry per event. The data are stored in flat branches of basic types and
`std::vector` (no objects), so they can be read with plain ROOT or RDataFrame without the REST libraries.
Variable-size collections (signals, hits, tracks) are stored **back-to-back** in vectors, with the IDs and
sizes or offsets needed to split them.

### 3.1 Common information (`TRestEvent`)

Every event tree, and the `AnalysisTree`, has these branches:

| Branch | Type | Content |
|---|---|---|
| `runOrigin` | `int` | Run number the event comes from. |
| `subRunOrigin` | `int` | Subrun number the event comes from. |
| `eventID` | `int` | Event identifier. |
| `subEventID` | `int` | Subevent identifier (several subevents can share an `eventID`, e.g. the delayed decays of a restG4 decay chain). |
| `timeSeconds` | `long long` | Whole seconds of the event timestamp (unix time). |
| `timeNanoSecs` | `int` | Nanoseconds of the timestamp, in [0, 1e9). The C++ member is `fInfo.timeNanoSeconds`. |
| `ok` | `bool` | Validity flag. |
| `subEventTag` | `std::string` | Free label of the subevent. |

In C++: `GetID()`, `GetSubID()`, `GetSubEventTag()`, `GetRunOrigin()`, `GetSubRunOrigin()`, `GetTime()`
(seconds, as a double), `isOk()`, `PrintEvent()` and `DrawEvent(option)`.

### 3.2 Hits and their type (`REST_HitType`)

The hits of `TRestDetectorHitsEvent`, `TRestTrackEvent` and `TRestGeant4Event` share the same storage
(`TRestHitsData`): parallel vectors of `float` x, y, z (mm) and energy, `double` time and an `int` type.
The type tells which coordinates the hit defines; it is the product of the primes of its coordinates
(X = 2, Y = 3, Z = 5):

| Type | `unknown` | `X` | `Y` | `Z` | `XY` | `XZ` | `YZ` | `XYZ` |
|---|---|---|---|---|---|---|---|---|
| Value | -1 | 2 | 3 | 5 | 6 | 10 | 15 | 30 |

**The coordinates a hit does not define are stored as NaN** (e.g. y of an `XZ` hit of an X strip of a
Micromegas). Strip readouts give `XZ` and `YZ` hits, 3D readouts and simulations `XYZ` hits. A coordinate is
defined if the type is divisible by its prime (`TRestHitsData::IsDefined(type, axis)`).

### 3.3 `TRestRawSignalEvent`

The digitized signals of one trigger: each signal is a vector of 16-bit ADC samples identified by its signal
ID (the DAQ channel; the readout decodes it into a physical channel). Library:
[raw](../libraries/raw/README.md).

| Branch | Type | Content |
|---|---|---|
| `fSigSamples` | `vector<short>` | The samples of all the signals, one after the other. |
| `fSigIDs` | `vector<int>` | Signal ID of each signal (unique in an event). |
| `fSigOffsets` | `vector<int>` | Index in `fSigSamples` of the first sample of each signal. |

Signal `i` is `fSigSamples[fSigOffsets[i] ... fSigOffsets[i+1] - 1]` (up to the end of `fSigSamples` for the
last one). In C++: `GetNumberOfSignals()`, `GetSignal(i)` / `GetSignalByID(id)` (a view with
`GetSignalID()`, `GetNPoints()`, `GetPoint(bin)`, `GetData()`, `GetGraph()`).

**`TRestRawDAQSignalEvent`** (written by restDAQ) is a `TRestRawSignalEvent` written in the same tree
`TRestRawSignalEvent`, with four more branches, one entry per FEM (the signals of each FEM are consecutive, in
the order of these entries). Its files are read as a plain `TRestRawSignalEvent`, which ignores them.

| Branch | Type | Content |
|---|---|---|
| `fFEMIDs` | `vector<int>` | FEM id (`id` of the FEM in `TRestRawDAQMetadata`). |
| `fFEMEventCounts` | `vector<unsigned int>` | Event counter of the FEM (0xFFFFFFFF: event without header). |
| `fFEMTimestamps` | `vector<unsigned long long>` | Timestamp of the FEM, in ticks of 10 ns. |
| `fFEMNSignals` | `vector<int>` | Number of signals of the FEM. |

### 3.4 `TRestDetectorSignalEvent`

The signals of the readout channels as (time, amplitude) points in double precision. Produced from raw
signals by `TRestRawToDetectorSignalProcess` (time = `triggerStarts + sampling * bin`) or from hits by
`TRestDetectorHitsToSignalProcess` (time = hit time, in us; the drift time is added by
`TRestDetectorHitsDriftProcess`). Library:
[detector](../libraries/detector/README.md).

| Branch | Type | Content |
|---|---|---|
| `fSigTime` | `vector<double>` | Time of the points of all the signals, back-to-back. |
| `fSigAmplitude` | `vector<double>` | Amplitude (charge) of each point. |
| `fSigIDs` | `vector<int>` | DAQ channel ID of each signal (one signal per ID). |
| `fSigOffsets` | `vector<int>` | Index of the first point of each signal in `fSigTime` and `fSigAmplitude`. |

In C++: `GetNumberOfSignals()`, `GetSignal(i)` / `GetSignalByID(id)` (a view with `GetSignalID()`,
`GetNPoints()`, `GetTime()`, `GetCharge()`, `GetPoint(i)`, `GetGraph()`).

### 3.5 `TRestDetectorHitsEvent`

A flat list of hits: energy deposits (simulation), drifted electrons, or positions reconstructed from the
signals. Library: [detector](../libraries/detector/README.md).

| Branch | Type | Content |
|---|---|---|
| `fHitX`, `fHitY`, `fHitZ` | `vector<float>` | Position (mm); NaN for the coordinates the hit does not define. |
| `fHitTime` | `vector<double>` | Time (us), in double precision (simulated times can be ~1e13 us, e.g. radioactive decays). Simulated hits: relative to the first energy deposit of the Geant4 event (`TRestGeant4ToDetectorHitsProcess`, observable `TimeOffset`). |
| `fHitEnergy` | `vector<float>` | Energy (keV in simulations; the signal charge for hits reconstructed from data). |
| `fHitType` | `vector<int>` | `REST_HitType` of each hit. |
| `fHitParticleID` | `vector<int>` | Particle ID (PDG encoding) of the Geant4 track of each hit (`TRestGeant4ToDetectorHitsProcess`), kept by the hits processes; 0 if unknown (data). |

In C++: `GetNumberOfHits()`, `GetX(n)`, `GetY(n)`, `GetZ(n)`, `GetTime(n)`, `GetEnergy(n)`, `GetType(n)`,
`GetParticleID(n)`, and
`GetHits()`, a `TRestHits` view with the analysis methods (mean position, sigmas, skewness...).

### 3.6 `TRestTrackEvent`

The tracks of one processing stage (each track process writes a new event with its tracks). A track is a group
of hits of one type, stored contiguously. Library: [track](../libraries/track/README.md).

| Branch | Type | Entries | Content |
|---|---|---|---|
| `fHitX`, `fHitY`, `fHitZ`, `fHitTime`, `fHitEnergy`, `fHitType` | `vector<float>` (time `vector<double>`), type `vector<int>` | one per hit | The hits of all the tracks, back-to-back, as in 3.5. |
| `fSigmaX`, `fSigmaY`, `fSigmaZ` | `vector<float>` | one per hit | Spatial uncertainty of each hit (volume hits). |
| `fTrackID` | `vector<int>` | one per track | Track ID. |
| `fParentID` | `vector<int>` | one per track | ID of the track it comes from in the input event of the stage (0 if none). |
| `fTrackNHits` | `vector<int>` | one per track | Number of hits of each track. |

The hits of track `n` start at the sum of `fTrackNHits[0 ... n-1]`. In C++: `GetNumberOfTracks()`,
`GetTrack(n)` / `GetTrackById(id)` (a `TRestTrack` view), `GetNumberOfHits(n)`.

### 3.7 `TRestGeant4Event`

The event of restG4 (tree `TRestGeant4Event`): primaries, deposited energies and, with `storeTracks`, the
tracks and their hits. Particles are stored as PDG encodings, processes and volumes as IDs whose names are in
the `TRestGeant4Metadata` of the file (`TRestGeant4PhysicsInfo`, `TRestGeant4GeometryInfo`; process ID =
Geant4 process type * 1000 + subtype, shared by processes such as eIoni, hIoni and ionIoni: each of their
names gives it). Energies in keV, positions in mm, times in us. Library:
[geant4](../libraries/geant4/README.md).

| Group | Branches (type) | Entries |
|---|---|---|
| Event | `fTotalDepositedEnergy`, `fSensitiveVolumeEnergy` (double, keV); `fEventTimeWall`, `fEventTimeWallPrimaryGeneration` (double, wall time in s) | scalars |
| First primary vertex | `fPrimaryPositionX/Y/Z` (float) | scalars |
| Primaries | `fPrimaryParticleIDs` (int), `fPrimaryEnergies` (double), `fPrimaryDirectionX/Y/Z` (float) | one per primary |
| Subevent (SubID > 0) | `fSubEventParticleID` (int), `fSubEventEnergy` (double), `fSubEventPositionX/Y/Z`, `fSubEventDirectionX/Y/Z` (float) | scalars |
| Energy per volume | `fVolumeIDs` (int), `fVolumeDepositedEnergy` (double) | one per volume with energy |
| Energy per volume, particle and process | `fCrossVolumeIDs`, `fCrossParticleIDs`, `fCrossProcessIDs` (int), `fCrossDepositedEnergies` (double) | one per combination |
| Tracks | `fTrackIDs`, `fTrackParentIDs` (0: primary), `fTrackParticleIDs`, `fTrackCreatorProcessIDs` (int); `fTrackDepositedEnergy`, `fTrackInitialEnergies`, `fTrackGlobalTimestamp`, `fTrackTimeOffset`, `fTrackTimeLength`, `fTrackLength`, `fTrackWeight` (double); `fTrackInitialPositionX/Y/Z` (float) | one per track |
| Hits of the tracks | `fTrackStartIndices`, `fTrackNHits` (int) | one per track |
| Children of the tracks | `fTrackSecondariesIDs` (int, one per child); `fTrackSecondariesIndex` (index of the first child), `fTrackSecondariesOffsets` (number of children) (int, one per track) | |
| Hits | `fHitX/Y/Z`, `fHitEnergy` (float), `fHitTime` (double, global time of Geant4), `fHitType` (int); `fHitProcessID` (0: initial step), `fHitVolumeID` (int); `fHitKineticEnergy`, `fHitMomentumDirectionX/Y/Z` (float); `fHitHadronicTargetIsotopeA/Z` (int, 0 if none) | one per hit |

The hits of track `n` are `[fTrackStartIndices[n], fTrackStartIndices[n] + fTrackNHits[n])`; the children of
track `n` are `fTrackSecondariesIDs[fTrackSecondariesIndex[n] ... + fTrackSecondariesOffsets[n] - 1]`. In C++:
`GetSensitiveVolumeEnergy()`, `GetEnergyInVolume(name)`, `GetNumberOfPrimaries()`,
`GetPrimaryParticleName(n)`, `GetNumberOfTracks()`, `GetTrack(n)` / `GetTrackByID(id)` (a `TRestGeant4Track`
view), `GetParticleName(id)`, `GetProcessName(id)`, `GetVolumeName(id)`, `PrintG4Event()`.

### 3.8 `TRestHaloEvent`

One spectrum of a haloscope (e.g. RADES): the power (W) or amplitude (V_RMS) of the signal of the cavity in
uniform frequency bins, with optional uncertainties. The settings of the acquisition are the
`TRestHaloMetadata` of the run. Library: [halo](../libraries/halo/README.md).

| Branch | Type | Entries | Content |
|---|---|---|---|
| `fHaloStartFrequency`, `fHaloFrequencyStep` | `double` | scalars | Frequency of the first bin and step between bins (MHz). |
| `fHaloValues` | `vector<double>` | one per bin | Value of each bin, in the unit of `fHaloUnit`. |
| `fHaloUncertainties` | `vector<double>` | one per bin, or empty | Uncertainty of each bin (empty without uncertainties). |
| `fHaloUnit` | `int` | scalar | Unit of the values: 0 V_RMS, 1 W. |

The bin `i` is at `fHaloStartFrequency + i * fHaloFrequencyStep`. In C++: `GetNumberOfBins()`,
`GetFrequency(i)`, `GetValues()`, `GetUncertainties()`, `GetValueAtFrequency(f)`, `GetUnit()`,
`ConvertTo(unit, impedance)`.

### 3.9 Format version

The layout of the branches of each event class has a version, written in the UserInfo of its tree as a
`TParameter<int>` named `formatVersion` (it travels with the tree when it is copied or merged). All the event
classes are at version 1. When a file is opened, `TRestRun` checks that the version is one the class reads (an
error otherwise), and a missing branch is an error when the file is opened, not silently empty data. The trees
without version (written before 2026-11-02) are read, except `TRestGeant4Event`, whose older layout is not
supported.

```cpp
auto* tree = file.Get<TTree>("TRestDetectorHitsEvent");
auto* version = (TParameter<int>*)tree->GetUserInfo()->FindObject("formatVersion");
```

### 3.10 Reading events

With REST (`restRoot`, or a macro linked to the REST libraries):

```cpp
TRestRun run("R01234_HITS.root");
auto& hits = run.GetEvent<TRestDetectorHitsEvent>("TRestDetectorHitsEvent");
const double& energy = run.GetObservable<double>("hitsAna_Energy");   // type of the branch
for (long long entry = 0; entry < run.GetEntries(); entry++) {
    run.GetEntry(entry);              // reads every event tree and the AnalysisTree
    for (size_t n = 0; n < hits.GetNumberOfHits(); n++) { /* hits.GetX(n), hits.GetEnergy(n)... */ }
}
```

`run.HasEvent(name)` tells if the file has an event type, `run.GetEntryWithID(eventID)` loads an event by ID,
and `run.GetEvent()` is the last event type saved in the file (the one shown by the browser).

With plain ROOT or RDataFrame (no REST libraries needed); the event trees and the `AnalysisTree` have the same
entries, so they can be used as friends:

```cpp
ROOT::RDataFrame hits("TRestDetectorHitsEvent", "R01234_HITS.root");
auto h = hits.Define("energy", "Sum(fHitEnergy)").Histo1D({"e", "", 200, 0, 20}, "energy");

auto* tree = file.Get<TTree>("TRestRawSignalEvent");
tree->AddFriend("AnalysisTree");
tree->Draw("fSigSamples", "rawAna_NGoodSignals > 0 && eventID == 12");
```

## 4. Processes and the processing chain

### 4.1 Common keys of the processes and observables

| Key | Meaning |
|---|---|
| `observables` | Observables written to the analysis tree: names offered by the process, `["all"]` or `["none"]` (default: none). A name the process does not offer with its configuration is an error at initialization (the message lists the available ones). |
| `cuts` | Names of `TRestCut` sections of the manager: after the process, the event is rejected if it does not pass them ([section 6](#6-cuts-selection-and-plots)). They can use the observables of the input file, of the previous processes and of the process itself; an observable of a later process is an error. |
| `verbose` | Verbose of the process (default: the one of the pipeline). |

The observables are written in the `AnalysisTree` as **`<processName>_<observable>`**, where `processName`
is the instance name of the process (e.g. `rawAna_NGoodSignals`, `trackLineAnalysis_OriginX`), while the
`observables` list uses the bare name (`NGoodSignals`). They can be of any type (`int`, `double`, `bool`,
`std::string`, `std::vector<double>`...). The observables offered by each process, and its other keys, are in
its class documentation and in the library READMEs.

A process whose input event is the same as its output (e.g. an analysis) copies the event and adds
observables; processes that change the event type (e.g. `TRestDetectorSignalToHitsProcess`) create a new
event of the output type.

**Random numbers.** The processes with randomness (`TRestDetectorHitsDriftProcess`,
`TRestDetectorAvalancheProcess`, `TRestDetectorHitsSmearingProcess`, the light processes,
`TRestRawSignalAddNoiseProcess`) have a `seed` key: 0 (the default) is a random seed; otherwise the generator
is re-seeded at each event from the seed, the name of the process and the event and subevent IDs, so the
result does not depend on the number of threads. All the processes of a pipeline can take the same seed (e.g.
a parameter `seed: 0`, fixed with `--set seed=1` to check the reproducibility): with their names mixed in,
they do not draw the same numbers. Renaming a process changes its random numbers.

### 4.2 The pipeline (`TRestEventProcessManager`)

```yaml
pipeline:
  class: "TRestEventProcessManager"
  eventsToProcess: 0           # 0: all the entries (restManager --e)
  nThreads: 1                  # restManager --j
  inputAnalysisStorage: true   # copy the observables of the input file to the output AnalysisTree
  inputEventStorage: false     # also store the events of the input file
  outputEventStorage: true     # store every event type of the chain (false: only the last one)
  firstProcess:
    class: "..."
  secondProcess:
    class: "..."
```

| Key | Default | Meaning |
|---|---|---|
| `eventsToProcess` | 0 | Maximum number of entries processed, 0 for all. |
| `nThreads` | 1 | Number of threads (see 4.4). |
| `inputAnalysisStorage` | true | The output `AnalysisTree` copies the observables of the input file. With false it has only the event information and the observables of this pipeline. |
| `inputEventStorage` | false | The events of the input file are also stored as read, except those with the name of a stored process output. With false only the event trees of the input file some process takes are read (e.g. the hits of a file with Geant4, hits and raw events), the others are not decompressed. |
| `outputEventStorage` | true | Each event type produced by the chain is stored in its own tree (the output of the last process of that type). With false, only the output event of the last process (e.g. the raw signals of a simulation chain without its intermediate hits and signals). |

Every map with `class` inside the pipeline is created as a metadata: the processes form the chain **in their
order in the file**; other metadata (e.g. a readout) are kept and can be used by the processes.

At the end of the loop the pipeline prints the time spent by each process, reading the input and writing the
accepted events: total (s), per event (ms) and fraction of the loop, to find the slow steps of a chain
(with several threads, one table per thread):

```
TRestEventProcessManager: time of the event loop, 12.5 s:
  quenching (TRestGeant4QuenchingProcess)          0.210 s      2.100 ms/event    1.7 %
  lightCollection (TRestDetectorLightCollectionProcess)   ...
  reading the input                                0.800 s      8.000 ms/event    6.4 %
  writing the output (accepted events)             1.100 s     11.000 ms/event    8.8 %
```

### 4.3 Event routing

The route of the events is not configured: each process declares its input and output event types.

- The input of a process is the output of the **latest previous process** producing that event type; if no
  previous process produces it, the event is read from the input file. If neither exists, it is an error
  before the event loop.
- A process of any event type (e.g. `TRestSelectionProcess` without `event`) takes the output of the previous
  process; it cannot be the first one.
- A process that reads its events from an external file (DAQ readers such as
  `TRestRawMultiFEMINOSToSignalProcess` or `TRestRawFeminosRootToSignalProcess`) has no input event: the input
  file of the run is read by it, and the pipeline runs single-thread. With an unknown number of events the
  loop goes on until the end of that file (or `eventsToProcess`).
- An event is written only if every process returned it as accepted and it passed the cuts of every process.

Example with a type change:
[libraries/detector/examples/SignalToHits.yaml](../libraries/detector/examples/SignalToHits.yaml)
(`TRestDetectorSignalEvent` → `TRestDetectorHitsEvent`); a long chain:
[examples/FemDAQToTracks.yaml](../examples/FemDAQToTracks.yaml).

### 4.4 Multithreading

With `nThreads > 1` (or `restManager --j n`) the entries are split in `n` consecutive ranges, each processed
in its own thread and written to `<output>.thread<i>.root`; at the end these files
are merged in order into the output file and removed. The result has the same entries, in the same order, as
a single-thread processing (with fixed seeds, the same values). With a process that reads an external file
(no input event) the pipeline runs single-thread, with a warning.

Each thread has its own run (input and output files), pipeline (the processes) and cuts (compiled against
the analysis tree of its run); the other metadata of the manager (readouts, media...) are created once and
shared by the threads, read only. The threads are set up in turns before their event loops (the
initialization of the processes reads their response files: drift, avalanche, light...), and end in turns
after them (end of the processes, closing of the files), since ROOT keeps global state. During the event
loop the readouts look up the channel of a position and the position of a channel one thread at a time (TGeo
navigates with the navigator of `gGeoManager`); the rest of the processing runs in parallel. The outputs of
the threads are merged entry by entry, so the file has the size of a single-thread one.

SIGINT (CTRL-C), SIGTERM, SIGHUP and SIGQUIT stop the processing cleanly: the entries processed are written. A
second signal ends the program at once (when the stop hangs, e.g. in a long event). A pipeline that fails (an
exception) removes its output, which would have partial trees and no metadata.

## 5. TRestRun and the REST file

### 5.1 Run parameters

The `TRestRun` section describes the run (the keys of `TRestRunInfo`) and its files:

```yaml
run:
  class: "TRestRun"
  runNumber: 1234             # "auto": a new number ($REST_HOME/.rest/runNumber, or $HOME/.rest)
  subRunNumber: 0
  runType: "calibration"
  runUser: "${ENV:USER}"
  runTag: "AlphaCAMM"
  runDescription: "Calibration with an Am-241 source"
  experimentName: "AlphaCAMM"
  runInfo:                    # free information of the run, stored as written
    meshVoltage: 300 V
    driftVoltage: 1000 V
  inputFileName: "Run01234_Calibration.root"           # restManager --i
  inputFormat: "Run[runNumber]_[runTag].root"          # run parameters taken from the input file name
  inheritInputRun: false      # true: the parameters not given are taken from the TRestRun of the input file
  mainDataPath: "/data/rest"  # prefix of a relative output file name
  outputFileName: "R[runNumber]_[runTag]_ANA.root"     # restManager --o
  outputBasketSize: 1048576   # bytes per basket of the output event trees, 0: ROOT default
```

| Key | Written by | Meaning |
|---|---|---|
| `runNumber`, `subRunNumber` | user | Run and subrun numbers (`runNumber` -1 if not set). |
| `runType`, `runUser`, `runTag`, `runDescription`, `experimentName` | user | Texts ("Null" if not set). |
| `runInfo` | user | Map key: value (e.g. voltages, gain), stored as written; read in REST units with `GetParameterValue("runInfo.meshVoltage")`. |
| `startTime`, `endTime` | REST | Start and end of the data taking, unix time in seconds. |
| `entriesSaved` | REST | Entries written in the file. |
| `exposureTime` | REST | Exposure (s): the real time a simulation represents (not its computing time), to normalize to a rate: written by restG4 for the cosmic and cry generators (0 for data and other simulations), kept by the runs processed from it. |
| `mergedSubRuns` | REST | Subruns of a file merged with `REST_MergeRuns` (empty for a single subrun). |
| `outputEvent` | REST | Last event type saved, selected when the file is opened. |
| `codeVersion`, `codeCommit`, `codeClean` | REST | Code that wrote the file: the version (`VERSION` of the project), the commit of the build ("unknown" without git) and whether it had no uncommitted changes. Read from the run of an input file, not inherited; never checked. |

How each parameter is obtained:

1. What is written in the configuration always wins.
2. A parameter not given is taken from the input file name if `inputFormat` has its tag (`[runNumber]`,
   `[runTag]`, `[runInfo.key]`...; each tag matches a part of the name without `_`, directories and extension
   are ignored). This is needed when the input is not a REST file (e.g. raw data). A name that does not
   match can have `_` in one text tag (not `[runNumber]` nor `[subRunNumber]`), taken only if a single tag
   gives a match: `Run[runNumber]_[runTag]_AlphaCAMM_[runType]_[subRunNumber].root` reads
   `Run00058_OpenLoopRings_AlphaCAMM_241Am_Calibration_001.root` (run type `241Am_Calibration`); with
   `[experimentName]` instead of `AlphaCAMM` the `_` could be in the tag or in the type, and nothing is taken
   (a warning). Write the known parts literally.
3. Otherwise, with `inheritInputRun: true`, from the `TRestRun` of the input file.
4. `startTime`, `endTime`, `mergedSubRuns`, `exposureTime` and `runInfo` always come from the input run,
   unless the configuration gives them (its `runInfo` keys are added to those of the input run or replace
   their values); a process reading raw data sets the times again.

### 5.2 File names

`outputFileName` and `inputFormat` are patterns with `[key]` placeholders: any key of the run as written in
the YAML (`[runNumber]`, `[subRunNumber]`, `[runTag]`, `[runType]`, `[runInfo.meshVoltage]`...) and
`[version]` (the REST version). `[runNumber]` is written with 5 digits and `[subRunNumber]` with 3 (zero
padded). Any other placeholder is an error (the legacy `[fRunTag]` names no longer exist).

- Without `outputFileName` (or `"Null"`), the output is `/dev/null`: the pipeline runs but nothing is written
  (plots of the pipeline output are then an error).
- An `outputFileName` that resolves to the input file is an error.
- An input that is not a REST run file (e.g. a DAQ file) is not opened by the run: it is read by the reader
  process of the pipeline. A pattern (with `*`) is not opened either (it is the input of plots).

### 5.3 Structure of a REST file

| Object | Type | Content |
|---|---|---|
| `<event class>` (e.g. `TRestRawSignalEvent`, `TRestDetectorHitsEvent`) | `TTree` | One tree per stored event type ([section 3](#3-events-and-their-format)), one entry per saved event, with `formatVersion` in its UserInfo. |
| `AnalysisTree` | `TTree` | One entry per saved event (the same entries as the event trees): the event information branches of 3.1 (`runOrigin`, `subRunOrigin`, `eventID`, `subEventID`, `timeSeconds`, `timeNanoSecs`, `ok`, `subEventTag`), the observables of the input file (unless `inputAnalysisStorage: false`) and the observables of the processes, `<processName>_<observable>`. |
| `RESTMetadataStore/` | directory | One `TObjString` per metadata instance, named as the instance, with its configuration as YAML (including `class`): the `TRestRun` (with its resolved parameters and file names, and the code that wrote the file: `codeVersion`, `codeCommit`, `codeClean`), the pipeline with its processes, the cuts, readouts, media..., and the metadata of the input file not replaced by one with the same name. |
| `RESTMetadataStore/history/<n>/` | directories | The history of the processing: in the step `n` (from 1), the configurations of the input file of the processing `n + 1` replaced by another one with the same name (e.g. the `pipeline`, the `TRestRun`), when they differ; the steps of the input file are copied. Read with `TRestYAMLUtils::ReadMetadataHistory` (a sequence of maps); `TRestRun` and the other readers of the store do not see it. |
| `Readouts/<instance>/` | directory | With a `TRestDetectorReadoutManager`: each readout used, its geometry (`Geometry`, `GeometryMD5`) and its decoding (`Decodings/`), so the file is self-contained. |
| `Geometry`, `GeometryMD5` | `TGeoManager`, `TObjString` | Files of restG4 and their analysis: the simulated geometry and its hash. |
| plot objects | `TCanvas`, histograms | Only if a `TRestAnalysisPlot` has this file as `outputFileName`. |

The configuration of a metadata can be read with plain ROOT:

```cpp
TFile file("R01234_ANA.root");
std::cout << file.Get<TObjString>("RESTMetadataStore/restRun")->GetString() << std::endl;
```

### 5.4 Opening a REST file

- `restRoot R01234_ANA.root` opens it with `REST_OpenInputFile`: the run is `_run` and its selected event
  `_ev` (a dataset is opened as `_dataSet`).
- `TRestRun run("R01234_ANA.root")` in a macro: `run.PrintMetadata()` (the run), `run.PrintAllMetadata()` (all
  the metadata of the file), `run.GetParameter("runInfo.meshVoltage")`, `run.GetMetadata(instance)` (the YAML
  node), `run.GetMetadataClass("TRestGeant4Metadata")` and `run.GetMetadataOfType<T>()` (the metadata as
  objects, with their readouts or geometry loaded).
- `REST_ViewEvents("R01234_ANA.root" [, "TRestDetectorHitsEvent"])` opens the event browser.

### 5.5 Merging subruns (`REST_MergeRuns`)

```
restRoot
root [0] REST_MergeRuns("R01234_*_ANA.root", "R01234_ANA.root")
root [1] REST_MergeRuns("Simulation_seed*.root", "Simulation.root")
```

- **Subruns of a run**: the files must have the same `runNumber`, consecutive `subRunNumber` (also of files
  already merged), the same trees and branches and the same processing (all the metadata but the `TRestRun`).
  The merged `TRestRun` has the first `subRunNumber`, `mergedSubRuns` with all of them, the earliest
  `startTime`, the latest `endTime` and the sums of `entriesSaved` and `exposureTime`; `codeVersion`,
  `codeCommit` and `codeClean` are those of the first subrun (the code that wrote the data).
- **Simulations** (files with a `TRestGeant4Metadata`) of the same configuration with different seeds (e.g.
  parallel `restG4 -s` jobs) are merged as one simulation: `nEvents` (and the CRY exposure) are added, a
  repeated seed is an error, and the `eventID` of each file is shifted by the events of the previous ones.

## 6. Cuts, selection and plots

### 6.1 `TRestCut`

A set of named conditions, C++ expressions of branches of the analysis tree, all of which must be fulfilled:

```yaml
fiducial:
  class: "TRestCut"
  conditions:
    originX: "trackLineAnalysis_OriginX > 20 && trackLineAnalysis_OriginX < 225"
    originY: "trackLineAnalysis_OriginY > 20 && trackLineAnalysis_OriginY < 225"
```

Cuts are sections of the manager (or of the dataset YAML) and are used by name:

- by any process, with `cuts: ["fiducial"]`: the event is rejected after the process if it does not pass them
  (only the observables of the input file, of the previous processes and of the process itself: an observable
  of a later process is an error, it would hold the value of the previous event).
  They can use the observables of the process, of the previous ones and of the input file; in the pipeline
  only scalar observables (numbers or booleans).
- by `TRestSelectionProcess`, which only applies its cuts and copies the event; `event` is the event type
  (empty: the output of the previous process; required if it is the first process):

  ```yaml
  select:
    class: "TRestSelectionProcess"
    event: "TRestTrackEvent"
    cuts: ["fiducial"]
  ```

- by `TRestAnalysisPlot` (globally, per panel or per histogram), by `TRestDataSet` (on the entries) and by the
  dataset processes (on their reference).

`TRestAnalysisPlot`, `TRestDataSet` and the dataset processes read their input as a dataset, so their cuts are
the same as the dataset `runConditions` and `columns` (§7.1): besides the observables, a condition can use the
parameters of the run of each entry (`runInfo.meshVoltage > 350 V`, `runTag == "Calibration"`), dates
(`timeSeconds > date("2022/04/28 00:00")`) and values with units (`ana_energy > 2 keV`, converted to REST
units). In the pipeline (`cuts` of a process, `TRestSelectionProcess`) only the observables can be used.

### 6.2 `TRestAnalysisPlot`

A combined canvas of text panels and histograms of the observables of a run file, a dataset or a pattern of
them, filled in a single RDataFrame loop. Without `inputFileName`, it draws the output of the manager
(pipeline, generated or processed dataset); a manager with only cuts and plots draws the files given with
`--i`:

```
restManager --c libraries/track/examples/TrackLinePlots.yaml --i "R*_LINEAR.root"
```

| Key | Meaning |
|---|---|
| `inputFileName` | Run file, dataset or pattern (empty: the output of the manager). |
| `cuts` | `TRestCut` names applied to all the data. |
| `outputFileName` | ROOT file of the canvas and histograms (`[key]` of the first run and `{expressions}`); a data file is updated keeping its data. Empty: not written. |
| `save` | Image of the canvas (pdf, png...), e.g. `"Plots_{run.runTag}.pdf"`. |
| `previewPlot` | Show the canvas; the files are saved when Enter is pressed. |
| `canvasSize`, `canvasDivisions`, `canvasDivisionMargins`, `legendPosition`, `paletteStyle` | Layout. |
| `panels` | Text panels: `labels` (`text`, `position`), `textSize`, `precision`, `cuts`. |
| `plots` | Plots: `name`, `title`, `xLabel`, `yLabel`, `logX/Y/Z`, `legend`, `timeDisplay`, `normalize`, `scale`, `save`... and `histos` (`name`, `variables`, `cuts`, `option`, colours and styles). |

Labels are texts with `{expression|format}`: `entries`, `allEntries` (global cuts only, e.g.
`{entries/allEntries}`), `runLength` (hours), `exposureTime` (hours, the sum of the `exposureTime` of
the runs: the real time simulations of cosmic rays represent), `meanRate` (Hz), `startTime`, `endTime`, `cuts`, `run.key`
(e.g. `run.runTag`, `run.runInfo.meshVoltage`), `instance.key` (any metadata of the first file), `mean/sigma/min/max(observable)` and arithmetic of them (a value that cannot be computed, e.g. an observable that does not exist, is written `?` with a warning). The format is a number of significant digits or a single printf conversion of a number (`%.1f`, `%.3e`, `%g`, with text around it and `%%`); another one (`%d`, `%s`) is replaced by the default with a warning. Histogram variables are observables
or C++ expressions of them; vector observables fill one entry per element. Ranges accept units:

```yaml
plots:
  class: "TRestAnalysisPlot"
  canvasDivisions: [2, 1]
  save: "Plots_{run.runTag}.pdf"
  cuts: ["fiducial"]
  panels:
    - labels:
        - {text: "Run {run.runNumber}: {entries/runLength|%.1f} events per hour", position: [0.1, 0.8]}
  plots:
    - name: "Origin"
      option: "colz"
      variables:
        - {name: "trackLineAnalysis_OriginX", range: [0, 250 mm], nBins: 125}
        - {name: "trackLineAnalysis_OriginY", range: [0, 250 mm], nBins: 125}
```

All the keys are described in [TRestAnalysisPlot.cxx](../source/core/src/TRestAnalysisPlot.cxx); examples:
[TrackLinePlots.yaml](../libraries/track/examples/TrackLinePlots.yaml),
[TrackLineDataSetPlots.yaml](../libraries/track/examples/TrackLineDataSetPlots.yaml).

## 7. Datasets

### 7.1 `TRestDataSet`

A dataset joins the analysis trees of several runs (or datasets) in a single file and keeps the description of
every run (`TRestRunInfo`); each entry has the column `runIndex`, the position of its run, so the parameters
of the run of any entry are known and totals (e.g. the run time) are computed from the runs when needed.

```yaml
manager:
  class: "TRestManager"
  fiducial:
    class: "TRestCut"
    conditions:
      balance: "trackLineAnalysis_TrackBalance > 0.9"
  dataSet:
    class: "TRestDataSet"
    filePattern: "R*_LINEAR.root"
    observables: ["trackLineAnalysis_*"]
    runConditions:
      runNumber: "runNumber > 370 && runNumber < 375"
      dates: 'startTime > date("2022/04/28") && endTime < date("2022/11/25 13:20")'
      mesh: "runInfo.meshVoltage > 300 V"
    cuts: ["fiducial"]
    columns:
      energyPerVolt: "trackLineAnalysis_Energy / runInfo.meshVoltage"
    outputFileName: "D_[runRange]_[runTag|Mixed].root"
```

| Key | Meaning |
|---|---|
| `filePattern` | Files the dataset is generated from (`*` in the file name, the only wildcard): run files, or datasets to merge (not mixed). |
| `observables` | Patterns of the columns written (empty: all). `eventID`, `subEventID`, `timeSeconds`, `timeNanoSecs` (when available) and `runIndex` are always written. |
| `runConditions` | name: expression on the parameters of each run, as written in its `TRestRunInfo` (`runNumber`, `subRunNumber`, `runTag`, `runType`, `runUser`, `experimentName`, `startTime`, `endTime`, `entriesSaved`, `runInfo.key`). Numbers (also with units) are compared in REST units, and **a literal with units such as `300 V` is converted to REST units**; texts as strings (`runTag == "Calibration"`); dates with `date("YYYY/MM/DD HH:MM")` (local time; also `YYYY-MM-DD`, with or without the time). A run is selected if it fulfills all of them. The files without a run selected are not read (they may have another analysis tree, e.g. an older processing). |
| `cuts` | `TRestCut` names (sections of the same YAML) applied to the entries. |
| `columns` | name: expression of new columns, in order, with observables and run parameters (the value of the run of each entry). |
| `outputFileName` | File written (see 7.3 for the placeholders). |
| `inputFileName` | Only to open a dataset already generated (as it is); not for the generation (given with `filePattern`, `observables`, `runConditions`, `cuts` or `columns` it is an error). |

A run present twice (same `runNumber` and `subRunNumber`, also inside the `mergedSubRuns` of a merged file) is
an error. The runs must have the same setup (processes, analysis tree branches, readouts and geometry); the
parameters of the processes may differ (each different processing is kept, with a warning listing the
differences).

### 7.2 Generating a dataset

With restManager, the `TRestDataSet` (and its cuts) inside a `TRestManager`, without `TRestRun`: `--i` is its
`filePattern` (quoted, for the shell not to expand it) and `--o` its `outputFileName`. The exit code is 1 if
the dataset is not generated, so the scripts can check it:

```
restManager --c libraries/track/examples/TrackLineDataSet.yaml
restManager --c Generation.yaml --i "R*_ANA.root" --o "D_[runStart]_[runEnd]_[runTag|Mixed].root"
```

With a `TRestDataSetProcessManager` in the same manager, the generated dataset is processed in memory and only
the processed one is written (`--o` is then its output; the generated one is also written if the
`TRestDataSet` has an `outputFileName`).

The macro `REST_GenerateDataSet` generates it in a session of `restRoot`, for interactive use: the
`TRestDataSet` and its `TRestCut` are top-level sections of the YAML (no manager). It is not for scripts,
`restRoot -e` does not return its error:

```
restRoot
root [0] REST_GenerateDataSet("dataset.yaml", "dataSet", "D_Calibration.root", "R01234_*_ANA.root")
```

### 7.3 Output names

`outputFileName` accepts `[key]` of the runs of the dataset:

| Placeholder | Value |
|---|---|
| `[runStart]`, `[runEnd]` | Lowest and highest `runNumber` (5 digits). |
| `[runRange]` | `00010_00012`, or `00010` with a single run number. |
| `[runTag]`, `[runType]`, `[runInfo.key]`... | A parameter of the runs, if it is the same in all of them (otherwise an error). |
| `[runTag\|Mixed]` | The same with a default, used if the runs do not share the value. |

E.g. `D_[runStart]_[runEnd]_[runTag|Mixed].root` → `D_00010_00012_Calibration.root`.

### 7.4 Structure of a dataset file

| Object | Type | Content |
|---|---|---|
| `AnalysisTree` | `TTree` | The selected entries and columns, with `runIndex` (`int`). The columns added by dataset processes are also here. |
| `RESTDataSetInfo` | `TObjString` | The runs, a YAML list in the order of `runIndex`; each element has `run` (its `TRestRunInfo`: numbers, tags, `runInfo`, times, `entriesSaved`), `fileName`, `entries` (of the run file), `selectedEntries` (in the dataset) and `processing` (index in `RESTDataSetProcessing`). |
| `RESTDataSetProcessing` | `TObjString` | The different processings of the runs, a YAML list: the configurations of their `TRestEventProcessManager` and of the dataset processes applied to them (the `TRestDataSetProcessManager`, each process with its results and the `TRestCut` used), so that merged datasets keep the calibration of each run. |
| `RESTMetadataStore/` | directory | The `TRestDataSet` (with `filePattern`, the file as `outputFileName` and the code that wrote it: `codeVersion`, `codeCommit`, `codeClean`; the code of each run is in its run file), the `TRestCut` used, the metadata of the first input file with runs selected (processing, readouts, `TRestGeant4Metadata`...; not its `TRestRun`) and, for a processed dataset, the dataset pipeline and each dataset process with its results. |
| `Readouts/`, `Geometry` | | The readouts and geometry of that input file; a `TRestDetectorReadoutManager` with `inputFileName: "Dataset.root"` loads a readout of the dataset. |
| `RESTDataSetStore/<class>/<name>/` | directory | Objects of each dataset process (spectra, fits, PDFs, ROC curves...). |

Merging datasets: a `filePattern` of datasets joins their runs (renumbering `runIndex`); the result is a
dataset like any other.

### 7.5 Using a dataset

```cpp
// restRoot Dataset.root opens it as _dataSet
TRestDataSet dataSet("Dataset_Calibration.root");
dataSet.PrintDataSetInfo();                      // runs, times, entries
auto frame = dataSet.GetDataFrame();             // ROOT::RDF::RNode with all the columns
const auto& runs = dataSet.GetRuns();            // runs[i].run is the TRestRunInfo of runIndex i
double seconds = dataSet.GetTotalTime();         // sum of endTime - startTime of the runs
auto* readouts = dataSet.GetMetadataOfType<TRestDetectorReadoutManager>().front();
```

`Define(name, expression)` adds a column and `Write(fileName)` writes the dataset. A dataset file is also the
`inputFileName` of a `TRestAnalysisPlot`, as a run file. With plain ROOT,
`ROOT::RDataFrame("AnalysisTree", "Dataset.root")`.

### 7.6 Dataset processes (`TRestDataSetProcessManager`)

A `TRestDataSetProcessManager` section of the `TRestManager` (instead of `TRestRun` and the event pipeline)
processes a dataset: each dataset process, in order, obtains its parameters on a **reference** dataset and
adds columns to the processed dataset, which is written once.

```yaml
manager:
  class: "TRestManager"
  fiducial:
    class: "TRestCut"
    conditions:
      inside: "trackAnalysis_MaxTrack_XZ_MeanX * trackAnalysis_MaxTrack_XZ_MeanX +
               trackAnalysis_MaxTrack_YZ_MeanY * trackAnalysis_MaxTrack_YZ_MeanY < 100"
  dataSetProcessing:
    class: "TRestDataSetProcessManager"
    inputFileName: "Dataset_Calibration.root"               # --i
    inputFormat: "Dataset_[sample].root"
    outputFileName: "Dataset_[sample]_Calibrated.root"      # --o
    calib:
      class: "TRestDataSetCalibration"
      referenceFileName: "Dataset_Calibration.root"
      cuts: ["fiducial"]
      observable: "trackAnalysis_MaxTrackEnergy"
      range: [0, 20000]
      peaks:
        - {energy: "5.9 keV"}
        - {energy: "2.9 keV"}
```

Keys of the manager: `inputFileName` (`--i`), `outputFileName` (`--o`, with the `[key]` of 7.3 or the tags of
`inputFormat`) and `inputFormat` (tags read from the input name, so the same YAML processes several datasets
with only `--i`).

Keys common to every dataset process:

| Key | Meaning |
|---|---|
| `referenceFileName` | Dataset where the parameters are obtained, used as it is. Empty: the processed dataset, with the columns of the previous processes. A pattern must match a single dataset unless `referenceSelection` is given. `restManager --r <process>=<file>` sets it. |
| `referenceSelection` | `closest`: among the matches, the dataset closest in time to the processed one (e.g. the calibration nearest to a background). |
| `cuts` | `TRestCut` names of the manager applied to the reference. |
| `referenceUsed`, `parametersFileName` | Results written by REST: the reference used, and the dataset where the parameters were computed. |

If the reference was already processed by a process with the same name and class, its stored parameters are
used and nothing is computed (e.g. a background calibrated with the parameters of a calibrated calibration).
The parameters (results) are stored in the configuration of the process in `RESTMetadataStore`, and its
objects in `RESTDataSetStore/<class>/<name>`.

| Process | Library | Columns added | Parameters obtained |
|---|---|---|---|
| `TRestDataSetCalibration` | analysis | `<name>_<calibratedObservable>` (default `calib_Energy`) = slope · observable + intercept (keV) | `slope`, `intercept`, fit of each peak (`peaks`, RooFit, gaussian or Crystal Ball) |
| `TRestDataSetChannelGain` | detector | `<name>_Amplitudes` (the amplitudes of the signals divided by the gains of their channels) | Relative gain of each channel (`channels`, `gains`), least squares on the events of a peak with the groups of channels (X/Y strips) balanced; given to the simulation by `TRestDetectorHitsToSignalProcess` `channelGains` (the data are not corrected) |
| `TRestDataSetGainMap` | detector | `<name>_<calibratedObservable>` per segment of the readout and `..NoSegmentation` | Calibration of each segment (`segments`, `splitX/Y`) and of the whole readout; segments with fewer entries than `minEntries`, no peak, bad fits or a gain beyond `maxGainDeviation` rejected (`rejected`, calibrated with the whole readout, or with `fillRejected` with their valid neighbours); `peakEstimator: median` for the median of each peak window instead of a fit; the relative gain of the segments for each peak stored as `relativeGain_<peak>` (TH2D) |
| `TRestDataSetLogOdds` | analysis | `<name>_<observable>` = −log(p / w) (the probability density) for each observable, and `<name>_total` | PDF of each observable in the reference (`nBins`, or automatic bins of width 2 IQR / n^(1/3)) |
| `TRestDataSetTMVA` | analysis | `<name>_score` (NaN for an entry with an observable not finite or out of its `ranges`) | A trained TMVA method (BDT by default), signal = reference, background = `backgroundFileName`, or a method per fold of `foldColumn` (eventID) modulo `folds` scoring the entries of its fold; ROC integral, separation, KS tests |
| `TRestDataSetSignalSelection` | analysis | (filters the entries: the range, its `selectionCuts`, and its `cuts` with `applyCuts` or when the reference is the dataset itself; NaN and entries failing `selectionCuts` never kept, counted in the efficiency) | `range` of `observable` between the `quantiles` of the reference, and its `efficiency`; with `folds` (those of the `TRestDataSetTMVA` of a score, `foldColumn` modulo `folds`), the `ranges` and `efficiencies` of each fold, every entry selected with the range of its fold |
| `TRestDataSetCombine` | analysis | The columns of another dataset of the same events (`combineFileName`, `observables`, `prefix`), matched by run (runs without number by their start and end times), `eventID` and `subEventID`, and `<name>_matched` (0 where the event is not there: default values, or filtered without `keepUnmatched`) | None (e.g. the vetoes and the Micromegas analysed apart, combined) |
| `TRestDataSetTimeCorrection` | analysis | `<name>_<correctedObservable>` (default `<name>_Energy`) = observable · `<name>_Factor`, the factor = position of the first block / position at the time of the event (of its block, the last one started before it, or with `interpolation: linear` interpolated between the mean times of the blocks) | Position of a line (the `cuts`, the observable in `range`) in blocks of `entriesPerBlock` entries in time (`blockStarts`, `blockTimes`, `blockEntries`, `positions`, `positionErrors`): a gaussian fit, or the median (`peakEstimator: median`, or when the fit fails), in the whole range or in a window following the line (`fitWindow`, in sigmas of the line); blocks without a valid position (`rejectedBlocks`) interpolated in time between their valid neighbours |
| `TRestDataSetTardis` | detector | `<name>_timeDelay`: time in seconds since the previous event in chronological order across all runs (with `channels`: in the same place of the readout); NaN for the first event | None (its `cuts` filter the dataset) |

`TRestDataSetTardis` requires `timeSeconds` and `timeNanoSecs`; regenerate older datasets if the latter is
missing. The dataset keeps its order: each entry gets its delay. Its `cuts` (TRestCut names, e.g. to remove the
noise) remove the entries that do not pass them before the delays are computed: a removed event is never the
previous one. Entries with the same timestamp are ordered by run, event and subevent: the first has the
delay from the previous timestamp, the others 0. The delay is computed on the entries present at that point
of the pipeline and is not recomputed after later filters. A reference is not used.

With `channels` (a vector column with the physical channels of each event, e.g.
`rawToSignal_SignalsPhysicalID`), the delay is the time since the previous event in the same place of the
readout (`readout` of the TRestDetectorReadoutManager of the dataset; empty: its data readout): in each
group of channels that both events have (the X and the Y strips of a Micromegas, the families of fibres; a
single group for pixels), channels within `channelTolerance` neighbours of the readout (1 by default, 0: the
same channel). Events without channels of the readout get NaN. Optionally, only the channels over a
threshold are used: `channelObservable` is a vector column with a value per channel (same size and order as
`channels`, e.g. the amplitude or the integral of each signal) and `channelThreshold` the threshold.

With `previousObservable` (a value per event, e.g. `trackAnalysis_TotalEnergy`) and `previousThreshold`, only
the events over the threshold can be the previous event: the delay is the time since the last of them (in the
same place with `channels`), e.g. since the last high energy event. The events under the threshold get their
delay too, but are never the previous one.

```yaml
tardis:
  class: "TRestDataSetTardis"
  cuts: ["noise"]                             # optional: removes the noise events
  channels: "rawToSignal_SignalsPhysicalID"   # optional: the previous event in the same place
  channelTolerance: 1
  # previousObservable: "trackAnalysis_TotalEnergy"        # optional: the previous event over
  # previousThreshold: 5000                                # previousThreshold
  # channelObservable: "rawToSignal_SignalsMaxAmplitude"   # optional: only the channels over
  # channelThreshold: 25                                   # channelThreshold
```

Examples (each file documents how to run it):
[DataSetCalibration.yaml](../libraries/detector/examples/DataSetCalibration.yaml),
[DataSetLogOdds.yaml](../examples/DataSetLogOdds.yaml), [DataSetTMVA.yaml](../examples/DataSetTMVA.yaml),
[DataSetSignalSelection.yaml](../examples/DataSetSignalSelection.yaml),
[DataSetTardis.yaml](../examples/DataSetTardis.yaml),
[TREXDMTardis.yaml](../examples/TREXDMTardis.yaml) (see
[examples/README.md](../examples/README.md)).
The macro `REST_ViewTMVA(dataset, name[, pdf])` draws the results of a `TRestDataSetTMVA`, and
`TRestDataSetGainMap::ReadFromFile`, `DrawSpectrum`, `DrawGainMap` (or `GetGainMap`, the TH2D stored in the
dataset) and `Refit` inspect a gain map in restRoot. `TRestTrackGainMapProcess` (connectors library) applies a
gain map to the hits of the tracks of an event pipeline, for the tracks that cross regions of different gain
(e.g. alphas).

## 8. Detector, simulation and data taking

### 8.1 Detector description

The [detector library](../libraries/detector/README.md) describes the detector:

- **Readouts** map positions to channels and back: `TRestMicromegasReadout` (strip planes), `TRestGDMLReadout`
  (volumes of a GDML geometry, e.g. vetoes, with a readout volume for the light attenuation) and
  `TRestFibreReadout` (a scintillator crossed by fibre lattices, e.g. LiquidO: the closest fibre, the fibres
  within a distance, each fibre read at one end or both, `readoutEnd`, or at one end alternating by whole
  rows or columns, `readoutEnd: "+-"` with `alternateAxis`, and the fibre placements for the GDML of the
  simulation). A readout is built once from
  its YAML and a decoding file (`daqChannel physicalID` rows) and exported to a ROOT file with the macros
  `REST_Detector_GenerateMicromegasReadout`, `REST_Detector_GenerateGDMLReadout` and
  `REST_Detector_GenerateFibreReadout`; the pipelines load it with a `TRestDetectorReadoutManager`
  (`readouts`: `instanceName`, `decodingName`, `inputFileName`; `readout`: the readout of the data), which
  also stores it in the output file.
- **Media** (`TRestDetectorMedium`): a material at its `pressure` and `temperature`, with a `charge` response
  (`wValue`, `fanoFactor`, `driftField`, fixed transport parameters or the transport and gain tables of its
  `mediumFile`, computed by restGarfield) and a `light` response (`lightYield`, `attenuationLength`,
  `effectiveLightSpeed`, and `scintillation`: time profiles of the emission per particle, each a list of
  `components` with `fraction`, `riseTime` and `decayTime`, the one without `particles` the default; the
  particle of each hit is its `fHitParticleID`) and a `wls` response for wavelength shifters such as WLS
  fibres (`attenuationLength` and `lightSpeed` along them, `decayTime` of the re-emission,
  `endReflectivity` of the ends not read). The light is
  simulated in three processes:
  `TRestDetectorScintillationProcess` (photons produced), `TRestDetectorLightCollectionProcess` (photons
  reaching each channel and their photoelectrons with the quantum efficiency: `localCapture` for opaque
  scintillators such as LiquidO, with `wlsMedium` the capture by the fibre, half of the light in each
  direction, attenuated and delayed along the fibre to its read end, the half going to an end not read
  reflected with `endReflectivity`, `attenuation` for transparent ones read by a photosensor such as the
  vetoes or a NaI crystal, with `collectionProbability` versus the distance to the readout instead of
  `collectionEfficiency` and the attenuation of the medium, e.g. from restG4Optics, and `channelResponses`
  for the channels of some volumes, e.g. each length of the vetoes, the curves read written to the metadata
  of the process with the generator of their file; a hit per photoelectron,
  with its time from the scintillation profile of its particle and the
  re-emission of the `wlsMedium`), `TRestDetectorPhotosensorProcess` (the response of the SiPM or PMT, a
  hit per avalanche: `timeJitter`, `gainSpread`, dark counts, crosstalk, afterpulses and the saturation of
  the cells of a SiPM), followed by the generic `TRestDetectorHitsToSignalProcess` and
  `TRestDetectorSignalShapingProcess` (single photoelectron response and gain).
  The processes find the readout by name (`readout`, optional if there is only one) and the medium by name
  and the response they use (`medium`, `wlsMedium`): without a name, the only medium with that key
  (`charge`, `light` or `wls`), so a scintillator, its fibres and a gas need no names unless two media have
  the same key.
  The drift is only in the processes of the charge: `TRestDetectorHitsDriftProcess` (simulation: the
  electrons on the readout plane at their arrival time; `transSpread` and `longSpread` add constant
  gaussian spreads, in mm, to the diffusion of the medium, for widths that do not depend on the drift
  distance) and `TRestDetectorHitsTimeProjectionProcess`
  (data: the coordinate along the drift from the time, after `TRestDetectorSignalToHitsProcess`).
  `TRestDetectorHitsToSignalProcess` and `TRestDetectorSignalToHitsProcess` are generic (channel, energy and
  time), the same for charge and light.

```yaml
readoutManager:
  class: "TRestDetectorReadoutManager"
  readouts:
    - inputFileName: "https://github.com/rest-for-physics-toolkit/rest-common-data/releases/download/v1.4/AlphaCAMM.root"
      instanceName: "AlphaCAMM_Readout"
      decodingName: "nominal_decoding"
medium:
  class: "TRestDetectorMedium"
  name: "ArIso"
  pressure: 1 bar
  charge:
    wValue: 26.2 eV
    fanoFactor: 0.2
    driftField: 100 V/cm
    driftVelocity: 11.5 mm/us
```

The conversions between libraries (Geant4 → hits, hits → tracks, raw ↔ detector signals) are in the
[connectors library](../libraries/connectors/README.md); the full simulation chain to raw signals is
[Geant4ToRaw.yaml](../libraries/connectors/examples/Geant4ToRaw.yaml).

### 8.2 Simulation

- **restG4** ([README](../packages/restG4/README.md), [examples](../packages/restG4/examples/README.md)):
  `restG4 simulation.yaml [-t threads] [-n events] [-s seed] [-o output.root] [--set name=value]`. The
  configuration has a `TRestGeant4Manager` with a `TRestRun`, a `TRestGeant4Metadata` (geometry, `nEvents`,
  `seed`, `generator`, `activeVolumes`, `storeTracks`, biasing...) and a `TRestGeant4PhysicsLists`. The output
  is a REST file with the tree `TRestGeant4Event` (3.7), the metadata and the `Geometry`. The `parameters`
  also replace the GDML `<constant>`s and `<!ENTITY>`s of the same name; `--update-gdml` writes them into the
  GDML files and exits. Normalize with `TRestGeant4Metadata::GetEquivalentNumberOfEvents()`.
- **CRY**: the restG4 generator `type: "cry"` (restG4 built with CRY) simulates cosmic-ray showers of CRY,
  one per event, with the options of CRY in a `TRestGeant4CRY` section, and stores the exposure time for rates
  ([12.Generators](../packages/restG4/examples/12.Generators)).
- **restGarfield** ([README](../packages/restGarfield/README.md)): `restGarfield ArIso.yaml` computes the
  transport and gain tables of a medium with Garfield++ and stores them in its medium file, read by the
  detector library without Garfield++. With a `drift` section it also computes the drift response in a
  field map exported by CST (its own `responseFile`), used by `TRestDetectorHitsDriftProcess` (its
  `responseFile`) instead of the drift field of the medium in special simulations with a non-uniform field,
  and with an `amplification` section the amplification response in the field maps of a unit cell of the
  amplification structure (transparency, avalanche size and time, and their dependence on the position in
  the cell, applied in the pixel of the readout containing each hit), used by
  `TRestDetectorAvalancheProcess` (its `responseFile`) instead of the gain table.
- The simulated events are analysed with the [geant4 library](../libraries/geant4/README.md)
  (`TRestGeant4AnalysisProcess`, `TRestGeant4QuenchingProcess`) and converted to detector hits by
  `TRestGeant4ToDetectorHitsProcess`.

### 8.3 Data taking

[restDAQ](../packages/restDAQ/README.md) (CMake option `REST_DAQ`) builds `femclient`, the data taking of
AFTER/AGET electronics (ARC, FEMINOS, DCC, TCM): `femclient restDAQ.yaml`, with a `TRestRawDAQMetadata`
(electronics, FEMs, run limits) and a `TRestRun` (`runNumber: auto`). It writes REST files with the tree
`TRestRawSignalEvent` (3.3), processed directly with restManager. Files of other DAQs are read by the reader
processes of the [raw library](../libraries/raw/README.md) (`TRestRawMultiFEMINOSToSignalProcess`,
`TRestRawFeminosRootToSignalProcess`, `TRestRawFemDAQToSignalProcess`).

## 9. Logging, restRoot, macros and Python

### 9.1 Verbose levels

| Level | Messages written |
|---|---|
| `silent` / `error` | Errors only (no message has the level silent, so both give the same output). |
| `warning` | Also warnings and essential information. |
| `info` | Also the information of each step (default global level). |
| `debug` | Also debug messages. |

- `verbose` can be given to any section; without it, a section inside a container (the processes of a
  pipeline, the sections of the manager) takes the one of its container, and the rest the global level
  (`restManager --v <level>`). The `verbose` of a process also applies to the messages of the events and
  utilities it uses.
- Similar warning and info messages written many times from the same line of code are suppressed after 10 in
  a window of 10 s (the number suppressed is printed at the end); `restManager --maxRepeated <n>` (0: no
  suppression) and `--repeatedInterval <s>` change it. Nothing is suppressed with verbose `debug`.

### 9.2 restRoot and macros

`restRoot` is ROOT with the REST libraries, their headers and the compiled macros loaded: the `REST_*` macros
are called directly (do not `.L` or `.x` them). A REST file given as argument is opened (`_run`, `_ev` or
`_dataSet`).
The functions of the REST namespaces are also available, e.g.
`TRestTools::GetFullPath("file.root")`, `REST_Units::ParseValueWithUnits("5 keV")`.

| Macro | Use |
|---|---|
| `REST_OpenInputFile(file)` | Opens a run file (`_run`, `_ev`) or a dataset (`_dataSet`). |
| `REST_ViewEvents(file [, eventType])` | Event browser. |
| `REST_GenerateDataSet(yaml, name [, output, input])` | Generates a dataset interactively ([7.2](#72-generating-a-dataset); in scripts, restManager). |
| `REST_MergeRuns(pattern, output)` | Merges subruns or simulations ([5.5](#55-merging-subruns-rest_mergeruns)). |
| `REST_ViewTMVA(dataset, name [, pdf])` | Results of a `TRestDataSetTMVA`. |

The list is in [source/macros/README.md](../source/macros/README.md). The libraries and packages add their own
macros (e.g. `REST_Raw_PulsesViewer`, `REST_DAQViewer`, `REST_Detector_ViewMicromegasReadout`,
`REST_Geant4_ReadEvents`, `REST_Geant4_ViewGeometry`, `REST_Track_ViewTrackLine`, `REST_Garfield_DrawMedium`),
described in their READMEs.

### 9.3 Python

`import REST` (PyROOT) loads what `restRoot` loads: the REST classes and the `REST_*` macros are those of
ROOT (`REST.TRestRun` is `ROOT.TRestRun`). `thisREST.sh` adds the module to `PYTHONPATH`; ROOT must be built
with Python and used with its interpreter. A template argument goes in `[]`:

```python
import REST
import ROOT

run = REST.TRestRun("R01234_HITS.root")
hits = run.GetEvent["TRestDetectorHitsEvent"]("TRestDetectorHitsEvent")
for entry in range(run.GetEntries()):
    run.GetEntry(entry)
    print(hits.GetID(), hits.GetNumberOfHits())
energy = ROOT.RDataFrame("AnalysisTree", "R01234_HITS.root").AsNumpy(["hitsAna_Energy"])
```

The observables are read as columns (RDataFrame, `AsNumpy`, also of a dataset). Details in
[source/python](../source/python/README.md).
