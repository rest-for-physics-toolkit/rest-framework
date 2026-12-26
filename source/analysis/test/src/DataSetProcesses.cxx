/// Unit tests of the dataset processes of the analysis library (GoogleTest, BUILD_TESTING):
/// TRestDataSetCalibration, TRestDataSetLogOdds, TRestDataSetSignalSelection, TRestDataSetTMVA and
/// TRestDataSetTimeCorrection. Each test writes small dataset files with synthetic columns (fixed seeds) in
/// its own directory of the work directory and opens them with TRestDataSet(fileName), as restManager does;
/// the processes are created from YAML configurations and run as TRestDataSetProcessManager runs them
/// (ObtainParameters, then Apply).
/// TRestDataSetProcessManager itself: inputFormat and outputFileName, the reference closest in time, and
/// the processes of a processed input (kept, replaced, or of another class).
///
/// A dataset file, as TRestDataSet::Open reads it, is an AnalysisTree with the columns and the TObjString
/// RESTDataSetInfo with the list of runs (TRestDataSet::ReadRuns); RESTMetadataStore is optional.

#include <TF1.h>
#include <TFile.h>
#include <TH1D.h>
#include <TObjString.h>
#include <TRandom3.h>
#include <TTree.h>
#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

#include "TRestDataSet.h"
#include "TRestDataSetCalibration.h"
#include "TRestDataSetLogOdds.h"
#include "TRestDataSetProcessManager.h"
#include "TRestDataSetSignalSelection.h"
#include "TRestDataSetTMVA.h"
#include "TRestDataSetTimeCorrection.h"
#include "TRestManager.h"
#include "TRestPeakFit.h"
#include "TRestYAMLUtils.h"

namespace fs = std::filesystem;

namespace {

/// A column of a synthetic dataset
struct Column {
    std::string name;
    std::vector<double> values;
};

/// Directory of the current test in the work directory, created empty
fs::path TestDirectory() {
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    const fs::path directory =
        fs::path(TESTS_WORK_DIR) / (std::string(test->test_suite_name()) + "_" + test->name());
    fs::remove_all(directory);
    fs::create_directories(directory);
    return directory;
}

/// Writes a dataset file with the columns (doubles, all of the same size), plus runIndex (0) and eventID
/// (eventIDs, the entry if empty; an int), and a single run (runNumber; from startTime to startTime + 1 h
/// if startTime is not 0) in RESTDataSetInfo. Returns its path.
std::string WriteDataSet(const fs::path& path, const std::vector<Column>& columns, int runNumber = 1,
                         const std::vector<int>& eventIDs = {}, double startTime = 0) {
    const size_t entries = columns.empty() ? 0 : columns.front().values.size();
    std::unique_ptr<TFile> file(TFile::Open(path.string().c_str(), "RECREATE"));
    if (!file || file->IsZombie()) throw std::runtime_error("cannot create " + path.string());

    // The tree belongs to the file (deleted when it is closed)
    auto* tree = new TTree("AnalysisTree", "AnalysisTree");
    int runIndex = 0, eventID = 0;
    std::vector<double> row(columns.size());
    tree->Branch("runIndex", &runIndex, "runIndex/I");
    tree->Branch("eventID", &eventID, "eventID/I");
    for (size_t i = 0; i < columns.size(); i++)
        tree->Branch(columns[i].name.c_str(), &row[i], (columns[i].name + "/D").c_str());
    for (size_t entry = 0; entry < entries; entry++) {
        eventID = eventIDs.empty() ? static_cast<int>(entry) : eventIDs.at(entry);
        for (size_t i = 0; i < columns.size(); i++) row[i] = columns[i].values.at(entry);
        tree->Fill();
    }
    tree->Write();

    const std::string times = startTime != 0 ? ", startTime: " + std::to_string(startTime) +
                                                   ", endTime: " + std::to_string(startTime + 3600)
                                             : "";
    const std::string runs = "- run: {runNumber: " + std::to_string(runNumber) + ", runTag: Synthetic" +
                             times + "}\n  fileName: synthetic.root\n  entries: " + std::to_string(entries) +
                             "\n  selectedEntries: " + std::to_string(entries) + "\n  processing: 0\n";
    TObjString text(runs.c_str());
    file->WriteTObject(&text, "RESTDataSetInfo");
    file->Close();
    return path.string();
}

/// Values of a double column of the data frame of a dataset
std::vector<double> Values(const TRestDataSet& dataSet, const std::string& column) {
    return *dataSet.GetDataFrame().Take<double>(column);
}

bool HasColumn(const TRestDataSet& dataSet, const std::string& column) {
    const auto& columns = dataSet.GetColumns();
    return std::find(columns.begin(), columns.end(), column) != columns.end();
}

bool SameFile(const std::string& a, const std::string& b) {
    std::error_code error;
    return fs::equivalent(a, b, error);
}

// ---------------------------------------------------------------------------
// TRestDataSetCalibration
// ---------------------------------------------------------------------------

/// Charge of a calibration with a gain of 1000 per keV: 20000 entries of the peak of 5.9 keV (sigma 200)
/// and 10000 of the peak of 8 keV (sigma 250), in a random order
std::vector<double> CalibrationCharges() {
    TRandom3 random(2024);
    std::vector<double> charges;
    for (int i = 0; i < 30000; i++)
        charges.push_back(i % 3 == 2 ? random.Gaus(8000, 250) : random.Gaus(5900, 200));
    return charges;
}

const std::string kCalibrationConfig = R"(
class: TRestDataSetCalibration
verbose: warning
observable: charge
nBins: 600
range: [0, 12000]
peaks:
  - {energy: "5.9 keV"}
  - {energy: "8.0 keV"}
)";

/// The calibration dataset of the test directory
std::string WriteCalibrationDataSet(const fs::path& directory) {
    return WriteDataSet(directory / "Dataset_Calibration.root", {{"charge", CalibrationCharges()}});
}

// ---------------------------------------------------------------------------
// TRestDataSetTMVA
// ---------------------------------------------------------------------------

/// Two gaussian observables x and y (sigma 1) centered at (center, center)
std::vector<Column> GaussianSample(double center, int entries, unsigned seed) {
    TRandom3 random(seed);
    std::vector<double> x, y;
    for (int i = 0; i < entries; i++) {
        x.push_back(random.Gaus(center, 1));
        y.push_back(random.Gaus(center, 1));
    }
    return {{"x", x}, {"y", y}};
}

}  // namespace

// ---------------------------------------------------------------------------
// TRestDataSetCalibration
// ---------------------------------------------------------------------------

TEST(DataSetCalibration, FitsThePeaksAndAddsTheEnergy) {
    const std::string path = WriteCalibrationDataSet(TestDirectory());
    TRestDataSet dataSet(path);

    TRestDataSetCalibration calibration("calib", YAML::Load(kCalibrationConfig));
    // Without referenceFileName the reference is the dataset processed
    calibration.ObtainParameters(dataSet, nullptr);
    EXPECT_TRUE(SameFile(calibration.fReferenceUsed, path)) << calibration.fReferenceUsed;
    EXPECT_TRUE(SameFile(calibration.fParametersFileName, path)) << calibration.fParametersFileName;

    ASSERT_EQ(calibration.fPeaks.size(), 2u);
    const auto& first = calibration.fPeaks[0];
    const auto& second = calibration.fPeaks[1];
    EXPECT_NEAR(first.fPosition, 5900, 10);
    EXPECT_NEAR(second.fPosition, 8000, 15);
    EXPECT_EQ(first.fFitStatus, 0);
    EXPECT_EQ(second.fFitStatus, 0);
    // FWHM of the gaussian relative to the mean, in %
    EXPECT_NEAR(first.fFWHM, 2.35482 * 200 / 5900 * 100, 0.5);
    EXPECT_NEAR(second.fFWHM, 2.35482 * 250 / 8000 * 100, 0.5);
    // The fit window contains the peak
    EXPECT_LT(first.fFitRange.first, 5900);
    EXPECT_GT(first.fFitRange.second, 5900);
    ASSERT_TRUE(first.fFitParameters["mean"].IsDefined());
    EXPECT_NEAR(first.fFitParameters["mean"][0].as<double>(), first.fPosition, 1e-6);

    // energy = slope * charge + intercept: 1 keV per 1000
    EXPECT_NEAR(calibration.fSlope, 1e-3, 1e-5);
    EXPECT_NEAR(calibration.fIntercept, 0, 0.05);

    // Objects: the spectrum with the peak fits and the linear fit (2 peaks and the zero point)
    ASSERT_NE(calibration.GetSpectrum(), nullptr);
    EXPECT_NEAR(calibration.GetSpectrum()->Integral(), 30000, 1);
    EXPECT_NEAR(TRestPeakFit::GetPeakMean(*calibration.GetSpectrum(), "g0"), first.fPosition, 1e-9);
    EXPECT_NEAR(TRestPeakFit::GetPeakMean(*calibration.GetSpectrum(), "g1"), second.fPosition, 1e-9);
    ASSERT_NE(calibration.GetLinearFit(), nullptr);
    EXPECT_EQ(calibration.GetLinearFit()->GetN(), 3);

    // The calibrated energy column
    calibration.Apply(dataSet);
    EXPECT_EQ(calibration.GetEnergyColumn(), "calib_Energy");
    EXPECT_TRUE(HasColumn(dataSet, "calib_Energy"));
    const double mean = *dataSet.GetDataFrame().Mean("calib_Energy");
    EXPECT_NEAR(mean, (2 * 5.9 + 8.0) / 3, 0.02);
}

TEST(DataSetCalibration, ReferenceFileName) {
    const fs::path directory = TestDirectory();
    const std::string calibrationPath = WriteCalibrationDataSet(directory);
    // A background without peaks, calibrated with the parameters of the calibration
    TRandom3 random(99);
    std::vector<double> charges;
    for (int i = 0; i < 1000; i++) charges.push_back(random.Uniform(0, 12000));
    const std::string backgroundPath =
        WriteDataSet(directory / "Dataset_Background.root", {{"charge", charges}});
    TRestDataSet background(backgroundPath);

    YAML::Node config = YAML::Load(kCalibrationConfig);
    config["referenceFileName"] = calibrationPath;
    config["calibratedObservable"] = "Charge";
    TRestDataSetCalibration calibration("calib", config);
    calibration.ObtainParameters(background, nullptr);
    EXPECT_TRUE(SameFile(calibration.fReferenceUsed, calibrationPath)) << calibration.fReferenceUsed;
    EXPECT_NEAR(calibration.fSlope, 1e-3, 1e-5);
    EXPECT_NEAR(calibration.fPeaks[0].fPosition, 5900, 10);

    calibration.Apply(background);
    const auto charge = Values(background, "charge");
    const auto energy = Values(background, "calib_Charge");
    ASSERT_EQ(energy.size(), charges.size());
    for (size_t i = 0; i < energy.size(); i++)
        EXPECT_NEAR(energy[i], calibration.fSlope * charge[i] + calibration.fIntercept, 1e-9);
}

