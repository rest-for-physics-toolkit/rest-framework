#include "TRestGeant4PhysicsInfo.h"

#include <iostream>
#include <mutex>
#include <shared_mutex>

#include "TRestMetadata.h"
#include "TRestParticles.h"

using namespace std;

// Global thread-safety guard of the insertions by the Geant4 worker threads: the check (once per step) under
// a shared lock, the insertion under an exclusive one
static std::shared_mutex insertMutex;

// Modern REST v3 field registry reflection hooks for composite metadata storage loading
static const bool TRestGeant4PhysicsInfo_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestGeant4PhysicsInfo>("processNamesMap", &TRestGeant4PhysicsInfo::fProcessNamesMap);
    reg.RegisterField<TRestGeant4PhysicsInfo>("particleNamesMap", &TRestGeant4PhysicsInfo::fParticleNamesMap);
    reg.RegisterField<TRestGeant4PhysicsInfo>("processTypesMap", &TRestGeant4PhysicsInfo::fProcessTypesMap);
    return true;
}();

// --- Structural Map Analytical Lookups ---

std::set<std::string> TRestGeant4PhysicsInfo::GetAllParticles() const {
    std::set<std::string> particles;
    for (const auto& [_, name] : fParticleNamesMap) {
        particles.insert(name);
    }
    return particles;
}

std::set<std::string> TRestGeant4PhysicsInfo::GetAllProcesses() const {
    std::set<std::string> processes;
    for (const auto& [name, _] : fProcessNamesReverseMap) {
        processes.insert(name);
    }
    return processes;
}

std::set<std::string> TRestGeant4PhysicsInfo::GetAllProcessTypes() const {
    std::set<std::string> types;
    for (const auto& [_, type] : fProcessTypesMap) {
        types.insert(type);
    }
    return types;
}

// --- Thread-Safe Insertion Routines (Multi-Threading Protected) ---

void TRestGeant4PhysicsInfo::InsertProcessName(int id, const std::string& processName,
                                               const std::string& processType) {
    {
        std::shared_lock<std::shared_mutex> lock(insertMutex);
        if (fProcessNamesReverseMap.count(processName) > 0) return;
    }
    std::unique_lock<std::shared_mutex> lock(insertMutex);
    if (fProcessNamesReverseMap.count(processName) > 0) return;  // inserted by another thread meanwhile
    // Every name gives its ID; the name of an ID shared by several processes is the first one in
    // alphabetical order, the same whatever the order in which the threads find them
    fProcessNamesReverseMap[processName] = id;
    fProcessTypesMap[processName] = processType;
    const auto it = fProcessNamesMap.find(id);
    if (it == fProcessNamesMap.end() || processName < it->second) fProcessNamesMap[id] = processName;
}

void TRestGeant4PhysicsInfo::InsertParticleName(int id, const std::string& particleName) {
    {
        std::shared_lock<std::shared_mutex> lock(insertMutex);
        if (fParticleNamesMap.count(id) > 0) return;
    }
    std::unique_lock<std::shared_mutex> lock(insertMutex);
    if (fParticleNamesMap.count(id) > 0) return;  // inserted by another thread meanwhile
    fParticleNamesMap[id] = particleName;
    fParticleNamesReverseMap[particleName] = id;
}

// --- Modernized Template Helper for Safe Map Access ---

template <typename T, typename U>
static U GetOrDefaultMapValueFromKey(const std::map<T, U>& internalMap, const T& key) {
    auto it = internalMap.find(key);
    if (it != internalMap.end()) {
        return it->second;
    }
    return U{};  // Returns default empty construct safely (e.g. "" or -1)
}

std::string TRestGeant4PhysicsInfo::GetProcessName(int id) const {
    return GetOrDefaultMapValueFromKey<int, std::string>(fProcessNamesMap, id);
}

int TRestGeant4PhysicsInfo::GetProcessID(const std::string& processName) const {
    auto id = GetOrDefaultMapValueFromKey<std::string, int>(fProcessNamesReverseMap, processName);
    return (id == 0 && fProcessNamesReverseMap.count(processName) == 0) ? -1 : id;
}

std::string TRestGeant4PhysicsInfo::GetParticleName(int id) const {
    const auto it = fParticleNamesMap.find(id);
    return it != fParticleNamesMap.end() ? it->second : REST_Particles::GetParticleName(id);
}

int TRestGeant4PhysicsInfo::GetParticleID(const std::string& particleName) const {
    const auto it = fParticleNamesReverseMap.find(particleName);
    if (it != fParticleNamesReverseMap.end()) return it->second;
    const int id = REST_Particles::GetParticleID(particleName);
    return id != 0 ? id : -1;
}

std::string TRestGeant4PhysicsInfo::GetProcessType(const std::string& processName) const {
    return GetOrDefaultMapValueFromKey<std::string, std::string>(fProcessTypesMap, processName);
}

// --- Informational Logging Reports ---

void TRestGeant4PhysicsInfo::PrintParticles() const {
    const auto particleNames = GetAllParticles();
    std::cout << "Particles:" << std::endl;
    for (const auto& name : particleNames) {
        const auto id = GetParticleID(name);
        std::cout << "\t" << name << " - " << id << std::endl;
    }
}

void TRestGeant4PhysicsInfo::PrintProcesses() const {
    const auto processNames = GetAllProcesses();
    std::cout << "Processes:" << std::endl;
    for (const auto& name : processNames) {
        const auto id = GetProcessID(name);
        std::cout << "\t" << name << " - " << id << std::endl;
    }
}

void TRestGeant4PhysicsInfo::Print() const {
    PrintParticles();
    PrintProcesses();
}
