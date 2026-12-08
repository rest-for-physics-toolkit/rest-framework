# 15.OpticalResponse

Optical response tables computed by `restG4Optics` (see the restG4 README, "Optical response tables:
restG4Optics") for `TRestDetectorLightCollectionProcess`. The geometries are self-contained: the materials and
their optical properties (refractive index, absorption and scattering lengths, emission and wavelength shifter
spectra, reflectivity of the wrapping) are defined in the GDML files, with illustrative values.

| File | Response |
|---|---|
| `FibreCapture.yaml`, `FibreCell.gdml` | `fibre`: a WLS fibre (Y11-like, 1 mm, single cladding) along a box of 10 cm of opaque scintillator (LAB with a scattering length of 5 mm). The probability that a photon emitted at a distance r from the axis is captured by the fibre and leaves it by an end, for r from the surface of the fibre to 30 mm: `captureProbability: "FibreCapture.root:fibreVolume"` of the `localCapture` model, with `wlsMedium` |
| `NaICollection.yaml`, `NaI.gdml` | `scintillator`: a NaI(Tl) crystal of 2 x 2 inches wrapped in PTFE (diffuse reflectivity 0.95) with the window of a PMT on one face. The probability that a photon emitted in the crystal enters the PMT, versus its distance to the PMT: `collectionProbability: "NaICollection.root:crystal"` of the `attenuation` model |

```
cd 15.OpticalResponse
restG4Optics FibreCapture.yaml --threads 4
restG4Optics NaICollection.yaml --threads 4
root -l FibreCapture.root    # fibreVolume->Draw("AP"), fibreVolume_time->Draw("colz")
```

The number of photons (`--set photons=...`, per node of the fibre) and of points (`--set points=...`, in the
crystal) set the statistical errors of the graphs (binomial). The opaque scintillator makes the fibre response
slow: each photon is scattered hundreds of times before it is captured or absorbed. A response already in the
response file is not computed again unless `overwrite: true`.
