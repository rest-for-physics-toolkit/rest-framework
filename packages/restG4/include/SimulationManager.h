
#ifndef REST_SIMULATIONMANAGER_H
#define REST_SIMULATIONMANAGER_H

#include <TH1D.h>
#include <TRandom.h>
#include <TRestGeant4Event.h>
#include <TRestGeant4Track.h>

#include <G4ThreeVector.hh>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "EventBuilder.h"

class G4Event;
class G4ParticleDefinition;
class G4PrimaryParticle;
class G4VPhysicalVolume;
class G4Step;
class G4Track;
class TRestGeant4BiasingVolume;
class TRestGeant4Metadata;
class TRestGeant4PhysicsLists;
class TRestRun;
class OutputManager;

/// \file SimulationManager.h
/// \brief Simulation state shared by the threads of restG4 (SimulationManager) and the event being
/// simulated in each worker thread (OutputManager).

/// \brief State of a particle stored when entering a biasing volume, replayed as the primary of the events
/// of the next biasing stage (Geant4 units)
struct BiasingParticle {
    const G4ParticleDefinition* definition = nullptr;  ///< Particle (shared by all the threads)
    double charge = 0;                                 ///< Charge of the dynamic particle (ions)
    double energy = 0;                                 ///< Kinetic energy
    double time = 0;                                   ///< Global time at the crossing point
    G4ThreeVector position;                            ///< Crossing point of the volume surface
    G4ThreeVector direction;                           ///< Momentum direction
    G4ThreeVector polarization;                        ///< Polarization
    int eventID = 0;   ///< Geant4 event ID where it was stored (to sort them, reproducible)
    int sequence = 0;  ///< Order of the particle in its event
};

/// \class SimulationManager
/// \brief State of a restG4 simulation shared by all the threads: the REST objects of the configuration,
/// the queue of events to write, the counters and the stop conditions.
///
/// Created once in the master thread. Each worker thread has its own OutputManager (thread_local), which
/// builds the TRestGeant4Event of the current event and, at the end of each Geant4 event, submits its
/// events (sub-events; none if not stored) to the queue (InsertEvents); WriteEvents writes the queued
/// events in the TRestRun output tree in Geant4 event ID order, one thread at a time: with the primaries
/// seeded per event (PrimaryGeneratorAction) and Geant4 seeding each event, a multithreaded run gives the
/// same output whatever the number of threads. The run stops when nEvents
/// are simulated, the requested entries are stored, the time limit is reached or on CTRL-C
/// (StopSimulation; the handler only sets a flag, read at the start of the next event, and a second CTRL-C
/// ends the program at once).
///
/// Volume biasing (`biasingVolumes` of the metadata): Application runs a Geant4 run (BeamOn) per stage.
/// During stage k (k < number of volumes) the worker threads store the particles entering volume k
/// (StoreBiasingParticle, thread safe); between the runs the master thread sorts them and makes them the
/// particles replayed by stage k + 1 (StartNextBiasingStage), read only during the run: event i replays
/// particle i / biasingFactor. Only the events of the last stage are written.
class SimulationManager {
   public:
    /// The events of a Geant4 run (nEvents), below the limit of int: G4MTRunManager::SetUpNEvents (Geant4
    /// 11.0) adds the events of the next block (the event modulo, at most sqrt(nEvents) ~ 46341) to the
    /// events processed in an int, which overflows in the last block of a run near the limit (G4Exception
    /// Run0115 in G4RNGHelper::GetSeed, the job aborted at its end). Also the events without nEvents (-e or
    /// --time only)
    static constexpr int kMaxGeant4Events = std::numeric_limits<int>::max() - 1000000;

    /// \brief Only in the master thread (a Geant4 fatal exception otherwise)
    SimulationManager();
    /// \brief Deletes the TRestRun, the TRestGeant4Metadata, the TRestGeant4PhysicsLists and the output
    /// managers
    ~SimulationManager();

