
#include "SimulationManager.h"

#include <TFile.h>
#include <TRestGeant4BiasingVolume.h>
#include <TRestGeant4Event.h>
#include <TRestGeant4Metadata.h>
#include <TRestGeant4PhysicsLists.h>
#include <TRestRun.h>

#include <G4DynamicParticle.hh>
#include <G4Event.hh>
#include <G4EventManager.hh>
#include <G4RunManager.hh>
#include <G4Step.hh>
#include <G4SystemOfUnits.hh>
#include <G4Threading.hh>
#include <G4Track.hh>
#include <G4VPhysicalVolume.hh>
#include <Randomize.hh>
#include <algorithm>
#include <csignal>
#include <ctime>

#include "TRestTools.h"

using namespace std;

thread_local OutputManager* SimulationManager::fOutputManager = nullptr;

SimulationManager::SimulationManager() {
    // Only master thread should create the SimulationManager
    if (!G4Threading::IsMasterThread()) {
        G4Exception("SimulationManager::SimulationManager", "REST_G4_MASTER_THREAD", FatalException,
                    "Only master thread should create the SimulationManager!");
    }
}

void SimulationManager::InitializeOutputManager() {
    lock_guard<std::mutex> guard(fSimulationManagerMutex);
    fOutputManager = new OutputManager(this);
    fOutputManagerContainer.push_back(fOutputManager);
}

void PeriodicPrint(SimulationManager* simulationManager) {
    const auto restG4Metadata = simulationManager->GetRestMetadata();

    while (!simulationManager->GetPeriodicPrintThreadEndFlag()) {
        std::this_thread::sleep_for(std::chrono::seconds(2));

        if (!restG4Metadata->PrintProgress() &&
            restG4Metadata->GetVerboseLevel() < TRestLogManager::REST_Verbose_Level::REST_Warning) {
            continue;
        }

        for (auto& outputManager : simulationManager->GetOutputManagerContainer()) {
            simulationManager->SyncStatsFromChild(outputManager);
        }

        string outputPercentageType = "events";
        double completionPercentage = double(simulationManager->GetNumberOfProcessedEvents()) /
                                      double(simulationManager->GetNumberOfEventsInRun()) * 100;
        if (restG4Metadata->GetNumberOfRequestedEntries() > 0) {
            auto completionPercentageEntries = double(simulationManager->GetNumberOfStoredEvents()) /
                                               double(restG4Metadata->GetNumberOfRequestedEntries()) * 100;
            if (completionPercentageEntries > completionPercentage) {
                completionPercentage = completionPercentageEntries;
                outputPercentageType = "entries";
            }
        }
        if (restG4Metadata->GetSimulationMaxTimeSeconds() > 0) {
            auto completionPercentageTime = double(simulationManager->GetElapsedTime()) /
                                            double(restG4Metadata->GetSimulationMaxTimeSeconds()) * 100;
            if (completionPercentageTime > completionPercentage) {
                completionPercentage = completionPercentageTime;
                outputPercentageType = "time";
            }
        }

        string progress;
        if (outputPercentageType == "events") {
            progress = " | " + to_string(simulationManager->GetNumberOfProcessedEvents()) +
                       " events processed / " + to_string(simulationManager->GetNumberOfEventsInRun()) +
                       " requested (" +
                       TRestTools::Format("%.2e", simulationManager->GetNumberOfProcessedEvents() /
                                                      simulationManager->GetElapsedTime()) +
                       "/s)";
        } else if (outputPercentageType == "entries") {
            progress = " | " + to_string(simulationManager->GetNumberOfStoredEvents()) + " entries / " +
                       to_string(restG4Metadata->GetNumberOfRequestedEntries()) + " requested";
        } else if (outputPercentageType == "time") {
            progress = " | " + TRestTools::ToTimeStringLong(simulationManager->GetElapsedTime()) +
                       " elapsed / " +
                       TRestTools::ToTimeStringLong(
                           simulationManager->GetRestMetadata()->GetSimulationMaxTimeSeconds());
        }

        string timeInfo;
        if (outputPercentageType != "time") {
            timeInfo = " | " + TRestTools::ToTimeStringLong(simulationManager->GetElapsedTime()) + " elapsed";
        }

        G4cout << TRestTools::Format("%5.2f", completionPercentage) << "% | "
               << simulationManager->GetNumberOfStoredEvents() << " events stored / "
               << simulationManager->GetNumberOfProcessedEvents() << " processed ("
               << TRestTools::Format("%.2e", simulationManager->GetNumberOfStoredEvents() /
                                                 simulationManager->GetElapsedTime())
               << "/s)" << progress << timeInfo << G4endl;
    }
}

