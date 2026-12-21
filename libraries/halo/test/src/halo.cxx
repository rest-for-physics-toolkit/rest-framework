/// Unit tests of libraries/halo (GoogleTest, BUILD_TESTING): TRestHaloEvent, TRestHaloMetadata, the processes
/// (configured from YAML strings, with events built in memory; the observables read from an analysis tree in
/// memory bound to a TRestRun without files, as the process managers do), TRestHaloCombine and a pipeline run
/// by a TRestManager on a file of TGraph spectra written in the work directory.

#include <TFile.h>
#include <TGraph.h>
#include <TGraphErrors.h>
#include <TRestHaloAnalysisProcess.h>
#include <TRestHaloCombine.h>
#include <TRestHaloEvent.h>
#include <TRestHaloGraphToEventProcess.h>
#include <TRestHaloMetadata.h>
#include <TRestHaloTrimProcess.h>
#include <TRestManager.h>
#include <TRestRun.h>
#include <TTree.h>
#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

#include <cmath>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

/// A process of class P configured from a YAML string
template <class P>
std::unique_ptr<P> MakeProcess(const std::string& name, const std::string& yaml) {
    return std::make_unique<P>(name, YAML::Load(yaml));
}

/// Analysis tree in memory bound to a TRestRun without files, so the processes register their observables
struct ObservableRun {
    std::unique_ptr<TTree> tree;
    TRestRun run;

    ObservableRun() : tree(std::make_unique<TTree>("AnalysisTree", "AnalysisTree")) {
        tree->SetDirectory(nullptr);
        run.SetOutputAnalysisTree(tree.get());
    }
    ~ObservableRun() { run.SetOutputAnalysisTree(nullptr); }

    /// Binds the process to the run and initializes it (registers its observables)
    void Init(TRestEventProcess& process) {
        process.SetRunInfo(&run);
        process.Initialize();
    }

    template <typename T>
    const T& Get(const std::string& name) const {
        return run.GetObservable<T>(name);
    }
};

