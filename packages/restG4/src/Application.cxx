
#include "Application.h"

#include <TGeoManager.h>
#include <TROOT.h>
#include <TRandom.h>
#include <TRestGDMLParser.h>
#include <TRestGeant4CRY.h>
#include <TRestGeant4Event.h>
#include <TRestGeant4Manager.h>
#include <TRestGeant4Metadata.h>
#include <TRestGeant4PhysicsLists.h>
#include <TRestGeant4SpatialGenerator.h>
#include <TRestRun.h>
#include <TRestTools.h>
#include <TRestVersion.h>
#include <TRestYAMLUtils.h>

#include <regex>
#include <set>
#ifndef GEANT4_WITHOUT_G4RunManagerFactory
#include <G4MTRunManager.hh>
#include <G4RunManagerFactory.hh>
#endif

#include <CLHEP/Random/MixMaxRng.h>

#include <G4UImanager.hh>
#include <G4VSteppingVerbose.hh>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <limits>

#include "ActionInitialization.h"
#include "DetectorConstruction.h"
#include "G4Version.hh"
#include "PhysicsList.h"
#include "PrimaryGeneratorAction.h"
#include "SteppingVerbose.h"

using namespace std;

namespace {
// The events of a Geant4 run (nEvents), below the limit of int: G4MTRunManager::SetUpNEvents (Geant4 11.0)
// adds the events of the next block (the event modulo, at most sqrt(nEvents) ~ 46341) to the events
// processed in an int, which overflows in the last block of a run near the limit (G4Exception Run0115 in
// G4RNGHelper::GetSeed, the job aborted at its end). Also the events without nEvents (-e or --time only).
constexpr int kMaxGeant4Events = numeric_limits<int>::max() - 1000000;
}  // namespace