namespace {
// Set by the CTRL-C handler, read at the start of each event: the handler only does async-signal-safe
// work (a flag and the default action back, so a second CTRL-C ends the program at once)
volatile std::sig_atomic_t gInterruptRequested = 0;
bool gInterruptHandlerInstalled = false;

void InterruptSignalHandler(int signum) {
    gInterruptRequested = 1;
    std::signal(signum, SIG_DFL);
}
}  // namespace

void SimulationManager::BeginOfRunAction() {
    if (G4Threading::IsMultithreadedApplication() && G4Threading::G4GetThreadId() != -1) {
        return;
    }

    // Once: the biasing stages are several runs, a CTRL-C in one of them must not be rearmed
    if (!gInterruptHandlerInstalled) {
        std::signal(SIGINT, InterruptSignalHandler);
        gInterruptHandlerInstalled = true;
    }

    // The start of the simulation: the biasing stages are several runs, the time limit is for all of them
    if (fTimeStartUnix == 0) fTimeStartUnix = chrono::steady_clock::now().time_since_epoch().count();
    // The counters of the threads were taken at the end of the previous run
    fNumberOfProcessedEvents = 0;
    fNumberOfEventsInRun = G4RunManager::GetRunManager()->GetNumberOfEventsToBeProcessed();
    fPeriodicPrintThreadEndFlag = false;
#ifndef GEANT4_WITHOUT_G4RunManagerFactory
    // gives segfault in old Geant4 versions such as 10.4.3, didn't look into it
    // The progress every 2 s: at the verbose levels warning and above, or with printProgress at any level
    if (GetRestMetadata()->PrintProgress() ||
        GetRestMetadata()->GetVerboseLevel() >= TRestLogManager::REST_Verbose_Level::REST_Warning) {
        fPeriodicPrintThread = make_unique<thread>(&PeriodicPrint, this);
    }
#endif
}

void SimulationManager::EndOfRunAction() {
    if (G4Threading::IsMultithreadedApplication() && G4Threading::G4GetThreadId() != -1) {
        return;  // Only call this once from the main thread
    }

    fPeriodicPrintThreadEndFlag = true;

    WriteEvents(true, true);

    if (fPeriodicPrintThread != nullptr) {
        if (fPeriodicPrintThread->joinable()) {
            fPeriodicPrintThread->join();  // need to join thread, it may block for up to 1 thread period
        }
    }

    // The output managers (one per worker thread, built once by ActionInitialization::Build) are kept for
    // the next run (/run/beamOn again), deleted by the destructor
    for (auto& outputManager : fOutputManagerContainer) {
        fNumberOfProcessedEvents += outputManager->TakeEventCounter();
    }
    // The primaries of the generator: the first biasing stage (the only one without biasing)
    const int stage = fBiasingStage;
    if (stage == 0) GetRestMetadata()->SetNumberOfEvents(fNumberOfProcessedEvents);
    if (IsBiasingActive()) {
        GetRestMetadata()->SetBiasingStageEvents(stage, fNumberOfProcessedEvents);
        lock_guard<mutex> guard(fBiasingMutex);
        GetRestMetadata()->SetBiasingStageParticles(stage, static_cast<int64_t>(fBiasingParticles.size()));
    }

    // cry generator: the showers simulated and their exposure, to normalize to a rate
    auto& generatorInfo = GetRestMetadata()->GetGeant4PrimaryGeneratorInfo();
    if (generatorInfo.IsCRY() && stage == 0) {
        generatorInfo.UpdateCRYExposure();
        G4cout << "CRY showers simulated: " << generatorInfo.GetCRYShowersUsed() << ", exposure "
               << generatorInfo.GetCRYExposureTime() / 1e6 << " s" << G4endl;
    }
}

