#ifndef TRESTGEANT4PRIMARYGENERATOR_H
#define TRESTGEANT4PRIMARYGENERATOR_H

#include <Math/Vector3D.h>
#include <TF3.h>
#include <TRandom3.h>

#include <memory>
#include <vector>

#include "TRestGeant4ParticleSource.h"
#include "TRestGeant4ParticleState.h"
#include "TRestGeant4PrimaryGeneratorInfo.h"
#include "TRestGeant4SpatialGenerator.h"

/// \class TRestGeant4PrimaryGenerator
/// \brief Samples the primaries of an event from a TRestGeant4PrimaryGeneratorInfo: one per thread, with
/// its own random generator and copies of the spatial generator and the sources. SeedEvent re-seeds it
/// (and CRY) from the seed and the event ID, so the primaries of an event do not depend on the thread that
/// simulates it. The positions in GDML
/// volumes need the Geant4 geometry, they are given by SampleGdmlPosition, which restG4 implements.
/// Units: keV, mm. The generator options (YAML) and examples are documented in
/// TRestGeant4PrimaryGenerator.cxx.
///
/// \author Javier Galán <javier.galan@unizar.es>
/// \author JuanAn García <juanangp@unizar.es>
class TRestGeant4PrimaryGenerator {
   public:
    /// \brief Generator of a thread: copies (Clone) the spatial generator and the sources and loads their
    /// distributions. Throws std::runtime_error without spatial generator or with an invalid
    /// spatialDensityFunction.
    /// \param info The `generator` section of the metadata (kept by reference, it must outlive this object).
    /// \param seed Seed of the TRandom3 of this generator, and base of the seeds of SeedEvent.
    TRestGeant4PrimaryGenerator(const TRestGeant4PrimaryGeneratorInfo& info, unsigned int seed);
    virtual ~TRestGeant4PrimaryGenerator() = default;

    /// \brief The primaries of a new event: name, excitation, charge, energy, direction, origin and time.
    /// Empty for the cry generator when its maxExposureTime was reached
    std::vector<TRestGeant4ParticleState> Generate();
    /// \brief Re-seeds the random generator, and the CRY of the cry generator, for an event: seeds from the
    /// seed of the constructor and the event ID (TRestEvent::EventSeed). Called before Generate by restG4
    /// at every event: the same primaries for an event ID whatever the thread or the number of threads,
    /// and independent streams for jobs with different seeds (consecutive ones included)
    void SeedEvent(int eventID);

    inline TRandom& GetRandom() { return fRandom; }  ///< The random generator of this generator
    /// \brief The `generator` section it samples
    inline const TRestGeant4PrimaryGeneratorInfo& GetInfo() const { return *fInfo; }

   protected:
    /// \brief A uniform position in the GDML volume (or on its surface), in world coordinates. This
    /// implementation throws: restG4 overrides it with the Geant4 geometry
    virtual ROOT::Math::XYZVector SampleGdmlPosition();

   private:
    const TRestGeant4PrimaryGeneratorInfo* fInfo;           //!
    unsigned int fSeed;                                     //! seed of the constructor
    TRandom3 fRandom;                                       //!
    std::unique_ptr<TRestGeant4SpatialGenerator> fSpatial;  //!
    std::vector<TRestGeant4ParticleSource> fSources;        //!
    std::unique_ptr<TF3> fDensity;                          //!

    /// \brief A position of the spatial generator accepted by the density, if any
    ROOT::Math::XYZVector SamplePosition();
};

#endif
