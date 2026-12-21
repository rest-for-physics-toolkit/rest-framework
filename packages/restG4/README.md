# The restG4 package

This package is used to launch Geant4 simulations configured with REST YAML files and to write the
simulated events as REST run files, analysed with the geant4 library. Built with CRY, it also simulates
cosmic-ray showers (the `cry` generator). `restG4Optics`, the second executable of the package, computes optical
response tables with the optical physics of Geant4.

`restG4` reads a YAML configuration file and writes a REST run file
with an event (`TRestGeant4Event`) per simulated event (or sub-event) that is stored.

## Table of Contents

- Build
- Configuration
- Usage
- Volume biasing
- Cosmic-ray showers with CRY
- Optical response tables: restG4Optics
- Examples and tests
- Structure of the output file

## Build

Optional package, built by default when Geant4 is found (`cmake -DREST_G4=ON|OFF`, `-DGeant4_DIR=...`). It needs
the geant4 library of REST. The `cry` generator needs CRY, linked to `restG4` if it is found (`-DCRY_PATH=<cry>`
or the CRY setup script, `$CRYHOME`); `-DREST_CRY=OFF` skips it.

Geant4 finds its datasets through `GEANT4_DATA_DIR` (set by its `geant4.sh` since 11.2) or one variable per
dataset (`G4LEDATA`, `G4ENSDFSTATEDATA`..., set by the `geant4.sh` of 11.0 and 11.1), which take precedence.
After changing the Geant4 version, unset the variables of the previous one
(`unset $(env | grep -o '^G4[A-Z]*DATA')`) before sourcing the new `geant4.sh`: a dataset of another
version aborts the run (e.g. a missing `G4EMLOW` file) or changes the physics.

## Configuration

The configuration file is a YAML file with a section of class `TRestGeant4Manager` that contains (the names of
the sections are free, their `class` identifies them):

- a `TRestRun`: run number, tags, `outputFileName` (e.g. `"data/Run_[runTag].root"`), `mainDataPath`...
- a `TRestGeant4Metadata`: the geometry (`gdmlFilename`, `geometryPath`), `nEvents`, `seed`, the `generator`
  (sources, energy and angular distributions, `cry`...), the `activeVolumes` (`sensitive`, `maxStep`: maximum
  step of every charged particle in the volume, `chance`: probability to store the hits of the volume in an
  event; the time origin of the analysis, the first stored deposit, moves in the events that store them),
  `activateAllVolumes` (all the volumes active), `killVolumes`, `energyRangeStored`, `saveAllEvents`,
  `storeTracks`, `registerEmptyTracks` (false: the tracks without hits in the stored volumes are not stored),
  `subEventTimeDelay`, `fullChain`, `biasingVolumes` (see Volume biasing), `magneticField` (uniform field
  of the world in T, in every thread; none when it is zero), `maxFileSize` (see Output file size)... A
  primary generated outside the world (the `cosmic` generator, on the sphere around the world, or a generator
  larger than the world) starts where its line enters the world, later by its time of flight (the event
  keeps the origin generated); one whose line does not cross the world is not tracked (with `saveAllEvents`
  its event is stored without tracks).
- a `TRestGeant4PhysicsLists`: the Geant4 physics lists (`physicsList`, only the ones supported by restG4, an
  unknown name is an error) and the production cuts. Every nuclide decays, whatever its lifetime
  (Geant4 11.2 and later keep stable those living more than 1 year, e.g. 238U or 210Pb), unless the option
  `thresholdForVeryLongDecayTime` of `G4RadioactiveDecay` gives a threshold (e.g. `"1 yr"`).
- only with the generator `type: "cry"`, a `TRestGeant4CRY`: the options of CRY (see Cosmic-ray showers with
  CRY).

```yaml
parameters:
  energy: 5

g4Manager:
  class: "TRestGeant4Manager"
  run:
    class: "TRestRun"
    runTag: "${PARAM:energy}MeV"
    outputFileName: "data/Run_[runTag].root"
  geant4Metadata:
    class: "TRestGeant4Metadata"
    gdmlFilename: "geometry/setup.gdml"
    nEvents: 10000
    activeVolumes:
      - name: "gas"
        sensitive: true
    generator:
      type: "volume"
      from: "source"
      source:
        particle: "alpha"
        energy:
          type: "mono"
          energy: ${PARAM:energy} MeV
  physicsG4:
    class: "TRestGeant4PhysicsLists"
    physicsList:
      - name: "G4EmStandardPhysics_option4"
```