namespace CommandLineOptions {

void ShowUsage() {
    cout << "Usage example: restG4 example.yaml" << endl
         << "there are other convenient optional parameters that override the ones in the configuration file:"
         << endl
         << "\t--help (-h) | show usage (this text)" << endl
         << "\t--version | show the version of the code (also printed at the start and stored in the output)"
         << endl
         << "\t--config (-c) example.yaml | specify the YAML configuration file (same as calling restG4 "
            "example.yaml)"
         << endl
         << "\t--output (-o) output.root | specify output file" << endl
         << "\t--events (-n) nEvents | specify number of events to be processed (overrides nEvents of the "
            "configuration file)"
         << endl
         << "\t--entries (-e) | specify the requested number of entries. The simulation will stop after "
            "reaching this number of saved events. Final number may be larger"
         << endl
         << "\t--time timeLimit | Sets time limit for the simulation in the format '1h20m30s', '5m20s', "
            "'30s', ... If the time limit is reached before simulation ends, it will end the simulation and "
            "save to disk all events"
         << endl
         << "\t--geometry (-g) geometry.gdml | specify geometry file" << endl
         << "\t--seed (-s) seed | specify random seed (positive integer)" << endl
         << "\t--interactive (-i) | set interactive mode (disabled by default)" << endl
         << "\t--runNumber | explicitly set runNumber" << endl
         << "\t--set name=value | sets a parameter of the section `parameters` of the configuration for this "
            "execution (the file is not changed), repeatable"
         << endl
         << "\t--update-gdml | writes the parameters (with --set) in the constants and entities of the GDML "
            "files and exits without simulating"
         << endl
         << "\t--threads (-t, -j) | set the number of threads, also enables multithreading which is disabled "
            "by default"
         << endl;
}

void PrintOptions(const Options& options) {
    cout << "Command line parameters configuration:" << endl
         << "\t- Configuration file: " << options.configFile << endl
         << (!options.outputFile.empty() ? "\t- Output file: " + options.outputFile + "\n" : "")
         << (!options.geometryFile.empty() ? "\t- Geometry file: " + options.geometryFile + "\n" : "")
         << (options.interactive ? "\t- Interactive: True\n" : "")  //
         << "\t- Execution mode: "
         << (options.nThreads == 0 ? "serial\n"
                                   : "multithreading (N = " + to_string(options.nThreads) + ")\n")
         << (options.nEvents != 0 ? "\t- Number of generated events: " + to_string(options.nEvents) + "\n"
                                  : "")
         << (options.seed != 0 ? "\t- Random seed: " + to_string(options.seed) + "\n" : "")
         << (options.nRequestedEntries != 0
                 ? "\t- Number of requested entries: " + to_string(options.nRequestedEntries) + "\n"
                 : "")
         << (options.timeLimitSeconds != 0
                 ? "\t- Time limit: " + to_string(options.timeLimitSeconds) + " seconds\n"
                 : "")
         << endl;
}

int GetSecondsFromTimeExpression(const string& expression) {
    // expression is of the form "20h", "10m", "30s" etc.
    const regex timeRegex("^(\\d+)([hms])$");
    smatch matches;
    if (regex_match(expression, matches, timeRegex)) {
        const int time = stoi(matches[1].str());
        const string modifier = matches[2].str();

        if (modifier == "h") {
            return time * 60 * 60;
        } else if (modifier == "m") {
            return time * 60;
        } else if (modifier == "s") {
            return time;
        }
    }

    return 0;
}

int GetSecondsFromFullTimeExpression(const string& expression) {
    // expression is of the form "1h20m30s", "1h", "20m30s", "10s" etc.
    int seconds = 0;
    const regex fullTimeRegex("^(\\d+h)?(\\d+m)?(\\d+s)?$");
    smatch matches;
    if (regex_match(expression, matches, fullTimeRegex)) {
        for (int i = 1; i <= 3; i++) {
            if (matches[i].matched) seconds += GetSecondsFromTimeExpression(matches[i].str());
        }
    }

    return seconds;
}

int GetNumberFromStringScientific(const string& s) {
    // An integer, also in scientific notation (20000, 2e7, 2E7, 1.5e6): the whole string, an integral value
    // in the range of int; otherwise -1 (rejected by the options, which need a number > 0). "5e7" was read
    // as 5 before (only "E" was recognized, stoi stopped at the "e").
    size_t end = 0;
    double value = 0;
    try {
        value = stod(s, &end);
    } catch (const std::exception&) {
        return -1;
    }
    if (end != s.size() || !std::isfinite(value) || value != std::floor(value) || value < 0 ||
        value > std::numeric_limits<int>::max())
        return -1;
    return static_cast<int>(value);
}

/// \brief The integer of an option argument: the whole text a base 10 integer in [minimum, maximum];
/// otherwise the error is printed and restG4 exits (stoi aborted with std::terminate, outside the try of
/// main, and a seed above INT_MAX did not fit).
long ParseIntegerArgument(const string& option, const char* text, long minimum, long maximum) {
    char* end = nullptr;
    errno = 0;
    const long value = std::strtol(text, &end, 10);
    if (end == text || *end != '\0' || errno == ERANGE || value < minimum || value > maximum) {
        cerr << option << " option error: an integer in [" << minimum << ", " << maximum
             << "] expected (input: " << text << ")" << endl;
        exit(1);
    }
    return value;
}

Options ProcessCommandLineOptions(int argc, char* const argv[]) {
    Options options;
    options.argc = argc;
    options.argv = const_cast<char**>(argv);

    if (argc < 2) {
        // Invoked without parameter
        ShowUsage();
        exit(0);
    }

    // See https://cplusplus.com/articles/DEN36Up4/
    for (int i = 1; i < argc; i++) {
        string arg = argv[i];
        if ((arg == "-h") || (arg == "--help")) {
            ShowUsage();
            exit(0);
        } else if (arg == "--version") {
            cout << REST_Version::GetSummary() << endl;
            exit(0);
        } else if ((arg == "-c") || (arg == "--config")) {
            if (i + 1 < argc) {  // Make sure we aren't at the end of argv!
                options.configFile =
                    argv[++i];  // Increment 'i' so we don't get the argument as the next argv[i].
            } else {
                cerr << "--config option requires one argument" << endl;
                exit(1);
            }
        } else if ((arg == "-o") || (arg == "--output")) {
            if (i + 1 < argc) {  // Make sure we aren't at the end of argv!
                options.outputFile =
                    argv[++i];  // Increment 'i' so we don't get the argument as the next argv[i].
            } else {
                cerr << "--output option requires one argument" << endl;
                exit(1);
            }
        } else if ((arg == "-g") || (arg == "--geometry")) {
            if (i + 1 < argc) {  // Make sure we aren't at the end of argv!
                options.geometryFile =
                    argv[++i];  // Increment 'i' so we don't get the argument as the next argv[i].
            } else {
                cerr << "--geometry option requires one argument" << endl;
                exit(1);
            }
        } else if ((arg == "-i") || (arg == "--interactive")) {
            options.interactive = true;
            // TODO: not yet implemented
            cout << "--interactive option not yet implemented" << endl;
            exit(1);
        } else if ((arg == "-j") || (arg == "--threads") || (arg == "-t")) {
            if (i + 1 < argc) {  // Make sure we aren't at the end of argv!
                options.nThreads = static_cast<int>(
                    ParseIntegerArgument("--threads", argv[++i], 0, std::numeric_limits<int>::max()));
            } else {
                cerr << "--threads option requires one argument." << endl;
                exit(1);
            }
        } else if ((arg == "-n") || (arg == "--events")) {
            if (i + 1 < argc) {        // Make sure we aren't at the end of argv!
                string s = argv[++i];  // Increment 'i' so we don't get the argument as the next argv[i].
                options.nEvents = GetNumberFromStringScientific(s);
                if (options.nEvents <= 0) {
                    cout << "--events option error: number of events must be an integer > 0, e.g. 20000 or "
                            "2e7 (input: "
                         << s << ")" << endl;
                    exit(1);
                }
            } else {
                cerr << "--events option requires one argument." << endl;
                exit(1);
            }
        } else if ((arg == "-e") || (arg == "--entries")) {
            if (i + 1 < argc) {        // Make sure we aren't at the end of argv!
                string s = argv[++i];  // Increment 'i' so we don't get the argument as the next argv[i].
                options.nRequestedEntries = GetNumberFromStringScientific(s);
                if (options.nRequestedEntries <= 0) {
                    cout << "--entries option error: number of entries must be an integer > 0, e.g. 20000 or "
                            "2e7 (input: "
                         << s << ")" << endl;
                    exit(1);
                }
            } else {
                cerr << "--entries option requires one argument." << endl;
                exit(1);
            }
        } else if ((arg == "-s") || (arg == "--seed")) {
            if (i + 1 < argc) {  // Make sure we aren't at the end of argv!
                options.seed = ParseIntegerArgument("--seed", argv[++i], 1, std::numeric_limits<long>::max());
            } else {
                cerr << "--seed option requires one argument." << endl;
                exit(1);
            }
        } else if (arg == "--time") {
            if (i + 1 < argc) {  // Make sure we aren't at the end of argv!
                options.timeLimitSeconds = GetSecondsFromFullTimeExpression(
                    argv[++i]);  // Increment 'i' so we don't get the argument as the next argv[i].
                if (options.timeLimitSeconds <= 0) {
                    cout << "--time option error: time limit must be of the format 1h20m30s, 10m20s, 1h, etc."
                         << endl;
                    exit(1);
                }
            } else {
                cerr << "--time option requires one argument." << endl;
                exit(1);
            }
        } else if (arg == "--set") {
            if (i + 1 < argc) {
                try {
                    TRestYAMLUtils::AddParameterOverride(options.parameters, argv[++i]);
                } catch (const std::exception& error) {
                    cerr << error.what() << endl;
                    exit(1);
                }
            } else {
                cerr << "--set option requires one argument (name=value)." << endl;
                exit(1);
            }
        } else if (arg == "--update-gdml") {
            options.updateGdml = true;
        } else if (arg == "--runNumber") {
            if (i + 1 < argc) {  // Make sure we aren't at the end of argv!
                options.runNumber = static_cast<int>(
                    ParseIntegerArgument("--runNumber", argv[++i], 0, std::numeric_limits<int>::max()));
            } else {
                cerr << "--runNumber option requires one argument." << endl;
                exit(1);
            }
        } else {
            const string argument = argv[i];
            if (argument[0] == '-') {
                cerr << "Bad CLI option '" << argument << "'" << endl << endl;
                ShowUsage();
                exit(1);
            }
            if (!options.configFile.empty()) {
                // more than one configuration file specified
                cerr << "Attempting to set configuration file to '" << argument
                     << "' but it is already defined as '" << options.configFile
                     << "'. It can only be specified once" << endl;
                exit(1);
            }
            options.configFile = argv[i];  // invoked as restG4 <configFile>, restG4 -j 4 <configFile>, etc.
        }
    }

    if (options.configFile.empty()) {
        cerr << "Input configuration file not specified" << endl;
        exit(1);
    }

    return options;
}

}  // namespace CommandLineOptions

