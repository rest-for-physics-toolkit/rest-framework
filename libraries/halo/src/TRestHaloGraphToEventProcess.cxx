#include "TRestHaloGraphToEventProcess.h"

#include <TClass.h>
#include <TFile.h>
#include <TGraph.h>
#include <TKey.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <utility>

#include "TRestHaloMetadata.h"
#include "TRestManager.h"
#include "TRestRun.h"

static const bool TRestHaloGraphToEventProcess_FieldsRegistered = []() {
    using P = TRestHaloGraphToEventProcess;
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<P>("graphPrefix", &P::fGraphPrefix);
    reg.RegisterField<P>("frequencyUnits", &P::fFrequencyUnits);
    reg.RegisterField<P>("inputUnit", &P::fInputUnitName);
    reg.RegisterField<P>("outputUnit", &P::fOutputUnitName);
    reg.RegisterField<P>("impedance", &P::fImpedance);
    reg.RegisterField<P>("uncertainties", &P::fUncertainties);
    return true;
}();

namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register(
        "TRestHaloGraphToEventProcess", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TRestHaloGraphToEventProcess>(instanceName, params);
        });
    return true;
}();

/// The whole text is an integer (digits only)
bool IsInteger(const std::string& text) {
    return !text.empty() &&
           std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isdigit(c); });
}

/// The value of an integer text (digits only) if it fits an int, -1 otherwise
int IntegerValue(const std::string& text) {
    const std::string digits = text.substr(std::min(text.find_first_not_of('0'), text.size()));
    if (digits.size() > 10) return -1;
    const long long value = digits.empty() ? 0 : std::stoll(digits);
    return value > std::numeric_limits<int>::max() ? -1 : static_cast<int>(value);
}
}  // namespace

TRestHaloGraphToEventProcess::TRestHaloGraphToEventProcess() : TRestEventProcess() {
    fName = "TRestHaloGraphToEventProcess";
}

TRestHaloGraphToEventProcess::TRestHaloGraphToEventProcess(const std::string& instanceName,
                                                           const YAML::Node& node)
    : TRestEventProcess(instanceName, node) {
    LoadConfig();
}

TRestHaloGraphToEventProcess::TRestHaloGraphToEventProcess(const std::string& fileName,
                                                           const std::string& sectionName)
    : TRestEventProcess(fileName, sectionName) {
    LoadConfig();
}

TRestHaloGraphToEventProcess::~TRestHaloGraphToEventProcess() {
    if (fInputFile) {
        fInputFile->Close();
        delete fInputFile;
    }
}

void TRestHaloGraphToEventProcess::LoadConfig() {
    TRestEventProcess::LoadConfig();

    if (!fNode || fNode.IsNull()) {
        RESTError << "TRestHaloGraphToEventProcess::LoadConfig YAML node is missing" << RESTendl;
        return;
    }

    UpdateParamsFromYAML<TRestHaloGraphToEventProcess>(fNode);

    fInputUnit = TRestHaloEvent::UnitFromName(fInputUnitName);
    fOutputUnit = TRestHaloEvent::UnitFromName(fOutputUnitName);
    fFrequencyFactor = REST_Units::ParseUnit(fFrequencyUnits);
    if (!(fImpedance > 0)) {
        throw std::runtime_error("TRestHaloGraphToEventProcess: the impedance must be positive");
    }
    if (fUncertainties != "graph" && fUncertainties != "stdDev") {
        throw std::runtime_error("TRestHaloGraphToEventProcess: unknown uncertainties '" + fUncertainties +
                                 "' (graph or stdDev)");
    }

    UpdateYAMLFromParams<TRestHaloGraphToEventProcess>(fNode);
}