TEST(DataSetCalibration, StoredParametersAreRead) {
    const std::string path = WriteCalibrationDataSet(TestDirectory());
    TRestDataSetCalibration calibration("calib", YAML::Load(kCalibrationConfig));
    {
        TRestDataSet dataSet(path);
        calibration.ObtainParameters(dataSet, nullptr);
    }
    const double slope = calibration.fSlope, intercept = calibration.fIntercept;
    const double position = calibration.fPeaks[0].fPosition;
    // The dataset as processed by the calibration: its configuration, results and objects in the file
    calibration.UpdateFile(path);

    // The same process on the dataset processed by it: the parameters are read, not computed
    TRestDataSet dataSet(path);
    TRestDataSetCalibration again("calib", YAML::Load(kCalibrationConfig));
    again.ObtainParameters(dataSet, nullptr);
    EXPECT_NEAR(again.fSlope, slope, 1e-12);
    EXPECT_NEAR(again.fIntercept, intercept, 1e-9);
    ASSERT_EQ(again.fPeaks.size(), 2u);
    EXPECT_NEAR(again.fPeaks[0].fPosition, position, 1e-6);
    EXPECT_NE(again.GetSpectrum(), nullptr);
    EXPECT_NE(again.GetLinearFit(), nullptr);

    // Loaded from the file
    TRestDataSetCalibration loaded;
    loaded.ReadFromFile(path, "calib");
    EXPECT_EQ(loaded.GetName(), "calib");
    EXPECT_NEAR(loaded.fSlope, slope, 1e-12);
    EXPECT_EQ(loaded.fObservable, "charge");
    EXPECT_NE(loaded.GetSpectrum(), nullptr);
    EXPECT_THROW(loaded.ReadFromFile(path, "missing"), std::runtime_error);
}

TEST(DataSetCalibration, InvalidConfiguration) {
    auto config = [](const std::string& key, const std::string& value) {
        YAML::Node node = YAML::Load(kCalibrationConfig);
        node[key] = YAML::Load(value);
        return node;
    };
    EXPECT_THROW(TRestDataSetCalibration("calib", config("observable", "\"\"")), std::runtime_error);
    EXPECT_THROW(TRestDataSetCalibration("calib", config("peaks", "[]")), std::runtime_error);
    EXPECT_THROW(TRestDataSetCalibration("calib", config("nBins", "0")), std::runtime_error);
    EXPECT_THROW(TRestDataSetCalibration("calib", config("window", "1")), std::runtime_error);
    // Unknown options (TRestTools::NormalizeOption: std::invalid_argument)
    EXPECT_THROW(TRestDataSetCalibration("calib", config("peakModel", "lorentzian")), std::invalid_argument);
    EXPECT_THROW(TRestDataSetCalibration("calib", config("background", "quadratic")), std::invalid_argument);
    EXPECT_THROW(TRestDataSetCalibration("calib", config("peaks", "[{energy: 0}]")), std::runtime_error);
    EXPECT_THROW(TRestDataSetCalibration("calib", config("peaks", "[{energy: 5.9, window: [1, 0.1]}]")),
                 std::runtime_error);
    EXPECT_THROW(TRestDataSetCalibration("calib", config("peaks", "[{energy: 5.9, window: [0.1, -0.1]}]")),
                 std::runtime_error);
}

TEST(DataSetCalibration, PeakWindow) {
    const std::string path = WriteCalibrationDataSet(TestDirectory());
    TRestDataSet dataSet(path);
    // The first peak fitted on its low side (20% below, 5% above its estimated position), the second one
    // with the window of the calibration (15%) on both sides
    YAML::Node config = YAML::Load(kCalibrationConfig);
    config["peaks"][0]["window"] = YAML::Load("[0.2, 0.05]");
    TRestDataSetCalibration calibration("calib", config);
    calibration.ObtainParameters(dataSet, nullptr);
    ASSERT_EQ(calibration.fPeaks.size(), 2u);
    const auto& first = calibration.fPeaks[0];
    const auto& second = calibration.fPeaks[1];
    // The window from 0.8 to 1.05 times the maximum of the spectrum (the centre of its highest bin: bins of
    // 20, near the peak at 5900, sigma 200)
    const double maximum = first.fFitRange.second / 1.05;
    EXPECT_NEAR(maximum, 5900, 100);
    EXPECT_NEAR(first.fFitRange.first, maximum * 0.8, 1e-6);
    const double secondEstimate = 8.0 / 5.9 * maximum;
    EXPECT_NEAR(second.fFitRange.first, secondEstimate * 0.85, 1e-6);
    EXPECT_NEAR(second.fFitRange.second, secondEstimate * 1.15, 1e-6);
    EXPECT_NEAR(first.fPosition, 5900, 15);
    EXPECT_NEAR(calibration.fSlope, 1e-3, 1e-5);
}

TEST(DataSetCalibration, PeakAtTheEdgeOfItsWindowNotUsed) {
    const std::string path = WriteCalibrationDataSet(TestDirectory());
    TRestDataSet dataSet(path);
    // A third "peak" fitted on the falling side of the 5.9 keV one: its mean is bounded to the low edge of
    // the window, it is not used for the linear fit (the two real peaks and the zero point)
    YAML::Node config = YAML::Load(kCalibrationConfig);
    config["peaks"].push_back(YAML::Load("{energy: \"6.5 keV\", range: [6300, 7100]}"));
    TRestDataSetCalibration calibration("calib", config);
    calibration.ObtainParameters(dataSet, nullptr);
    ASSERT_EQ(calibration.fPeaks.size(), 3u);
    const auto& edge = calibration.fPeaks[2];
    EXPECT_TRUE(TRestPeakFit::IsAtWindowEdge(*calibration.GetSpectrum(), edge.fPosition, 6300, 7100))
        << edge.fPosition;
    ASSERT_NE(calibration.GetLinearFit(), nullptr);
    EXPECT_EQ(calibration.GetLinearFit()->GetN(), 3);
    EXPECT_NEAR(calibration.fSlope, 1e-3, 1e-5);

    // The edge check: within a bin (20) of either edge, or not finite
    const auto* spectrum = calibration.GetSpectrum();
    EXPECT_TRUE(TRestPeakFit::IsAtWindowEdge(*spectrum, 6310, 6300, 7100));
    EXPECT_TRUE(TRestPeakFit::IsAtWindowEdge(*spectrum, 7090, 6300, 7100));
    EXPECT_TRUE(TRestPeakFit::IsAtWindowEdge(*spectrum, std::nan(""), 6300, 7100));
    EXPECT_FALSE(TRestPeakFit::IsAtWindowEdge(*spectrum, 6700, 6300, 7100));
}

TEST(DataSetCalibration, FitOptions) {
    const std::string path = WriteCalibrationDataSet(TestDirectory());
    TRestDataSet dataSet(path);
    // The calibration of kCalibrationConfig with other options
    const auto calibrate = [&dataSet](const std::string& options) {
        YAML::Node config = YAML::Load(kCalibrationConfig);
        // A key given as text: a Node key is compared by identity (a second key would be added)
        for (const auto& option : YAML::Load(options)) config[option.first.as<std::string>()] = option.second;
        auto calibration = std::make_unique<TRestDataSetCalibration>("calib", config);
        calibration->ObtainParameters(dataSet, nullptr);
        return calibration;
    };

    // Without the zero point: the line through the two peaks
    const auto noZero = calibrate("{zeroPoint: false}");
    ASSERT_NE(noZero->GetLinearFit(), nullptr);
    EXPECT_EQ(noZero->GetLinearFit()->GetN(), 2);
    EXPECT_NEAR(noZero->fSlope, 1e-3, 2e-5);
    EXPECT_NEAR(noZero->fIntercept, 0, 0.1);

    // A Crystal Ball with a linear background: their parameters in the results
    const auto crystalBall = calibrate("{peakModel: crystalBall, background: linear}");
    const YAML::Node parameters = crystalBall->fPeaks[0].fFitParameters;
    for (const std::string name :
         {"mean", "sigma", "alpha", "n", "signalCounts", "backgroundCounts", "backgroundSlope"}) {
        EXPECT_TRUE(parameters[name].IsDefined()) << name;
    }
    EXPECT_NEAR(crystalBall->fPeaks[0].fPosition, 5900, 20);
    EXPECT_NEAR(crystalBall->fSlope, 1e-3, 3e-5);
    // A constant background: no slope
    const auto constant = calibrate("{background: constant}");
    EXPECT_TRUE(constant->fPeaks[0].fFitParameters["backgroundCounts"].IsDefined());
    EXPECT_FALSE(constant->fPeaks[0].fFitParameters["backgroundSlope"].IsDefined());
    EXPECT_NEAR(constant->fSlope, 1e-3, 2e-5);

    // peakSearch: each peak searched in its wide range, fitted in ±10 % of the peak found
    const auto search = calibrate(
        "{peakSearch: true, window: 0.1, peaks: [{energy: 5.9, range: [4000, 7000]}, "
        "{energy: 8.0, range: [7000, 10000]}]}");
    ASSERT_EQ(search->fPeaks.size(), 2u);
    for (const auto& [peak, position] : {std::make_pair(0, 5900.), std::make_pair(1, 8000.)}) {
        const auto& fitted = search->fPeaks[peak];
        EXPECT_NEAR(fitted.fFitRange.first, 0.9 * position, 0.03 * position) << peak;
        EXPECT_NEAR(fitted.fFitRange.second, 1.1 * position, 0.03 * position) << peak;
        EXPECT_NEAR(fitted.fPosition, position, 15) << peak;
    }
    EXPECT_NEAR(search->fSlope, 1e-3, 1e-5);

    // A peak that cannot be fitted (no counts in its range): reported, not used for the linear fit
    const auto withEmpty =
        calibrate("{peaks: [{energy: 5.9}, {energy: 8.0}, {energy: 10.0, range: [10500, 11500]}]}");
    ASSERT_EQ(withEmpty->fPeaks.size(), 3u);
    EXPECT_TRUE(std::isnan(withEmpty->fPeaks[2].fPosition));
    EXPECT_EQ(withEmpty->fPeaks[2].fFitStatus, -1);
    EXPECT_EQ(withEmpty->GetLinearFit()->GetN(), 3);  // the two peaks and the zero point
    EXPECT_NEAR(withEmpty->fSlope, 1e-3, 1e-5);
}

TEST(DataSetCalibration, MissingCutThrows) {
    const std::string path = WriteCalibrationDataSet(TestDirectory());
    TRestDataSet dataSet(path);
    YAML::Node config = YAML::Load(kCalibrationConfig);
    config["cuts"] = YAML::Load("[missing]");
    TRestDataSetCalibration calibration("calib", config);
    // No manager with the TRestCut
    EXPECT_THROW(calibration.ObtainParameters(dataSet, nullptr), std::runtime_error);
}

