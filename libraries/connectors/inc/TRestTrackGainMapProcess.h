#ifndef TRESTTRACKGAINMAPPROCESS_H
#define TRESTTRACKGAINMAPPROCESS_H

#include <functional>
#include <string>
#include <vector>

#include "TRestEventProcess.h"

/// \class TRestTrackGainMapProcess
/// \brief Corrects the energy of each hit of a TRestTrackEvent for the gain of the readout at its position,
/// with a gain map (TRestDataSetGainMap); with projections (strips) the missing coordinate of each hit comes
/// from the straight line of the main track of the other projection.
///
/// \author JuanAn García <juanangp@unizar.es>
class TRestTrackGainMapProcess : public TRestEventProcess {
   private:
    /// Gain of the segment of a position relative to the whole readout (slope / fullSlope), NaN where the
    /// map has no calibration; set by InitProcess from the gain map
    std::function<double(double, double)> fRelativeGain;  //!
    /// Hit types of `projections` (in its order)
    std::vector<int> fProjectionTypes;  //!

    /// Events with tracks but no main track in one of the projections (not corrected), reported at the end
    long fNNotPaired = 0;  //!
    /// Events processed (with tracks), reported at the end
    long fNEvents = 0;  //!

    /// Observables: energy fraction (before the correction) of the hits corrected, and energy weighted mean
    /// of their factors
    double fCorrectedEnergyFraction = 0;  //!
    double fMeanCorrection = 1;           //!

   public:
    /// Dataset processed by a TRestDataSetGainMap: the gain map applied
    std::string fGainMap = "";
    /// Name of the TRestDataSetGainMap in the dataset; empty: the first one
    std::string fGainMapName = "";
    /// Two hit types (e.g. XZ and YZ for strips) whose main tracks give each other the missing coordinate;
    /// empty: the hits are corrected at their own position (they must define X and Y)
    std::vector<std::string> fProjections = {};

    /// \brief Default constructor, with the default parameters.
    TRestTrackGainMapProcess();
    /// \brief Constructor from the YAML section `node` of the instance `instanceName` (calls LoadConfig).
    TRestTrackGainMapProcess(const std::string& instanceName, const YAML::Node& node);
    /// \brief Constructor from the section `sectionName` of the YAML file `fileName` (calls LoadConfig).
    TRestTrackGainMapProcess(const std::string& fileName, const std::string& sectionName);

    /// \brief Reads the registered fields from the YAML section and checks the projections.
    void LoadConfig() override;
    /// \brief Reads the gain map (throws without gainMap, or if its whole readout is not calibrated) and
    /// registers the observables.
    void InitProcess() override;
    /// \brief Copies the tracks of the input with the energy of each hit corrected.
    /// \return False if the event has no tracks.
    bool ProcessEvent(const TRestEvent& input, TRestEvent& output) override;
    /// \brief Reports the events whose projections could not be paired (not corrected).
    void EndProcess() override;

    std::string GetInputEvent() const override { return "TRestTrackEvent"; }
    std::string GetOutputEvent() const override { return "TRestTrackEvent"; }

    std::string GetClassName() const override { return "TRestTrackGainMapProcess"; }
};

#endif