The values can use the `parameters` of the file (`${PARAM:name}`, changed for one execution with `--set`) and
environment variables (`${ENV:USER}`). The GDML file is resolved relative to the directory of the
configuration file (then in `geometryPath`), as the files of the generator (histograms, Decay0);
the output file relative to the launch directory. The entities of the GDML and the parameters used in its
constants are resolved before Geant4 reads it. A parameter that is used neither by the configuration nor by
the geometry is an error (a typo). The physical and logical volume names of the geometry must be unique.

The old `.rml` (XML) configuration files of REST are not supported. The full examples are in `examples/` (see
below), and the options of each section are documented in the classes of the geant4 library
(`TRestGeant4Metadata`, `TRestGeant4PrimaryGeneratorInfo`, `TRestGeant4PhysicsLists`).

## Usage

Typing `restG4 -h` will show all available options. `restG4 --version` prints the version of the code
(also printed at the start, and stored in the output file: `codeVersion`, `codeCommit` and `codeClean` of
its `TRestRun`).

### Basic Usage

`restG4 simulation.yaml` will launch a simulation using `simulation.yaml` as the configuration file (also
`restG4 -c simulation.yaml`). The output file will be saved to the path specified in the configuration
(`outputFileName` of the `TRestRun`); without it nothing is saved.

### Multithreading

`restG4` makes use of the multithreading capabilities of Geant4 and can be used in multithreading mode to
significantly increase simulation speed.

- `restG4 simulation.yaml -t 8` (or `-j 8`, `--threads 8`) will launch a simulation using 8 worker threads.

By default `restG4` is executed in serial mode (one single thread) and is equivalent to the `-t 0` option.

With threads, the results are determined by the random seed only: the primaries of each event are drawn from
the seed and the event ID (also the CRY showers), Geant4 (MixMax engine, seeded with the whole seed) seeds
each event from the seed, and the events are written in event ID order. The same seed gives the same output
with any number of threads (`-t 1`, `-t 8`...; with `-e` the events running at the stop add a few entries that
depend on the threads); the serial mode (`-t 0`) gives the same primaries but another
Geant4 tracking (Geant4 does not re-seed each event there). Jobs with different seeds, consecutive ones
included, draw independent numbers.

The events are written by one thread at a time; with threads, the output trees compress the baskets of their
branches in parallel (ROOT implicit multithreading with the same number of threads), since compressing events
with many hits (tens of kB each) is slower than simulating them. The events finished and not written yet
(waiting for the compression, or for a slow event of a lower ID) are bounded to about 1 GB of memory,
estimated from their hits and tracks: above it the threads wait for the writing before their next event.

We encourage our users to use the multithreading feature especially when performing exploratory simulations.

### Overriding values from the configuration

The CLI interface allows to set a few different parameters without having to modify the configuration file.

- `restG4 simulation.yaml -o output.root` to specify the output file.
- `restG4 simulation.yaml -n 1000` to set the number of processed events (`n` in Geant4's `/run/beamOn n` or
  `nEvents` in the configuration). The scientific notation is accepted (`-n 1e6` or `-n 1E6`). At most
  2146483647 (the limit of `int` in Geant4 less a margin: Geant4 11.0 aborts a run near the limit at its end),
  also the number simulated when only `-e` or `--time` end the simulation.
- `restG4 simulation.yaml -g geometry.gdml` to specify the geometry file: from the launch directory if it is
  there (as `-o`), otherwise from the directory of the configuration, then in `geometryPath`.
- `restG4 simulation.yaml -s 12345` to set the random seed (a positive number).
- `restG4 simulation.yaml --runNumber 10` to set the run number.
- `restG4 simulation.yaml --set energy=2 --set foil=1` to change parameters of the `parameters` section for this
  execution (the file is not changed).
- `restG4 simulation.yaml --set foil=1 --update-gdml` writes the parameters in the constants and entities of the
  GDML files (so any viewer shows the geometry that is simulated) and exits without simulating.

restG4 has no interactive mode: the simulated events are viewed in restRoot with
`REST_Geant4_ViewEvent("output.root")` (3D viewer of the tracks and hits, libraries/geant4/README.md).

### Ending the simulation early

The simulation run will naturally end when the selected number of events have been processed. They can either
be specified in the configuration file or via the `-n` flag on the CLI. However, the user can also specify
additional conditions to end the simulation early.