TEST(DataSetCalibration, StoredInTheProcessingOfTheRuns) {
    // Two runs with different gains (1000 and 1100 per keV), each calibrated by a dataset process manager:
    // the pipeline, the calibration with its results and its cut are in the processing of the run, and kept
    // per run when the calibrated datasets are merged
    const fs::path directory = TestDirectory();
    const std::string cut = "positive: {class: TRestCut, conditions: {c: \"charge > 0\"}}";
    TRestManager manager("manager", YAML::Load("{class: TRestManager, " + cut + "}"));
    // One pipeline for both datasets, as a loop over datasets: [number] from the name of each input
    // (inputFormat); the pattern of outputFileName is kept from a Run to the next (DSPM-1)
    const std::string pattern = (directory / "Calibrated_[number].root").string();
    YAML::Node pipeline = YAML::Load("{class: TRestDataSetProcessManager, verbose: warning}");
    pipeline["inputFormat"] = "Dataset_[number].root";
    pipeline["outputFileName"] = pattern;
    pipeline["calib"] = YAML::Load(kCalibrationConfig);
    pipeline["calib"]["cuts"] = YAML::Load("[positive]");
    TRestDataSetProcessManager processing("dataSetProcessing", pipeline);
    processing.SetManager(&manager);
    std::map<int, double> slopes;
    for (const int run : {1, 2}) {
        const double gain = run == 1 ? 1 : 1.1;
        auto charges = CalibrationCharges();
        for (auto& charge : charges) charge *= gain;
        const std::string number = std::to_string(run);
        processing.fInputFileName =
            WriteDataSet(directory / ("Dataset_" + number + ".root"), {{"charge", charges}}, run);
        processing.Run();
        const std::string output = (directory / ("Calibrated_" + number + ".root")).string();
        EXPECT_EQ(processing.fWrittenFileName, output);
        EXPECT_EQ(processing.fOutputFileName, pattern);

        TRestDataSet calibrated(output);
        ASSERT_EQ(calibrated.GetProcessings().size(), 1u);
        const YAML::Node stored = calibrated.GetProcessing(0);
        ASSERT_TRUE(stored["calib"] && stored["positive"] && stored["dataSetProcessing"])
            << YAML::Dump(stored);
        // Stored with the name resolved
        EXPECT_EQ(stored["dataSetProcessing"]["outputFileName"].as<std::string>(), output);
        EXPECT_EQ(stored["calib"]["class"].as<std::string>(), "TRestDataSetCalibration");
        slopes[run] = stored["calib"]["slope"].as<double>();
        EXPECT_NEAR(slopes[run], 1e-3 / gain, 1e-5);
        EXPECT_EQ(stored["positive"]["class"].as<std::string>(), "TRestCut");
        // The pipeline without its processes (stored apart)
        EXPECT_EQ(stored["dataSetProcessing"]["class"].as<std::string>(), "TRestDataSetProcessManager");
        EXPECT_FALSE(stored["dataSetProcessing"]["calib"]);
    }

    // Merged: a processing per run, each with its own calibration
    YAML::Node node = YAML::Load("class: TRestDataSet\n");
    node["filePattern"] = (directory / "Calibrated_*.root").string();
    TRestDataSet merged("merged", node);
    merged.Generate();
    ASSERT_EQ(merged.GetRuns().size(), 2u);
    ASSERT_EQ(merged.GetProcessings().size(), 2u);
    for (size_t i = 0; i < 2; i++) {
        const int run = merged.GetRuns()[i].run->GetRunNumber();
        EXPECT_DOUBLE_EQ(merged.GetProcessing(i)["calib"]["slope"].as<double>(), slopes.at(run));
    }

    // A calibration updated in a calibrated dataset (TRestDataSetProcess::UpdateFile): also in its processing
    const std::string first = (directory / "Calibrated_1.root").string();
    YAML::Node config = YAML::Load(kCalibrationConfig);
    config["nBins"] = 400;
    TRestDataSetCalibration calibration("calib", config);
    {
        TRestDataSet dataSet((directory / "Dataset_1.root").string());
        calibration.ObtainParameters(dataSet, nullptr);
    }
    calibration.UpdateFile(first);
    const YAML::Node updated = TRestDataSet(first).GetProcessing(0);
    EXPECT_EQ(updated["calib"]["nBins"].as<int>(), 400);
    EXPECT_DOUBLE_EQ(updated["calib"]["slope"].as<double>(), calibration.fSlope);
}

// ---------------------------------------------------------------------------
// TRestDataSetLogOdds
// ---------------------------------------------------------------------------

namespace {
const std::string kLogOddsConfig = R"(
class: TRestDataSetLogOdds
verbose: warning
observables:
  - {observable: x, range: [0, 4], nBins: 4}
  - {observable: y, range: [0, 1], nBins: 1}
)";
}  // namespace

TEST(DataSetLogOdds, ProbabilitiesAndLogOdds) {
    // x: 50 entries in the first bin, 30 in the second, 20 in the third, 1 out of the range; y: one bin
    std::vector<double> x, y;
    for (int i = 0; i < 50; i++) x.push_back(0.5);
    for (int i = 0; i < 30; i++) x.push_back(1.5);
    for (int i = 0; i < 20; i++) x.push_back(2.5);
    x.push_back(10);
    y.assign(x.size(), 0.5);
    const std::string path = WriteDataSet(TestDirectory() / "Dataset.root", {{"x", x}, {"y", y}});
    TRestDataSet dataSet(path);

    TRestDataSetLogOdds logOdds("logOdds", YAML::Load(kLogOddsConfig));
    logOdds.ObtainParameters(dataSet, nullptr);

    // PDFs normalized in their range (the entry out of the range is not counted)
    ASSERT_EQ(logOdds.fObservables.size(), 2u);
    const auto& pdfX = logOdds.fObservables[0];
    ASSERT_EQ(pdfX.fPDF.size(), 4u);
    EXPECT_NEAR(pdfX.fPDF[0], 0.5, 1e-12);
    EXPECT_NEAR(pdfX.fPDF[1], 0.3, 1e-12);
    EXPECT_NEAR(pdfX.fPDF[2], 0.2, 1e-12);
    EXPECT_EQ(pdfX.fPDF[3], 0);
    EXPECT_NEAR(pdfX.GetProbability(1.2), 0.3, 1e-12);
    EXPECT_EQ(pdfX.GetProbability(-1), 0);
    EXPECT_EQ(pdfX.GetProbability(4), 0);  // [min, max)
    const auto histogram = pdfX.GetHistogram("pdf_x");
    ASSERT_TRUE(histogram != nullptr);
    EXPECT_EQ(histogram->GetNbinsX(), 4);
    EXPECT_NEAR(histogram->GetBinContent(2), 0.3, 1e-12);

    // -log(p / w): the bins of x of width 1, the single bin of y of width 1 with p = 1; 1000 for p = 0
    EXPECT_DOUBLE_EQ(pdfX.fBinWidth, 1);
    EXPECT_NEAR(pdfX.GetDensity(2.2), 0.2, 1e-12);
    logOdds.Apply(dataSet);
    EXPECT_EQ(logOdds.GetColumn("x"), "logOdds_x");
    EXPECT_EQ(logOdds.GetTotalColumn(), "logOdds_total");
    EXPECT_TRUE(HasColumn(dataSet, "logOdds_x"));
    EXPECT_TRUE(HasColumn(dataSet, "logOdds_total"));
    const auto values = Values(dataSet, "x");
    const auto oddsX = Values(dataSet, "logOdds_x");
    const auto oddsY = Values(dataSet, "logOdds_y");
    const auto total = Values(dataSet, "logOdds_total");
    ASSERT_EQ(oddsX.size(), x.size());
    for (size_t i = 0; i < oddsX.size(); i++) {
        double expected = 1000;
        if (values[i] == 0.5) expected = -std::log(0.5);
        if (values[i] == 1.5) expected = -std::log(0.3);
        if (values[i] == 2.5) expected = -std::log(0.2);
        EXPECT_NEAR(oddsX[i], expected, 1e-9) << "x = " << values[i];
        EXPECT_NEAR(oddsY[i], 0, 1e-12);
        EXPECT_NEAR(total[i], oddsX[i] + oddsY[i], 1e-9);
    }
}

TEST(DataSetLogOdds, AutomaticBinning) {
    // Freedman-Diaconis: x = 0, 0.001... 0.999 (n = 1000), IQR = 0.74925 - 0.24975 = 0.4995, width
    // 2 IQR / 10 = 0.0999: 11 bins in [0, 1), each with ~1/11 of the entries (density ~1)
    std::vector<double> x;
    for (int i = 0; i < 1000; i++) x.push_back(i / 1000.);
    // Scott: 800 entries at 0 and 200 at 1 (IQR 0), sigma 0.4, width 3.49 * 0.4 / 10: 15 bins in [0, 2)
    std::vector<double> y(1000, 0);
    for (int i = 800; i < 1000; i++) y[i] = 1;
    // All equal: a single bin
    const std::vector<double> z(1000, 0.5);
    const std::string path = WriteDataSet(TestDirectory() / "Dataset.root", {{"x", x}, {"y", y}, {"z", z}});
    TRestDataSet dataSet(path);

    TRestDataSetLogOdds logOdds("logOdds", YAML::Load("{verbose: warning, observables: ["
                                                      "{observable: x, range: [0, 1]}, "
                                                      "{observable: y, range: [0, 2]}, "
                                                      "{observable: z, range: [0, 1]}]}"));
    logOdds.ObtainParameters(dataSet, nullptr);
    const auto& pdfX = logOdds.fObservables[0];
    EXPECT_EQ(pdfX.fNBins, 0);  // the configuration: automatic
    ASSERT_EQ(pdfX.fPDF.size(), 11u);
    EXPECT_DOUBLE_EQ(pdfX.fBinWidth, 1. / 11);
    EXPECT_NEAR(pdfX.GetDensity(0.5), 1, 0.01);
    EXPECT_EQ(logOdds.fObservables[1].fPDF.size(), 15u);
    EXPECT_NEAR(logOdds.fObservables[1].GetProbability(0), 0.8, 1e-12);
    EXPECT_EQ(logOdds.fObservables[2].fPDF.size(), 1u);

    // The PDFs read from the configuration written (as from a reference processed by it)
    YAML::Node config = YAML::Clone(logOdds.GetYAMLNode());
    TRestDataSetLogOdds stored("logOdds", config);
    ASSERT_EQ(stored.fObservables[0].fPDF.size(), 11u);
    EXPECT_DOUBLE_EQ(stored.fObservables[0].GetDensity(0.5), pdfX.GetDensity(0.5));
}

