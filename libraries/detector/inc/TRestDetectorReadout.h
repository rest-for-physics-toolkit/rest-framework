#ifndef TRESTDETECTORREADOUT_H
#define TRESTDETECTORREADOUT_H

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Math/Vector3D.h"
#include "TGeoMatrix.h"
#include "TRestMetadata.h"

class TFile;
class TGeoManager;
class TGeoMedium;
class TGeoNode;
class TGeoShape;

/// \class TRestDetectorReadout
/// \brief Abstract base class to describe detector readout geometry and decoding.
///
/// The class stores a geometry representation based on ROOT `TGeoManager` and a
/// mapping between geometry physical identifiers and DAQ channel identifiers.
/// Derived classes must implement `BuildGeometry` to define a concrete readout
/// technology (TRestMicromegasReadout, TRestGDMLReadout).
///
/// Life cycle: a readout is built once from its YAML (BuildGeometry, which reads the decoding file) and
/// exported to a ROOT file (Export, e.g. with the macros REST_Detector_GenerateMicromegasReadout and
/// REST_Detector_GenerateGDMLReadout); the pipelines load it from that file with a
/// TRestDetectorReadoutManager (Import, with the decoding stored under a name).
///
/// Common parameters (those of the technology are in its `readoutParameters`):
/// - decodingFile: text file with one `daqChannel physicalID` row per channel (as legacy; `#` starts a
///   comment, a negative physical ID marks an unconnected DAQ channel).
/// - decodings: additional decodings, name and decoding file (e.g. {iaxolab: "IAXO_D1.dec"}), stored by
///   Export with the readout besides the one of decodingFile; the readout manager chooses one by its
///   decodingName. A decoding can also be added later to a readout file (AddDecoding, macro
///   REST_Detector_AddDecoding).
/// - volumeToPhysicalIDMap: geometry path of each channel volume and its physical ID; written by the
///   readouts that identify the channels by path (TRestGDMLReadout), not an input.
///
///    readout:
///      class: "TRestMicromegasReadout"
///      name: "IAXO_D1_Readout"
///      decodingFile: "iaxo_d1_iaxolab.dec"
///      readoutParameters:
///        nChannels: 120
///        pitch: 0.5
///
/// The channels are identified by their physical ID (the geometry) and by their DAQ ID (the signals); the
/// public methods take DAQ IDs. Positions are in mm in the global frame of the readout geometry.
///
/// \author Javier Galán <javier.galan@unizar.es>
/// \author JuanAn García <juanangp@unizar.es>
class TRestDetectorReadout : public TRestMetadata {
   protected:
    /// \brief Prints the overlaps found by the last check of a geometry (TGeoManager::GetListOfOverlaps).
    /// \return Their number.
    static int PrintOverlaps(TGeoManager* geometry);

    /// ROOT geometry manager used for geometry navigation and position lookup.
    TGeoManager* fGeoManager = nullptr;

    /// Geometry of the last view drawn (ViewReadoutGeometry, ViewActiveEvent), with the shapes and media of
    /// fGeoManager
    mutable TGeoManager* fViewGeo = nullptr;

    /// Decoding map from geometry physical ID to DAQ channel ID (written with SetDecodingMap).
    std::map<int, int> fPhysicalToDAQMap;
    /// Inverse of fPhysicalToDAQMap, DAQ channel ID to physical ID (the first physical ID of a DAQ ID), kept
    /// by SetDecodingMap: GetPhysicalID and IsChannelConnected without scanning the decoding (readouts with
    /// thousands of channels, e.g. fibres, ask them for each hit)
    std::unordered_map<int, int> fDAQToPhysicalMap;  //!

    /// \brief Sets the decoding map and its inverse.
    void SetDecodingMap(std::map<int, int> decodingMap) {
        fPhysicalToDAQMap = std::move(decodingMap);
        fDAQToPhysicalMap.clear();
        fDAQToPhysicalMap.reserve(fPhysicalToDAQMap.size());
        for (const auto& [physicalID, daqID] : fPhysicalToDAQMap) {
            fDAQToPhysicalMap.emplace(daqID, physicalID);
        }
    }

