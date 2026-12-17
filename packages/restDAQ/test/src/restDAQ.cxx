/// Unit tests of restDAQ (GoogleTest, BUILD_TESTING), without electronics: a FEMINOS data frame built word
/// by word, split into events (TryExtractNextEvent, also when it arrives in two parts) and decoded into a
/// TRestRawSignalEvent (ParseEventFromWords); DCC data packets and end-of-event marks, the unwrap of the
/// 14-bit DCC event counter and the sync vote of the FEMs of the ARC/FEMINOS event builder; and the
/// configuration of a run (RunConfig) read from a YAML file written in the work directory.

#include <TRestRawSignalEvent.h>
#include <gtest/gtest.h>

#include <deque>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "FEMDAQARCFEM.h"
#include "FEMINOSPacket.h"
// DCCPacket.h defines GET_EVENT_TYPE with another layout (DAQ-14); the FEMINOS one is not used here
#undef GET_EVENT_TYPE
#include "DCCPacket.h"
#include "RunConfig.h"

namespace fs = std::filesystem;

namespace {

/// Words of a FEMINOS data frame with one event: timestamp 0x000300020001, event count 0x00050004, and the
/// channel 5 of the chip 2 of the card 1 with the samples 100, 200 and 300 from the time bin 10
std::vector<uint16_t> FeminosFrame() {
    const uint16_t hit = PFX_CARD_CHIP_CHAN_HIT_IX | (1 << 9) | (2 << 7) | 5;
    return {PFX_START_OF_DFRAME,
            40,  // start of frame and its size
            PFX_START_OF_EVENT,
            0x0001,
            0x0002,
            0x0003,  // timestamp, 16 bits each
            0x0004,
            0x0005,  // event count
            hit,
            static_cast<uint16_t>(PFX_TIME_BIN_IX | 10),
            PFX_ADC_SAMPLE | 100,
            PFX_ADC_SAMPLE | 200,
            PFX_ADC_SAMPLE | 300,
            PFX_END_OF_EVENT,
            0x0000,  // end of event and its trailer
            PFX_END_OF_FRAME};
}

/// Physical channel of the FEMINOS channel: channel + 72 * chip + 288 * card
constexpr int kChannel = 5 + 2 * 72 + 288;

/// Words of a DCC data packet (network byte order, as received): read-back arguments, event type/count and
/// samples (the sample count is the number of sample words unless given)
std::vector<uint16_t> DccPacket(uint16_t args, uint16_t ecnt, const std::vector<uint16_t>& samples,
                                int sampleCount = -1) {
    const uint16_t scnt = sampleCount < 0 ? samples.size() : sampleCount;
    std::vector<uint16_t> words = {
        static_cast<uint16_t>(2 * (8 + samples.size())), 0, 0, args, 0, 0, ecnt, scnt};
    words.insert(words.end(), samples.begin(), samples.end());
    for (auto& word : words) word = htons(word);
    return words;
}

/// End-of-event mark added by FEMDAQDCC (host byte order): 0xFFFF and the timestamp 0x000300020001
const std::vector<uint16_t> kDccEndOfEvent = {0xFFFF, 0x0003, 0x0002, 0x0001};

/// A restDAQ configuration in the work directory (FEMINOS, one FEM) with extra keys of the run
std::string WriteConfig(const std::string& runKeys) {
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    const fs::path path = fs::path(TESTS_WORK_DIR) / (std::string(test->name()) + ".yaml");
    std::ofstream(path) << "daq:\n"
                           "  class: TRestRawDAQMetadata\n"
                           "  verbose: warning\n"
                           "  electronics: FEMINOS\n"
                           "  fems: [{id: 0, IP: \"192.168.10.2\"}]\n"
                           "  TCM: \"192.168.10.1\"\n"
                           "  nEvents: 100\n"
                           "  updateRate: 2 s\n"
                           "run:\n"
                           "  class: TRestRun\n"
                           "  experimentName: Test\n"
                           "  runTag: DUMMY\n"
                           "  runType: background\n"
                           "  mainDataPath: \""
                        << TESTS_WORK_DIR << "/data/\"\n"
                        << runKeys;
    return path.string();
}

}  // namespace

