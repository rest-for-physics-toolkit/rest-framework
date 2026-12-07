"""rest-for-physics-toolkit in Python, through PyROOT.

Importing the module loads into ROOT what restRoot loads: every REST library of the installation
(lib/libRest*.so, .dylib on macOS, except libRestG4), its headers (include) and the compiled macros
(macros/lib*_C.so and their declarations, macros/REST_Macros.h). The REST classes and the REST_* macros
are then used from ROOT, or from this module, which forwards to ROOT the names it does not define:

    import REST
    import ROOT

    run = REST.TRestRun("R01234_ANA.root")       # the same as ROOT.TRestRun(...)
    run.PrintMetadata()
    hits = run.GetEvent["TRestDetectorHitsEvent"]("TRestDetectorHitsEvent")
    for entry in range(run.GetEntries()):
        run.GetEntry(entry)
        print(hits.GetID(), hits.GetNumberOfHits())

    observables = ROOT.RDataFrame("AnalysisTree", "R01234_ANA.root").AsNumpy(["hitsAna_Energy"])

The installation is the one of this module ($REST_PATH/python/REST); load the environment first
(source $REST_PATH/thisREST.sh: ROOT, the library paths and PYTHONPATH). The Python interpreter must be
the one of the ROOT installation (`root-config --python3-version`).
"""

import os
import sys
from pathlib import Path

try:
    import ROOT
except ImportError as error:
    if os.getenv("ROOTSYS") is None:
        raise ImportError(
            "ROOT not found: load the environment of REST "
            "(source <install>/thisREST.sh)"
        ) from error
    raise ImportError(
        f"ROOT found at {os.getenv('ROOTSYS')} but not its Python bindings (PyROOT): "
        "ROOT built without Python, or a Python interpreter other than that of ROOT "
        "(root-config --python3-version)"
    ) from error

_SUFFIX = ".dylib" if sys.platform == "darwin" else ".so"
_EXCLUDED = {"libRestG4"}


def _installation():
    """The REST installation: that of this module (<install>/python/REST), else REST_PATH."""
    path = Path(__file__).resolve().parents[2]
    if (path / "lib").is_dir():
        return path
    if os.getenv("REST_PATH"):
        return Path(os.environ["REST_PATH"])
    raise ImportError(
        "REST installation not found: load its environment "
        "(source <install>/thisREST.sh)"
    )


def _load():
    """Loads the libraries, headers and compiled macros of the installation, as restRoot."""
    path = _installation()
    libraries = sorted(
        library
        for library in (path / "lib").glob("libRest*" + _SUFFIX)
        if library.stem not in _EXCLUDED
    )
    loaded = [library for library in libraries if ROOT.gSystem.Load(str(library)) >= 0]
    if not loaded:
        raise ImportError(f"No REST library could be loaded from {path / 'lib'}")
    for library in sorted(set(libraries) - set(loaded)):
        print(f"REST: the library {library} could not be loaded", file=sys.stderr)

    include = path / "include"
    if include.is_dir():
        # ACLiC and the interpreter
        ROOT.gSystem.AddIncludePath(f" -I{include}")
        ROOT.gInterpreter.AddIncludePath(str(include))

    macros = path / "macros"
    if macros.is_dir():
        for library in sorted(macros.glob("lib*_C" + _SUFFIX)):
            if ROOT.gSystem.Load(str(library)) < 0:
                print(f"REST: the macro library {library} not loaded", file=sys.stderr)
        declarations = macros / "REST_Macros.h"
        if not declarations.is_file() or not ROOT.gInterpreter.Declare(
            f'#include "{declarations}"'
        ):
            message = f"REST: the macro declarations {declarations} not loaded"
            print(message, file=sys.stderr)

    # Geometry units of REST (mm), as restRoot (the header is also in REST_Macros.h: the
    # functions of a namespace are not autoloaded)
    ROOT.gInterpreter.Declare('#include "TRestSystemOfUnits.h"')
    ROOT.REST_Units.SetGeoManagerDefaultUnits()
    return path


REST_PATH = _load()
"""The REST installation loaded."""


def __getattr__(name):
    """The names not defined here are those of ROOT: REST.TRestRun is ROOT.TRestRun."""
    if name.startswith("__"):
        raise AttributeError(name)
    return getattr(ROOT, name)