    /// \brief Creates the OutputManager of the calling thread (called by ActionInitialization::Build)
    void InitializeOutputManager();
    /// \brief The OutputManager of the calling thread
    static OutputManager* GetOutputManager() { return fOutputManager; }

    TRestGeant4Event fEvent;  // Branch on EventTree

    /// \brief Queues the events (sub-events, possibly none) of a finished Geant4 event to be written in
    /// event ID order (thread safe); the events are moved
    void InsertEvents(int eventID, std::vector<std::unique_ptr<TRestGeant4Event>>& events);

    /// \brief Writes the queued events of the consecutive Geant4 events from the next event ID in the event
    /// tree of the TRestRun (the tracks are cleared if the metadata does not store them) and stops the
    /// simulation when the requested number of entries is reached. Every kAutoSaveSeconds the output trees
    /// are saved in the file (TTree::AutoSave), so a job that dies keeps the events written up to then. With
    /// maxFileSize (SetMaxFileSize) a file that reached it is closed before the next Geant4 event with events
    /// written, which goes to the next subrun (OpenNextSubRun)
    /// \param blocking if false, returns immediately when another thread is already writing
    /// \param flush if true (end of the run), all the queued events in ID order, also after the IDs never
    /// finished (an aborted run); the next run starts again from event ID 0
    void WriteEvents(bool blocking = true, bool flush = false);

    /// Thread that writes the progress every 2 s
    std::unique_ptr<std::thread> fPeriodicPrintThread = nullptr;
    std::atomic<bool> fPeriodicPrintThreadEndFlag{false};  ///< Ends the progress thread

   public:
    /// \brief The TRestRun of the configuration (output file)
    inline TRestRun* GetRestRun() const { return fRestRun; }
    /// \brief The TRestGeant4Metadata of the configuration
    inline TRestGeant4Metadata* GetRestMetadata() const { return fRestGeant4Metadata; }
    /// \brief The TRestGeant4PhysicsLists of the configuration
    inline TRestGeant4PhysicsLists* GetRestPhysicsLists() const { return fRestGeant4PhysicsLists; }

    /// \brief Sets the TRestRun (not owned: the TRestGeant4Manager of the Application, deleted after this)
    inline void SetRestRun(TRestRun* run) { fRestRun = run; }
    /// \brief Sets the TRestGeant4Metadata (not owned, as the run)
    inline void SetRestMetadata(TRestGeant4Metadata* metadata) { fRestGeant4Metadata = metadata; }
    /// \brief Sets the TRestGeant4PhysicsLists (not owned, as the run)
    inline void SetRestPhysicsLists(TRestGeant4PhysicsLists* physicsLists) {
        fRestGeant4PhysicsLists = physicsLists;
    }

    /// \brief Whether the progress thread must end
    bool GetPeriodicPrintThreadEndFlag() const { return fPeriodicPrintThreadEndFlag; }

    /// \brief Start of the run (master or serial thread only): CTRL-C handler and start time (both at the
    /// first run only, the time limit is for the whole simulation), events of the run, processed events to 0
    /// and progress thread
    void BeginOfRunAction();
    /// \brief End of the run (master or serial thread only): writes the events left, ends the progress
    /// thread and, in the first biasing stage (or without biasing), sets the number of events of the metadata
    /// to the events processed (and the CRY exposure for the cry generator). With biasing it also sets the
    /// events simulated and the particles stored in the stage in the metadata
    void EndOfRunAction();

    /// \brief Whether the simulation was asked to stop
    inline bool GetAbortFlag() const { return fAbortFlag; }
    /// \brief Aborts the run (G4RunManager::AbortRun) and sets the abort flag, so the other threads stop
    /// at their next event
    void StopSimulation();

    /// \brief Seconds since the start of the run (BeginOfRunAction)
    inline double GetElapsedTime() const {
        return 1E-9 * (std::chrono::steady_clock::now().time_since_epoch().count() - fTimeStartUnix);
    }