TEST(FEMINOSPacket, EventExtractedAndDecoded) {
    const auto frame = FeminosFrame();
    EXPECT_TRUE(FEMINOSPacket::isDataFrame(const_cast<uint16_t*>(frame.data())));
    EXPECT_FALSE(FEMINOSPacket::isMFrame(const_cast<uint16_t*>(frame.data())));

    // The first part of the frame (up to the samples): no complete event yet
    const size_t end = frame.size() - 3;  // the end of event, its trailer and the end of frame are missing
    std::deque<uint16_t> buffer(frame.begin(), frame.begin() + end);
    size_t index = 0;
    std::vector<uint16_t> event;
    EXPECT_FALSE(FEMINOSPacket::TryExtractNextEvent(buffer, index, event));
    EXPECT_EQ(buffer.size(), end);

    // The rest arrives: the event up to its trailer, the end of frame stays in the buffer
    buffer.insert(buffer.end(), frame.begin() + end, frame.end());
    ASSERT_TRUE(FEMINOSPacket::TryExtractNextEvent(buffer, index, event));
    EXPECT_EQ(event.size(), frame.size() - 1);
    ASSERT_EQ(buffer.size(), 1u);
    EXPECT_EQ(buffer.front(), PFX_END_OF_FRAME);
    EXPECT_EQ(index, 0u);

    TRestRawSignalEvent signals;
    uint64_t timestamp = 0;
    uint32_t count = 0;
    FEMINOSPacket::ParseEventFromWords(event, signals, timestamp, count);
    EXPECT_EQ(timestamp, 0x000300020001ULL);
    EXPECT_EQ(count, 0x00050004u);
    ASSERT_EQ(signals.GetNumberOfSignals(), 1);
    const auto& signal = signals.GetSignalByID(kChannel);
    ASSERT_EQ(signal.GetData().size(), 512u);
    EXPECT_EQ(signal.GetData()[9], 0);
    EXPECT_EQ(signal.GetData()[10], 100);
    EXPECT_EQ(signal.GetData()[11], 200);
    EXPECT_EQ(signal.GetData()[12], 300);
    EXPECT_EQ(signal.GetData()[13], 0);
}

