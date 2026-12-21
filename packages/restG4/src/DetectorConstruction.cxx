
#include "DetectorConstruction.h"

#include <SensitiveDetector.h>
#include <TGeoManager.h>
#include <TRestGDMLParser.h>
#include <TRestGeant4GeometryInfo.h>
#include <TRestGeant4Metadata.h>

#include <G4AutoDelete.hh>
#include <G4Exception.hh>
#include <G4FieldManager.hh>
#include <G4GDMLParser.hh>
#include <G4Isotope.hh>
#include <G4LogicalVolumeStore.hh>
#include <G4Material.hh>
#include <G4SDManager.hh>
#include <G4SystemOfUnits.hh>
#include <G4TransportationManager.hh>
#include <G4UniformMagField.hh>
#include <G4UserLimits.hh>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>

#include "SimulationManager.h"

using namespace std;

DetectorConstruction::DetectorConstruction(SimulationManager* simulationManager)
    : fSimulationManager(simulationManager) {
    G4cout << "Detector Construction" << G4endl;
    fGdmlParser = new G4GDMLParser();
}

DetectorConstruction::~DetectorConstruction() { delete fGdmlParser; }

namespace {

/// The placement in the world (rotation and translation, world = rotation * local + translation) of
/// `target`, walking the Geant4 volume tree below `mother`, placed by `motherRotation` and
/// `motherTranslation`
bool FindWorldPlacement(const G4VPhysicalVolume* mother, const G4VPhysicalVolume* target,
                        const G4RotationMatrix& motherRotation, const G4ThreeVector& motherTranslation,
                        G4RotationMatrix& rotation, G4ThreeVector& translation) {
    if (mother == target) {
        rotation = motherRotation;
        translation = motherTranslation;
        return true;
    }
    const auto* logicalVolume = mother->GetLogicalVolume();
    for (size_t i = 0; i < logicalVolume->GetNoDaughters(); i++) {
        const auto* daughter = logicalVolume->GetDaughter(i);
        const G4RotationMatrix daughterRotation = motherRotation * daughter->GetObjectRotationValue();
        const G4ThreeVector daughterTranslation =
            motherRotation * daughter->GetObjectTranslation() + motherTranslation;
        if (FindWorldPlacement(daughter, target, daughterRotation, daughterTranslation, rotation,
                               translation)) {
            return true;
        }
    }
    return false;
}

}  // namespace

