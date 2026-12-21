#include "TRestGeant4Track.h"

#include <TMath.h>

#include <algorithm>
#include <iostream>

#include "TRestGeant4Event.h"
#include "TRestGeant4Metadata.h"

using namespace std;

TRestGeant4Track::TRestGeant4Track(TRestGeant4Event* event, std::size_t index)
    : fEvent(event), fTrackIndex(index) {}

bool TRestGeant4Track::IsValid() const {
    if (fEvent == nullptr) return false;

    const auto& data = fEvent->fEventData;
    const std::size_t n = data.trackIDs.size();

    return fTrackIndex < n && data.parentIDs.size() == n && data.trackParticleIDs.size() == n &&
           data.trackCreatorProcessIDs.size() == n && data.trackDepositedEnergy.size() == n &&
           data.trackInitialEnergies.size() == n && data.trackStartIndices.size() == n &&
           data.trackNHits.size() == n && data.trackGlobalTimestamps.size() == n &&
           data.trackTimeOffsets.size() == n && data.trackTimeLengths.size() == n &&
           data.trackLengths.size() == n && data.trackWeights.size() == n &&
           data.trackInitialPositionX.size() == n && data.trackSecondariesIndices.size() == n &&
           data.trackSecondariesOffsets.size() == n;
}

std::size_t TRestGeant4Track::GetHitStart() const {
    if (!IsValid()) return 0;
    return static_cast<std::size_t>(fEvent->fEventData.trackStartIndices.at(fTrackIndex));
}

std::size_t TRestGeant4Track::GetHitCount() const {
    if (!IsValid()) return 0;
    return static_cast<std::size_t>(fEvent->fEventData.trackNHits.at(fTrackIndex));
}

const TRestGeant4EventData& TRestGeant4Track::Data() const {
    if (!IsValid()) {
        throw std::out_of_range("TRestGeant4Track: track not valid (without event or index " +
                                std::to_string(fTrackIndex) + " out of the tracks of the event)");
    }
    return fEvent->fEventData;
}

std::size_t TRestGeant4Track::HitIndex(std::size_t hit) const {
    const auto& data = Data();
    const auto count = static_cast<std::size_t>(data.trackNHits.at(fTrackIndex));
    if (hit >= count) {
        throw std::out_of_range("TRestGeant4Track: hit " + std::to_string(hit) + " of a track with " +
                                std::to_string(count) + " hits");
    }
    return static_cast<std::size_t>(data.trackStartIndices.at(fTrackIndex)) + hit;
}

TRestHits TRestGeant4Track::GetHits() const {
    if (!IsValid()) return TRestHits();

    const auto& data = fEvent->fEventData;
    return TRestHits(const_cast<TRestHitsData*>(&data.hitsStorage), static_cast<int>(GetHitStart()),
                     static_cast<int>(GetHitCount()));
}

int TRestGeant4Track::GetTrackID() const { return Data().trackIDs.at(fTrackIndex); }

int TRestGeant4Track::GetParentID() const { return Data().parentIDs.at(fTrackIndex); }

int TRestGeant4Track::GetParticleID() const { return Data().trackParticleIDs.at(fTrackIndex); }

int TRestGeant4Track::GetCreatorProcessID() const { return Data().trackCreatorProcessIDs.at(fTrackIndex); }

std::string TRestGeant4Track::GetParticleName() const { return fEvent->GetParticleName(GetParticleID()); }

std::string TRestGeant4Track::GetCreatorProcess() const {
    return fEvent->GetProcessName(GetCreatorProcessID());
}

double TRestGeant4Track::GetGlobalTime() const { return Data().trackGlobalTimestamps.at(fTrackIndex); }

double TRestGeant4Track::GetTimeOffset() const { return Data().trackTimeOffsets.at(fTrackIndex); }

double TRestGeant4Track::GetTimeLength() const { return Data().trackTimeLengths.at(fTrackIndex); }

double TRestGeant4Track::GetInitialKineticEnergy() const {
    return Data().trackInitialEnergies.at(fTrackIndex);
}

ROOT::Math::XYZVector TRestGeant4Track::GetInitialPosition() const {
    const auto& data = Data();
    return {data.trackInitialPositionX.at(fTrackIndex), data.trackInitialPositionY.at(fTrackIndex),
            data.trackInitialPositionZ.at(fTrackIndex)};
}

double TRestGeant4Track::GetWeight() const { return Data().trackWeights.at(fTrackIndex); }

double TRestGeant4Track::GetTotalEnergy() const { return GetHits().GetTotalEnergy(); }

double TRestGeant4Track::GetDepositedEnergy() const { return Data().trackDepositedEnergy.at(fTrackIndex); }

double TRestGeant4Track::GetLength() const { return Data().trackLengths.at(fTrackIndex); }

