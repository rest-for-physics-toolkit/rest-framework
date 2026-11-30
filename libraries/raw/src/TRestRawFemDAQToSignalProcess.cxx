#include "TRestRawFemDAQToSignalProcess.h"

#include <TBranch.h>
#include <TFile.h>
#include <TObjString.h>
#include <TTree.h>

#include <iostream>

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

    if (!fNode || fNode.IsNull()) {
        RESTError << "TRestRawFemDAQToSignalProcess::LoadConfig YAML node is missing" << RESTendl;
        return;
    }

    UpdateParamsFromYAML<TRestRawFemDAQToSignalProcess>(fNode);
    // Sync resolved parameters to the node
    UpdateYAMLFromParams<TRestRawFemDAQToSignalProcess>(fNode);
}

/// \brief Opens input trees, imports run timing metadata, and prepares branch bindings.
void TRestRawFemDAQToSignalProcess::InitProcess() {
    std::string inputFilename = fInputFileName;
    if ((inputFilename.empty() || inputFilename == "Null") && fRunInfo) {
        inputFilename = fRunInfo->GetInputFileName();
    }
    if (inputFilename.empty() || inputFilename == "Null") {
        throw std::runtime_error(
            "TRestRawFemDAQToSignalProcess: missing input file in process config and TRestRun");
    }

    if (inputFilename.size() < 5 || inputFilename.substr(inputFilename.size() - 5) != ".root") {
        throw std::runtime_error("TRestRawFemDAQToSignalProcess: Input file is not a root file");
    }

    fInputFile = TFile::Open(inputFilename.c_str(), "READ");
    if (!fInputFile || fInputFile->IsZombie()) {
        throw std::runtime_error("TRestRawFemDAQToSignalProcess: Error opening input file " + inputFilename);
    }
    fInputFile->cd();

    fInputTree = fInputFile->Get<TTree>("SignalEvent");
    if (!fInputTree) {
        throw std::runtime_error("TRestRawFemDAQToSignalProcess: Error opening 'SignalEvent' tree");
    }

    TObjString* tsObj = (TObjString*)fInputFile->Get("startTime");
    TObjString* etObj = (TObjString*)fInputFile->Get("endTime");
    if (tsObj && fRunInfo) {
        double startTimestamp = std::stod(tsObj->GetString().Data());
        fRunInfo->SetStartTimeStamp(startTimestamp);
    }
    if (etObj && fRunInfo) {
        double endTimestamp = std::stod(etObj->GetString().Data());
        fRunInfo->SetEndTimeStamp(endTimestamp);
    }

    if (fUseFeminosDaqRunInfo) {
        TObjString* yamlConfigObj = (TObjString*)fInputFile->Get("RunConfigYAML");
        TObjString* yamlfNameObj = (TObjString*)fInputFile->Get("yaml_fileName");

        if (yamlConfigObj && fRunInfo) {
            std::string yamlConfig = yamlConfigObj->GetString().Data();
            std::cout << "Config YAML: " << yamlConfig << std::endl;
            YAML::Node config = YAML::Load(yamlConfig);
            if (config["run"]) {
                YAML::Node runNode = config["run"];
                if (runNode["tag"]) fRunInfo->SetRunTag(runNode["tag"].as<std::string>());
                if (runNode["type"]) fRunInfo->SetRunType(runNode["type"].as<std::string>());
            }
        }

        if (yamlfNameObj) {
            std::string fileName = yamlfNameObj->GetString().Data();
            std::cout << "Config fileName: " << fileName << std::endl;
        }
    }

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
    std::vector<int> ids(entries);
    long long firstEntry = 0;
    if (fFixEventIDs) {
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

    if (fSignalIds && fSignalValues) {
        for (size_t i = 0; i < fSignalIds->size(); i++) {
            const auto id = fSignalIds->at(i);
            std::vector<short> samples;
            samples.reserve(512);

            for (int j = 0; j < 512; j++) {
                if ((i * 512 + j) < fSignalValues->size()) {
                    samples.push_back(short(fSignalValues->at(i * 512 + j)));
                }
            }
            sigEvent->AddSignal(id, samples);
        }
    }

    fInputTreeEntry++;
    return true;
}

/// \brief Updates run time range and releases opened ROOT resources.
void TRestRawFemDAQToSignalProcess::EndProcess() {
    if (fSetRunStartEndFromEvents && fRunInfo) {
        fRunInfo->SetStartTimeStamp(fStartTimestamp);
        fRunInfo->SetEndTimeStamp(fEndTimestamp);
    }

    if (fInputFile) {
        fInputFile->Close();
        delete fInputFile;
        fInputFile = nullptr;
    }
}
