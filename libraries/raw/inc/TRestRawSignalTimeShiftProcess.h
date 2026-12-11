#ifndef TRESTRAWSIGNALTIMESHIFTPROCESS_H
#define TRESTRAWSIGNALTIMESHIFTPROCESS_H

#include <utility>
#include <vector>

#include "TRestEventProcess.h"
#include "TRestMetadata.h"

/// \class TRestTimeShiftBlock
/// \brief One group of signals delayed by the same number of samples (e.g. an AGET chip): an entry of the
/// `channels` list of TRestRawSignalTimeShiftProcess. YAML keys: `channelRange`, `group`, `shift`, and the
/// results of a measurement (`shiftsFile`) `offset` and `entries`.
class TRestTimeShiftBlock : public TRestMetadata {
   public:
    /// Signal ID ranges [min, max] (inclusive) of the block.
    std::vector<std::pair<int, int>> fChannelRange;

    /// The blocks of different groups see the same charge at the same time (e.g. the X and the Y strips of
    /// a Micromegas): their times give the offsets.
    int fGroup = 0;

    /// Delay of the signals of the block, in samples (negative: earlier); minus the rounded offset when
    /// measured (`shiftsFile`).
    int fShift = 0;

    /// Measured time offset of the block, in samples (`shiftsFile`).
    double fOffset = 0;

    /// Events of the measurement with signals in the block and in a block of another group.
    int fEntries = 0;

    /// \brief Default constructor (no signals, no shift).
    TRestTimeShiftBlock();
    /// \brief Constructor from the YAML node of one `channels` entry.
    TRestTimeShiftBlock(const std::string& name, const YAML::Node& node);
    /// \brief Reads the registered keys of the block from its YAML node.
    void LoadConfig() override;
    void Initialize() override {}
    std::string GetClassName() const override { return "TRestTimeShiftBlock"; }

    /// \brief Whether `signalID` is in one of the ranges of the block.
    bool ContainsID(int signalID) const;
};

class TRestRawSignalEvent;

/// \class TRestRawSignalTimeShiftProcess
/// \brief Time offsets of the acquisition between blocks of channels (e.g. AGET chips of one card that
/// stop sampling a clock cycle apart): measures the time of each block in each event and delays the
/// signals of each block by a whole number of samples.
///
/// **Measurement.** In each event, the time of a block is the mean peak time (in samples, the maximum
/// of the points over threshold interpolated with its neighbours) of its signals with points over threshold,
/// weighted by their amplitudes (that maximum over the baseline), before any shift: the observable
/// `BlockTimes` (a value per block of `channels`, -1 without signals). The points over threshold are found
/// as in the zero suppression of TRestRawToDetectorSignalProcess, with the same keys (`baselineRange`,
/// `baselineOption`, `integralRange`, `pointsThreshold`, `signalThreshold`, `pointsOverThreshold`,
/// `nPointsFlat`): with the values of the analysis, the noise of the channels without charge is not taken
/// as a signal. The blocks of different `group` see the same charge at the same time (e.g. the X and the Y
/// strips of a Micromegas), so the times of a pair of them differ by their offsets.
///
/// **Correction.** The shift of each block is its `shift`, or, with `shiftsFile`, measured on that file: a
/// run processed by this process with the observable BlockTimes, e.g. a calibration (instance
/// `shiftsName`, this one if empty; its events selected by `shiftsCut`, an expression of its analysis
/// tree). For each pair of blocks a, b of different groups, the median m_ab of T_a - T_b over the n_ab
/// events with signals in both (robust to the events with noise or a second pulse in a block); the offsets
/// o (samples) minimize sum n_ab (m_ab - (o_a - o_b))^2 (the offset of the first block with entries 0); the
/// shift of a block is minus its offset rounded (a warning when an offset is more than `maxResidual`
/// samples from a whole number, e.g. events with and without the offset mixed). The same shifts are applied
/// to all the events of the run processed: the calibration again and the background of its period. Sample
/// i of a shifted signal becomes sample i + shift, the samples moved out of the window are lost and the
/// ones left empty take the value of the first (or last) sample. A channel in no block is not changed; a
/// channel in two blocks or an inverted range is an error. The event is never dropped.
///
/// The offsets, shifts and entries used are stored in the configuration of the process (`channels`).
///
/// Example (the four AGET chips of a Micromegas: measured on a calibration processed with the observable
/// BlockTimes, then applied with shiftsFile: "<that calibration>.root"):
/// \code
/// chipTimeShift:
///   class: "TRestRawSignalTimeShiftProcess"
///   shiftsFile: ""                   # the output of the calibration processed by this process
///   baselineRange: [20, 140]        # the zero suppression of the analysis
///   integralRange: [150, 450]
///   pointsThreshold: 3
///   signalThreshold: 7
///   pointsOverThreshold: 7
///   channels:
///     - {channelRange: [[4320, 4391]], group: 0}   # X strips
///     - {channelRange: [[4392, 4463]], group: 0}
///     - {channelRange: [[4464, 4535]], group: 1}   # Y strips
///     - {channelRange: [[4536, 4607]], group: 1}
///   observables: ["BlockTimes"]
/// \endcode
///
/// \author JuanAn García <juanangp@unizar.es>
class TRestRawSignalTimeShiftProcess : public TRestEventProcess {
   private:
    /// Observable: time of each block in the event (samples), -1 without signals
    std::vector<double> fBlockTimes;

