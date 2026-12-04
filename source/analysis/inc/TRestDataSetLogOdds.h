#ifndef TRESTDATASETLOGODDS_H
#define TRESTDATASETLOGODDS_H

#include <TH1D.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "TRestDataSetProcess.h"

/// \class TRestDataSetLogOddsObservable
/// \brief An observable of a TRestDataSetLogOdds: the range and bins of its probability density function
/// (PDF).
///
/// An element of `observables` of TRestDataSetLogOdds. Keys: `observable`, `range` (required), `nBins`
/// (0 or absent: automatic, Freedman-Diaconis) and the results `pdf` and `binWidth` (written by the
/// process), e.g.
///
///     observables:
///       - {observable: "trackAnalysis_MaxTrackSigmaZ", range: [0, 5.5]}
///       - {observable: "trackAnalysis_MaxTrack_XZ_NHits", range: [0, 20], nBins: 20}
class TRestDataSetLogOddsObservable : public TRestMetadata {
   public:
    /// Observable (column of the dataset)
    std::string fObservable = "";
    /// Range of the PDF
    std::pair<double, double> fRange = {0, 0};
    /// Number of bins of the PDF; 0: computed from the reference (Freedman-Diaconis rule)
    int fNBins = 0;
    /// Result: probability of each bin (normalized to 1 in the range); its size is the number of bins used
    std::vector<double> fPDF = {};
    /// Result: width of the bins of the PDF
    double fBinWidth = 0;

    TRestDataSetLogOddsObservable();
    /// \brief Observable read from its YAML node (LoadConfig)
    TRestDataSetLogOddsObservable(const std::string& name, const YAML::Node& node);
    /// \brief Reads the fields; throws without observable, with an empty range, nBins negative or a pdf
    /// that has not nBins values (nBins given)
    void LoadConfig() override;
    void Initialize() override {}
    std::string GetClassName() const override { return "TRestDataSetLogOddsObservable"; }

    /// \brief Number of bins of the automatic binning of the values (in the range): the width
    /// 2 IQR / n^(1/3) (Freedman-Diaconis), or 3.49 sigma / n^(1/3) (Scott) if the interquartile range is 0;
    /// 1 if all the values are equal, at most kMaxBins. The values are sorted.
    static int GetAutomaticBins(std::vector<double>& values, std::pair<double, double> range);
    /// Maximum number of bins of the automatic binning
    static constexpr int kMaxBins = 10000;

    /// \brief Probability of the bin of a value, 0 outside the range [min, max) or without PDF
    double GetProbability(double value) const;
    /// \brief Probability density of a value: the probability of its bin over the bin width (0 outside the
    /// range or without PDF)
    double GetDensity(double value) const;
    /// \brief The PDF as a histogram named `name` (not attached to any directory)
    std::unique_ptr<TH1D> GetHistogram(const std::string& name) const;
};

/// \class TRestDataSetLogOdds
/// \brief Log odds of observables with respect to their PDFs in a reference dataset: -log(density) of each
/// observable and their sum. See the class documentation in TRestDataSetLogOdds.cxx.
///
/// \author JuanAn García <juanangp@unizar.es>
class TRestDataSetLogOdds : public TRestDataSetProcess {
   protected:
    /// \brief Builds the PDF of each observable in the reference: a histogram in its range normalized to 1
    /// (nBins bins, or the automatic binning of the reference entries in the range), the results pdf and
    /// binWidth of each observable. Throws if an observable has no entries in its range.
    void ComputeParameters(const TRestDataSet& reference, ROOT::RDF::RNode frame) override;

   public:
    /// The observables
    std::vector<TRestDataSetLogOddsObservable> fObservables;

    TRestDataSetLogOdds();
    /// \brief Process read from its YAML section (LoadConfig)
    TRestDataSetLogOdds(const std::string& instanceName, const YAML::Node& node);

    std::string GetClassName() const override { return "TRestDataSetLogOdds"; }
    /// \brief Reads the fields; throws without observables
    void LoadConfig() override;

    /// \brief Adds the columns GetColumn(observable) = -log(p / binWidth), with p the probability of the
    /// bin of the value of the entry in the PDF (1000 if p is 0), and GetTotalColumn() with their sum
    void Apply(TRestDataSet& dataSet) const override;
    /// \brief Writes the PDF of each observable as a histogram, pdf_<observable>
    void WriteObjects(TDirectory* directory) const override;

    /// \brief Name of the column of an observable, <name>_<observable>
    std::string GetColumn(const std::string& observable) const { return fName + "_" + observable; }
    /// \brief Name of the column of the sum, <name>_total
    std::string GetTotalColumn() const { return fName + "_total"; }
};

#endif
