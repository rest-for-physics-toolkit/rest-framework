#ifndef TRESTHALOEVENT_H
#define TRESTHALOEVENT_H

#include <string>
#include <vector>

#include "TRestEvent.h"

/// \class TRestHaloEvent
/// \brief One spectrum of a haloscope (e.g. RADES): the power (or amplitude) of the signal of the cavity
/// in uniform frequency bins, with optional uncertainties.
///
/// The bins are given by the frequency of the first one and the step between bins (REST units, MHz), so
/// the bin i is at GetStartFrequency() + i * GetFrequencyStep(). The values are in the unit of the event
/// (GetUnit): power in W or amplitude in V_RMS; the uncertainties, if any, have the same unit (empty
/// without uncertainties). The conversion between both is P = V_RMS^2 / R, R the impedance of the
/// receiver (VoltsToWatts, ConvertTo).
///
/// In the event tree (named `TRestHaloEvent`) the spectrum is written in the branches
/// `fHaloStartFrequency`, `fHaloFrequencyStep`, `fHaloValues`, `fHaloUncertainties` and `fHaloUnit`,
/// besides the ones of TRestEvent. The settings of the acquisition are the TRestHaloMetadata of the run,
/// not stored in each event.
///
/// \author Sophia
/// \author Cristina Margalejo
/// \author JuanAn García <juanangp@unizar.es>
class TRestHaloEvent : public TRestEvent {
   public:
    /// Unit of the values of a spectrum
    enum EValueUnit {
        V_RMS = 0,  ///< Amplitude, RMS voltage (V)
        W = 1       ///< Power (W)
    };

   private:
    double fStartFrequency = 0;          ///< Frequency of the first bin (MHz)
    double fFrequencyStep = 0;           ///< Frequency step between bins (MHz)
    std::vector<double> fValues;         ///< Value of each bin, in fUnit
    std::vector<double> fUncertainties;  ///< Uncertainty of each bin, in fUnit (empty without uncertainties)
    int fUnit = W;                       ///< Unit of the values (EValueUnit)

    // Persisted pointers for ROOT branch addresses
    std::vector<double>* fPtrValues = nullptr;
    std::vector<double>* fPtrUncertainties = nullptr;

   public:
    std::string GetClassName() const override { return "TRestHaloEvent"; }

    /// \brief Resets the event header and removes the spectrum.
    void Initialize() override;

    /// \brief Creates the TRestEvent branches plus the branches of the spectrum.
    void CreateBranches(TTree* tree) override;
    /// \brief Binds the branches written by CreateBranches for reading.
    void SetBranchAddresses(TTree* tree) override;

    /// \brief Copies the header and, if `other` is a TRestHaloEvent, its spectrum.
    void CopyFrom(const TRestEvent* other) override;
    /// \brief Moves the header and, if `other` is a TRestHaloEvent, its spectrum (left empty in it).
    void MoveFrom(TRestEvent* other) override;

    /// \brief Sets the spectrum.
    /// \param startFrequency Frequency of the first bin (MHz).
    /// \param frequencyStep Frequency step between bins (MHz), positive if there is more than one bin.
    /// \param values Value of each bin, in `unit`.
    /// \param unit Unit of the values and the uncertainties.
    /// \param uncertainties Uncertainty of each bin (empty: none, they can be set later with
    /// SetUncertainties).
    /// Throws std::invalid_argument for a step not positive or uncertainties of another size than values.
    void SetSpectrum(double startFrequency, double frequencyStep, const std::vector<double>& values,
                     EValueUnit unit, const std::vector<double>& uncertainties = {});
    /// \brief Sets the uncertainties of the spectrum (empty: removes them). Throws std::invalid_argument if
    /// the size is not the number of bins.
    void SetUncertainties(const std::vector<double>& uncertainties);
    /// \brief Sets the uncertainty of every bin to the sample standard deviation of the values of the
    /// spectrum (0 with one bin; none without bins)
    void SetStdDevUncertainties();