- `restG4 simulation.yaml -e 1000` stops the simulation once the events finished have 1000 entries: no event
  starts after it, the events running are finished, and every event simulated is written and counted in the
  number of events of the metadata (`nEvents`, the exposure). The file has at least 1000 entries, a few more
  with threads (the events running at the stop), so their number depends on the threads. A Geant4 event
  taking more than 30 s is named in a warning (the writing, in event ID order, waits for it; the progress line
  says so).
- `restG4 simulation.yaml --time 1h20m30s` will signal the simulation to stop after 1 hour 20 minutes and 30
  seconds have elapsed since the start. You can specify any value using this format such as `1h15m`, `30s`, etc.
- Sending the interrupt signal (typically via `CTRL+C`) will signal the simulation to stop at the start of the next
  event, and it will attempt to save the results into disk before closing the process. A second `CTRL+C` ends
  the process at once: the file keeps the events of its last periodic save (every 5 minutes), without metadata.

The same limits can be given in the configuration (`nRequestedEntries`, `simulationMaxTimeSeconds` of the
`TRestGeant4Metadata`). With the `cry` generator and `maxExposureTime` the simulation also ends when CRY has
simulated that time. Without `nEvents` (0, and no `-n`) one of these conditions is required, otherwise restG4
stops with an error before simulating. The values of `-t`, `-s` and `--runNumber` must be integers in range.

### Output file size

`maxFileSize` of the `TRestGeant4Metadata` (e.g. `"2GB"`; B, kB, MB or GB) splits the output in subruns, as
restDAQ: when the file reaches that size (the bytes written, which grow by baskets of `outputBasketSize` of
the `TRestRun`, 1 MB per branch by default) it is closed after the current Geant4 event and the simulation
continues in the next subrun. The subrun number starts at the `subRunNumber` of the `TRestRun` (0 by default)
and increases by 1; with `[subRunNumber]` in `outputFileName` the name is resolved for each subrun, otherwise
the files after the first one add `_<subRunNumber>` before `.root` (`sim.root`, `sim_1.root`, `sim_2.root`...).
Each subrun is a simulation of its own, with the geometry and the metadata of its part: `nEvents` (the Geant4
events in it, stored or not), `computingTime`, times and entries of the run and the exposure (`exposureTime`
of the run, and with the `cry` generator its `showersUsed` and `exposureTime`, proportional to its events), so
the subruns add up to the whole simulation in a dataset or merged with `REST_MergeRuns`. The metadata of all
the subruns is written at the end of the simulation. Not with `biasingVolumes`. `restSubmit g4` moves (and
processes with `--process`) the subruns of each job.

The output trees are saved in the file every 5 minutes: if the job dies (a crash, `kill -9`, the time limit of
a batch system), ROOT recovers the file when it is opened and its trees keep the events written up to the last
save. The metadata (the run, the number of events processed, the exposure) is only written at the end, so
such a file cannot be processed by restManager.

## Volume biasing

To simulate a rare flux through a shielding (e.g. external gammas reaching a detector inside a lead castle),
`biasingVolumes` of the `TRestGeant4Metadata` defines virtual volumes (`virtualBox`, axis-aligned of side `size`,
or `virtualSphere` of radius `size`, centered at `position`) that are not part of the Geant4 geometry: they are
geometric tests applied to the steps. They must be nested, listed from the outermost to the innermost, each one
strictly inside the previous one (checked at start), and the primaries of the generator should start outside the
outermost one (a warning counts the ones inside, which are never stopped). `nEvents` is required.

With N volumes, one restG4 execution runs N + 1 stages (a Geant4 run each, in memory):

- Stage 0 simulates the `nEvents` events of the `generator`.
- In stage k (k < N), a particle entering volume k (the chord of a step, from its pre-step point outside the
  volume, crosses its surface: also a step that goes through the volume) is stopped. If its kinetic energy is
  inside the `energyRange` of the volume, its state is stored: particle (and ion charge), crossing point, the
  kinetic energy, direction and polarization of the pre-step point and the time interpolated at the crossing
  point (exact for neutral particles; for charged ones the energy loss in the part of the step before the
  surface is neglected). A particle entering with an energy outside `energyRange` is stopped and not stored: its
  contribution is lost. The secondaries created in that step after the crossing point are killed (they are
  part of the replayed history); a step in a kill volume is not biased.
