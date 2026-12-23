# REST analysis (source/analysis)

`libRestAnalysis` holds the generic analysis algorithms of REST, written as free functions on standard
containers (`std::vector`, `ROOT::Math::XYZVector`, `TGraph`, `TH1`) so that any event type or library can
use them, and the dataset processes built on them. It depends on `RestCore` and `RestTools`.

## Contents

### Algorithms (namespaces)

- `TRestPulseShapeAnalysis` (TRestPulseShapeAnalysis.h): signal parameters of pulses: baseline and its
  sigma (mean/SD, median/IQR or without outliers), maxima (point, triple max, gaussian, Landau or AGET fits),
  integrals, points over threshold, rise time and slope, smoothing, peak finding (GetPeaks), shaping
  responses and convolution, and generated noise. `PulseParameters`: the pulse detection keys of the signal
  processes (`baselineRange`, `baselineOption`, `integralRange`, `pointsThreshold`, `signalThreshold`,
  `pointsOverThreshold`, `nPointsFlat`), registered by each process in its section with its own defaults.
- `TRestHitsAnalysis` (TRestHitsAnalysis.h): sets of hits or track nodes: clustering (FindClusters), shortest
  path through the points (GetShortestPath), reduction to nodes (KMeansClustering, MergePoints), line fit and
  residual (GetLine, GetLineNodes, GetLineResidual), track ends (GetTrackEnds), gaussian sigma and twist.
- `TRestPeakFit` (TRestPeakFit.h): RooFit fits of the peaks of a spectrum (gaussian or Crystal Ball, with an
  optional constant or linear background), peak search and fit windows, and the linear calibration fit.
- `TRestFFTAnalysis` (TRestFFTAnalysis.h): FFT helpers on `std::vector` (forward/backward transforms through
  ROOT/FFTW), a delta spectrum, low-pass filters and deconvolution by a spectrum (e.g. a measured response). The in-place filters keep the
  Hermitian symmetry of the spectrum (`ApplyLowPassFilter` and `KillFrequencies` zero the same bins and
  their mirrors), `RemoveBaseline` sets the DC bin to 0, `RenormalizeNode` multiplies a bin by the factor
  and `ButterWorthFilter` throws `std::invalid_argument` for a cutOff of 0.

### Dataset processes (TRestDataSetProcess, run by TRestDataSetProcessManager)

- `TRestDataSetCalibration`: energy calibration of a dataset: fits the peaks of known energy of an observable
  in a reference dataset and adds the column `<name>_<calibratedObservable>` (linear in the observable).
  Its peaks are `TRestDataSetCalibrationPeak`, each fitted in a window relative to its estimated position
  (`window` of the calibration on both sides, or its own asymmetric `window: [below, above]`, e.g. the
  low energy side of the 55Fe peak) or in a fixed `range`.
- `TRestDataSetLogOdds`: builds the PDF of observables in a reference dataset and adds their log odds
  `<name>_<observable>` = −log(p / w), minus the logarithm of the probability density (p of the bin, w its
  width; 1000 out of the range or in an empty bin), and their sum `<name>_total`. Its observables are
  `TRestDataSetLogOddsObservable`: `range` and `nBins`; without `nBins` the bins are computed from the
  reference (Freedman–Diaconis, 2 IQR / n^(1/3); Scott if the IQR is 0), for continuous observables (a
  discrete one, e.g. a number of hits, with `nBins` of the spacing of its values).
- `TRestDataSetTMVA`: trains a classifier of ROOT TMVA (a BDT by default) with the reference as signal and a
  background dataset, and adds its score `<name>_score`; the trained weights, the ROC integral, the
  separations and the overtraining tests are its results, the ROC curve and the score distributions its
  objects, drawn by `DrawResults` (macro `REST_ViewTMVA` of restRoot). `ranges` limits observables (sanity
  cuts): the entries out of them, or not finite, are left out of the training and get a NaN score.
  `folds: 2` (cross-training on eventID): the method trained with the even events scores the odd ones and
  the other way round, so no entry of the samples is scored by a method that saw it.
