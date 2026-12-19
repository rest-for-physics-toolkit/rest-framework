
#include "FEMDAQARCFEM.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <future>

#include "ARCPacket.h"
#include "FEMINOSPacket.h"

std::atomic<bool> FEMDAQARCFEM::stopReceiver(false);

FEMDAQARCFEM::FEMDAQARCFEM(RunConfig& rC) : FEMDAQ(rC) {
    if (runConfig.electronics == "ARC") {
        packetAPI.isMFrame = &ARCPacket::isMFrame;
        packetAPI.isDataFrame = &ARCPacket::isDataFrame;
        packetAPI.ParseEventFromWords = &ARCPacket::ParseEventFromWords;
        packetAPI.TryExtractNextEvent = &ARCPacket::TryExtractNextEvent;
        packetAPI.DataPacket_Print = &ARCPacket::DataPacket_Print;
        packetAPI.ConfigPacket_Print = &ARCPacket::ConfigPacket_Print;
    } else if (runConfig.electronics == "FEMINOS") {
        packetAPI.isMFrame = &FEMINOSPacket::isMFrame;
        packetAPI.isDataFrame = &FEMINOSPacket::isDataFrame;
        packetAPI.ParseEventFromWords = &FEMINOSPacket::ParseEventFromWords;
        packetAPI.TryExtractNextEvent = &FEMINOSPacket::TryExtractNextEvent;
        packetAPI.DataPacket_Print = &FEMINOSPacket::DataPacket_Print;
        packetAPI.ConfigPacket_Print = &FEMINOSPacket::ConfigPacket_Print;
    } else {
        throw std::runtime_error("Unknown electronics type in config!");
    }

    for (auto& FEM : FEMArray) {
        receiverThreads.emplace_back([this, &FEM]() {
            RunThread("FEM " + std::to_string(FEM.femID) + " receiver", [&]() { FEMReceiverThread(FEM); });
        });
    }
}

FEMDAQARCFEM::~FEMDAQARCFEM() {
    // The event builder uses the members of this class: stopped before they are destroyed
    stopDAQ();
    stopReceiver = true;
    for (auto& t : receiverThreads) {
        if (t.joinable()) t.join();
    }
}

void FEMDAQARCFEM::SendDAQCmdThread(FEMProxy& FEM) {
    char daq_cmd[40];
    //  FEM.tmpBuffer.clear();
    //  FEM.daq_credit = 0;
    // Frames the FEM may send without waiting for a new request. A smaller
    // value limits the burst that the ethernet buffer of the FEM has to absorb
    const uint32_t reqFrames = kReqFrames;
    const uint32_t frameThr = kFrameThr;
    uint8_t seq = 0x00;
    // First daq request, do not add sequence number
    sprintf(daq_cmd, "daq 0x%06x F\n", reqFrames);
    SendCommand(daq_cmd, FEM, false);

    while (!abrt && !stopRun) {
        {
            // The receiver thread notifies every frame, the timeout only bounds the
            // delay of a missed notification and of abrt/stopRun
            std::unique_lock<std::mutex> lk(FEM.credit_m);
            FEM.credit_cv.wait_for(lk, std::chrono::milliseconds(1),
                                   [&] { return FEM.daq_credit >= frameThr; });
        }
        while (FEM.daq_credit >= frameThr) {  // send all the pending requests
            if (runConfig.verboseLevel >= RunConfig::Verbosity::REST_Debug)
                std::cout << "FEM " << FEM.femID << " Daq frames credits " << FEM.daq_credit << " left "
                          << reqFrames - FEM.daq_credit << std::endl;
            sprintf(daq_cmd, "daq 0x%06x F 0x%02x\n", frameThr, seq);
            SendCommand(daq_cmd, FEM, false);
            FEM.daq_credit -= frameThr;
            seq++;
        }
    }

    SendCommand("daq 0x000000 F\n", FEM, false);
}

void FEMDAQARCFEM::SendCommand(const char* cmd) {
    std::vector<std::future<void>> futures;

    for (auto& FEM : FEMArray) {
        if (FEM.active) {
            futures.push_back(
                std::async(std::launch::async, [this, cmd, &FEM]() { this->SendCommand(cmd, FEM); }));
        }
    }

    try {
        for (auto& f : futures) {
            f.get();
        }
    } catch (const std::exception& e) {
        std::cout << "[CRITICAL] Command failed: " << e.what() << std::endl;
        throw;
    }
}