    /// \brief Records the generation of the primaries of an event now (any thread): the first one is the
    /// start of the run, the last one its end
    void SetLastEventGenerated() {
        const std::chrono::duration<double> now = std::chrono::system_clock::now().time_since_epoch();
        double none = 0;
        fFirstEventGeneratedTime.compare_exchange_strong(none, now.count());
        fLastEventGeneratedTime = now.count();
    }
    /// \brief Unix time (s) of the first generation of primaries (0 if none)
    inline double GetFirstEventGeneratedTime() const { return fFirstEventGeneratedTime; }
    /// \brief Unix time (s) of the last generation of primaries, stored or not (0 if none)
    inline double GetLastEventGeneratedTime() const { return fLastEventGeneratedTime; }

    /// \brief Adds the events processed by a thread since the last call to the number of processed events
    void SyncStatsFromChild(OutputManager* = fOutputManager);

    /// \brief Events processed (simulated) so far, as last synchronized from the threads
    int GetNumberOfProcessedEvents() const { return fNumberOfProcessedEvents; }
    /// \brief Events stored in the output files so far
    int GetNumberOfStoredEvents() const { return fNumberOfStoredEvents; }
    /// \brief For the progress: the event being written, or the event the writing waits for (event ID
    /// order), and the events finished after it; empty if the writing is idle with nothing pending
    std::string GetWritingWait();
    /// \brief After a Geant4 event of a worker: while the events finished and not written take more than
    /// kMaxUnwrittenBytes, the worker writes what it can (WriteEvents) and waits, before its next event. The
    /// writing is slower than the simulation (compression) or waits for a slow event: the memory is bounded.
    /// Never a deadlock: the worker holds no event, and the event the writing waits for runs in another one
    void WaitForWriting();

    /* Subruns (maxFileSize of the metadata) */
    /// \brief A file of the simulation closed when it reached the maximum size (WriteEvents)
    struct SubRun {
        std::string fileName;      ///< The file (resolved outputFileName)
        int subRunNumber = 0;      ///< Its subrun number
        int64_t nEvents = 0;       ///< Geant4 events finished in it (stored or not)
        long long entries = 0;     ///< Entries stored
        double startTime = 0;      ///< Unix time (s) of its start (0 for the first one: no subrun before)
        double endTime = 0;        ///< Unix time (s) when it was closed
        double computingTime = 0;  ///< Seconds from its start to its end
    };
    /// \brief Enables the subruns: the output file is closed when it reaches `bytes` (0: a single file), at
    /// the end of a Geant4 event, and the next subrun is opened. `outputPattern` is the outputFileName before
    /// its resolution; without [subRunNumber], _<subrun> is added before .root to the files after the first
    void SetMaxFileSize(uint64_t bytes, const std::string& outputPattern);
    /// \brief The subruns closed, in order (the last subrun of the simulation is the file open)
    const std::vector<SubRun>& GetClosedSubRuns() const { return fClosedSubRuns; }
    /// \brief The outputFileName of a subrun after the first one: the pattern itself with [subRunNumber],
    /// otherwise with _<subRunNumber> before .root (at the end if it does not end with .root)
    static std::string SubRunFileName(const std::string& pattern, int subRunNumber);
    /// \brief Events to simulate in the current Geant4 run (stage), set at its start
    int64_t GetNumberOfEventsInRun() const { return fNumberOfEventsInRun; }