TEST(RunConfig, RunAndDAQFromTheConfiguration) {
    RunConfig config(WriteConfig("  runNumber: 7\n"), {});
    EXPECT_EQ(config.electronics, "FEMINOS");
    EXPECT_EQ(config.nEvents, 100);
    EXPECT_EQ(config.updateRateTime, 2);
    EXPECT_EQ(config.verboseLevel.load(), RunConfig::Verbosity::REST_Warning);
    ASSERT_NE(config.run, nullptr);
    EXPECT_EQ(config.run->GetRunNumber(), 7);
    // Without outputFileName, the default one, in mainDataPath
    const std::string output = config.GetOutputFileName();
    EXPECT_EQ(output.rfind(std::string(TESTS_WORK_DIR) + "/data/Run00007_DUMMY_Test_background_", 0), 0u)
        << output;

    // runNumber auto: a new number in each run; the subruns from 1
    RunConfig automatic(WriteConfig("  runNumber: auto\n"), {});
    automatic.NewRun();
    const int first = automatic.run->GetRunNumber();
    EXPECT_EQ(automatic.run->GetSubRunNumber(), 1);
    automatic.NewRun();
    EXPECT_EQ(automatic.run->GetRunNumber(), first + 1);

    // runNumber incremental: the largest run number of the output files in the data directory + 1
    const fs::path data = fs::path(TESTS_WORK_DIR) / "incremental";
    fs::remove_all(data);
    fs::create_directories(data);
    const std::string pattern = (data / "Run[runNumber]_[runTag]_[subRunNumber].root").string();
    const std::string incrementalKeys = "  runNumber: incremental\n  outputFileName: \"" + pattern + "\"\n";
    RunConfig incremental(WriteConfig(incrementalKeys), {});
    EXPECT_EQ(incremental.GetLastRunNumber(), -1);
    incremental.NewRun();
    EXPECT_EQ(incremental.run->GetRunNumber(), 0);
    for (const std::string name : {"Run00007_DUMMY_001.root", "Run00012_DUMMY_002.root", "Run00099_other.txt",
                                   "Other00500_DUMMY_001.root"}) {
        std::ofstream(data / name) << "";
    }
    incremental.NewRun();
    EXPECT_EQ(incremental.run->GetRunNumber(), 13);
    EXPECT_EQ(incremental.run->GetSubRunNumber(), 1);
    // The outputFileName given is a pattern resolved in each run and subrun (it was resolved once, when read)
    EXPECT_EQ(incremental.GetOutputPattern(), pattern);
    EXPECT_EQ(fs::path(incremental.GetOutputFileName()).filename(), "Run00013_DUMMY_001.root");
    incremental.run->SetSubRunNumber(2);
    EXPECT_EQ(fs::path(incremental.GetOutputFileName()).filename(), "Run00013_DUMMY_002.root");

    // Only the TCM
    RunConfig tcm(WriteConfig(""), {}, true);
    EXPECT_EQ(tcm.electronics, "TCM");
    EXPECT_EQ(tcm.run, nullptr);

    // Errors: unknown key of the run, no configuration file, a subrun (numbered by restDAQ), incremental
    // without [runNumber] in the file name
    EXPECT_THROW(RunConfig(WriteConfig("  unknownKey: 1\n"), {}), std::exception);
    EXPECT_THROW(RunConfig(WriteConfig("  subRunNumber: 0\n"), {}), std::exception);
    const std::string inDirectory = "  runNumber: incremental\n  outputFileName: \"[runNumber]/file.root\"\n";
    EXPECT_THROW(RunConfig(WriteConfig(inDirectory), {}), std::exception);
    EXPECT_THROW(RunConfig(std::string(TESTS_WORK_DIR) + "/missing.yaml", {}), std::exception);
}

TEST(DCCPacket, EventExtractedAndDecoded) {
    // Channel 10 of the ASIC 0 of the FEC 0 (arg1 = 6 * 10, arg2 = 0): physical channel 10 - 3; event count
    // 5 (type bits above); the samples 100, 200 and 300 from the cell 10
    const auto packet = DccPacket(60, 0x4005, {0x1000 | 10, 100, 200, 300});
    std::deque<uint16_t> buffer(packet.begin(), packet.end());
    size_t index = 0;
    std::vector<uint16_t> event;
    // Without the end-of-event mark the event is not complete; the search goes on from the end
    EXPECT_FALSE(DCCPacket::TryExtractNextEvent(buffer, index, event));
    EXPECT_EQ(index, packet.size());
    // The mark without its timestamp yet: not complete
    buffer.push_back(0xFFFF);
    EXPECT_FALSE(DCCPacket::TryExtractNextEvent(buffer, index, event));
    buffer.pop_back();
    buffer.insert(buffer.end(), kDccEndOfEvent.begin(), kDccEndOfEvent.end());
    ASSERT_TRUE(DCCPacket::TryExtractNextEvent(buffer, index, event));
    EXPECT_EQ(event.size(), packet.size() + 4);
    EXPECT_TRUE(buffer.empty());
    EXPECT_EQ(index, 0u);

    TRestRawSignalEvent signals;
    uint64_t timestamp = 0;
    uint32_t count = 0;
    DCCPacket::ParseEventFromWords(event, signals, timestamp, count);
    EXPECT_EQ(timestamp, 0x000300020001ULL);
    EXPECT_EQ(count, 5u);
    ASSERT_EQ(signals.GetNumberOfSignals(), 1);
    const auto& signal = signals.GetSignalByID(7);
    ASSERT_EQ(signal.GetData().size(), 512u);
    EXPECT_EQ(signal.GetData()[10], 100);
    EXPECT_EQ(signal.GetData()[12], 300);
    EXPECT_EQ(signal.GetData()[13], 0);

    // A packet of size 0 (misaligned data) is skipped word by word, not an endless loop
    buffer = {0};
    buffer.insert(buffer.end(), kDccEndOfEvent.begin(), kDccEndOfEvent.end());
    index = 0;
    ASSERT_TRUE(DCCPacket::TryExtractNextEvent(buffer, index, event));
    EXPECT_EQ(event.size(), 5u);

    // A sample count above the words of the event: only the samples present are read
    event = DccPacket(60, 0x4006, {0x1000 | 10, 100}, 400);
    event.insert(event.end(), kDccEndOfEvent.begin(), kDccEndOfEvent.end());
    TRestRawSignalEvent truncated;
    DCCPacket::ParseEventFromWords(event, truncated, timestamp, count);
    EXPECT_EQ(count, 6u);
    ASSERT_EQ(truncated.GetNumberOfSignals(), 1);
    EXPECT_EQ(truncated.GetSignalByID(7).GetData()[10], 100);
}