   public:
    /// Default of fDecodingFile: no decoding file given
    inline static const std::string kDefaultDecodingFile = "default_decoding.dec";
    /// \brief Default decoding file name used when none is provided by configuration.
    std::string fDecodingFile = kDefaultDecodingFile;
    /// Additional decodings stored by Export (`decodings`): name and decoding file
    std::map<std::string, std::string> fDecodings;
    /// Geometry path of each channel volume and its physical ID (`volumeToPhysicalIDMap`). Empty: the
    /// physical ID is the UniqueID of the geometry node (TRestMicromegasReadout)
    std::map<std::string, int> fPathToPhysicalIDMap;

    /// \brief One volume to draw in a view of the readout (GetViewItems, DrawViewItems).
    struct ViewItem {
        TGeoShape* shape = nullptr;           ///< Shape of the volume (owned by the readout geometry)
        TGeoMedium* medium = nullptr;         ///< Medium of the volume
        std::unique_ptr<TGeoHMatrix> matrix;  ///< Global transformation of the volume
        Color_t color = kGray;                ///< Line colour (kRed for active channels)
        char transparency = 0;                ///< Transparency (0 for active channels)
        std::string name;                     ///< Name of the geometry node
        /// Physical ID of the channel of the volume (-1: not a channel)
        int physicalID = -1;
    };

    /// \brief Constructs a detector readout metadata object.
    TRestDetectorReadout();
    /// \brief Constructs a readout from an in-memory YAML node section.
    TRestDetectorReadout(const std::string& instanceName, const YAML::Node& node);
    /// \brief Constructs a readout from file+section metadata references.
    TRestDetectorReadout(const std::string& fileName, const std::string& sectionName);

    /// \brief Destructor: deletes the geometry, owned by the readout (kept if a view was drawn, see
    /// ReleaseGeometry).
    virtual ~TRestDetectorReadout();

    /// Not copyable: the readout owns its geometry
    TRestDetectorReadout(const TRestDetectorReadout&) = delete;
    TRestDetectorReadout& operator=(const TRestDetectorReadout&) = delete;

    /// \brief Returns the class name used by REST metadata introspection.
    /// \return The literal class name.
    std::string GetClassName() const override { return "TRestDetectorReadout"; }

    /// \brief Reads the common parameters (decodingFile, volumeToPhysicalIDMap) from the YAML node. The
    /// decoding file is only read by BuildGeometry: a readout imported from a ROOT file takes the decoding
    /// stored there.
    void LoadConfig() override;

    /// \brief Metadata initialization hook.
    void Initialize() override {}

    /// \brief Builds the technology-specific readout geometry from the parameters of the YAML and loads the
    /// decoding file (decodingFile). Throws if the decoding or the geometry cannot be loaded.
    virtual void BuildGeometry() = 0;

    /// \brief Checks the overlaps of the built geometry (TGeoManager::CheckOverlaps, with the given
    /// tolerance in mm) and prints each one found.
    /// \return The number of overlaps (extrusions included); 0 if there is no geometry.
    virtual int CheckOverlaps(double tolerance = 0.001) const;

    /// \brief Replaces the geometry by a new empty TGeoManager named as the readout, with an assembly
    /// READOUT_TOP as top volume (called by the BuildGeometry of the derived classes that build their
    /// volumes).
    void InitializeReadout();

    /// \brief Opens a graphical window to visualize the readout geometry.
    /// \param option Drawing option passed to ROOT (e.g., "ogl" for OpenGL, "" for default X11/Web).
    void ViewReadoutGeometry(const std::string& option = "ogl") const;
    /// \brief Visualizes the geometry highlighting the provided active DAQ channels (in red).
    /// \param activeChannels DAQ IDs of the channels to highlight.
    void ViewActiveEvent(const std::vector<int>& activeChannels) const;

    /// \brief Loads a decoding file mapping physical IDs to DAQ channels (rows `daqChannel physicalID`,
    /// see the class description), replacing the current decoding.
    /// \param decFilename Path to decoding file.
    /// \return `true` if the decoding is loaded successfully.
    bool LoadDecoding(const std::string& decFilename);