TEST(DataSetLogOdds, Errors) {
    EXPECT_THROW(TRestDataSetLogOdds("logOdds", YAML::Load("{observables: []}")), std::runtime_error);
    EXPECT_THROW(
        TRestDataSetLogOdds("logOdds", YAML::Load("{observables: [{observable: x, range: [1, 1]}]}")),
        std::runtime_error);
    EXPECT_THROW(TRestDataSetLogOdds("logOdds", YAML::Load("{observables: [{range: [0, 1]}]}")),
                 std::runtime_error);
    EXPECT_THROW(TRestDataSetLogOdds("logOdds", YAML::Load("{observables: [{observable: x, range: [0, 1], "
                                                           "nBins: -1}]}")),
                 std::runtime_error);
    // referenceSelection checked also without referenceFileName (a typo was ignored); any case accepted
    EXPECT_THROW(TRestDataSetLogOdds("logOdds", YAML::Load("{referenceSelection: closets, observables: "
                                                           "[{observable: x, range: [0, 1]}]}")),
                 std::invalid_argument);
    EXPECT_EQ(TRestDataSetLogOdds("logOdds", YAML::Load("{referenceSelection: Closest, observables: "
                                                        "[{observable: x, range: [0, 1]}]}"))
                  .fReferenceSelection,
              "closest");

    // No entries of an observable in its range
    const std::string path = WriteDataSet(TestDirectory() / "Dataset.root", {{"x", {1, 2, 3}}});
    TRestDataSet dataSet(path);
    TRestDataSetLogOdds logOdds("logOdds", YAML::Load("{observables: [{observable: x, range: [100, 200]}]}"));
    EXPECT_THROW(logOdds.ObtainParameters(dataSet, nullptr), std::runtime_error);
}

// ---------------------------------------------------------------------------
// TRestDataSetSignalSelection
// ---------------------------------------------------------------------------

TEST(DataSetSignalSelection, UpperQuantile) {
    // x = 1..100: the 75% lowest values are those up to 75
    std::vector<double> x;
    for (int i = 1; i <= 100; i++) x.push_back(i);
    const std::string path = WriteDataSet(TestDirectory() / "Dataset.root", {{"x", x}});
    TRestDataSet dataSet(path);

    TRestDataSetSignalSelection selection(
        "selection", YAML::Load("{class: TRestDataSetSignalSelection, verbose: warning, observable: x, "
                                "quantiles: [0, 0.75]}"));
    selection.ObtainParameters(dataSet, nullptr);
    EXPECT_TRUE(std::isinf(selection.fRange.first));
    EXPECT_LT(selection.fRange.first, 0);
    EXPECT_DOUBLE_EQ(selection.fRange.second, 75);
    EXPECT_DOUBLE_EQ(selection.fEfficiency, 0.75);

    // The entries in the range are kept
    selection.Apply(dataSet);
    EXPECT_EQ(*dataSet.GetDataFrame().Count(), 75u);
    for (double value : Values(dataSet, "x")) EXPECT_LE(value, 75);
}

TEST(DataSetSignalSelection, CutsAppliedToReferenceAndDataSet) {
    // x = 1..100, odd = 1 for the odd values: the cut keeps 1, 3... 99, whose 50% lowest are those up to 49
    std::vector<double> x, odd;
    for (int i = 1; i <= 100; i++) {
        x.push_back(i);
        odd.push_back(i % 2);
    }
    const fs::path directory = TestDirectory();
    const std::string path = WriteDataSet(directory / "Dataset.root", {{"x", x}, {"odd", odd}});
    TRestDataSet dataSet(path);
    const std::string cut = "odd: {class: TRestCut, conditions: {o: \"odd > 0.5\"}}";
    TRestManager manager("manager", YAML::Load("{class: TRestManager, " + cut + "}"));

    TRestDataSetSignalSelection selection(
        "selection", YAML::Load("{verbose: warning, observable: x, quantiles: [0, 0.5], cuts: [odd]}"));
    selection.ObtainParameters(dataSet, &manager);
    EXPECT_DOUBLE_EQ(selection.fRange.second, 49);
    EXPECT_DOUBLE_EQ(selection.fEfficiency, 0.5);

    // The entries kept pass the cut too: the odd values up to 49 (not the even ones below 49)
    selection.Apply(dataSet);
    EXPECT_EQ(*dataSet.GetDataFrame().Count(), 25u);
    for (double value : Values(dataSet, "odd")) EXPECT_EQ(value, 1);

    // Another dataset with the same reference: selected by the range alone (1 to 49), or with the cuts too
    // with applyCuts (the odd values up to 49)
    const std::string other = WriteDataSet(directory / "Other.root", {{"x", x}, {"odd", odd}});
    for (const bool applyCuts : {false, true}) {
        TRestDataSet dataSetOther(other);
        YAML::Node config = YAML::Load("{verbose: warning, observable: x, quantiles: [0, 0.5], cuts: [odd]}");
        config["referenceFileName"] = path;
        config["applyCuts"] = applyCuts;
        TRestDataSetSignalSelection withReference("selection", config);
        withReference.ObtainParameters(dataSetOther, &manager);
        EXPECT_DOUBLE_EQ(withReference.fRange.second, 49);
        withReference.Apply(dataSetOther);
        EXPECT_EQ(*dataSetOther.GetDataFrame().Count(), applyCuts ? 25u : 49u);
    }
}

TEST(DataSetSignalSelection, NaNNeverSelected) {
    // x = 1..100 with the first 10 NaN (e.g. scores of TRestDataSetTMVA out of its ranges): never selected,
    // they count as entries of the reference out of the range, on the side cut away
    std::vector<double> x;
    for (int i = 1; i <= 100; i++) x.push_back(i <= 10 ? std::numeric_limits<double>::quiet_NaN() : i);
    const std::string path = WriteDataSet(TestDirectory() / "Dataset.root", {{"x", x}});
    // [0.2, 1]: the 80 highest of 100, 21 to 100; [0, 0.8]: the 80 lowest, 11 to 90
    for (const auto& [quantiles, low, high] :
         {std::tuple<std::string, double, double>{"[0.2, 1]", 21, 100}, {"[0, 0.8]", 11, 90}}) {
        TRestDataSet dataSet(path);
        TRestDataSetSignalSelection selection(
            "selection", YAML::Load("{verbose: warning, observable: x, quantiles: " + quantiles + "}"));
        selection.ObtainParameters(dataSet, nullptr);
        EXPECT_DOUBLE_EQ(selection.fEfficiency, 0.8) << quantiles;
        selection.Apply(dataSet);
        const auto kept = Values(dataSet, "x");
        EXPECT_EQ(kept.size(), 80u) << quantiles;
        for (double value : kept) {
            EXPECT_GE(value, low) << quantiles;
            EXPECT_LE(value, high) << quantiles;
        }
    }
}

TEST(DataSetSignalSelection, SelectionCuts) {
    // x = 1..100, pass = 0 for the even values up to 20 (10 entries): the selection cut is part of the
    // selection, those entries count in the reference as out of the range; [0, 0.8]: the 80 lowest of the
    // 90 passing, 1, 3... 19 and 21 to 90, an efficiency of 0.8 of all the reference
    std::vector<double> x, pass;
    for (int i = 1; i <= 100; i++) {
        x.push_back(i);
        pass.push_back(i <= 20 && i % 2 == 0 ? 0 : 1);
    }
    const fs::path directory = TestDirectory();
    const std::string path = WriteDataSet(directory / "Dataset.root", {{"x", x}, {"pass", pass}});
    const std::string other = WriteDataSet(directory / "Other.root", {{"x", x}, {"pass", pass}});
    const std::string cut = "passing: {class: TRestCut, conditions: {p: \"pass > 0.5\"}}";
    TRestManager manager("manager", YAML::Load("{class: TRestManager, " + cut + "}"));

    // The reference itself and another dataset (the selection cut applied without applyCuts)
    for (const bool ownReference : {true, false}) {
        TRestDataSet dataSet(ownReference ? path : other);
        YAML::Node config =
            YAML::Load("{verbose: warning, observable: x, quantiles: [0, 0.8], selectionCuts: [passing]}");
        if (!ownReference) config["referenceFileName"] = path;
        TRestDataSetSignalSelection selection("selection", config);
        selection.ObtainParameters(dataSet, &manager);
        EXPECT_DOUBLE_EQ(selection.fRange.second, 90);
        EXPECT_DOUBLE_EQ(selection.fEfficiency, 0.8);
        selection.Apply(dataSet);
        EXPECT_EQ(*dataSet.GetDataFrame().Count(), 80u);
        for (double value : Values(dataSet, "pass")) EXPECT_EQ(value, 1);
    }

    // A selection cut not in the manager
    TRestDataSet dataSet(path);
    const std::string missingCut =
        "{verbose: warning, observable: x, quantiles: [0, 0.8], selectionCuts: [absent]}";
    TRestDataSetSignalSelection missing("selection", YAML::Load(missingCut));
    EXPECT_THROW(missing.ObtainParameters(dataSet, &manager), std::runtime_error);
}

TEST(DataSetSignalSelection, RangePerFold) {
    // eventID = 0..199 (the entry), x = eventID / 2 for the even events and 1000 + eventID / 2 for the odd
    // ones (e.g. the scores of two methods of TRestDataSetTMVA with different scales): with one range the
    // 80% highest are 40 to 99 and the odd ones (60% and 100% of each fold), with folds: 2 the 80% highest of
    // each fold, from 20 and from 1020
    std::vector<double> x;
    for (int i = 0; i < 200; i++) x.push_back(i / 2 + (i % 2 == 1 ? 1000 : 0));
    const std::string path = WriteDataSet(TestDirectory() / "Dataset.root", {{"x", x}});

    TRestDataSet single(path);
    TRestDataSetSignalSelection one("selection",
                                    YAML::Load("{verbose: warning, observable: x, quantiles: [0.2, 1]}"));
    one.ObtainParameters(single, nullptr);
    EXPECT_DOUBLE_EQ(one.fRange.first, 40);
    EXPECT_TRUE(one.fRanges.empty());

    TRestDataSet dataSet(path);
    TRestDataSetSignalSelection selection(
        "selection", YAML::Load("{verbose: warning, observable: x, quantiles: [0.2, 1], folds: 2}"));
    selection.ObtainParameters(dataSet, nullptr);
    ASSERT_EQ(selection.fRanges.size(), 2u);
    EXPECT_DOUBLE_EQ(selection.fRanges[0].first, 20);
    EXPECT_DOUBLE_EQ(selection.fRanges[1].first, 1020);
    EXPECT_TRUE(std::isinf(selection.fRanges[1].second));
    EXPECT_EQ(selection.fEfficiencies, (std::vector<double>{0.8, 0.8}));
    EXPECT_DOUBLE_EQ(selection.fEfficiency, 0.8);
    EXPECT_DOUBLE_EQ(selection.fRange.first, 20);  // the lowest min of the folds

    // Each entry selected with the range of its fold: 80 of each fold
    selection.Apply(dataSet);
    const auto kept = Values(dataSet, "x");
    ASSERT_EQ(kept.size(), 160u);
    EXPECT_EQ(std::count_if(kept.begin(), kept.end(), [](double v) { return v >= 1000; }), 80);
    for (double value : kept) EXPECT_TRUE(value >= 1020 || (value >= 20 && value < 1000)) << value;

    // The ranges read back from the configuration written (a reference processed by it)
    TRestDataSetSignalSelection stored("selection", YAML::Clone(selection.GetYAMLNode()));
    ASSERT_EQ(stored.fRanges.size(), 2u);
    EXPECT_DOUBLE_EQ(stored.fRanges[1].first, 1020);

    // Errors: folds < 1, folds without foldColumn, an empty fold
    const std::string noFolds = "{observable: x, folds: 0}";
    EXPECT_THROW(TRestDataSetSignalSelection("s", YAML::Load(noFolds)), std::runtime_error);
    const std::string noColumn = "{observable: x, folds: 2, foldColumn: \"\"}";
    EXPECT_THROW(TRestDataSetSignalSelection("s", YAML::Load(noColumn)), std::runtime_error);
    TRestDataSet again(path);
    TRestDataSetSignalSelection empty("selection",
                                      YAML::Load("{verbose: warning, observable: x, folds: 300}"));
    EXPECT_THROW(empty.ObtainParameters(again, nullptr), std::runtime_error);
}

