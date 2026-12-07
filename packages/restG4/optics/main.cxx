/// \file main.cxx
/// \brief restG4Optics: optical response tables computed with the optical physics of Geant4, from a
/// TRestGeant4OpticsManager configuration (packages/restG4/README.md, "restG4Optics").
///
///    restG4Optics config.yaml [--set name=value ...] [--threads N]
///    restG4Optics --version
///
/// * **--set** name=value: a parameter of the `parameters` section (also of the GDML constants and entities),
///   for this execution (repeatable).
/// * **--threads** N: worker threads of Geant4 (default 0: serial); the response is the same.
/// * **--version**: the version of the code (also printed at the start and stored in the response file).
///
/// The `gdml` is relative to the configuration file, the `responseFile` to the launch directory. A response
/// already in the response file is skipped unless `overwrite: true`. The exit code is 1 on an error.

#include <TFile.h>
#include <TRestGeant4OpticsManager.h>
#include <TRestSystemOfUnits.h>
#include <TRestVersion.h>
#include <TRestYAMLUtils.h>

#include <G4Version.hh>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>

#include "OpticsSimulation.h"

namespace {
constexpr auto kUsage = "Usage: restG4Optics <config.yaml> [--set name=value ...] [--threads N] | --version";

/// Whether the response file already has the response
bool HasResponse(const std::string& fileName, const std::string& name) {
    if (!std::filesystem::exists(fileName)) return false;
    std::unique_ptr<TFile> file(TFile::Open(fileName.c_str(), "READ"));
    return file && !file->IsZombie() && file->Get(name.c_str()) != nullptr;
}
}  // namespace

int main(int argc, char* argv[]) {
    if (argc == 2 && std::string(argv[1]) == "--version") {
        std::cout << REST_Version::GetSummary() << std::endl;
        return 0;
    }
    if (argc < 2 || std::string(argv[1]).rfind("--", 0) == 0) {
        std::cerr << kUsage << std::endl;
        return 1;
    }
    std::cout << REST_Version::GetSummary() << std::endl;
    REST_Units::SetGeoManagerDefaultUnits();

    try {
        std::map<std::string, std::string> parameters;
        int threads = 0;
        for (int i = 2; i < argc; i++) {
            const std::string argument = argv[i];
            if (argument == "--set" && i + 1 < argc) {
                TRestYAMLUtils::AddParameterOverride(parameters, argv[++i]);
            } else if (argument == "--threads" && i + 1 < argc) {
                char* end = nullptr;
                threads = std::strtol(argv[++i], &end, 10);
                if (*end != '\0' || threads < 0)
                    throw std::runtime_error("--threads: a number >= 0 expected");
            } else {
                throw std::runtime_error("unknown argument '" + argument + "', " + kUsage);
            }
        }
        const std::string configFile = argv[1];
        const YAML::Node config = TRestYAMLUtils::OpenConfigFile(configFile, parameters);
        const auto section = TRestYAMLUtils::GetMetadataClass(config, "TRestGeant4OpticsManager");
        if (!section.second) {
            throw std::runtime_error("no section of class TRestGeant4OpticsManager in " + configFile);
        }
        TRestGeant4OpticsManager manager(section.first, section.second);
        manager.CheckConfig();
        manager.PrintMetadata();

        const std::string name = manager.GetResponseName();
        if (!manager.fOverwrite && HasResponse(manager.fResponseFile, name)) {
            std::cout << "restG4Optics: the response " << name << " is already in " << manager.fResponseFile
                      << " (overwrite: true to compute it again)" << std::endl;
            TRestYAMLUtils::CheckParametersUsed();
            return 0;
        }

        // The GDML relative to the configuration, as in restG4
        std::filesystem::path gdml(manager.fGdml);
        const auto configDirectory = std::filesystem::path(configFile).parent_path();
        if (gdml.is_relative() && !configDirectory.empty()) gdml = configDirectory / gdml;

        YAML::Node geometry;
        const auto start = std::chrono::steady_clock::now();
        const auto response = SimulateOpticalResponse(manager, gdml.string(), threads, geometry);
        const double seconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        // The configuration and the geometry read: a parameter used by none of them is an error (a typo)
        TRestYAMLUtils::CheckParametersUsed();

        YAML::Node metadata;
        metadata["configuration"] = YAML::Clone(manager.GetYAMLNode());
        metadata["response"] = manager.fFibre ? "fibre" : "scintillator";
        metadata["geometry"] = geometry;
        YAML::Node generator;
        generator["program"] = std::string("Geant4 ") + G4Version + " optical physics (restG4Optics)";
        const std::time_t now = std::time(nullptr);
        char date[32];
        std::strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", std::localtime(&now));
        generator["date"] = date;
        generator["code"] = REST_Version::GetSummary();
        generator["seconds"] = seconds;
        metadata["generator"] = generator;

        const std::filesystem::path output(manager.fResponseFile);
        if (output.has_parent_path()) std::filesystem::create_directories(output.parent_path());
        std::unique_ptr<TFile> file(TFile::Open(manager.fResponseFile.c_str(), "UPDATE"));
        if (!file || file->IsZombie()) {
            throw std::runtime_error("cannot open the response file " + manager.fResponseFile);
        }
        response.Write(file.get(), name, metadata, manager.fTimeBins);
        file->Close();
        std::cout << "restG4Optics: response " << name << " written to " << manager.fResponseFile << " in "
                  << seconds << " s" << std::endl;
    } catch (const std::exception& error) {
        std::cerr << "restG4Optics: " << error.what() << std::endl;
        return 1;
    }
    return 0;
}
