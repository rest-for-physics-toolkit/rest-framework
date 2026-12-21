/// \class TRestRawFemDAQToSignalProcess
/// Converts the ROOT files of the old FEMDAQ (tree `SignalEvent`, before restDAQ) into REST raw
/// signal events. The files of restDAQ are REST files, read directly.
///
/// The input is `inputFileName` of the process or, if empty, the one of the TRestRun (a .root file). From
/// the branches `eventID`, `timestamp`, `signalsID` and `pulses` (the samples of the signals one after the
/// other, the same number for each: 512 in the FEMDAQ files; an entry whose samples are not a multiple of its
/// signals is an error) of each entry it builds one event. The run start and end times are taken from the
/// `startTime` and `endTime` strings of the file (if present; an error if they are not numbers); with
/// `useFeminosDaqRunInfo` the run tag and type are taken from the `run` section of the `RunConfigYAML` string
/// of the file; with `setRunStartEndFromEvents` the start and end times are the ones of the first and last
/// events (those of the file if no event is read). With `fixEventIDs` (default), the key (event ID, subevent
/// ID) is unique in the file, as the combination of datasets needs: if the event counter of the DAQ restarts
/// in the file (an ID smaller than the previous one, e.g. 0 to 4, then 1, 2, 3...), the entries before the
/// last restart are discarded; an entry with the ID of the previous one (a FEM restarted its counter, still
/// synchronized) is kept with the subevent ID 1 (2... if repeated again). Both with a warning. No
/// observables.
///
/// Example:
/// \code
/// femDAQToSignal:
///   class: "TRestRawFemDAQToSignalProcess"
///   inputFileName: ""                  # empty: inputFileName of the run
///   useFeminosDaqRunInfo: true
///   setRunStartEndFromEvents: false
///   fixEventIDs: true                  # unique event IDs (restarts and repeated IDs of the DAQ)
/// \endcode

#include "TRestRawFemDAQToSignalProcess.h"

#include <TBranch.h>
#include <TFile.h>
#include <TObjString.h>
#include <TTree.h>

#include <algorithm>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>

#include "TRestRawInputFile.h"
#include "TRestRawSignalEvent.h"
#include "TRestRun.h"

using namespace std;

static const bool TRestRawFemDAQToSignalProcess_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestRawFemDAQToSignalProcess>("inputFileName",
                                                     &TRestRawFemDAQToSignalProcess::fInputFileName);
    reg.RegisterField<TRestRawFemDAQToSignalProcess>("useFeminosDaqRunInfo",
                                                     &TRestRawFemDAQToSignalProcess::fUseFeminosDaqRunInfo);
    reg.RegisterField<TRestRawFemDAQToSignalProcess>(
        "setRunStartEndFromEvents", &TRestRawFemDAQToSignalProcess::fSetRunStartEndFromEvents);
    reg.RegisterField<TRestRawFemDAQToSignalProcess>("fixEventIDs",
                                                     &TRestRawFemDAQToSignalProcess::fFixEventIDs);
    return true;
}();

// Registration in MetadataClassRegistry
namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestRawFemDAQToSignalProcess", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestRawFemDAQToSignalProcess>(instanceName, params);
        });
    return true;
}();
}  // namespace

/// \brief Default constructor for FEMDAQ-to-signal conversion.
TRestRawFemDAQToSignalProcess::TRestRawFemDAQToSignalProcess() : TRestEventProcess() {
    fName = "TRestRawFemDAQToSignalProcess";
}

/// \brief Constructor from an in-memory YAML node.
TRestRawFemDAQToSignalProcess::TRestRawFemDAQToSignalProcess(const std::string& instanceName,
                                                             const YAML::Node& node)
    : TRestEventProcess(instanceName, node) {
    LoadConfig();
}

/// \brief Constructor from a file and YAML section name.
TRestRawFemDAQToSignalProcess::TRestRawFemDAQToSignalProcess(const std::string& fileName,
                                                             const std::string& sectionName)
    : TRestEventProcess(fileName, sectionName) {
    LoadConfig();
}

