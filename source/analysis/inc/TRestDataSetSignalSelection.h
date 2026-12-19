#ifndef TRESTDATASETSIGNALSELECTION_H
#define TRESTDATASETSIGNALSELECTION_H

#include <string>
#include <utility>
#include <vector>

#include "TRestDataSetProcess.h"

/// \class TRestDataSetSignalSelection
/// \brief Selection of the entries of a dataset in the range of an observable holding a quantile interval of
/// the signal (the reference), e.g. the 80% of a calibration with the lowest log odds. See the class
/// documentation in TRestDataSetSignalSelection.cxx.
///
/// \author JuanAn García <juanangp@unizar.es>
class TRestDataSetSignalSelection : public TRestDataSetProcess {
   protected:
    /// \brief The range of the observable between the quantiles of the reference, and the fraction of the
    /// reference in it. Throws if the reference has no entries.
    void ComputeParameters(const TRestDataSet& reference, ROOT::RDF::RNode frame) override;

   public:
    /// Observable (column of the dataset)
    std::string fObservable = "";
    /// Quantile interval [lower, upper] of the reference kept (0 and 1: no limit on that side)
    std::pair<double, double> fQuantiles = {0, 1};
    /// The cuts of the reference also applied to the dataset processed (always when the reference is the
    /// dataset processed)
    bool fApplyCuts = false;
    /// Names of the TRestCut of the manager that are part of the selection: applied to the dataset processed,
    /// and the reference entries not passing them count as out of the range (in the efficiency)
    std::vector<std::string> fSelectionCuts = {};
    /// Number of folds (foldColumn modulo folds, as TRestDataSetTMVA): with folds > 1, a range per fold, each
    /// one holding the quantiles of the reference entries of its fold (the same efficiency in every fold)
    int fFolds = 1;
    /// Integer column of the folds (with folds > 1)
    std::string fFoldColumn = "eventID";

    /// Result: range of the observable [min, max] between the quantiles (-inf, inf: no limit)
    std::pair<double, double> fRange = {0, 0};
    /// Result: fraction of the reference in the range (the signal efficiency; with folds, in the range of the
    /// fold of each entry)
    double fEfficiency = 0;
    /// Result with folds > 1: the range of each fold (fRange is then the lowest min and the highest max)
    std::vector<std::pair<double, double>> fRanges = {};
    /// Result with folds > 1: the fraction of the reference entries of each fold in its range
    std::vector<double> fEfficiencies = {};

    TRestDataSetSignalSelection();
    /// \brief Process read from its YAML section (LoadConfig)
    TRestDataSetSignalSelection(const std::string& instanceName, const YAML::Node& node);

    std::string GetClassName() const override { return "TRestDataSetSignalSelection"; }
    /// \brief Reads the fields; throws without observable, with quantiles out of 0 <= lower < upper <= 1,
    /// with folds < 1 or with folds > 1 and no foldColumn
    void LoadConfig() override;

    /// \brief Expression of the fold of an entry, foldColumn modulo folds (non-negative); "0" with one fold
    std::string GetFoldExpression() const {
        return TRestDataSetProcess::GetFoldExpression(fFolds, fFoldColumn);
    }

    /// \brief Keeps the entries of the dataset with the observable in the range (of their fold) that pass the
    /// selection cuts and, with applyCuts or when the reference is the dataset itself, the cuts (filters)
    void Apply(TRestDataSet& dataSet) const override;
};

#endif