    /* Volume biasing */
    /// \brief Whether the metadata has biasing volumes
    bool IsBiasingActive() const;
    /// \brief Current biasing stage (0 for the generator, up to the number of biasing volumes)
    inline int GetBiasingStage() const { return fBiasingStage; }
    /// \brief Whether the events of the current stage are written: the last stage, or always without biasing
    bool IsOutputStage() const;
    /// \brief The biasing volume where the particles are stopped in the current stage (nullptr in the last
    /// stage or without biasing)
    const TRestGeant4BiasingVolume* GetStoppingBiasingVolume() const;
    /// \brief Stores a particle entering the stopping biasing volume (thread safe)
    void StoreBiasingParticle(const BiasingParticle& particle);
    /// \brief Particles stored so far in the current stage
    size_t GetNumberOfStoredBiasingParticles();
    /// \brief The particle replayed by the event (stage > 0): particle eventID / biasingFactor of the
    /// previous stage. A Geant4 fatal exception if out of range
    const BiasingParticle& GetBiasingReplayParticle(int eventID) const;
    /// \brief Master thread, between runs: the particles stored in the current stage, sorted by event ID and
    /// order, become the ones replayed by the next stage, which starts
    /// \return the events of the next stage (the particles times the biasing factor of the current volume)
    int64_t StartNextBiasingStage();
    /// \brief Counts a primary of the generator started inside the outermost biasing volume (it is never
    /// stopped by it, a warning)
    inline void CountBiasingPrimaryInside() { fBiasingPrimariesInside++; }
    /// \brief Primaries of the generator started inside the outermost biasing volume
    inline int64_t GetBiasingPrimariesInside() const { return fBiasingPrimariesInside; }

    /// \brief The generator has no more primaries (maxExposureTime of CRY reached): the run is stopped
    /// as a normal end of the primaries, not as an abort
    inline void SetGeneratorExhausted() { fGeneratorExhausted = true; }
    /// \brief Whether the generator has no more primaries
    inline bool IsGeneratorExhausted() const { return fGeneratorExhausted; }
    /// \brief Clears the abort flag (master thread, between runs: the end of the primaries of the first
    /// biasing stage is not an abort of the next stages)
    inline void ResetAbortFlag() { fAbortFlag = false; }

    /// \brief The output managers of all the threads
    std::vector<OutputManager*> GetOutputManagerContainer() const { return fOutputManagerContainer; }

   private:
    static thread_local OutputManager* fOutputManager;
    std::mutex fSimulationManagerMutex;
    std::mutex fWriteMutex;  // serializes fEvent and TTree::Fill, never held while pushing events
    /// Events of the finished Geant4 events not written yet, by event ID (fSimulationManagerMutex)
    std::map<int, std::vector<std::unique_ptr<TRestGeant4Event>>> fPendingEvents;
    /// Next Geant4 event ID to write (fSimulationManagerMutex)
    int fNextEventID = 0;
    /// Entries (sub-events) of fPendingEvents (fSimulationManagerMutex)
    int64_t fPendingEntries = 0;
    /// Entries taken from fPendingEvents to be written, with those written before the run
    /// (fSimulationManagerMutex): with fPendingEntries, the entries of the finished events, also those of a
    /// batch being written (fNumberOfStoredEvents only counts them once written)
    int64_t fTakenEntries = 0;
    /// Estimated memory of the events finished and not written, pending or in the batch being written
    /// (fSimulationManagerMutex; EstimateEventBytes)
    int64_t fUnwrittenBytes = 0;
    /// \brief Subtracts the estimated memory of an event written, and wakes the waiting workers
    void ReleaseUnwrittenBytes(int64_t bytes);
    /// Above it the workers wait for the writing (WaitForWriting)
    static constexpr int64_t kMaxUnwrittenBytes = int64_t(1) << 30;  // 1 GB
    /// Notified when events are written (fUnwrittenBytes decreases)
    std::condition_variable fWritingDone;
    /// The Geant4 event being written, -1 while the writing is idle (for the progress)
    std::atomic<int> fWritingEventID{-1};
    /// The stop at the requested entries was printed and asked
    std::atomic<bool> fRequestedEntriesReached{false};
    /// \brief Stops the run (StopSimulation, once) when the entries of the events finished reach the
    /// requested entries: no event starts after it, the events running are finished, and every event
    /// finished is written (more entries than requested, by the events running then)
    void StopAtRequestedEntries();
    /// Seconds between two saves of the output trees (TTree::AutoSave) by WriteEvents
    static constexpr double kAutoSaveSeconds = 300;
    /// Elapsed time (GetElapsedTime) of the last save of the output trees (fWriteMutex)
    double fLastAutoSaveTime = 0;