/// \brief Loads process parameters and synchronizes resolved values back to YAML.
void TRestRawFemDAQToSignalProcess::LoadConfig() {
    TRestEventProcess::LoadConfig();

    UpdateParamsFromYAML<TRestRawFemDAQToSignalProcess>(fNode);
    // Sync resolved parameters to the node
    UpdateYAMLFromParams<TRestRawFemDAQToSignalProcess>(fNode);
}

/// \brief Opens input trees, imports run timing metadata, and prepares branch bindings.
void TRestRawFemDAQToSignalProcess::InitProcess() {
    const std::string context = "TRestRawFemDAQToSignalProcess";
    const std::string inputFilename = TRestRawInputFile::Resolve(context, fRunInfo, ".root", fInputFileName);
    fInputFile = TRestRawInputFile::OpenRoot(context, inputFilename);
    fInputFile->cd();

    fInputTree = fInputFile->Get<TTree>("SignalEvent");
    if (!fInputTree) {
        throw std::runtime_error("TRestRawFemDAQToSignalProcess: Error opening 'SignalEvent' tree");
    }

    // The times of the file (strings with a number of seconds)
    const auto readTime = [&](const char* name) -> std::optional<double> {
        const auto* text = fInputFile->Get<TObjString>(name);
        if (!text) return std::nullopt;
        const std::string value = text->GetString().Data();
        try {
            size_t used = 0;
            const double time = std::stod(value, &used);
            if (value.find_first_not_of(" \t\r\n", used) == std::string::npos) return time;
        } catch (const std::exception&) {
        }
        throw std::runtime_error(context + ": the " + name + " of " + inputFilename + " is not a number: '" +
                                 value + "'");
    };
    const auto startTime = readTime("startTime");
    const auto endTime = readTime("endTime");
    if (startTime && fRunInfo) fRunInfo->SetStartTimeStamp(*startTime);
    if (endTime && fRunInfo) fRunInfo->SetEndTimeStamp(*endTime);

    if (fUseFeminosDaqRunInfo) {
        TObjString* yamlConfigObj = (TObjString*)fInputFile->Get("RunConfigYAML");
        TObjString* yamlfNameObj = (TObjString*)fInputFile->Get("yaml_fileName");

        if (yamlConfigObj && fRunInfo) {
            std::string yamlConfig = yamlConfigObj->GetString().Data();
            RESTInfo << context << ": configuration of the DAQ: " << yamlConfig << RESTendl;
            YAML::Node config = YAML::Load(yamlConfig);
            if (config["run"]) {
                YAML::Node runNode = config["run"];
                if (runNode["tag"]) fRunInfo->SetRunTag(runNode["tag"].as<std::string>());
                if (runNode["type"]) fRunInfo->SetRunType(runNode["type"].as<std::string>());
            }
        }

        if (yamlfNameObj) {
            std::string fileName = yamlfNameObj->GetString().Data();
            RESTInfo << context << ": configuration file of the DAQ: " << fileName << RESTendl;
        }
    }

    // The times of the events read in this run (a process initialised again starts over)
    fStartTimestamp = std::numeric_limits<double>::max();
    fEndTimestamp = 0;
    fInputTree->SetBranchAddress("timestamp", &fTimestamp);
    fInputTree->SetBranchAddress("signalsID", &fSignalIds);
    fInputTree->SetBranchAddress("pulses", &fSignalValues);
    fInputTree->SetBranchAddress("eventID", &fEventID);

    // The entries read. With fixEventIDs, so that the key (event ID, subevent ID) is unique in the file:
    //  - a restart of the event counter of the DAQ (an ID smaller than the previous one; IAXO-D1 run 334: the
    //    IDs 0 to 4, then 1, 2, 3..., two sequences of events at the start of the acquisition): the entries
    //    before the last restart are discarded;
    //  - an entry with the ID of the previous one (IAXO-D1 run 336: the FEM of the vetoes restarted its
    //    counter and its clock, still synchronized with the other one, the event is good): kept, with the
    //    subevent ID 1 (2... if repeated again).
    const long long entries = fInputTree->GetEntries();
    std::vector<int> ids;
    long long firstEntry = 0;
    if (fFixEventIDs) {
        ids.resize(entries);
        TBranch* idBranch = fInputTree->GetBranch("eventID");
        for (long long n = 0; n < entries; n++) {
            idBranch->GetEntry(n);
            ids[n] = fEventID;
            if (n > 0 && ids[n] < ids[n - 1]) firstEntry = n;
        }
    }
    fEntries.clear();
    fSubIDs.clear();
    long long repeated = 0;
    for (long long n = firstEntry; n < entries; n++) {
        int subID = 0;
        if (fFixEventIDs && n > firstEntry && ids[n] == ids[n - 1]) {
            subID = fSubIDs.back() + 1;
            repeated++;
        }
        fEntries.push_back(n);
        fSubIDs.push_back(subID);
    }
    if (firstEntry > 0) {
        RESTWarning << "TRestRawFemDAQToSignalProcess: the event counter restarts at the entry " << firstEntry
                    << " of " << inputFilename << ": the " << firstEntry << " entries before it are discarded"
                    << RESTendl;
    }
    if (repeated > 0) {
        RESTWarning << "TRestRawFemDAQToSignalProcess: " << repeated << " entries of " << inputFilename
                    << " with the event ID of the previous one: kept with a subevent ID > 0" << RESTendl;
    }
    fInputTreeEntry = 0;
}