// The run, the metadata and the physics lists are owned by the TRestGeant4Manager of the Application
SimulationManager::~SimulationManager() {
    for (auto& outputManager : fOutputManagerContainer) {
        delete outputManager;
    }
}

void SimulationManager::InsertEvents(int eventID, vector<unique_ptr<TRestGeant4Event>>& events) {
    lock_guard<mutex> guard(fSimulationManagerMutex);
    fPendingEvents[eventID] = std::move(events);
    events.clear();
}

void SimulationManager::WriteEvents(bool blocking, bool flush) {
    unique_lock<mutex> writeLock(fWriteMutex, defer_lock);
    if (blocking) {
        writeLock.lock();
    } else if (!writeLock.try_lock()) {
        return;
    }

    // The queue is taken in batches: the workers keep inserting events while these are written, and the
    // stored events are counted (and the run stopped at the requested entries) after each batch, not only
    // when the queue is empty (with many threads it may never be). A batch holds the events of the
    // consecutive Geant4 events from the next ID: an event waits for the events of lower IDs
    while (true) {
        // The events (sub-events, possibly none) of each Geant4 event taken, in event ID order
        vector<vector<unique_ptr<TRestGeant4Event>>> batch;
        {
            lock_guard<mutex> guard(fSimulationManagerMutex);
            while (!fPendingEvents.empty() && (flush || fPendingEvents.begin()->first == fNextEventID)) {
                auto first = fPendingEvents.begin();
                batch.push_back(std::move(first->second));
                fNextEventID = first->first + 1;
                fPendingEvents.erase(first);
            }
            if (flush) fNextEventID = 0;  // the event IDs of the next run start again from 0
        }
        if (batch.empty()) {
            break;
        }

        for (auto& events : batch) {
            // The file reached maxFileSize: the next subrun, before the first event written in it
            if (fSubRunFull && !events.empty()) OpenNextSubRun();
            fEventsInSubRun++;
            for (auto& event : events) {
                fEvent.MoveFrom(std::move(*event));
                // The subrun of the file it is written to (set when the event started, maybe in another)
                fEvent.SetSubRunOrigin(fRestRun->GetSubRunNumber());

                if (!fRestGeant4Metadata->GetStoreTracks()) {
                    fEvent.ClearTracks();
                }

                fRestRun->Fill();
            }
            // The bytes written in the file so far (without asking the filesystem), as restDAQ
            if (fMaxFileSize > 0 && !events.empty() && fRestRun->GetOutputFile() &&
                static_cast<uint64_t>(fRestRun->GetOutputFile()->GetEND()) >= fMaxFileSize) {
                fSubRunFull = true;
            }
        }

        fNumberOfStoredEvents = static_cast<int>(fEntriesOfClosedSubRuns + fRestRun->GetSavedEntries());

        // The trees of the file saved from time to time (TRestRun disables the automatic saves): a job that
        // dies (a crash, a kill) keeps the events written up to then, the trees readable after the recovery
        // of the file by ROOT; the metadata is only written at the end
        const double elapsed = GetElapsedTime();
        if (elapsed - fLastAutoSaveTime > kAutoSaveSeconds && !fRestRun->HasNullOutput()) {
            fRestRun->AutoSave();
            fLastAutoSaveTime = elapsed;
        }

        const auto nRequestedEntries = GetRestMetadata()->GetNumberOfRequestedEntries();
        if (nRequestedEntries > 0 && !fAbortFlag && fNumberOfStoredEvents >= nRequestedEntries) {
            G4cout << "Stopping Run! We have reached the number of requested entries (" << nRequestedEntries
                   << ")" << endl;
            StopSimulation();
        }
    }
}