    /// Size of an output file that starts the next subrun (bytes, 0: a single file) and outputFileName
    /// before its resolution
    uint64_t fMaxFileSize = 0;
    std::string fOutputPattern;
    /// The output file reached fMaxFileSize: the next subrun is opened before the next event written
    /// (fWriteMutex), so the last file is never empty
    bool fSubRunFull = false;
    /// Subruns closed, Geant4 events finished in the open one, its start (unix time and elapsed time) and
    /// the entries stored in the closed ones (fWriteMutex)
    std::vector<SubRun> fClosedSubRuns;
    int64_t fEventsInSubRun = 0;
    double fSubRunStartTime = 0;
    double fSubRunStartElapsed = 0;
    long long fEntriesOfClosedSubRuns = 0;
    /// \brief Closes the output file and opens the next subrun (fWriteMutex held)
    void OpenNextSubRun();

    TRestRun* fRestRun = nullptr;
    TRestGeant4PhysicsLists* fRestGeant4PhysicsLists = nullptr;
    TRestGeant4Metadata* fRestGeant4Metadata = nullptr;

    std::atomic<int> fNumberOfProcessedEvents{0};
    std::atomic<int> fNumberOfStoredEvents{0};
    std::atomic<int64_t> fNumberOfEventsInRun{0};

    std::atomic<bool> fAbortFlag{false};
    std::atomic<bool> fGeneratorExhausted{false};
    std::atomic<double> fFirstEventGeneratedTime{0};
    std::atomic<double> fLastEventGeneratedTime{0};

    std::atomic<int> fBiasingStage{0};
    /// Biasing factor of the previous stage: the replicas of each replayed particle
    int fBiasingReplicas = 1;
    std::mutex fBiasingMutex;
    /// Particles stored in the current stage (fBiasingMutex)
    std::vector<BiasingParticle> fBiasingParticles;
    /// Particles replayed in the current stage (read only during the run)
    std::vector<BiasingParticle> fBiasingReplayParticles;
    std::atomic<int64_t> fBiasingPrimariesInside{0};

    std::vector<OutputManager*> fOutputManagerContainer = {};
    long fTimeStartUnix = 0;

    /* Primary generation */
   public:
    /// \brief Loads the distributions of the generator (formulas, histograms, Decay0 files) and starts CRY
    /// (with the metadata seed), shared by the generators of all the threads. A Geant4 fatal exception if
    /// there are no sources nor cry generator, or if they cannot be loaded
    void InitializeUserDistributions();
};

/// \class OutputManager
/// \brief The event being simulated in a worker thread (one instance per thread).
///
/// It builds the TRestGeant4Event of the current Geant4 event (or sub-event) from the tracks, steps and
/// energies recorded by the user actions, and submits it to the SimulationManager when it is valid.
class OutputManager {
   public:
    /// \brief Only in a worker thread, or in the single thread in serial mode (a Geant4 fatal exception
    /// in the master thread of a multithreaded run)
    OutputManager(const SimulationManager*);
    /// \brief Starts a new (or reset) TRestGeant4Event for the current Geant4 event: ID, time, metadata
    /// and primaries. A Geant4 fatal exception if the number of primaries does not match the number of
    /// sources (except Decay0 sources and the cry generator)
    void UpdateEvent();
    /// \brief If the event is valid (and the biasing stage is the output one), removes the unwanted tracks
    /// (if configured) and, without registerEmptyTracks, the empty tracks, sets its wall times and keeps it
    /// to be written at the end of the Geant4 event; then starts a new event
    void FinishAndSubmitEvent();
    /// \brief End of a Geant4 event: FinishAndSubmitEvent and the events kept for this Geant4 event (none
    /// if not stored) queued in the SimulationManager (InsertEvents), which writes them in event ID order
    void EndOfEventAction(int eventID);

    /// \brief Whether the event has no tracks
    bool IsEmptyEvent() const;

