# Changelog

Changes of each release of rest-for-physics-toolkit (rest-framework). The pull request that sets the
`VERSION` of a release moves the entries of "Unreleased" under its version (CONTRIBUTING.md, Versions and
releases); the notes of the GitHub release are the section of its version, followed by the list of its pull
requests.

## Unreleased

- TRestDataSetGainMap: the rejected segments calibrated again after each refit (Refit, RefitAt, RefitFull),
  with their valid neighbours (`fillRejected`) or the whole readout: a refit that failed took the whole
  readout also with `fillRejected`, and the segments filled with a segment, or calibrated with the whole
  readout, kept the calibration before its refit. The gain maps computed without refits do not change.
- TRestTrackGainMapProcess: a hit at the centre of a track shared by its two halves, as in
  TRestTrackLineAnalysisProcess (it counted in the second one, and a symmetric track could be oriented
  against the track of the other projection).
- TRestDataSetTimeCorrection: a rejected block between two valid blocks with the same mean time takes the
  position of one of them (it was NaN).
- TRestDataSet: the warning with the parameters that differ between the processings of the runs shortens the
  long lists (e.g. the blocks of the time correction of each run), with their number of values.

## 3.4.1 (2026-12-24)

The AlphaCAMM simulation and analysis against the 222Rn data (#39 to #41): the gain map applied to each
hit of the tracks, the drift of the gain in time corrected in the datasets and a resolution independent of
the energy in the smearing; `*` the only wildcard of the patterns. Compatible with 3.4.0: the new
parameters keep the earlier results by default.

- TRestDetectorHitsSmearingProcess: `constantTerm`, a resolution (FWHM %) independent of the energy added in
  quadrature to the square root law, e.g. the non-uniformity of the gain of a readout, which dominates at
  high energies (the alphas of AlphaCAMM: 20 % FWHM at 6 keV is 0.66 % at 5.5 MeV); with `subtractFano` the
  Fano part is subtracted from the square root term only.
- TRestDataSetTimeCorrection (analysis library): the drift in time of an observable corrected, e.g. the gain
  along a run: the position of a line of the reference (its cuts) in blocks of `entriesPerBlock` entries in
  time, by a gaussian fit (or the median, also when the fit fails) in the whole range or in a window that
  follows the line (`fitWindow` sigmas), and each event scaled to the scale of the first block with the
  position of its block or interpolated linearly between the blocks (`interpolation: linear`)
  (`<name>_<correctedObservable>`, `<name>_Factor`); a block without a valid position interpolated in time
  between its valid neighbours.
- TRestTrackGainMapProcess (connectors library): the gain map of a dataset (TRestDataSetGainMap) applied to
  each hit of the tracks of an event, for the tracks that cross regions of different gain (e.g. alphas): the
  energy of each hit multiplied by the calibration of its segment relative to that of the whole readout.
  With two complementary `projections` (strips, `[XZ, YZ]`), the missing coordinate of a hit comes from the
  straight line of the main track of the other projection, oriented by its Bragg peak, at the same fraction
  of the track.
- TRestDataSetGainMap: `peakEstimator: median`, the position of each peak by the median of the counts in its
  window instead of a fit (TRestPeakFit::MedianPeak), robust for segments of few entries or asymmetric
  peaks: for the alphas of AlphaCAMM, 15 mm segments with 50 to 300 tracks each give a narrower line than
  the fits of 30 mm segments. `fillRejected`: a rejected segment takes the mean calibration of its valid
  neighbours instead of that of the whole readout, far from it when the gain changes by 20 % between
  regions.
- File and observable patterns: `*` is the only wildcard (`?` is a literal character, as it already was in
  the matching); the documentation of TRestDataSet, TRestDataSetProcess and TRestDataSetCombine said `*` and
  `?`, and TRestRun did not open an input file with `?` in its name.

## 3.4.0 (2026-12-22)

The rest of the code review (#30 to #37): bugs fixed, open decisions, robustness, structure and tests;
configuration versions, restG4 with Geant4 11.5 and output files split by size. Not compatible with 3.3.0:
TRestDetectorHitsDriftProcess drifts every electron by default (`maxHits` 0), restG4 decays every nuclide
whatever its lifetime (more decays of long-lived nuclides such as 232Th), a value with units of another
quantity than its field and the `cuts` of a process on an observable of a later process are errors, and
`TRestWithUnits` takes the quantity of its member as template argument. The configurations of 3.2.0 and
3.3.0 are still read (`configVersion`).

- TRestDetectorHitsDriftProcess drifts every electron by default (`maxHits` 0, was 1000). With macro-electrons
  the charge of each channel fluctuates as for maxHits electrons: for the 5.3 MeV alphas of AlphaCAMM, 2000
  gave the same energy, track widths and strips over threshold as every electron, but the highest strip 8 %
  higher and the residual of the line fit 11 % larger, for half of the time. Changes the simulations of
  events above 26 keV (1000 x W in argon) without `maxHits`; the examples of libraries/connectors keep 1000.
- Configuration versions: the keys of each metadata class have a version (`configVersion`, written with the
  stored metadata; 1 when not given). A class renaming or removing a key increases it and upgrades the older
  configurations when they are read, with a warning per old key, so the YAML files and the REST files of
  earlier versions are still read (`TRestMetadata::GetConfigVersion`, `UpgradeConfig`, `RenameKey`,
  `RemoveKey`). First uses, for the configurations of 3.2.0: `channelIds` of
  TRestDetectorSignalRecoveryProcess read as `deadChannels`, and `ionLimitStepList` of
  TRestGeant4PhysicsLists ignored with a warning (they were errors). A configuration of a newer version
  gives a warning. The datasets and the history of the REST files compare the configurations without
  `configVersion`.
- restG4 `-e` (requested entries) with threads: a slow Geant4 event no longer stalls the run. The events are
  written in event ID order, and one long event kept every later event in memory (8 GB in a 39Ar simulation
  of IAXO), the stop came only once it was written, and the end of the run waited for other slow events. Now
  the run stops when the entries of the events finished (written or waiting to be written) reach the requested
  ones; the events running then are finished, and every event simulated is written and counted in the events
  of the metadata (a few more entries than requested with threads). The events finished and not written are
  bounded to about 1 GB of memory (estimated from their hits and tracks): above it the threads wait for the
  writing before their next event. With threads, the output trees compress their baskets in parallel (ROOT
  implicit multithreading): one thread wrote about 1700 39Ar entries per second (44 kB each) while 32 threads
  simulated 20000 events per second. An event taking more than 30 s is named in a warning; the progress line
  gives one number per quantity (entries written, updated per event, and the requested ones; Geant4 events
  simulated and their rate; time) and the event the writing waits for.
- Small fixes of core and tools:
  - `TRestRun::GetNextEntry` on a run just opened reads the entry 0 (it skipped it; `GetCurrentEntry` is -1
    before the first read); `SetObservable` on a branch of another type (e.g. copied from the input analysis
    tree) is an error, not wrong values; an `AnalysisTree` that is not a TTree is an error, not a crash.
  - Without input file the number of input events of a process is unknown (-1, it was 0): a generator that
    does not give its own number runs `eventsToProcess` events instead of none; an empty event loop warns.
  - TRestDataSetProcessManager keeps the pattern of `outputFileName` for another Run of the same object (it
    resolved the name already resolved); the dataset written is `fWrittenFileName`, and the stored
    configuration has the name resolved.
  - TRestAnalysisPlot: `binSize` (in `scale`) of a 2D histogram is the bin area; a statistic (`mean(x)`...)
    is a whole word (not `fmax(x)`), computed only for the `{...}` of a label; a plot updates the files
    written by the earlier plots of the same manager only (not those of another manager of the process).
  - `TRestTools::StringToInteger`: the whole text is the number, hexadecimal only with a leading `0x`, and
    in the range of int (0 with an error otherwise: "10x5" gave 10, a large value overflowed);
    `ReadGeometry` reads again a file or a geometry written again.
  - REST_MergeRuns: the eventID of merged simulations must fit in an int once shifted (it wrapped).
  - TRestBrowser: Next and Previous at the ends keep the entry; the geometry shown is the one of the open
    file (it could be that of the previous file). TRestEventViewer: a canvas per viewer (a second viewer
    deleted the canvas of the first). `TRestMetadata::ReadMetadata`: the parser error in the message.
- Small fixes of the analysis library:
  - TRestFFTAnalysis: `DivideBy` sets a bin with a null divisor to 0 with a warning (the DC of
    `SecondOrderAnalyticalResponse` is 0, `ApplyResponse` with it gave NaN everywhere); the responses with
    `nfft <= 0` are empty (they wrote out of an empty spectrum).
  - `TRestPulseShapeAnalysis::GetIntWindow` with the times of delayed decays (window index beyond an int);
    `TRestPeakFit::FindPeakWindow` of a negative peak (the window was reversed).
  - TRestHitsAnalysis: `KMeansClustering`, `GetTrackEnds` and `GetTwistWeighted` without an energy per point
    return no result (they read out of the energies); `GetTwist` with `m` beyond the points stops at the last.
  - TRestDataSetTMVA: a reader per slot of the data frame (it took the global thread pool); TRestDataSetTMVA
    and TRestDataSetCalibration no longer leak the ROC curve and the linear fit read from a file.
- Small fixes of the detector library:
  - `TRestDetectorChargeResponse::GetTransportTable` with a field that is not positive (or NaN) throws; it
    crashed when the transport tables were loaded.
  - Decoding files: comments and blank lines indented by tabs, and lines ending in `\r` (files written on
    Windows), are skipped; they were reported as malformed.
  - Views of a TRestFibreReadout read at both ends: a signal at the second read end highlights its fibre
    too (only the first end did).
  - TRestDetectorSignalShapingProcess with the `exponential` response (instantaneous rise): the waveform has
    a point at the time of each charge, so an isolated charge q gives a pulse of height gain * q (the grid
    of steps of shapingTime / 10 missed the maximum by up to 10 %), and the response is computed up to 10
    shaping times (5 lost 0.7 % of its integral). gaus, shaper and shaperSin are unchanged.
  - TRestDetectorLightCollectionProcess: a `captureProbability` or `collectionProbability` graph read from a
    file (restG4Optics) is constant beyond its points, as a histogram; it was extrapolated with the slope of
    its first or last segment (e.g. the veto responses of restG4Optics start at about 90 mm from the
    readout).
  - TRestDetectorHitsDriftProcess: `maxHits` counts only the energy of the hits drifted; a hit removed by
    the cuts (behind the readout, beyond the cathode, out of the grid of the drift response) left fewer
    electrons than maxHits to the others. The class documents the macro-electrons of maxHits.
  - TRestDetectorSignalPeaksFinderProcess sorts the points of each signal in time before looking for its
    peaks (a signal may hold them in any order).
- Small fixes of the raw and track libraries:
  - TRestRawMultiFEMINOSToSignalProcess (.aqs): in a built event, a card with another event count than the
    first one (cards out of sync) gives a warning and the event keeps the header of the first card; that
    count was taken as the header of the next event, which then had a wrong ID and time. Channels after the
    End of Event in a frame, outside a built event, give a warning. Both are counted at the end of the run.
  - TRestRawFemDAQToSignalProcess with `setRunStartEndFromEvents` and no event read keeps the times of the
    file (the run started at DBL_MAX and ended at 0); it and TRestRawFeminosRootToSignalProcess start over
    when initialised again (the times and the entry of the previous initialisation were kept).
  - TRestRawSignalAnalysisProcess: `Width` is the width of the highest peak in `integralRange` (it took the
    whole signal, e.g. the first bin of the FEMDAQ files of IAXO-D1, which is not a sample); a fitted maximum
    outside the signal (set to 0) is left out of MinPeakAmplitude, MinPeakTime, MaxPeakAmplitude,
    MaxPeakTime and AveragePeakTime (it gave 0 to the minima).
  - TRestTrackReductionProcess with `kMeans`: the sigmas of the input hits (e.g. tracks already reduced) stay
    in the sigmas of the nodes, as without kMeans (`TRestHitsAnalysis::KMeansClustering` takes them).
  - TRestTrackLineAnalysisProcess takes a track without energy as the main track (the event was rejected),
    as `TRestTrackEvent::GetMaxEnergyTrack`.
  - TRestTrackAnalysisProcess: a projection without tracks gives NaN in MaxTrack_P_Mean, Sigma and
    GaussSigma (0, as a track at 0), and in SigmaBalance.
  - TRestTrackPathMinimizationProcess, `Branches`: the median step leaves out the steps of 0 (coincident
    nodes made it 0 and every other step a jump), and a `cyclic` path counts its step back to the first hit.
- Small fixes of the geant4 library, restG4, restG4Optics and restGarfield:
  - TRestGeant4Track: a track not valid (without event, or its index out of the tracks of the event) throws
    std::out_of_range in the accessors of one value, as a hit index out of the track; the hit accessors read
    the hits of other tracks and the others dereferenced a null event. The counts, sums and lists stay 0 or
    empty.
  - TRestGeant4Event: every lookup of a track ID, also `GetTrackIDToTrackIndex() const`, rebuilds the index
    if its size differs from the tracks (the const getter never did). `GetFirstDepositTime` documents that
    an active volume with `chance` < 1 moves the time origin in the events that store its hits.
  - restG4 `resetGlobalTime`: only the products of the decay step get the global time 0; every secondary of
    the decaying ion not yet tracked did (e.g. its delta electrons in flight, then placed at the time of
    the decay).
  - restG4: a world that is not a box (a tube, a sphere) is accepted; the cosmic sphere and the CRY world
    use the box around it (it crashed). `-g/--geometry`: a file found from the launch directory is used
    from it (as `-o`), otherwise from the directory of the configuration, then `geometryPath` (it was only
    searched from the directory of the configuration). DetectorConstruction members initialised.
  - restG4Optics, `fibre`: a photon is detected only by a step starting inside the fibre volume and not on
    an end face; a photon of the surrounding medium reflected on an end face could be counted. The fibre
    responses of the projects can be computed again (`overwrite: true`).
  - restGarfield gain tables: the transparency (fraction of the avalanches with electrons at the anode) is
    a new graph of the table, and the mean gain and theta are those of these avalanches (the avalanches of
    size 0 lowered both, theta could be negative), as the amplification responses.
    TRestDetectorAvalancheProcess amplifies each electron with that transparency (`transparency` given:
    used instead). The gain tables must be computed again (`overwrite: true`).
- Small fixes of connectors and halo:
  - REST_DAQViewer: the step is at least 1 (0 froze the live mode), and a setting of the settings file that
    cannot be read is ignored with a warning (the viewer did not open).
  - TRestHaloTrimProcess `uncertainties: stdDev`: the uncertainties from the standard deviation of the bins
    kept; that of TRestHaloGraphToEventProcess includes the edges of the band, which inflated them and biased
    the weights of TRestHaloCombine (GraphToHalo.yaml uses it in the trim).
  - TRestHaloGraphToEventProcess: graph numbers out of the range of int or repeated (_007 and _7) give a
    warning and the order of the names (they threw or gave the same event ID).
- The `cuts` of a process on an observable of a later process are an error (they were evaluated before that
  process ran, on the value of the previous event).
- `TRestHitsAnalysis::MergePoints` (TRestTrackReductionProcess) leaves out the points with a non-finite
  coordinate or energy: with one of them the merge never ended. `TRestCut::GetObservables`: the branches read
  by its conditions.
- Geant4 processes sharing type and subtype (e.g. eIoni, hIoni and ionIoni, or the `*Inelastic`): every name
  is stored (`processIDsMap` of `TRestGeant4Metadata`) and gives the ID, so `processes: ["hIoni"]` of
  `TRestGeant4AnalysisProcess` no longer fails with "not in the physics information" when another name of
  the ID came first (with threads, depending on the run). The name of the ID is the first in alphabetical
  order, the same in every run.
- TRestDataSetCalibration leaves out of the linear fit a peak fitted at the edge of its window (within a
  bin: the mean of the fit is bounded to the window, so it is not a peak), as TRestDataSetGainMap
  (`TRestPeakFit::IsAtWindowEdge`, shared). It biased the slope; a calibration changes only if one of its
  peaks was at the edge.
- restG4 no longer creates a `G4Region` for each sensitive volume in every thread (without production cuts of
  its own, they used the default ones; several threads wrote the region of the shared logical volume).
  Same results.
- The dataset processes applied to a run (the `TRestDataSetProcessManager`, each process with its results and
  the `TRestCut` used) are stored in its processing (`RESTDataSetProcessing`, `TRestDataSet::GetProcessing`),
  also by `TRestDataSetProcess::UpdateFile`: a dataset merging datasets calibrated differently keeps the
  calibration of each run (before, only the metadata of the first input).
- restG4: `maxFileSize` of the `TRestGeant4Metadata` (e.g. `"2GB"`) splits the output in subruns, as restDAQ:
  `sim.root`, `sim_1.root`... (or the `[subRunNumber]` of `outputFileName`), each with the geometry and the
  metadata of its part (events, computing time, entries, exposure), so they add up to the simulation.
  `restSubmit g4` moves and processes the subruns of each job. `TRestTools::ParseSizeToBytes` (was
  `TRestRawDAQMetadata::ParseSizeToBytes`).
- TRestDetectorSignalRecoveryProcess: a live channel between two groups of dead channels keeps a third of its
  charge and gives a third to each group (a neighbour of n groups: 1 / (n + 1) each); it gave a half to each
  and was emptied. Same results with one group per neighbour.
- `TRestMetadata::IsFieldGiven(key)`: whether a registered field was given in the configuration (throws if the
  key is not a field), used by TRestDetectorMedium for `components` and `pressure`. The histogram files of the
  restG4 energy and angular distributions are made absolute by the distributions and stored through their
  fields. No configuration node is read or written by hand outside the field registry (TRestDataSet aside).
- A value with units of another quantity than that of its field is an error (`driftField: 1 kV`,
  `driftVelocity: 2 mm`); they were converted with the factor of the unit given. `TRestWithUnits` takes the
  quantity of the member as template argument (`TRestWithUnits<REST_Units::Energy>`,
  `TRestWithUnits<REST_Units::Voltage / REST_Units::Length>`, `TRestPairWithUnits<REST_Units::Time>` for a
  pair; `REST_Units::Quantity`), checked when the YAML is read; `REST_Units::ParseUnits` gives the dimension
  of a units expression and `REST_Units::CheckDimension` checks a value. Every configuration of the
  examples, tests and projects already used the right quantities.
- The pipeline tests check that the event info of the AnalysisTree (eventID, subEventID, time, ok) is that of
  every event tree of the output. It is taken from one event of the entry (the input AnalysisTree or the
  first event stored), the same as the last one because a process copies the info of its input and only a
  generator sets it (documented in TRestEventProcess and the migration guide).
- restG4 with Geant4 11.5 (tested with 11.0.3, 11.3.2 and 11.5.0; CI stays on 11.0.3). A primary
  generated outside the world (the `cosmic` generator, on the sphere around the world, or a generator larger
  than the world) starts where its line enters the world, later by its time of flight, and one whose line
  does not cross the world is not tracked: Geant4 11.5 aborts the run for a primary vertex outside the
  world, 11.0 did not detect it. The event keeps the origin generated, and `saveAllEvents` stores also the
  events without tracks.
- restG4 decays every nuclide whatever its lifetime: Geant4 11.2 and later keep stable those living more than
  1 year (238U, 232Th, 210Pb, 55Fe), and 11.0 dropped the decays sampled after 1e27 ns (21 % of the 232Th
  decays). New option `thresholdForVeryLongDecayTime` of `G4RadioactiveDecay` (a time) for a threshold.
- restG4 README: unset the dataset variables of Geant4 (`G4LEDATA`...) of another version before sourcing a
  new `geant4.sh` (since 11.2 it sets only `GEANT4_DATA_DIR`, and the old variables take precedence).
- restG4 without leptons in the physics lists (geantinos) and several threads: the stacking action of each
  thread defined the neutrinos it kills, inserting them in the shared particle table at the same time
  (random fatal G4Exception PART122, seen in the CI of master on `MaxFileSize`). They are looked up instead.
- Robustness of the code review:
  - TRestDataSetTMVA gives the entries to TMVA in the order of their keys (runIndex, eventID, subEventID):
    the random split of `splitOptions` is the same with the implicit multithreading of ROOT, where Take
    changes the order in each run. The split of the samples changes, so a BDT trained again differs
    slightly from the one trained before.
  - TRestPeakFit: a fit is `valid` with status 0, a covariance matrix accurate or forced positive definite
    (`covQual`, new in the result) and the sigma away from its limits; TRestDataSetCalibration and
    TRestDataSetGainMap give the reason in their warning (only the messages change).
  - The failed fits of the signal maximum (gaussFit, landauFit, agetFit) warn with the verbose level of
    the process, the repeated warnings suppressed (they were written always); a free baseline of
    `FitAget` is limited by the values of the signal (it was [-100, 350] ADC).
  - TRestRawFemDAQToSignalProcess takes the samples per signal from the size of `pulses` (512 in the
    FEMDAQ files): a size that is not a multiple of the signals is an error (it gave short or empty
    signals), as a `startTime` or `endTime` that is not a number (with the file name).
  - TRestDataSetCombine: a combined column named `<name>_entry` or `<name>_matched` is a clear error.
  - restG4: a GDML volume generator whose daughters fill the volume is an error after 10^7 points
    (an endless loop before).
- Structure of the code review (no change of results):
  - Tools and executables: the units map is constant (read by several threads); `TRestTools::isANumber`
    accepts only decimal numbers (not "nan", "inf" or hexadecimal ones, which `std::stoi` then rejected);
    the progress bar counts with 64-bit integers and its estimated time has a fraction of a second per
    event (0 for fast loops); restManager corrects an invalid `--e` (ignored) or `--j` / `nThreads` (1
    thread) with a warning; restRoot passes a plain ROOT file to ROOT without the warnings of a REST file,
    and opens a REST file whose path has quotes or backslashes.
  - Messages: the remaining output through `std::cout` outside the Print methods (readouts built,
    decodings loaded, downloads, browser, DAQ viewer and monitor...) goes through the log
    (RESTInfo/RESTLog/RESTWarning/RESTError): it follows the verbose level and is written to the log file.
    Several of them (readout geometry built, decoding loaded) are now shown only with `verbose: info`.
  - TRestDataSet: the comparison of the setups of the files is `TRestDataSet::FirstSetupDifference`.
    TRestBrowser deletes the widgets of both control panels when deleted (a click on the ROOT browser called
    the deleted object). A label of TRestAnalysisPlot that is a single number (e.g. `{entries}`) is
    evaluated without compiling a TFormula.
  - TRestFFTAnalysis: `GaussianSecondOrderResponse` and `SecondOrderAnalyticalResponse` removed, models of
    the response of an electronics of the legacy code (a deconvolution process never used) with
    frequency factors of its sampling.
  - Detector and raw: the `attenuation` model of TRestDetectorLightCollectionProcess draws arrival and
    detection of the photons in one binomial (probability to reach the readout times quantum efficiency),
    as `localCapture`: the same distribution, other photoelectrons with the same seed (reference of the
    veto pipeline regenerated). With `shiftsFile` and nThreads > 1, TRestRawSignalTimeShiftProcess measures
    the shifts once, in the first thread, instead of once per thread.
  - Geant4 and restG4: the energy and angle units of a joint histogram (`TH2D`, `cosmic`) are read from the
    titles of its axes (TeV, GeV, MeV or keV; deg, rad or mrad), MeV and degrees without them as before.
    The particles of the selections of TRestGeant4AnalysisProcess are compared by their IDs. The drawings
    of TRestGeant4Event give colours to mu+, neutron and proton and no message for the other particles; the
    3D viewer checks that the event is a TRestGeant4Event. restG4 records the first point of each track in
    its tracking action (no stepping verbose, Geant4 without G4VERBOSE works), has no `-i/--interactive`
    option (never implemented) and does not install its headers (generic names such as `Application.h`).
- Tests of the code review (the code changes only for the bugs found by them, in raw and geant4):
  - Core: the event pipeline with a toy event and toy processes (Pipeline.cxx): the routing between
    the stages, `outputEventStorage` and `inputEventStorage`, events rejected by a process and by a cut
    (TRestSelectionProcess), a generator read until its end, the history of repeated section names and
    `GetEntryWithID` with a subevent tag; a list of metadata written back; the farthest hits above 500
    hits. TRestDataSet: the setup and the processings of the runs, dates, units and run parameters in
    the conditions and cuts, a dataset opened with a column added and written again. TRestAnalysisPlot:
    normalize, scale, timeDisplay, 2D histograms, automatic range, expressions, vector observables, empty
    histograms, output names with run keys and expressions, `save` per plot.
  - Analysis: TRestDataSetProcessManager (inputFormat and outputFileName, the reference closest in time,
    the processes of a processed input), the options of TRestDataSetCalibration (zeroPoint, crystalBall,
    backgrounds, peakSearch, a peak without counts), two TMVA trainings and the stored weights read back,
    the function of a peak fit kept in its histogram, the correlation of the shaped noise, vector and text
    columns in TRestDataSetCombine.
  - Detector: the centre of a rotated and moved Micromegas readout computed by hand, a decoding file with
    tabs and comments, a GDML readout exported and imported, SignalRecovery with groups of dead channels
    and at the edges, the shaper of SignalShaping and close charges, SignalToHits with the whole window
    and smoothing, a time projection without drift, the Gauss fit of HitsAnalysis, non-integer electron
    counts in the avalanche, photosensor hits of equal times in their insertion order.
  - Raw: TRestRawMultiFEMINOSToSignalProcess fed with synthetic frames (a built event of several cards,
    the header of the next event and the time bins, truncated frames and invalid words), the fixed event
    IDs of TRestRawFemDAQToSignalProcess, sizes and limits of TRestRawDAQMetadata, the FEM entries of
    TRestRawDAQSignalEvent copied, moved and stored. Fixed: a TRestRawDAQSignalEvent copied or moved from
    a plain TRestRawSignalEvent kept the FEM entries of its previous event; a
    TRestRawMultiFEMINOSToSignalProcess initialized again without EndProcess left its first file open.
  - Track: cyclic and heuristic paths of the path minimization, k-means on a reduced track, projections
    of the blob, line and track analyses, a main track without energy. The blob of an end is the first
    of its nodes of equal energy (documented).
  - Geant4: Decay0 files in both formats (the particles of the Geant3 IDs, truncated files), the
    joint sampling of formula2 (CosmicMuons) against the formula, the cylinder, circle and wall surfaces
    against their distributions, the origin of the cosmic generator on the disk normal to the direction.
    Fixed: a Decay0 file cut in a particle was read as a particle of ID 0 (a misleading error), an alpha
    without momentum or accepted; it is now an error naming the event.
  - Connectors: TRestGeant4ToDetectorHitsProcess (volume selection, times relative to the first deposit,
    TimeOffset), the integralThreshold trigger of TRestDetectorSignalToRawSignalProcess.
  - restG4: killVolumes, a storage chance below 1, resetGlobalTime, the cry generator (built with CRY), the
    fibre response of restG4Optics with 2 threads equal to the serial one, the order of
    REST_Geant4_ListIsotopes on a full chain.
  - restGarfield: the executable (arguments, `--set`, tables already computed), a gain table with Penning
    transfer.

## 3.3.0 (2026-12-19)

Code review of the framework (#26) and its follow-ups (#27, #28): bugs fixed with changes of results, faster
restG4, initialization and event processing, configuration errors that were accepted silently now throw,
and unused legacy API removed. Not compatible with 3.2.0: the simulations change (restG4 seeded per event
with MixMaxRng, `maxStep` for every charged particle, Lindhard quenching per recoil, simulated noise rounded
instead of truncated: retune the noise amplitudes), the event times of the Feminos files read by
TRestRawMultiFEMINOSToSignalProcess are halved (10 ns tick), the Micromegas strips are centred at
`positionRelative` (regenerate the readouts stored in ROOT files, and the datasets and gain maps), and
`ionLimitStepList`, `TRestRawPulsesViewer` and the removed `TRestHits` methods are no longer available.

- `TRestMicromegasReadout`: the strips are centred at `positionRelative` (the X strips were 1 pitch below
  it along their axis and the Y strips 0.375 pitch above it), the strip n of each axis at
  (n - (nChannels - 1) / 2) * pitch from it, and `globalRotation` turns the plane about its normal through
  that point (the in-plane part of `positionRelative` was rotated with the plane). Results change: the
  positions of the strips, so the hits, gain maps and position cuts. The readouts stored in ROOT files
  keep the geometry they were built with: those generated before must be regenerated
  (`REST_Detector_GenerateReadouts`), otherwise the channels of the simulated hits and the positions of
  the strips do not match. The examples read the readouts of rest-common-data v1.4, regenerated.
- `TRestPlotTools` (tools, installed): the line and fill styles and colors by name and the `Evaluator` of
  the `{expression|format}` of texts, used by `TRestAnalysisPlot` (before internal to core), available to
  the macros.
- `TRestRawPulsesViewer` removed: `REST_Raw_PulsesViewer(fileName, group = 72)` opens the file in
  `TRestBrowser` with the new plot option `group=N` of `TRestRawSignalEvent` and `TRestDetectorSignalEvent`
  (`DrawEvent`): a pad per block of N signal IDs, 72 an ASIC of the Feminos cards. A file being taken is
  followed with `REST_DAQViewer`. `TRestBrowser::SetPlotOption` sets the plot option from code.
- restG4: `magneticField` applied in every thread (it was ignored with `--threads`, the workers had no
  field), and no field installed when it is zero (every charged step went through the field propagator).
- Class documentation in the `.cxx` of every class of core, raw and track (and
  `TRestDetectorSignalRecoveryProcess`); the headers keep `\class`, a short `\brief`, a pointer to the
  `.cxx` and the authors (CONTRIBUTING.md).
- `landauFit` (`TRestPulseShapeAnalysis::GetMaxLandau`) gives the time and value of the maximum of the
  fitted Landau, as the other options of `maxOption` and `method`, instead of its location parameter and
  constant (about 5.5 times the peak). restG4 no longer prints the progress with `verbose: silent`
  (`printProgress` still prints it at any level). Documentation corrected: hit times are double, the
  inherited run keys include `exposureTime`, `subEventTimeDelay` compares the mean lifetime of the nuclei,
  the sigma of the `outliers` baseline option (about 0.38 sigma of gaussian noise, as legacy), the
  centring of the Micromegas strips, the search of live channels around a dead one, the `intWindow`
  threshold, the light chain of the detector library with `TRestDetectorPhotosensorProcess`, the generator
  files of the restG4 examples relative to the YAML, and the links of the restG4 banner.
- Long functions and files split, same behaviour: restG4 `Application::Run` (configuration, output file,
  run manager, simulation, report; the working directory restored also on errors),
  `TRestAnalysisPlot::DrawFrame` (booking, panels, plots, preview, saving, output file; the expression
  evaluator and the style names in their own internal unit) and `TRestPulseShapeAnalysis` (baseline, pulse
  features, fits, noise and shaping in four files).
- Ownership and state: the I/O state of `TRestRun` is private, read with accessors (`GetOutputFile`,
  `GetAnalysisTree`, `GetOutputAnalysisTree`, `GetOutputEventTree`, `HasInputEventTrees`, `AutoSave`;
  `SetOutputAnalysisTree` for the tests of the processes), and `CloseFiles` clears it: the input events are
  deleted, the metadata and entries of the input file forgotten, another file can be opened.
  `TRestGeant4Manager` owns its sections (`GetGeant4Metadata`, `GetPhysicsLists`, `GetCRY`); two sections
  of the same class are an error. `TRestGDMLParser::Import` holds the lock of the geometries and keeps the
  current `gGeoManager`; `TRestTools::GeometryPtr` owns a geometry, the one imported by
  `TRestGeant4GeometryInfo` is deleted with the metadata. The methods filling a `TRestGeant4Event` from
  Geant4 are in restG4 (`EventBuilder`), no longer declared in the library.
- Shared helpers instead of copies: `TRestStatistics` (median, quantile, linear interpolation, bins of a
  histogram of counts),
  `TRestPulseShapeAnalysis::PulseParameters` (the pulse detection keys of `TRestRawSignalAnalysisProcess`,
  `TRestRawSignalTimeShiftProcess`, `TRestRawSignalRecoverSaturationProcess` and
  `TRestRawToDetectorSignalProcess`, the same keys and defaults; `TRestDAQMonitor::GetPulseParameters`
  returns it), `TRestHitsData::TypeFromName` and `TRestHits::GetType()` (the hit type of a track),
  `TRestDataSetProcess::GetFoldExpression`, `TRestDetectorReadoutManager::FindReadout`,
  `TRestDetectorMedium::FindCharge`, and the `seed` of the processes with `fRandom` in `TRestEventProcess`
  (`InitRandom`, `SeedRandom`). The Z spacing of the 3D drawing of hits takes the median of an even number
  of steps as the mean of the two middle ones. Same results.
- Unused legacy API removed (not used by the framework, its examples nor the projects): `TRestHits`
  `Translate`, `RotateIn3D`, `MergeHits`, `SwapHits`, `RemoveHits` (`ClearHits` for a single view), `isNaN`,
  `GetVector`, `GetHitsPathLength`, `GetDistanceToNode`, `isSortedByEnergy`, `GetClosestHit`,
  `GetProjection`, `GetTransversalProjection` (and its methods are no longer virtual); `TRestTrackEvent`
  `SwapTrackHits`, `GetMaxTrackRelativeZ`, `GetMaxTrackBoundaries`, `KMeansClustering` (the one of
  `TRestHitsAnalysis` stays), `GetXYSize`; `TRestGeant4Metadata::Merge` (`REST_MergeRuns` merges the
  simulations), `GetMaxTargetStepSize`, `isVolumeStored`, `IsSensitiveVolume`; `TRestGeant4GeometryInfo`
  `GetRotation`, `GetMaterialNameOfLogical`, `IsAssembly` and the alternative path and name lists;
  `TRestGeant4EventViewer` `AddTrack`, `AddParentTrack`, `NextTrackVertex`, `AddMarker` (replaced by
  `GetScene`); `TRestDetectorSignal` `AddPoint`, `IncreaseAmplitude`; `TRestDetectorHitsEvent::GetClosestHit`;
  `TRestEveEventViewer` `SetMinRadius`, `SetMaxRadius`; `TRestBrowser::InitFromConfigFile`; restG4 dead
  code. An entry of `activeVolumes` with `sensitive: true` no longer overrides the `chance` and `maxStep`
  that a later entry gives to a volume it also matches (the later entry wins, as without `sensitive`).
- Faster initialization and dataset processes: the YAML references `${a.b}` read the configuration instead of
  copying it for each reference, and the regular expressions of `${ENV:...}`, `${PARAM:...}` and `${a.b}`
  are built once; `activateAllVolumes` (tens of thousands of fibres in rest-LO) finds the active volumes by
  name with a map instead of a search per volume, also in restG4; `TRestDataSetSignalSelection` and
  `TRestDataSetTMVA` no longer copy the values of the reference for each fold;
  `TRestDetectorSignalShapingProcess` sums at each sample only the points whose response reaches it
  (quadratic with many points per channel in the light chain); `TRestTrackReductionProcess`
  (`TRestHitsAnalysis::MergePoints`) removes the merged groups once per sweep. Same results.
- `TRestGeant4QuenchingProcess` resolves its volumes to volume IDs at initialization, as
  `TRestGeant4AnalysisProcess`: the volumes inside an assembly (Geant4 name `av_1_impr_1_<logical>_pv_0`)
  matched by their logical volume are now quenched (they were left unquenched without warning, e.g. the gas
  and the vetoes of IAXO-D1), and each hit costs one lookup of its volume ID instead of name copies and string
  maps. The sensitive volumes are found by ID too: inside an assembly the observables
  `sensitiveVolumeEnergyBefore/After` were 0 and the sensitive energy of the event was set to 0.
- Faster restG4: the volume of each step (ID, active, kill), the sensitive volumes and the active volumes
  with `chance` are resolved once per thread instead of name lookups at every step; the particle and process
  names are inserted the first time a thread sees their ID (two shared locks per step before);
  `removeUnwantedTracks` and `registerEmptyTracks: false` remove the tracks in one pass
  (`TRestGeant4Event::KeepTracks`); no regular expression per new track with `fullChain`. Same results.
- Faster events: `TRestRawSignalChannelSelectionProcess` removes the signals in one pass
  (`TRestRawSignalEvent::RemoveSignalsIf`; it moved the samples and rebuilt the views once per removed signal,
  e.g. keeping the veto of IAXO removes most of them), `TRestDetectorSignalEvent` finds signal IDs with an
  index (AddSignal searched the whole event for a repeated ID: quadratic with thousands of channels), and
  `TRestTrackEvent` keeps the first hit of each track (the sigmas of a hit summed the hits of the previous
  tracks). The positions of the channel volumes of a readout (`GetPositionFromChannel`, e.g. each signal of
  SignalToHits with a GDML readout) and of the readout volumes of `TRestGDMLReadout` (each hit of
  LightCollection `attenuation`) are computed once per geometry and read without the lock of the
  geometries, which serialised the threads. Same results.
- restManager reads only the event trees of the input file that a process takes (all of them with
  `inputEventStorage: true`): processing the hits of a file with Geant4, hits and raw events no longer reads
  and decompresses the Geant4 and raw events of every entry. `TRestRun::SetInputEventsToRead` restricts
  `GetEntry` in macros; by default it reads every tree, as before.
- restDAQ operation: a FEM, the TCM or the DCC that does not reply in 10 s stops the command file (and the
  run in progress), while an error code in a reply (e.g. an invalid command) is written with the command and
  the commands go on. After CTRL-C a command file goes on to its end (its configuration commands) without
  `fopen`, `startDAQ` nor `Pedestals` (it went on with them: empty runs, the DCC commands did not wait for
  their replies); CTRL-C interrupts a `sleep` in progress; during `addMetadata` it ends femclient. femclient
  exits with 1 when aborted (configuration, a command file stopped by a timeout, CTRL-C during
  `addMetadata`; it was 0). A failed request thread of ARC/FEMINOS ends the run (the other FEMs went on, or
  the program hung). The event builders do not pause while they build events (ARC/FEMINOS were limited to
  about 2 kHz, DCC to 500 Hz) and, at the end of the run, build all the complete events left (at most 500
  before). DCC event IDs are the 14-bit counter unwrapped (they repeated every 16384 events). Before a
  command to the TCM or the DCC the late datagrams of a previous one are discarded, and only those of its
  address are replies.
- restDAQ: the subruns of a run are numbered from 1 (as FEMDAQ; it was the `subRunNumber` of the
  configuration, 0 by default, which is now an error). `runNumber: incremental`: the largest run number of the
  files in the data directory + 1 (as FEMDAQ), besides `auto`. The DAQ viewer takes the lowest subrun of a run
  as its first one (it looked for `_000`, so it did not find the runs of FEMDAQ nor those of restDAQ now).
  Fixed: a restDAQ `outputFileName` given in the configuration was resolved once, when read (run number of
  that moment, subrun 0): every run and subrun had the same file name, each new file overwriting the previous
  one (only the default name, without `outputFileName`, was right).
- DAQ viewer: in the live mode it no longer stops following a run when it opens a new run or subrun before its
  tree is on disk (it waited for ever; only Reload Run, back to subrun 000, recovered it): the file is opened
  again every 5 s. restDAQ saves the trees as soon as each file is opened (before, at the first 1000 events
  or 60 s).
- Operation: a second Ctrl+C (or SIGTERM, SIGHUP, SIGQUIT) ends restManager at once when the clean stop
  hangs (it was ignored, only `kill -9` ended it); restG4 likewise (its Ctrl+C handler only sets a flag, read
  at the start of the next event: it wrote to the output and aborted the run inside the signal handler). A
  restManager pipeline that fails removes its output (partial trees without metadata, rejected later as a
  REST file). restG4 errors are exceptions caught in main (exit code 1 as before): the destructors run, the
  output is closed and the log flushed; `--update-gdml` returns normally.
- Checks before the event loop: TRestDetectorLightCollectionProcess (localCapture) checks at InitProcess that
  the capture probabilities of the channels around a position add up to 1 at most (sampled around the centre
  of the channels; it was only found at a hit, maybe after hours). TRestAnalysisPlot: a `mean/sigma/min/max`
  of an observable that is not a column or not a number is written `?` with a warning (the jitted filter
  failed at the event loop and aborted every plot); a label format that is not a single conversion of a
  number (`%d`, `%s`, undefined behaviour with a double) is replaced by the default with a warning.
- Configuration errors that were accepted silently now throw: common noise reduction blocks (mode other than
  0 or 1, centerWidth out of [0, 100], minSignalsRequired < 1, invalid baselineRange; a warning if no signal
  was corrected in a run), inverted channel ranges of TRestRawSignalChannelSelectionProcess (an inverted keep
  range kept every channel), TRestTrackLinearizationProcess maxNodes < 2 or maxIterations < 1, a captured
  group that is not a number or a physical ID given twice in TRestGDMLReadout, TRestMicromegasReadout without
  positive nChannels, pitch and thickness or with decoding IDs out of [0, 2 nChannels), a fibre family without
  fibres, a quenching `volume` matching no volume, physics list options restG4 does not read (and repeated
  lists or options, two electromagnetic lists), a `referenceSelection` other than "closest" without
  `referenceFileName`, a TRestDataSet with `inputFileName` and keys of the generation, a section not found in
  a YAML file (TRestMetadata(file, section)), restG4 `-t`, `-s`, `--runNumber` values that are not integers
  in range (std::terminate before) and restG4 with `nEvents` 0 and no other end (it simulated 2146483647
  events). The unused visualisation macros of restG4 (macros/mac) removed.
- Drift and avalanche values given in the configuration are used instead of those of the medium:
  `driftVelocity`, `longDiff`, `transDiff`, `attachment` of TRestDetectorHitsDriftProcess and `gain`, `theta`
  (both given: no gain table needed), `transparency`, `sharingSigma` of TRestDetectorAvalancheProcess; not
  given (-1), from the medium or the gain table as before; the values used are written. `channelResponses`
  of TRestDetectorLightCollectionProcess are registered (unknown keys rejected). The readout macros check the
  configuration. TRestDetectorSignalRecoveryProcess: `channelIds` renamed `deadChannels`, as in
  TRestDetectorHitsToSignalProcess; a dead channel not in the readout is an error.
- Data dropped with a counter or a warning: observables `NHitsOutside` of TRestDetectorHitsDriftProcess (hits
  out of the drift volume or of the grid of a drift response) and `NSignalsWithoutChannel` of
  TRestDetectorSignalToHitsProcess (written only when requested); TRestRawMultiFEMINOSToSignalProcess warns
  when a file ends inside an event; `${ENV:VAR}` with VAR undefined warns (still empty).
- The cuts behave the same in TRestDataSet, the dataset processes and TRestAnalysisPlot (run parameters,
  dates and units); a cut not defined is an error naming where it is used (`TRestCut::Find`,
  `TRestCut::JoinExpressions`). TRestDataSet reads only the input files with runs selected by
  `runConditions` (a left-out file with another analysis tree broke the generation).
- A configuration of the input file replaced by the manager (e.g. the `pipeline` of a chained processing) is
  kept in `RESTMetadataStore/history/<n>` (`TRestYAMLUtils::ReadMetadataHistory`; it was overwritten). With
  `nThreads` > 1 the stored pipeline has the values resolved by the processes (those of thread 0; it had the
  unresolved ones, e.g. `driftVelocity` 0 instead of that of the medium).
- Reproducible results: restGarfield gain tables, drift and amplification responses have a `seed` and give
  the same result whatever `--jobs`; the fields of the registry are kept in the same order on Linux and macOS
  (the stored YAML keys could differ); the shuffles of hits drawing from `gRandom` removed (unused);
  `REST_Geant4_ListIsotopes` sorts equal counts by name.
- File lists sorted by name (`TRestTools::GetFilesMatchingPattern`: `REST_MergeRuns` shifted the event IDs
  of merged simulations in directory order); a directory that cannot be read gives no files with a warning;
  `SearchFileInPath` (the GDML of restG4) returns the shallowest match, then the first by name.
- TRestDataSetGainMap: an empty spectrum gives NaN energies (not calibrated; it gave 0 keV).
  TRestDataSetChannelGain: the channels out of the readout no longer bias the balance between groups.
- TRestDataSetCombine: runs without number (simulations) are matched by their start and end times (they all
  paired with the first run -1); two runs matching the same run throw. `agetFit`: the fit window is built
  from the pulse (it depended on the time of the maximum and was empty for t <= 0, the hit lost); a failed
  fit gives the maximum point.
- GDML readouts (TRestGDMLReadout): the channel bounding box is computed from the navigator paths (it was
  NaN: gain maps of veto readouts threw); the visibility and colours of the volumes are set again.
- restG4 stores the Geant4 version as `11.3.2` (it was `4.11.3.2`). `TRestYAMLUtils::GetMetadataClass`
  returns an undefined section when the class is not found: the "section not found" checks of restG4,
  restG4Optics, restGarfield and restDAQ never fired.
- Same results on Linux and macOS: TRestDetectorPhotosensorProcess keeps the avalanches with equal times in
  insertion order; the spatial generator makes one random draw per statement (box and sphere volumes, sphere
  and wall surfaces draw other numbers).
- restG4 reproducible with threads: the primaries and CRY are seeded per event and the events written in
  event ID order, so the output is the same with any number of threads (the serial outputs change too); the
  Geant4 engine is MixMaxRng (RanecuEngine used only `seed % 215`: jobs i and i + 215 were identical).
- TRestRawMultiFEMINOSToSignalProcess: the Feminos timestamp tick is 10 ns (it used 20 ns: event times
  doubled; checked on an LSC run against the file times).
- TRestGeant4QuenchingProcess `lindhard`: the hits of each nucleus or proton track get the Lindhard factor of
  its initial kinetic energy and its own A and Z (it quenched the projectile and left the recoil tracks
  unquenched, a near no-op for neutrons); it throws with `storeTracks: false`. Neutron simulations change.
- restG4: the `maxStep` of an active volume applies to every charged particle (a G4StepLimiter for each, as
  G4StepLimiterPhysics). Before, only e-, e+, mu-, mu+ and the ions of `ionLimitStepList` were limited:
  alphas, protons and the other ions kept the Geant4 steps (mm in a gas), with the energy of a long step at
  one point. `ionLimitStepList` removed (an unknown key). Simulations with alphas or ions and `maxStep`
  (alpha tracks, radon chains) change: redo them.
- TRestRawSignalRecoverSaturationProcess rounds the amount added to each recovered bin to the nearest integer
  (it was truncated, up to 1 ADC low); `AddedIntegral` and `AddedAmplitude` are the amounts actually added.
- Simulated noise (TRestPulseShapeAnalysis white, sine and shaped noise, TRestRawSignalAddNoiseProcess)
  rounded to the nearest integer instead of truncated toward zero, which gave a smaller noise than configured
  (rms 1.64 for a sigma of 2). AddNoise adds its components as double and rounds the sum once (as an ADC).
  The noise amplitudes tuned to data give a larger simulated noise: retune them.

- restG4: at most 2146483647 events in a Geant4 run (`nEvents`, `-n`, the default with only `-e` or
  `--time`, the biasing stages), the limit of `int` less a margin. Geant4 11.0 (G4MTRunManager::SetUpNEvents)
  overflows in the last block of events of a run near the limit: a run with `-e` that did not reach its
  entries aborted at its end (G4Exception Run0115 in G4RNGHelper::GetSeed) and its output was lost.
- restG4 saves the output trees every 5 minutes (TTree::AutoSave): a job that dies keeps the events written
  up to the last save (the trees of the file recovered by ROOT, without the metadata, written at the end).
  Before, TRestRun disabled the automatic saves and nothing of the trees was left in the file.
- TRestDataSetGainMap rejects the segments with fewer entries than `minEntries` (0 by default, in the spectrum
  or in the fit window of a peak), a peak fitted at the edge of its window, no calibration line or a relative
  gain further from 1 than `maxGainDeviation` (0 by default, no limit): their events are calibrated with the
  whole readout (before, a failed segment gave NaN energies and a bad fit was used), results `rejected` and
  `rejectionReasons` (GetRejection), 0 in `relativeGain_<peak>`, their spectra drawn as "rejected" without
  fits; a refit giving a calibration line accepts the segment again.
- TRestDataSetGainMap: the relative gain of the segments for each peak (the position of the peak in each
  segment over the one of the whole readout, a bin per segment) stored in the output dataset as the TH2D
  `relativeGain_<peak>` (RESTDataSetStore/TRestDataSetGainMap/<name>), also by UpdateFile after a refit;
  `GetGainMap(peak)` returns it, DrawGainMap draws it. Before, the map was only drawn in restRoot.

## 3.2.0 (2026-12-11)

Simulated response of the Micromegas closer to the data (constant spreads of the drift, shaped noise, dead
channels and relative gains of the channels), time offsets of the acquisition chips, TRestDataSetTMVA and
TRestDataSetSignalSelection per fold (cross-training, the same efficiency in every fold), and the pulse fits
and the readout lookups in parallel in the threads of restManager. Not compatible with 3.1.0 in three
points: the ROOT component Minuit2 is required, `weights` of TRestDataSetTMVA is a list (process its
datasets again, and their selections), and the channels of the positions on the boundaries of the volumes
of a readout no longer depend on the order of the lookups. The pulse fits may differ in the last digits.

- TRestDetectorHitsDriftProcess `transSpread` and `longSpread` (mm, 0 by default): constant gaussian spreads
  of each diffused electron along the readout plane and along the drift (in its arrival time), added to the
  diffusion of the medium (sigma^2 = spread^2 + D^2 * distance). IAXO-D1: with the diffusion alone tuned to
  the mean widths of a 55Fe calibration, the simulated widths were spread too much (narrow events too
  narrow), and the log odds selected 75 % of the simulated 55Fe instead of 81 %.
- TRestDetectorReadout: the channels of positions (GetChannelFromPosition, GetPixelPosition) searched in
  the geometry without the lock of the geometries (LocateNode: the search of TGeoManager::FindNode reading
  only the geometry, the scratch of the voxel finders per thread, the assemblies entered by their nodes),
  in parallel in the threads of restManager; with the lock for the geometries with divisions, MANY nodes
  or other shapes (CanLocateUnlocked). TRestDetectorHitsToSignalProcess ran one thread at a time (IAXO-D1
  Geant4ToRaw: 14 ms per event with 16 threads, 96 ms with 64).
- TRestRawSignalTimeShiftProcess (raw): time offsets of the acquisition between blocks of channels (e.g.
  AGET chips sampling a clock cycle apart). It stores the time of each block in each event (`BlockTimes`,
  pulses found as in the zero suppression of TRestRawToDetectorSignalProcess); with `shiftsFile`, a
  calibration processed by it, it fits the offsets on the medians of the time differences of the pairs of
  blocks of different `group` (e.g. X and Y strips, the same charge at the same time) and delays the
  signals of each block of every event by the rounded offset, in whole samples (or a `shift` given).
  IAXO-D1: two of its four AGET chips one sample early in a calibration.
- TRestRawCommonNoiseReductionProcess: block key `signalRange` [first, second), the bins where the real
  signal of a channel is searched (the whole signal by default); the correction is applied to all the bins.
  IAXO-D1 LSC data: the first bin of the FEMDAQ files far from the baseline in every channel, so no chip was
  corrected.
- TRestDataSetSignalSelection `folds`, `foldColumn`: with the folds of the TRestDataSetTMVA of a score, a
  range per fold holding the quantiles of the reference entries of that fold (results `ranges`,
  `efficiencies`), each entry selected with the range of its fold: the same efficiency in every fold (the
  methods of the folds score on slightly different scales; IAXO-D1: 79.6 vs 80.2 % at the 55Fe peak with
  one range).
- TRestDataSetTMVA `folds` (cross-training): with N >= 2, a method per fold of an integer column
  (`foldColumn`, eventID by default) modulo N, trained with the entries of the other folds, scores the entries
  of its fold; with 2 folds, the method trained with the even events scores the odd ones and the other way
  round. `weights` is a list (a method per fold): process the datasets of TRestDataSetTMVA again. The ROC
  integral is computed from the scores of the test samples (TMVA::ROCCurve, the same as the factory).
- The fits of the pulses (`gaussFit`, `landauFit` and `agetFit` of TRestDetectorSignalToHitsProcess, the
  AGET fit of TRestRawSignalRecoverSaturationProcess) no longer serialize the threads of restManager: least
  squares with a Minuit2 minimizer per thread and the functions as C++ code, instead of a TF1 of a ROOT
  formula and TGraph::Fit per signal (parsing, global list of functions and minimizer from the plugin manager,
  all under the global lock of ROOT). Same fit settings as TGraph::Fit (Migrad, strategy 1, tolerance 0.01);
  the results may differ in the last digits. ROOT component Minuit2 required (on by default).
- TRestRawSignalAddNoiseProcess: noise method `shaped`, gaussian noise of rms `amplitude` filtered by a
  shaping response (`shapingType`, `shapingTime` in bins), correlated over the shaping time as the noise of
  the AGET/AFTER electronics (white noise is averaged out by the pulse fits; shaped noise shifts the times
  and amplitudes of the pulses). `TRestPulseShapeAnalysis::GetShapedNoise`.
- TRestDetectorHitsToSignalProcess: `deadChannels` (DAQ IDs) collect no charge, e.g. strips disconnected
  from the detector (floating); a fraction `deadChannelTransfer` of the charge of their hits is collected by
  the live channels around them, the rest is lost. Observable `NHitsDead`.
- TRestDataSetChannelGain (detector library), a dataset process: relative gain of each readout channel
  from the events of a peak, a least squares fit of the amplitudes of the signals (SignalsID,
  SignalsMaxAmplitude of TRestRawToDetectorSignalProcess) with the groups of channels (X and Y strips)
  balanced. TRestDetectorHitsToSignalProcess `channelGains` gives them to the simulation (the charge of
  each channel multiplied by its gain); the data are not corrected for them (the energy is corrected by
  position with TRestDataSetGainMap). Replaces the legacy TRestDetectorSingleChannelAnalysisProcess.

## 3.1.0 (2026-12-09)

New haloscope library (RADES), restG4Optics (optical response tables with Geant4) and the Python module
`REST`, with fixes. Not compatible with 3.0.1 in two points: `collectionEfficiency` of
`TRestDetectorLightCollectionProcess` (model `attenuation`) is replaced by `collectionProbability`, and the
values of `TRestDataSetLogOdds` change (process its datasets again, and their selections). The model
`localCapture` draws other random numbers (same distribution).

- Readouts of the examples and tests from rest-common-data v1.3 (`readouts/`), instead of
  rest-common-readouts, archived; the readouts of the projects are in their repositories.
- Haloscope library `libraries/halo` (`RestHalo`, migration of the legacy halolib of RADES):
  `TRestHaloEvent` (spectrum in uniform frequency bins, W or V_RMS, optional uncertainties),
  `TRestHaloMetadata` (acquisition settings of the run), `TRestHaloGraphToEventProcess` (spectra stored as
  TGraph, the legacy processor.py), `TRestHaloTrimProcess`, `TRestHaloAnalysisProcess` (observables of each
  spectrum), `TRestHaloCombine` and the macro `REST_Halo_CombineSpectra` (weighted average of the spectra);
  example `GraphToHalo.yaml`. The conversion to power is V_RMS^2 / R (the legacy 8 V_RMS^2 with
  `impedance: 0.125`).
- restG4Optics (packages/restG4): optical response tables with the optical physics of Geant4, configured by a
  `TRestGeant4OpticsManager` (geant4 library): `fibre`, the probability that a photon at a distance from a
  fibre is captured and guided to its ends (`captureProbability` of TRestDetectorLightCollectionProcess), or
  `scintillator`, the probability that a photon reaches the readout volume versus the distance to it
  (`collectionProbability`), for any shape. The same result with any number of threads.
  Example 15.OpticalResponse (a WLS fibre in an opaque scintillator, a NaI crystal with its PMT), tested.
  `responseName`: the name of the response in the file (default: the last level of the volume), e.g. one
  per length of the vetoes in the same file.
- restG4 CMakeLists: comments in English.
- TRestDetectorLightCollectionProcess, model `attenuation`: `collectionProbability`, the probability that a
  photon reaches the readout versus its distance to it (a formula or `"file.root:name"`, e.g. a graph of an
  optical simulation), instead of `collectionEfficiency` and the attenuation of the medium: scintillators
  of any shape, such as a NaI crystal read by a PMT. `channelResponses`: another collection probability
  for the channels of some volumes (regular expressions of their paths, e.g. the vetoes of each length).
  The curves read from files are written to the metadata of the process (`responses`: points and the
  generator of the file), so a processed run keeps the curves it used.
- TRestDetectorLightCollectionProcess, model `localCapture`: capture, transport along the fibre and quantum
  efficiency drawn together, one binomial per hit and a draw per photoelectron instead of several draws per
  channel in range (same distribution, other random numbers): faster with a large `maxDistance`.
- restG4 example 13.IAXO: optical properties of BC408 and of the light guides and the surface of the
  wrapping in its geometry, `VetoOptics.yaml` (restG4Optics, responses veto1500mm and veto800mm, tested);
  connectors example Geant4ToRawVeto.yaml: parameter `light` (`medium`, default, or `optics`, those
  responses with `channelResponses` for the 800 mm vetoes).
- rest-common-materials v1.1: optical properties of the scintillators, light guides, fibres
  and windows (BC408, PMMA, NaI, glass, Y11, the LiquidO scintillators) for restG4Optics; restG4Optics reads
  the emission spectrum `SCINTILLATIONCOMPONENT1` from Geant4 10.7.
- Python module `REST` (source/python, installed in `$REST_PATH/python`, in `PYTHONPATH` with
  thisREST.sh): `import REST` loads in PyROOT the REST libraries, headers and compiled macros, as restRoot;
  `REST.TRestRun` is `ROOT.TRestRun`. The CI imports it after the installation.
- restRoot (and the Python module): the functions of the namespaces (`TRestTools`, `TRestConstants`,
  `REST_Units`, `REST_Particles`, `TRestPeakFit`, `TRestHitsUtils`...) can be called. Before, "'TRestTools'
  is not a class, namespace, or enumeration": the dictionaries autoload classes only; `REST_Macros.h` now
  includes the headers of those namespaces.
- thisREST.sh/csh: `ROOT_INCLUDE_PATH` has the headers of yaml-cpp if they are not in a system directory
  (e.g. the yaml-cpp built by scripts/install.sh): the REST headers include them, and restRoot and PyROOT
  parse them.
- thisREST.sh removes the paths of a REST loaded before as literal text (with `sed` a `.` of the path matched
  any character, and an entry repeated next to itself was left).
- TRestRun `inputFormat`: a name that does not match can have `_` in one text tag (not the run numbers),
  taken if only one tag gives a match (e.g. a run type `241Am_Calibration`). Before, the parameters of such
  a name were not read (run -1, output names repeated for every run).
- Viewers: the drawing is tested in batch mode (no display), the DrawEvent of the raw, detector signal,
  hits, Geant4 and track events, TRestHits::DrawGraphs/DrawHistograms and TRestEventViewer. The logic of the
  windows is taken out of them to be tested: TRestRawPulsesViewer::DrawASICs (the signals by ASIC in any
  pad), TRestGeant4EventViewer::GetScene (the tracks and hits drawn, without TEve) and the new class
  TRestDAQMonitor (connectors), the histograms of TRestDAQViewer without GUI.
- TRestDAQViewer: a configuration that is not valid keeps the previous one. Before, an error in the
  spectrum binning of a readout (`spectrumMax_<readout>` <= `spectrumMin_<readout>`) came after the readouts
  were replaced, and the views kept pointing to the deleted ones.

- TRestDataSetLogOdds: each term is −log(p / w), minus the logarithm of the probability density (w the bin
  width), instead of log(1 − p) − log(p): the values do not depend on the bin width (p = 1, a single bin,
  gave −1000). `nBins` is optional: without it the bins are computed from the reference entries in the
  range by the Freedman–Diaconis rule (width 2 IQR / n^(1/3); Scott, 3.49 sigma / n^(1/3), if the IQR is 0),
  the result `binWidth` stored with the PDF. Before, 100 bins by default: in IAXO-D1 the background kept
  changed by ~10 % with the bins of SigmaZ. Datasets processed by an earlier TRestDataSetLogOdds have the
  old values in their columns: process them again, and their selections (TRestDataSetSignalSelection with
  such a dataset as reference would compute its range on the old values).
- TRestDataSetSignalSelection `selectionCuts`: cuts of the selection itself (e.g. a hard cut on the energy
  ratio, ~97 % of the X-rays at exactly 0, instead of a term of the log odds), applied to the dataset
  processed; the reference entries failing them count as rejected (as the NaN ones), so the quantiles, and
  the efficiency, include the cut.

- restRoot: a long argument (over 255 characters, e.g. a command of `-e`) stopped it with a filesystem error
  (`File name too long`) when it was checked as a REST file: TRestTools::fileExists no longer throws.
- TRestDataSetCalibration and TRestDataSetGainMap: `window` of each peak, its own fit window relative to
  its estimated position, asymmetric (`[below, above]`, e.g. `[0.2, 0.05]` fits the 55Fe peak on its low
  energy side, without the K-beta line); without it, the `window` of the process on both sides as before.
- TRestDataSetTMVA: the entries with an observable that is not finite (NaN or inf, e.g. the first entry of
  TRestDataSetTardis, or a combined column without match) are left out of the training (with a warning)
  and get a NaN score, never selected; before, they went to TMVA as they were.
- TRestDataSetTMVA `ranges`: the range [min, max) of some observables, sanity cuts as the ranges of the
  PDFs of TRestDataSetLogOdds; the entries out of them are left out of the training and get a NaN score.
  An observable with a long tail (IAXO-D1 SigmaZ2: the bulk below 1 mm2, a few entries up to 2e4) left the
  cuts tried by the BDT in the tail and the observable unused.
- TRestDataSetSignalSelection: the NaN values of the reference (e.g. the scores above) were sorted with the
  others (undefined order: a wrong range); now they are never selected and count in the efficiency as
  entries out of the range.
- TRestRawFemDAQToSignalProcess `fixEventIDs` (true by default): when the event counter of the DAQ
  restarts in a file (IAXO-D1 run 334: the IDs 0 to 4, then 1, 2, 3...), the entries before the last
  restart are discarded; an entry with the ID of the previous one (run 336: the FEM of the vetoes restarted
  its counter) is kept with the subevent ID 1. With warnings; the repeated IDs stopped the combination of
  the Micromegas and the vetoes (TRestDataSetCombine).
- TRestTrackLineAnalysisProcess: a coordinate several projections define (Z of XZ and YZ) is the mean
  weighted by the extent of each track in its own coordinates (X of XZ, Y of YZ), in "default" and "3D".
  Before, the plain mean: a track parallel to the strips is short in one projection, with a Z extent from
  the length of the signals, and its polar angle was pushed away from 90 deg (AlphaCAMM data).
- TRestTrackLineAnalysisProcess: with several projections each track keeps the direction of its own Bragg
  peak, as legacy; only a track without a preferred direction (asymmetry 0) is aligned with the clearest
  one along their shared coordinates. Before, every track was aligned along Z with it: the Z extents of XZ
  and YZ always had the same sign, noise for horizontal tracks, which left a hole at 90 deg in the polar
  angle and swapped X (Y) of the origin and end of the reversed projection (AlphaCAMM data). In "3D",
  projections going opposite ways along the common coordinate (or with no combined extent along it) are
  combined as in "default": the pairing gave the same origin and end (length 0, angle NaN). The other
  shared coordinates interpolated in "3D" are weighted as the common one (they were a plain mean).

## 3.0.1 (2026-11-30)

Fixes and additions since 3.0.0. Not compatible with 3.0.0 in two points:
`TRestDetectorHitsDriftResponseProcess` is removed (the drift response is the `responseFile` of
`TRestDetectorHitsDriftProcess`) and the drift response files of restGarfield must be computed again.

- restG4: with many threads and a high rate of stored events the run did not stop at the requested
  entries (`-e`) and kept the events in memory: the thread writing them only counted them, and checked the
  requested entries, when the queue was empty, and the other threads kept filling it. Now the queue is
  written in batches, counted after each one.
- TRestDAQViewer: the pulse parameters of the configuration were not used when a section with another
  class came before them (e.g. the readouts): the search of the sections took an empty YAML node as found,
  and the defaults of TRestRawSignalAnalysisProcess were used.
- restG4: `-n`/`-e` in scientific notation with a lower case `e` (e.g. `-n 5e7`) were read as the digits
  before the `e` (5); now `e` or `E`, and anything else than a whole positive integer is rejected.
- TRestDAQViewer: parameter `drawAllPulses` (true by default), false to draw only the signals over
  threshold; with data without zero suppression all the pulses are hundreds of lines per event (e.g. 324 in
  IAXO-D1 with the vetoes) and the display is slow.
- TRestDataSetTMVA: `variableImportance` of a BDT was NaN (the factory of TMVA reads the trained method
  again from its weight file before the test, and the trees read have no importance): trained without model
  persistence, the weight file written from the trained method.
- TRestDetectorLightCollectionProcess, model `attenuation`: `collectionEfficiency` (1 by default), the
  fraction of the photons reaching the photosensor apart from the attenuation (losses at the walls of the
  scintillator and in the light guide); without it all the light of a veto reached its PMT.
- `examples/DataSetLogOdds.yaml`: ranges of `MaxTrackSigmaZ2` ([0, 0.3] mm2, 60 bins) and
  `trackAnalysis_MaxTrackEnergyRatio` ([0, 1], 20 bins); with the legacy ranges ([0, 20] and [0, 0.1])
  their probability densities did not discriminate (all in the first bin, or out of range). References of
  the IAXO dataset chain test regenerated.
- restG4: the units of the content of the histograms of the sources from the title of its axis (z of a
  TH2, y of a TH1): counts / s / cm2 per bin or per eV, keV, MeV or GeV (each bin weighted by its width, also
  to sample it); the flux and the exposure of the `cosmic` generator are not computed without them.
  `activity` of the generator (e.g. `10 mBq`, units `uBq` to `MBq`): the exposure of the other generators
  (events / activity, e.g. a contamination). `flux` of the `surface` generator with a shape (counts / s /
  cm2; for a sphere the omnidirectional flux, times its cross section): the exposure of e.g. the
  environmental gammas from a sphere, also with volume biasing.
- `exposureTime` of the runs (`TRestRunInfo`): the real time a simulation represents (not its computing
  time), written by restG4 (cosmic and cry generators), kept by the runs processed from it and summed by
  `REST_MergeRuns`; datasets (`GetTotalExposureTime`) and `TRestAnalysisPlot` (`exposureTime`, hours, as
  `runLength`) to give the rates of the simulations. The computing time of restG4 is stored as
  `computingTime` of the `TRestGeant4Metadata` (`GetComputingTime`; it was not stored).
- restG4, formula `CosmicMuons` (Guan): the azimuth factor 2 pi was counted twice (as legacy before
  geant4lib#151): its flux is 6.28 times lower (0.0172 counts / s / cm2); the sampled distribution is the
  same.
- restG4, `cosmic` generator: the flux of its source (the integral of its distribution of energy and angle
  in `range`) is stored (`flux`), and `TRestGeant4Metadata::GetEquivalentExposureTime` gives the time a
  simulation represents (events / (flux * surface); the exposure of CRY for the `cry` generator).
- restG4, `cry` generator: as the `cosmic` one, only the particles crossing the world are simulated, from
  where they enter it (their time delayed by the flight); the showers without any are skipped (they count in
  the exposure of CRY, not in the events). The CRY square (`subBoxLength`) can be larger than the world.
  Each thread has its own CRY (seed of the simulation plus the thread index), not one shared under a lock:
  the simulation scales with the threads; the exposure is the sum of all.
- TRestAnalysisPlot: `allEntries` in the labels of the panels (the entries with the global cuts only),
  e.g. `{entries/allEntries}` for the fraction of the events that pass the cuts of the panel.
- TRestAnalysisPlot: the integer values of the labels (e.g. entries) are divided as real numbers
  (`{entries/allEntries}` was an integer division).
- Continuous integration on the environment pinned by each commit: `.github/rest-env` holds the tag of the
  `rest-docker` repository (image `rest-env` and `rest/Dockerfile`), so a release is validated again with
  its own environment.
- restGarfield builds with the Garfield++ versions after 4.0 (e.g. that of the LCG views).
- `scripts/install.sh`: Garfield++ 4.0 builds on the LCG views (C++20) and is the one used even when the
  view has another (`--lcg-garfield` to use that of the view); the packages of the system checked by the
  version available to install (Debian 13); the script is read whole before running. Source mode checked on
  Ubuntu 24.04, Debian 13, AlmaLinux 9 and macOS 15: ROOT 6.36 with the recent CMake versions and without
  Davix, Geant4 11.0 with Xcode 16 (zlib of the system, g4tools typo patched), packages of dnf by what
  they provide, bash 3.2 of macOS.
- restG4 example test of the full chain decay: the ground state of Pa234 is a rare branch.
- restG4: the histogram files of the generator (TH1D, TH2D and cosmic distributions) are found when restG4 is
  launched from another directory than its configuration (the generator of each thread read them again
  relative to the launch directory), and reading them no longer leaves the output file without the geometry
  (the current ROOT directory is kept). The tracks kept of each event (removeUnwantedTracks) are printed only
  with verbose debug.
- restGarfield drift responses in CST field maps: the nodes with the field 0 (out of the solved volume, in
  the conductors) are out of the gas; the grid of start points by its spacing (`gridStep`, instead of
  `gridNodes`) and, by default, over the readout channels plus `margin`; `--jobs` splits the start points;
  the time per electron printed. The response file has a summary per start point (survival, mean
  displacement, drift time, spread) and the macro `REST_Garfield_DrawDriftResponse` draws it; counts stored
  as 16-bit integers with LZMA compression (`electrons` at most 65535). Response files computed before must
  be computed again.
- Gaussian sigma of tracks and hits (`gaussFit`): the drift coordinate is fitted as continuous, with a
  resolution per hit (`gaussResolution`, default [0, 0, 0.1 mm]: the strips along X and Y), instead of
  strips as wide as the smallest distance between hits (slow on long tracks); three positions with more
  than 1% of the energy of the largest one (not of the total: long tracks fit); the strip fit evaluates
  only the strips near the centre (faster, same results).
- TRestDataSetSignalSelection: `applyCuts` (false by default): the cuts select the events of the reference
  only, unless `applyCuts` is true or the reference is the processed dataset itself (e.g. a fiducial cut
  of the calibration does not restrict the background).
- TRestRawToDetectorSignalProcess: `keepEmptyEvents` keeps the events without signals (e.g. vetoes without
  any pulse), so the output has an entry per input event.
- restGarfield: amplification responses in the CST field maps of a unit cell of the amplification
  structure (`amplification` section, `TRestDetectorAmplificationResponse`): microscopic avalanches from the
  plane where the drift response ends; transparency, avalanche size and time histograms, and where the lost
  electrons end (conductor, dielectric, out of the cell). Several field maps combined (a fine map of the
  mesh and a coarse one above it), dielectrics from an export of the displacement field D, periodic cells.
- `TRestDetectorHitsDriftResponseProcess` removed: the drift response is the `responseFile` of
  `TRestDetectorHitsDriftProcess` (instead of the drift field of the medium); the amplification response the
  `responseFile` of `TRestDetectorAvalancheProcess` (instead of `amplificationVoltage` and `gap`).
- Amplification response depending on the position in the cell: restGarfield maps the transparency and the
  mean avalanche size by the start point (`cellBins`, TH2D maps in the response file) and counts the
  electrons at the anode on the pad of another cell; `TRestDetectorAvalancheProcess` applies the bin of each
  hit in its pixel of the readout (`readout`; `TRestDetectorReadout::GetPixelPosition`: the position in the
  frame of the volume containing it, whatever the rotations). Responses computed before have no map (the
  cell average). restGarfield prints the rms of the gain factors of the bins and its statistical value
  (~500 primaries per bin for ~3 %).
- Charge sharing between pads: `TRestDetectorAmplificationResponse::GetSharingSigma`, the sigma of a Gaussian
  displacement giving the fraction of the electrons at the anode out of the cell of their primary (the
  diffusion across the cell edge below the start plane); `TRestDetectorAvalancheProcess` moves each amplified
  hit by it in the readout plane (`sharingSigma` in its metadata; needs the readout).

## 3.0.0 (2026-11-24)

First release of rest-for-physics-toolkit, the new version of REST-for-Physics (whose last release is
2.4.3). It does not read the files of REST-for-Physics; MIGRATION_GUIDE.md describes the move.

- YAML configurations with registered fields (unknown keys are errors), `parameters` and `--set`,
  `include`; event classes with flat branches and a format version per class; metadata stored as YAML.
- Libraries: tools and core (runs, processes, pipelines of restManager, analysis tree read with
  RDataFrame, cuts and plots), analysis, raw, detector (readouts, media and their charge, light and
  wavelength shifter responses, drift, photosensors), track, geant4, connectors.
- Datasets (`TRestDataSet`) and dataset processes: calibration, gain map, log odds, TMVA, signal
  selection, combine, Tardis.
- Executables: restManager, restRoot, restG4 (with CRY), restGarfield (transport and gain tables, CST
  field maps, drift responses), restDAQ (FEMDAQ).
- Version of the code (commit and clean tree) stored in the output files and given by `--version`.
- Tests: unit tests per component, restG4 examples and pipelines on data and simulations of
  rest-common-data, with results independent of the platform (Linux and macOS).
- Scripts: `scripts/install.sh` (dependencies of the system, an LCG view or built from sources) and
  `restSubmit` (restG4 and restManager jobs on HTCondor or Slurm).
- Docker image `ghcr.io/rest-for-physics-toolkit/rest:v3.0.0` and documentation of each version in
  GitHub Pages.