- `TRestDataSetSignalSelection`: keeps the entries with an observable (e.g. `logOdds_total`, `bdt_score`)
  in the range holding a quantile interval of the reference (`quantiles`, e.g. [0, 0.8] or [0.2, 1]):
  fixes a signal efficiency on a calibration and applies it to a background (filter); its `cuts` (e.g.
  energy window and fiducial region) select the reference, and the dataset processed too with
  `applyCuts: true` or when it is the reference itself (by default a background is selected in the whole
  readout and at any energy). `selectionCuts` are cuts of the selection itself (e.g. a hard cut on an
  observable instead of a term of the log odds): applied to the dataset processed, and the reference
  entries failing them count as rejected, so the efficiency includes them. With the `folds` of the
  `TRestDataSetTMVA` of a score (`folds`, `foldColumn`), a range per fold (results `ranges`,
  `efficiencies`): each entry is selected with the range of its fold, the same efficiency in every fold
  (the methods of the folds may score on slightly different scales).
- `TRestDataSetCombine`: adds the columns of another dataset of the same events (`combineFileName`, e.g.
  the vetoes analysed apart, to the dataset of the Micromegas), matched by run, eventID and subEventID (the
  runs without number, as simulations, by their start and end times, those of the restG4 file); the
  entries without match are kept with default values and `<name>_matched` 0 (`keepUnmatched`, true by
  default) or filtered out.
- `TRestDataSetTimeCorrection`: corrects the drift in time of an observable (e.g. the gain along a run):
  the entries of a line in the reference (its `cuts`, the observable in `range`) ordered by `timeObservable`
  and split in blocks of `entriesPerBlock` entries, the position of the line in each block (a gaussian fit,
  or the median with `peakEstimator: median` or when the fit fails; in the whole range, or with `fitWindow`
  in a window following the line, ± fitWindow sigmas around the median of the block and then the position
  found; a block without a valid position interpolated in time between its valid neighbours), and each
  event of the dataset scaled to the scale of the first block with the position at its time, that of its
  block or, with `interpolation: linear`, interpolated between the mean times of the blocks:
  `<name>_<correctedObservable>` and `<name>_Factor`.

All are configured in YAML with their registered fields (see the class documentation) and store their
results (fit parameters, PDFs) in their configuration, so a dataset processed with them can be used as the
reference of later runs.

## Use in the framework

- `TRestPulseShapeAnalysis`: the raw and detector signal processes and events (`libraries/raw`,
  `libraries/detector`), e.g. TRestRawSignalAnalysisProcess, TRestRawSignalShapingProcess,
  TRestRawBaseLineCorrectionProcess, TRestDetectorSignalToHitsProcess.
- `TRestHitsAnalysis`: the hits and track processes (`libraries/detector`, `libraries/track`), e.g.
  TRestDetectorHitsAnalysisProcess, TRestTrackReductionProcess, TRestTrackLineAnalysisProcess.
- `TRestPeakFit`: TRestDataSetCalibration, TRestDataSetTimeCorrection and TRestDataSetGainMap
  (`libraries/detector`).
- `TRestFFTAnalysis`: available for signal processing; not used by the processes yet.

## Examples

- `libraries/detector/examples/DataSetCalibration.yaml`: calibration of datasets with TRestDataSetCalibration.
- `examples/DataSetLogOdds.yaml`: log odds of calibrated datasets with TRestDataSetLogOdds.
- `examples/DataSetTMVA.yaml`: BDT of calibrated datasets with TRestDataSetTMVA.
- `examples/DataSetSignalSelection.yaml`: selection of the entries with the BDT score of the 80% of the
  calibration with TRestDataSetSignalSelection; `examples/DataSetLogOddsSelection.yaml`, with the log odds.
- `examples/DataSetTardis.yaml`: time since the previous event with TRestDataSetTardis (libraries/detector).
- `examples/DataSetTimeCorrection.yaml`: the drift in time of the 55Fe line of a calibrated dataset corrected
  with TRestDataSetTimeCorrection.

### Processes in the examples

The example configurations using each process of this component (paths from the repository root;
"commented": an optional process of the example, to be uncommented):

| Process | Examples |
| --- | --- |
| `TRestDataSetCalibration` | `libraries/detector/examples/DataSetCalibration.yaml` |
| `TRestDataSetCombine` | `examples/DataSetCombine.yaml` |
| `TRestDataSetLogOdds` | `examples/DataSetLogOdds.yaml` |
| `TRestDataSetSignalSelection` | `examples/DataSetLogOddsSelection.yaml`, `examples/DataSetSignalSelection.yaml` |
| `TRestDataSetTMVA` | `examples/DataSetTMVA.yaml` |
| `TRestDataSetTimeCorrection` | `examples/DataSetTimeCorrection.yaml` |