const TRestGeant4Metadata* TRestGeant4Track::GetGeant4Metadata() const {
    if (fEvent == nullptr) return nullptr;
    return fEvent->GetGeant4Metadata();
}

void TRestGeant4Track::SetEvent(TRestGeant4Event* event) { fEvent = event; }

int TRestGeant4Track::GetHitProcess(size_t hit) const { return Data().hitProcessID.at(HitIndex(hit)); }

int TRestGeant4Track::GetHitVolumeID(size_t hit) const { return Data().hitVolumeID.at(HitIndex(hit)); }

std::string TRestGeant4Track::GetHitVolumeName(size_t hit) const {
    const auto* metadata = GetGeant4Metadata();
    if (metadata == nullptr) {
        cout << "WARNING : TRestGeant4Track::GetHitVolumeName: no TRestGeant4Metadata, volume names unknown"
             << endl;
        return "";
    }
    return metadata->GetGeant4GeometryInfo().GetVolumeFromID(GetHitVolumeID(hit));
}

double TRestGeant4Track::GetHitKineticEnergy(size_t hit) const {
    return Data().hitKineticEnergy.at(HitIndex(hit));
}

ROOT::Math::XYZVector TRestGeant4Track::GetHitMomentumDirection(size_t hit) const {
    const auto idx = HitIndex(hit);
    const auto& data = Data();
    return {data.hitMomentumDirectionX.at(idx), data.hitMomentumDirectionY.at(idx),
            data.hitMomentumDirectionZ.at(idx)};
}

ROOT::Math::XYZVector TRestGeant4Track::GetHitPosition(size_t hit) const {
    const auto idx = HitIndex(hit);
    const auto& hits = Data().hitsStorage;
    return {hits.x.at(idx), hits.y.at(idx), hits.z.at(idx)};
}

int TRestGeant4Track::GetHitHadronicTargetIsotopeA(size_t hit) const {
    return Data().hitHadronicTargetIsotopeA.at(HitIndex(hit));
}

int TRestGeant4Track::GetHitHadronicTargetIsotopeZ(size_t hit) const {
    return Data().hitHadronicTargetIsotopeZ.at(HitIndex(hit));
}

int TRestGeant4Track::GetProcessID(const std::string& processName) const {
    const auto* metadata = GetGeant4Metadata();
    if (metadata != nullptr) {
        const auto processID = metadata->GetGeant4PhysicsInfo().GetProcessID(processName);
        if (processID >= 0) return processID;  // -1: not found (0 is a valid ID, "Init")
    }

    cout << "WARNING : The process " << processName << " was not found" << endl;
    return -1;
}

std::string TRestGeant4Track::GetProcessName(int processID) const {
    const auto* metadata = GetGeant4Metadata();
    if (metadata != nullptr) {
        const auto& processName = metadata->GetGeant4PhysicsInfo().GetProcessName(processID);
        if (!processName.empty()) return processName;
    }

    cout << "WARNING : The process " << processID << " was not found" << endl;
    return "";
}

EColor TRestGeant4Track::GetParticleColor() const {
    EColor color = kGray;

    const std::string particle = GetParticleName();
    if (particle == "e-")
        color = kRed;
    else if (particle == "e+")
        color = kBlue;
    else if (particle == "alpha")
        color = kOrange;
    else if (particle == "mu-")
        color = kViolet;
    else if (particle == "gamma")
        color = kGreen;
    else
        cout << "TRestGeant4Track::GetParticleColor. Particle NOT found! Returning gray color." << endl;

    return color;
}

size_t TRestGeant4Track::GetNumberOfHits(int volID) const {
    if (!IsValid()) return 0;
    if (volID < 0) return GetHitCount();

    size_t numberOfHits = 0;
    for (size_t i = 0; i < GetHitCount(); ++i) {
        if (GetHitVolumeID(i) == volID) ++numberOfHits;
    }
    return numberOfHits;
}

size_t TRestGeant4Track::GetNumberOfPhysicalHits(int volID) const {
    if (!IsValid()) return 0;

    const auto hits = GetHits();
    size_t numberOfHits = 0;
    for (size_t i = 0; i < GetHitCount(); ++i) {
        if (volID >= 0 && GetHitVolumeID(i) != volID) continue;
        if (hits.GetEnergy(static_cast<int>(i)) <= 0) continue;
        ++numberOfHits;
    }
    return numberOfHits;
}

double TRestGeant4Track::GetEnergyInVolume(int volID) const {
    if (!IsValid()) return 0;

    const auto hits = GetHits();
    double energy = 0;
    for (size_t i = 0; i < GetHitCount(); ++i) {
        if (GetHitVolumeID(i) == volID) energy += hits.GetEnergy(static_cast<int>(i));
    }
    return energy;
}