TEST(DCCPacket, EventCountUnwrapped) {
    // The 14-bit counter of the packets: + 16384 each time it decreases
    uint64_t count = DCCPacket::UnwrapEventCount(0, 0);
    EXPECT_EQ(count, 0u);
    count = DCCPacket::UnwrapEventCount(16383, count);
    EXPECT_EQ(count, 16383u);
    count = DCCPacket::UnwrapEventCount(0, count);
    EXPECT_EQ(count, 16384u);
    count = DCCPacket::UnwrapEventCount(0, count);  // the same event again (no signals): unchanged
    EXPECT_EQ(count, 16384u);
    count = DCCPacket::UnwrapEventCount(5, count);
    EXPECT_EQ(count, 16389u);
    count = DCCPacket::UnwrapEventCount(2, count);
    EXPECT_EQ(count, 32770u);
}

TEST(FEMDAQARCFEM, SyncVoteOfTheFEMs) {
    constexpr uint64_t kTolerance = 100;
    constexpr uint32_t kNoHeader = FEMProxy::kNoEvCount;
    // All the FEMs within the tolerance (100 ticks included)
    auto vote = FEMDAQARCFEM::VoteSync({{7, 1000}, {7, 1100}, {7, 1050}}, kTolerance);
    EXPECT_EQ(vote.reference, 0);
    EXPECT_TRUE(vote.inSync);
    EXPECT_TRUE(vote.hasMajority);
    // One FEM out: the reference is one of the majority
    vote = FEMDAQARCFEM::VoteSync({{7, 5000}, {7, 1000}, {7, 1010}}, kTolerance);
    EXPECT_EQ(vote.reference, 1);
    EXPECT_FALSE(vote.inSync);
    EXPECT_TRUE(vote.hasMajority);
    // Two FEMs that disagree: no majority (the first one is the reference)
    vote = FEMDAQARCFEM::VoteSync({{7, 1000}, {8, 2000}}, kTolerance);
    EXPECT_EQ(vote.reference, 0);
    EXPECT_FALSE(vote.inSync);
    EXPECT_FALSE(vote.hasMajority);
    // A FEM without event header neither votes nor is voted
    vote = FEMDAQARCFEM::VoteSync({{kNoHeader, 1000}, {7, 1000}, {7, 1000}}, kTolerance);
    EXPECT_EQ(vote.reference, 1);
    EXPECT_FALSE(vote.inSync);
    EXPECT_TRUE(vote.hasMajority);
    vote = FEMDAQARCFEM::VoteSync({{kNoHeader, 0}}, kTolerance);
    EXPECT_EQ(vote.reference, -1);
    EXPECT_FALSE(vote.hasMajority);
}