void SimulationManager::SetMaxFileSize(uint64_t bytes, const string& outputPattern) {
    fMaxFileSize = bytes;
    fOutputPattern = outputPattern;
}

string SimulationManager::SubRunFileName(const string& pattern, int subRunNumber) {
    if (pattern.find("[subRunNumber]") != string::npos) return pattern;
    const string suffix = "_" + to_string(subRunNumber);
    const string extension = ".root";
    if (pattern.size() > extension.size() &&
        pattern.compare(pattern.size() - extension.size(), extension.size(), extension) == 0) {
        return pattern.substr(0, pattern.size() - extension.size()) + suffix + extension;
    }
    return pattern + suffix;
}

void SimulationManager::OpenNextSubRun() {
    const double now = TRestTools::GetCurrentTime();
    const double elapsed = GetElapsedTime();
    SubRun closed;
    closed.fileName = fRestRun->GetOutputFileName();
    closed.subRunNumber = fRestRun->GetSubRunNumber();
    closed.nEvents = fEventsInSubRun;
    closed.entries = fRestRun->GetSavedEntries();
    closed.startTime = fSubRunStartTime;
    closed.endTime = now;
    closed.computingTime = elapsed - fSubRunStartElapsed;
    try {
        // Its trees written; its metadata is written at the end of the simulation (Application)
        fRestRun->CloseFiles();
        fClosedSubRuns.push_back(closed);
        fEntriesOfClosedSubRuns += closed.entries;
        fEventsInSubRun = 0;
        fSubRunStartTime = now;
        fSubRunStartElapsed = elapsed;
        fSubRunFull = false;

        fRestRun->SetSubRunNumber(closed.subRunNumber + 1);
        fRestRun->SetOutputFileName(SubRunFileName(fOutputPattern, closed.subRunNumber + 1));
        fRestRun->SetEntriesSaved(0);
        fRestRun->FormOutputFile();
        fRestRun->RegisterEvent<TRestGeant4Event>("TRestGeant4Event", fEvent);
        fLastAutoSaveTime = elapsed;
    } catch (const exception& e) {
        // In a worker thread: Geant4 ends the job
        G4Exception("SimulationManager::OpenNextSubRun", "REST_G4_SUBRUN", FatalException, e.what());
    }
    G4cout << "maxFileSize reached: " << closed.fileName << " closed (" << closed.entries
           << " entries), subrun " << fRestRun->GetSubRunNumber() << " in " << fRestRun->GetOutputFileName()
           << G4endl;
}

void SimulationManager::InitializeUserDistributions() {
    if (fRestGeant4Metadata == nullptr || (fRestGeant4Metadata->GetNumberOfSources() == 0 &&
                                           !fRestGeant4Metadata->GetGeant4PrimaryGeneratorInfo().IsCRY())) {
        G4Exception("SimulationManager::InitializeUserDistributions", "REST_G4_NO_PARTICLE_SOURCE",
                    FatalException, "No generator or particle sources defined");
    }
    // Formulas, histograms and Decay0 files, read once and copied by the generator of each thread, and the
    // CRY generator, shared
    try {
        auto& generatorInfo = fRestGeant4Metadata->GetGeant4PrimaryGeneratorInfo();
        generatorInfo.LoadDistributions(fRestGeant4Metadata->GetSeed());
    } catch (const std::exception& error) {
        G4Exception("SimulationManager::InitializeUserDistributions", "REST_G4_GENERATOR", FatalException,
                    error.what());
    }
}

void SimulationManager::StopSimulation() {
    // Still needs to be propagated to other threads, this is done in the BeginOfEventAction
    G4RunManager::GetRunManager()->AbortRun(true);
    fAbortFlag = true;
}

bool SimulationManager::IsBiasingActive() const {
    return fRestGeant4Metadata != nullptr && fRestGeant4Metadata->GetNumberOfBiasingVolumes() > 0;
}

bool SimulationManager::IsOutputStage() const {
    return !IsBiasingActive() ||
           fBiasingStage >= static_cast<int>(fRestGeant4Metadata->GetNumberOfBiasingVolumes());
}

