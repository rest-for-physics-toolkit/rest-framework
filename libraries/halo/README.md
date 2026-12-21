# The haloscope library

This library holds the data of a haloscope (a resonant cavity in a magnetic field searching for axion dark
matter, e.g. RADES): power spectra of the signal of the cavity, the settings of their acquisition, and the
first steps of their analysis in rest-for-physics-toolkit (reading, trimming to the region of interest,
observables of each spectrum and the combination of spectra). The search for an axion signal in the spectra
is done outside REST.

The haloscope library (`RestHalo`, CMake option of the same name) is the migration of the legacy halolib
(https://github.com/rest-for-physics/halolib): the spectra are events of a run processed by restManager
instead of objects written by a Python script.

## Event and metadata

| Class | Description |
| --- | --- |
| `TRestHaloEvent` | One spectrum: values (power in W or amplitude in V_RMS) in uniform frequency bins (start and step, MHz), optional uncertainties; conversion between V_RMS and W with the impedance (P = V_RMS^2 / R), value at a frequency, cropping, drawing. |
| `TRestHaloMetadata` | Settings of the acquisition of the run (integration time per spectrum, frames per spectrum, resolution bandwidth, reference power, preamplifier, center frequency, attenuation, calibration file, Savitzky-Golay parameters), stored in the output file. |

The run itself (number, tag, experiment, description, start and end time) is the `TRestRun`.

## Processes

| Class | Description |
| --- | --- |
| `TRestHaloGraphToEventProcess` | Reads the spectra stored as `TGraph` (or `TGraphErrors`) in a ROOT file, in the order of the number in their names, and converts their units; the time of each spectrum from the run start and the integration time; uncertainties from the error bars or the standard deviation of each spectrum (the whole spectrum: after a trim, that of `TRestHaloTrimProcess`). |
| `TRestHaloTrimProcess` | Removes `trimBins` bins at each end of the spectra and, optionally, the bins out of `frequencyRange`; `uncertainties: stdDev` sets the uncertainties to the standard deviation of the bins kept (the weights of the combination, without the edges of the band). |
| `TRestHaloAnalysisProcess` | Observables of each spectrum (bins, frequencies, mean, standard deviation, minimum, maximum and its frequency, largest excess in standard deviations, sum, mean uncertainty), optionally in a frequency range. |

The configuration keys, the observables and a YAML example of each process are given in its class
documentation.

## Combination of spectra

`TRestHaloCombine` combines spectra bin by bin with the weighted average that minimizes the chi2 (each bin
weighted with the inverse of its squared uncertainty). The spectra must have uncertainties, the same unit and
step and bins on the same grid; they can cover different frequencies (the result covers all of them). The
spectra are accumulated as they are added, so all the spectra of a run can be combined.

## Macros

| Macro | Description |
| --- | --- |
| `REST_Halo_CombineSpectra(filePattern, outputFile, graphName = "CombinedSpectrum")` | Combines all the spectra of the files of a pattern with `TRestHaloCombine` and writes the result as a `TGraphErrors` (frequency in MHz), which `TRestHaloGraphToEventProcess` can read again. |

```
restRoot
[0] REST_Halo_CombineSpectra("HaloSpectra.root", "Combined.root")
```

## Examples

The examples are in `examples/`; the paths are relative to the repository root.

| File | Description |
| --- | --- |
| `GraphToHalo.yaml` | Spectra stored as `TGraph` (V_RMS) to `TRestHaloEvent` in W, trimmed, with their observables and plots of the stability of the data taking. |

```
restManager --c libraries/halo/examples/GraphToHalo.yaml --i 20241115-161219_12kA_Datataking_0.root --set output=Halo.root --set startTime=1731683539
```

### Processes in the examples

The example configurations using each process of this component (paths from the repository root):

| Process | Examples |
| --- | --- |
| `TRestHaloAnalysisProcess` | `libraries/halo/examples/GraphToHalo.yaml` |
| `TRestHaloGraphToEventProcess` | `libraries/halo/examples/GraphToHalo.yaml` |
| `TRestHaloTrimProcess` | `libraries/halo/examples/GraphToHalo.yaml` |

## Legacy halolib

| Legacy | rest-for-physics-toolkit |
| --- | --- |
| `TRestHaloEvent` with the frequency of each bin and a `TRestHaloMetadata` copied in each event | `TRestHaloEvent` with the start frequency and the step (MHz); the settings in one `TRestHaloMetadata` of the run |
| `TRestHaloMetadata` `ExperimentName`, `RunNumber`, `Notes`, `StartTime` | `TRestRun` `experimentName`, `runNumber`, `runDescription`, `startTime` |
| `TRestHaloMetadata` `NumSpectra`, `NumFreqPoints`, `StdDev`, `ValueUnit`, `UncertaintiesProvided` | Entries of the run, observables `NBins` and `StdDev` of `TRestHaloAnalysisProcess`, `TRestHaloEvent::GetUnit` and `HasUncertainties` |
| `TRestHaloMetadata` `LastCal`, `SGParams` | `calibrationFile`, `savitzkyGolay` |
| `VoltsToWatts(v)` = 8 v^2 (the peak-to-peak voltage squared, not a power) | `VoltsToWatts(v, impedance)` = v^2 / R; `impedance: 0.125` gives the legacy values |
| `TRestHaloTrimProcess` (trim and conversion to W) | `TRestHaloTrimProcess` (trim, also by frequency); the conversion in `TRestHaloGraphToEventProcess` |
| `processor.py` (TGraph to events) | `TRestHaloGraphToEventProcess` in a restManager pipeline (`GraphToHalo.yaml`) |
| `TRestHaloCombine` (two by two, pointers to the events) | `TRestHaloCombine` (accumulated, same average), macro `REST_Halo_CombineSpectra` |
| `GetValueAtFrequency` (the bin at or after the frequency) | The nearest bin, NaN out of the spectrum |
