/// Unit tests of the generic functions of TRestTools (TRestTools.h): strings (Split, Trim, ReplaceAll,
/// CountString, Format, NormalizeOption, ReplaceDelimited, ReplaceIdentifiers...), numbers, times, files
/// and paths (GetFilesMatchingPattern, GetFullPath, SearchFileInPath, isRootFile...), the automatic run
/// number and the geometries stored in ROOT files (WriteGeometry, ReadGeometry, ReadGeometryHash), and the
/// particle names and IDs of REST_Particles (TRestParticles.h), the plot helpers (TRestPlotTools.h) and the
/// version of the code (REST_Version). The files are created in a work directory per test.

#include <Rtypes.h>
#include <TAttLine.h>
#include <TFile.h>
#include <TGeoManager.h>
#include <TGeoMaterial.h>
#include <TGeoMedium.h>
#include <TGeoVolume.h>
#include <TNamed.h>
#include <TRandom3.h>
#include <TRestParticles.h>
#include <TRestPlotTools.h>
#include <TRestStatistics.h>
#include <TRestSystemOfUnits.h>
#include <TRestTools.h>
#include <TRestVersion.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <regex>
#include <stdexcept>
#include <string>
#include <vector>

#include "TestUtils.h"

namespace fs = std::filesystem;
using TestUtils::WorkDir;
using TestUtils::WriteFile;

TEST(Tools, SplitTrimCase) {
    EXPECT_EQ(TRestTools::Split("a,b,,c", ','), (std::vector<std::string>{"a", "b", "", "c"}));
    EXPECT_EQ(TRestTools::Split("a,b,", ','), (std::vector<std::string>{"a", "b"}));
    EXPECT_TRUE(TRestTools::Split("", ',').empty());

    EXPECT_EQ(TRestTools::Trim("  \t text \n"), "text");
    EXPECT_EQ(TRestTools::Trim("   "), "");
    EXPECT_EQ(TRestTools::Trim("xxtextxx", "x"), "text");

    EXPECT_EQ(TRestTools::ToLower("TripleMaxAVERAGE"), "triplemaxaverage");
    EXPECT_EQ(TRestTools::CleanString(" a b/c:d*e?\"<>|f\\.root"), "abcdef.root");
    EXPECT_EQ(TRestTools::CleanExpression(" a +\tb\n* c "), "a+b*c");
}

TEST(Tools, ReplaceAndCount) {
    std::string text = "aaa";
    TRestTools::ReplaceAll(text, "a", "aa");  // the replacements are not scanned again
    EXPECT_EQ(text, "aaaaaa");
    text = "x.y.z";
    TRestTools::ReplaceAll(text, ".", "_");
    EXPECT_EQ(text, "x_y_z");
    TRestTools::ReplaceAll(text, "", "nothing");
    EXPECT_EQ(text, "x_y_z");

    EXPECT_EQ(TRestTools::CountString("abcabcab", "ab"), 3);
    EXPECT_EQ(TRestTools::CountString("aaaa", "aa"), 2);  // non-overlapping
    EXPECT_EQ(TRestTools::CountString("abc", ""), 0);
    EXPECT_EQ(TRestTools::CountString("", "a"), 0);
}

TEST(Tools, Numbers) {
    EXPECT_TRUE(TRestTools::isANumber("1.5e3"));
    EXPECT_TRUE(TRestTools::isANumber(" 42 "));
    EXPECT_TRUE(TRestTools::isANumber("-0.5"));
    EXPECT_FALSE(TRestTools::isANumber("1.5x"));
    EXPECT_FALSE(TRestTools::isANumber(""));
    EXPECT_FALSE(TRestTools::isANumber("abc"));
    // Read by strtod, not decimal numbers
    EXPECT_FALSE(TRestTools::isANumber("nan"));
    EXPECT_FALSE(TRestTools::isANumber("-inf"));
    EXPECT_FALSE(TRestTools::isANumber("0x1p3"));

    EXPECT_EQ(TRestTools::StringToInteger("12.7"), 12);
    EXPECT_EQ(TRestTools::StringToInteger("0x1F"), 31);
    EXPECT_EQ(TRestTools::StringToInteger(""), 0);
    EXPECT_EQ(TRestTools::StringToInteger(" -12.7 "), -12);
    // Not a whole number, or out of the range of int: 0 with an error message
    EXPECT_EQ(TRestTools::StringToInteger("abc"), 0);
    EXPECT_EQ(TRestTools::StringToInteger("10x5"), 0);
    EXPECT_EQ(TRestTools::StringToInteger("12abc"), 0);
    EXPECT_EQ(TRestTools::StringToInteger("0x"), 0);
    EXPECT_EQ(TRestTools::StringToInteger("3e9"), 0);
    EXPECT_EQ(TRestTools::StringToInteger("0x1FFFFFFFF"), 0);
    EXPECT_EQ(TRestTools::StringToInteger("2147483647.9"), 2147483647);

    EXPECT_TRUE(TRestTools::StringToBool("TRUE"));
    EXPECT_TRUE(TRestTools::StringToBool("on"));
    EXPECT_TRUE(TRestTools::StringToBool("1"));
    EXPECT_FALSE(TRestTools::StringToBool("yes"));
    EXPECT_FALSE(TRestTools::StringToBool("false"));

    EXPECT_GT(TRestTools::GetRandomSeed(), 0);
}