- Stage k + 1 simulates each particle stored in stage k `biasingFactor` (of volume k, an integer >= 1) times,
  each one a new Geant4 event (with different random numbers) with the stored state as its primary. The particles
  of all the threads are collected, and sorted by event ID, before the next stage, so the result is
  reproducible with the same seed and threads.
- The last stage (N) is a normal simulation without stopping. Only its events are written to the output, with
  the usual conditions (`energyRangeStored`, `saveAllEvents`, `nRequestedEntries`...). Their primaries are the
  replayed particles (on the surface of the innermost volume), and their event IDs are the Geant4 event IDs of
  the last stage: event i replays the particle i / `biasingFactor` (of the innermost volume) stored by the
  previous stage.

All the output events have the same weight, 1 / `biasingTotalFactor`, the product of the factors of the volumes:
the output represents `biasingTotalFactor` times the statistics of the primaries simulated in stage 0. The
`TRestGeant4Metadata` of the output stores:

- `nEvents` (`GetNumberOfEvents`): the events of the generator simulated in stage 0.
- `biasingTotalFactor` (`GetBiasingTotalFactor`, `GetBiasingEventWeight` = 1 / factor).
- `biasingStageEvents`: the events simulated in each stage (`GetBiasingStageEvents(k)`, N + 1 values).
- `biasingStageParticles`: the particles stored in stage k entering volume k (`GetBiasingStageParticles(k)`).
- `GetEquivalentNumberOfEvents()` = `nEvents` x `biasingTotalFactor` x `GetBiasingCompletedFraction()`: the
  primaries the output represents, to normalize (e.g. a rate = counts / equivalent events x primaries per second
  of the source). The completed fraction is 1 when all the stages were completed, the fraction of the last stage
  simulated when it was stopped early (`-e`, `--time`), and 0 if the simulation was stopped before the last stage.
  With the `cry` generator, `GetEquivalentCRYExposureTime()` is the exposure the output represents.
- `GetEquivalentExposureTime()`: the exposure, the real time the output represents (not the computing time,
  `computingTime`): that of CRY (`cry`), the events / (flux x surface) of the `cosmic` generator (the flux of
  its source, from the units of its histogram, the title of its z axis: counts / s / cm2 per bin or per eV,
  keV, MeV or GeV; not computed without them), the events / (`flux` x surface) of a `surface` generator
  with a shape (`flux` in counts / s / cm2: through the surface of a wall, circle or cylinder; for a sphere
  the omnidirectional flux of an isotropic field, times its cross section pi r^2, with the angular
  distribution `Sin2theta`, e.g. environmental gammas), or the events / `activity` of the other generators (e.g.
  `activity: 10 mBq`, the decays of a contamination); 0 if it cannot be computed. restG4 writes it in the run
  (`exposureTime`, seconds), used by the datasets and `TRestAnalysisPlot` for the rates.

Without `biasingVolumes` restG4 runs as before (a single stage), the equivalent number of events is `nEvents` and
the weight 1. The time limit (`--time`) is for the whole simulation; if it is reached (or CTRL-C) before the last
stage, or a stage stores no particle, the simulation ends with a message and the output has no events.

```yaml
  geant4Metadata:
    class: "TRestGeant4Metadata"
    nEvents: 100000
    biasingVolumes:                # from the outermost to the innermost
      - type: "virtualSphere"
        position: [0, 0, 0]
        size: 25 cm                # radius
        biasingFactor: 10
        energyRange: [1 keV, 2 MeV]
      - type: "virtualBox"
        position: [0, 0, 0]
        size: 12 cm                # side
        biasingFactor: 10
        energyRange: [1 keV, 2 MeV]
```

The full example is `examples/09.Pb210_Shield/Biasing.yaml` (gammas from a wall towards the lead box, two
stages of factor 10: weight 1 / 100).

## Cosmic-ray showers with CRY

