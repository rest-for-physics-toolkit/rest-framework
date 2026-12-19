#ifndef RestCore_TRestGeant4EventViewer
#define RestCore_TRestGeant4EventViewer

#include <Math/Vector3D.h>
#include <Rtypes.h>

#include <map>
#include <string>
#include <vector>

#include "TRestEveEventViewer.h"
class TRestGeant4Event;
class TRestGeant4Metadata;
class TRestGeant4PhysicsInfo;

/// \class TRestGeant4EventViewer
/// \brief 3D TEve viewer of a TRestGeant4Event, used by TRestBrowser (see REST_Geant4_ViewEvent).
///
/// AddEvent draws each track with initial kinetic energy >= 1 keV and length >= 0.1 mm as a line through
/// its hits, nested under its parent track, coloured by particle (gamma green, e- red, neutron orange,
/// alpha yellow, mu- gray, other negative magenta and positive azure, geantino dashed red), with a width
/// growing with the initial energy and dashed if created by nCapture; and the hits as points grouped by
/// process type and process name (Electromagnetic processes red, Transportation and Init white, hadElastic
/// orange, neutronInelastic green, nCapture blue). It needs the TRestGeant4Metadata of the event
/// (GetGeant4Metadata) for the names of the IDs. GetScene gives what AddEvent draws without TEve (it needs
/// a display).
///
/// \author Javier Galán <javier.galan@unizar.es>
/// \author JuanAn García <juanangp@unizar.es>
class TRestGeant4EventViewer : public TRestEveEventViewer {
   private:
    TRestGeant4Event* fG4Event = nullptr;
    const TRestGeant4Metadata* fG4Metadata = nullptr;

   public:
    /// \brief A track of the scene: a line through its hits.
    struct TrackLine {
        int trackID = 0;
        /// Track ID of the line it is nested under, 0 at the top level (a primary, or its parent not drawn)
        int parentID = 0;
        std::string title;                          ///< ID, particle, creator process and initial energy
        std::vector<ROOT::Math::XYZVector> points;  ///< The hits, in geometry units
        Color_t color = kWhite;
        Style_t lineStyle = 1;
        Width_t lineWidth = 1;
    };
    /// \brief The hits of one process, drawn as points.
    struct HitGroup {
        std::string process;  ///< Process name
        std::string type;     ///< Process type (Geant4 type name), the list of the group
        Color_t color = kBlack;
        Style_t markerStyle = 1;
        Size_t markerSize = 1;
        std::vector<ROOT::Math::XYZVector> points;  ///< In geometry units
    };
    /// \brief What AddEvent draws, without TEve.
    struct Scene {
        std::vector<TrackLine> tracks;       ///< In the order of the event
        std::vector<HitGroup> hits;          ///< In the order of the first hit of each process
        std::string text;                    ///< Event ID and primary origin
        ROOT::Math::XYZVector textPosition;  ///< Position of the text in mm (AddText scales it)
    };
    /// \brief The tracks and hits of an event as AddEvent draws them (see the class description).
    /// \param event Geant4 event.
    /// \param physicsInfo Names and types of the processes of the simulation.
    /// \param geomScale Factor from mm to the geometry units.
    static Scene GetScene(const TRestGeant4Event& event, const TRestGeant4PhysicsInfo& physicsInfo,
                          double geomScale = 1);

    /// \brief Resets the event (not owned, the one of AddEvent).
    void Initialize() override;
    /// \brief Removes the drawn event and the metadata.
    void DeleteCurrentEvent() override;
    /// \brief Draws a TRestGeant4Event: its tracks, hits and a text with the event ID and the primary
    /// origin (an error is printed if the event or its metadata is missing).
    void AddEvent(TRestEvent* event) override;

    /// \brief Adds a text near the position `at` (mm).
    void AddText(const std::string& text, ROOT::Math::XYZVector at);

    // Constructor
    /// \brief Viewer without event (Initialize).
    TRestGeant4EventViewer();
    // Destructor
    ~TRestGeant4EventViewer() override;
};
#endif