const TRestGeant4BiasingVolume* SimulationManager::GetStoppingBiasingVolume() const {
    if (fRestGeant4Metadata == nullptr) return nullptr;
    const auto& volumes = fRestGeant4Metadata->GetBiasingVolumes();
    const int stage = fBiasingStage;
    if (stage >= static_cast<int>(volumes.size())) return nullptr;
    return &volumes[stage];
}

void SimulationManager::StoreBiasingParticle(const BiasingParticle& particle) {
    lock_guard<mutex> guard(fBiasingMutex);
    fBiasingParticles.push_back(particle);
}

size_t SimulationManager::GetNumberOfStoredBiasingParticles() {
    lock_guard<mutex> guard(fBiasingMutex);
    return fBiasingParticles.size();
}

const BiasingParticle& SimulationManager::GetBiasingReplayParticle(int eventID) const {
    const size_t index = static_cast<size_t>(eventID) / static_cast<size_t>(fBiasingReplicas);
    if (eventID < 0 || index >= fBiasingReplayParticles.size()) {
        G4Exception("SimulationManager::GetBiasingReplayParticle", "REST_G4_BIASING", FatalException,
                    ("No biasing particle for event ID " + to_string(eventID)).c_str());
    }
    return fBiasingReplayParticles[index];
}

int64_t SimulationManager::StartNextBiasingStage() {
    const auto& volumes = fRestGeant4Metadata->GetBiasingVolumes();
    const int stage = fBiasingStage;
    lock_guard<mutex> guard(fBiasingMutex);
    // The order of the threads is not reproducible, the event IDs (and the order inside each event) are
    std::sort(fBiasingParticles.begin(), fBiasingParticles.end(),
              [](const BiasingParticle& a, const BiasingParticle& b) {
                  return a.eventID != b.eventID ? a.eventID < b.eventID : a.sequence < b.sequence;
              });
    fBiasingReplayParticles = std::move(fBiasingParticles);
    fBiasingParticles.clear();
    fBiasingReplicas = static_cast<int>(volumes.at(stage).GetBiasingFactor());
    fBiasingStage = stage + 1;
    return static_cast<int64_t>(fBiasingReplayParticles.size()) * fBiasingReplicas;
}

void SimulationManager::SyncStatsFromChild(OutputManager* outputManager) {
    if (outputManager == nullptr) {
        return;
    }
    lock_guard<mutex> guard(fSimulationManagerMutex);
    fNumberOfProcessedEvents += outputManager->TakeEventCounter();
}

// OutputManager
OutputManager::OutputManager(const SimulationManager* simulationManager)
    : fSimulationManager(const_cast<SimulationManager*>(simulationManager)) {
    // this class should only exist on the threads performing the simulation
    if (G4Threading::IsMasterThread() && G4Threading::IsMultithreadedApplication()) {
        G4Exception("OutputManager::OutputManager", "REST_G4_MULTITHREADING", FatalException,
                    "Error in 'OutputManager', this instance should never exist");
    }
}

void OutputManager::UpdatePrimaryData(const G4Event* event) {
    if (fEvent) fEventBuilder.UpdatePrimaryData(*fEvent, event, fGeneratedPrimaryPosition);
}

bool OutputManager::IsPrimaryNotTracked(const G4Track* track) const {
    if (fPrimariesNotTracked.empty() || track->GetParentID() != 0) return false;
    return fPrimariesNotTracked.count(track->GetDynamicParticle()->GetPrimaryParticle()) > 0;
}

void OutputManager::BuildActiveVolumeTables() {
    const auto* metadata = fSimulationManager->GetRestMetadata();
    const auto& geometryInfo = metadata->GetGeant4GeometryInfo();
    const auto activeVolumes = metadata->GetActiveVolumes();
    fActiveVolumeNotStored.assign(activeVolumes.size(), 0);
    fActiveVolumeChances.clear();
    fActiveIndexOfVolumeID.clear();
    for (std::size_t i = 0; i < activeVolumes.size(); ++i) {
        const int index = static_cast<int>(i);
        const double chance = metadata->GetStorageChance(activeVolumes[i]);
        if (chance < 1) fActiveVolumeChances.emplace_back(index, chance);
        const int id = geometryInfo.GetIDFromVolume(activeVolumes[i]);
        if (id >= 0) fActiveIndexOfVolumeID.emplace(id, index);
    }
    fActiveVolumeTablesBuilt = true;
}