constexpr const char* geometryName = "Geometry";

namespace {

/// The particles of the sources exist in Geant4 (after /run/initialize): an error before the simulation, not
/// a G4Exception at the first event. The particles of the Decay0 files are not checked
void CheckSourceParticles(const TRestGeant4Metadata& metadata) {
    for (const auto& source : metadata.GetGeant4PrimaryGeneratorInfo().fSources) {
        if (source.IsDecay0()) continue;
        const double excitation = source.fExcitedLevel;
        if (PrimaryGeneratorAction::FindGeant4Particle(source.fParticleName, excitation) == nullptr) {
            cerr << "Source particle '" << source.fParticleName
                 << "' not found in Geant4: a particle (e.g. alpha, e-, gamma) or an ion by its element and "
                    "mass number (e.g. Po210, Rn222, not 210Po)"
                 << endl;
            exit(1);
        }
    }
}

}  // namespace

void Application::Run(const CommandLineOptions::Options& options) {
    const auto originalDirectory = filesystem::current_path();

    cout << REST_Version::GetSummary() << endl;
    cout << "Current working directory: " << originalDirectory << endl;

    CommandLineOptions::PrintOptions(options);

    // Separating relative path and pure configuration filename
    std::string inputConfigFile = options.configFile;

    if (!TRestTools::fileExists(inputConfigFile)) {
        cerr << "Input configuration file " << filesystem::weakly_canonical(inputConfigFile)
             << " not found, please check file name!" << endl;
        exit(1);
    }

    const auto [inputConfigPath, inputConfigClean] = TRestTools::SeparatePathAndName(inputConfigFile);

    if (!filesystem::path(inputConfigPath).empty()) {
        filesystem::current_path(inputConfigPath);
    }

    auto fConfig = TRestYAMLUtils::OpenConfigFile(inputConfigClean, options.parameters);
    auto findNode = TRestYAMLUtils::GetMetadataClass(fConfig, "TRestGeant4Manager");
    if (!findNode.second.IsDefined()) {
        std::cout << "Error: TRestGeant4Manager not found in input file " << inputConfigClean << std::endl;
        exit(1);
    }
    std::cout << "G4Manager found " << std::endl;
    auto* g4Manager = new TRestGeant4Manager(findNode.first, findNode.second);
    g4Manager->CheckConfig();
    g4Manager->PrintMetadata();

    auto metadata = g4Manager->fG4Metadata;
    if (metadata == nullptr) {
        std::cerr << "ERROR: TRestGeant4Metadata is null, check cfg file." << std::endl;
        exit(1);
    }

    fSimulationManager.SetRestMetadata(metadata);
    metadata->PrintMetadata();

    std::cout << "G4Metadata retreived " << std::endl;

    if (options.seed != 0) {
        metadata->SetSeed(options.seed);
    }
    if (options.nEvents != 0) {
        metadata->SetNumberOfEvents(options.nEvents);
    }
    if (metadata->GetNumberOfEvents() > kMaxGeant4Events) {
        cerr << "ERROR: 'nEvents' (or --events) " << metadata->GetNumberOfEvents() << " above the limit of "
             << kMaxGeant4Events << " events of a Geant4 run (the limit of int with a margin)" << endl;
        exit(1);
    }
    // The cry generator needs restG4 built with CRY: an error before Geant4, not a G4Exception
    if (metadata->GetGeant4PrimaryGeneratorInfo().IsCRY() && !TRestGeant4SpatialGeneratorCRY::HasEngine()) {
        cerr << "ERROR: the generator type cry needs restG4 built with CRY (REST_CRY, found with CRY_PATH or "
                "$CRYHOME, the CRY setup script)"
             << endl;
        exit(1);
    }
    if (metadata->GetNumberOfBiasingVolumes() > 0) {
        // The stages need the events of the generator, and nested volumes
        if (metadata->GetNumberOfEvents() <= 0) {
            cerr << "ERROR: 'biasingVolumes' needs 'nEvents' (or --events) between 1 and " << kMaxGeant4Events
                 << endl;
            exit(1);
        }
        try {
            metadata->CheckBiasingVolumes();
        } catch (const std::exception& error) {
            cerr << "ERROR: " << error.what() << endl;
            exit(1);
        }
    }
    metadata->InitializeBiasingStages();
    if (options.nRequestedEntries != 0) {
        metadata->SetNumberOfRequestedEntries(options.nRequestedEntries);
    }
    if (options.timeLimitSeconds != 0) {
        metadata->SetSimulationMaxTimeSeconds(options.timeLimitSeconds);
    }
    if (metadata->GetNumberOfEvents() == 0) {
        // Without nEvents another condition must end the simulation (it was INT_MAX events silently)
        const bool cryExposure = metadata->GetGeant4PrimaryGeneratorInfo().IsCRY() && g4Manager->fCRY &&
                                 g4Manager->fCRY->fMaxExposureTime > 0;
        if (metadata->GetNumberOfRequestedEntries() <= 0 && metadata->GetSimulationMaxTimeSeconds() <= 0 &&
            !cryExposure) {
            cerr << "ERROR: 'nEvents' (or --events) is 0 and nothing else ends the simulation: give "
                    "nEvents, nRequestedEntries (--entries), simulationMaxTimeSeconds (--time) or, with the "
                    "cry generator, maxExposureTime"
                 << endl;
            exit(1);
        }
        metadata->SetNumberOfEvents(kMaxGeant4Events);
    }
    if (!options.geometryFile.empty()) {
        metadata->SetGdmlFilename(options.geometryFile);
    }

    gRandom->SetSeed(metadata->GetSeed());
    std::string gdmlPath = TRestTools::GetFullPath(metadata->GetGdmlFilename());

    // Check if the file exists locally; if not, look for it using the geometry paths registry
    if (!TRestTools::fileExists(gdmlPath)) {
        std::vector<std::string> searchPaths = {"./", metadata->GetGeometryPath()};
        std::string foundPath = TRestTools::SearchFileInPath(searchPaths, gdmlPath);
        if (!foundPath.empty()) {
            gdmlPath = foundPath;
        } else {
            std::cerr << "ERROR: GDML file '" << gdmlPath
                      << "' was not found locally nor in geometryPath: " << metadata->GetGeometryPath()
                      << std::endl;
            exit(1);
        }
    }

    // Update metadata members with the definitive resolved paths for proper logging and storage
    metadata->SetGdmlFilename(gdmlPath);

    // --update-gdml: the parameters in the GDML files, so any viewer shows the geometry simulated
    if (options.updateGdml) {
        std::set<std::string> applied;
        TRestGDMLParser::UpdateParameters(gdmlPath, TRestYAMLUtils::GetParameters(), &applied);
        for (const auto& name : applied) TRestYAMLUtils::MarkParameterUsed(name);
        TRestYAMLUtils::CheckParametersUsed();
        cout << "Parameters written in " << gdmlPath << " and its local files, no simulation" << endl;
        exit(0);
    }

    fSimulationManager.SetRestPhysicsLists(g4Manager->fG4PhysicsLists);

    auto run = g4Manager->GetRunInfo();
    fSimulationManager.SetRestRun(run);

    if (options.runNumber >= 0) {
        run->SetRunNumber(options.runNumber);
    }

    if (!options.outputFile.empty()) {
        run->SetOutputFileName(options.outputFile);
    }

    filesystem::current_path(originalDirectory);

    auto runTag = run->GetRunTag();
    if (runTag == "Null" || runTag == "") {
        run->SetRunTag(run->GetName());
    }

    run->SetRunType("restG4");

    run->FormOutputFile();
    if (run->fOutputFile == nullptr || !run->fOutputFile->IsWritable()) {
        cerr << "Problem writing output file '" << run->GetOutputFileName()
             << "'. Perhaps location does not exist or is not writable?" << endl;
        exit(1);
    }
    run->RegisterEvent<TRestGeant4Event>("TRestGeant4Event", fSimulationManager.fEvent);

    // The random engine of Geant4: MixMax (the Geant4 default) takes the whole seed; RanecuEngine (used
    // before) took only seed % 215, so seeds differing by a multiple of 215 gave the same Geant4 numbers
    CLHEP::HepRandom::setTheEngine(new CLHEP::MixMaxRng);
    const long seed = metadata->GetSeed();
    CLHEP::HepRandom::setTheSeed(seed);

    G4VSteppingVerbose::SetInstance(new SteppingVerbose(&fSimulationManager));

#ifndef GEANT4_WITHOUT_G4RunManagerFactory
    auto runManagerType = G4RunManagerType::Default;
    const bool serialMode = options.nThreads == 0;
    if (serialMode) {
        runManagerType = G4RunManagerType::SerialOnly;
        cout << "Using serial run manager" << endl;
    } else {
        runManagerType = G4RunManagerType::MTOnly;
        cout << "Using MT run manager with " << options.nThreads << " threads" << endl;
    }

    auto runManager = G4RunManagerFactory::CreateRunManager(runManagerType);

    if (!serialMode) {
        ROOT::EnableThreadSafety();
        runManager->SetNumberOfThreads(options.nThreads);
        // One event per request of a worker: the events are written in event ID order, so a worker holding
        // a block of IDs would keep the stored events of the other workers in memory until it ends it
        if (auto* mtRunManager = dynamic_cast<G4MTRunManager*>(runManager)) mtRunManager->SetEventModulo(1);
    }
#else
    cout << "Using serial run manager" << endl;
    auto runManager = new G4RunManager();
#endif

    // The files of the generator (histograms, Decay0) are relative to the configuration, as the GDML; the
    // output file to the launch directory
    if (!filesystem::path(inputConfigPath).empty()) filesystem::current_path(inputConfigPath);
    fSimulationManager.InitializeUserDistributions();
    filesystem::current_path(originalDirectory);

    runManager->SetUserInitialization(new DetectorConstruction(&fSimulationManager));
    runManager->SetUserInitialization(
        new PhysicsList(&fSimulationManager, fSimulationManager.GetRestPhysicsLists()));
    fSimulationManager.GetRestPhysicsLists()->PrintMetadata();
    runManager->SetUserInitialization(new ActionInitialization(&fSimulationManager));

    runManager->Initialize();

    // Import the pre-validated path (entities and parameters resolved, TRestGDMLParser::Import). This
    // automatically initializes ROOT's native 'gGeoManager' global pointer. DetectorConstruction already
    // imports it (TRestGeant4GeometryInfo): a second import would delete that TGeoManager ("Deleting
    // previous geometry") and leave the metadata with a dangling pointer
    if (!gGeoManager) TRestGDMLParser::Import(gdmlPath);

    if (gGeoManager == nullptr) {
        std::cerr << "ERROR: ROOT engine failed to initialize gGeoManager from valid path: " << gdmlPath
                  << std::endl;
        exit(1);
    }
    metadata->fGeant4GeometryInfo.LoadGeometry(gGeoManager);

    // The configuration and the geometry read: a parameter used by none of them is an error (a typo)
    TRestYAMLUtils::CheckParametersUsed();

    G4UImanager* UI = G4UImanager::GetUIpointer();

    // G4VERSION_NUMBER: e.g. 1132 for Geant4 11.3.2
    const int major = G4VERSION_NUMBER / 100;
    const int minor = (G4VERSION_NUMBER / 10) % 10;
    const int patch = G4VERSION_NUMBER % 10;
    const std::string shortVersion =
        std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);

    metadata->SetGeant4Version(shortVersion);

    const auto nEvents = metadata->GetNumberOfEvents();
    if (nEvents <= 0) {
        cerr << "'nEvents' parameter value (" << nEvents << ") is not valid" << endl;
        exit(1);
    }

    time_t systime = time(nullptr);
    run->SetStartTimeStamp((double)systime);

    cout << "Writing geometry" << endl;
    if (!gGeoManager) {
        cout << "Writing geometry - Error - Unable to write geometry (geometry not found)" << endl;
        exit(1);
    }
    // With its hash: the datasets compare the geometry of their runs without reading it
    TRestTools::WriteGeometry(gDirectory, gGeoManager, geometryName);

    cout << "Number of events: " << nEvents << endl;
    UI->ApplyCommand("/tracking/verbose 0");
    UI->ApplyCommand("/run/initialize");
    CheckSourceParticles(*metadata);
    if (metadata->GetNumberOfBiasingVolumes() == 0) {
        UI->ApplyCommand("/run/beamOn " + to_string(nEvents));
    } else {
        RunBiasingStages(nEvents);
    }

    run->fOutputFile->cd();

    // job termination
    delete runManager;

    // The run goes from the generation of the first event to that of the last one, stored or not: not
    // from the initialization (geometry, physics tables) to the end of the job (Geant4 termination), which
    // would lower the rate
    const double firstEventTime = fSimulationManager.GetFirstEventGeneratedTime();
    const double lastEventTime = fSimulationManager.GetLastEventGeneratedTime();
    if (firstEventTime > 0) run->SetStartTimeStamp(firstEventTime);
    run->SetEndTimeStamp(lastEventTime > 0 ? lastEventTime : static_cast<double>(time(nullptr)));
    const string filename = TRestTools::GetFullPath(run->GetOutputFileName());

    const auto nEntries = run->GetSavedEntries();

    metadata->SetComputingTime(fSimulationManager.GetElapsedTime());
    // The time the simulation represents (cosmic and cry generators), kept by the runs processed from it
    run->SetExposureTime(metadata->GetEquivalentExposureTime() / 1e6);

    // run->AddMetadata(fSimulationManager.GetRestMetadata());
    // run->AddMetadata(fSimulationManager.GetRestPhysicsLists());
    // run->PrintMetadata();
    g4Manager->SaveMetadata();

    // run->UpdateOutputFile();
    run->CloseFiles();

    g4Manager->PrintMetadata();

    const auto nEventsAtEnd =
        metadata->GetNumberOfEvents();  // This could be different from original if exit early

    // Do some checks (not without output: /dev/null)
    if (!run->HasNullOutput()) ValidateOutputFile(filename);

    if (metadata->GetNumberOfBiasingVolumes() > 0) {
        cout << "\n\t- Biasing: total factor " << metadata->GetBiasingTotalFactor()
             << " (weight of each event " << metadata->GetBiasingEventWeight() << "), events per stage:";
        for (size_t stage = 0; stage < metadata->GetNumberOfBiasingStages(); stage++) {
            cout << " " << metadata->GetBiasingStageEvents(stage);
        }
        cout << ", particles stored per volume:";
        for (size_t volume = 0; volume < metadata->GetNumberOfBiasingVolumes(); volume++) {
            cout << " " << metadata->GetBiasingStageParticles(volume);
        }
        cout << ", equivalent number of events " << metadata->GetEquivalentNumberOfEvents() << endl;
    }

    // cosmic and cry generators: the time the output represents, to normalize to a rate
    if (metadata->GetEquivalentExposureTime() > 0) {
        cout << "\n\t- Exposure (real time the simulation represents): "
             << metadata->GetEquivalentExposureTime() / 1e6 << " s" << endl;
    }

    cout << "\n\t- Total simulation time is "
         << TRestTools::ToTimeStringLong(fSimulationManager.GetElapsedTime()) << ", " << nEventsAtEnd
         << " processed events (" << double(nEventsAtEnd) / fSimulationManager.GetElapsedTime()
         << " per second) and " << nEntries << " events saved to output file ("
         << double(nEntries) / fSimulationManager.GetElapsedTime() << " per second)" << endl;
    cout << "\t- Output file: " << filename << endl << endl;
    if (run->HasNullOutput()) {
        RESTError << "restG4: no outputFileName in the TRestRun (nor --output), nothing has been saved"
                  << RESTendl;
    }
}