    /// \brief Whether the event is stored: not empty and, unless saveAllEvents, with an energy in the
    /// sensitive volumes above 0 and inside the energy range stored of the metadata
    bool IsValidEvent() const;

    /// \brief Inserts a new track in the event
    void RecordTrack(const G4Track*);
    /// \brief Updates a track of the event at its end
    void UpdateTrack(const G4Track*);

    /// \brief Inserts a step (a hit) in the event
    void RecordStep(const G4Step*);

    /// \brief Adds energy (keV) to the energy of the sensitive volumes of the event
    void AddSensitiveEnergy(double energy);
    /// \brief Adds energy (keV) to the energy deposited in a volume by a particle and a process
    void AddEnergyToVolumeForParticleForProcess(double energy, int volumeID, int particleID, int processID);

    /// \brief The events processed since the last TakeEventCounter
    inline int GetEventCounter() const { return fProcessedEventsCounter; }
    /// \brief The events processed since the last call, reset atomically (the worker thread increments it)
    inline int TakeEventCounter() { return fProcessedEventsCounter.exchange(0); }

    /// \brief Start of a Geant4 event: a new event, the processed counter, the stop conditions (abort
    /// flag of another thread, time limit of the metadata) and the active volumes whose hits are stored in
    /// this event (each one with the probability `chance` of its activeVolumes entry)
    void BeginOfEventAction();

    /// The information of a volume used at each step, from the metadata
    struct VolumeInfo {
        int id = -1;           ///< Volume ID (-1 if not in the volume ID map)
        int activeIndex = -1;  ///< Index in the active volumes of the metadata (-1: not active)
        bool kill = false;     ///< Kill volume
    };
    /// \brief The information of a physical volume, computed from its name at its first step in this thread
    const VolumeInfo& GetVolumeInfo(const G4VPhysicalVolume* volume);
    /// \brief True if the hits of the active volume `activeIndex` are stored in the current Geant4 event
    /// (false if not active or if its `chance` draw failed at BeginOfEventAction; the same for all its
    /// sub-events)
    inline bool IsActiveVolumeStoredInEvent(int activeIndex) const {
        return activeIndex >= 0 && fActiveVolumeNotStored[activeIndex] == 0;
    }
    /// \brief True if the hits of the volume ID are stored in the current Geant4 event (active and stored)
    bool IsVolumeIDStoredInEvent(int volumeID) const;
    /// \brief True the first time a particle ID is seen by this thread (its name is then inserted in the
    /// physics information of the metadata, shared by the threads)
    inline bool IsNewParticleID(int id) { return fParticleIDsInserted.insert(id).second; }
    /// \brief True the first time a process ID is seen by this thread
    inline bool IsNewProcessID(int id) { return fProcessIDsInserted.insert(id).second; }
    /// \brief The origin generated of the first primary of the event (its vertex is moved to the world if it
    /// was outside), set by the primary generation before UpdatePrimaryData
    void SetGeneratedPrimaryPosition(const G4ThreeVector& position) { fGeneratedPrimaryPosition = position; }
    /// \brief Updates the primaries of the event from the Geant4 event, the primary position from
    /// SetGeneratedPrimaryPosition
    void UpdatePrimaryData(const G4Event* event);
    /// \brief Forgets the primaries not tracked of the previous event (PrimaryGeneratorAction)
    void ClearPrimariesNotTracked() { fPrimariesNotTracked.clear(); }
    /// \brief A primary whose line does not cross the world, killed when stacked
    void SetPrimaryNotTracked(const G4PrimaryParticle* primary) { fPrimariesNotTracked.insert(primary); }
    /// \brief True if the new track is a primary whose line does not cross the world (StackingAction)
    bool IsPrimaryNotTracked(const G4Track* track) const;

    /// \brief ID of the event being simulated
    int GetCurrentEventID() const { return fEvent->GetID(); }