TEST(Tools, FormatAndOptions) {
    EXPECT_EQ(TRestTools::Format("%05d_%s", 12, "x"), "00012_x");
    EXPECT_EQ(TRestTools::Format("%.2f", 1.234), "1.23");
    EXPECT_EQ(TRestTools::Format("%s", ""), "");
    // Longer than any internal buffer
    EXPECT_EQ(TRestTools::Format("%s", std::string(1000, 'a').c_str()).size(), 1000u);

    const std::vector<std::string> options = {"max", "tripleMaxAverage"};
    EXPECT_EQ(TRestTools::NormalizeOption("method", "TRIPLEMAXAVERAGE", options), "tripleMaxAverage");
    EXPECT_EQ(TRestTools::NormalizeOption("method", "Max", options), "max");
    try {
        TRestTools::NormalizeOption("method", "min", options);
        FAIL() << "an invalid option must throw";
    } catch (const std::invalid_argument& error) {
        const std::string message = error.what();
        EXPECT_NE(message.find("method"), std::string::npos) << message;
        EXPECT_NE(message.find("tripleMaxAverage"), std::string::npos) << message;
    }
}

TEST(Tools, ReplaceDelimited) {
    auto replacement = [](const std::string& content) -> std::optional<std::string> {
        if (content == "runNumber") return "123";
        if (content == "loop") return "[runNumber]";  // not scanned again
        return std::nullopt;
    };
    EXPECT_EQ(TRestTools::ReplaceDelimited("R[runNumber]_[tag].root", '[', ']', replacement),
              "R123_[tag].root");
    EXPECT_EQ(TRestTools::ReplaceDelimited("[loop]", '[', ']', replacement), "[runNumber]");
    EXPECT_EQ(TRestTools::ReplaceDelimited("no delimiters", '[', ']', replacement), "no delimiters");
    EXPECT_EQ(TRestTools::ReplaceDelimited("open [runNumber", '[', ']', replacement), "open [runNumber");
    EXPECT_EQ(TRestTools::ReplaceDelimited("{a}{runNumber}", '{', '}', replacement), "{a}123");
}

TEST(Tools, ReplaceIdentifiers) {
    auto replacement = [](const std::string& name) -> std::optional<std::string> {
        if (name == "x") return "[0]";
        if (name == "y") return "[1]";
        return std::nullopt;
    };
    const std::string identifier = "[A-Za-z_][A-Za-z0-9_]*";
    // e5 of 1e5 is not an identifier, sqrt is kept (nullopt)
    EXPECT_EQ(TRestTools::ReplaceIdentifiers("x + 1e5 * y", identifier, replacement), "[0] + 1e5 * [1]");
    EXPECT_EQ(TRestTools::ReplaceIdentifiers("sqrt(x*x+y*y)", identifier, replacement),
              "sqrt([0]*[0]+[1]*[1])");
    EXPECT_EQ(TRestTools::ReplaceIdentifiers("xy > 2.x", identifier, replacement), "xy > 2.x");
}

TEST(Tools, PatternToRegex) {
    // `*` is the only wildcard, the special characters of a regex are escaped
    EXPECT_EQ(TRestTools::PatternToRegex("R*.root"), "R.*\\.root");
    EXPECT_EQ(TRestTools::PatternToRegex("a?b"), "a\\?b");
    EXPECT_EQ(TRestTools::PatternToRegex("abc"), "abc");
    // Not escaped: "\_" is an invalid regex in libc++
    EXPECT_EQ(TRestTools::PatternToRegex("R_1-2.root"), "R_1-2\\.root");
    EXPECT_NO_THROW(std::regex(TRestTools::PatternToRegex("R_[1]_(a){2}+$^|.root")));
}

