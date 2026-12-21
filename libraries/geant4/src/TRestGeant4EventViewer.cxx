#include "TRestGeant4EventViewer.h"

#include <TEveManager.h>
#include <TEvePointSet.h>
#include <TEveStraightLineSet.h>
#include <TEveText.h>

#include <set>

#include "TRestGeant4Event.h"
#include "TRestGeant4Metadata.h"
#include "TRestGeant4Track.h"
#include "TRestTools.h"

using namespace std;
using XYZVector = ROOT::Math::XYZVector;

TRestGeant4EventViewer::TRestGeant4EventViewer() { Initialize(); }

TRestGeant4EventViewer::~TRestGeant4EventViewer() {
    // TRestGeant4EventViewer destructor
}

void TRestGeant4EventViewer::Initialize() {
    // The event is not owned: it is the one given to AddEvent
    fG4Event = nullptr;
}

void TRestGeant4EventViewer::DeleteCurrentEvent() {
    TRestEveEventViewer::DeleteCurrentEvent();
    fG4Event = nullptr;
    fG4Metadata = nullptr;
}

namespace {
struct TrackVisualConfiguration {
    Color_t fColor = kWhite;
    Style_t fLineStyle = 1;
    Width_t fLineWidth = 4.0;
};

TrackVisualConfiguration GetTrackVisualConfiguration(const TRestGeant4Track& track) {
    auto config = TrackVisualConfiguration();

    const auto particleName = track.GetParticleName();

    if (particleName == "geantino") {
        config.fColor = kRed;
        config.fLineStyle = 9;
        config.fLineWidth = 2;
        return config;
    }

    if (particleName.find('-') != std::string::npos) {
        config.fColor = kMagenta;
    } else if (particleName.find('+') != std::string::npos) {
        config.fColor = kAzure;
    }

    if (particleName == "neutron") {
        config.fColor = kOrange;
    } else if (particleName == "gamma") {
        config.fColor = kGreen;
    } else if (particleName == "e-") {
        config.fColor = kRed;
    } else if (particleName == "mu-") {
        config.fColor = kGray;
    } else if (particleName == "alpha") {
        config.fColor = kYellow;
    }

    Width_t width = TMath::Log10(track.GetInitialEnergy() / 10);
    width = (width > 10 ? 10 : width);
    width = (width < 1 ? 1 : width);

    // At least 1, a track below 10 keV had a width <= 0 and was not drawn
    config.fLineWidth = width;

    if (track.GetCreatorProcess() == "nCapture") {
        config.fLineStyle = 2;
    }

    return config;
}

struct HitsVisualConfiguration {
    Color_t fColor = kBlack;
    Style_t fMarkerStyle = 1;
    Size_t fMarkerSize = 1.0;
};

HitsVisualConfiguration GetHitsVisualConfiguration(const std::string& processName,
                                                   const std::string& processType) {
    auto config = HitsVisualConfiguration();

    // By process type (Geant4 type name), then by process name
    if (processType == "Electromagnetic") {
        config.fColor = kRed;
    }

    if (processName == "Transportation") {
        config.fColor = kWhite;
    } else if (processName == "Init") {
        config.fColor = kWhite;
    } else if (processName == "hadElastic") {
        config.fColor = kOrange;
    } else if (processName == "neutronInelastic") {
        config.fColor = kGreen;
        config.fMarkerStyle = 4;
    } else if (processName == "nCapture") {
        config.fColor = kBlue;
        config.fMarkerStyle = 2;
        config.fMarkerSize = 4.0;
    }

    return config;
}

}  // namespace

TRestGeant4EventViewer::Scene TRestGeant4EventViewer::GetScene(const TRestGeant4Event& event,
                                                               const TRestGeant4PhysicsInfo& physicsInfo,
                                                               double geomScale) {
    Scene scene;
    std::set<int> drawnTracks;
    std::map<std::string, size_t> groupOfProcess;
    const int nTracks = event.GetNumberOfTracks();
    for (int i = 0; i < nTracks; ++i) {
        const auto track = event.GetTrack(i);
        if (track.GetInitialEnergy() < 1.0 || track.GetLength() < 0.1) continue;

        TrackLine line;
        line.trackID = track.GetTrackID();
        line.parentID = drawnTracks.count(track.GetParentID()) ? track.GetParentID() : 0;
        line.title =
            TRestTools::Format("ID %d | %s | Created by %s | KE: %s", track.GetTrackID(),
                               track.GetParticleName().c_str(), track.GetCreatorProcess().c_str(),
                               REST_Units::FormatAs(track.GetInitialEnergy(), REST_Units::Energy).c_str());
        const auto config = GetTrackVisualConfiguration(track);
        line.color = config.fColor;
        line.lineStyle = config.fLineStyle;
        line.lineWidth = config.fLineWidth;

        for (size_t j = 0; j < track.GetNumberOfHits(); ++j) {
            const XYZVector position = geomScale * track.GetHitPosition(j);
            line.points.push_back(position);

            const auto processName = physicsInfo.GetProcessName(track.GetHitProcess(j));
            auto group = groupOfProcess.find(processName);
            if (group == groupOfProcess.end()) {
                HitGroup hits;
                hits.process = processName;
                hits.type = physicsInfo.GetProcessType(processName);
                const auto hitsConfig = GetHitsVisualConfiguration(hits.process, hits.type);
                hits.color = hitsConfig.fColor;
                hits.markerStyle = hitsConfig.fMarkerStyle;
                hits.markerSize = hitsConfig.fMarkerSize;
                group = groupOfProcess.emplace(processName, scene.hits.size()).first;
                scene.hits.push_back(hits);
            }
            scene.hits[group->second].points.push_back(position);
        }
        drawnTracks.insert(line.trackID);
        scene.tracks.push_back(std::move(line));
    }

    if (nTracks > 0) {
        scene.textPosition = event.GetTrack(0).GetInitialPosition();
        const std::string subID =
            event.GetSubID() > 0 ? TRestTools::Format(" (SubID: %d)", event.GetSubID()) : "";
        scene.text = TRestTools::Format("Event ID: %d%s | Primary origin: (%4.2lf, %4.2lf, %4.2lf) mm",
                                        event.GetID(), subID.c_str(), scene.textPosition.X(),
                                        scene.textPosition.Y(), scene.textPosition.Z());
    } else {
        scene.text = TRestTools::Format("Event ID: %d | No tracks found", event.GetID());
    }
    return scene;
}