    /// \brief Serializes the current decoding table into text format.
    /// \return Decoding table as a multiline string.
    std::string GetDecodingAsString() const;

    /// \brief Imports only geometry information from a ROOT file.
    /// \param fIn Input ROOT file.
    /// \param geometryName Name of geometry object to import.
    /// \return `true` if geometry was imported.
    bool ImportGeometry(TFile* fIn, const std::string& geometryName);

    /// \brief Imports geometry and decoding from a ROOT file.
    /// \param fIn Input ROOT file.
    /// \param geometryName Geometry name to import.
    /// \param decodingName Decoding object name inside the geometry decoding folder, as given to Export.
    /// \return `true` if import completed successfully.
    bool Import(TFile* fIn, const std::string& geometryName, const std::string& decodingName);

    /// \brief Exports geometry and decoding into a ROOT file, as Readouts/<geometryName>/Geometry and
    /// Readouts/<geometryName>/Decodings/<decodingName> (the readout YAML goes to RESTMetadataStore).
    /// \param fOut Output ROOT file.
    /// \param geometryName Geometry object name.
    /// \param decodingName Name under which the decoding is stored (what Import must be given).
    /// \return `true` if export completed successfully.
    bool Export(TFile* fOut, const std::string& geometryName, const std::string& decodingName) const;

    /// \brief Names of the decodings stored for a geometry in a ROOT file.
    static std::vector<std::string> GetDecodingNames(TFile* fIn, const std::string& geometryName);

    /// \brief Adds (or replaces) a decoding of a readout already in a ROOT file, without rewriting its
    /// geometry: Readouts/<geometryName>/Decodings/<decodingName>. The physical IDs of the decoding must be
    /// among those of the decodings already stored for the readout.
    /// \param file ROOT file opened for writing (UPDATE).
    /// \param geometryName Name of the readout in the file.
    /// \param decodingName Name of the decoding (what Import and the readout manager are given).
    /// \param decodingFile Decoding file (`daqChannel physicalID` rows).
    /// \return `true` if the decoding was written; otherwise the reason is printed.
    static bool AddDecoding(TFile* file, const std::string& geometryName, const std::string& decodingName,
                            const std::string& decodingFile);

    /// \brief Returns DAQ channel corresponding to a spatial position: by default the channel volume of the
    /// geometry containing it; readouts whose channels are not volumes override it (TRestFibreReadout: the
    /// closest fibre).
    /// \param x X coordinate in detector reference frame.
    /// \param y Y coordinate in detector reference frame.
    /// \param z Z coordinate in detector reference frame.
    /// \return DAQ channel, or `-1` when no channel is found.
    virtual int GetChannelFromPosition(double x, double y, double z) const;

    /// \brief A position in the frame of the volume of the geometry containing it (GetPixelPosition).
    struct PixelPosition {
        int daqID = -1;                  ///< DAQ channel of the volume (-1: none)
        ROOT::Math::XYZVector local;     ///< Position from the centre of the volume, in its axes
        ROOT::Math::XYZVector halfSize;  ///< Half sizes of the volume (its bounding box) along its axes
    };
    /// \brief The volume of the geometry containing a position (a pixel of a TRestMicromegasReadout, local z
    /// along the normal of the plane) and the position in its frame, whatever the rotations of the readout
    /// and of the volume, e.g. for a response of the amplification depending on the position in the pixel
    /// (TRestDetectorAvalancheProcess). The geometry only: no override of GetChannelFromPosition.
    /// \return false if no volume of the readout contains the position.
    bool GetPixelPosition(const ROOT::Math::XYZVector& position, PixelPosition& pixel) const;

    /// \brief Whether the channels of positions (GetChannelFromPosition, GetPixelPosition) are searched in
    /// the geometry without the lock of the geometries (LocateNode), from several threads at the same time:
    /// closed, without divisions, nodes overlapping (MANY) or shapes whose Contains uses data of TGeo per
    /// thread (TGeoXtru, shapes not known). Checked once per geometry, with the lock.
    bool CanLocateUnlocked() const;

