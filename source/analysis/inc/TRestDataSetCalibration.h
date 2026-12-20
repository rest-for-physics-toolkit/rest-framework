#ifndef TRESTDATASETCALIBRATION_H
#define TRESTDATASETCALIBRATION_H

#include <TGraph.h>
#include <TH1D.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "TRestDataSetProcess.h"
#include "TRestSystemOfUnits.h"

/// \class TRestDataSetCalibrationPeak
/// \brief A peak of a calibration (TRestDataSetCalibration, TRestDataSetGainMap): its energy and
/// the range of the observable where it is fitted.
///
/// An element of `peaks` of TRestDataSetCalibration. Keys: `energy`, `range` and `window` (configuration),
/// and the results `position`, `fwhm`, `fitRange`, `fitStatus` and `fitParameters` (written by the
/// calibration), e.g.
///
///     peaks:
///       - {energy: "5.9 keV", window: [0.2, 0.05]}  # fitted on its low energy side
///       - {energy: "2.9 keV", window: [0.3, 0.3]}
///       - {energy: "8.0 keV", range: [4000, 6500]}
class TRestDataSetCalibrationPeak : public TRestMetadata {
   public:
    /// Energy of the peak (keV by default, e.g. "5.9 keV")
    TRestWithUnits<REST_Units::Energy> fEnergy = 0;
    /// Range of the observable where the peak is fitted; automatic if the first value is not lower than the
    /// second (default)
    std::pair<double, double> fRange = {0, 0};
    /// Fit window of the peak without range, relative to its estimated position: from (1 - first) to
    /// (1 + second) times it, e.g. [0.2, 0.05] fits the low energy side of the peak; [0, 0] (default): the
    /// `window` of the calibration on both sides
    std::pair<double, double> fWindow = {0, 0};
    /// Result (TRestDataSetCalibration): mean of the gaussian fit, in units of the observable
    double fPosition = 0;
    /// Result (TRestDataSetCalibration): FWHM of the gaussian fit relative to its mean, in %
    double fFWHM = 0;
    /// Result (TRestDataSetCalibration): range of the observable where the peak was fitted
    std::pair<double, double> fFitRange = {0, 0};
    /// Result (TRestDataSetCalibration): status of the fit (0: converged)
    int fFitStatus = -1;
    /// Result (TRestDataSetCalibration): free parameters of the fit, name: [value, error], depending on
    /// peakModel and background (TRestPeakFit::Peak::parameters). A YAML map: a std::map member here
    /// crashes rootcling (ROOT 6.36) when the detector dictionary is generated
    YAML::Node fFitParameters;

    TRestDataSetCalibrationPeak();
    /// \brief Peak read from its YAML node (LoadConfig)
    TRestDataSetCalibrationPeak(const std::string& name, const YAML::Node& node);
    /// \brief Reads the fields of the node; throws if the energy is not positive
    void LoadConfig() override;
    void Initialize() override {}
    std::string GetClassName() const override { return "TRestDataSetCalibrationPeak"; }

    /// \brief Whether a fit range is given (first value lower than the second)
    bool HasRange() const { return fRange.first < fRange.second; }
    /// \brief The relative fit window (below, above the position) of the peak: its `window` if given,
    /// otherwise `window` (that of the calibration) on both sides
    std::pair<double, double> GetWindow(double window) const {
        return fWindow.first > 0 || fWindow.second > 0 ? fWindow : std::make_pair(window, window);
    }
};

/// \class TRestDataSetCalibration
/// \brief Energy calibration of a dataset: fits the peaks of known energy in the spectrum of an observable
/// of the reference and adds the calibrated energy, a linear function of the observable. See the class
/// documentation in TRestDataSetCalibration.cxx.
///
/// \author JuanAn García <juanangp@unizar.es>
class TRestDataSetCalibration : public TRestDataSetProcess {
   private:
    /// Spectrum of the observable in the reference, with the peak fits
    std::unique_ptr<TH1D> fSpectrum;  //!
    /// Energy against the position of the peaks, with the linear fit
    std::unique_ptr<TGraph> fLinearFit;  //!

   protected:
    /// \brief Fits the peaks of the spectrum of the observable in the reference and the calibration line:
    /// the results peaks (position, fwhm, fit...), slope and intercept; the spectrum and linearFit kept
    void ComputeParameters(const TRestDataSet& reference, ROOT::RDF::RNode frame) override;
    /// \brief Reads the spectrum and linearFit of a stored calibration
    void ReadObjects(TDirectory* directory) override;

   public:
    /// Observable calibrated
    std::string fObservable = "";
    /// Name of the calibrated observable: the column <name>_<calibratedObservable> (calib_Energy as legacy)
    std::string fCalibratedObservable = "Energy";
    /// Peaks of known energy; the first one should be the maximum of the spectrum
    std::vector<TRestDataSetCalibrationPeak> fPeaks;
    /// Number of bins of the spectrum
    int fNBins = 1024;
    /// Range of the observable of the spectrum
    std::pair<double, double> fRange = {0, 0};
    /// Add the point (0, 0) to the linear fit (as legacy)
    bool fZeroPoint = true;
    /// Shape of the peaks: "gaussian" (as legacy) or "crystalBall" (TRestPeakFit)
    std::string fPeakModel = "gaussian";
    /// Background under the peaks: "none" (as legacy), "constant" or "linear" (TRestPeakFit)
    std::string fBackground = "none";
    /// Half width of the fit window of a peak without range, relative to its estimated position (as legacy)
    double fWindow = 0.15;
    /// Search each peak in its range (or estimated window) and fit it around the peak found
    /// (TRestPeakFit::FindPeak)
    bool fPeakSearch = false;
    /// Results: energy = slope * observable + intercept (keV)
    double fSlope = 0;
    /// Result: intercept of the calibration line (keV)
    double fIntercept = 0;

    TRestDataSetCalibration();
    /// \brief Calibration read from its YAML section (LoadConfig)
    TRestDataSetCalibration(const std::string& instanceName, const YAML::Node& node);
    ~TRestDataSetCalibration() override;

    std::string GetClassName() const override { return "TRestDataSetCalibration"; }
    /// \brief Reads the fields; throws without observable, calibratedObservable or peaks, with nBins not
    /// positive or window not in (0, 1), or with an unknown peakModel or background (normalised otherwise)
    void LoadConfig() override;

    /// \brief Adds the column GetEnergyColumn() = slope * observable + intercept (keV)
    void Apply(TRestDataSet& dataSet) const override;
    /// \brief Writes the spectrum (with the peak fits) and linearFit
    void WriteObjects(TDirectory* directory) const override;

    /// \brief Name of the calibrated energy column, <name>_<calibratedObservable>
    std::string GetEnergyColumn() const { return fName + "_" + fCalibratedObservable; }
    /// \brief Spectrum of the observable in the reference, with the peak fits (nullptr before the
    /// parameters are obtained)
    TH1D* GetSpectrum() const { return fSpectrum.get(); }
    /// \brief Energy against the position of the peaks, with the linear fit (nullptr before the parameters
    /// are obtained)
    TGraph* GetLinearFit() const { return fLinearFit.get(); }
};

#endif
