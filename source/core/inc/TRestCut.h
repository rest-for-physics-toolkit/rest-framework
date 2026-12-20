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
/// The details are described in the class documentation (TRestCut.cxx).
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

    /// \brief The branches of the analysis tree read by the conditions (empty before Compile).
    std::vector<std::string> GetObservables() const;

    /// \brief True if the current values of the branches fulfill all the conditions (true without
    /// conditions). Compile first, otherwise it throws.
    bool Evaluate() const;
};

#endif