G4VPhysicalVolume* DetectorConstruction::Construct() {
    TRestGeant4Metadata* restG4Metadata = fSimulationManager->GetRestMetadata();

    cout << "Isotope table " << endl;
    cout << *(G4Isotope::GetIsotopeTable()) << endl;

    G4cout << "Producing geometry" << G4endl;

    // Reading the geometry: the GDML with its entities and the parameters of the configuration resolved
    // (TRestGDMLParser::Resolve), in a temporary file
    const std::string gdmlFile = restG4Metadata->GetGdmlFilename();
    G4cout << "gdmlToRead: " << gdmlFile << G4endl;
    const std::string resolvedGdml = TRestGDMLParser::WriteResolved(gdmlFile);
    fGdmlParser->Read(resolvedGdml, false);
    filesystem::remove(resolvedGdml);
    G4VPhysicalVolume* worldVolume = fGdmlParser->GetWorldVolume();

    if (worldVolume == nullptr) {
        throw runtime_error("Geant4 could not read the world volume from: " + gdmlFile);
    }

    // The cosmic generator sphere, if no radius is given, circumscribes the world: the box around the world
    // solid centred at the origin (the world itself for a box world, a box around a tube or a sphere)
    G4ThreeVector worldMin, worldMax;
    worldVolume->GetLogicalVolume()->GetSolid()->BoundingLimits(worldMin, worldMax);
    const G4ThreeVector worldHalfSize = {std::max(-worldMin.x(), worldMax.x()),
                                         std::max(-worldMin.y(), worldMax.y()),
                                         std::max(-worldMin.z(), worldMax.z())};
    restG4Metadata->GetGeant4PrimaryGeneratorInfo().SetCosmicRadius(worldHalfSize.mag());

    // The cry generator: as the cosmic one, only the particles crossing the world, from where they enter it
    // (the CRY square can be larger than the world)
    restG4Metadata->GetGeant4PrimaryGeneratorInfo().SetCRYWorld(
        {worldHalfSize.x(), worldHalfSize.y(), worldHalfSize.z()});

    // The TGeo geometry of the GDML and the volume maps from the Geant4 world
    restG4Metadata->fGeant4GeometryInfo.LoadGeometryFromGdml(gdmlFile);
    PopulateGeometryInfo(restG4Metadata->fGeant4GeometryInfo, worldVolume);
    restG4Metadata->SyncActiveVolumesFromMetadata();
    restG4Metadata->PrintMetadata();  // now we have detector info

    const auto& geometryInfo = restG4Metadata->GetGeant4GeometryInfo();
    geometryInfo.Print();

    // do some checks
    {
        // Check all physical volume names are unique
        G4PhysicalVolumeStore* physicalVolumeStore = G4PhysicalVolumeStore::GetInstance();
        set<string> physicalVolumeNames;
        vector<G4VPhysicalVolume*>::const_iterator physicalVolume;
        for (physicalVolume = physicalVolumeStore->begin(); physicalVolume != physicalVolumeStore->end();
             physicalVolume++) {
            auto name = (*physicalVolume)->GetName();
            if (physicalVolumeNames.count(name)) {
                throw runtime_error("physical volume name " + name +
                                    " is not unique. Please double check your geometry files. Be mindful of "
                                    "especial characters such as '0x'");
            }
            physicalVolumeNames.insert(name);
        }

        // Check all logical volume names are unique
        G4LogicalVolumeStore* logicalVolumeStore = G4LogicalVolumeStore::GetInstance();
        set<string> logicalVolumeNames;
        vector<G4LogicalVolume*>::const_iterator logicalVolume;
        for (logicalVolume = logicalVolumeStore->begin(); logicalVolume != logicalVolumeStore->end();
             logicalVolume++) {
            auto name = (*logicalVolume)->GetName();
            if (logicalVolumeNames.count(name)) {
                throw runtime_error("logical volume name " + name +
                                    " is not unique. Please double check your geometry files. Be mindful of "
                                    "especial characters such as '0x'");
            }
            logicalVolumeNames.insert(name);
        }
    }

    auto sensitiveVolumes = restG4Metadata->GetSensitiveVolumes();
    for (const auto& sensitiveVolume : sensitiveVolumes) {
        G4VPhysicalVolume* sensitivePhysicalVolume = GetPhysicalVolume(sensitiveVolume);
        if (sensitivePhysicalVolume == nullptr) {
            // sensitive volume was not found, perhaps the user specified a logical volume
            throw runtime_error("Sensitive volume '" + sensitiveVolume + "' not found");
        } else {
            G4LogicalVolume* volume = sensitivePhysicalVolume->GetLogicalVolume();
            G4Material* material = volume->GetMaterial();
            G4cout << "Sensitive volume " << sensitiveVolume << " properties:" << G4endl;
            G4cout << "\t- Material: " << material->GetName() << G4endl;
            G4cout << "\t- Temperature: " << material->GetTemperature() << " K" << G4endl;
            G4cout << "\t- Density: " << material->GetDensity() / (g / cm3) << " g/cm3" << G4endl;
        }
    }

    auto& primaryGeneratorInfo = restG4Metadata->GetGeant4PrimaryGeneratorInfo();
    primaryGeneratorInfo.Print();
    if (primaryGeneratorInfo.IsGdml()) {
        // The generator volume: a physical volume or a logical one with a single physical volume, with
        // the Geant4 names (inside an assembly they differ from the GDML/TGeo ones)
        const auto generatorName = primaryGeneratorInfo.GetGdmlVolume();
        auto* volumeStore = G4PhysicalVolumeStore::GetInstance();
        G4VPhysicalVolume* gdmlPhysicalVolume = volumeStore->GetVolume(generatorName, false);
        if (gdmlPhysicalVolume == nullptr) {
            const auto physicalVolumes = geometryInfo.GetAllPhysicalVolumesFromLogical(generatorName);
            if (physicalVolumes.size() == 1) {
                gdmlPhysicalVolume = volumeStore->GetVolume(physicalVolumes[0], false);
                cout << "Generator volume '" << generatorName
                     << "' is the logical volume of the physical volume '" << physicalVolumes[0] << "'"
                     << endl;
            } else if (physicalVolumes.size() > 1) {
                throw runtime_error("The generator logical volume '" + generatorName + "' has " +
                                    to_string(physicalVolumes.size()) +
                                    " physical volumes, give one of them");
            }
        }
        // Last, an alternative (REST) name of a physical volume
        if (gdmlPhysicalVolume == nullptr) gdmlPhysicalVolume = GetPhysicalVolume(generatorName);
        if (gdmlPhysicalVolume == nullptr) {
            throw runtime_error("The generator volume '" + generatorName + "' was not found in the geometry");
        }

        // Placement in world coordinates, from the Geant4 volume tree (valid for nested volumes and
        // assemblies, whose physical volumes are not in the TGeo geometry with the Geant4 names)
        G4RotationMatrix rotation;
        G4ThreeVector translation;
        if (!FindWorldPlacement(worldVolume, gdmlPhysicalVolume, G4RotationMatrix(), G4ThreeVector(),
                                rotation, translation)) {
            throw runtime_error("The generator volume '" + generatorName + "' is not placed in the world");
        }
        fGeneratorTranslation = translation;
        fGeneratorRotation = rotation;
        G4ThreeVector axis(0, 0, 1);
        double angle = 0;
        rotation.getAngleAxis(angle, axis);
        // Without rotation the axis can be zero
        if (angle == 0 || axis.mag() == 0) {
            axis.set(0, 0, 1);
            angle = 0;
        }
        primaryGeneratorInfo.SetGdmlPlacement({translation.x(), translation.y(), translation.z()},
                                              {axis.x(), axis.y(), axis.z()}, angle);

        fGeneratorSolid = gdmlPhysicalVolume->GetLogicalVolume()->GetSolid();
        fGeneratorLogicalVolume = gdmlPhysicalVolume->GetLogicalVolume();

        // Bounding box of the solid (local coordinates) to sample the volume, with a small margin
        G4ThreeVector boxMin, boxMax;
        fGeneratorSolid->BoundingLimits(boxMin, boxMax);
        const G4ThreeVector margin = 0.01 * (boxMax - boxMin);
        boxMin -= margin;
        boxMax += margin;
        fBoundBoxXMin = boxMin.x();
        fBoundBoxYMin = boxMin.y();
        fBoundBoxZMin = boxMin.z();
        fBoundBoxXMax = boxMax.x();
        fBoundBoxYMax = boxMax.y();
        fBoundBoxZMax = boxMax.z();
    }

    // The volumes of each maxStepSize, written once per value (a geometry may have hundreds of copies)
    map<double, pair<size_t, string>> stepVolumes;
    for (unsigned int id = 0; id < restG4Metadata->GetNumberOfActiveVolumes(); id++) {
        auto activeVolumeName = restG4Metadata->GetActiveVolumeName(id);
        G4VPhysicalVolume* physicalVolume = GetPhysicalVolume((G4String)activeVolumeName);
        if (physicalVolume != nullptr) {
            G4LogicalVolume* logicalVolume = physicalVolume->GetLogicalVolume();
            const double maxStepSize = restG4Metadata->GetMaxStepSize(activeVolumeName);
            if (maxStepSize > 0) {
                logicalVolume->SetUserLimits(new G4UserLimits(maxStepSize * mm));
                auto& volumes = stepVolumes[maxStepSize];
                if (volumes.first++ == 0) volumes.second = activeVolumeName;
            }
        } else {
            throw runtime_error("Active volume '" + activeVolumeName + "' is not defined in the geometry");
        }
    }
    for (const auto& [maxStepSize, volumes] : stepVolumes) {
        RESTInfo << "Setting maxStepSize of " << maxStepSize << " mm for " << volumes.first
                 << (volumes.first == 1 ? " volume ('" : " volumes (e.g. '") << volumes.second << "')"
                 << RESTendl;
    }

    for (const auto& killVolumeName : restG4Metadata->GetKillVolumes()) {
        if (GetPhysicalVolume((G4String)killVolumeName) == nullptr) {
            throw runtime_error("Kill volume '" + killVolumeName + "' is not defined in the geometry");
        }
    }

    // Resolve Geant4-mangled physical volume names (e.g. assembly imprints such as
    // "av_1_impr_1_gasVolume_pv_0") as aliases of the user-declared active/sensitive
    // volume names, so runtime lookups by physical name succeed directly.
    {
        G4PhysicalVolumeStore* physicalVolumeStore = G4PhysicalVolumeStore::GetInstance();
        for (auto* physicalVolume : *physicalVolumeStore) {
            if (!physicalVolume || !physicalVolume->GetLogicalVolume()) continue;
            const std::string logicalName = physicalVolume->GetLogicalVolume()->GetName();
            const std::string physicalName = physicalVolume->GetName();
            restG4Metadata->RegisterVolumeAlias(logicalName, physicalName);
        }
    }

    return worldVolume;
}