ROOT::Math::XYZVector TRestGeant4Track::GetMeanPositionInVolume(int volID) const {
    if (!IsValid()) return {};

    const auto hits = GetHits();
    ROOT::Math::XYZVector position;
    double totalEnergy = 0;

    for (size_t i = 0; i < GetHitCount(); ++i) {
        if (GetHitVolumeID(i) != volID) continue;

        const double energy = hits.GetEnergy(static_cast<int>(i));
        position +=
            energy * ROOT::Math::XYZVector(hits.GetX(static_cast<int>(i)), hits.GetY(static_cast<int>(i)),
                                           hits.GetZ(static_cast<int>(i)));
        totalEnergy += energy;
    }

    if (totalEnergy == 0) {
        const double nan = TMath::QuietNaN();
        return {nan, nan, nan};
    }
    return position / totalEnergy;
}

ROOT::Math::XYZVector TRestGeant4Track::GetFirstPositionInVolume(int volID) const {
    if (!IsValid()) return {};

    const auto hits = GetHits();
    for (size_t i = 0; i < GetHitCount(); ++i) {
        if (GetHitVolumeID(i) != volID) continue;
        return {hits.GetX(static_cast<int>(i)), hits.GetY(static_cast<int>(i)),
                hits.GetZ(static_cast<int>(i))};
    }
    const double nan = TMath::QuietNaN();
    return {nan, nan, nan};
}

ROOT::Math::XYZVector TRestGeant4Track::GetLastPositionInVolume(int volID) const {
    if (!IsValid()) return {};

    const auto hits = GetHits();
    for (size_t i = GetHitCount(); i > 0; --i) {
        const size_t hit = i - 1;
        if (GetHitVolumeID(hit) != volID) continue;
        return {hits.GetX(static_cast<int>(hit)), hits.GetY(static_cast<int>(hit)),
                hits.GetZ(static_cast<int>(hit))};
    }
    const double nan = TMath::QuietNaN();
    return {nan, nan, nan};
}

std::vector<int> TRestGeant4Track::GetSecondaryTrackIDs() const {
    if (!IsValid()) return {};
    const auto& data = fEvent->fEventData;
    const int start = data.trackSecondariesIndices.at(fTrackIndex);
    const int offset = data.trackSecondariesOffsets.at(fTrackIndex);

    std::vector<int> secondaries;
    if (offset <= 0) return secondaries;

    secondaries.reserve(static_cast<std::size_t>(offset));
    for (int i = 0; i < offset; ++i) {
        const std::size_t pos = static_cast<std::size_t>(start + i);
        if (pos < data.trackSecondariesIDs.size()) secondaries.push_back(data.trackSecondariesIDs[pos]);
    }
    return secondaries;
}

std::optional<TRestGeant4Track> TRestGeant4Track::GetParentTrack() const {
    if (!IsValid() || GetParentID() == 0) return std::nullopt;

    const auto& index = fEvent->TrackIndex();
    const auto it = index.find(GetParentID());
    if (it == index.end()) return std::nullopt;
    return TRestGeant4Track(fEvent, static_cast<std::size_t>(it->second));
}

std::vector<TRestGeant4Track> TRestGeant4Track::GetSecondaryTracks() const {
    std::vector<TRestGeant4Track> secondaryTracks;
    if (!IsValid()) return secondaryTracks;

    const auto& index = fEvent->TrackIndex();
    for (const int secID : GetSecondaryTrackIDs()) {
        const auto it = index.find(secID);
        if (it == index.end()) continue;
        secondaryTracks.emplace_back(fEvent, static_cast<std::size_t>(it->second));
    }
    return secondaryTracks;
}

std::string TRestGeant4Track::GetInitialVolume() const {
    const auto* metadata = GetGeant4Metadata();
    if (metadata == nullptr || GetHitCount() == 0) return "";
    return metadata->GetGeant4GeometryInfo().GetVolumeFromID(GetHitVolumeID(0));
}

std::string TRestGeant4Track::GetFinalVolume() const {
    const auto* metadata = GetGeant4Metadata();
    if (metadata == nullptr || GetHitCount() == 0) return "";
    return metadata->GetGeant4GeometryInfo().GetVolumeFromID(GetHitVolumeID(GetHitCount() - 1));
}

double TRestGeant4Track::GetEnergyInVolume(const std::string& volumeName, bool children) const {
    const auto* metadata = GetGeant4Metadata();
    if (metadata == nullptr) return 0;

    const auto volumeId = metadata->GetGeant4GeometryInfo().GetIDFromVolume(volumeName);
    if (!children) return GetEnergyInVolume(volumeId);

    double energy = 0;
    std::vector<TRestGeant4Track> tracks{*this};

    while (!tracks.empty()) {
        TRestGeant4Track track = tracks.back();
        tracks.pop_back();
        energy += track.GetEnergyInVolume(volumeId);
        for (const auto& secondaryTrack : track.GetSecondaryTracks()) tracks.push_back(secondaryTrack);
    }
    return energy;
}

