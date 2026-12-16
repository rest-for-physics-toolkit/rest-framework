#ifndef TRESTCUT_H
#define TRESTCUT_H

#include <TFormula.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "TRestMetadata.h"

class TLeaf;
class TTree;

/// \class TRestCut
/// \brief Cut on the observables of the analysis tree: a set of named conditions that must all be
/// fulfilled.
///
/// The conditions are C++ expressions of the branches of the analysis tree (`processName_observable`),
/// e.g. "trackLineAnalysis_OriginX > 20 && trackLineAnalysis_OriginX < 225". They are used:
/// * by any process, with its `cuts` parameter (names of TRestCut defined in the manager): the event is
///   rejected after the process if it does not pass them (TRestEventProcess::PassCuts), so a process can
///   cut on its own observables and on those of the previous processes and of the input file;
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
///
/// \author Kaixiang Ni
/// \author JuanAn García <juanangp@unizar.es>
class TRestCut : public TRestMetadata {
   private:
    /// Analysis tree the formula reads (Compile), not owned
    TTree* fTree = nullptr;  //!
    /// Expression with the observables replaced by parameters [i]
    std::unique_ptr<TFormula> fFormula;  //!
    /// Leaf of each parameter of the formula
    std::vector<TLeaf*> fLeaves;  //!
    /// Current values of the parameters, passed to the formula
    mutable std::vector<double> fValues;  //!

   public:
    /// Conditions, name: expression of the analysis tree branches. All of them must be fulfilled
    std::map<std::string, std::string> fConditions;

    TRestCut();  ///< Default constructor (no conditions).
    /// \brief Constructs from a YAML node (LoadConfig).
    TRestCut(const std::string& instanceName, const YAML::Node& node);
    /// \brief Constructs from a section of a YAML file (LoadConfig).
    TRestCut(const std::string& fileName, const std::string& sectionName);

    /// \brief Returns "TRestCut".
    std::string GetClassName() const override { return "TRestCut"; }

    /// \brief Reads `conditions`; throws for an empty condition.
    void LoadConfig() override;
    /// \brief Nothing to initialize (see Compile).
    void Initialize() override {}

    /// \brief All the conditions together, "(c1) && (c2) && ...", e.g. for TTree::Draw or
    /// RDataFrame::Filter. Empty without conditions.
    std::string GetExpression() const;

    /// \brief The cut called `name` in `cuts` (the last one if repeated). Throws "<context>: TRestCut 'name'
    /// not found" if there is none.
    static TRestCut* Find(const std::vector<TRestCut*>& cuts, const std::string& name,
                          const std::string& context);

    /// \brief The expressions (GetExpression) of the cuts `names` of `cuts` joined by &&, each in
    /// parentheses; empty without names or conditions. Throws as Find if a cut is missing. The expression of
    /// a cut on a dataset can use run parameters, dates and units: see TRestDataSet::ExpandExpression.
    static std::string JoinExpressions(const std::vector<TRestCut*>& cuts,
                                       const std::vector<std::string>& names, const std::string& context);

    /// \brief Prepares the evaluation of the conditions on the current values of the branches of `tree`
    /// (e.g. the output analysis tree during the pipeline). Nothing is done if it is already compiled for
    /// this tree. Throws if an observable is not a scalar or the expression is not valid.
    void Compile(TTree* tree);

    /// \brief True if the current values of the branches fulfill all the conditions (true without
    /// conditions). Compile first, otherwise it throws.
    bool Evaluate() const;
};

#endif