TEST(Tools, ParseSizeToBytes) {
    EXPECT_EQ(TRestTools::ParseSizeToBytes("100"), 100u);
    EXPECT_EQ(TRestTools::ParseSizeToBytes("500kb"), 500u * 1024);
    EXPECT_EQ(TRestTools::ParseSizeToBytes("100MB"), 100u * 1024 * 1024);
    EXPECT_EQ(TRestTools::ParseSizeToBytes("1 GB"), 1024u * 1024 * 1024);
    EXPECT_EQ(TRestTools::ParseSizeToBytes("1.5g"), 3u * 512 * 1024 * 1024);
    EXPECT_THROW(TRestTools::ParseSizeToBytes("GB"), std::runtime_error);
    EXPECT_THROW(TRestTools::ParseSizeToBytes("1TB"), std::runtime_error);
}

TEST(Tools, Times) {
    EXPECT_EQ(TRestTools::ToTimeStringLong(30), "30.00 seconds");
    EXPECT_EQ(TRestTools::ToTimeStringLong(90), "1.50 minutes");
    EXPECT_EQ(TRestTools::ToTimeStringLong(9000), "2.50 hours");
    EXPECT_EQ(TRestTools::ToTimeStringLong(2 * 86400), "2.00 days");
    EXPECT_EQ(TRestTools::ToTimeStringLong(14 * 86400), "2.00 weeks");

    // Local time: StringToTimeStamp and GetTimeStampFromUnixTime are inverse
    const double stamp = TRestTools::StringToTimeStamp("2022/04/28 13:20:05");
    EXPECT_EQ(TRestTools::GetTimeStampFromUnixTime(stamp), "2022-04-28 13:20:05");
    EXPECT_DOUBLE_EQ(TRestTools::StringToTimeStamp("2022-04-28 13:20"), stamp - 5);
    EXPECT_DOUBLE_EQ(TRestTools::StringToTimeStamp("2022-04-28"),
                     TRestTools::StringToTimeStamp("2022/04/28 00:00"));
    EXPECT_THROW(TRestTools::StringToTimeStamp("hello"), std::runtime_error);
    EXPECT_THROW(TRestTools::StringToTimeStamp("2022/04"), std::runtime_error);

    EXPECT_GT(TRestTools::GetCurrentTime(), 1.6e9);
}

TEST(Tools, Paths) {
    const fs::path current = fs::current_path();
    // The current directory (possibly written with a trailing separator)
    EXPECT_TRUE(fs::equivalent(TRestTools::GetFullPath(""), current));
    EXPECT_EQ(fs::path(TRestTools::GetFullPath("a/../b.root")), (current / "b.root").lexically_normal());
    EXPECT_EQ(TRestTools::GetFullPath("/data/./x/../run.root"), "/data/run.root");

    const auto [path, name] = TRestTools::SeparatePathAndName("/data/run.root");
    EXPECT_EQ(path, "/data");
    EXPECT_EQ(name, "run.root");
    EXPECT_EQ(TRestTools::SeparatePathAndName("run.root").first, "");
}

TEST(Tools, URLs) {
    EXPECT_TRUE(TRestTools::IsURL("https://example.org/materials.xml"));
    EXPECT_TRUE(TRestTools::IsURL("http://example.org"));
    EXPECT_FALSE(TRestTools::IsURL("geometry/materials.xml"));
    EXPECT_FALSE(TRestTools::IsURL("/data/https://x"));
    EXPECT_EQ(TRestTools::GetLocalFile("geometry/materials.xml"), "geometry/materials.xml");

    // A URL already in the cache ($REST_HOME/.rest/download) is not downloaded again (no network needed)
    const fs::path dir = WorkDir();
    const char* previous = std::getenv("REST_HOME");
    const std::string saved = previous ? previous : "";
    setenv("REST_HOME", dir.c_str(), 1);
    const fs::path cached = dir / ".rest" / "download" / "example.org_rest-common_v1.0_materials.xml";
    WriteFile(cached, "<materials/>");
    const std::string url = "https://example.org/rest-common/v1.0/materials.xml";
    EXPECT_EQ(fs::path(TRestTools::GetLocalFile(url)), cached);
    if (previous) {
        setenv("REST_HOME", saved.c_str(), 1);
    } else {
        unsetenv("REST_HOME");
    }
}