    /// \brief A channel near a position (GetChannelsInRange).
    struct ChannelInRange {
        int daqID = -1;                  ///< DAQ channel
        double distance = 0;             ///< Distance from the position to the channel
        ROOT::Math::XYZVector position;  ///< A point of the channel (GetChannelFromPosition gives daqID)
    };
    /// \brief The channels closer than maxDistance to a position, with their distance (geometry only, e.g.
    /// for the local capture of the light of TRestDetectorLightCollectionProcess). By default the channel at
    /// the position, at distance 0; TRestFibreReadout: the fibres within maxDistance in the plane transverse
    /// to them, a channel per read end, at the read end.
    virtual std::vector<ChannelInRange> GetChannelsInRange(const ROOT::Math::XYZVector& position,
                                                           double maxDistance) const {
        (void)maxDistance;
        const int daqID = GetChannelFromPosition(position.X(), position.Y(), position.Z());
        if (daqID < 0) return {};
        return {{daqID, 0.0, position}};
    }

    /// \brief Returns the centroid position of a given DAQ channel (the origin of its volume in the global
    /// frame). The positions of all the channel volumes are computed once per geometry, with the lock of the
    /// geometries, and then read without it (the threads of restManager share the readout).
    /// \param daqID DAQ channel identifier.
    /// \return Channel centroid in detector coordinates, NaN if the channel has no volume.
    virtual ROOT::Math::XYZVector GetPositionFromChannel(int daqID) const;

    /// \brief Where the signal of a DAQ channel is collected, e.g. the photocathode of the PMT of a
    /// scintillator (TRestGDMLReadout `readoutVolume`), unlike GetPositionFromChannel (the channel volume).
    /// \return The position in the global frame, NaN if the readout does not define one (default).
    virtual ROOT::Math::XYZVector GetReadoutPosition(int daqID) const {
        (void)daqID;
        const double nan = std::numeric_limits<double>::quiet_NaN();
        return {nan, nan, nan};
    }

    /// \brief Bounding box of the channels (the volumes with a DAQ channel) in the global frame, e.g. the
    /// extent of the readout for a gain map (TRestDataSetGainMap).
    /// \return (minimum, maximum) corners; NaN if there are no channels. A readout whose channel positions
    /// (GetPositionFromChannel) are in another frame gives it in that frame (TRestMicromegasReadout rotated).
    virtual std::pair<ROOT::Math::XYZVector, ROOT::Math::XYZVector> GetChannelsBoundingBox() const;

    /// \brief Returns the signed distance from a position to the readout of a DAQ channel, projected on the
    /// readout normal (as legacy TRestDetectorReadoutPlane::GetDistanceTo: (pos - plane) · normal);
    /// TRestGDMLReadout: to the readout volume; TRestFibreReadout: along the fibre to its read end.
    /// \return The distance, or NaN if the readout does not define one or the channel is unknown.
    virtual double GetDistanceToReadout(int daqID, const ROOT::Math::XYZVector& position) const {
        if (!IsChannelConnected(daqID)) return std::numeric_limits<double>::quiet_NaN();
        return GetDistanceToReadout(position);
    }

    /// \brief A path of the light guided to the readout of a channel (GetGuidedLightPaths).
    struct GuidedLightPath {
        double distance = 0;     ///< Length of the path from the position to the readout
        bool reflected = false;  ///< Reflected at the end opposite to the readout
    };
    /// \brief The paths of the light guided from a position to the readout of a DAQ channel (e.g. inside a
    /// wavelength shifting fibre, TRestDetectorLightCollectionProcess with wlsMedium). By default the
    /// direct one, of length GetDistanceToReadout(daqID, position); TRestFibreReadout adds, for a fibre read
    /// at one end, the light reflected at the other end.
    /// \return The paths, empty if the channel has no distance to its readout.
    virtual std::vector<GuidedLightPath> GetGuidedLightPaths(int daqID,
                                                             const ROOT::Math::XYZVector& position) const {
        const double distance = GetDistanceToReadout(daqID, position);
        if (std::isnan(distance)) return {};
        return {{distance, false}};
    }