/// A spectrum in W from 100 MHz in steps of 1 Hz (1e-6 MHz) with the given values
TRestHaloEvent Spectrum(const std::vector<double>& values, const std::vector<double>& uncertainties = {},
                        double start = 100) {
    TRestHaloEvent event;
    event.SetSpectrum(start, 1e-6, values, TRestHaloEvent::W, uncertainties);
    return event;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------
// TRestHaloEvent
// ---------------------------------------------------------------------------------------------------------

TEST(HaloEvent, SpectrumAndFrequencies) {
    const auto event = Spectrum({1, 2, 3, 4});
    EXPECT_EQ(event.GetNumberOfBins(), 4u);
    EXPECT_DOUBLE_EQ(event.GetStartFrequency(), 100);
    EXPECT_DOUBLE_EQ(event.GetFrequencyStep(), 1e-6);
    EXPECT_DOUBLE_EQ(event.GetEndFrequency(), 100 + 3e-6);
    EXPECT_DOUBLE_EQ(event.GetCenterFrequency(), 100 + 1.5e-6);
    EXPECT_EQ(event.GetFrequencies().size(), 4u);
    EXPECT_DOUBLE_EQ(event.GetFrequencies()[2], 100 + 2e-6);
    EXPECT_FALSE(event.HasUncertainties());
    EXPECT_EQ(event.GetUnit(), TRestHaloEvent::W);
    EXPECT_EQ(event.GetUnitName(), "W");

    // The nearest bin; NaN more than half a step out of the spectrum
    EXPECT_EQ(event.GetBin(100 + 1.4e-6), 1);
    EXPECT_EQ(event.GetBin(100 + 1.6e-6), 2);
    EXPECT_EQ(event.GetBin(100 - 0.4e-6), 0);
    EXPECT_EQ(event.GetBin(100 - 0.6e-6), -1);
    EXPECT_EQ(event.GetBin(100 + 3.6e-6), -1);
    EXPECT_DOUBLE_EQ(event.GetValueAtFrequency(100 + 2e-6), 3);
    EXPECT_TRUE(std::isnan(event.GetValueAtFrequency(99)));
}

TEST(HaloEvent, InvalidSpectrumThrows) {
    TRestHaloEvent event;
    EXPECT_THROW(event.SetSpectrum(100, 0, {1, 2}, TRestHaloEvent::W), std::invalid_argument);
    EXPECT_THROW(event.SetSpectrum(100, 1e-6, {1, 2}, TRestHaloEvent::W, {1}), std::invalid_argument);
    event.SetSpectrum(100, 1e-6, {1, 2}, TRestHaloEvent::W);
    EXPECT_THROW(event.SetUncertainties({1, 2, 3}), std::invalid_argument);
    event.SetUncertainties({0.1, 0.2});
    EXPECT_TRUE(event.HasUncertainties());
    EXPECT_THROW(TRestHaloEvent::UnitFromName("dBm"), std::invalid_argument);
}

TEST(HaloEvent, Crop) {
    auto event = Spectrum({1, 2, 3, 4, 5}, {0.1, 0.2, 0.3, 0.4, 0.5});
    event.Crop(1, 3);
    EXPECT_EQ(event.GetValues(), (std::vector<double>{2, 3, 4}));
    EXPECT_EQ(event.GetUncertainties(), (std::vector<double>{0.2, 0.3, 0.4}));
    EXPECT_DOUBLE_EQ(event.GetStartFrequency(), 100 + 1e-6);
    event.Crop(2, 10);  // beyond the end: only the bins left
    EXPECT_EQ(event.GetValues(), (std::vector<double>{4}));
    event.Crop(5, 1);
    EXPECT_EQ(event.GetNumberOfBins(), 0u);
}

TEST(HaloEvent, ConversionVoltsWatts) {
    // P = V^2 / R, sigma_P = 2 V sigma_V / R
    TRestHaloEvent event;
    event.SetSpectrum(100, 1e-6, {2, 3}, TRestHaloEvent::V_RMS, {0.1, 0.2});
    EXPECT_DOUBLE_EQ(event.GetValueAtFrequency(100, TRestHaloEvent::W, 50), 4. / 50);
    event.ConvertTo(TRestHaloEvent::W, 50);
    EXPECT_EQ(event.GetUnit(), TRestHaloEvent::W);
    EXPECT_DOUBLE_EQ(event.GetValues()[0], 4. / 50);
    EXPECT_DOUBLE_EQ(event.GetValues()[1], 9. / 50);
    EXPECT_DOUBLE_EQ(event.GetUncertainties()[1], 2 * 3 * 0.2 / 50);
    // Back to V_RMS
    event.ConvertTo(TRestHaloEvent::V_RMS, 50);
    EXPECT_NEAR(event.GetValues()[1], 3, 1e-12);
    EXPECT_NEAR(event.GetUncertainties()[1], 0.2, 1e-12);
    // The legacy halolib wrote 8 V^2: impedance 1/8 ohm
    EXPECT_DOUBLE_EQ(TRestHaloEvent::VoltsToWatts(2, 0.125), 32);
    EXPECT_THROW(event.ConvertTo(TRestHaloEvent::W, 0), std::invalid_argument);
}

TEST(HaloEvent, CopyMoveAndInitialize) {
    auto original = Spectrum({1, 2}, {0.1, 0.2});
    original.SetID(7);
    TRestHaloEvent copy(original);
    TRestHaloEvent copied;
    copied.CopyFrom(&original);
    for (const auto* event : {&copy, &copied}) {
        EXPECT_EQ(event->GetID(), 7);
        EXPECT_EQ(event->GetValues(), (std::vector<double>{1, 2}));
        EXPECT_EQ(event->GetUncertainties(), (std::vector<double>{0.1, 0.2}));
    }
    TRestHaloEvent moved;
    moved.MoveFrom(&original);
    EXPECT_EQ(moved.GetValues(), (std::vector<double>{1, 2}));
    EXPECT_EQ(original.GetNumberOfBins(), 0u);
    moved.Initialize();
    EXPECT_EQ(moved.GetNumberOfBins(), 0u);
    EXPECT_FALSE(moved.HasUncertainties());
}

TEST(HaloEvent, RegisteredInEventRegistry) {
    ASSERT_TRUE(EventRegistry::Instance().Contains("TRestHaloEvent"));
    auto event = EventRegistry::Instance().Create("TRestHaloEvent", "spectrum");
    EXPECT_EQ(event->GetName(), "spectrum");
    EXPECT_NE(dynamic_cast<TRestHaloEvent*>(event.get()), nullptr);
}

// ---------------------------------------------------------------------------------------------------------
// TRestHaloMetadata
// ---------------------------------------------------------------------------------------------------------

TEST(HaloMetadata, KeysWithUnits) {
    auto metadata = MetadataClassRegistry::Instance().Create(
        "halo", YAML::Load("class: TRestHaloMetadata\nintegrationTime: 1 hr\nframesPerSpectrum: 100\n"
                           "resolutionBandwidth: 1 Hz\nreferencePower: -20\npreamplifier: true\n"
                           "centerFrequency: 8.4 GHz\nattenuation: 10\ncalibrationFile: cal.root\n"
                           "savitzkyGolay: \"window=51, order=3\""));
    auto* halo = dynamic_cast<TRestHaloMetadata*>(metadata.get());
    ASSERT_NE(halo, nullptr);
    EXPECT_DOUBLE_EQ(halo->GetIntegrationTimeSeconds(), 3600);
    EXPECT_EQ(halo->fFramesPerSpectrum, 100);
    EXPECT_DOUBLE_EQ(halo->fResolutionBandwidth, 1e-6);
    EXPECT_DOUBLE_EQ(halo->fCenterFrequency, 8400);
    EXPECT_DOUBLE_EQ(halo->fReferencePower, -20);
    EXPECT_TRUE(halo->fPreamplifier);
    EXPECT_EQ(halo->fSavitzkyGolay, "window=51, order=3");
}

TEST(HaloMetadata, InvalidKeysThrow) {
    EXPECT_ANY_THROW(
        MetadataClassRegistry::Instance().Create("halo", YAML::Load("class: TRestHaloMetadata\nnotes: x")));
    EXPECT_ANY_THROW(MetadataClassRegistry::Instance().Create(
        "halo", YAML::Load("class: TRestHaloMetadata\nintegrationTime: -1 s")));
}

// ---------------------------------------------------------------------------------------------------------
// TRestHaloGraphToEventProcess
// ---------------------------------------------------------------------------------------------------------

TEST(HaloGraphToEvent, ConversionAndUncertainties) {
    const std::vector<double> x = {8.4e9, 8.4e9 + 2, 8.4e9 + 4};
    const std::vector<double> y = {1, 2, 3};
    TGraph graph(3, x.data(), y.data());

    auto process = MakeProcess<TRestHaloGraphToEventProcess>("graphToHalo", "impedance: 0.125");
    TRestHaloEvent event;
    process->GraphToEvent(graph, event);
    EXPECT_DOUBLE_EQ(event.GetStartFrequency(), 8400);
    EXPECT_DOUBLE_EQ(event.GetFrequencyStep(), 2e-6);
    EXPECT_EQ(event.GetUnit(), TRestHaloEvent::W);
    EXPECT_EQ(event.GetValues(), (std::vector<double>{8, 32, 72}));  // the legacy 8 V^2
    EXPECT_FALSE(event.HasUncertainties());

    // The error bars of a TGraphErrors, converted with the values
    const std::vector<double> ey = {0.1, 0.1, 0.1};
    TGraphErrors errors(3, x.data(), y.data(), nullptr, ey.data());
    auto volts = MakeProcess<TRestHaloGraphToEventProcess>("graphToHalo", "outputUnit: V_RMS");
    volts->GraphToEvent(errors, event);
    EXPECT_EQ(event.GetUnit(), TRestHaloEvent::V_RMS);
    EXPECT_EQ(event.GetValues(), y);
    EXPECT_EQ(event.GetUncertainties(), ey);

    // The standard deviation of the spectrum in every bin (values 1, 2, 3: 1)
    auto stdDev =
        MakeProcess<TRestHaloGraphToEventProcess>("graphToHalo", "outputUnit: V_RMS\nuncertainties: stdDev");
    stdDev->GraphToEvent(errors, event);
    EXPECT_EQ(event.GetUncertainties(), (std::vector<double>{1, 1, 1}));

    // Frequencies in MHz
    auto megahertz = MakeProcess<TRestHaloGraphToEventProcess>("graphToHalo", "frequencyUnits: MHz");
    const std::vector<double> xMHz = {8400, 8400.5, 8401};
    TGraph graphMHz(3, xMHz.data(), y.data());
    megahertz->GraphToEvent(graphMHz, event);
    EXPECT_DOUBLE_EQ(event.GetFrequencyStep(), 0.5);
}

TEST(HaloGraphToEvent, InvalidGraphsThrow) {
    const std::vector<double> x = {0, 1, 3}, y = {1, 1, 1};
    TGraph graph(3, x.data(), y.data());
    auto process = MakeProcess<TRestHaloGraphToEventProcess>("graphToHalo", "impedance: 50");
    TRestHaloEvent event;
    EXPECT_THROW(process->GraphToEvent(graph, event), std::runtime_error);
    const TGraph empty;  // no points
    EXPECT_THROW(process->GraphToEvent(empty, event), std::runtime_error);
}

TEST(HaloGraphToEvent, InvalidConfigurationThrows) {
    EXPECT_ANY_THROW(MakeProcess<TRestHaloGraphToEventProcess>("g", "inputUnit: dBm"));
    EXPECT_ANY_THROW(MakeProcess<TRestHaloGraphToEventProcess>("g", "impedance: 0"));
    EXPECT_ANY_THROW(MakeProcess<TRestHaloGraphToEventProcess>("g", "uncertainties: poisson"));
    EXPECT_ANY_THROW(MakeProcess<TRestHaloGraphToEventProcess>("g", "frequencyUnits: apples"));
    EXPECT_ANY_THROW(MetadataClassRegistry::Instance().Create(
        "g", YAML::Load("class: TRestHaloGraphToEventProcess\ntrimBins: 3")));
}

// ---------------------------------------------------------------------------------------------------------
// TRestHaloTrimProcess
// ---------------------------------------------------------------------------------------------------------

TEST(HaloTrim, BinsAndFrequencyRange) {
    const auto input = Spectrum({0, 1, 2, 3, 4, 5, 6, 7, 8, 9});
    TRestHaloEvent output;

    auto bins = MakeProcess<TRestHaloTrimProcess>("trim", "trimBins: 2");
    ASSERT_TRUE(bins->ProcessEvent(input, output));
    EXPECT_EQ(output.GetValues(), (std::vector<double>{2, 3, 4, 5, 6, 7}));
    EXPECT_DOUBLE_EQ(output.GetStartFrequency(), 100 + 2e-6);

    // Then the range (both ends included): 100 + 3 Hz to 100 + 5 Hz
    auto range = MakeProcess<TRestHaloTrimProcess>(
        "trim", "trimBins: 2\nfrequencyRange: [\"100000003 Hz\", \"100000005 Hz\"]");
    ASSERT_TRUE(range->ProcessEvent(input, output));
    EXPECT_EQ(output.GetValues(), (std::vector<double>{3, 4, 5}));

    // Nothing left: rejected
    auto all = MakeProcess<TRestHaloTrimProcess>("trim", "trimBins: 5");
    EXPECT_FALSE(all->ProcessEvent(input, output));
    auto outside = MakeProcess<TRestHaloTrimProcess>("trim", "frequencyRange: [200 MHz, 300 MHz]");
    EXPECT_FALSE(outside->ProcessEvent(input, output));

    EXPECT_ANY_THROW(MakeProcess<TRestHaloTrimProcess>("trim", "trimBins: -1"));
    EXPECT_ANY_THROW(MakeProcess<TRestHaloTrimProcess>("trim", "uncertainties: graph"));

    // Uncertainties: those of the input trimmed (the standard deviation of the whole spectrum, 0 to 9), or
    // the standard deviation of the bins kept (2 to 7)
    auto withUncertainties = Spectrum({0, 1, 2, 3, 4, 5, 6, 7, 8, 9});
    withUncertainties.SetStdDevUncertainties();
    const double whole = std::sqrt(82.5 / 9), kept = std::sqrt(17.5 / 5);
    EXPECT_NEAR(withUncertainties.GetUncertainties()[0], whole, 1e-12);
    ASSERT_TRUE(bins->ProcessEvent(withUncertainties, output));
    ASSERT_EQ(output.GetUncertainties().size(), 6u);
    EXPECT_NEAR(output.GetUncertainties()[0], whole, 1e-12);
    auto stdDev = MakeProcess<TRestHaloTrimProcess>("trim", "trimBins: 2\nuncertainties: stdDev");
    ASSERT_TRUE(stdDev->ProcessEvent(input, output));
    ASSERT_EQ(output.GetUncertainties().size(), 6u);
    for (const double uncertainty : output.GetUncertainties()) EXPECT_NEAR(uncertainty, kept, 1e-12);
}

// ---------------------------------------------------------------------------------------------------------
// TRestHaloAnalysisProcess
// ---------------------------------------------------------------------------------------------------------

TEST(HaloAnalysis, Observables) {
    ObservableRun run;
    auto process = MakeProcess<TRestHaloAnalysisProcess>("haloAna", "observables: [all]");
    run.Init(*process);

    const auto input = Spectrum({1, 2, 9, 2, 1}, {0.5, 0.5, 0.5, 0.5, 0.5});
    TRestHaloEvent output;
    ASSERT_TRUE(process->ProcessEvent(input, output));
    EXPECT_EQ(output.GetValues(), input.GetValues());  // not changed
    EXPECT_EQ(run.Get<int>("haloAna_NBins"), 5);
    EXPECT_EQ(run.Get<int>("haloAna_NBinsInRange"), 5);
    EXPECT_DOUBLE_EQ(run.Get<double>("haloAna_CenterFrequency"), 100 + 2e-6);
    EXPECT_DOUBLE_EQ(run.Get<double>("haloAna_Mean"), 3);
    // Deviations -2, -1, 6, -1, -2: sum of squares 46, sample variance 11.5
    EXPECT_DOUBLE_EQ(run.Get<double>("haloAna_StdDev"), std::sqrt(11.5));
    EXPECT_DOUBLE_EQ(run.Get<double>("haloAna_Max"), 9);
    EXPECT_DOUBLE_EQ(run.Get<double>("haloAna_Min"), 1);
    EXPECT_DOUBLE_EQ(run.Get<double>("haloAna_MaxFrequency"), 100 + 2e-6);
    EXPECT_DOUBLE_EQ(run.Get<double>("haloAna_MaxExcess"), 6 / std::sqrt(11.5));
    EXPECT_DOUBLE_EQ(run.Get<double>("haloAna_Sum"), 15);
    EXPECT_DOUBLE_EQ(run.Get<double>("haloAna_MeanUncertainty"), 0.5);
}

TEST(HaloAnalysis, FrequencyRangeAndEmptyRange) {
    ObservableRun run;
    auto process = MakeProcess<TRestHaloAnalysisProcess>(
        "haloAna", "frequencyRange: [\"100000000 Hz\", \"100000001 Hz\"]\nobservables: [all]");
    run.Init(*process);
    TRestHaloEvent output;
    ASSERT_TRUE(process->ProcessEvent(Spectrum({1, 3, 9}), output));
    EXPECT_EQ(run.Get<int>("haloAna_NBinsInRange"), 2);
    EXPECT_DOUBLE_EQ(run.Get<double>("haloAna_Mean"), 2);
    EXPECT_DOUBLE_EQ(run.Get<double>("haloAna_Max"), 3);

    ASSERT_TRUE(process->ProcessEvent(Spectrum({1, 3, 9}, {}, 500), output));
    EXPECT_EQ(run.Get<int>("haloAna_NBins"), 3);
    EXPECT_EQ(run.Get<int>("haloAna_NBinsInRange"), 0);
    EXPECT_DOUBLE_EQ(run.Get<double>("haloAna_Mean"), 0);
}

// ---------------------------------------------------------------------------------------------------------
// TRestHaloCombine
// ---------------------------------------------------------------------------------------------------------

TEST(HaloCombine, WeightedAverageOverTheUnionOfTheSpectra) {
    // A: bins 0-2 (100 MHz + 0, 1, 2 Hz), B: bins 1-3, overlapping in 1-2
    const auto a = Spectrum({1, 2, 3}, {1, 1, 2});
    const auto b = Spectrum({5, 6, 7}, {1, 2, 1}, 100 + 1e-6);
    TRestHaloCombine combine;
    combine.AddEvent(b);  // the order does not matter
    combine.AddEvent(a);
    EXPECT_EQ(combine.GetNumberOfEvents(), 2u);
    const auto combined = combine.Combine();
    ASSERT_EQ(combined.GetNumberOfBins(), 4u);
    EXPECT_NEAR(combined.GetStartFrequency(), 100, 1e-12);
    const auto& values = combined.GetValues();
    const auto& sigmas = combined.GetUncertainties();
    EXPECT_DOUBLE_EQ(values[0], 1);
    EXPECT_DOUBLE_EQ(sigmas[0], 1);
    // Bin 1: A 2 +- 1, B 5 +- 1: 3.5 +- 1/sqrt(2)
    EXPECT_DOUBLE_EQ(values[1], 3.5);
    EXPECT_DOUBLE_EQ(sigmas[1], 1 / std::sqrt(2.));
    // Bin 2: A 3 +- 2, B 6 +- 2: weights 1/4 each, 4.5 +- sqrt(2)
    EXPECT_DOUBLE_EQ(values[2], 4.5);
    EXPECT_DOUBLE_EQ(sigmas[2], std::sqrt(2.));
    EXPECT_DOUBLE_EQ(values[3], 7);
    EXPECT_EQ(combined.GetUnit(), TRestHaloEvent::W);

    combine.Clear();
    EXPECT_EQ(combine.GetNumberOfEvents(), 0u);
}

TEST(HaloCombine, Errors) {
    TRestHaloCombine combine;
    EXPECT_THROW(combine.AddEvent(Spectrum({1, 2})), std::invalid_argument);          // no uncertainties
    EXPECT_THROW(combine.AddEvent(Spectrum({1, 2}, {1, 0})), std::invalid_argument);  // not positive
    combine.AddEvent(Spectrum({1, 2}, {1, 1}));
    EXPECT_THROW(combine.Combine(), std::runtime_error);  // a single spectrum
    // Not on the grid (half a step), another step, another unit
    EXPECT_THROW(combine.AddEvent(Spectrum({1, 2}, {1, 1}, 100 + 0.5e-6)), std::invalid_argument);
    TRestHaloEvent otherStep;
    otherStep.SetSpectrum(100, 2e-6, {1, 2}, TRestHaloEvent::W, {1, 1});
    EXPECT_THROW(combine.AddEvent(otherStep), std::invalid_argument);
    TRestHaloEvent volts;
    volts.SetSpectrum(100, 1e-6, {1, 2}, TRestHaloEvent::V_RMS, {1, 1});
    EXPECT_THROW(combine.AddEvent(volts), std::invalid_argument);
    // A gap between the spectra
    combine.AddEvent(Spectrum({1, 2}, {1, 1}, 100 + 5e-6));
    EXPECT_THROW(combine.Combine(), std::runtime_error);
}

// ---------------------------------------------------------------------------------------------------------
// Pipeline: TGraph spectra to TRestHaloEvent, trimmed, with observables, run by TRestManager
// ---------------------------------------------------------------------------------------------------------

namespace {

/// A ROOT file with the spectra SpectrumSumFile_<n>, n = 0, 1, 2, 10 (V_RMS, 8 bins of 1 Hz from 8.4 GHz,
/// value n + 1 in every bin but the bin 4, 3 (n + 1)), and a graph with another name
std::string WriteGraphFile(const std::string& path) {
    TFile file(path.c_str(), "RECREATE");
    for (const int n : {10, 2, 0, 1}) {  // written out of order
        TGraph graph(8);
        for (int i = 0; i < 8; i++) graph.SetPoint(i, 8.4e9 + i, i == 4 ? 3 * (n + 1) : n + 1);
        graph.Write(("SpectrumSumFile_" + std::to_string(n)).c_str());
    }
    TGraph other(2);
    other.SetPoint(0, 0, 0);
    other.SetPoint(1, 1, 1);
    other.Write("Calibration");
    file.Close();
    return path;
}

}  // namespace

// Numbers repeated (007 and 7) or out of the range of int: the graphs in the order of their names, event
// IDs 0, 1... (they threw or gave the same ID)
TEST(HaloGraphToEvent, NamesNotUsableAsIDs) {
    const std::vector<std::vector<std::string>> cases = {{"_7", "_007", "_003"},
                                                         {"_1", "_99999999999", "_2"}};
    const std::vector<std::vector<std::string>> expected = {{"_003", "_007", "_7"},
                                                            {"_1", "_2", "_99999999999"}};
    for (size_t c = 0; c < cases.size(); c++) {
        const std::string path = std::string(TESTS_WORK_DIR) + "/halo_names_" + std::to_string(c) + ".root";
        {
            TFile file(path.c_str(), "RECREATE");
            for (const auto& suffix : cases[c]) {
                TGraph graph(2);
                graph.SetPoint(0, 8.4e9, 1);
                graph.SetPoint(1, 8.4e9 + 1, 1);
                graph.Write(("SpectrumSumFile" + suffix).c_str());
            }
        }
        TRestRun run;
        run.SetInputFileName(path);
        auto process =
            MakeProcess<TRestHaloGraphToEventProcess>("graphToHalo", "graphPrefix: SpectrumSumFile_");
        process->SetRunInfo(&run);
        process->Initialize();
        TRestHaloEvent input, output;
        for (size_t i = 0; i < expected[c].size(); i++) {
            ASSERT_TRUE(process->ProcessEvent(input, output)) << c << " " << i;
            EXPECT_EQ(output.GetID(), static_cast<int>(i)) << c;
            EXPECT_EQ(output.GetSubEventTag(), "SpectrumSumFile" + expected[c][i]) << c;
        }
        EXPECT_FALSE(process->ProcessEvent(input, output));
        process->EndProcess();
    }
}

TEST(HaloPipeline, GraphsToTrimmedSpectraWithObservables) {
    const std::string work = std::string(TESTS_WORK_DIR) + "/halo_pipeline";
    TRestManager manager("manager",
                         YAML::Load("class: TRestManager\n"
                                    "run:\n"
                                    "  class: TRestRun\n"
                                    "  inputFileName: \"" +
                                    WriteGraphFile(work + "_graphs.root") +
                                    "\"\n"
                                    "  outputFileName: \"" +
                                    work +
                                    "_output.root\"\n"
                                    "  startTime: 1700000000\n"
                                    "halo:\n"
                                    "  class: TRestHaloMetadata\n"
                                    "  integrationTime: 60 s\n"
                                    "pipeline:\n"
                                    "  class: TRestEventProcessManager\n"
                                    "  graphToHalo: {class: TRestHaloGraphToEventProcess, impedance: 50}\n"
                                    "  trim: {class: TRestHaloTrimProcess, trimBins: 2}\n"
                                    "  haloAna: {class: TRestHaloAnalysisProcess, observables: [all]}\n"));
    manager.Run();
    manager.SaveMetadata();
    auto* run = dynamic_cast<TRestRun*>(manager.GetMetadataClass("TRestRun"));
    ASSERT_NE(run, nullptr);
    const std::string outputFile = run->GetOutputFileName();
    run->CloseFiles();

    TRestRun output(outputFile);
    ASSERT_TRUE(output.IsOpen());
    ASSERT_TRUE(output.HasEvent("TRestHaloEvent"));
    ASSERT_EQ(output.GetEntries(), 4);
    const std::vector<int> ids = {0, 1, 2, 10};
    for (int entry = 0; entry < 4; entry++) {
        ASSERT_TRUE(output.GetEntry(entry));
        const int n = ids[entry];
        EXPECT_EQ(output.GetObservable<int>("eventID"), n);
        const auto& event = output.GetEvent<TRestHaloEvent>("TRestHaloEvent");
        EXPECT_EQ(event.GetSubEventTag(), "SpectrumSumFile_" + std::to_string(n));
        EXPECT_DOUBLE_EQ(event.GetTime(), 1700000000. + 60 * entry);
        // Bins 2 to 5 (8 - 2 x 2) in W, V^2 / 50
        ASSERT_EQ(event.GetNumberOfBins(), 4u);
        EXPECT_NEAR(event.GetStartFrequency(), 8400 + 2e-6, 1e-9);
        const double base = (n + 1.) * (n + 1.) / 50;
        EXPECT_DOUBLE_EQ(event.GetValues()[0], base);
        EXPECT_DOUBLE_EQ(event.GetValues()[2], 9 * base);  // the bin 4
        EXPECT_EQ(output.GetObservable<int>("haloAna_NBins"), 4);
        EXPECT_DOUBLE_EQ(output.GetObservable<double>("haloAna_Max"), 9 * base);
        EXPECT_NEAR(output.GetObservable<double>("haloAna_MaxFrequency"), 8400 + 4e-6, 1e-9);
    }
    // The end of the run: 4 spectra of 60 s
    EXPECT_DOUBLE_EQ(output.GetStartTime(), 1700000000.);
    EXPECT_DOUBLE_EQ(output.GetEndTime(), 1700000240.);
    EXPECT_EQ(output.GetMetadata("halo")["class"].as<std::string>(), "TRestHaloMetadata");
    output.CloseFiles();
}
