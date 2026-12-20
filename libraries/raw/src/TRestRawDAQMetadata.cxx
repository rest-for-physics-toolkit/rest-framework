/// \class TRestRawDAQMetadata
/// Configuration of the data taking of restDAQ (packages/restDAQ), stored in each file it writes.
///
/// The run (numbers, tags, runInfo, output file) is the TRestRun of the same configuration.
/// `updateRate` is raised to 1 s if smaller, and an invalid `maxFileSize` throws in LoadConfig.
///
///     daq:
///       class: "TRestRawDAQMetadata"
///       verbose: "info"           # silent, info or debug (also the `verbose` command of femclient)
///       electronics: "FEMINOS"    # ARC, FEMINOS or DCC
///       fems:
///         - id: 0
///           IP: "192.168.10.2"
///       # DCC: the FECs read by each FEM
///       #   - id: 0
///       #     IP: "192.168.10.13"
///       #     FECs: [0, 1, 2]
///       TCM: "192.168.10.1"       # only for femclient --tcm
///       nEvents: 0                # events of a run, 0: no limit
///       time: 0 s                 # duration of a run, 0: no limit
///       maxFileSize: "1GB"        # a new subrun (file) when reached
///       updateRate: 5 s           # rate printout and Prometheus update
///       prometheusAddress: "0.0.0.0:8080"

#include "TRestRawDAQMetadata.h"

#include <algorithm>
#include <stdexcept>

#include "TRestLogManager.h"

namespace {
const bool kFieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestRawDAQFEM>("id", &TRestRawDAQFEM::fId);
    reg.RegisterField<TRestRawDAQFEM>("IP", &TRestRawDAQFEM::fIP);
    reg.RegisterField<TRestRawDAQFEM>("FECs", &TRestRawDAQFEM::fFECs);

    reg.RegisterField<TRestRawDAQMetadata>("electronics", &TRestRawDAQMetadata::fElectronics);
    reg.RegisterField<TRestRawDAQMetadata>("fems", &TRestRawDAQMetadata::fFEMs);
    reg.RegisterField<TRestRawDAQMetadata>("TCM", &TRestRawDAQMetadata::fTCM);
    reg.RegisterField<TRestRawDAQMetadata>("nEvents", &TRestRawDAQMetadata::fNEvents);
    reg.RegisterField<TRestRawDAQMetadata>("time", &TRestRawDAQMetadata::fTime);
    reg.RegisterField<TRestRawDAQMetadata>("maxFileSize", &TRestRawDAQMetadata::fMaxFileSize);
    reg.RegisterField<TRestRawDAQMetadata>("updateRate", &TRestRawDAQMetadata::fUpdateRate);
    reg.RegisterField<TRestRawDAQMetadata>("prometheusAddress", &TRestRawDAQMetadata::fPrometheusAddress);

    MetadataClassRegistry::Instance().Register(
        "TRestRawDAQMetadata", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestRawDAQMetadata>(instanceName, params);
        });
    return true;
}();
}  // namespace

TRestRawDAQFEM::TRestRawDAQFEM() : TRestMetadata() { fName = "TRestRawDAQFEM"; }

TRestRawDAQFEM::TRestRawDAQFEM(const std::string& name, const YAML::Node& node) : TRestMetadata(name, node) {
    LoadConfig();
}

void TRestRawDAQFEM::LoadConfig() {
    UpdateParamsFromYAML<TRestRawDAQFEM>(fNode);
    UpdateYAMLFromParams<TRestRawDAQFEM>(fNode);
}

TRestRawDAQMetadata::TRestRawDAQMetadata() : TRestMetadata() { fName = "TRestRawDAQMetadata"; }

TRestRawDAQMetadata::TRestRawDAQMetadata(const std::string& instanceName, const YAML::Node& node)
    : TRestMetadata(instanceName, node) {
    LoadConfig();
}

TRestRawDAQMetadata::TRestRawDAQMetadata(const std::string& fileName, const std::string& sectionName)
    : TRestMetadata(fileName, sectionName) {
    LoadConfig();
}

void TRestRawDAQMetadata::LoadConfig() {
    UpdateParamsFromYAML<TRestRawDAQMetadata>(fNode);
    if (fUpdateRate < 1e6) fUpdateRate = 1e6;  // at least 1 s
    GetMaxFileSizeBytes();                     // throws if not valid
    UpdateYAMLFromParams<TRestRawDAQMetadata>(fNode);
}

void TRestRawDAQMetadata::PrintMetadata() const {
    RESTMetadata << "=== TRestRawDAQMetadata: " << fName << " ===" << RESTendl;
    RESTMetadata << " - Electronics: " << fElectronics << RESTendl;
    for (const auto& fem : fFEMs) {
        std::string fecs;
        for (const int fec : fem.fFECs) fecs += " " + std::to_string(fec);
        RESTMetadata << " - FEM " << fem.fId << ": " << fem.fIP << (fecs.empty() ? "" : ", FECs" + fecs)
                     << RESTendl;
    }
    if (!fTCM.empty()) RESTMetadata << " - TCM: " << fTCM << RESTendl;
    RESTMetadata << " - Events: " << fNEvents << ", time: " << GetMaxTimeSeconds()
                 << " s (0: no limit), max file size: " << fMaxFileSize << RESTendl;
    RESTMetadata << " - Update rate: " << GetUpdateRateSeconds() << " s, Prometheus: " << fPrometheusAddress
                 << RESTendl;
}