    /// \brief Signed distance from a position to the readout, for queries without a channel (e.g. the drift
    /// of simulated hits, see TRestDetectorHitsDriftProcess).
    /// \return The distance, or NaN if the readout does not define one (default).
    virtual double GetDistanceToReadout(const ROOT::Math::XYZVector& position) const {
        (void)position;
        return std::numeric_limits<double>::quiet_NaN();
    }

    /// \brief Maximum distance to the readout inside its drift volume (the cathode, as the legacy readout
    /// plane height).
    /// \return The distance, or NaN if the readout does not define one (default): no cathode, the drift
    /// processes apply no upper cut.
    virtual double GetMaxDistanceToReadout(const ROOT::Math::XYZVector& position) const {
        (void)position;
        return std::numeric_limits<double>::quiet_NaN();
    }

    /// \brief Unit normal of the readout (pointing to the cathode) at a position: the gradient of
    /// GetDistanceToReadout, a projection on the normal. A null vector if the readout has no distance.
    ROOT::Math::XYZVector GetReadoutNormal(const ROOT::Math::XYZVector& position) const {
        const double distance = GetDistanceToReadout(position);
        if (std::isnan(distance)) return {0, 0, 0};
        using V = ROOT::Math::XYZVector;
        const V normal(GetDistanceToReadout(position + V(1, 0, 0)) - distance,
                       GetDistanceToReadout(position + V(0, 1, 0)) - distance,
                       GetDistanceToReadout(position + V(0, 0, 1)) - distance);
        return normal.R() > 0 ? normal.Unit() : normal;
    }

    /// \brief Position on the readout of a point of its drift volume: the point moved along the normal by its
    /// distance to the readout (where its charge is collected). The point itself if the readout has no
    /// distance.
    ROOT::Math::XYZVector ProjectToReadout(const ROOT::Math::XYZVector& position) const {
        const double distance = GetDistanceToReadout(position);
        if (std::isnan(distance)) return position;
        return position - distance * GetReadoutNormal(position);
    }

    /// \brief Checks whether a DAQ channel is present in the decoding table.
    /// \param daqID DAQ channel identifier.
    /// \return `true` if the channel is connected.
    bool IsChannelConnected(int daqID) const { return fDAQToPhysicalMap.count(daqID) > 0; }

    /// \brief The DAQ channels of the decoding table, sorted (e.g. to add the dark counts of every channel).
    std::vector<int> GetDAQChannels() const {
        std::vector<int> channels;
        channels.reserve(fDAQToPhysicalMap.size());
        for (const auto& entry : fDAQToPhysicalMap) channels.push_back(entry.first);
        std::sort(channels.begin(), channels.end());
        return channels;
    }

    /// \brief Returns the DAQ channel of a physical ID, or -1 if it is not in the decoding table.
    int GetDAQID(int physicalID) const {
        const auto it = fPhysicalToDAQMap.find(physicalID);
        return it == fPhysicalToDAQMap.end() ? -1 : it->second;
    }

    /// \brief Returns the physical ID of a DAQ channel, or -1 if it is not in the decoding table.
    int GetPhysicalID(int daqID) const {
        const auto it = fDAQToPhysicalMap.find(daqID);
        return it == fDAQToPhysicalMap.end() ? -1 : it->second;
    }

    /// \brief Returns the DAQ channels adjacent to a DAQ channel, {previous, next}: those of the physical
    /// IDs - 1 and + 1, -1 if not connected (or the channel is not in the decoding table). Readouts whose
    /// consecutive physical IDs are not always neighbours override it.
    virtual std::pair<int, int> GetAdjacentChannels(int daqID) const;

    /// \brief Appends the volumes of the channels of the readout to items, those of activeChannels (DAQ
    /// IDs) highlighted. Used to draw several readouts together (TRestDetectorReadoutManager).
    void GetViewItems(std::vector<ViewItem>& items, const std::vector<int>& activeChannels = {}) const;

    /// \brief Draws the items in a new geometry (stored in viewGeo, replacing the previous view) with
    /// the ROOT drawing option (e.g. "ogl").
    static void DrawViewItems(std::vector<ViewItem>& items, TGeoManager*& viewGeo,
                              const std::string& option = "ogl");