void TRestGeant4EventViewer::AddEvent(TRestEvent* event) {
    DeleteCurrentEvent();

    if (!event) {
        RESTError << "TRestGeant4EventViewer::AddEvent, received event is NULL!!!" << RESTendl;
        return;
    }

    fG4Event = dynamic_cast<TRestGeant4Event*>(event);
    if (!fG4Event) {
        RESTError << "TRestGeant4EventViewer::AddEvent, the event is a " << event->GetClassName()
                  << ", not a TRestGeant4Event" << RESTendl;
        return;
    }
    fEvent = fG4Event;
    fG4Metadata = fG4Event->GetGeant4Metadata();
    if (fG4Metadata == nullptr) {
        RESTError << "TRestGeant4EventViewer::AddEvent. No TRestGeant4Metadata found." << RESTendl;
        return;
    }
    // The geometry of the simulation (gGeoManager, given by the browser, may be another one, e.g. a readout)
    if (auto* geometry = fG4Metadata->GetGeant4GeometryInfo().GetGeometry()) SetGeometry(geometry);

    const auto scene = GetScene(*fG4Event, fG4Metadata->GetGeant4PhysicsInfo(), fGeomScale);

    auto trackList = new TEveElementList("Tracks");
    gEve->AddElement(trackList);
    auto hitsList = new TEveElementList("Hits");
    gEve->AddElement(hitsList);

    // Each track nested under the line of its parent
    std::map<int, TEveStraightLineSet*> lines;
    for (const auto& track : scene.tracks) {
        auto lineSet = new TEveStraightLineSet(track.title.c_str());
        for (size_t i = 0; i + 1 < track.points.size(); ++i) {
            const auto& from = track.points[i];
            const auto& to = track.points[i + 1];
            lineSet->AddLine(static_cast<float>(from.X()), static_cast<float>(from.Y()),
                             static_cast<float>(from.Z()), static_cast<float>(to.X()),
                             static_cast<float>(to.Y()), static_cast<float>(to.Z()));
        }
        lineSet->SetMainColor(track.color);
        lineSet->SetLineColor(track.color);
        lineSet->SetLineStyle(track.lineStyle);
        lineSet->SetLineWidth(track.lineWidth);
        lines[track.trackID] = lineSet;
        const auto parent = lines.find(track.parentID);
        gEve->AddElement(lineSet, track.parentID != 0 && parent != lines.end()
                                      ? static_cast<TEveElement*>(parent->second)
                                      : static_cast<TEveElement*>(trackList));
    }

    // The hits of each process, in a list per process type
    std::map<std::string, TEveElementList*> hitsType;
    for (const auto& group : scene.hits) {
        if (hitsType.count(group.type) == 0) {
            hitsType[group.type] = new TEveElementList(group.type.c_str());
            gEve->AddElement(hitsType[group.type], hitsList);
        }
        auto hitPoints = new TEvePointSet(group.process.c_str());
        hitPoints->SetMarkerColor(group.color);
        hitPoints->SetMarkerStyle(group.markerStyle);
        hitPoints->SetMarkerSize(group.markerSize);
        for (const auto& point : group.points) hitPoints->SetNextPoint(point.X(), point.Y(), point.Z());
        gEve->AddElement(hitPoints, hitsType[group.type]);
    }

    AddText(scene.text, scene.textPosition);

    Update();
}

void TRestGeant4EventViewer::AddText(const std::string& text, XYZVector at) {
    TEveText* evText = new TEveText(text.c_str());

    evText->SetName("Event title");
    evText->SetFontSize(12);

    evText->RefMainTrans().SetPos((at.X() + 15) * fGeomScale, (at.Y() + 15) * fGeomScale,
                                  (at.Z() + 15) * fGeomScale);

    gEve->AddElement(evText);
}
