#include "TRestDetectorReadout.h"

#include <TClass.h>
#include <TGeoBBox.h>
#include <TGeoBoolNode.h>
#include <TGeoCompositeShape.h>
#include <TGeoManager.h>
#include <TGeoMatrix.h>
#include <TGeoMedium.h>
#include <TGeoNode.h>
#include <TGeoOverlap.h>
#include <TGeoScaledShape.h>
#include <TGeoStateInfo.h>
#include <TGeoVolume.h>
#include <TGeoVoxelFinder.h>

#include <algorithm>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>

#include "TDirectory.h"
#include "TFile.h"
#include "TList.h"
#include "TObjString.h"
#include "TRestConstants.h"
#include "TRestTools.h"

using namespace TRestConstants;

namespace {
/// Layout in the ROOT file: Readouts/<geometry>/Geometry and Readouts/<geometry>/Decodings/<decoding>
const char* kReadoutsDir = "Readouts";
const char* kGeometryKey = "Geometry";
const char* kDecodingsDir = "Decodings";

/// \brief Returns parent/name, or nullptr if missing.
TDirectory* GetSubDirectory(TDirectory* parent, const char* name) {
    return parent ? parent->GetDirectory(name) : nullptr;
}

/// \brief Returns parent/name, creating it if missing.
TDirectory* GetOrMakeSubDirectory(TDirectory* parent, const char* name) {
    if (!parent) return nullptr;
    TDirectory* dir = parent->GetDirectory(name);
    return dir ? dir : parent->mkdir(name);
}
}  // namespace

static const bool TRestDetectorReadout_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestDetectorReadout>("decodingFile", &TRestDetectorReadout::fDecodingFile);
    reg.RegisterField<TRestDetectorReadout>("decodings", &TRestDetectorReadout::fDecodings);
    reg.RegisterField<TRestDetectorReadout>("volumeToPhysicalIDMap",
                                            &TRestDetectorReadout::fPathToPhysicalIDMap);
    return true;
}();

/// \brief Constructs a generic readout metadata object with default name.
TRestDetectorReadout::TRestDetectorReadout() : TRestMetadata() { fName = "TRestDetectorReadout"; }

TRestDetectorReadout::TRestDetectorReadout(const std::string& instanceName, const YAML::Node& node)
    : TRestMetadata(instanceName, node) {
    LoadConfig();
}

TRestDetectorReadout::TRestDetectorReadout(const std::string& fileName, const std::string& sectionName)
    : TRestMetadata(fileName, sectionName) {
    LoadConfig();
}

TRestDetectorReadout::GeometryLock::GeometryLock(TGeoManager* geometry)
    : fLock(TRestTools::GetGeometryMutex()), fPrevious(gGeoManager) {
    gGeoManager = geometry;
}

TRestDetectorReadout::GeometryLock::~GeometryLock() { gGeoManager = fPrevious; }

/// \brief Destructor: deletes its geometry (ReleaseGeometry).
TRestDetectorReadout::~TRestDetectorReadout() { ReleaseGeometry(); }

/// \brief Deletes the geometry of the readout (TRestTools::DeleteGeometry, which keeps gGeoManager if it is
/// another one). If a view was drawn (ViewReadoutGeometry, ViewActiveEvent), the view geometry uses the
/// shapes and media of the readout geometry and may still be displayed (e.g. after the macro that drew it
/// ends), so neither is deleted (they are left to ROOT).
void TRestDetectorReadout::ReleaseGeometry() {
    if (!fViewGeo) TRestTools::DeleteGeometry(fGeoManager);
    fGeoManager = nullptr;
    fViewGeo = nullptr;
    fLocateChecked.store(nullptr, std::memory_order_release);
    ClearGeometryCaches();
}

void TRestDetectorReadout::ClearGeometryCaches() {
    fChannelPositionsOf.store(nullptr, std::memory_order_release);
    fChannelPositions.clear();
}

/// \brief Reads the readout parameters from YAML. The decoding file is only read by BuildGeometry: a
/// readout imported from a ROOT file takes the decoding stored there.
void TRestDetectorReadout::LoadConfig() {
    UpdateParamsFromYAML<TRestDetectorReadout>(fNode);

    // Sync resolved parameters to the node
    UpdateYAMLFromParams<TRestDetectorReadout>(fNode);
}

void TRestDetectorReadout::InitializeReadout() {
    ReleaseGeometry();
    gGeoManager = nullptr;  // the constructor must not delete the geometry of another readout
    fGeoManager = new TGeoManager(fName.c_str(), fName.c_str());
    TGeoManager::SetVerboseLevel(0);

    TGeoVolume* top = fGeoManager->MakeVolumeAssembly("READOUT_TOP");
    fGeoManager->SetTopVolume(top);
}