void FEMDAQARCFEM::SendCommand(const char* cmd, FEMProxy& FEM, bool wait) {
    // The replies are counted from here: the extra frames of a previous reply (several frames, or frames not
    // asked for, e.g. during the run) do not accumulate and answer the next commands
    const uint32_t repliesBefore = FEM.cmd_rcv;
    FEM.Send(cmd);

    if (!wait) return;

    if (runConfig.verboseLevel >= RunConfig::Verbosity::REST_Info)
        WriteLog(FEM, ">> FEM " + std::to_string(FEM.femID) + " Cmd sent " + cmd);

    FEM.cmd_sent++;
    waitForCmd(FEM, repliesBefore);
    // An error of the FEM (e.g. an invalid command) is written and the commands go on; a timeout throws
    if (const uint16_t error = FEM.lastReplyError) {
        char code[8];
        std::snprintf(code, sizeof(code), "0x%04X", error);
        std::string command = cmd;
        while (!command.empty() && (command.back() == '\n' || command.back() == '\r')) command.pop_back();
        const std::string message = "[!] FEM " + std::to_string(FEM.femID) + " replied the error code " +
                                    code + " to '" + command + "'";
        std::cout << message << std::endl;
        WriteLog(FEM, message);
    }
}

void FEMDAQARCFEM::CreditsShow() {
    char configBuffer[128];
    std::snprintf(configBuffer, sizeof(configBuffer), " credits: reqFrames %u | framesThr %u",
                  kReqFrames.load(), kFrameThr.load());
    std::cout << ">> " << configBuffer << std::endl;

    for (auto& FEM : FEMArray)
        if (FEM.active) WriteLog(FEM, ">> FEM ID " + std::to_string(FEM.femID) + configBuffer);
}

void FEMDAQARCFEM::waitForCmd(FEMProxy& FEM, uint32_t repliesBefore) {
    auto start = std::chrono::steady_clock::now();

    while (FEM.cmd_rcv == repliesBefore) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));

        auto now = std::chrono::steady_clock::now();
        // 10 seconds timeout
        if (std::chrono::duration_cast<std::chrono::seconds>(now - start).count() > 10) {
            throw CommandTimeout("Timeout waiting for FEM " + std::to_string(FEM.femID) + " response");
        }
        if (stopReceiver) break;
    }
}

void FEMDAQARCFEM::FEMReceiverThread(FEMProxy& FEM) {
    uint16_t buf_rcv[8192 / sizeof(uint16_t)];
    const size_t offset = (runConfig.electronics == "FEMINOS") ? 1 : 0;

    // Sequence number of the data frames (FEMINOS only). The first frame after
    // a "daq" without sequence number has 0x0100, the next ones 0x0001, 0x0002...
    // (8 bits, it wraps around). A jump means that frames were lost
    bool seqEnabled = false;
    uint8_t seqExpected = 0;
    int nLostMsgs = 0;

    while (!stopReceiver) {
        int length = recvfrom(FEM.client, buf_rcv, 8192, 0, (struct sockaddr*)&FEM.remote, &FEM.remote_size);

        if (length < 0) {
            if (stopReceiver) break;
            if (errno == EWOULDBLOCK || errno == EAGAIN || errno == EINTR) {
                continue;
            } else {
                std::string error =
                    "FEM" + std::to_string(FEM.femID) + " recvfrom failed: " + std::string(strerror(errno));
                throw std::runtime_error(error);
            }
        }

        // At least the first word and a frame word (the frame starts at buf_rcv[1])
        if (length < 4) continue;
        const size_t size = length / sizeof(uint16_t);

        // if (length <= 6){
        //   if (runConfig.verboseLevel >= RunConfig::Verbosity::REST_Debug)
        //     packetAPI.DataPacket_Print(&buf_rcv[1], size - 1, stdout);
        //   continue;
        // }

        if (packetAPI.isDataFrame(&buf_rcv[1])) {
            if (offset) {                    // FEMINOS
                if (buf_rcv[0] == 0x0100) {  // Start of the sequence
                    seqEnabled = true;
                    seqExpected = 1;
                    nLostMsgs = 0;
                    FEM.framesLost = 0;
                } else if (seqEnabled && (buf_rcv[0] >> 8) == 0) {
                    const uint8_t seq = buf_rcv[0] & 0xFF;
                    const uint8_t lost = seq - seqExpected;  // Modulo 256
                    if (lost) {
                        const bool resync = (lost >= kLostThr && lost <= kReqFrames);
                        if (resync) FEM.daq_credit += lost;
                        FEM.framesLost += lost;
                        if (nLostMsgs++ < 100) {
                            const std::string msg =
                                "[SYNC] " +
                                TRestTools::GetTimeStampFromUnixTime(TRestTools::GetCurrentTime()) + " FEM " +
                                std::to_string(FEM.femID) + ": " + std::to_string(lost) +
                                " frame(s) lost (sequence " + std::to_string(seqExpected) + " expected, " +
                                std::to_string(seq) + " received)";
                            std::cout << msg << std::endl;
                            WriteLog(FEM, msg);
                        }
                    }
                    seqExpected = seq + 1;
                }
            }
            // const std::deque<uint16_t> frame (&buf_rcv[1], &buf_rcv[size -1]);
            FEM.daq_credit++;
            FEM.mutex_mem.lock();
            FEM.tmpBuffer.insert(FEM.tmpBuffer.end(), &buf_rcv[1], &buf_rcv[size - offset]);
            FEM.mutex_mem.unlock();
            FEM.credit_cv.notify_one();
            if (runConfig.verboseLevel >= RunConfig::Verbosity::REST_Debug) {
                PrintMonitoring(&buf_rcv[1], size - 1, FEM);
                std::cout << "FEM " << FEM.femID << " Packet buffered with size " << (int)size - offset
                          << std::endl;
            }
        } else {
            PrintMonitoring(&buf_rcv[1], size - 1, FEM);
            const bool configFrame = !packetAPI.isMFrame(&buf_rcv[1]) && size > 2;
            FEM.lastReplyError = configFrame ? buf_rcv[2] : 0;
            FEM.cmd_rcv++;
        }
    }
}