TEST(Tools, FilesMatchingPattern) {
    const fs::path dir = WorkDir();
    WriteFile(dir / "R001_ANA.root", "x");
    WriteFile(dir / "R002_ana.root", "x");  // the match ignores case
    WriteFile(dir / "R003_RAW.root", "x");
    WriteFile(dir / "sub" / "R004_ANA.root", "x");  // subdirectories are not searched
    fs::create_directories(dir / "R005_ANA.root");  // a directory is not a file

    // Sorted by name, whatever the order of the directory
    const auto files = TRestTools::GetFilesMatchingPattern((dir / "R*_ANA.root").string());
    ASSERT_EQ(files.size(), 2u);
    EXPECT_EQ(fs::path(files[0]).filename(), "R001_ANA.root");
    EXPECT_EQ(fs::path(files[1]).filename(), "R002_ana.root");

    EXPECT_EQ(TRestTools::GetFilesMatchingPattern((dir / "*.root").string()).size(), 3u);
    EXPECT_TRUE(TRestTools::GetFilesMatchingPattern((dir / "R?01_ANA.root").string()).empty());
    EXPECT_TRUE(TRestTools::GetFilesMatchingPattern("").empty());
    // A directory that does not exist: no files (not an exception)
    EXPECT_TRUE(TRestTools::GetFilesMatchingPattern((dir / "none" / "*.root").string()).empty());

    // Many files created in reverse order come sorted
    for (int i = 20; i >= 10; i--) WriteFile(dir / "many" / ("f" + std::to_string(i) + ".txt"), "x");
    const auto many = TRestTools::GetFilesMatchingPattern((dir / "many" / "f*.txt").string());
    ASSERT_EQ(many.size(), 11u);
    EXPECT_TRUE(std::is_sorted(many.begin(), many.end()));
}

TEST(Tools, SearchFileInPath) {
    const fs::path dir = WorkDir();
    WriteFile(dir / "a" / "b" / "target.txt", "x");
    EXPECT_EQ(fs::path(TRestTools::SearchFileInPath({(dir / "none").string(), dir.string()}, "target.txt")),
              dir / "a" / "b" / "target.txt");
    EXPECT_EQ(TRestTools::SearchFileInPath({dir.string()}, "missing.txt"), "");
    // A file that exists is returned as it is
    const std::string existing = (dir / "a" / "b" / "target.txt").string();
    EXPECT_EQ(TRestTools::SearchFileInPath({}, existing), existing);

    // The same name in several places: the shallowest, then the first by name (not the directory order)
    WriteFile(dir / "same" / "z" / "file.txt", "x");
    WriteFile(dir / "same" / "a" / "deep" / "file.txt", "x");
    WriteFile(dir / "same" / "b" / "file.txt", "x");
    EXPECT_EQ(fs::path(TRestTools::SearchFileInPath({(dir / "same").string()}, "file.txt")),
              dir / "same" / "b" / "file.txt");
    // Up to 5 levels below the path
    WriteFile(dir / "levels" / "1" / "2" / "3" / "4" / "5" / "five.txt", "x");
    WriteFile(dir / "levels" / "1" / "2" / "3" / "4" / "5" / "6" / "six.txt", "x");
    EXPECT_NE(TRestTools::SearchFileInPath({(dir / "levels").string()}, "five.txt"), "");
    EXPECT_EQ(TRestTools::SearchFileInPath({(dir / "levels").string()}, "six.txt"), "");
}