/// \brief Parses decoding text with `daqChannel physicalID` rows (legacy order).
/// \param text Multiline decoding text.
/// \param decodingMap Output map receiving parsed values.
/// Malformed rows (not two integers) and repeated physical IDs (the last row is kept) give a warning.
/// \return `true` when at least one valid row is parsed.
static bool ParseDecodingString(const std::string& text, std::map<int, int>& decodingMap) {
    std::stringstream stream(text);
    std::string line;
    int linesParsed = 0;

    while (std::getline(stream, line)) {
        if (line.empty()) continue;

        // Blank lines and comments, also with tabs or a carriage return (files written on Windows)
        size_t firstChar = line.find_first_not_of(" \t\r");
        if (firstChar == std::string::npos || line[firstChar] == '#') continue;

        // As legacy decoding files: first column DAQ channel, second readout (physical) channel. A
        // negative physical ID marks an unconnected DAQ channel and is skipped
        std::stringstream ss(line);
        int daqID = -1;
        int physicalID = -1;
        if (ss >> daqID >> physicalID) {
            if (physicalID >= 0) {
                const auto [it, inserted] = decodingMap.emplace(physicalID, daqID);
                if (!inserted) {
                    RESTWarning << "Decoding: physical ID " << physicalID << " repeated (DAQ channels "
                                << it->second << " and " << daqID << "), DAQ channel " << daqID << " kept"
                                << RESTendl;
                    it->second = daqID;
                }
            }
            linesParsed++;
        } else {
            RESTWarning
                << "Decoding: malformed line skipped (two integers, daqChannel physicalID, expected): '"
                << line << "'" << RESTendl;
        }
    }

    return (linesParsed > 0);
}

/// \brief Decoding text (`daqChannel physicalID` rows) of a decoding map.
static std::string DecodingToString(const std::map<int, int>& decodingMap) {
    std::stringstream ss;
    ss << "# daqChannel\tphysicalID\n";
    for (const auto& [physicalID, daqID] : decodingMap) ss << daqID << "\t" << physicalID << "\n";
    return ss.str();
}

/// \brief Reads and parses a decoding file; false (with an error) if it cannot be read or parsed.
static bool ReadDecodingFile(const std::string& fileName, std::map<int, int>& decodingMap) {
    std::ifstream file(fileName);
    if (!file.is_open()) {
        RESTError << "Decoding: cannot open the decoding file " << fileName << RESTendl;
        return false;
    }
    std::stringstream buffer;
    buffer << file.rdbuf();
    if (!ParseDecodingString(buffer.str(), decodingMap)) {
        RESTError << "Decoding: no valid row in " << fileName << RESTendl;
        return false;
    }
    return true;
}

/// \brief Writes a decoding text in Readouts/<geometryName>/Decodings/<decodingName> (replacing it).
static bool WriteDecodingText(TFile* file, const std::string& geometryName, const std::string& decodingName,
                              const std::string& text) {
    TDirectory* readoutDir =
        GetOrMakeSubDirectory(GetOrMakeSubDirectory(file, kReadoutsDir), geometryName.c_str());
    TDirectory* decodings = GetOrMakeSubDirectory(readoutDir, kDecodingsDir);
    if (!decodings) return false;
    decodings->cd();
    TObjString object(text.c_str());
    object.Write(decodingName.c_str(), TObject::kOverwrite);
    file->cd();
    return true;
}

void TRestDetectorReadout::ViewReadoutGeometry(const std::string& option) const {
    std::vector<ViewItem> items;
    GetViewItems(items);
    if (items.empty()) {
        RESTError << "Nothing to draw for readout " << GetName() << RESTendl;
        return;
    }
    DrawViewItems(items, fViewGeo, option);
}

void TRestDetectorReadout::ViewActiveEvent(const std::vector<int>& activeChannels) const {
    std::vector<ViewItem> items;
    GetViewItems(items, activeChannels);
    if (items.empty()) {
        RESTError << "Nothing to draw for readout " << GetName() << RESTendl;
        return;
    }
    DrawViewItems(items, fViewGeo);
}

void TRestDetectorReadout::GetViewItems(std::vector<ViewItem>& items,
                                        const std::vector<int>& activeChannels) const {
    if (!fGeoManager) return;

    const std::set<int> activeDAQ(activeChannels.begin(), activeChannels.end());
    std::set<int> activeIDs;
    for (const auto& [physID, daqID] : fPhysicalToDAQMap)
        if (activeDAQ.count(daqID)) activeIDs.insert(physID);

    CollectViewItems(activeIDs, items);
}

