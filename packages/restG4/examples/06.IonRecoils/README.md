**Date:** 10/March/2021

**Author:** Javier Galan (javier.galan@unizar.es)

This example simulates low energy ion recoils with a small step limit in the gas: the `maxStep` of the active volume (5 um) applies to every charged particle, the recoiling ion included.

```
    activeVolumes:
      - name: "gas"
        maxStep: 5 um
```

#### Detector geometry

This example implements a simple geometry based on a box full of a Neon gas mixture.

#### Event generator
The event generator will launch isotope recoils from the center of the box in isotropic directions. The ion is the parameter `isotope` of recoils.yaml, F20 by default (`restG4 recoils.yaml --set isotope=Ne20`).

#### Testing the example
Execute the following to launch the recoils

```
restG4 recoils.yaml
```

See also the test of this example in `packages/restG4/test/src/examples.cxx` (ctest, BUILD_TESTING).