G4VPhysicalVolume* DetectorConstruction::GetPhysicalVolume(const G4String& physicalVolumeName) const {
    G4PhysicalVolumeStore* physicalVolumeStore = G4PhysicalVolumeStore::GetInstance();
    TRestGeant4Metadata* restG4Metadata = fSimulationManager->GetRestMetadata();
    const auto& geometryInfo = restG4Metadata->GetGeant4GeometryInfo();

    std::string geant4PhysicalName =
        geometryInfo.GetGeant4PhysicalNameFromAlternativeName(physicalVolumeName);

    for (auto* physicalVolume : *physicalVolumeStore) {
        if (physicalVolume && physicalVolume->GetName() == geant4PhysicalName) {
            return physicalVolume;
        }
    }

    for (auto* physicalVolume : *physicalVolumeStore) {
        if (physicalVolume && physicalVolume->GetName() == physicalVolumeName) {
            return physicalVolume;
        }
    }

    return nullptr;
}

void DetectorConstruction::ConstructSDandField() {
    const TRestGeant4Metadata& metadata = *fSimulationManager->GetRestMetadata();

    set<G4LogicalVolume*> logicalVolumesSelected;
    for (const auto& userSensitiveVolume : metadata.GetSensitiveVolumes()) {
        // Each sensitive detector declaration in the configuration should correspond to at least one logical
        // volume
        G4LogicalVolume* logicalVolume;
        // Check if user selected a Geant4 physical volume by name
        G4VPhysicalVolume* physicalVolume =
            G4PhysicalVolumeStore::GetInstance()->GetVolume(userSensitiveVolume, false);
        if (physicalVolume == nullptr) {
            const G4String geant4VolumeName =
                metadata.GetGeant4GeometryInfo().GetGeant4PhysicalNameFromAlternativeName(
                    userSensitiveVolume);
            // Check if user selected a Geant4 physical volume by REST name (only relevant for assemblies)
            physicalVolume = G4PhysicalVolumeStore::GetInstance()->GetVolume(geant4VolumeName, false);
        }
        if (physicalVolume == nullptr) {
            // Check if user selected a Geant4 logical volume by name
            logicalVolume = G4LogicalVolumeStore::GetInstance()->GetVolume(userSensitiveVolume, false);
        } else {
            // Sensitive detector already found
            logicalVolume = physicalVolume->GetLogicalVolume();
        }
        if (logicalVolume != nullptr) {
            logicalVolumesSelected.insert(logicalVolume);
        } else {
            // Check if the user string matches a logical volume by expanding the input as a regex
            // This can have multiple hits
            const auto logicalVolumesMatchingExpression =
                metadata.GetGeant4GeometryInfo().GetAllLogicalVolumesMatchingExpression(userSensitiveVolume);
            if (logicalVolumesMatchingExpression.empty()) {
                // Checked by Construct (master thread); here, in a worker thread, no exception can reach main
                G4Exception(
                    "DetectorConstruction::ConstructSDandField", "REST_G4_SENSITIVE_VOLUME", FatalException,
                    ("could not find matching logical volume(s) for '" + userSensitiveVolume + "'").c_str());
            } else {
                for (const auto& logicalVolumeName : logicalVolumesMatchingExpression) {
                    logicalVolumesSelected.insert(
                        G4LogicalVolumeStore::GetInstance()->GetVolume(logicalVolumeName, false));
                }
            }
        }
    }

    G4SDManager* SDManager = G4SDManager::GetSDMpointer();

    for (G4LogicalVolume* logicalVolume : logicalVolumesSelected) {
        auto name = logicalVolume->GetName();
        G4VSensitiveDetector* sensitiveDetector = new SensitiveDetector(fSimulationManager, name);
        SDManager->AddNewDetector(sensitiveDetector);
        logicalVolume->SetSensitiveDetector(sensitiveDetector);
    }

    // The uniform magnetic field of the world, in every thread (the field manager is thread local:
    // ConstructSDandField runs in each worker, Construct only in the master), and only when it is not zero
    // (a zero field would send every charged step through G4PropagatorInField)
    const auto field = metadata.GetMagneticField();
    if (field.R() > 0) {
        auto* magneticField =
            new G4UniformMagField(G4ThreeVector(field.X() * tesla, field.Y() * tesla, field.Z() * tesla));
        G4AutoDelete::Register(magneticField);
        G4FieldManager* fieldManager = G4TransportationManager::GetTransportationManager()->GetFieldManager();
        fieldManager->SetDetectorField(magneticField);
        fieldManager->CreateChordFinder(magneticField);
    }
}