void TRestDetectorReadout::CollectViewItems(const std::set<int>& activeIDs,
                                            std::vector<ViewItem>& items) const {
    const bool usePathNavigation = !fPathToPhysicalIDMap.empty();
    const GeometryLock lock(fGeoManager);

    auto add = [&](TGeoNode* n, const TGeoMatrix* m, int physID) {
        if (!n || !m || !n->GetVolume() || !n->GetVolume()->GetShape()) return;
        if (n->GetVolume()->IsAssembly()) return;

        TGeoVolume* vol = n->GetVolume();
        const bool active = activeIDs.count(physID) > 0;

        ViewItem item;
        item.shape = vol->GetShape();
        item.medium = vol->GetMedium();
        item.matrix = std::make_unique<TGeoHMatrix>(*m);
        item.color = active ? static_cast<Color_t>(kRed) : vol->GetLineColor();
        item.transparency = active ? 0 : vol->GetTransparency();
        item.name = n->GetName();
        item.physicalID = physID;
        items.push_back(std::move(item));
    };

    if (usePathNavigation) {
        for (const auto& [path, physID] : fPathToPhysicalIDMap) {
            if (!fGeoManager->cd(path.c_str())) continue;
            add(fGeoManager->GetCurrentNode(), fGeoManager->GetCurrentMatrix(), physID);
        }
    } else {
        TGeoIterator it(fGeoManager->GetTopVolume());
        while (TGeoNode* node = it()) {
            add(node, it.GetCurrentMatrix(), static_cast<int>(node->GetUniqueID()));
        }
    }
}

void TRestDetectorReadout::DrawViewItems(std::vector<ViewItem>& items, TGeoManager*& viewGeo,
                                         const std::string& option) {
    if (items.empty()) return;

    TGeoMedium* topMedium = nullptr;
    for (const auto& item : items)
        if (item.medium) {
            topMedium = item.medium;
            break;
        }
    if (!topMedium) return;

    double half = 0.0;
    for (const auto& item : items) {
        auto* bbox = dynamic_cast<TGeoBBox*>(item.shape);
        if (!bbox) continue;
        const double* org = bbox->GetOrigin();
        for (int sx = -1; sx <= 1; sx += 2)
            for (int sy = -1; sy <= 1; sy += 2)
                for (int sz = -1; sz <= 1; sz += 2) {
                    double local[3] = {org[0] + sx * bbox->GetDX(), org[1] + sy * bbox->GetDY(),
                                       org[2] + sz * bbox->GetDZ()};
                    double global[3];
                    item.matrix->LocalToMaster(local, global);
                    half = std::max<double>(
                        {half, std::abs(global[0]), std::abs(global[1]), std::abs(global[2])});
                }
    }
    half = (half > 0.0) ? 1.1 * half : 1.e5;

    TGeoManager* prevGeo = gGeoManager;
    if (viewGeo) {
        if (prevGeo == viewGeo) prevGeo = nullptr;
        TRestTools::DeleteGeometry(viewGeo);
        viewGeo = nullptr;
    }

    gGeoManager = nullptr;  // the constructor would delete the existing global geometry
    viewGeo = new TGeoManager("activeEventView", "Active event view");

    TGeoVolume* top = viewGeo->MakeBox("TOP", topMedium, half, half, half);
    viewGeo->SetTopVolume(top);

    // Items are grouped in assemblies: a single volume with too many daughters (~1e5) overflows the
    // int buffer size computed in TGeoVoxelFinder::SortAll, corrupting the heap at CloseGeometry
    const int kItemsPerGroup = 1000;
    TGeoVolumeAssembly* group = nullptr;
    int i = 0;
    for (auto& item : items) {
        if (i % kItemsPerGroup == 0) {
            group = new TGeoVolumeAssembly(Form("VIEW_GROUP_%d", i / kItemsPerGroup));
            top->AddNode(group, i / kItemsPerGroup);
        }
        TGeoMedium* med = item.medium ? item.medium : topMedium;
        auto* copy = new TGeoVolume(Form("%s_v%d", item.name.c_str(), i), item.shape, med);
        copy->SetLineColor(item.color);
        copy->SetVisibility(kTRUE);
        group->AddNode(copy, i++, item.matrix.release());
    }

    viewGeo->CloseGeometry();
    viewGeo->SetVisLevel(2);
    viewGeo->SetVisOption(0);
    top->SetVisibility(kFALSE);
    top->VisibleDaughters(kTRUE);
    top->Draw(option.c_str());

    gGeoManager = prevGeo;
}

