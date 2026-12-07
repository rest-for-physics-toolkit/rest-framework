# Python module (source/python)

`REST` is the Python interface of rest-for-physics-toolkit, through PyROOT: `import REST` loads into ROOT
what `restRoot` loads, so the REST classes and the `REST_*` macros are used from Python as in a macro.

- Installed in `$REST_PATH/python/REST`; `thisREST.sh` and `thisREST.csh` add `$REST_PATH/python` to
  `PYTHONPATH` (`thisREST.sh` also removes the `python` and legacy `python-bindings` folders of a REST
  loaded before, as it does with its other paths).
- It loads every `$REST_PATH/lib/libRest*.so` (`.dylib` on macOS, except libRestG4), adds
  `$REST_PATH/include` to the include paths, loads the compiled macros (`$REST_PATH/macros/lib*_C.so`) and
  their declarations (`REST_Macros.h`), and sets the geometry units of REST, as `restRoot`.
- The installation loaded is that of the module (`REST.REST_PATH`), or `$REST_PATH` if the module is not
  installed.
- The names the module does not define are those of ROOT: `REST.TRestRun` is `ROOT.TRestRun`.
- It needs ROOT built with Python (`root-config --has-pyroot`) and the Python interpreter of ROOT
  (`root-config --python3-version`).

```python
import REST
import ROOT

run = REST.TRestRun("R01234_ANA.root")
run.PrintMetadata()
hits = run.GetEvent["TRestDetectorHitsEvent"]("TRestDetectorHitsEvent")  # template argument in []
for entry in range(run.GetEntries()):
    run.GetEntry(entry)
    print(hits.GetID(), hits.GetNumberOfHits())

# Observables (and datasets) as numpy arrays
observables = ROOT.RDataFrame("AnalysisTree", "R01234_ANA.root").AsNumpy(["eventID", "hitsAna_Energy"])
dataSet = REST.TRestDataSet("Dataset_Calibration.root")
energy = dataSet.GetDataFrame().AsNumpy(["hitsAna_Energy"])["hitsAna_Energy"]

REST.REST_ViewEvents("R01234_ANA.root")  # macros as in restRoot
```

The continuous integration imports the module and creates a `TRestRun` after the installation (Linux and
macOS).