const OutputManager::VolumeInfo& OutputManager::GetVolumeInfo(const G4VPhysicalVolume* volume) {
    const auto it = fVolumeInfo.find(volume);
    if (it != fVolumeInfo.end()) return it->second;

    if (!fActiveVolumeTablesBuilt) BuildActiveVolumeTables();
    const auto* metadata = fSimulationManager->GetRestMetadata();
    // The Geant4 physical volume name (unique in the geometry, DetectorConstruction checks it), as the
    // active and kill volumes and the volume IDs
    const std::string& name = volume->GetName();
    VolumeInfo info;
    info.id = metadata->GetGeant4GeometryInfo().GetIDFromVolume(name);
    info.kill = metadata->IsKillVolume(name);
    info.activeIndex = metadata->GetActiveVolumeID(name);  // -1 if not active
    return fVolumeInfo.emplace(volume, info).first->second;
}

bool OutputManager::IsVolumeIDStoredInEvent(int volumeID) const {
    const auto it = fActiveIndexOfVolumeID.find(volumeID);
    return it != fActiveIndexOfVolumeID.end() && IsActiveVolumeStoredInEvent(it->second);
}

void OutputManager::BeginOfEventAction() {
    // This should only be executed once at BeginOfEventAction
    UpdateEvent();
    fProcessedEventsCounter++;
    fBiasingKilledSecondaries.clear();
    fBiasingSequence = 0;

    if (gInterruptRequested && !fSimulationManager->GetAbortFlag()) {
        G4cout << "Stopping Run! Program was manually stopped by user (CTRL+C), a second CTRL+C ends it "
                  "at once"
               << G4endl;
        fSimulationManager->StopSimulation();
    }
    if (fSimulationManager->GetAbortFlag()) {
        G4RunManager::GetRunManager()->AbortRun(true);
    }

    // activeVolumes chance: the hits of each active volume are stored in this event with its probability
    // (legacy semantics; the Geant4 random engine of the thread, reproducible with the seed)
    if (!fActiveVolumeTablesBuilt) BuildActiveVolumeTables();
    std::fill(fActiveVolumeNotStored.begin(), fActiveVolumeNotStored.end(), 0);
    for (const auto& [index, chance] : fActiveVolumeChances) {
        if (G4UniformRand() >= chance) fActiveVolumeNotStored[index] = 1;
    }

    if (fSimulationManager->GetRestMetadata()->GetSimulationMaxTimeSeconds() != 0 &&
        !fSimulationManager->GetAbortFlag() &&
        fSimulationManager->GetElapsedTime() >
            fSimulationManager->GetRestMetadata()->GetSimulationMaxTimeSeconds()) {
        G4cout << "Stopping Run! We have reached the time limit of "
               << TRestTools::ToTimeStringLong(
                      fSimulationManager->GetRestMetadata()->GetSimulationMaxTimeSeconds())
               << endl;
        fSimulationManager->StopSimulation();
    }
}