ROOT::Math::XYZVector TRestDetectorReadout::GetPositionFromChannel(int daqID) const {
    const ROOT::Math::XYZVector nan(REST_nan, REST_nan, REST_nan);
    if (!fGeoManager) return nan;

    const int targetPhysicalID = GetPhysicalID(daqID);
    if (targetPhysicalID < 0) return nan;

    // Computed once per geometry with the lock (DET-12), then only read: it was searched (or the whole
    // geometry walked) under the lock for each call, e.g. each signal of SignalToHits
    if (fChannelPositionsOf.load(std::memory_order_acquire) != fGeoManager) {
        const GeometryLock lock(fGeoManager);
        if (fChannelPositionsOf.load(std::memory_order_acquire) != fGeoManager) {
            fChannelPositions.clear();
            const double localOrigin[] = {0.0, 0.0, 0.0};
            double global[] = {0.0, 0.0, 0.0};
            if (!fPathToPhysicalIDMap.empty()) {
                // The first path of each physical ID (in the order of the map), as the search it replaces
                std::set<int> searched;
                for (const auto& [path, physicalID] : fPathToPhysicalIDMap) {
                    if (!searched.insert(physicalID).second) continue;
                    if (!fGeoManager->cd(path.c_str())) continue;
                    const TGeoMatrix* matrix = fGeoManager->GetCurrentMatrix();
                    if (!matrix) continue;
                    matrix->LocalToMaster(localOrigin, global);
                    fChannelPositions[physicalID] = {global[0], global[1], global[2]};
                }
            } else {
                // The first node of each unique ID in the walk of the geometry
                TGeoIterator it(fGeoManager->GetTopVolume());
                while (const TGeoNode* node = it()) {
                    const TGeoMatrix* matrix = it.GetCurrentMatrix();
                    if (!matrix) continue;
                    const int physicalID = static_cast<int>(node->GetUniqueID());
                    if (fChannelPositions.count(physicalID) > 0) continue;
                    matrix->LocalToMaster(localOrigin, global);
                    fChannelPositions[physicalID] = {global[0], global[1], global[2]};
                }
            }
            fChannelPositionsOf.store(fGeoManager, std::memory_order_release);
        }
    }

    const auto found = fChannelPositions.find(targetPhysicalID);
    return found == fChannelPositions.end() ? nan : found->second;
}

std::pair<ROOT::Math::XYZVector, ROOT::Math::XYZVector> TRestDetectorReadout::GetChannelsBoundingBox() const {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    double minimum[3] = {inf, inf, inf}, maximum[3] = {-inf, -inf, -inf};
    bool found = false;
    // The corners of the bounding box of the volume of a channel in the global frame
    auto add = [&](const TGeoNode* node, const TGeoMatrix* matrix, int physicalID) {
        if (!node || !matrix || !node->GetVolume()) return;
        if (physicalID < 0 || fPhysicalToDAQMap.count(physicalID) == 0) return;
        const auto* box = dynamic_cast<const TGeoBBox*>(node->GetVolume()->GetShape());
        if (!box) return;
        const double* origin = box->GetOrigin();
        const double half[3] = {box->GetDX(), box->GetDY(), box->GetDZ()};
        for (int corner = 0; corner < 8; corner++) {
            double local[3], global[3];
            for (int axis = 0; axis < 3; axis++)
                local[axis] = origin[axis] + ((corner >> axis) & 1 ? half[axis] : -half[axis]);
            matrix->LocalToMaster(local, global);
            for (int axis = 0; axis < 3; axis++) {
                minimum[axis] = std::min(minimum[axis], global[axis]);
                maximum[axis] = std::max(maximum[axis], global[axis]);
            }
        }
        found = true;
    };
    if (fGeoManager) {
        const GeometryLock lock(fGeoManager);
        // The nodes of the channels, as GetPositionFromChannel: by their navigator paths (the keys of
        // fPathToPhysicalIDMap, TGeoManager::GetPath, not the paths of TGeoIterator) or by unique ID
        if (!fPathToPhysicalIDMap.empty()) {
            for (const auto& [path, physicalID] : fPathToPhysicalIDMap) {
                if (!fGeoManager->cd(path.c_str())) continue;
                add(fGeoManager->GetCurrentNode(), fGeoManager->GetCurrentMatrix(), physicalID);
            }
        } else {
            TGeoIterator it(fGeoManager->GetTopVolume());
            while (const TGeoNode* node = it()) {
                add(node, it.GetCurrentMatrix(), static_cast<int>(node->GetUniqueID()));
            }
        }
    }
    if (!found) return {ROOT::Math::XYZVector(nan, nan, nan), ROOT::Math::XYZVector(nan, nan, nan)};
    return {ROOT::Math::XYZVector(minimum[0], minimum[1], minimum[2]),
            ROOT::Math::XYZVector(maximum[0], maximum[1], maximum[2])};
}