The generator `type: "cry"` calls CRY during the simulation: each event is a shower, with all its particles. The
options of CRY are in their own section of the `TRestGeant4Manager`, of class `TRestGeant4CRY` (`subBoxLength`,
the side of the square where the particles start, `latitude`, `altitude`, `date`, the `particles` returned,
`maxExposureTime`...), as the physics lists; the generator only places the square: its `position` and its
`verticalAxis` (the up of CRY) in the geometry. As the cosmic generator, only the particles crossing the world
are simulated: those starting outside it start where they enter it (their time delayed by the flight), those
missing it are removed, and the showers without any are skipped (they count in the exposure, not in the
events). The square can be larger than the world, as CRY needs it to sample the showers. The section is not
used with another generator, so a configuration can keep it for all its generators. Each thread has its own
CRY, with the seed of the simulation plus the index of the thread; the exposure is the sum of all. The
simulation stops at `nEvents` or, with `maxExposureTime`, when CRY has simulated that time (`nEvents` 0: only then); the
exposure simulated is stored in the `TRestGeant4Metadata` (`GetCRYExposureTime()`), to normalize to a rate. See
`examples/12.Generators/CRYSimulation.yaml`.

```yaml
g4Manager:
  class: "TRestGeant4Manager"
  ...
  geant4Metadata:
    class: "TRestGeant4Metadata"
    ...
    generator:
      type: "cry"
      position: [0, 1 m, 0]          # center of the CRY square, above the detector
      verticalAxis: [0, 1, 0]        # the up of CRY: the showers go down along -Y
  cry:
    class: "TRestGeant4CRY"
    particles: ["muons"]             # all by default
    subBoxLength: 3 m
    latitude: 42
    altitude: 0                      # 0, 2100 m or 11300 m
    maxExposureTime: 1 day
```

`particles` lists the particles returned by CRY, of `muons`, `neutrons`, `protons`, `gammas`, `electrons`
(electrons and positrons), `pions` and `kaons`: e.g. `["muons"]` only the muons, `["neutrons"]` only the
neutrons, `["gammas", "electrons"]` the electromagnetic component. The showers keep only those particles; the
exposure is the same, the time simulated by CRY does not depend on the particles kept.

## Optical response tables: restG4Optics

`restG4Optics` computes with the optical physics of Geant4 (absorption, Rayleigh and Mie scattering, boundaries
and optical surfaces, wavelength shifting) the probability that a scintillation photon reaches a photosensor,
versus a distance, for `TRestDetectorLightCollectionProcess` (detector library). It is a separate executable,
not a mode of `restG4`: the photons are the primaries, no `TRestGeant4Event` is written and the optical physics
is not in the physics lists of `restG4`. The configuration is a `TRestGeant4OpticsManager` section (geant4
library) with one response; another response is another configuration (or the same one with `--set`).

```
restG4Optics <config.yaml> [--set name=value ...] [--threads N]
restG4Optics --version
```

```yaml
optics:
  class: "TRestGeant4OpticsManager"
  gdml: "NaI.gdml"                    # relative to the configuration file
  responseFile: "NaI_collection.root" # relative to the launch directory
  seed: 1                             # default
  timeBins: 100                       # default
  scintillator:                       # or fibre (below)
    volume: "crystal"
    readoutVolume: "pmt"
```

| Response | Keys (defaults) | Result | Used as |
|---|---|---|---|
| `fibre` | `volume` (the fibre, a tube), `maxDistance`, `nodes` (30), `photons` (100000 per node) | Probability that a photon emitted at a distance r from the axis of the fibre leaves it by one of its ends (captured, re-emitted by the wavelength shifter and guided), at the middles of `nodes` equal steps from the radius of the fibre to `maxDistance`, along a line transverse to the fibre at its middle | `captureProbability` of the `localCapture` model, with `wlsMedium` (the transport along the fibre is the `wls` response of its medium) |
| `scintillator` | `volume`, `readoutVolume` (the photosensor or its light guide), `points` (10000), `photons` (100 per point), `distanceBins` (30) | Probability that a photon emitted at a point uniform in the volume (its daughters excluded) enters the readout volume, versus the distance of the point to the origin of the readout volume (as `TRestGDMLReadout::GetDistanceToReadout`), averaged in `distanceBins` equal bins from the closest to the farthest point | `collectionProbability` of the `attenuation` model: a veto bar, a NaI crystal or any other shape |

- **Geometry**: the GDML has the optical properties of the materials (`<matrix>` and `<property>`: `RINDEX`,
  `ABSLENGTH`, `RAYLEIGH`, `MIEHG`..., for the fibres `WLSABSLENGTH`, `WLSCOMPONENT`, `WLSTIMECONSTANT`) and the
  optical surfaces (`<opticalsurface>`, `<skinsurface>`, `<bordersurface>`: wrapping, reflectors); a constant
  property such as `WLSTIMECONSTANT` is a `<matrix>` of one value (`coldim="1"`). The material of
  the emission volume needs `RINDEX` and its emission spectrum, `SCINTILLATIONCOMPONENT1` (`FASTCOMPONENT`
  before Geant4 10.7); the photons are emitted with it, isotropic and randomly polarised. The shared
  materials of rest-common-materials (from v1.1) carry the optical properties of the usual scintillators,
  light guides, fibres and windows (BC408, PMMA, NaI, glass, Y11, the LiquidO scintillators); the optical
  surfaces stay in the geometry of each detector. The parameters of the configuration replace the GDML
  constants and entities, as in `restG4`.