TEST(DataSetSignalSelection, QuantileIntervalOfAnIntegerColumn) {
    // eventID (an int column) = 0..99: from the value at 25% (25) to the value at 75% (74)
    std::vector<double> x(100, 1);
    const std::string path = WriteDataSet(TestDirectory() / "Dataset.root", {{"x", x}});
    TRestDataSet dataSet(path);

    TRestDataSetSignalSelection selection(
        "selection", YAML::Load("{verbose: warning, observable: eventID, quantiles: [0.25, 0.75]}"));
    selection.ObtainParameters(dataSet, nullptr);
    EXPECT_DOUBLE_EQ(selection.fRange.first, 25);
    EXPECT_DOUBLE_EQ(selection.fRange.second, 74);
    EXPECT_DOUBLE_EQ(selection.fEfficiency, 0.5);

    selection.Apply(dataSet);
    EXPECT_EQ(*dataSet.GetDataFrame().Count(), 50u);
}

TEST(DataSetSignalSelection, InvalidConfiguration) {
    EXPECT_THROW(TRestDataSetSignalSelection("selection", YAML::Load("{quantiles: [0, 0.5]}")),
                 std::runtime_error);
    EXPECT_THROW(
        TRestDataSetSignalSelection("selection", YAML::Load("{observable: x, quantiles: [0.5, 0.5]}")),
        std::runtime_error);
    EXPECT_THROW(TRestDataSetSignalSelection("selection", YAML::Load("{observable: x, quantiles: [0, 1.5]}")),
                 std::runtime_error);
    EXPECT_THROW(
        TRestDataSetSignalSelection("selection", YAML::Load("{observable: x, quantiles: [-0.1, 1]}")),
        std::runtime_error);
}

// ---------------------------------------------------------------------------
// TRestDataSetTMVA
// ---------------------------------------------------------------------------

TEST(DataSetTMVA, BoostedDecisionTree) {
    const fs::path directory = TestDirectory();
    const std::string signalPath =
        WriteDataSet(directory / "Dataset_Signal.root", GaussianSample(1, 400, 11));
    const std::string backgroundPath =
        WriteDataSet(directory / "Dataset_Background.root", GaussianSample(-1, 400, 12));

    YAML::Node config = YAML::Load(R"(
class: TRestDataSetTMVA
verbose: warning
observables: [x, y]
method: BDT
options: "!H:!V:NTrees=20:MaxDepth=2"
)");
    config["backgroundFileName"] = backgroundPath;
    TRestDataSetTMVA tmva("tmva", config);

    TRestDataSet signal(signalPath);
    tmva.ObtainParameters(signal, nullptr);

    // Gaussians 2 sigma apart along the diagonal: area under the ROC curve about 0.98
    EXPECT_GT(tmva.fROCIntegral, 0.9);
    EXPECT_LE(tmva.fROCIntegral, 1);
    EXPECT_GT(tmva.fSeparation, 0.3);
    ASSERT_EQ(tmva.fWeights.size(), 1u);
    EXPECT_FALSE(tmva.fWeights[0].empty());
    ASSERT_EQ(tmva.fVariableSeparation.size(), 2u);
    for (double separation : tmva.fVariableSeparation) EXPECT_GT(separation, 0.1);
    // The importance of each observable, of the trained trees (finite, its sum 1; it was NaN when taken from
    // the method read again from its weight file)
    ASSERT_EQ(tmva.fVariableImportance.size(), 2u);
    double importanceSum = 0;
    for (double importance : tmva.fVariableImportance) {
        EXPECT_TRUE(std::isfinite(importance));
        EXPECT_GT(importance, 0);
        importanceSum += importance;
    }
    EXPECT_NEAR(importanceSum, 1, 1e-9);
    EXPECT_GE(tmva.fKSSignal, 0);
    EXPECT_GE(tmva.fKSBackground, 0);

    // The score column, higher for the signal
    EXPECT_EQ(tmva.GetColumn(), "tmva_score");
    tmva.Apply(signal);
    EXPECT_TRUE(HasColumn(signal, "tmva_score"));
    TRestDataSet background(backgroundPath);
    tmva.Apply(background);
    const auto signalScores = Values(signal, "tmva_score");
    const auto backgroundScores = Values(background, "tmva_score");
    ASSERT_EQ(signalScores.size(), 400u);
    ASSERT_EQ(backgroundScores.size(), 400u);
    double signalMean = 0, backgroundMean = 0;
    for (double score : signalScores) signalMean += score / signalScores.size();
    for (double score : backgroundScores) backgroundMean += score / backgroundScores.size();
    EXPECT_GT(signalMean, backgroundMean);
}

TEST(DataSetTMVA, SameTrainingInAnyOrderOfTheEntries) {
    // The same entries (eventID and values) written in the opposite order: the entries are given to TMVA
    // in the order of their keys, so the random split and the training are the same (the order of Take
    // changes between runs with implicit multithreading)
    const fs::path directory = TestDirectory();
    auto signalSample = GaussianSample(1, 400, 11);
    const std::string signalPath = WriteDataSet(directory / "Dataset_Signal.root", signalSample);
    std::vector<int> reversedIDs(400);
    for (int i = 0; i < 400; i++) reversedIDs[i] = 399 - i;
    for (auto& column : signalSample) std::reverse(column.values.begin(), column.values.end());
    const std::string reversedPath =
        WriteDataSet(directory / "Dataset_Reversed.root", signalSample, 1, reversedIDs);
    const std::string backgroundPath =
        WriteDataSet(directory / "Dataset_Background.root", GaussianSample(-1, 400, 12));

    YAML::Node config = YAML::Load(R"(
class: TRestDataSetTMVA
verbose: warning
observables: [x, y]
method: BDT
options: "!H:!V:NTrees=20:MaxDepth=2"
)");
    config["backgroundFileName"] = backgroundPath;
    TRestDataSetTMVA tmva("tmva", config), reversedTmva("tmva", config);
    TRestDataSet signal(signalPath), reversed(reversedPath);
    tmva.ObtainParameters(signal, nullptr);
    reversedTmva.ObtainParameters(reversed, nullptr);
    EXPECT_EQ(tmva.fROCIntegral, reversedTmva.fROCIntegral);
    EXPECT_EQ(tmva.fSeparation, reversedTmva.fSeparation);

    // The same scores of the background
    TRestDataSet background(backgroundPath), otherBackground(backgroundPath);
    tmva.Apply(background);
    reversedTmva.Apply(otherBackground);
    EXPECT_EQ(Values(background, "tmva_score"), Values(otherBackground, "tmva_score"));
}

TEST(DataSetTMVA, ReproducibleAndStored) {
    const fs::path directory = TestDirectory();
    const std::string signalPath =
        WriteDataSet(directory / "Dataset_Signal.root", GaussianSample(1, 400, 31));
    const std::string backgroundPath =
        WriteDataSet(directory / "Dataset_Background.root", GaussianSample(-1, 400, 32));
    YAML::Node config = YAML::Load(R"(
class: TRestDataSetTMVA
verbose: warning
observables: [x, y]
method: BDT
options: "!H:!V:NTrees=20:MaxDepth=2"
)");
    config["backgroundFileName"] = backgroundPath;

    // Two trainings on the same datasets: the same results and the same scores
    TRestDataSetTMVA first("tmva", config), second("tmva", config);
    {
        TRestDataSet signal(signalPath);
        first.ObtainParameters(signal, nullptr);
    }
    {
        TRestDataSet signal(signalPath);
        second.ObtainParameters(signal, nullptr);
    }
    EXPECT_EQ(first.fROCIntegral, second.fROCIntegral);
    EXPECT_EQ(first.fSeparation, second.fSeparation);
    EXPECT_EQ(first.fVariableImportance, second.fVariableImportance);
    TRestDataSet firstScores(backgroundPath), secondScores(backgroundPath);
    first.Apply(firstScores);
    second.Apply(secondScores);
    const auto scores = Values(firstScores, "tmva_score");
    EXPECT_EQ(scores, Values(secondScores, "tmva_score"));

    // Stored in the dataset (as processed by it) and read back: the same weights and scores, not trained
    first.UpdateFile(signalPath);
    TRestDataSetTMVA stored("tmva", config);
    {
        TRestDataSet signal(signalPath);
        stored.ObtainParameters(signal, nullptr);
    }
    EXPECT_EQ(stored.fWeights, first.fWeights);
    EXPECT_EQ(stored.fROCIntegral, first.fROCIntegral);
    EXPECT_TRUE(SameFile(stored.fParametersFileName, signalPath)) << stored.fParametersFileName;
    TRestDataSet storedScores(backgroundPath);
    stored.Apply(storedScores);
    EXPECT_EQ(Values(storedScores, "tmva_score"), scores);
    // Loaded from the file
    TRestDataSetTMVA loaded;
    loaded.ReadFromFile(signalPath, "tmva");
    EXPECT_EQ(loaded.fWeights, first.fWeights);
    EXPECT_EQ(loaded.fObservables, first.fObservables);
}