void FEMDAQARCFEM::startDAQ(const std::vector<std::string>& flags) {
    // A previous run not stopped (stopDAQ): stopped now, its threads cannot be replaced while running
    stopDAQ();

    // Reset the receiver state before the builder starts and "daq" is sent
    for (auto& FEM : FEMArray) {
        FEM.mutex_mem.lock();
        FEM.tmpBuffer.clear();
        FEM.mutex_mem.unlock();
        FEM.daq_credit = 0;
    }

    stopEventBuilder = false;
    stopRun = false;
    storedEvents = 0;
    runStartTime = TRestTools::GetCurrentTime();
    eventBuilderThread = std::thread([this]() { RunThread("Event builder", [this]() { EventBuilder(); }); });
    UpdateRunThread = std::thread([this]() { RunThread("Update thread", [this]() { UpdateThread(); }); });

    std::cout << TRestTools::GetTimeStampFromUnixTime(runStartTime) << " Starting data taking "
              << fileNameRoot << " " << std::endl;

    std::vector<std::future<void>> futures;

    for (auto& FEM : FEMArray) {
        if (FEM.active) {
            // A failed request thread ends the run: the others stop (stopRun) instead of going on without
            // that FEM, and their futures, waited for below or destroyed, do not block for ever
            futures.push_back(std::async(std::launch::async, [this, &FEM]() {
                try {
                    this->SendDAQCmdThread(FEM);
                } catch (...) {
                    stopRun = true;
                    throw;
                }
            }));
        }
    }

    try {
        for (auto& f : futures) {
            f.get();
        }
    } catch (const std::exception& e) {
        std::cout << "[CRITICAL] DAQ command failed: " << e.what() << std::endl;
        stopRun = true;
        for (auto& f : futures)
            if (f.valid()) f.wait();
        stopDAQ();
        throw;
    }

    // The run ended (nEvents, time or CTRL-C): the event builder writes the data left and stops, so the
    // files can be closed after it
    stopDAQ();
}

