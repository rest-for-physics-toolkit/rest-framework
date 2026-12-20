#ifndef REST_EVENTBUILDER_H
#define REST_EVENTBUILDER_H

#include <G4ThreeVector.hh>
#include <cstddef>

class G4Event;
class G4Step;
class G4Track;
class G4VProcess;
class OutputManager;
class TRestGeant4Event;

/// \class EventBuilder
/// \brief Fills the TRestGeant4Event of a worker thread from Geant4: the primaries, the tracks and their
/// steps (hits), the names of the IDs in the metadata of the event and the energy per volume, particle and
/// process (OutputManager). One per OutputManager (thread); the event is given to each call.
class EventBuilder {
   public:
    /// \param outputManager the OutputManager of the thread (volumes, stored volumes, new IDs, energies)
    explicit EventBuilder(OutputManager& outputManager) : fOutputManager(outputManager) {}

    /// \brief Forgets an initial step without its track (a new or reset event)
    void Reset();

    /// \brief The primaries of the event from the Geant4 event; the primary position is the origin generated
    /// of the first one
    void UpdatePrimaryData(TRestGeant4Event& event, const G4Event* g4Event,
                           const G4ThreeVector& primaryPosition) const;
    /// \brief Inserts a track, whose initial step must have been inserted with InsertStep
    bool InsertTrack(TRestGeant4Event& event, const G4Track* track);
    /// \brief Updates the last track of the event at its end (length, time, time offset of the decays)
    void UpdateTrack(TRestGeant4Event& event, const G4Track* track);
    /// \brief Inserts a step as a hit of the current track (its initial step before the track)
    void InsertStep(TRestGeant4Event& event, const G4Step* step);

    /// \brief The process ID stored for a Geant4 process: type * 1000 + subtype (0 for nullptr)
    static int GetProcessID(const G4VProcess* process);

   private:
    OutputManager& fOutputManager;
    /// The initial step of the next track is inserted (InsertStep), at the hit fPendingInitialStepIndex
    bool fHasPendingInitialStep = false;
    std::size_t fPendingInitialStepIndex = 0;
    /// Time offset (us) of the radioactive decays with global time reset, in the current Geant4 event
    double fGlobalTimeOffset = 0;
};

#endif  // REST_EVENTBUILDER_H