TEST(DataSetTMVA, NotFiniteValues) {
    // The first entry of each sample with x NaN (as the first entry of TRestDataSetTardis): left out of the
    // training, its score NaN
    const fs::path directory = TestDirectory();
    auto signalColumns = GaussianSample(1, 400, 21);
    auto backgroundColumns = GaussianSample(-1, 400, 22);
    signalColumns[0].values[0] = std::numeric_limits<double>::quiet_NaN();
    backgroundColumns[0].values[0] = std::numeric_limits<double>::quiet_NaN();
    const std::string signalPath = WriteDataSet(directory / "Dataset_SignalNaN.root", signalColumns);
    const std::string backgroundPath =
        WriteDataSet(directory / "Dataset_BackgroundNaN.root", backgroundColumns);

    YAML::Node config = YAML::Load(R"(
class: TRestDataSetTMVA
verbose: warning
observables: [x, y]
method: BDT
options: "!H:!V:NTrees=20:MaxDepth=2"
)");
    config["backgroundFileName"] = backgroundPath;
    TRestDataSetTMVA tmva("tmva", config);
    TRestDataSet signal(signalPath);
    tmva.ObtainParameters(signal, nullptr);
    EXPECT_GT(tmva.fROCIntegral, 0.9);
    for (double separation : tmva.fVariableSeparation) EXPECT_TRUE(std::isfinite(separation));
    for (double importance : tmva.fVariableImportance) EXPECT_TRUE(std::isfinite(importance));

    tmva.Apply(signal);
    const auto scores = Values(signal, "tmva_score");
    ASSERT_EQ(scores.size(), 400u);
    EXPECT_TRUE(std::isnan(scores[0]));
    EXPECT_EQ(std::count_if(scores.begin(), scores.end(), [](double s) { return std::isfinite(s); }), 399);
}

TEST(DataSetTMVA, Ranges) {
    // x limited to [-10, 1.5): the entries with x >= 1.5 left out of the training, their score NaN
    const fs::path directory = TestDirectory();
    const std::string signalPath =
        WriteDataSet(directory / "Dataset_SignalRanges.root", GaussianSample(1, 400, 31));
    const std::string backgroundPath =
        WriteDataSet(directory / "Dataset_BackgroundRanges.root", GaussianSample(-1, 400, 32));

    YAML::Node config = YAML::Load(R"(
class: TRestDataSetTMVA
verbose: warning
observables: [x, y]
ranges:
  x: [-10, 1.5]
method: BDT
options: "!H:!V:NTrees=20:MaxDepth=2"
)");
    config["backgroundFileName"] = backgroundPath;
    TRestDataSetTMVA tmva("tmva", config);
    const auto ranges = tmva.GetObservableRanges();
    ASSERT_EQ(ranges.size(), 2u);
    EXPECT_DOUBLE_EQ(ranges[0].second, 1.5);
    EXPECT_TRUE(std::isinf(ranges[1].second));

    TRestDataSet signal(signalPath);
    tmva.ObtainParameters(signal, nullptr);
    EXPECT_GT(tmva.fROCIntegral, 0.8);
    tmva.Apply(signal);
    const auto x = Values(signal, "x");
    const auto scores = Values(signal, "tmva_score");
    ASSERT_EQ(scores.size(), x.size());
    size_t outOfRange = 0;
    for (size_t i = 0; i < x.size(); i++) {
        const bool out = x[i] < -10 || x[i] >= 1.5;
        outOfRange += out;
        EXPECT_EQ(std::isnan(scores[i]), out) << "x = " << x[i];
    }
    // About 31 % of a gaussian of mean 1 and sigma 1 above 1.5
    EXPECT_GT(outOfRange, 80u);
    EXPECT_LT(outOfRange, 170u);
}

TEST(DataSetTMVA, Folds) {
    // Two folds of eventID (0..399): the method of fold 0 trained with the odd entries scores the even
    // ones, that of fold 1 trained with the even entries the odd ones
    const fs::path directory = TestDirectory();
    const std::string signalPath =
        WriteDataSet(directory / "Dataset_SignalFolds.root", GaussianSample(1, 400, 41));
    const std::string backgroundPath =
        WriteDataSet(directory / "Dataset_BackgroundFolds.root", GaussianSample(-1, 400, 42));

    YAML::Node config = YAML::Load(R"(
class: TRestDataSetTMVA
verbose: warning
observables: [x, y]
method: BDT
options: "!H:!V:NTrees=20:MaxDepth=2"
folds: 2
)");
    config["backgroundFileName"] = backgroundPath;
    TRestDataSetTMVA tmva("tmva", config);
    EXPECT_EQ(tmva.fFoldColumn, "eventID");
    TRestDataSet signal(signalPath);
    tmva.ObtainParameters(signal, nullptr);
    ASSERT_EQ(tmva.fWeights.size(), 2u);
    EXPECT_NE(tmva.fWeights[0], tmva.fWeights[1]);
    // The test samples of both folds together: all the entries, each scored by the method that did not see it
    EXPECT_GT(tmva.fROCIntegral, 0.9);
    EXPECT_LE(tmva.fROCIntegral, 1);
    ASSERT_EQ(tmva.fVariableImportance.size(), 2u);
    double importanceSum = 0;
    for (double importance : tmva.fVariableImportance) importanceSum += importance;
    EXPECT_NEAR(importanceSum, 1, 1e-9);

    tmva.Apply(signal);
    const auto scores = Values(signal, "tmva_score");
    ASSERT_EQ(scores.size(), 400u);

    // Each fold scored by its own method: the same scores as a single method with its weights
    for (int fold = 0; fold < 2; fold++) {
        YAML::Node single = YAML::Clone(config);
        single.remove("folds");
        TRestDataSetTMVA method("tmva", single);
        method.fWeights = {tmva.fWeights[fold]};
        TRestDataSet dataSet(signalPath);
        method.Apply(dataSet);
        const auto foldScores = Values(dataSet, "tmva_score");
        ASSERT_EQ(foldScores.size(), 400u);
        for (size_t entry = fold; entry < scores.size(); entry += 2)
            EXPECT_DOUBLE_EQ(scores[entry], foldScores[entry]) << "eventID " << entry;
    }
}

TEST(DataSetTMVA, InvalidConfiguration) {
    EXPECT_THROW(TRestDataSetTMVA("tmva", YAML::Load("{backgroundFileName: b.root}")), std::runtime_error);
    EXPECT_THROW(TRestDataSetTMVA("tmva", YAML::Load("{observables: [x]}")), std::runtime_error);
    // A range of an observable not in observables, or with min >= max
    EXPECT_THROW(TRestDataSetTMVA("tmva", YAML::Load("{observables: [x], backgroundFileName: b.root, "
                                                     "ranges: {y: [0, 1]}}")),
                 std::runtime_error);
    EXPECT_THROW(TRestDataSetTMVA("tmva", YAML::Load("{observables: [x], backgroundFileName: b.root, "
                                                     "ranges: {x: [1, 1]}}")),
                 std::runtime_error);
    // No fold, or folds without a column
    EXPECT_THROW(TRestDataSetTMVA("tmva", YAML::Load("{observables: [x], backgroundFileName: b.root, "
                                                     "folds: 0}")),
                 std::runtime_error);
    EXPECT_THROW(TRestDataSetTMVA("tmva", YAML::Load("{observables: [x], backgroundFileName: b.root, "
                                                     "folds: 2, foldColumn: ''}")),
                 std::runtime_error);

    // Apply without training
    TRestDataSetTMVA tmva("tmva", YAML::Load("{observables: [x], backgroundFileName: b.root}"));
    const std::string path = WriteDataSet(TestDirectory() / "Dataset.root", {{"x", {1, 2}}});
    TRestDataSet dataSet(path);
    EXPECT_THROW(tmva.Apply(dataSet), std::runtime_error);
    // Weights of one method for two folds
    TRestDataSetTMVA folds("tmva", YAML::Load("{observables: [x], backgroundFileName: b.root, folds: 2}"));
    folds.fWeights = {"<MethodSetup/>"};
    EXPECT_THROW(folds.Apply(dataSet), std::runtime_error);
}

// ---------------------------------------------------------------------------
// TRestDataSetTimeCorrection
// ---------------------------------------------------------------------------

namespace {
const char* kTimeCorrectionConfig = R"(
class: TRestDataSetTimeCorrection
verbose: warning
observable: energy
entriesPerBlock: 2000
range: [3000, 7000]
)";

/// Position of the line of the drift dataset at a time: 5000 falling linearly by 10 % in 10 h
double LinePosition(double time) { return 5000 * (1 - 0.1 * time / 36000); }

/// A line drifting in time (LinePosition, relative width 2 %), the entries uniform in 10 h and not ordered
/// in time (the process orders them); a fraction `contamination` of them in a second line 9 % lower
std::string WriteDriftDataSet(const fs::path& directory, int entries, double contamination = 0) {
    TRandom3 random(17);
    std::vector<double> times, energies;
    for (int i = 0; i < entries; i++) {
        const double time = random.Uniform(0, 36000);
        times.push_back(time);
        double position = LinePosition(time);
        if (contamination > 0 && random.Rndm() < contamination) position *= 0.91;
        energies.push_back(random.Gaus(position, 0.02 * position));
    }
    const std::string name = contamination > 0 ? "Dataset_Contaminated.root" : "Dataset_Drift.root";
    return WriteDataSet(directory / name, {{"timeSeconds", times}, {"energy", energies}});
}

/// Entries ordered in time (one every timeStep seconds): a line at 5000 in the first 2000, all at the upper
/// edge of the range in the next 2000 (a block without a valid position), a line at 5400 in the rest
std::string WriteRejectedBlockDataSet(const fs::path& path, int entries, double timeStep = 1) {
    TRandom3 random(23);
    std::vector<double> times, energies;
    for (int i = 0; i < entries; i++) {
        times.push_back(i * timeStep);
        if (i < 2000) {
            energies.push_back(random.Gaus(5000, 100));
        } else if (i < 4000) {
            energies.push_back(6999.9);
        } else {
            energies.push_back(random.Gaus(5400, 100));
        }
    }
    return WriteDataSet(path, {{"timeSeconds", times}, {"energy", energies}});
}
}  // namespace