std::string TRestGeant4Track::GetLastProcessName() const {
    const auto* metadata = GetGeant4Metadata();
    if (metadata == nullptr || GetHitCount() == 0) return "";
    return metadata->GetGeant4PhysicsInfo().GetProcessName(GetHitProcess(GetHitCount() - 1));
}

bool TRestGeant4Track::ContainsProcessInVolume(int processID, int volumeID) const {
    for (size_t i = 0; i < GetHitCount(); ++i) {
        if (GetHitProcess(i) != processID) continue;
        if (volumeID < 0 || GetHitVolumeID(i) == volumeID) return true;
    }
    return false;
}

double TRestGeant4Track::GetHitEnergy(size_t hit) const {
    return Data().hitsStorage.energy.at(HitIndex(hit));
}

bool TRestGeant4Track::GetHadronicOk() const {
    return fEvent != nullptr && !fEvent->fEventData.hitHadronicTargetIsotopeA.empty();
}

void TRestGeant4Track::SetHitEnergy(size_t hit, double energy) {
    const auto absoluteHit = HitIndex(hit);
    fEvent->fEventData.hitsStorage.energy.at(absoluteHit) = energy;
}

bool TRestGeant4Track::ContainsProcessInVolume(const std::string& processName, int volumeID) const {
    const auto* metadata = GetGeant4Metadata();
    if (metadata == nullptr) return false;

    const auto processID = metadata->GetGeant4PhysicsInfo().GetProcessID(processName);
    return ContainsProcessInVolume(processID, volumeID);
}

void TRestGeant4Track::PrintTrack(int maxHits) const {
    std::cout << " * TrackID: " << GetTrackID() << " - Particle: " << GetParticleName()
              << " - ParentID: " << GetParentID();

    const auto parent = GetParentTrack();
    if (parent) {
        std::cout << " - Parent particle: '" << parent->GetParticleName() << "'";
    } else {
        std::cout << " - Parent particle: 'PrimaryGenerator'";
    }

    std::cout << " - Created by '" << GetCreatorProcess() << "' in volume '" << GetInitialVolume()
              << "' with initial KE of " << REST_Units::FormatAs(GetInitialEnergy(), REST_Units::Energy)
              << " - Initial position " << REST_Units::FormatAs(GetInitialPosition(), REST_Units::Length)
              << " - Time length of " << REST_Units::FormatAs(GetTimeLength(), REST_Units::Time)
              << " and spatial length of " << REST_Units::FormatAs(GetLength(), REST_Units::Length)
              << std::endl;

    std::cout << "   Initial position " << REST_Units::FormatAs(GetInitialPosition(), REST_Units::Length)
              << " at time " << REST_Units::FormatAs(GetGlobalTime(), REST_Units::Time) << " - Time offset "
              << REST_Units::FormatAs(GetTimeOffset(), REST_Units::Time) << " - Time length of "
              << REST_Units::FormatAs(GetTimeLength(), REST_Units::Time) << " and spatial length of "
              << REST_Units::FormatAs(GetLength(), REST_Units::Length) << std::endl;

    const auto hits = GetHits();
    const int nHits = static_cast<int>(hits.GetNumberOfHits());
    if (maxHits < 0) maxHits = nHits;
    const int nToPrint = std::min(nHits, maxHits);

    std::cout << "- Number of hits to print: " << nToPrint << "/" << nHits << std::endl;

    for (int i = 0; i < nToPrint; ++i) {
        ROOT::Math::XYZVector hitPos(hits.GetX(i), hits.GetY(i), hits.GetZ(i));

        std::cout << "      - Hit " << i
                  << " - Energy: " << REST_Units::FormatAs(hits.GetEnergy(i), REST_Units::Energy)
                  << " - Process: " << GetProcessName(GetHitProcess(i))
                  << " - Volume: " << GetHitVolumeName(i)
                  << " - Position: " << REST_Units::FormatAs(hitPos, REST_Units::Length)
                  << " - Time: " << REST_Units::FormatAs(hits.GetTime(i), REST_Units::Time) << std::endl;
    }
}

void TRestGeant4Track::PrintTrackFilterVolumes(const std::set<std::string>& volumeNames) const {
    const auto* metadata = GetGeant4Metadata();
    if (metadata == nullptr) return;

    bool printTrack = false;
    for (size_t i = 0; i < GetHitCount(); ++i) {
        std::string volumeName = metadata->GetGeant4GeometryInfo().GetVolumeFromID(GetHitVolumeID(i));
        if (volumeNames.find(volumeName) != volumeNames.end()) {
            printTrack = true;
            break;
        }
    }

    if (printTrack) PrintTrack();
}