   public:
    /// Blocks of channels, their groups and shifts (YAML key: "channels"); a channel in no block is not
    /// shifted.
    std::vector<TRestTimeShiftBlock> fBlocks;

    /// Bins [first, second) of the baseline of the signals (measurement).
    std::pair<int, int> fBaselineRange = {5, 55};

    /// Baseline calculation option (measurement), see TRestPulseShapeAnalysis.
    std::string fBaselineOption = "";

    /// Bin range where the points over threshold are searched (measurement).
    std::pair<int, int> fIntegralRange = {100, 500};

    /// Number of baseline sigmas for a point to be over threshold (measurement).
    double fPointsThreshold = 3;

    /// Number of baseline sigmas for a pulse to be accepted (measurement).
    double fSignalThreshold = 5;

    /// Number of consecutive points over threshold to accept a pulse (measurement).
    int fPointsOverThreshold = 5;

    /// Number of flat points that end a pulse over threshold (measurement).
    int fNPointsFlat = 512;

    /// Run processed by this process (observable BlockTimes) where the shifts are measured; empty: the
    /// `shift` of the blocks.
    std::string fShiftsFile = "";

    /// Instance of this process in fShiftsFile; empty: the name of this one.
    std::string fShiftsName = "";

    /// Selection of the events of fShiftsFile (expression of its analysis tree); empty: all.
    std::string fShiftsCut = "";

    /// Maximum distance of a measured offset to a whole number of samples without a warning.
    double fMaxResidual = 0.25;

    /// \brief Default constructor (no blocks).
    TRestRawSignalTimeShiftProcess();
    /// \brief Constructor from the YAML node of the process section.
    TRestRawSignalTimeShiftProcess(const std::string& instanceName, const YAML::Node& node);
    /// \brief Constructor from a YAML file and the name of the process section.
    TRestRawSignalTimeShiftProcess(const std::string& fileName, const std::string& sectionName);

    /// \brief Reads and checks the configuration (blocks, ranges, thresholds).
    void LoadConfig() override;
    /// \brief Registers BlockTimes; with shiftsFile measures the shifts on it (MeasureShifts).
    void InitProcess() override;
    /// \brief Copies the input event, measures the time of each block (BlockTimes) and shifts the samples
    /// of the signals of each block.
    bool ProcessEvent(const TRestEvent& input, TRestEvent& output) override;
    void EndProcess() override {}

    std::string GetInputEvent() const override { return "TRestRawSignalEvent"; }
    std::string GetOutputEvent() const override { return "TRestRawSignalEvent"; }
    std::string GetClassName() const override { return "TRestRawSignalTimeShiftProcess"; }

    /// \brief The shift of `signalID` (0 if it is in no block).
    int GetShift(int signalID) const;

    /// \brief The block of `signalID`, -1 if it is in none.
    int GetBlock(int signalID) const;

    /// \brief The time of each block in an event (BlockTimes): mean peak time of the signals with points
    /// over threshold weighted by their amplitudes, in samples; -1 for a block without signals.
    std::vector<double> GetBlockTimes(const TRestRawSignalEvent& event) const;

    /// \brief Measures the offsets of the blocks on the BlockTimes of the events of fShiftsFile and sets
    /// offset, shift and entries of each block.
    /// \return Number of events with signals in blocks of two groups
    int MeasureShifts();

    /// \brief Fit of the offsets of the blocks (samples) from their times in each event (-1: no signals):
    /// least squares on the medians of the differences of each pair of blocks of different groups, weighted
    /// by their events, the offset of the first block with entries 0; sets offset, shift (minus the rounded
    /// offset) and entries of each block.
    /// \return Number of events with signals in blocks of two groups
    static int FitOffsets(const std::vector<std::vector<double>>& blockTimes,
                          std::vector<TRestTimeShiftBlock>& blocks);

    /// \brief The samples delayed by `shift` (sample i becomes sample i + shift): the samples moved out of
    /// the window are lost and the ones left empty take the value of the first (or last) sample.
    static std::vector<short> Shift(const std::vector<short>& samples, int shift);
};

#endif