namespace {
/// Whether the Contains of a shape only reads it: no data of TGeo per thread (TGeoXtru, the divisions) and
/// no gGeoManager (TGeoShapeAssembly, handled by LocateNode); the shapes not known are not
bool ContainsOnlyReads(const TGeoShape* shape) {
    if (!shape) return false;
    const std::string name = shape->IsA()->GetName();
    if (name == "TGeoCompositeShape") {
        const TGeoBoolNode* node = static_cast<const TGeoCompositeShape*>(shape)->GetBoolNode();
        return node && ContainsOnlyReads(node->GetLeftShape()) && ContainsOnlyReads(node->GetRightShape());
    }
    if (name == "TGeoScaledShape") {
        return ContainsOnlyReads(static_cast<const TGeoScaledShape*>(shape)->GetShape());
    }
    static const std::set<std::string> kReadOnly = {
        "TGeoBBox", "TGeoTube",  "TGeoTubeSeg", "TGeoCtub", "TGeoCone",       "TGeoConeSeg",  "TGeoTrd1",
        "TGeoTrd2", "TGeoPara",  "TGeoArb8",    "TGeoTrap", "TGeoGtra",       "TGeoSphere",   "TGeoPcon",
        "TGeoPgon", "TGeoTorus", "TGeoEltu",    "TGeoHype", "TGeoParaboloid", "TGeoHalfSpace"};
    return kReadOnly.count(name) > 0;
}

/// The candidates of the voxel finders of a thread, one TGeoStateInfo per level of the search
/// (TGeoVoxelFinder::GetCheckList writes them in the one given, as a TGeoNavigator in its cache)
struct VoxelScratch {
    std::vector<std::unique_ptr<TGeoStateInfo>> states;
    std::vector<int> sizes;

    TGeoStateInfo& At(size_t level, int daughters) {
        if (states.size() <= level) {
            states.resize(level + 1);
            sizes.resize(level + 1, 0);
        }
        if (!states[level] || sizes[level] < daughters) {
            states[level] = std::make_unique<TGeoStateInfo>(std::max(daughters, 1));
            sizes[level] = std::max(daughters, 1);
        }
        return *states[level];
    }
};
thread_local VoxelScratch tVoxelScratch;

/// Bounding box of an assembly (computed by CanLocateUnlocked), without TGeoShapeAssembly::Contains
bool InAssemblyBox(const TGeoVolume* assembly, const double* point) {
    return static_cast<const TGeoBBox*>(assembly->GetShape())->TGeoBBox::Contains(point);
}

/// The deepest node below a volume containing a point (in the frame of the volume), as
/// TGeoNavigator::SearchNode: the candidates of its voxels in order (all its nodes without voxels), the first
/// whose shape contains the point, then its daughters; an assembly entered if one of its nodes contains it.
/// The nodes are appended to branch, the point in the frame of the deepest one to deepest.
bool Descend(TGeoVolume* volume, const double* point, size_t level, std::vector<const TGeoNode*>& branch,
             double* deepest) {
    const int daughters = volume->GetNdaughters();
    if (daughters == 0) return false;
    int count = daughters;
    const int* candidates = nullptr;
    if (TGeoVoxelFinder* voxels = volume->GetVoxels()) {
        candidates = voxels->GetCheckList(point, count, tVoxelScratch.At(level, daughters));
        if (!candidates) return false;
    }
    for (int c = 0; c < count; c++) {
        TGeoNode* node = volume->GetNode(candidates ? candidates[c] : c);
        double local[3];
        node->MasterToLocal(point, local);
        TGeoVolume* daughter = node->GetVolume();
        if (daughter->IsAssembly()) {
            if (!InAssemblyBox(daughter, local)) continue;
            branch.push_back(node);
            if (Descend(daughter, local, level + 1, branch, deepest)) return true;
            branch.pop_back();
            continue;
        }
        if (!daughter->GetShape()->Contains(local)) continue;
        branch.push_back(node);
        std::copy(local, local + 3, deepest);
        Descend(daughter, local, level + 1, branch, deepest);
        return true;
    }
    return false;
}
}  // namespace

bool TRestDetectorReadout::CanLocateUnlocked() const {
    if (!fGeoManager) return false;
    if (fLocateChecked.load(std::memory_order_acquire) == fGeoManager) {
        return fLocateUnlocked.load(std::memory_order_relaxed);
    }
    const GeometryLock lock(fGeoManager);
    if (fLocateChecked.load(std::memory_order_acquire) != fGeoManager) {
        bool unlocked = fGeoManager->IsClosed() && fGeoManager->GetTopNode();
        TIter next(fGeoManager->GetListOfVolumes());
        while (auto* volume = static_cast<TGeoVolume*>(next())) {
            if (volume->GetFinder()) unlocked = false;  // divisions: data of TGeo per thread
            const TGeoVoxelFinder* voxels = volume->GetVoxels();
            if (voxels && voxels->NeedRebuild()) unlocked = false;  // GetCheckList would rebuild them
            for (int n = 0; n < volume->GetNdaughters(); n++) {
                if (volume->GetNode(n)->IsOverlapping()) unlocked = false;  // MANY: FindNode searches more
            }
            if (volume->IsAssembly()) {
                volume->GetShape()->ComputeBBox();  // otherwise computed by its first Contains
            } else if (!ContainsOnlyReads(volume->GetShape())) {
                unlocked = false;
            }
        }
        fLocateUnlocked.store(unlocked, std::memory_order_relaxed);
        fLocateChecked.store(fGeoManager, std::memory_order_release);
    }
    return fLocateUnlocked.load(std::memory_order_relaxed);
}

