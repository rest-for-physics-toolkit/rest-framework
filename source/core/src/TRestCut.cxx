/// \class TRestCut
/// Cut on the observables of the analysis tree: a set of named conditions that must all be
/// fulfilled.
///
/// The conditions are C++ expressions of the branches of the analysis tree (`processName_observable`),
/// e.g. "trackLineAnalysis_OriginX > 20 && trackLineAnalysis_OriginX < 225". They are used:
/// * by any process, with its `cuts` parameter (names of TRestCut defined in the manager): the event is
///   rejected after the process if it does not pass them (TRestEventProcess::PassCuts), so a process can
///   cut on its own observables and on those of the previous processes and of the input file (an observable
///   of a later process is an error: it would hold the value of the previous event);
/// * by TRestSelectionProcess, which only applies them;
/// * by TRestAnalysisPlot, as RDataFrame filters (GetExpression), for the whole data, a panel or a
///   histogram;
/// * by TRestDataSet (on the entries) and by the dataset processes (on their reference).
///
/// In the pipeline only scalar observables (numbers or booleans) can be used. On a dataset (TRestDataSet,
/// the dataset processes and TRestAnalysisPlot, which reads its input as a dataset) a condition can also use
/// the parameters of the run of each entry (`runInfo.gain`, `runTag`), dates (`date("2022/04/28")`) and
/// values with units (`> 2 keV`), see TRestDataSet::ExpandExpression.
///
/// Example:
///
/// \code{.yaml}
/// fiducial:
///   class: "TRestCut"
///   conditions:
///     originX: "trackLineAnalysis_OriginX > 20 && trackLineAnalysis_OriginX < 225"
///     originY: "trackLineAnalysis_OriginY > 20 && trackLineAnalysis_OriginY < 225"
/// \endcode
///
/// Differences with legacy: one key `conditions` (name: expression) instead of the `cut` elements with
/// `value` or `variable` and `condition` (the observables are found in the expression), C++ operators
/// instead of AND/OR, and the cuts can be applied in the pipeline by any process.

#include "TRestCut.h"

#include <TBranchElement.h>
#include <TLeaf.h>
#include <TTree.h>

#include <cctype>
#include <regex>
#include <stdexcept>

#include "TRestTools.h"

static const bool TRestCut_FieldsRegistered = []() {
    auto& reg = TRestMetadataFieldRegistry::Instance();
    reg.RegisterField<TRestCut>("conditions", &TRestCut::fConditions);
    return true;
}();

namespace {
const bool kRegistered = []() {
    MetadataClassRegistry::Instance().Register("TRestCut",
                                               [](const std::string& instanceName, const YAML::Node& params) {
                                                   return std::make_unique<TRestCut>(instanceName, params);
                                               });
    return true;
}();
}  // namespace

TRestCut::TRestCut() : TRestMetadata() { fName = "TRestCut"; }

TRestCut::TRestCut(const std::string& instanceName, const YAML::Node& node)
    : TRestMetadata(instanceName, node) {
    LoadConfig();
}

TRestCut::TRestCut(const std::string& fileName, const std::string& sectionName)
    : TRestMetadata(fileName, sectionName) {
    LoadConfig();
}

void TRestCut::LoadConfig() {
    if (!fNode || fNode.IsNull()) {
        RESTError << "TRestCut::LoadConfig - YAML node is missing" << RESTendl;
        return;
    }
    UpdateParamsFromYAML<TRestCut>(fNode);
    for (const auto& [name, condition] : fConditions) {
        if (condition.empty()) throw std::runtime_error("TRestCut '" + fName + "': empty condition " + name);
    }
    UpdateYAMLFromParams<TRestCut>(fNode);
}

std::string TRestCut::GetExpression() const {
    std::string expression;
    for (const auto& [name, condition] : fConditions) {
        if (!expression.empty()) expression += " && ";
        expression += "(" + condition + ")";
    }
    return expression;
}

TRestCut* TRestCut::Find(const std::vector<TRestCut*>& cuts, const std::string& name,
                         const std::string& context) {
    TRestCut* found = nullptr;
    for (auto* cut : cuts) {
        if (cut && cut->GetName() == name) found = cut;
    }
    if (!found) throw std::runtime_error(context + ": TRestCut '" + name + "' not found");
    return found;
}

std::string TRestCut::JoinExpressions(const std::vector<TRestCut*>& cuts,
                                      const std::vector<std::string>& names, const std::string& context) {
    std::string expression;
    for (const auto& name : names) {
        const std::string condition = Find(cuts, name, context)->GetExpression();
        if (condition.empty()) continue;
        if (!expression.empty()) expression += " && ";
        expression += "(" + condition + ")";
    }
    return expression;
}

void TRestCut::Compile(TTree* tree) {
    if (!tree) throw std::runtime_error("TRestCut '" + fName + "': no analysis tree");
    if (tree == fTree && fFormula) return;

    fTree = nullptr;
    fLeaves.clear();
    const std::string expression = GetExpression();
    if (expression.empty()) {
        fFormula.reset();
        fTree = tree;
        return;
    }

    // The identifiers that are branches become parameters; the rest (functions, numbers as 1e5) are
    // left to TFormula
    std::map<std::string, size_t> parameters;
    const std::string formula = TRestTools::ReplaceIdentifiers(
        expression, "[A-Za-z_][A-Za-z0-9_]*", [&](const std::string& name) -> std::optional<std::string> {
            TBranch* branch = tree->GetBranch(name.c_str());
            if (!branch) return std::nullopt;
            TLeaf* leaf = tree->GetLeaf(name.c_str());
            if (!leaf || dynamic_cast<TBranchElement*>(branch) || leaf->GetLenStatic() != 1) {
                throw std::runtime_error("TRestCut '" + fName + "': observable " + name +
                                         " is not a scalar (number or boolean)");
            }
            if (parameters.find(name) == parameters.end()) {
                parameters[name] = fLeaves.size();
                fLeaves.push_back(leaf);
            }
            return "[" + std::to_string(parameters[name]) + "]";
        });

    fFormula = std::make_unique<TFormula>(("cut_" + fName).c_str(), formula.c_str(), false);
    if (!fFormula->IsValid()) {
        fFormula.reset();
        throw std::runtime_error("TRestCut '" + fName + "': not valid expression (unknown observable?) " +
                                 expression);
    }
    fValues.assign(fLeaves.size(), 0);
    fTree = tree;
}

std::vector<std::string> TRestCut::GetObservables() const {
    std::vector<std::string> names;
    for (const auto* leaf : fLeaves) names.emplace_back(leaf->GetBranch()->GetName());
    return names;
}

bool TRestCut::Evaluate() const {
    if (!fTree) throw std::runtime_error("TRestCut '" + fName + "': Compile before Evaluate");
    if (!fFormula) return true;
    // The leaves of the analysis tree point to the variables of the processes (or the input tree buffers)
    for (size_t i = 0; i < fLeaves.size(); i++) fValues[i] = fLeaves[i]->GetValue();
    fFormula->SetParameters(fValues.data());
    return fFormula->Eval(0) != 0;
}
