#include "TRestHaloMetadata.h"

#include <stdexcept>

#include "TRestLogManager.h"

namespace {
const bool kRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestHaloMetadata>("integrationTime", &TRestHaloMetadata::fIntegrationTime);
    reg.RegisterField<TRestHaloMetadata>("framesPerSpectrum", &TRestHaloMetadata::fFramesPerSpectrum);
    reg.RegisterField<TRestHaloMetadata>("resolutionBandwidth", &TRestHaloMetadata::fResolutionBandwidth);
    reg.RegisterField<TRestHaloMetadata>("referencePower", &TRestHaloMetadata::fReferencePower);
    reg.RegisterField<TRestHaloMetadata>("preamplifier", &TRestHaloMetadata::fPreamplifier);
    reg.RegisterField<TRestHaloMetadata>("centerFrequency", &TRestHaloMetadata::fCenterFrequency);
    reg.RegisterField<TRestHaloMetadata>("attenuation", &TRestHaloMetadata::fAttenuation);
    reg.RegisterField<TRestHaloMetadata>("calibrationFile", &TRestHaloMetadata::fCalibrationFile);
    reg.RegisterField<TRestHaloMetadata>("savitzkyGolay", &TRestHaloMetadata::fSavitzkyGolay);

    MetadataClassRegistry::Instance().Register(
        "TRestHaloMetadata", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestHaloMetadata>(instanceName, params);
        });
    return true;
}();
}  // namespace

TRestHaloMetadata::TRestHaloMetadata() : TRestMetadata() { fName = "TRestHaloMetadata"; }

TRestHaloMetadata::TRestHaloMetadata(const std::string& instanceName, const YAML::Node& node)
    : TRestMetadata(instanceName, node) {
    LoadConfig();
}

TRestHaloMetadata::TRestHaloMetadata(const std::string& fileName, const std::string& sectionName)
    : TRestMetadata(fileName, sectionName) {
    LoadConfig();
}

void TRestHaloMetadata::LoadConfig() {
    UpdateParamsFromYAML<TRestHaloMetadata>(fNode);
    if (fIntegrationTime < 0 || fFramesPerSpectrum < 0 || fResolutionBandwidth < 0) {
        throw std::runtime_error(
            "TRestHaloMetadata: integrationTime, framesPerSpectrum and resolutionBandwidth cannot be "
            "negative");
    }
    UpdateYAMLFromParams<TRestHaloMetadata>(fNode);
}

void TRestHaloMetadata::PrintMetadata() const {
    using REST_Units::FormatAs;
    RESTMetadata << "=== TRestHaloMetadata: " << fName << " ===" << RESTendl;
    RESTMetadata << " - Integration time: " << FormatAs(fIntegrationTime.value, REST_Units::Time) << RESTendl;
    RESTMetadata << " - Frames per spectrum: " << fFramesPerSpectrum << RESTendl;
    RESTMetadata << " - Resolution bandwidth: " << FormatAs(fResolutionBandwidth.value, REST_Units::Frequency)
                 << RESTendl;
    RESTMetadata << " - Reference power: " << fReferencePower << " dBm" << RESTendl;
    RESTMetadata << " - Preamplifier: " << (fPreamplifier ? "on" : "off") << RESTendl;
    RESTMetadata << " - Center frequency: " << FormatAs(fCenterFrequency.value, REST_Units::Frequency)
                 << RESTendl;
    RESTMetadata << " - Attenuation: " << fAttenuation << " dB" << RESTendl;
    if (!fCalibrationFile.empty()) RESTMetadata << " - Calibration file: " << fCalibrationFile << RESTendl;
    if (!fSavitzkyGolay.empty()) RESTMetadata << " - Savitzky-Golay: " << fSavitzkyGolay << RESTendl;
}