bool TRestDetectorReadout::LocateNode(double x, double y, double z, bool withPath,
                                      NodeLocation& location) const {
    location = NodeLocation();
    if (!CanLocateUnlocked()) return false;
    const TGeoNode* top = fGeoManager->GetTopNode();
    TGeoVolume* topVolume = top->GetVolume();
    // The top node at the origin, as in TGeoNavigator
    const double point[3] = {x, y, z};
    const bool inTop =
        topVolume->IsAssembly() ? InAssemblyBox(topVolume, point) : topVolume->GetShape()->Contains(point);
    if (!inTop) return true;
    thread_local std::vector<const TGeoNode*> branch;
    branch.clear();
    if (!Descend(topVolume, point, 0, branch, location.local)) return true;
    location.node = branch.back();
    if (withPath) {
        location.path = std::string("/") + top->GetName();
        for (const TGeoNode* node : branch) location.path += std::string("/") + node->GetName();
    }
    return true;
}

int TRestDetectorReadout::GetChannelFromPosition(double x, double y, double z) const {
    if (!fGeoManager || fPhysicalToDAQMap.empty()) return -1;

    NodeLocation location;
    if (LocateNode(x, y, z, !fPathToPhysicalIDMap.empty(), location)) {
        return NodeChannel(location.node, location.path);
    }
    const GeometryLock lock(fGeoManager);
    TGeoNode* node = fGeoManager->FindNode(x, y, z);
    if (!node || node == fGeoManager->GetTopNode()) return -1;
    return CurrentNodeChannel(node);
}

int TRestDetectorReadout::CurrentNodeChannel(const TGeoNode* node) const {
    return NodeChannel(node, fPathToPhysicalIDMap.empty() ? std::string() : fGeoManager->GetPath());
}

int TRestDetectorReadout::NodeChannel(const TGeoNode* node, const std::string& path) const {
    if (!node) return -1;
    int physicalID = -1;

    if (!fPathToPhysicalIDMap.empty()) {
        auto it = fPathToPhysicalIDMap.find(path);
        if (it != fPathToPhysicalIDMap.end()) physicalID = it->second;
    } else {
        physicalID = static_cast<int>(node->GetUniqueID());
    }

    if (physicalID < 0) return -1;
    auto daqIt = fPhysicalToDAQMap.find(physicalID);
    return (daqIt != fPhysicalToDAQMap.end()) ? daqIt->second : -1;
}

bool TRestDetectorReadout::GetPixelPosition(const ROOT::Math::XYZVector& position,
                                            PixelPosition& pixel) const {
    pixel = PixelPosition();
    if (!fGeoManager) return false;
    // Every shape is a TGeoBBox: its bounding box, centred at its origin
    const auto fill = [this, &pixel](const TGeoNode* node, const double* local, const std::string& path) {
        const auto* box = dynamic_cast<const TGeoBBox*>(node->GetVolume()->GetShape());
        if (!box) return false;
        const double* origin = box->GetOrigin();
        pixel.daqID = NodeChannel(node, path);
        pixel.local = ROOT::Math::XYZVector(local[0] - origin[0], local[1] - origin[1], local[2] - origin[2]);
        pixel.halfSize = ROOT::Math::XYZVector(box->GetDX(), box->GetDY(), box->GetDZ());
        return true;
    };
    NodeLocation location;
    if (LocateNode(position.X(), position.Y(), position.Z(), !fPathToPhysicalIDMap.empty(), location)) {
        return location.node && fill(location.node, location.local, location.path);
    }
    const GeometryLock lock(fGeoManager);
    TGeoNode* node = fGeoManager->FindNode(position.X(), position.Y(), position.Z());
    if (!node || node == fGeoManager->GetTopNode()) return false;
    const TGeoHMatrix* matrix = fGeoManager->GetCurrentMatrix();
    if (!matrix) return false;
    const double master[3] = {position.X(), position.Y(), position.Z()};
    double local[3];
    matrix->MasterToLocal(master, local);
    return fill(node, local, fPathToPhysicalIDMap.empty() ? std::string() : fGeoManager->GetPath());
}