- **Volumes**: regular expressions searched in the paths of the volumes, as the `volume` and `readoutVolume`
  of a `TRestGDMLReadout` (e.g. `"scintillator$"`); exactly one match, and for `readoutVolume` exactly one in
  the parent volume of `volume`.
- **Detection**: a photon is counted, and stopped, when a step from inside the fibre (in its volume, not
  starting on an end face: a photon of the medium reflected on the face is not counted) ends on one of its end
  faces (`fibre`), or when it enters the readout volume or a volume inside it (`scintillator`); its arrival
  time includes the re-emission delays of the wavelength shifters. The cell of a fibre must be short compared
  with the attenuation length of the fibre (that attenuation is the `wls` response, not part of the capture).
- **Output**: in `responseFile`, the `TGraphErrors` `<name>`, `responseName` or the last level of the `volume`
  expression without the characters of regular expressions (e.g. `scintillator` for
  `"veto([0-9])/scintillator$"`; `responseName` for several responses of the same volume name in a file): the
  probability versus the distance in mm, binomial errors, read with `"file.root:<name>"`; the `TH2D`
  `<name>_time` (arrival time in
  us versus the distance) and the metadata `RESTMetadataStore/<name>`: the configuration, the response, the
  geometry used (paths, radius and half length of the fibre, position of the readout volume, events) and the
  generator (Geant4 version, date, code version, seconds). A response already in the file is skipped unless
  `overwrite: true`; several responses can be in one file.
- **Workflow**, as the tables of `restGarfield`: a project keeps the configuration of `restG4Optics` beside
  its pipelines (its geometry with the optical surfaces, the materials of rest-common-materials) and commits
  the response file it computes (small, and slow to compute again), recomputed after a change of the
  geometry or of the optical properties (`overwrite: true`). A pipeline reads it in
  `captureProbability`, `collectionProbability` or, for the channels of some volumes (e.g. vetoes of two
  lengths, a response each), `channelResponses` of `TRestDetectorLightCollectionProcess`, which writes the
  curves it read and the `generator` of the file to its metadata (`responses`).
- **Reproducibility**: the random engine of Geant4 is re-seeded at each event from `seed` and the event
  (`TRestGeant4OpticsManager::GetSeed`), and the response is filled in the order of the events: the same
  result with any `--threads`. The emission points of `scintillator` are drawn with `TRandom3(seed)`.

## Examples and tests

`examples/` has a directory per example (`01.NLDBD` to `15.OpticalResponse`, the last one for `restG4Optics`) with the configuration files and
the geometry; run each one from its directory (e.g. `cd 08.Alphas; restG4 alphas.yaml`), see
`examples/README.md`. They are installed in `examples/restG4`. With `BUILD_TESTING` the examples are tests
(`test/`, ctest label `restG4`): each test runs restG4 (and restManager) on a copy of `examples/` with few events
and checks the output.

## Structure of the output file

The output file is a REST run file (read with `TRestRun`, restManager or the REST browser):

- `TRestGeant4Event`: the tree of the events. Each entry is an event (or a sub-event of a radioactive decay chain,
  see `subEventTimeDelay`) with the primaries, the energy deposited in the sensitive volumes and in each volume,
  and the tracks with their hits (removed if `storeTracks` is false). Only the events with energy in the
  sensitive volumes inside `energyRangeStored` are stored, unless `saveAllEvents`.
- `AnalysisTree`: the analysis tree of the run, an entry per event.
- The metadata: the `TRestRun` (with its start and end times), the `TRestGeant4Metadata` (with the number of
  events processed, the simulation wall time, the Geant4 version and the geometry information) and the
  `TRestGeant4PhysicsLists`.
- `Geometry`: the geometry (`TGeoManager`), with its hash, so the geometry of the runs can be compared without
  reading it.

At the end, restG4 checks that the event, the metadata, the geometry and the analysis tree can be read from the
file.