void FEMDAQARCFEM::PrintMonitoring(uint16_t* buff, const uint16_t& size, FEMProxy& FEM) {
    char* ptr = nullptr;
    size_t size_mem = 0;

    FILE* mem_fp = open_memstream(&ptr, &size_mem);
    if (!mem_fp) return;

    std::string tmstmp = TRestTools::GetTimeStampFromUnixTime(TRestTools::GetCurrentTime());
    if (packetAPI.isMFrame(&buff[0])) {
        fprintf(mem_fp, "--- FEM %d MONI PACKET | %s ---\n", FEM.femID, tmstmp.c_str());
        packetAPI.DataPacket_Print(buff, size, mem_fp);
        fprintf(mem_fp, "\n");
    } else if (packetAPI.isDataFrame(&buff[0])) {
        fprintf(mem_fp, "--- FEM %d DATA PACKET | %s ---\n", FEM.femID, tmstmp.c_str());
        packetAPI.DataPacket_Print(buff, size, mem_fp);
        fprintf(mem_fp, "\n");
    } else {
        const short errorCode = buff[1];
        if (errorCode) fprintf(mem_fp, "-------- FEM %d ERROR--------", FEM.femID);
        if (runConfig.verboseLevel > RunConfig::Verbosity::REST_Info) {
            fprintf(mem_fp, "--- FEM %d CONFIG PACKET | %s ---\n", FEM.femID, tmstmp.c_str());
            packetAPI.DataPacket_Print(buff, size, mem_fp);
        } else {
            packetAPI.ConfigPacket_Print(buff, size, mem_fp);
        }
        fprintf(mem_fp, "\n");
    }

    fclose(mem_fp);

    if (ptr) {
        {
            std::lock_guard<std::mutex> lock(FEM.logMutex);
            if (FEM.logFile) {
                std::fwrite(ptr, 1, size_mem, FEM.logFile);
                std::fflush(FEM.logFile);
            }
        }

        if (runConfig.verboseLevel >= RunConfig::Verbosity::REST_Info) {
            std::fwrite(ptr, 1, size_mem, stdout);
        }

        free(ptr);
    }
}

FEMDAQARCFEM::SyncVote FEMDAQARCFEM::VoteSync(const std::vector<std::pair<uint32_t, uint64_t>>& events,
                                              uint64_t tolerance) {
    auto tsDiff = [](uint64_t a, uint64_t b) { return a > b ? a - b : b - a; };
    SyncVote vote;
    int bestVotes = 0;
    const int nActive = static_cast<int>(events.size());
    for (int i = 0; i < nActive; i++) {
        if (events[i].first == FEMProxy::kNoEvCount) continue;  // Event without header
        int votes = 0;
        for (const auto& other : events)
            if (other.first != FEMProxy::kNoEvCount && tsDiff(other.second, events[i].second) <= tolerance)
                ++votes;
        if (votes > bestVotes) {
            bestVotes = votes;
            vote.reference = i;
        }
    }
    vote.inSync = (bestVotes == nActive);
    vote.hasMajority = (bestVotes * 2 > nActive);
    return vote;
}