TEST(DataSetTimeCorrection, CorrectsEachBlock) {
    const std::string path = WriteDriftDataSet(TestDirectory(), 10000);
    TRestDataSet dataSet(path);

    TRestDataSetTimeCorrection correction("timeCorr", YAML::Load(kTimeCorrectionConfig));
    // Without referenceFileName the reference is the dataset processed
    correction.ObtainParameters(dataSet, nullptr);
    EXPECT_TRUE(SameFile(correction.fReferenceUsed, path)) << correction.fReferenceUsed;

    ASSERT_EQ(correction.fPositions.size(), 5u);
    ASSERT_EQ(correction.fBlockStarts.size(), 5u);
    EXPECT_TRUE(correction.fRejectedBlocks.empty());
    EXPECT_TRUE(std::is_sorted(correction.fBlockStarts.begin(), correction.fBlockStarts.end()));
    for (size_t k = 0; k < 5; k++) {
        EXPECT_EQ(correction.fBlockEntries[k], 2000);
        // The line at the mean time of the block (error about 2.4)
        EXPECT_NEAR(correction.fPositions[k], LinePosition(correction.fBlockTimes[k]), 10) << k;
        EXPECT_LT(correction.fPositionErrors[k], 5) << k;
        ASSERT_NE(correction.GetSpectrum(k), nullptr);
        EXPECT_EQ(correction.GetSpectrum(k)->GetEntries(), 2000);
    }
    EXPECT_EQ(correction.fReferencePosition, correction.fPositions.front());
    ASSERT_NE(correction.GetDrift(), nullptr);
    EXPECT_EQ(correction.GetDrift()->GetN(), 5);

    // An event belongs to the last block started before it
    const auto& starts = correction.fBlockStarts;
    EXPECT_EQ(TRestDataSetTimeCorrection::BlockIndex(starts, starts.front() - 1), 0u);
    EXPECT_EQ(TRestDataSetTimeCorrection::BlockIndex(starts, starts[2]), 2u);
    EXPECT_EQ(TRestDataSetTimeCorrection::BlockIndex(starts, 1e9), 4u);

    correction.Apply(dataSet);
    EXPECT_EQ(correction.GetCorrectedColumn(), "timeCorr_Energy");
    EXPECT_EQ(correction.GetFactorColumn(), "timeCorr_Factor");
    const auto times = Values(dataSet, "timeSeconds");
    const auto energies = Values(dataSet, "energy");
    const auto factors = Values(dataSet, "timeCorr_Factor");
    const auto corrected = Values(dataSet, "timeCorr_Energy");
    ASSERT_EQ(corrected.size(), energies.size());
    for (size_t i = 0; i < corrected.size(); i++) {
        const size_t block = TRestDataSetTimeCorrection::BlockIndex(starts, times[i]);
        EXPECT_DOUBLE_EQ(factors[i], correction.fReferencePosition / correction.fPositions[block]);
        EXPECT_DOUBLE_EQ(corrected[i], energies[i] * factors[i]);
    }
    // The last block corrected to the scale of the first one
    const double last = *dataSet.GetDataFrame()
                             .Filter([&starts](double t) { return t >= starts.back(); }, {"timeSeconds"})
                             .Mean<double>("timeCorr_Energy");
    EXPECT_NEAR(last, correction.fReferencePosition, 10);

    // The median gives the same positions within their errors
    YAML::Node config = YAML::Load(kTimeCorrectionConfig);
    config["peakEstimator"] = "median";
    TRestDataSetTimeCorrection median("median", config);
    median.ObtainParameters(dataSet, nullptr);
    ASSERT_EQ(median.fPositions.size(), 5u);
    for (size_t k = 0; k < 5; k++) EXPECT_NEAR(median.fPositions[k], correction.fPositions[k], 10) << k;

    // Linear interpolation between the mean times of the blocks, constant out of them
    const std::vector<double> blockTimes = {10, 20, 40}, positions = {100, 80, 90};
    EXPECT_DOUBLE_EQ(TRestDataSetTimeCorrection::InterpolatePosition(blockTimes, positions, 0), 100);
    EXPECT_DOUBLE_EQ(TRestDataSetTimeCorrection::InterpolatePosition(blockTimes, positions, 15), 90);
    EXPECT_DOUBLE_EQ(TRestDataSetTimeCorrection::InterpolatePosition(blockTimes, positions, 20), 80);
    EXPECT_DOUBLE_EQ(TRestDataSetTimeCorrection::InterpolatePosition(blockTimes, positions, 35), 87.5);
    EXPECT_DOUBLE_EQ(TRestDataSetTimeCorrection::InterpolatePosition(blockTimes, positions, 50), 90);
    EXPECT_TRUE(std::isnan(TRestDataSetTimeCorrection::InterpolatePosition({}, {}, 0)));

    config = YAML::Load(kTimeCorrectionConfig);
    config["interpolation"] = "linear";
    TRestDataSetTimeCorrection linear("linear", config);
    linear.ObtainParameters(dataSet, nullptr);
    linear.Apply(dataSet);
    const auto linearFactors = Values(dataSet, "linear_Factor");
    ASSERT_EQ(linearFactors.size(), times.size());
    // The error of the factor of each entry (the ideal one: the line at its time to that of the first block),
    // with the factor of its block and interpolated: the steps of the blocks (+-1 % in 2 h) removed but at
    // the ends (before the first mean time and after the last one, constant)
    double sumNone = 0, sumLinear = 0;
    for (size_t i = 0; i < times.size(); i++) {
        EXPECT_DOUBLE_EQ(linearFactors[i],
                         linear.fReferencePosition / TRestDataSetTimeCorrection::InterpolatePosition(
                                                         linear.fBlockTimes, linear.fPositions, times[i]));
        const double ideal = LinePosition(correction.fBlockTimes[0]) / LinePosition(times[i]);
        sumNone += std::pow(factors[i] / ideal - 1, 2);
        sumLinear += std::pow(linearFactors[i] / ideal - 1, 2);
    }
    const double rmsNone = std::sqrt(sumNone / times.size()), rmsLinear = std::sqrt(sumLinear / times.size());
    EXPECT_GT(rmsNone, 0.004);
    EXPECT_LT(rmsLinear, 0.7 * rmsNone) << rmsNone;
}

TEST(DataSetTimeCorrection, FitWindowFollowsTheLine) {
    // 20 % of the entries in a line 9 % lower (as the Rn222 alphas under the line of Po218), a wide range
    const std::string path = WriteDriftDataSet(TestDirectory(), 10000, 0.2);
    TRestDataSet dataSet(path);
    YAML::Node config = YAML::Load(kTimeCorrectionConfig);
    config["range"] = YAML::Load("[1000, 9000]");
    config["nBins"] = 400;
    TRestDataSetTimeCorrection whole("whole", config);
    whole.ObtainParameters(dataSet, nullptr);
    config["fitWindow"] = 1.5;
    TRestDataSetTimeCorrection window("window", config);
    window.ObtainParameters(dataSet, nullptr);

    ASSERT_EQ(whole.fPositions.size(), 5u);
    ASSERT_EQ(window.fPositions.size(), 5u);
    EXPECT_TRUE(window.fRejectedBlocks.empty());
    double bias = 0;
    for (size_t k = 0; k < 5; k++) {
        // The window on the main line (about 0.2 % from it)
        const double expected = LinePosition(window.fBlockTimes[k]);
        EXPECT_NEAR(window.fPositions[k], expected, 0.005 * expected) << k;
        bias += whole.fPositions[k] / LinePosition(whole.fBlockTimes[k]) - 1;
    }
    // The whole range pulled towards the second line (about 2 %)
    EXPECT_LT(bias / 5, -0.005);
    // The fit in the window kept in the spectrum
    const TF1* fit = window.GetSpectrum(0)->GetFunction("g0");
    ASSERT_NE(fit, nullptr);
    EXPECT_GT(fit->GetXmin(), 1000);
    EXPECT_LT(fit->GetXmax(), 9000);
}

TEST(DataSetTimeCorrection, BlocksAndRejectedBlocks) {
    const fs::path directory = TestDirectory();
    {
        // 5000 entries: the last 1000 (half of entriesPerBlock) a block of their own
        const std::string path = WriteRejectedBlockDataSet(directory / "Dataset_5000.root", 5000);
        TRestDataSetTimeCorrection correction("timeCorr", YAML::Load(kTimeCorrectionConfig));
        {
            TRestDataSet dataSet(path);
            correction.ObtainParameters(dataSet, nullptr);
        }
        EXPECT_EQ(correction.fBlockEntries, (std::vector<int>{2000, 2000, 1000}));
        EXPECT_EQ(correction.fBlockStarts, (std::vector<double>{0, 2000, 4000}));
        // The block at the edge of the range interpolated in time between its neighbours
        EXPECT_EQ(correction.fRejectedBlocks, std::vector<int>{1});
        ASSERT_EQ(correction.fRejectionReasons.size(), 1u);
        EXPECT_TRUE(std::isnan(correction.fPositionErrors[1]));
        const auto& t = correction.fBlockTimes;
        const auto& p = correction.fPositions;
        EXPECT_NEAR(p[0], 5000, 10);
        EXPECT_NEAR(p[2], 5400, 15);
        EXPECT_NEAR(p[1], p[0] + (t[1] - t[0]) / (t[2] - t[0]) * (p[2] - p[0]), 1e-9);

        // Stored and read: the parameters are not computed again
        correction.UpdateFile(path);
        TRestDataSet processed(path);
        TRestDataSetTimeCorrection again("timeCorr", YAML::Load(kTimeCorrectionConfig));
        again.ObtainParameters(processed, nullptr);
        EXPECT_EQ(again.fBlockStarts, correction.fBlockStarts);
        EXPECT_EQ(again.fRejectedBlocks, correction.fRejectedBlocks);
        ASSERT_EQ(again.fPositions.size(), 3u);
        for (size_t k = 0; k < 3; k++) EXPECT_NEAR(again.fPositions[k], p[k], 1e-6) << k;
        EXPECT_TRUE(std::isnan(again.fPositionErrors[1]));
        EXPECT_NE(again.GetSpectrum(2), nullptr);
        EXPECT_NE(again.GetDrift(), nullptr);
        TRestDataSetTimeCorrection loaded;
        loaded.ReadFromFile(path, "timeCorr");
        EXPECT_NEAR(loaded.fReferencePosition, correction.fReferencePosition, 1e-6);
        EXPECT_EQ(loaded.GetDrift()->GetN(), 2);
    }
    {
        // Every entry at the same time: nothing to interpolate, the position of a neighbour (not NaN)
        const std::string path = WriteRejectedBlockDataSet(directory / "Dataset_SameTime.root", 5000, 0);
        TRestDataSet dataSet(path);
        TRestDataSetTimeCorrection correction("timeCorr", YAML::Load(kTimeCorrectionConfig));
        correction.ObtainParameters(dataSet, nullptr);
        EXPECT_EQ(correction.fRejectedBlocks, std::vector<int>{1});
        ASSERT_EQ(correction.fPositions.size(), 3u);
        EXPECT_DOUBLE_EQ(correction.fPositions[1], correction.fPositions[0]);
    }
    {
        // 4500 entries: the last 500 join the last block
        const std::string path = WriteRejectedBlockDataSet(directory / "Dataset_4500.root", 4500);
        TRestDataSet dataSet(path);
        TRestDataSetTimeCorrection correction("timeCorr", YAML::Load(kTimeCorrectionConfig));
        correction.ObtainParameters(dataSet, nullptr);
        EXPECT_EQ(correction.fBlockEntries, (std::vector<int>{2000, 2500}));
    }
    {
        // Fewer entries than entriesPerBlock: a single block, no correction
        const std::string path = WriteRejectedBlockDataSet(directory / "Dataset_1000.root", 1000);
        TRestDataSet dataSet(path);
        TRestDataSetTimeCorrection correction("timeCorr", YAML::Load(kTimeCorrectionConfig));
        correction.ObtainParameters(dataSet, nullptr);
        EXPECT_EQ(correction.fBlockEntries, std::vector<int>{1000});
        correction.Apply(dataSet);
        for (const double factor : Values(dataSet, "timeCorr_Factor")) EXPECT_DOUBLE_EQ(factor, 1);
    }
    {
        // No block with a valid position
        std::vector<double> times(3000), energies(3000, 6999.9);
        std::iota(times.begin(), times.end(), 0);
        const std::string path =
            WriteDataSet(directory / "Dataset_Edge.root", {{"timeSeconds", times}, {"energy", energies}});
        TRestDataSet dataSet(path);
        TRestDataSetTimeCorrection correction("timeCorr", YAML::Load(kTimeCorrectionConfig));
        EXPECT_THROW(correction.ObtainParameters(dataSet, nullptr), std::runtime_error);
    }
}

