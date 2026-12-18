#ifndef REST_TRestRawPulseParameters
#define REST_TRestRawPulseParameters

#include <string>
#include <utility>

#include "TRestMetadata.h"
#include "TRestPulseShapeAnalysis.h"
#include "TRestTools.h"

/// \brief Pulse detection parameters of the raw signal processes: the baseline
/// (TRestPulseShapeAnalysis::CalculateBaselineAndSigma) and the points over threshold
/// (TRestPulseShapeAnalysis::GetPointsOverThreshold). Every process using them reads them with the same keys
/// in its own section (RegisterFields); each process keeps its own defaults (initialising its member).
///
/// \author JuanAn García <juanangp@unizar.es>
struct TRestRawPulseParameters {
    /// Bins [first, second) of the baseline and its fluctuation (`baselineRange`)
    std::pair<int, int> fBaselineRange = {5, 55};

    /// Baseline calculation option (`baselineOption`): "" (mean and standard deviation), "robust" or
    /// "outliers" (TRestPulseShapeAnalysis::kBaselineOptions; the sigma of "outliers" is about 0.38 times
    /// that of gaussian noise, so pointsThreshold and signalThreshold are about 2.6 times tighter)
    std::string fBaselineOption = "";

    /// Bin range where the points over threshold are searched (`integralRange`)
    std::pair<int, int> fIntegralRange = {10, 500};

    /// Number of baseline sigmas for a point to be over threshold (`pointsThreshold`)
    double fPointsThreshold = 2;

    /// Number of baseline sigmas for a pulse to be accepted (`signalThreshold`)
    double fSignalThreshold = 5;

    /// Number of consecutive points over threshold to accept a pulse (`pointsOverThreshold`)
    int fPointsOverThreshold = 5;

    /// Number of flat points that end a pulse over threshold (`nPointsFlat`)
    int fNPointsFlat = 512;

    /// \brief The thresholds as GetPointsOverThreshold takes them: {pointsThreshold, signalThreshold}
    std::pair<double, double> GetThresholds() const { return {fPointsThreshold, fSignalThreshold}; }

    /// \brief Normalises the baseline option (throws for an unknown one); called by LoadConfig
    void Normalize() {
        fBaselineOption = TRestTools::NormalizeOption("baselineOption", fBaselineOption,
                                                      TRestPulseShapeAnalysis::kBaselineOptions);
    }

    /// \brief Registers the keys of the parameters as fields of Class, stored in its member `member`;
    /// `integralRange` only if withIntegralRange (a process searching the whole signal)
    template <typename Class>
    static void RegisterFields(TRestRawPulseParameters Class::* member, bool withIntegralRange = true) {
        auto& reg = TRestMetadataFieldRegistry::Instance();
        using S = TRestRawPulseParameters;
        reg.RegisterField<Class>("baselineRange", member, &S::fBaselineRange);
        reg.RegisterField<Class>("baselineOption", member, &S::fBaselineOption);
        if (withIntegralRange) reg.RegisterField<Class>("integralRange", member, &S::fIntegralRange);
        reg.RegisterField<Class>("pointsThreshold", member, &S::fPointsThreshold);
        reg.RegisterField<Class>("signalThreshold", member, &S::fSignalThreshold);
        reg.RegisterField<Class>("pointsOverThreshold", member, &S::fPointsOverThreshold);
        reg.RegisterField<Class>("nPointsFlat", member, &S::fNPointsFlat);
    }
};

#endif