std::pair<int, int> TRestDetectorReadout::GetAdjacentChannels(int daqID) const {
    const int physicalID = GetPhysicalID(daqID);
    if (physicalID < 0) return {-1, -1};
    auto daqOf = [this](int id) {
        const auto it = fPhysicalToDAQMap.find(id);
        return it == fPhysicalToDAQMap.end() ? -1 : it->second;
    };
    return {daqOf(physicalID - 1), daqOf(physicalID + 1)};
}

/// \brief Loads decoding from a text file.
/// \param decFilename Decoding file path.
/// \return `true` on successful decoding load.
bool TRestDetectorReadout::LoadDecoding(const std::string& decFilename) {
    if (decFilename.empty()) {
        Error("TRestDetectorReadout::LoadDecoding", "Cannot open mapping file: %s", decFilename.c_str());
        return false;
    }

    std::ifstream file(decFilename);
    if (!file.is_open()) {
        Error("TRestDetectorReadout::LoadDecoding", "Cannot open mapping file: %s", decFilename.c_str());
        return false;
    }

    RESTInfo << "Loading decoding file " << decFilename << RESTendl;

    std::stringstream buffer;
    buffer << file.rdbuf();

    std::map<int, int> decodingMap;
    if (!ParseDecodingString(buffer.str(), decodingMap)) {
        return false;
    }

    SetDecodingMap(std::move(decodingMap));
    return true;
}

/// \brief Converts the current decoding map into text format.
/// \return Multiline decoding text.
std::string TRestDetectorReadout::GetDecodingAsString() const { return DecodingToString(fPhysicalToDAQMap); }

/// \brief Imports only geometry from an input ROOT file.
/// \param fIn Input ROOT file.
/// \param geometryName Geometry object name.
/// \return `true` if geometry import succeeded.
bool TRestDetectorReadout::ImportGeometry(TFile* fIn, const std::string& geometryName) {
    if (!fIn || fIn->IsZombie()) return false;

    const std::string resolvedGeometryName = geometryName.empty() ? GetName() : geometryName;

    TDirectory* readoutDir =
        GetSubDirectory(GetSubDirectory(fIn, kReadoutsDir), resolvedGeometryName.c_str());
    if (!readoutDir) return false;

    // Its own copy (navigated by this readout; with several threads each one has its readouts), read
    // without deleting another geometry nor another thread reading at the same time
    TGeoManager* geo = TRestTools::ReadGeometryCopy(readoutDir, kGeometryKey);
    if (!geo) return false;

    SetGeoManager(geo);

    fNode = ReadMetadata(fIn, resolvedGeometryName);
    return true;
}

std::vector<std::string> TRestDetectorReadout::GetDecodingNames(TFile* fIn, const std::string& geometryName) {
    std::vector<std::string> names;
    TDirectory* readoutDir = GetSubDirectory(GetSubDirectory(fIn, kReadoutsDir), geometryName.c_str());
    TDirectory* geometryDecDir = GetSubDirectory(readoutDir, kDecodingsDir);
    if (!geometryDecDir) return names;
    for (TObject* key : *geometryDecDir->GetListOfKeys()) names.emplace_back(key->GetName());
    return names;
}

/// \brief Imports geometry and decoding from an input ROOT file.
/// \param fIn Input ROOT file.
/// \param geometryName Geometry object name.
/// \param decodingName Decoding object name.
/// \return `true` if import succeeded.
bool TRestDetectorReadout::Import(TFile* fIn, const std::string& geometryName,
                                  const std::string& decodingName) {
    if (!ImportGeometry(fIn, geometryName)) return false;

    const std::string resolvedGeometryName = geometryName.empty() ? GetName() : geometryName;
    TDirectory* readoutDir =
        GetSubDirectory(GetSubDirectory(fIn, kReadoutsDir), resolvedGeometryName.c_str());
    TDirectory* geometryDecDir = GetSubDirectory(readoutDir, kDecodingsDir);
    if (!geometryDecDir) return false;

    TObjString* decObj = dynamic_cast<TObjString*>(geometryDecDir->Get(decodingName.c_str()));
    if (!decObj) return false;

    std::map<int, int> decodingMap;
    if (!ParseDecodingString(decObj->GetString().Data(), decodingMap)) return false;

    SetDecodingMap(std::move(decodingMap));
    return true;
}