void FEMDAQARCFEM::EventBuilder() {
    // Max timestamp difference allowed between FEMs, in ticks of 10 ns
    constexpr uint64_t kTsTolerance = 100;

    double lastTimeSaved = runStartTime;
    uint32_t ev_count = 0;
    uint64_t ts = 0x0;
    // Time of the last event built
    double eventTime = 0;

    if (HasRootFile()) WriteRunStartTime(runStartTime);

    bool newEvent = true;
    bool emptyBuffer = true;
    // Iterations without an event built: at the stop the events left are built until none is completed for
    // kDrainIdle of them (frames still arriving after the last requests), instead of a fixed number
    constexpr int kDrainIdle = 200;
    int idle = 0;
    std::vector<uint16_t> eventBuffer;
    eventBuffer.reserve(72 * 4 * 600);
    std::vector<uint16_t> localBuffer;  // swapped with FEM.tmpBuffer

    // Sync check between FEMs: all of them must read the same event
    bool lastInSync = true;
    uint64_t nChecked = 0;
    nOutOfSync = 0;

    // Writes a sync message to stdout and to the log of every active FEM
    auto logSync = [&](const std::string& msg) {
        std::cout << msg << std::endl;
        for (auto& FEM : FEMArray)
            if (FEM.active) WriteLog(FEM, msg);
    };

    // A FEM that sends nothing blocks the building of the events: warned every kWaitWarning seconds
    constexpr double kWaitWarning = 10;
    double waitingSince = 0;
    double lastWaitWarning = 0;

    // Signals of an incomplete event of a previous run
    sEvent.Initialize();

    // Initialize FEMs
    for (auto& FEM : FEMArray) {
        FEM.bufferIndex = 0;
        FEM.pendingEvent = true;
        FEM.buffer.clear();
    }

    while (!(emptyBuffer && stopEventBuilder)) {
        emptyBuffer = true;
        // No event without an active FEM
        newEvent = false;
        for (const auto& FEM : FEMArray) newEvent |= FEM.active;

        for (auto& FEM : FEMArray) {
            if (!FEM.active)  // Inactive FEMs never send data
                continue;

            // Take the data received so far, the lock is only held for the swap
            FEM.mutex_mem.lock();
            localBuffer.swap(FEM.tmpBuffer);
            FEM.mutex_mem.unlock();

            FEM.buffer.insert(FEM.buffer.end(), localBuffer.begin(), localBuffer.end());
            localBuffer.clear();

            emptyBuffer &= FEM.buffer.empty();

            if (!FEM.buffer.empty() && FEM.pendingEvent) {
                FEM.pendingEvent = !packetAPI.TryExtractNextEvent(FEM.buffer, FEM.bufferIndex, eventBuffer);

                if (!FEM.pendingEvent) {
                    ev_count = FEMProxy::kNoEvCount;  // Stays if there is no header
                    const int nSignals = sEvent.GetNumberOfSignals();
                    packetAPI.ParseEventFromWords(eventBuffer, sEvent, ts, ev_count);
                    FEM.evCount = ev_count;
                    FEM.evTs = ts;
                    // The signals of each FEM go together, after the ones of the FEMs
                    // already read for this event
                    sEvent.AddFEM(FEM.femID, ev_count, ts, sEvent.GetNumberOfSignals() - nSignals);
                }
            }
            newEvent &= !FEM.pendingEvent;  // Check if the event is pending
            eventBuffer.clear();
        }

        // Some FEMs have their event and others not: warn if it lasts (a FEM not sending data)
        bool someReady = false;
        for (const auto& FEM : FEMArray) someReady |= FEM.active && !FEM.pendingEvent;
        if (newEvent || !someReady) {
            waitingSince = 0;
        } else {
            const double now = TRestTools::GetCurrentTime();
            if (waitingSince == 0) waitingSince = now;
            if (now - waitingSince >= kWaitWarning && now - lastWaitWarning >= kWaitWarning) {
                std::string waiting;
                for (const auto& FEM : FEMArray)
                    if (FEM.active && FEM.pendingEvent) waiting += " " + std::to_string(FEM.femID);
                logSync("[SYNC] WARNING waiting " + std::to_string(static_cast<int>(now - waitingSince)) +
                        " s for the event of FEM(s)" + waiting +
                        ", the other FEMs have it (no data from them?)");
                lastWaitWarning = now;
            }
        }

        if (newEvent) {  // Save Event if closed

            // Check the sync of the FEMs: the events must have the same time.
            // The reference is the FEM whose time agrees with most of the FEMs
            std::vector<std::pair<uint32_t, uint64_t>> events;
            std::vector<const FEMProxy*> activeFEMs;
            for (const auto& FEM : FEMArray) {
                if (!FEM.active) continue;
                events.emplace_back(FEM.evCount, FEM.evTs);
                activeFEMs.push_back(&FEM);
            }
            const SyncVote vote = VoteSync(events, kTsTolerance);
            const FEMProxy* ref = vote.reference >= 0 ? activeFEMs[vote.reference] : nullptr;
            const bool inSync = vote.inSync;
            const bool hasMajority = vote.hasMajority;

            ++nChecked;
            if (!inSync) ++nOutOfSync;

            // Log only when the sync state changes, not on every event
            if (inSync != lastInSync) {
                std::ostringstream msg;
                msg << "[SYNC] " << (inSync ? "FEMs back in sync" : "ERROR FEMs out of sync")
                    << " at DAQ event " << storedEvents << " (" << nOutOfSync
                    << " events out of sync so far)";
                if (!inSync && !hasMajority) msg << " [no majority, event ID and time not reliable]";
                for (const auto& FEM : FEMArray) {
                    if (!FEM.active) continue;
                    msg << " | FEM " << FEM.femID << " cnt=";
                    if (FEM.evCount == FEMProxy::kNoEvCount)
                        msg << "no header";
                    else
                        msg << FEM.evCount << " ts=" << FEM.evTs;
                    if (ref && FEM.evCount != FEMProxy::kNoEvCount)
                        msg << " (" << std::showpos << (int64_t)FEM.evTs - (int64_t)ref->evTs
                            << std::noshowpos << ")";
                }
                logSync(msg.str());
                lastInSync = inSync;
            }

            // The event ID and the time are the ones of the majority of the FEMs.
            // Without majority the ID is the number of events stored
            sEvent.SetID(static_cast<int>(hasMajority ? ref->evCount : static_cast<uint32_t>(storedEvents)));
            eventTime = (double)(ref ? ref->evTs : 0) * 1.E-8 + runStartTime;
            sEvent.SetTime(eventTime);

            if (storedEvents == 0) {
                if (runConfig.verboseLevel >= RunConfig::Verbosity::REST_Info)
                    std::cout << "Start time: " << TRestTools::GetTimeStampFromUnixTime(runStartTime)
                              << " Last ev tS: " << TRestTools::GetTimeStampFromUnixTime(eventTime) << " "
                              << eventTime - runStartTime << std::endl;
            }

            // Empty events are not stored
            if (HasRootFile() && sEvent.GetNumberOfSignals() > 0) {
                FillTree(eventTime, lastTimeSaved);

                if (storedEvents % 100 == 0) {
                    CheckFileSize(eventTime);
                }
            }

            for (auto& FEM : FEMArray) FEM.pendingEvent = true;

            if (sEvent.GetNumberOfSignals() > 0) ++storedEvents;
            sEvent.Initialize();
        }

        idle = newEvent ? 0 : std::min(idle + 1, kDrainIdle);  // bounded: a run of days would overflow it
        if (stopEventBuilder) {
            if (idle % 100 == 1 && runConfig.verboseLevel >= RunConfig::Verbosity::REST_Debug)
                for (auto& FEM : FEMArray)
                    std::cout << "FEM " << FEM.femID << " Buffer size " << FEM.buffer.size() << std::endl;
            if (idle >= kDrainIdle) break;
        }
        // No pause while events are built (one event per FEM per iteration): the builder keeps up with the
        // FEMs instead of about 2 kHz
        if (!newEvent) std::this_thread::sleep_for(std::chrono::microseconds(500));
    }

    if (runConfig.verboseLevel >= RunConfig::Verbosity::REST_Info)
        std::cout << "End time: " << TRestTools::GetTimeStampFromUnixTime(runEndTime)
                  << " Last evtS: " << TRestTools::GetTimeStampFromUnixTime(eventTime) << " "
                  << runEndTime - eventTime << std::endl;

    for (auto& FEM : FEMArray)
        if (!FEM.buffer.empty()) {
            if (runConfig.verboseLevel >= RunConfig::Verbosity::REST_Info)
                std::cout << "FEM " << FEM.femID << " Buffer size left " << FEM.buffer.size() << std::endl;
            if (runConfig.verboseLevel >= RunConfig::Verbosity::REST_Debug) {
                WriteLog(FEM, "------DEBUG BUFFER FRAMES LEFT-------");
                // A deque is not contiguous: copied, at most the 16-bit size of PrintMonitoring
                // (plus zeros: the prints may read a few words beyond an incomplete frame)
                std::vector<uint16_t> left(FEM.buffer.begin(), FEM.buffer.end());
                const size_t nWords = std::min<size_t>(left.size(), 0xFFF0);
                left.resize(nWords + 16, 0);
                PrintMonitoring(left.data(), static_cast<uint16_t>(nWords), FEM);
            }
        }

    if (HasRootFile()) {
        if (eventTime > runEndTime) runEndTime = eventTime;

        WriteRunEndTime(runEndTime);
    }

    // Sync summary of the run
    std::ostringstream summary;
    summary << "[SYNC] " << nChecked - nOutOfSync << " of " << nChecked << " events in sync";
    if (nOutOfSync) summary << ", " << nOutOfSync << " POSSIBLY OUT OF SYNC";
    for (auto& FEM : FEMArray)
        if (FEM.active) summary << " | FEM " << FEM.femID << ": " << FEM.framesLost << " frames lost";
    logSync(summary.str());

    std::cout << "End of event builder " << TRestTools::GetTimeStampFromUnixTime(runEndTime) << " "
              << storedEvents << " events acquired in "
              << TRestTools::ToTimeStringLong(runEndTime - runStartTime)
              << " Avg rate: " << storedEvents / (runEndTime - runStartTime) << " Hz" << std::endl;
}