void OutputManager::UpdateEvent() {
    auto event = G4EventManager::GetEventManager()->GetConstCurrentEvent();

    if (!fEvent) {
        fEvent = make_unique<TRestGeant4Event>();
    } else {
        // The event not submitted (not valid) is reused: everything is reset (tracks, hits, energies,
        // volumes, sub-event data and sub-event ID, the caller sets it for the next sub-event)
        fEvent->Initialize();
    }
    fEventBuilder.Reset();
    fEvent->SetID(event->GetEventID());
    fEvent->SetOK(true);
    // Unix time with nanoseconds: a rate in bins shorter than a second
    const std::chrono::duration<double> now = std::chrono::system_clock::now().time_since_epoch();
    fEvent->SetTime(now.count());

    if (fSimulationManager->GetRestMetadata() != nullptr) {
        fEvent->SetGeant4Metadata(fSimulationManager->GetRestMetadata());
    }

    if (fSimulationManager->GetRestRun() != nullptr) {
        fEvent->InitializeReferences(fSimulationManager->GetRestRun());
    }

    // The primaries of the current Geant4 event (also set by the primary generator, before)
    fEventBuilder.UpdatePrimaryData(*fEvent, event, fGeneratedPrimaryPosition);

    const auto metadata = fSimulationManager->GetRestMetadata();
    if (metadata == nullptr) {
        std::ostringstream errMsg;
        errMsg << "\n---------------------------------------------------------\n"
               << "TRestGeant4Event: Missing Geant4 metadata for event ID: " << fEvent->GetID();
        G4Exception("OutputManager::UpdateEvent", "REST_G4_MISSING_METADATA", FatalException,
                    errMsg.str().c_str());
    }

    // The primary generator gives a vertex per particle: the particles of all the vertices
    int primaryParticles = 0;
    for (int v = 0; v < event->GetNumberOfPrimaryVertex(); ++v) {
        const auto* primaryVertex = event->GetPrimaryVertex(v);
        if (primaryVertex != nullptr) primaryParticles += primaryVertex->GetNumberOfParticle();
    }
    const int numberOfSources = metadata->GetNumberOfSources();

    // A Decay0 source and the cry generator give the particles of their event; a biasing stage after the
    // first one replays a stored particle
    const auto& generatorInfo = metadata->GetGeant4PrimaryGeneratorInfo();
    const bool variableParticles = generatorInfo.HasDecay0Sources() || generatorInfo.IsCRY() ||
                                   fSimulationManager->GetBiasingStage() > 0;
    if (!variableParticles && primaryParticles != numberOfSources &&
        int(fEvent->GetNumberOfPrimaries()) != numberOfSources) {
        std::ostringstream errMsg;
        errMsg << "\n---------------------------------------------------------\n"
               << "TRestGeant4Event: Number of particles on primary vertex does not match number of sources "
                  "for event ID: "
               << fEvent->GetID();
        G4Exception("OutputManager::UpdateEvent", "REST_G4_SOURCE_MISTMATCH", FatalException,
                    errMsg.str().c_str());
    }
}

bool OutputManager::IsEmptyEvent() const { return !fEvent || fEvent->GetNumberOfTracks() == 0; }

bool OutputManager::IsValidEvent() const {
    if (!fEvent) return false;
    if (fSimulationManager->GetRestMetadata()->GetSaveAllEvents()) {
        // Every event generated, also that of primaries not tracked (their line does not cross the world,
        // PrimaryGeneratorAction): no track, the primaries generated
        return !IsEmptyEvent() || (fEvent->GetSubID() == 0 && !fPrimariesNotTracked.empty());
    }
    if (IsEmptyEvent()) {
        return false;
    }
    const auto energy = fEvent->GetSensitiveVolumeEnergy();
    if (energy <= 0) {
        return false;
    }
    if (energy < fSimulationManager->GetRestMetadata()->GetMinimumEnergyStored() ||
        energy > fSimulationManager->GetRestMetadata()->GetMaximumEnergyStored()) {
        return false;
    }
    return true;
}

void OutputManager::FinishAndSubmitEvent() {
    // Only the events of the last biasing stage are written
    if (fSimulationManager->IsOutputStage() && IsValidEvent()) {
        if (fSimulationManager->GetRestMetadata()->GetRemoveUnwantedTracks()) RemoveUnwantedTracks();
        if (!fSimulationManager->GetRestMetadata()->RegisterEmptyTracks()) RemoveEmptyTracks();
        fEvent->RebuildSecondaries();

        auto end = std::chrono::high_resolution_clock::now();
        std::chrono::duration<double, std::milli> elapsed = end - fEventTimeStart;

        fEvent->fEventData.eventTimeWall = elapsed.count() / 1000.;  // seconds
        fEvent->fEventData.eventTimeWallPrimaryGeneration = fEventTimeWallPrimaryGeneration;

        fSubmittedEvents.push_back(std::move(fEvent));
    }
    UpdateEvent();
}