/// \brief Exports geometry and decoding to an output ROOT file.
/// \param fOut Output ROOT file.
/// \param geometryName Geometry object name.
/// \param decodingName Decoding object name.
/// \return `true` if export succeeded.
bool TRestDetectorReadout::Export(TFile* fOut, const std::string& geometryName,
                                  const std::string& decodingName) const {
    if (!fOut || fOut->IsZombie()) return false;

    const std::string resolvedGeometryName = geometryName.empty() ? GetName() : geometryName;

    TDirectory* readoutDir =
        GetOrMakeSubDirectory(GetOrMakeSubDirectory(fOut, kReadoutsDir), resolvedGeometryName.c_str());
    if (!readoutDir) return false;
    readoutDir->cd();

    // With its hash: the datasets compare the readouts of their runs without reading the geometry
    if (GetGeoManager()) TRestTools::WriteGeometry(readoutDir, GetGeoManager(), kGeometryKey);

    // Export the decoding payload (original logic preserved).
    TDirectory* geometryDecDir = GetOrMakeSubDirectory(readoutDir, kDecodingsDir);
    if (!geometryDecDir) return false;
    geometryDecDir->cd();

    std::string decText = GetDecodingAsString();
    TObjString rootDecString(decText.c_str());
    rootDecString.Write(decodingName.c_str(), TObject::kOverwrite);

    fOut->cd();

    // The additional decodings (`decodings`)
    for (const auto& [name, fileName] : fDecodings) {
        std::map<int, int> decodingMap;
        if (name == decodingName) {
            RESTError << "TRestDetectorReadout: the decoding '" << name
                      << "' of `decodings` has the name of the one of decodingFile" << RESTendl;
            return false;
        }
        if (!ReadDecodingFile(fileName, decodingMap) ||
            !WriteDecodingText(fOut, resolvedGeometryName, name, DecodingToString(decodingMap))) {
            return false;
        }
    }

    try {
        WriteMetadata(fOut, resolvedGeometryName, fNode);
    } catch (const std::exception& e) {
        RESTError << "TRestDetectorReadout: error exporting the metadata: " << e.what() << RESTendl;
        return false;
    }
    // =========================================================================

    fOut->cd();

    return true;
}

/// \brief Sets the geometry manager, owned by the readout from now on; the previous one is deleted
/// (ReleaseGeometry).
/// \param geo Geometry manager pointer.
void TRestDetectorReadout::SetGeoManager(TGeoManager* geo) {
    if (geo == fGeoManager) return;
    ReleaseGeometry();
    fGeoManager = geo;
}

int TRestDetectorReadout::CheckOverlaps(double tolerance) const {
    if (!fGeoManager) return 0;
    fGeoManager->ClearOverlaps();
    fGeoManager->CheckOverlaps(tolerance);
    return PrintOverlaps(fGeoManager);
}

int TRestDetectorReadout::PrintOverlaps(TGeoManager* geometry) {
    TObjArray* overlaps = geometry->GetListOfOverlaps();
    const int n = overlaps ? overlaps->GetEntriesFast() : 0;
    for (int i = 0; i < n; i++) static_cast<TGeoOverlap*>(overlaps->At(i))->Print();
    std::cout << "[" << (n ? "-" : "+") << "] Overlaps found: " << n << std::endl;
    return n;
}

bool TRestDetectorReadout::AddDecoding(TFile* file, const std::string& geometryName,
                                       const std::string& decodingName, const std::string& decodingFile) {
    // std::cerr: in a static member function RESTError finds the GetLogContext of the object (there is none)
    const std::string error = "TRestDetectorReadout::AddDecoding: readout '" + geometryName + "': ";
    if (!file || file->IsZombie() || !file->IsWritable()) {
        std::cerr << error << "the file is not open for writing (UPDATE)" << std::endl;
        return false;
    }
    // The physical IDs of the readout: those of the decodings already stored
    std::set<int> physicalIDs;
    TDirectory* readoutDir = GetSubDirectory(GetSubDirectory(file, kReadoutsDir), geometryName.c_str());
    TDirectory* decodings = GetSubDirectory(readoutDir, kDecodingsDir);
    if (!decodings) {
        std::cerr << error << "not in the file " << file->GetName() << std::endl;
        return false;
    }
    for (const auto& name : GetDecodingNames(file, geometryName)) {
        auto* stored = dynamic_cast<TObjString*>(decodings->Get(name.c_str()));
        std::map<int, int> storedMap;
        if (stored && ParseDecodingString(stored->GetString().Data(), storedMap)) {
            for (const auto& entry : storedMap) physicalIDs.insert(entry.first);
        }
    }

    std::map<int, int> decodingMap;
    if (!ReadDecodingFile(decodingFile, decodingMap)) return false;
    for (const auto& entry : decodingMap) {
        if (!physicalIDs.count(entry.first)) {
            std::cerr << error << "physical ID " << entry.first << " of " << decodingFile
                      << " not in its decodings" << std::endl;
            return false;
        }
    }
    if (!WriteDecodingText(file, geometryName, decodingName, DecodingToString(decodingMap))) return false;
    // std::cout: a static member function has no verbose (see the std::cerr above)
    std::cout << "[+] Decoding '" << decodingName << "' (" << decodingMap.size() << " channels) added to "
              << geometryName << " in " << file->GetName() << std::endl;
    return true;
}
