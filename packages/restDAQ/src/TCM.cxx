
#include "TCM.h"

#include <cstdio>
#include <filesystem>

#include "FEMINOSPacket.h"

TCM::TCM(RunConfig& rC) : FEMDAQ(rC) {}

TCM::~TCM() {}

void TCM::SendCommand(const char* cmd) {
    auto& TCMProxy = FEMArray.front();

    // A late reply of a previous command would be read as the reply of this one
    if (const int discarded = TCMProxy.Drain())
        WriteLog(TCMProxy,
                 ">> TCM " + std::to_string(discarded) + " late datagram(s) discarded before " + cmd);
    TCMProxy.Send(cmd);

    uint16_t buf_rcv[8192 / sizeof(uint16_t)];
    // 10 s timeout
    const int length = TCMProxy.Receive(buf_rcv, sizeof(buf_rcv), 10);
    // At least the first word, the error code (buf_rcv[2]) and the reply
    if (length < 6) throw std::runtime_error("TCM reply of " + std::to_string(length) + " bytes");

    WriteLog(TCMProxy, std::string(">> TCM Cmd sent ") + cmd);

    const size_t size = length / sizeof(uint16_t);
    // An error of the TCM (e.g. an invalid command) is written and the commands go on
    const uint16_t errorCode = buf_rcv[2];
    if (errorCode) {
        char code[8];
        std::snprintf(code, sizeof(code), "0x%04X", errorCode);
        std::string command = cmd;
        while (!command.empty() && (command.back() == '\n' || command.back() == '\r')) command.pop_back();
        const std::string message =
            "[!] TCM replied the error code " + std::string(code) + " to '" + command + "'";
        std::cout << message << std::endl;
        WriteLog(TCMProxy, message);
    }

    FEMINOSPacket::ConfigPacket_Print(&buf_rcv[1], size - 1, stdout);
    std::lock_guard<std::mutex> lock(TCMProxy.logMutex);
    if (TCMProxy.logFile) FEMINOSPacket::ConfigPacket_Print(&buf_rcv[1], size - 1, TCMProxy.logFile);
}