    /// \brief Sets the geometry manager used by this readout, which owns it from now on (the previous one is
    /// deleted, see ReleaseGeometry).
    /// \param geo Geometry manager pointer.
    void SetGeoManager(TGeoManager* geo);

    /// \brief Returns the current geometry manager.
    /// \return Pointer to the geometry manager.
    TGeoManager* GetGeoManager() const { return fGeoManager; }

   protected:
    /// \brief Lock of a readout geometry while the object lives: the lock of the geometries
    /// (TRestTools::GetGeometryMutex) taken and gGeoManager set to the geometry (restored at the end).
    /// Every method that navigates or iterates the geometry (FindNode, cd, the current node or matrix,
    /// TGeoIterator) takes it: TGeo uses the navigator of gGeoManager (TGeoShapeAssembly::Contains, the top
    /// volume is an assembly), and the threads of restManager share the readouts and gGeoManager. The
    /// channels of positions are searched without it when possible (LocateNode, CanLocateUnlocked).
    class GeometryLock {
       public:
        explicit GeometryLock(TGeoManager* geometry);
        ~GeometryLock();
        GeometryLock(const GeometryLock&) = delete;
        GeometryLock& operator=(const GeometryLock&) = delete;

       private:
        std::lock_guard<std::recursive_mutex> fLock;
        TGeoManager* fPrevious;
    };

    /// \brief DAQ channel of a node found by fGeoManager->FindNode (its path or unique ID), -1 if none.
    int CurrentNodeChannel(const TGeoNode* node) const;

    /// \brief DAQ channel of a node: by its path (fPathToPhysicalIDMap, path as TGeoNavigator::GetPath) or
    /// by its unique ID; -1 if none (also for a null node).
    int NodeChannel(const TGeoNode* node, const std::string& path) const;

    /// \brief The deepest node of the geometry containing a position (LocateNode).
    struct NodeLocation {
        const TGeoNode* node = nullptr;  ///< nullptr: no node below the top contains the position
        double local[3] = {0, 0, 0};     ///< The position in the frame of the volume of the node
        std::string path;                ///< "/<top>/.../<node>" (TGeoNavigator::GetPath), if asked for
    };

    /// \brief The node TGeoManager::FindNode would give, without the lock of the geometries: the same
    /// search (the candidates of the voxels of each volume, in order; the first node whose shape contains
    /// the position, then its daughters) reading only the geometry, with the scratch of the voxel finders of
    /// the thread, and the assemblies entered by their nodes (TGeoShapeAssembly::Contains takes the
    /// navigator of gGeoManager, a global shared by the threads).
    /// \return false if the geometry cannot be searched this way (CanLocateUnlocked): FindNode with the lock.
    bool LocateNode(double x, double y, double z, bool withPath, NodeLocation& location) const;

    /// Geometry checked by CanLocateUnlocked (nullptr: none) and its result
    mutable std::atomic<const TGeoManager*> fLocateChecked{nullptr};  //!
    mutable std::atomic<bool> fLocateUnlocked{false};                 //!

    /// Global position of the volume of each physical ID (GetPositionFromChannel), and the geometry it was
    /// computed for (nullptr: not computed)
    mutable std::map<int, ROOT::Math::XYZVector> fChannelPositions;        //!
    mutable std::atomic<const TGeoManager*> fChannelPositionsOf{nullptr};  //!

    /// \brief Forgets what was computed from the geometry (ReleaseGeometry): the positions of the channels;
    /// readouts with other caches of the geometry extend it.
    virtual void ClearGeometryCaches();

    /// \brief Deletes fGeoManager (TRestTools::DeleteGeometry), unless a view was drawn: the view uses its
    /// shapes and may still be displayed, so both are then left to ROOT. Resets both pointers.
    void ReleaseGeometry();

    /// \brief Appends to items the channel volumes of the geometry (by path with fPathToPhysicalIDMap,
    /// otherwise by node UniqueID), those of activeIDs (physical IDs) highlighted.
    virtual void CollectViewItems(const std::set<int>& activeIDs, std::vector<ViewItem>& items) const;
};

#endif