/// \brief Converts one tree entry into a TRestRawSignalEvent and fills per-channel samples.
bool TRestRawFemDAQToSignalProcess::ProcessEvent(const TRestEvent& input, TRestEvent& output) {
    if (fInputTreeEntry >= (long long)fEntries.size()) {
        return false;  // EOF reached
    }

    auto* sigEvent = dynamic_cast<TRestRawSignalEvent*>(&output);
    if (!sigEvent) {
        throw std::runtime_error("TRestRawFemDAQToSignalProcess: output is not a TRestRawSignalEvent");
    }

    sigEvent->Initialize();

    fInputTree->GetEntry(fEntries[fInputTreeEntry]);

    sigEvent->SetID(fEventID);
    sigEvent->SetSubID(fSubIDs[fInputTreeEntry]);
    sigEvent->SetTime(fTimestamp);

    if (fTimestamp < fStartTimestamp) fStartTimestamp = fTimestamp;
    if (fTimestamp > fEndTimestamp) fEndTimestamp = fTimestamp;

    // The samples of the signals one after the other, the same number for each (512 in the FEMDAQ files)
    if (fSignalIds && fSignalValues && !fSignalIds->empty()) {
        const size_t nSignals = fSignalIds->size();
        if (fSignalValues->empty() || fSignalValues->size() % nSignals != 0) {
            throw std::runtime_error(
                "TRestRawFemDAQToSignalProcess: the entry " + std::to_string(fEntries[fInputTreeEntry]) +
                " (event " + std::to_string(fEventID) + ") has " + std::to_string(fSignalValues->size()) +
                " samples for " + std::to_string(nSignals) + " signals");
        }
        const size_t nSamples = fSignalValues->size() / nSignals;
        for (size_t i = 0; i < nSignals; i++) {
            const auto first = fSignalValues->begin() + i * nSamples;
            std::vector<short> samples(nSamples);
            std::transform(first, first + nSamples, samples.begin(), [](auto value) { return short(value); });
            sigEvent->AddSignal(fSignalIds->at(i), samples);
        }
    }

    fInputTreeEntry++;
    return true;
}

/// \brief Updates run time range and releases opened ROOT resources.
void TRestRawFemDAQToSignalProcess::EndProcess() {
    // Without events read, the times of the file are kept
    if (fSetRunStartEndFromEvents && fRunInfo && fStartTimestamp <= fEndTimestamp) {
        fRunInfo->SetStartTimeStamp(fStartTimestamp);
        fRunInfo->SetEndTimeStamp(fEndTimestamp);
    }

    fInputTree = nullptr;
    fInputFile.reset();
}