void Application::RunBiasingStages(int64_t nEvents) {
    auto* metadata = fSimulationManager.GetRestMetadata();
    const size_t nVolumes = metadata->GetNumberOfBiasingVolumes();
    G4UImanager* UI = G4UImanager::GetUIpointer();

    int64_t eventsInStage = nEvents;
    for (size_t stage = 0; stage <= nVolumes; stage++) {
        cout << "Biasing stage " << stage << " of " << nVolumes << ": " << eventsInStage << " events"
             << (stage == 0 ? " of the generator" : " replaying the particles stored") << endl;
        UI->ApplyCommand("/run/beamOn " + to_string(eventsInStage));

        if (stage == 0 && fSimulationManager.GetBiasingPrimariesInside() > 0) {
            cout << "WARNING: " << fSimulationManager.GetBiasingPrimariesInside()
                 << " primaries started inside the biasing volume 0 (never stopped by it): the generator "
                    "should be outside the outermost biasing volume"
                 << endl;
        }
        if (stage == nVolumes) break;

        if (fSimulationManager.GetAbortFlag()) {
            // The maxExposureTime of CRY is the end of the primaries, not an abort
            if (stage == 0 && fSimulationManager.IsGeneratorExhausted()) {
                fSimulationManager.ResetAbortFlag();
            } else {
                cerr << "ERROR: the simulation was stopped (time limit or CTRL-C) in the biasing stage "
                     << stage << " of " << nVolumes << ", before the last one: the output has no events"
                     << endl;
                return;
            }
        }

        const int64_t factor = static_cast<int64_t>(metadata->GetBiasingVolume(stage).GetBiasingFactor());
        const int64_t particles =
            static_cast<int64_t>(fSimulationManager.GetNumberOfStoredBiasingParticles());
        if (particles == 0) {
            cerr << "ERROR: no particle entered the biasing volume " << stage
                 << " in its energy range in the biasing stage " << stage
                 << ": the next stages are not simulated and the output has no events" << endl;
            return;
        }
        if (particles > kMaxGeant4Events / factor) {
            cerr << "ERROR: the biasing stage " << stage + 1 << " would simulate " << particles << " x "
                 << factor << " events, above the limit of a Geant4 run (" << kMaxGeant4Events
                 << "): reduce nEvents or the biasingFactor of the volume " << stage << endl;
            return;
        }
        eventsInStage = fSimulationManager.StartNextBiasingStage();
    }
}