bool DetectorConstruction::IsPointInsideAnyDaughterVolume(const G4LogicalVolume* logVol,
                                                          const G4ThreeVector& point) const {
    if (!logVol) {
        G4cout << "DetectorConstruction::IsPointInsideAnyDaughterVolume : logVol is nullptr" << G4endl;
        return false;
    }

    for (size_t i = 0; i < logVol->GetNoDaughters(); ++i) {
        G4VPhysicalVolume* daughter = logVol->GetDaughter(i);
        G4LogicalVolume* daughterLogVol = daughter->GetLogicalVolume();
        G4VSolid* daughterSolid = daughterLogVol->GetSolid();

        // localPoint will be the point in the daughter volume reference system
        // which is the one used by the solid to determine if the point is inside or not
        // GetRotation is the frame rotation (the inverse of the object one), which takes the point from
        // the mother frame to the daughter one
        G4ThreeVector localPoint = point - daughter->GetTranslation();
        if (daughter->GetRotation()) {
            localPoint = (*daughter->GetRotation()) * localPoint;
        }

        if (daughterSolid->Inside(localPoint) == kInside) {
            return true;
        }
    }
    return false;
}

void DetectorConstruction::PopulateGeometryInfo(TRestGeant4GeometryInfo& info,
                                                const G4VPhysicalVolume* world) {
    info.fVolumeNameMap.clear();
    info.fVolumeNameReverseMap.clear();
    info.fG4ToAltNames.clear();
    info.fAltToG4Name.clear();

    if (!world) return;

    if (!info.fGeoManager && gGeoManager != nullptr) {
        info.fGeoManager = gGeoManager;
    }
    if (info.fGeoManager && info.fGeoManager->GetTopVolume()) {
        info.fIsAssembly = info.fGeoManager->GetTopVolume()->IsAssembly();
    }

    size_t index = 0;
    std::function<void(const G4VPhysicalVolume*)> processVolumeRecursively =
        [&](const G4VPhysicalVolume* volume) {
            if (!volume) return;

            G4LogicalVolume* logVol = volume->GetLogicalVolume();
            if (logVol) {
                for (size_t i = 0; i < logVol->GetNoDaughters(); ++i) {
                    processVolumeRecursively(logVol->GetDaughter(i));
                }
            }

            std::string physName = volume->GetName();
            if (logVol) {
                std::string logName = logVol->GetName();
                info.fG4ToAltNames[physName].insert(logName);
                info.fAltToG4Name[logName] = physName;
            }

            info.InsertVolumeName(static_cast<int>(index), physName);
            ++index;
        };

    processVolumeRecursively(world);
}
