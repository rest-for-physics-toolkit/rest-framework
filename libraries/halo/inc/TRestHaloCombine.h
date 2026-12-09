#ifndef TRESTHALOCOMBINE_H
#define TRESTHALOCOMBINE_H

#include <vector>

#include "TRestHaloEvent.h"

/// \class TRestHaloCombine
/// \brief Combines spectra of a haloscope (TRestHaloEvent) bin by bin with the weighted average that
/// minimizes the chi2: for the spectra i covering a bin, C = sum(A_i / s_i^2) / sum(1 / s_i^2) and
/// s_C = 1 / sqrt(sum(1 / s_i^2)).
///
/// The spectra are accumulated as they are added (AddEvent copies nothing), so any number of them can be
/// combined (e.g. all the spectra of a run, REST_Halo_CombineSpectra). They must have uncertainties
/// (all positive), the same unit and the same frequency step, and their bins must be on the same grid
/// (the start frequencies differ by whole steps); they can cover different frequencies (e.g. several
/// tunings of the cavity): the result covers all of them, each bin combining the spectra that contain it.
/// Combine throws if a bin inside the result is not covered by any spectrum.
///
/// It is the same average as the legacy class of halolib, which combined the spectra two by two (the
/// result does not depend on the order).
///
/// \code
/// TRestHaloCombine combine;
/// combine.AddEvent(event1);
/// combine.AddEvent(event2);
/// TRestHaloEvent combined = combine.Combine();
/// \endcode
///
/// \author Sophia
/// \author Cristina Margalejo
/// \author JuanAn García <juanangp@unizar.es>
class TRestHaloCombine {
   private:
    double fStartFrequency = 0;  ///< Frequency of the first bin of the accumulated grid (MHz)
    double fFrequencyStep = 0;   ///< Step of the grid (MHz)
    TRestHaloEvent::EValueUnit fUnit = TRestHaloEvent::W;
    std::vector<double> fWeightedSum;  ///< sum(A_i / s_i^2) of each bin
    std::vector<double> fWeightSum;    ///< sum(1 / s_i^2) of each bin
    size_t fNumberOfEvents = 0;

   public:
    /// \brief Adds a spectrum to the combination. Throws std::invalid_argument if it has no uncertainties,
    /// an uncertainty not positive, or another unit, step or grid than the spectra already added.
    void AddEvent(const TRestHaloEvent& event);

    /// \brief The combination of the spectra added (event ID 0, without time). Throws std::runtime_error
    /// with fewer than 2 spectra or if a bin of the result is not covered by any.
    TRestHaloEvent Combine() const;

    /// \brief Removes all the spectra added.
    void Clear();

    /// \brief Number of spectra added.
    size_t GetNumberOfEvents() const { return fNumberOfEvents; }
};

#endif