void OutputManager::EndOfEventAction(int eventID) {
    FinishAndSubmitEvent();
    fSimulationManager->InsertEvents(eventID, fSubmittedEvents);
    fSimulationManager->WriteEvents(false);
}

void OutputManager::RecordTrack(const G4Track* track) {
    if (!fEventBuilder.InsertTrack(*fEvent, track)) {
        return;
    }

    if (fEvent->fInfo.subEventID > 0) {
        const auto storedTrack = fEvent->GetTrack(fEvent->GetNumberOfTracks() - 1);
        assert(storedTrack.GetTrackID() == track->GetTrackID());
    }
}

void OutputManager::UpdateTrack(const G4Track* track) { fEventBuilder.UpdateTrack(*fEvent, track); }

void OutputManager::RecordStep(const G4Step* step) { fEventBuilder.InsertStep(*fEvent, step); }

void OutputManager::AddSensitiveEnergy(double energy) { fEvent->AddEnergyToSensitiveVolume(energy); }

void OutputManager::AddEnergyToVolumeForParticleForProcess(double energy, int volumeID, int particleID,
                                                           int processID) {
    fEvent->AddEnergyInVolumeForParticleForProcess(energy, volumeID, particleID, processID);
}

void OutputManager::ApplyBiasingVolume(const G4Step* step, const TRestGeant4BiasingVolume& volume) {
    const auto* pre = step->GetPreStepPoint();
    const auto* post = step->GetPostStepPoint();
    const G4ThreeVector& from = pre->GetPosition();
    const G4ThreeVector& to = post->GetPosition();
    const double t = volume.GetEntryFraction({from.x() / mm, from.y() / mm, from.z() / mm},
                                             {to.x() / mm, to.y() / mm, to.z() / mm});
    if (t < 0) return;

    // A kill volume (EventBuilder::InsertStep) has already stopped the track: nothing to bias
    const auto* preVolume = pre->GetPhysicalVolume();
    if (preVolume != nullptr && GetVolumeInfo(preVolume).kill) return;

    auto* track = const_cast<G4Track*>(step->GetTrack());
    track->SetTrackStatus(fStopAndKill);

    // The secondaries created after the crossing point (the ones of the interaction at the post-step point)
    // are part of the history replayed by the next stage
    const G4ThreeVector segment = to - from;
    const double length2 = segment.mag2();
    if (const auto* secondaries = step->GetSecondaryInCurrentStep()) {
        for (const auto* secondary : *secondaries) {
            const double u = length2 > 0 ? (secondary->GetPosition() - from).dot(segment) / length2 : 1.0;
            if (u >= t) fBiasingKilledSecondaries.insert(secondary);
        }
    }

    // The state before the crossing point: exact for neutral particles, for charged ones the energy loss
    // and the deflection in the part of the step outside the volume are neglected
    const double energy = pre->GetKineticEnergy();
    if (energy / keV < volume.GetMinEnergy() || energy / keV > volume.GetMaxEnergy()) return;

    BiasingParticle particle;
    particle.definition = track->GetParticleDefinition();
    particle.charge = track->GetDynamicParticle()->GetCharge();
    particle.energy = energy;
    particle.time = pre->GetGlobalTime() + t * (post->GetGlobalTime() - pre->GetGlobalTime());
    particle.position = from + t * segment;
    particle.direction = pre->GetMomentumDirection();
    particle.polarization = pre->GetPolarization();
    particle.eventID = G4EventManager::GetEventManager()->GetConstCurrentEvent()->GetEventID();
    particle.sequence = fBiasingSequence++;
    fSimulationManager->StoreBiasingParticle(particle);
}

bool OutputManager::TakeBiasingKilledSecondary(const G4Track* track) {
    if (fBiasingKilledSecondaries.empty()) return false;
    return fBiasingKilledSecondaries.erase(track) > 0;
}
