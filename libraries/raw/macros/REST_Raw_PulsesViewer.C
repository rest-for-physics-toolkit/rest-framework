#include <string>

#include "TRestBrowser.h"
#include "TRestLogManager.h"

/// \brief Opens a raw signal file in the event browser (TRestBrowser, formerly DrawPulses of FEMDAQ) with
/// the signals of each event in a pad per group of signal IDs: the plot option "group=N" of
/// TRestRawSignalEvent::DrawEvent, by default 72, an ASIC of the Feminos cards (signal ID = channel + 72 ASIC
/// + 288 card, as written by femclient and TRestRawMultiFEMINOSToSignalProcess). The option can be changed
/// in the browser (e.g. "group=72 0-287" for the first card); a file being taken is followed with
/// REST_DAQViewer.
///
/// \param fileName REST file with the tree TRestRawSignalEvent (empty: choose it with the open file button).
/// \param group Signal IDs per pad (0: all the signals in one pad).
/// \return 0 on success, 1 if the file cannot be opened.
///
/// Usage in restRoot:
/// \code
/// restRoot
/// [0] REST_Raw_PulsesViewer("RawSignals.root")
/// \endcode
int REST_Raw_PulsesViewer(const std::string& fileName = "", int group = 72) {
    auto* browser = new TRestBrowser("TRestEventViewer");
    if (!fileName.empty() && !browser->OpenFile(fileName)) {
        RESTError << "REST_Raw_PulsesViewer: could not open " << fileName << RESTendl;
        return 1;
    }
    browser->SetPlotOption(group > 0 ? "group=" + std::to_string(group) : "");
    return 0;
}