void TRestHaloGraphToEventProcess::InitProcess() {
    const std::string inputFileName = fRunInfo ? fRunInfo->GetInputFileName() : "";
    if (inputFileName.empty() || inputFileName == "Null") {
        throw std::runtime_error("TRestHaloGraphToEventProcess: the TRestRun has no inputFileName");
    }
    fInputFile = TFile::Open(inputFileName.c_str(), "READ");
    if (!fInputFile || fInputFile->IsZombie()) {
        throw std::runtime_error("TRestHaloGraphToEventProcess: error opening the input file " +
                                 inputFileName);
    }

    // The graphs with the prefix (each name once: the last cycle of a key written several times)
    std::vector<std::string> names;
    std::set<std::string> seen;
    TIter next(fInputFile->GetListOfKeys());
    while (auto* key = dynamic_cast<TKey*>(next())) {
        const std::string name = key->GetName();
        if (name.rfind(fGraphPrefix, 0) != 0 || seen.count(name)) continue;
        const TClass* keyClass = TClass::GetClass(key->GetClassName());
        if (!keyClass || !keyClass->InheritsFrom(TGraph::Class())) continue;
        seen.insert(name);
        names.push_back(name);
    }
    if (names.empty()) {
        throw std::runtime_error("TRestHaloGraphToEventProcess: no graph named " + fGraphPrefix + "* in " +
                                 inputFileName);
    }

    // In the order of the number after the prefix (the event ID), or by name (IDs 0, 1...) if any is not a
    // number, is out of the range of int or is repeated (e.g. 007 and 7)
    const auto suffix = [this](const std::string& name) { return name.substr(fGraphPrefix.size()); };
    bool numbered = std::all_of(names.begin(), names.end(),
                                [&](const std::string& name) { return IsInteger(suffix(name)); });
    std::vector<std::pair<int, std::string>> numbers;
    std::map<int, std::string> nameOfNumber;
    for (size_t i = 0; numbered && i < names.size(); i++) {
        const int number = IntegerValue(suffix(names[i]));
        std::string reason;
        if (number < 0) {
            reason = "the number of " + names[i] + " is out of the range of int";
        } else if (nameOfNumber.count(number)) {
            reason = nameOfNumber[number] + " and " + names[i] + " have the same number";
        }
        if (!reason.empty()) {
            RESTWarning << "TRestHaloGraphToEventProcess: " << reason
                        << ": the graphs are read in the order of their names, event IDs 0, 1..." << RESTendl;
            numbered = false;
            break;
        }
        nameOfNumber[number] = names[i];
        numbers.emplace_back(number, names[i]);
    }
    fGraphNames.clear();
    fGraphIDs.clear();
    if (numbered) {
        std::sort(numbers.begin(), numbers.end());  // the numbers are distinct
        for (const auto& [number, name] : numbers) {
            fGraphNames.push_back(name);
            fGraphIDs.push_back(number);
        }
    } else {
        std::sort(names.begin(), names.end());  // the names are distinct
        fGraphNames = names;
        for (size_t i = 0; i < names.size(); i++) fGraphIDs.push_back(static_cast<int>(i));
    }
    fNextGraph = 0;

    fStartTime = fRunInfo->GetStartTime();
    fIntegrationTime = 0;
    if (fManager) {
        const auto haloMetadata = fManager->GetMetadataOfType<TRestHaloMetadata>();
        if (haloMetadata.size() > 1) {
            throw std::runtime_error(
                "TRestHaloGraphToEventProcess: several TRestHaloMetadata in the manager");
        }
        if (!haloMetadata.empty()) fIntegrationTime = haloMetadata.front()->GetIntegrationTimeSeconds();
    }
}

void TRestHaloGraphToEventProcess::GraphToEvent(const TGraph& graph, TRestHaloEvent& event) const {
    const int n = graph.GetN();
    const double* x = graph.GetX();
    const double* y = graph.GetY();
    const double* ey = graph.GetEY();  // nullptr for a TGraph
    if (n <= 0) {
        throw std::runtime_error("TRestHaloGraphToEventProcess: the graph " + std::string(graph.GetName()) +
                                 " has no points");
    }

    double step = 0;
    if (n > 1) {
        step = (x[n - 1] - x[0]) / (n - 1);
        if (!(step > 0)) {
            throw std::runtime_error("TRestHaloGraphToEventProcess: the frequencies of " +
                                     std::string(graph.GetName()) + " do not increase");
        }
        for (int i = 0; i < n; i++) {
            if (std::abs(x[i] - (x[0] + i * step)) > 0.01 * step) {
                throw std::runtime_error("TRestHaloGraphToEventProcess: the frequencies of " +
                                         std::string(graph.GetName()) + " are not uniformly spaced (point " +
                                         std::to_string(i) + ")");
            }
        }
    }

    const std::vector<double> values(y, y + n);
    std::vector<double> uncertainties;
    if (fUncertainties == "graph" && ey) uncertainties.assign(ey, ey + n);
    event.SetSpectrum(x[0] * fFrequencyFactor, step * fFrequencyFactor, values, fInputUnit, uncertainties);
    event.ConvertTo(fOutputUnit, fImpedance);

    // Sample standard deviation of the values of the whole spectrum, the same for every bin
    if (fUncertainties == "stdDev") event.SetStdDevUncertainties();
}

bool TRestHaloGraphToEventProcess::ProcessEvent(const TRestEvent& input, TRestEvent& output) {
    if (fNextGraph >= fGraphNames.size()) return false;  // all the graphs read (InputFinished)

    auto& event = dynamic_cast<TRestHaloEvent&>(output);
    event.Initialize();

    const std::string& name = fGraphNames[fNextGraph];
    // A TGraph read from a file is not added to the directory (only histograms and trees are): it is owned
    // by the caller, here deleted after the conversion
    std::unique_ptr<TGraph> graph(fInputFile->Get<TGraph>(name.c_str()));
    if (!graph) throw std::runtime_error("TRestHaloGraphToEventProcess: cannot read the graph " + name);
    GraphToEvent(*graph, event);

    event.SetID(fGraphIDs[fNextGraph]);
    event.SetSubEventTag(name);
    event.SetTime(fStartTime + fNextGraph * fIntegrationTime);

    fNextGraph++;
    return true;
}

void TRestHaloGraphToEventProcess::EndProcess() {
    if (fRunInfo && fIntegrationTime > 0)
        fRunInfo->SetEndTimeStamp(fStartTime + fNextGraph * fIntegrationTime);

    if (fInputFile) {
        fInputFile->Close();
        delete fInputFile;
        fInputFile = nullptr;
    }
}