TEST(DataSetTimeCorrection, InvalidConfiguration) {
    auto config = [](const std::string& key, const std::string& value) {
        YAML::Node node = YAML::Load(kTimeCorrectionConfig);
        node[key] = YAML::Load(value);
        return node;
    };
    EXPECT_THROW(TRestDataSetTimeCorrection("tc", config("observable", "\"\"")), std::runtime_error);
    EXPECT_THROW(TRestDataSetTimeCorrection("tc", config("timeObservable", "\"\"")), std::runtime_error);
    EXPECT_THROW(TRestDataSetTimeCorrection("tc", config("entriesPerBlock", "0")), std::runtime_error);
    EXPECT_THROW(TRestDataSetTimeCorrection("tc", config("nBins", "0")), std::runtime_error);
    EXPECT_THROW(TRestDataSetTimeCorrection("tc", config("range", "[7000, 3000]")), std::runtime_error);
    EXPECT_THROW(TRestDataSetTimeCorrection("tc", config("fitWindow", "-1")), std::runtime_error);
    EXPECT_THROW(TRestDataSetTimeCorrection("tc", YAML::Load("{observable: energy}")), std::runtime_error);
    EXPECT_THROW(TRestDataSetTimeCorrection("tc", config("peakEstimator", "mode")), std::invalid_argument);
    // The options normalised (any case)
    EXPECT_EQ(TRestDataSetTimeCorrection("tc", config("peakEstimator", "Median")).fPeakEstimator, "median");
    EXPECT_EQ(TRestDataSetTimeCorrection("tc", config("interpolation", "Linear")).fInterpolation, "linear");
    EXPECT_THROW(TRestDataSetTimeCorrection("tc", config("interpolation", "spline")), std::invalid_argument);
    // Without parameters it cannot be applied
    const std::string path = WriteDriftDataSet(TestDirectory(), 10);
    TRestDataSet dataSet(path);
    EXPECT_THROW(TRestDataSetTimeCorrection("tc", YAML::Load(kTimeCorrectionConfig)).Apply(dataSet),
                 std::runtime_error);
}

// ---------------------------------------------------------------------------
// TRestDataSetProcessManager
// ---------------------------------------------------------------------------

TEST(DataSetProcessManager, InputFormatAndOutputFileName) {
    const fs::path directory = TestDirectory();
    YAML::Node pipeline = YAML::Load("{class: TRestDataSetProcessManager, verbose: warning}");
    pipeline["inputFormat"] = "/any/folder/Dataset_[runTag]_[number].root";
    pipeline["outputFileName"] = "D_[number]_[runTag]_[runRange]_[runInfo.gas|NoGas].root";
    pipeline["calib"] = YAML::Load(kCalibrationConfig);
    TRestDataSetProcessManager processing("dataSetProcessing", pipeline);

    // The tags of inputFormat in the name of the input (only the name, a tag a part without "_")
    const auto tags = processing.ParseInputFormat("/data/Dataset_Background_12.root");
    ASSERT_EQ(tags.size(), 2u);
    EXPECT_EQ(tags.at("runTag"), "Background");
    EXPECT_EQ(tags.at("number"), "12");
    EXPECT_TRUE(processing.ParseInputFormat("").empty());  // a dataset in memory
    EXPECT_THROW(processing.ParseInputFormat("/data/Other_Background_12.root"), std::runtime_error);
    EXPECT_THROW(processing.ParseInputFormat("/data/Dataset_Back_ground_12.root"), std::runtime_error);

    // outputFileName: a tag of the input first (runTag of the name, not Synthetic of its run), otherwise a
    // key of the runs of the dataset, or the default of [key|default]
    const std::string input = WriteDataSet(directory / "Dataset_Background_12.root", {{"x", {1, 2}}}, 7);
    TRestDataSet dataSet(input);
    EXPECT_EQ(processing.ResolveOutputFileName(dataSet, input), "D_12_Background_00007_NoGas.root");
    // In memory: no tags, [number] is not a key of the runs
    EXPECT_THROW(processing.ResolveOutputFileName(dataSet, ""), std::runtime_error);
}

TEST(DataSetProcessManager, ClosestReference) {
    const fs::path directory = TestDirectory();
    // Three calibrations a day, two days and ten days after t0, with gains 1, 1.1 and 1.2
    const double t0 = 1.7e9, day = 86400;
    const std::vector<std::pair<double, double>> references = {{day, 1}, {2 * day, 1.1}, {10 * day, 1.2}};
    for (size_t i = 0; i < references.size(); i++) {
        auto charges = CalibrationCharges();
        for (auto& charge : charges) charge *= references[i].second;
        WriteDataSet(directory / ("Calibration_" + std::to_string(i) + ".root"), {{"charge", charges}},
                     static_cast<int>(i + 1), {}, t0 + references[i].first);
    }
    // A background two days and five hours after t0: the gap to the second calibration is 4 h
    const double backgroundStart = t0 + 2 * day + 5 * 3600;
    const std::string backgroundPath = WriteDataSet(directory / "Dataset_Background.root",
                                                    {{"charge", {1000, 2000}}}, 10, {}, backgroundStart);
    TRestDataSet background(backgroundPath);

    const std::string pattern = (directory / "Calibration_*.root").string();
    YAML::Node config = YAML::Load(kCalibrationConfig);
    config["referenceFileName"] = pattern;
    config["referenceSelection"] = "closest";
    TRestDataSetCalibration closest("calib", config);
    closest.ObtainParameters(background, nullptr);
    EXPECT_TRUE(SameFile(closest.fReferenceUsed, (directory / "Calibration_1.root").string()))
        << closest.fReferenceUsed;
    EXPECT_NEAR(closest.fSlope, 1e-3 / 1.1, 1e-5);

    // Several files without referenceSelection, no file, a file that is not a dataset
    config.remove("referenceSelection");
    TRestDataSetCalibration several("calib", config);
    EXPECT_THROW(several.ObtainParameters(background, nullptr), std::runtime_error);
    config["referenceFileName"] = (directory / "Missing_*.root").string();
    TRestDataSetCalibration none("calib", config);
    EXPECT_THROW(none.ObtainParameters(background, nullptr), std::runtime_error);
    {
        TFile file((directory / "Calibration_3.root").string().c_str(), "RECREATE");
        TObjString("not a dataset").Write("text");
    }
    config["referenceFileName"] = pattern;
    config["referenceSelection"] = "closest";
    TRestDataSetCalibration notDataSet("calib", config);
    EXPECT_THROW(notDataSet.ObtainParameters(background, nullptr), std::runtime_error);
    // Another selection
    config["referenceSelection"] = "latest";
    EXPECT_THROW(TRestDataSetCalibration("calib", config), std::invalid_argument);
}

TEST(DataSetProcessManager, ProcessesOfTheInput) {
    const fs::path directory = TestDirectory();
    WriteDataSet(directory / "Dataset.root", {{"charge", CalibrationCharges()}});
    // A pipeline with one process `name` from `input` to `output` of the test directory
    const auto process = [&directory](const std::string& input, const std::string& output,
                                      const std::string& name, const YAML::Node& config) {
        YAML::Node pipeline = YAML::Load("{class: TRestDataSetProcessManager, verbose: warning}");
        pipeline["inputFileName"] = (directory / input).string();
        pipeline["outputFileName"] = (directory / output).string();
        // A copy: the processes keep and modify their node, and `second` is used by two pipelines (a node
        // shared with a destroyed pipeline refers to freed yaml-cpp memory)
        pipeline[name] = TRestYAMLUtils::Detach(config);
        TRestDataSetProcessManager processing("dataSetProcessing", pipeline);
        processing.Run();
    };
    process("Dataset.root", "Calibrated.root", "calib", YAML::Load(kCalibrationConfig));

    // Another process on the processed dataset: the objects of the processes of the input are copied
    // (RESTDataSetStore), its columns and metadata kept
    YAML::Node second = YAML::Load(kCalibrationConfig);
    second["calibratedObservable"] = "Charge";
    process("Calibrated.root", "Twice.root", "calib2", second);
    const std::string twice = (directory / "Twice.root").string();
    {
        std::unique_ptr<TFile> file(TFile::Open(twice.c_str(), "READ"));
        ASSERT_TRUE(file && !file->IsZombie());
        EXPECT_NE(file->GetDirectory("RESTDataSetStore/TRestDataSetCalibration/calib"), nullptr);
        EXPECT_NE(file->GetDirectory("RESTDataSetStore/TRestDataSetCalibration/calib2"), nullptr);
    }
    TRestDataSet twiceDataSet(twice);
    EXPECT_TRUE(HasColumn(twiceDataSet, "calib_Energy"));
    EXPECT_TRUE(HasColumn(twiceDataSet, "calib2_Charge"));
    const YAML::Node store = TRestYAMLUtils::ReadMetadataStore(twice);
    EXPECT_EQ(store["calib"]["class"].as<std::string>(), "TRestDataSetCalibration");
    EXPECT_EQ(store["calib2"]["class"].as<std::string>(), "TRestDataSetCalibration");

    // A process of the same name and class replaces it (a warning)
    EXPECT_NO_THROW(process("Twice.root", "Again.root", "calib", YAML::Load(kCalibrationConfig)));
    EXPECT_EQ(TRestYAMLUtils::ReadMetadataStore((directory / "Again.root").string())["calib2"]["class"]
                  .as<std::string>(),
              "TRestDataSetCalibration");
    // Of another class: an error (the configurations are stored by name)
    std::string message;
    try {
        process("Twice.root", "Wrong.root", "calib", YAML::Load(kLogOddsConfig));
    } catch (const std::runtime_error& error) {
        message = error.what();
    }
    EXPECT_NE(message.find("the input already has a TRestDataSetCalibration 'calib'"), std::string::npos)
        << message;
    // The output cannot be the input
    EXPECT_THROW(process("Twice.root", "Twice.root", "calib3", second), std::runtime_error);
}
