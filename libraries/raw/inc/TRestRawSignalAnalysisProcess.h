#ifndef TRESTRAWSIGNALANALYSISPROCESS_H
#define TRESTRAWSIGNALANALYSISPROCESS_H

#include <vector>

#include "TRestEventProcess.h"
#include "TRestPulseShapeAnalysis.h"
class TRestRawSignalEvent;

/// \class TRestRawSignalAnalysisProcess
/// \brief Computes pulse-shape observables for each signal inside a raw signal event.
///
/// The parameters (YAML keys), the observables and an example are described in the class documentation
/// (TRestRawSignalAnalysisProcess.cxx).
///
/// \author Javier Galán <javier.galan@unizar.es>
/// \author JuanAn García <juanangp@unizar.es>
class TRestRawSignalAnalysisProcess : public TRestEventProcess {
   private:
    struct SignalObservables {
        std::vector<int> SignalsID;
        std::vector<double> Baseline;
        std::vector<double> BaselineSigma;
        std::vector<double> AmpSgnMaxMethod;
        std::vector<double> AmpSgnIntMethod;
        std::vector<double> RiseTime;
        std::vector<double> RiseSlope;
        std::vector<double> PeakTime;
        std::vector<double> Width;
        std::vector<int> PointsOverThr;
        std::vector<bool> Saturated;

        double BaselineAvg = 0.0;
        double BaselineSigmaAvg = 0.0;
        int TimeBinLength = 0.0;
        int NSignals = 0;
        int NGoodSignals = 0;
        double FullIntegralSum = 0.0;
        double ThresholdIntegralSum = 0.0;

        double RiseSlopeAvg = 0.0;
        double SlopeIntegral = 0.0;
        double RateOfChangeAvg = 0.0;
        double RiseTimeAvg = 0.0;
        double MaxIntegral = 0.0;
        double IntegralBalance = 0.0;
        double AmplitudeIntegralRatio = 0.0;
        double MinPeakAmplitude = 0.0;
        double MaxPeakAmplitude = 0.0;
        double PeakAmplitudeIntegral = 0.0;
        double MinEventValue = 0.0;
        double AmplitudeRatio = 0.0;
        double MaxPeakTime = 0.0;
        double MinPeakTime = 0.0;
        double MaxPeakTimeDelay = 0.0;
        double AveragePeakTime = 0.0;
        double AmplitudeAvg = 0.0;
        double IntegralAvg = 0.0;
        double WidthAvg = 0.0;
        double PointsOverThrAvg = 0.0;

        void clear() {
            auto clear_vectors = [](auto&... vecs) { (vecs.clear(), ...); };
            clear_vectors(SignalsID, Baseline, BaselineSigma, AmpSgnMaxMethod, AmpSgnIntMethod, RiseTime,
                          RiseSlope, PeakTime, Width, PointsOverThr, Saturated);

            BaselineAvg = BaselineSigmaAvg = 0.0;
            TimeBinLength = NSignals = NGoodSignals = 0;
            FullIntegralSum = ThresholdIntegralSum = RiseSlopeAvg = SlopeIntegral = 0.0;
            RateOfChangeAvg = RiseTimeAvg = MaxIntegral = IntegralBalance = 0.0;
            AmplitudeIntegralRatio = MinPeakAmplitude = MaxPeakAmplitude = 0.0;
            PeakAmplitudeIntegral = MinEventValue = AmplitudeRatio = 0.0;
            MaxPeakTime = MinPeakTime = MaxPeakTimeDelay = AveragePeakTime = 0.0;
            AmplitudeAvg = IntegralAvg = WidthAvg = PointsOverThrAvg = 0.0;
        }
    };

    SignalObservables fObs;

   public:
    /// Pulse detection parameters (the observables are calculated in integralRange); the defaults of
    /// TRestPulseShapeAnalysis::PulseParameters
    TRestPulseShapeAnalysis::PulseParameters fPulse;

    /// Method to find the peak amplitude and time (TRestPulseShapeAnalysis::kMaxOptions)
    std::string fMaxOption = "tripleMaxAverage";

    /// \brief Default constructor (no configuration).
    TRestRawSignalAnalysisProcess();
    /// \brief Constructor from the YAML node of the process section.
    TRestRawSignalAnalysisProcess(const std::string& instanceName, const YAML::Node& node);
    /// \brief Constructor from a YAML file and the name of the process section.
    TRestRawSignalAnalysisProcess(const std::string& fileName, const std::string& sectionName);

    /// \brief Reads analysis parameters (ranges, thresholds and options) from YAML.
    virtual void LoadConfig() override;
    /// \brief Registers the observables.
    void InitProcess() override;
    /// \brief Analyzes one input event and fills signal/event-level observables.
    bool ProcessEvent(const TRestEvent& input, TRestEvent& output) override;
    /// \brief Nothing to finalize.
    void EndProcess() override;

    std::string GetInputEvent() const override { return "TRestRawSignalEvent"; }
    std::string GetOutputEvent() const override { return "TRestRawSignalEvent"; }

    std::string GetClassName() const override { return "TRestRawSignalAnalysisProcess"; }
    // void PrintMetadata() override;
};

#endif