TEST(Tools, RootFiles) {
    const fs::path dir = WorkDir();
    const std::string text = (dir / "text.root").string();
    WriteFile(text, "not a ROOT file");
    EXPECT_TRUE(TRestTools::fileExists(text));
    EXPECT_FALSE(TRestTools::isRootFile(text));
    EXPECT_FALSE(TRestTools::isRootFile((dir / "missing.root").string()));
    EXPECT_FALSE(TRestTools::fileExists((dir / "missing.root").string()));
    // A name too long for a file (e.g. a long `restRoot -e` command) does not exist, without throwing
    EXPECT_FALSE(TRestTools::fileExists((dir / std::string(300, 'x')).string()));
    EXPECT_FALSE(TRestTools::isRootFile((dir / std::string(300, 'x')).string()));

    const std::string root = (dir / "plain.root").string();
    {
        TFile file(root.c_str(), "RECREATE");
        TNamed object("object", "title");
        object.Write();
        file.Close();
    }
    EXPECT_TRUE(TRestTools::isRootFile(root));
    // No AnalysisTree nor RESTMetadataStore: the reason is logged, unless quiet (restRoot checks every
    // argument)
    ::testing::internal::CaptureStdout();
    EXPECT_FALSE(TRestTools::isValidTRestRun(root));
    EXPECT_NE(::testing::internal::GetCapturedStdout().find("AnalysisTree not found"), std::string::npos);
    ::testing::internal::CaptureStdout();
    EXPECT_FALSE(TRestTools::isValidTRestRun(root, true));
    EXPECT_EQ(::testing::internal::GetCapturedStdout(), "");
    EXPECT_FALSE(TRestTools::isDataSet(root));
    EXPECT_FALSE(TRestTools::isValidTRestRun(text));
}

TEST(Tools, RunNumberAuto) {
    const fs::path dir = WorkDir();
    // Its own REST_HOME: the first number is 0, then incremented
    const char* previous = std::getenv("REST_HOME");
    const std::string saved = previous ? previous : "";
    setenv("REST_HOME", dir.c_str(), 1);

    EXPECT_EQ(fs::path(TRestTools::GetRESTUserDirectory()), dir / ".rest");
    EXPECT_TRUE(fs::is_directory(dir / ".rest"));
    const int first = TRestTools::GetRunNumberAuto();
    const int second = TRestTools::GetRunNumberAuto();
    EXPECT_EQ(first, 0);
    EXPECT_EQ(second, 1);
    EXPECT_TRUE(fs::exists(dir / ".rest" / "runNumber"));

    if (previous) {
        setenv("REST_HOME", saved.c_str(), 1);
    } else {
        unsetenv("REST_HOME");
    }
}

TEST(Tools, GeometryHash) {
    const fs::path dir = WorkDir();
    // A world box with a daughter
    auto* geometry = new TGeoManager("TestGeometry", "test");
    auto* material = new TGeoMaterial("Vacuum", 0, 0, 0);
    auto* medium = new TGeoMedium("Vacuum", 1, material);
    TGeoVolume* world = geometry->MakeBox("World", medium, 100, 100, 100);
    TGeoVolume* box = geometry->MakeBox("Box", medium, 10, 10, 10);
    world->AddNode(box, 1);
    geometry->SetTopVolume(world);
    geometry->CloseGeometry();

    const std::string description = TRestTools::DescribeGeometry(geometry);
    EXPECT_NE(description.find("World"), std::string::npos);
    EXPECT_NE(description.find("Box"), std::string::npos);
    const std::string hash = TRestTools::GetGeometryHash(geometry);
    EXPECT_FALSE(hash.empty());
    EXPECT_EQ(TRestTools::GetGeometryHash(geometry), hash);

    const std::string fileName = (dir / "geometry.root").string();
    {
        TFile file(fileName.c_str(), "RECREATE");
        TRestTools::WriteGeometry(&file, geometry, "Geometry");
        file.Close();
    }
    {
        TFile file(fileName.c_str(), "READ");
        EXPECT_EQ(TRestTools::ReadGeometryHash(&file, "Geometry"), hash);
        EXPECT_EQ(TRestTools::ReadGeometryHash(&file, "Other"), "");
        file.Close();
    }

    // ReadGeometry: read once per file, read again when the file is written again
    TGeoManager* first = nullptr;
    {
        TFile file(fileName.c_str(), "READ");
        first = TRestTools::ReadGeometry(&file);
        ASSERT_NE(first, nullptr);
        EXPECT_NE(first->GetVolume("Box"), nullptr);
        EXPECT_EQ(TRestTools::ReadGeometry(&file), first);
        EXPECT_EQ(TRestTools::ReadGeometry(&file, "Other"), nullptr);
        file.Close();
    }
    {
        TFile file(fileName.c_str(), "RECREATE");
        TRestTools::WriteGeometry(&file, geometry, "Geometry");
        file.Close();
    }
    {
        TFile file(fileName.c_str(), "READ");
        TGeoManager* second = TRestTools::ReadGeometry(&file);
        ASSERT_NE(second, nullptr);
        EXPECT_NE(second, first);
        EXPECT_NE(first->GetVolume("Box"), nullptr);  // the geometry read before stays valid
        file.Close();
    }
    TRestTools::DeleteGeometry(geometry);
}

