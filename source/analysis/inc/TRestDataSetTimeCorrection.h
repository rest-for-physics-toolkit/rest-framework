#ifndef TRESTDATASETTIMECORRECTION_H
#define TRESTDATASETTIMECORRECTION_H

#include <TGraphErrors.h>
#include <TH1D.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "TRestDataSetProcess.h"

/// \class TRestDataSetTimeCorrection
/// \brief Correction of the drift in time of an observable (e.g. the gain): the position of a line of the
/// reference is measured in blocks of entries in time, and the observable of each event is scaled by the
/// position of its block relative to the first one. See the class documentation in
/// TRestDataSetTimeCorrection.cxx.
///
/// \author JuanAn García <juanangp@unizar.es>
class TRestDataSetTimeCorrection : public TRestDataSetProcess {
   private:
    /// Spectrum of the observable in each block, with the fit (or median) of the line
    std::vector<std::unique_ptr<TH1D>> fSpectra;  //!
    /// Position of the line against the time of the blocks (the valid ones), with its errors
    std::unique_ptr<TGraphErrors> fDrift;  //!

   protected:
    /// \brief Measures the position of the line in each block of the reference (the cuts applied): the
    /// results blockStarts, blockTimes, blockEntries, positions, positionErrors, rejected blocks and
    /// referencePosition; the spectra and the drift graph kept
    void ComputeParameters(const TRestDataSet& reference, ROOT::RDF::RNode frame) override;
    /// \brief Reads the spectra and the drift graph of a stored correction
    void ReadObjects(TDirectory* directory) override;

   public:
    /// Observable corrected, whose line is measured in the reference
    std::string fObservable = "";
    /// Time of the events, in the same units as blockStarts (e.g. timeSeconds)
    std::string fTimeObservable = "timeSeconds";
    /// Name of the corrected observable: the column <name>_<correctedObservable>
    std::string fCorrectedObservable = "Energy";
    /// Entries of the reference (the cuts applied, the observable in range) in each block
    int fEntriesPerBlock = 2000;
    /// Range of the observable of the spectra, where the line is measured
    std::pair<double, double> fRange = {0, 0};
    /// Number of bins of the spectra
    int fNBins = 100;
    /// Position of the line in a block: "fit" (gaussian, the median if it fails) or "median"
    std::string fPeakEstimator = "fit";
    /// Half-width of the window of the line in its sigmas, following it in each block; 0: the whole range
    double fFitWindow = 0;
    /// Position at the time of an event: "none" (that of its block) or "linear" (between the block times)
    std::string fInterpolation = "none";

    /// Result: time of the first entry of each block; an event belongs to the last block started before it
    std::vector<double> fBlockStarts = {};
    /// Result: mean time of the entries of each block
    std::vector<double> fBlockTimes = {};
    /// Result: entries of each block
    std::vector<int> fBlockEntries = {};
    /// Result: position of the line in each block (that of a rejected block interpolated in time)
    std::vector<double> fPositions = {};
    /// Result: error of the position of each block (NaN for a rejected block)
    std::vector<double> fPositionErrors = {};
    /// Result: the blocks without a valid position, interpolated from their valid neighbours
    std::vector<int> fRejectedBlocks = {};
    /// Result: the reason of each rejected block
    std::vector<std::string> fRejectionReasons = {};
    /// Result: position of the line in the first block, the reference of the correction
    double fReferencePosition = 0;

    TRestDataSetTimeCorrection();
    /// \brief Correction read from its YAML section (LoadConfig)
    TRestDataSetTimeCorrection(const std::string& instanceName, const YAML::Node& node);
    ~TRestDataSetTimeCorrection() override;

    std::string GetClassName() const override { return "TRestDataSetTimeCorrection"; }
    /// \brief Reads the fields; throws without observable, timeObservable or correctedObservable, with
    /// entriesPerBlock or nBins not positive, without a range or with fitWindow negative; peakEstimator and
    /// interpolation normalised
    void LoadConfig() override;

    /// \brief Adds the columns GetCorrectedColumn() = observable * GetFactorColumn() and GetFactorColumn() =
    /// referencePosition / position at the time of the event (of its block, or interpolated; NaN for an event
    /// without a finite time)
    void Apply(TRestDataSet& dataSet) const override;
    /// \brief Writes the spectra of the blocks (spectrum_<block>) and the drift graph
    void WriteObjects(TDirectory* directory) const override;

    /// \brief Name of the corrected column, <name>_<correctedObservable>
    std::string GetCorrectedColumn() const { return fName + "_" + fCorrectedObservable; }
    /// \brief Name of the column of the correction factor, <name>_Factor
    std::string GetFactorColumn() const { return fName + "_Factor"; }
    /// \brief Index of the block of a time: the last block started before it (the first one before all)
    static size_t BlockIndex(const std::vector<double>& blockStarts, double time);
    /// \brief Position at a time interpolated linearly between the mean times of the blocks (that of the
    /// first block before its time, of the last one after it); NaN without blocks
    static double InterpolatePosition(const std::vector<double>& blockTimes,
                                      const std::vector<double>& positions, double time);
    /// \brief Spectrum of a block, with the fit (or median) of the line; nullptr if there is none
    TH1D* GetSpectrum(size_t block) const;
    /// \brief Position of the line against the time of the valid blocks (nullptr before the parameters are
    /// obtained)
    TGraphErrors* GetDrift() const { return fDrift.get(); }
};

#endif