    /// \brief Keeps only `count` bins from the bin `first` (fewer if the spectrum ends before).
    void Crop(size_t first, size_t count);

    /// \brief Converts the values and the uncertainties to `unit` (nothing if it is already the unit).
    /// \param unit Unit wanted.
    /// \param impedance Impedance of the receiver (ohm), positive.
    void ConvertTo(EValueUnit unit, double impedance);

    /// \brief Number of bins of the spectrum.
    size_t GetNumberOfBins() const { return fValues.size(); }
    /// \brief Frequency of the first bin (MHz).
    double GetStartFrequency() const { return fStartFrequency; }
    /// \brief Frequency step between bins (MHz).
    double GetFrequencyStep() const { return fFrequencyStep; }
    /// \brief Frequency of the last bin (MHz); the start frequency without bins.
    double GetEndFrequency() const;
    /// \brief Middle of the first and the last bin (MHz).
    double GetCenterFrequency() const { return (fStartFrequency + GetEndFrequency()) / 2; }
    /// \brief Frequency of the bin `bin` (MHz); not checked against the number of bins.
    double GetFrequency(size_t bin) const { return fStartFrequency + bin * fFrequencyStep; }
    /// \brief Frequencies of all the bins (MHz).
    std::vector<double> GetFrequencies() const;
    /// \brief Bin nearest to the frequency `frequency` (MHz), -1 if it is more than half a step out of the
    /// spectrum.
    long GetBin(double frequency) const;

    /// \brief Values of the bins, in GetUnit.
    const std::vector<double>& GetValues() const { return fValues; }
    /// \brief Uncertainties of the bins, in GetUnit (empty without uncertainties).
    const std::vector<double>& GetUncertainties() const { return fUncertainties; }
    /// \brief True if the spectrum has uncertainties.
    bool HasUncertainties() const { return !fUncertainties.empty(); }
    /// \brief Unit of the values and the uncertainties.
    EValueUnit GetUnit() const { return static_cast<EValueUnit>(fUnit); }
    /// \brief Name of the unit of the values: "V_RMS" or "W".
    std::string GetUnitName() const { return UnitName(GetUnit()); }

    /// \brief Value of the bin nearest to `frequency` (MHz), in GetUnit; NaN out of the spectrum (GetBin).
    double GetValueAtFrequency(double frequency) const;
    /// \brief Value of the bin nearest to `frequency` (MHz) in `unit` (impedance in ohm for the
    /// conversion); NaN out of the spectrum.
    double GetValueAtFrequency(double frequency, EValueUnit unit, double impedance) const;

    /// \brief Prints the header, the bins (number, first, last and step), the unit and whether there are
    /// uncertainties.
    void PrintEvent() const override;
    /// \brief Draws the spectrum (value against frequency), with error bars if it has uncertainties.
    /// \param option "logy" for a logarithmic value axis; empty otherwise.
    /// \return The pad of the event, or nullptr for an event without bins.
    TPad* DrawEvent(const std::string& option = "") const override;

    /// \brief Power (W) of an RMS voltage (V) on an impedance (ohm): V^2 / R.
    static double VoltsToWatts(double volts, double impedance) { return volts * volts / impedance; }
    /// \brief RMS voltage (V) of a power (W) on an impedance (ohm): sqrt(P R), 0 for negative powers.
    static double WattsToVolts(double watts, double impedance);
    /// \brief Name of a unit: "V_RMS" or "W".
    static std::string UnitName(EValueUnit unit) { return unit == V_RMS ? "V_RMS" : "W"; }
    /// \brief Unit of a name, "V_RMS" or "W"; throws std::invalid_argument otherwise.
    static EValueUnit UnitFromName(const std::string& name);

    TRestHaloEvent() = default;
    /// \brief Copies the header and the spectrum (the branch addresses stay with `other`).
    TRestHaloEvent(const TRestHaloEvent& other);
    /// \brief Copies the header and the spectrum.
    TRestHaloEvent& operator=(const TRestHaloEvent& other);
    ~TRestHaloEvent() = default;
};

#endif
