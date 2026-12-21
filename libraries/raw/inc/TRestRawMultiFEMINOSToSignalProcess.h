#ifndef TRESTRAWMULTIFEMINOSTOSIGNALPROCESS_H
#define TRESTRAWMULTIFEMINOSTOSIGNALPROCESS_H

#include <cstdio>
#include <optional>
#include <vector>

#include "TRestEventProcess.h"

class TRestRawSignalEvent;

/// \class TRestRawMultiFEMINOSToSignalProcess
/// \brief Decodes the binary files (.aqs) of the Feminos cards, a single card or several through a TCM,
/// into TRestRawSignalEvent.
///
/// The parameters (YAML keys), the observables and an example are described in the class documentation
/// (TRestRawMultiFEMINOSToSignalProcess.cxx).
///
/// \author Javier Galán <javier.galan@unizar.es>
/// \author JuanAn García <juanangp@unizar.es>
class TRestRawMultiFEMINOSToSignalProcess : public TRestEventProcess {
   private:
    FILE* fInputBinFile = nullptr;
    long long fFileSize = 0;
    long long fBytesRead = 0;
    bool fFinished = false;

    /// Start time of the run, from the header of the file (s)
    double fStartTime = 0;
    /// Header (Start of Event) of the next event found at the end of a frame of the current one
    std::optional<std::pair<unsigned int, double>> fNextEventHeader;
    bool fFirstEvent = true;

    /// Buffer of the current frame (short words, with its prefix and size)
    std::vector<unsigned short> fFrame;
    /// Inside a built event: the event ends at the End of Built Event, not at the End of Event
    bool fInBuiltEvent = false;

    /// State of the event being decoded
    TRestRawSignalEvent* fEvent = nullptr;
    bool fEventIDSet = false;
    unsigned int fEventCount = 0;
    /// The current built event has a card with another event count (out of sync)
    bool fEventOutOfSync = false;
    /// Built events with cards out of sync, and channels found after the End of Event or the Start of
    /// Event of the next event in a frame (outside a built event), reported at the end of the run
    long long fNEventsOutOfSync = 0;
    long long fNLateChannels = 0;

    /// \brief Reads n short words from the file, false at the end of the file.
    bool ReadWords(unsigned short* words, size_t n);
    /// \brief Sets the ID and time of the current event from a Start of Event header.
    void SetEventHeader(unsigned int eventCount, double time);
    /// \brief Decodes the content of a frame (nWords short words after its prefix and size). Returns true
    /// at the End of Event outside a built event.
    bool ReadFrame(const unsigned short* data, size_t nWords);

   public:
    /// \brief Default constructor (no configuration).
    TRestRawMultiFEMINOSToSignalProcess();
    /// \brief Constructor from the YAML node of the process section.
    TRestRawMultiFEMINOSToSignalProcess(const std::string& instanceName, const YAML::Node& node);
    /// \brief Constructor from a YAML file and the name of the process section.
    TRestRawMultiFEMINOSToSignalProcess(const std::string& fileName, const std::string& sectionName);
    /// \brief Closes the input file if it is still open.
    ~TRestRawMultiFEMINOSToSignalProcess() override;

    /// \brief Reads the common process keys (the process has no own parameters).
    void LoadConfig() override;
    /// \brief Opens the .aqs file and reads its header (start time of the run).
    void InitProcess() override;
    /// \brief Decodes the next event of the file (events without signals are skipped).
    bool ProcessEvent(const TRestEvent& input, TRestEvent& output) override;
    /// \brief Closes the input file.
    void EndProcess() override;

    /// \brief True once the end of the file has been reached.
    bool InputFinished() const override { return fFinished; }
    /// \brief Fraction of the bytes of the file already read (progress, the number of events is unknown).
    double GetInputFraction() const override {
        return fFileSize > 0 ? static_cast<double>(fBytesRead) / fFileSize : 0;
    }

    std::string GetInputEvent() const override { return "None"; }
    std::string GetOutputEvent() const override { return "TRestRawSignalEvent"; }

    std::string GetClassName() const override { return "TRestRawMultiFEMINOSToSignalProcess"; }
};

#endif
