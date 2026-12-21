#ifndef TRESTRAWSIGNALTIMESHIFTPROCESS_H
#define TRESTRAWSIGNALTIMESHIFTPROCESS_H

#include <string>
#include <utility>
#include <vector>

#include "TRestEventProcess.h"
#include "TRestMetadata.h"
#include "TRestPulseShapeAnalysis.h"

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
/// The parameters (YAML keys), the observables and an example are described in the class documentation
/// (TRestRawSignalTimeShiftProcess.cxx).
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

    /// Pulse detection parameters of the measurement (defaults: integralRange {100, 500}, pointsThreshold 3).
    TRestPulseShapeAnalysis::PulseParameters fPulse = {{5, 55}, "", {100, 500}, 3, 5, 5, 512};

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
    /// \brief Registers BlockTimes; with shiftsFile measures the shifts on it (MeasureShifts), once for the
    /// instances with the same input (the threads of a run).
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

    /// \brief The column of the analysis tree of fShiftsFile with the block times: `<instance>_BlockTimes`,
    /// the instance shiftsName (this one if empty).
    std::string GetShiftsColumn() const;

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