TEST(Tools, Particles) {
    using namespace REST_Particles;
    EXPECT_EQ(GetParticleID("e-"), 11);
    EXPECT_EQ(GetParticleID("alpha"), 1000020040);
    EXPECT_EQ(GetParticleID("Ar40"), 1000180400);
    EXPECT_EQ(GetParticleID("Ar40[0.000]"), 1000180400);
    EXPECT_EQ(GetParticleID("Ar40[1460.859]"), 1000180409);
    EXPECT_EQ(GetParticleID("2212"), 2212);
    EXPECT_EQ(GetParticleID("Xx40"), 0);
    EXPECT_EQ(GetParticleID("unknown"), 0);

    EXPECT_EQ(GetParticleName(-13), "mu+");
    EXPECT_EQ(GetParticleName(1000822100), "Pb210");
    EXPECT_EQ(GetParticleName(1000180409), "Ar40*");
    EXPECT_EQ(GetParticleName(99999), "99999");
    EXPECT_EQ(GetParticleName(0), "");

    EXPECT_TRUE(IsIon(1000020040));
    EXPECT_FALSE(IsIon(2212));
    EXPECT_EQ(GetIonZ(1000180400), 18);
    EXPECT_EQ(GetIonA(1000180400), 40);

    EXPECT_TRUE(Matches(1000180409, "Ar40"));  // excited state of the nucleus
    EXPECT_TRUE(Matches(1000060120, "ion"));
    EXPECT_FALSE(Matches(11, "ion"));
    EXPECT_TRUE(Matches(11, "e-"));
    EXPECT_FALSE(Matches(-11, "e-"));
    EXPECT_THROW(Matches(11, "unknown"), std::invalid_argument);
}

TEST(Tools, Statistics) {
    EXPECT_DOUBLE_EQ(TRestStatistics::Median(std::vector<double>{}), 0);
    EXPECT_DOUBLE_EQ(TRestStatistics::Median(std::vector<double>{5, 1, 3}), 3);
    EXPECT_DOUBLE_EQ(TRestStatistics::Median(std::vector<double>{4, 1, 3, 2}), 2.5);
    // Integer samples: the mean of the two middle ones is not truncated
    EXPECT_DOUBLE_EQ(TRestStatistics::Median(std::vector<short>{1, 4, 2, 3}), 2.5);

    const std::vector<double> sorted = {1, 2, 3, 4, 5};
    EXPECT_DOUBLE_EQ(TRestStatistics::Quantile(sorted, 0), 1);
    EXPECT_DOUBLE_EQ(TRestStatistics::Quantile(sorted, 0.5), 3);
    EXPECT_DOUBLE_EQ(TRestStatistics::Quantile(sorted, 0.75), 4);
    EXPECT_DOUBLE_EQ(TRestStatistics::Quantile(sorted, 0.875), 4.5);
    EXPECT_DOUBLE_EQ(TRestStatistics::Quantile(sorted, 1), 5);

    const std::vector<double> xs = {0, 1, 3};
    const std::vector<double> ys = {10, 20, 0};
    EXPECT_DOUBLE_EQ(TRestStatistics::InterpolateLinear(xs, ys, -1), 10);
    EXPECT_DOUBLE_EQ(TRestStatistics::InterpolateLinear(xs, ys, 0.5), 15);
    EXPECT_DOUBLE_EQ(TRestStatistics::InterpolateLinear(xs, ys, 2), 10);
    EXPECT_DOUBLE_EQ(TRestStatistics::InterpolateLinear(xs, ys, 4), 0);
    EXPECT_DOUBLE_EQ(TRestStatistics::InterpolateLinear({2}, {7}, 0), 7);

    // Bins of a histogram of counts: the bin of a value (clamped), a value sampled in the bins with counts
    EXPECT_EQ(TRestStatistics::Bin(0.5, 0, 1, 4), 2);
    EXPECT_EQ(TRestStatistics::Bin(-1, 0, 1, 4), 0);
    EXPECT_EQ(TRestStatistics::Bin(2, 0, 1, 4), 3);
    EXPECT_EQ(TRestStatistics::Bin(0.5, 1, 1, 4), 0);  // empty range
    TRandom3 random(7);
    for (int i = 0; i < 100; i++) {
        const double value = TRestStatistics::Sample({0, 5, 0}, 0, 3, random);
        EXPECT_GE(value, 1);
        EXPECT_LT(value, 2);
    }
    EXPECT_DOUBLE_EQ(TRestStatistics::Sample({0, 0}, 1, 3, random), 1);  // no counts
}