    /// \brief Volume biasing: if the step enters the stopping biasing volume of the stage, the track is
    /// killed, its secondaries created after the crossing point are killed when stacked and, unless the step
    /// is in a kill volume or the energy is out of the range of the volume, the particle is stored with the
    /// state of the pre-step point (energy, direction, polarization) at the crossing point of the chord of
    /// the step with the volume surface (time interpolated)
    void ApplyBiasingVolume(const G4Step* step, const TRestGeant4BiasingVolume& volume);
    /// \brief True (and forgets it) if the new track is a secondary killed by the biasing (StackingAction)
    bool TakeBiasingKilledSecondary(const G4Track* track);

    /// \brief Wall time (s) of the primary generation of the current event
    void SetEventTimeWallPrimaryGeneration(double durationSeconds) {
        fEventTimeWallPrimaryGeneration = durationSeconds;
    }

    /// \brief Start time of the current event, for its wall time
    void SetEventTimeStart(std::chrono::high_resolution_clock::time_point time) { fEventTimeStart = time; }

   private:
    std::unique_ptr<TRestGeant4Event> fEvent{};
    /// Fills fEvent from the tracks and steps of Geant4
    EventBuilder fEventBuilder{*this};
    /// The events (sub-events) of the current Geant4 event to be written (EndOfEventAction)
    std::vector<std::unique_ptr<TRestGeant4Event>> fSubmittedEvents;
    SimulationManager* fSimulationManager = nullptr;

    std::atomic<int> fProcessedEventsCounter{0};

    /// Start of the current Geant4 event (all its sub-events), for the warning of a slow event
    std::chrono::steady_clock::time_point fGeant4EventStart;
    /// Seconds of a Geant4 event above which a warning names it: the events after it wait for it to be
    /// written in event ID order
    static constexpr double kSlowEventSeconds = 30;

    // start time
    double fEventTimeWallPrimaryGeneration = 0;
    std::chrono::high_resolution_clock::time_point fEventTimeStart;

    /// Per active volume (index), 1 if its hits are not stored in the current Geant4 event (`chance` < 1)
    std::vector<char> fActiveVolumeNotStored;
    /// The active volumes with `chance` < 1 (index, chance), in their order (the draws of each event)
    std::vector<std::pair<int, double>> fActiveVolumeChances;
    /// The index in the active volumes of the volume IDs of the active volumes
    std::unordered_map<int, int> fActiveIndexOfVolumeID;
    /// The tables of the active volumes are built (first event of the thread)
    bool fActiveVolumeTablesBuilt = false;
    /// The information of the physical volumes already stepped in (lookups only)
    std::unordered_map<const G4VPhysicalVolume*, VolumeInfo> fVolumeInfo;
    /// The particle and process IDs already inserted in the physics information by this thread
    std::unordered_set<int> fParticleIDsInserted, fProcessIDsInserted;

    /// Secondaries of the steps entering a biasing volume, killed when stacked (cleared at each event)
    std::set<const G4Track*> fBiasingKilledSecondaries;
    /// Primaries of the current event whose line does not cross the world (set by the primary generation)
    std::set<const G4PrimaryParticle*> fPrimariesNotTracked;
    /// Origin generated of the first primary of the current event
    G4ThreeVector fGeneratedPrimaryPosition;
    /// Particles stored by the biasing in the current Geant4 event
    int fBiasingSequence = 0;

    /// \brief removeUnwantedTracks: keeps only the tracks with hits (with energy, unless
    /// removeUnwantedTracksKeepZeroEnergyTracks) in the active or sensitive volumes, and their ancestors;
    /// the parent ID of a track whose parent is removed is set to 0
    void RemoveUnwantedTracks();
    /// \brief registerEmptyTracks false: removes the tracks without hits in the volumes stored, the ones
    /// with only their initial hit (always stored) outside them. The parent ID of the other tracks is kept
    void RemoveEmptyTracks();
    /// \brief Builds the active volume tables of the thread from the metadata (chances, volume IDs)
    void BuildActiveVolumeTables();

    friend class StackingAction;
};

#endif  // REST_SIMULATIONMANAGER_H