void Application::ValidateOutputFile(const string& filename) {
    bool error = false;

    auto run = TRestRun(filename);

    TRestEvent* restEvent = run.GetEvent();

    if (restEvent == nullptr) {
        error = true;
        cerr << "Error: No input event could be retrieved from the file." << endl;
    } else {
        TRestGeant4Event* g4Event = dynamic_cast<TRestGeant4Event*>(restEvent);

        if (g4Event == nullptr) {
            error = true;
            cerr << "Error: The event was found, but it is NOT a TRestGeant4Event." << endl;
        } else {
            g4Event->SetRestRun(&run);
            const auto* metadata = g4Event->GetGeant4Metadata();
            if (!metadata) {
                std::cerr << "'TRestGeant4Metadata' not found in file\n";
                error = true;
            } else {
                if (!metadata->fGeant4GeometryInfo.GetGeometry()) {
                    std::cerr << "'Geometry' not found in file\n";
                    error = true;
                }
            }
        }
    }

    const auto analysisTree = run.fAnalysisTree;
    if (analysisTree == nullptr) {
        error = true;
        cerr << "'AnalysisTree' not found in output file" << endl;
    }
    if (!run.GetMetadataClass("TRestGeant4PhysicsLists")) {
        error = true;
        cerr << "'PhysicsList' metadata not found in output file" << endl;
    }

    if (error) {
        run.fInputFile->ls();
        exit(1);
    }
}