// Styles and colors by name, and the {expression|format} of the texts (TRestPlotTools)
TEST(Tools, PlotTools) {
    using namespace TRestPlotTools;
    EXPECT_EQ(ParseStyle("dashed", kLineStyles, kSolid), kDashed);
    EXPECT_EQ(ParseStyle("3", kLineStyles, kSolid), 3);
    EXPECT_EQ(ParseStyle("", kLineStyles, kSolid), kSolid);
    EXPECT_EQ(ParseStyle("unknown", kFillStyles, 1001), 1001);  // with a warning
    EXPECT_EQ(ParseColor("kRed+2", kBlack), kRed + 2);
    EXPECT_EQ(ParseColor("blue", kBlack), kBlue);
    EXPECT_EQ(ParseColor("azure-3", kBlack), kAzure - 3);
    EXPECT_EQ(ParseColor("7", kBlack), 7);
    EXPECT_EQ(ParseColor("nocolor", kBlack), kBlack);  // with a warning

    Evaluator evaluator;
    evaluator.numbers = {{"entries", 1234}, {"time", 3.6}};
    evaluator.texts = {{"tag", "Background"}};
    evaluator.statistics = {{"mean(energy)", 5.9}};
    evaluator.run = YAML::Load("runNumber: 344");
    // Texts as they are, integers without exponent, a printf format, significant digits, a statistic
    EXPECT_EQ(evaluator.Replace("{tag} run {run.runNumber}: {entries} events"),
              "Background run 344: 1234 events");
    EXPECT_EQ(evaluator.Replace("{entries / time|%.1f} Hz"), "342.8 Hz");
    EXPECT_EQ(evaluator.Replace("{mean(energy)|2} keV"), "5.9 keV");
    EXPECT_EQ(evaluator.Replace("{unknown.key}"), "?");  // not evaluated, with a warning
    ASSERT_TRUE(evaluator.Evaluate("2 * mean(energy)").has_value());
    EXPECT_DOUBLE_EQ(*evaluator.Evaluate("2 * mean(energy)"), 11.8);
    EXPECT_FALSE(evaluator.Evaluate("mean(other)").has_value());
    // A single number (without TFormula, PERF-2): a reference, a statistic, a literal, a number with units
    EXPECT_DOUBLE_EQ(*evaluator.Evaluate("entries"), 1234);
    EXPECT_DOUBLE_EQ(*evaluator.Evaluate(" mean(energy) "), 5.9);
    EXPECT_DOUBLE_EQ(*evaluator.Evaluate("-2.5e3"), -2500);
    evaluator.texts["field"] = "2 kV/cm";
    EXPECT_DOUBLE_EQ(*evaluator.Evaluate("field"), *REST_Units::ParseValueWithUnits("2 kV/cm"));
    // A statistic is a whole word: not the end of another function name (PLOT-4)
    EXPECT_TRUE(std::regex_search("2*max(energy)", kStatistic));
    EXPECT_FALSE(std::regex_search("fmax(energy)", kStatistic));
    EXPECT_FALSE(std::regex_search("xmin(energy)", kStatistic));
}

TEST(Version, VersionCommitAndSummary) {
    // The VERSION of the project and the commit of the build (unknown without git)
    EXPECT_TRUE(std::regex_match(REST_Version::GetVersion(), std::regex("[0-9]+\\.[0-9]+\\.[0-9]+")))
        << REST_Version::GetVersion();
    if (REST_Version::IsCommitKnown()) {
        EXPECT_TRUE(std::regex_match(REST_Version::GetCommit(), std::regex("[0-9a-f]{40}")))
            << REST_Version::GetCommit();
    } else {
        EXPECT_EQ(REST_Version::GetCommit(), "unknown");
    }
    if (!REST_Version::IsCleanKnown()) {
        EXPECT_FALSE(REST_Version::IsClean());
    }
    const std::string summary = REST_Version::GetSummary();
    EXPECT_EQ(summary.rfind("rest-for-physics-toolkit " + REST_Version::GetVersion() + " (commit ", 0), 0u)
        << summary;
}
