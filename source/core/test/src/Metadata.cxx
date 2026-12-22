/// Unit tests of the metadata framework (TRestMetadata.h, TRestMetadataStore.h, TRestManager.h): the
/// registered fields of a class (only registered keys are accepted, values with units, written back with
/// UpdateYAMLFromParams), the creation of the metadata by `class` (MetadataClassRegistry), the verbose level,
/// the configuration versions (UpgradeConfig, RenameKey, RemoveKey), the configuration stored in a ROOT file
/// (WriteMetadata/ReadMetadata, TRestMetadataStore), a metadata read from a section of a YAML file with its
/// own parameters, and a TRestManager creating its metadata.
/// A small metadata class defined here (TestMetadata) is registered as any REST class.

#include <TFile.h>
#include <TRestCut.h>
#include <TRestLogManager.h>
#include <TRestManager.h>
#include <TRestMetadata.h>
#include <TRestMetadataStore.h>
#include <TRestSystemOfUnits.h>
#include <TRestYAMLUtils.h>
#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "TestUtils.h"

namespace fs = std::filesystem;
using Level = TRestLogManager::REST_Verbose_Level;

namespace {

/// A metadata with a field of each kind
class TestMetadata : public TRestMetadata {
   public:
    int fCount = 1;
    TRestWithUnits<REST_Units::Energy> fEnergy = 2.;
    std::string fLabel = "default";
    std::vector<std::string> fNames;
    std::map<std::string, double> fWeights;

    TestMetadata() = default;
    TestMetadata(const std::string& instanceName, const YAML::Node& node)
        : TRestMetadata(instanceName, node) {
        LoadConfig();
    }

    std::string GetClassName() const override { return "TestMetadata"; }
    void LoadConfig() override {
        UpdateParamsFromYAML<TestMetadata>(fNode);
        UpdateYAMLFromParams<TestMetadata>(fNode);
    }
    void Initialize() override {}
};

const bool kTestMetadataRegistered = [] {
    auto& fields = TRestMetadataFieldRegistry::Instance();
    fields.RegisterField<TestMetadata>("count", &TestMetadata::fCount);
    fields.RegisterField<TestMetadata>("energy", &TestMetadata::fEnergy);
    fields.RegisterField<TestMetadata>("label", &TestMetadata::fLabel);
    fields.RegisterField<TestMetadata>("names", &TestMetadata::fNames);
    fields.RegisterField<TestMetadata>("weights", &TestMetadata::fWeights);
    MetadataClassRegistry::Instance().Register(
        "TestMetadata", [](const std::string& instanceName, const YAML::Node& params) {
            return std::make_unique<TestMetadata>(instanceName, params);
        });
    return true;
}();

/// A list of metadata (`items`), each element a TestMetadata built from its map
class TestList : public TRestMetadata {
   public:
    std::vector<TestMetadata> fItems;

    TestList(const std::string& instanceName, const YAML::Node& node) : TRestMetadata(instanceName, node) {
        LoadConfig();
    }

    std::string GetClassName() const override { return "TestList"; }
    void LoadConfig() override {
        UpdateParamsFromYAML<TestList>(fNode);
        UpdateYAMLFromParams<TestList>(fNode);
    }
    void Initialize() override {}
};

const bool kTestListRegistered = [] {
    TRestMetadataFieldRegistry::Instance().RegisterField<TestList>("items", &TestList::fItems);
    return true;
}();

/// A class and a derived one, the fields of the base registered first: the keys written follow the order of
/// the type names (OrderA before OrderZ), not the registration order
class OrderZ : public TRestMetadata {
   public:
    int fZeta = 1;
    std::string GetClassName() const override { return "OrderZ"; }
    void LoadConfig() override {}
    void Initialize() override {}
};
class OrderA : public OrderZ {
   public:
    int fAlpha = 2, fBeta = 3;
    std::string GetClassName() const override { return "OrderA"; }
};

const bool kOrderRegistered = [] {
    auto& fields = TRestMetadataFieldRegistry::Instance();
    fields.RegisterField<OrderZ>("zeta", &OrderZ::fZeta);
    fields.RegisterField<OrderA>("beta", &OrderA::fBeta);
    fields.RegisterField<OrderA>("alpha", &OrderA::fAlpha);
    return true;
}();

/// A base class whose key `colour` was renamed `color` (not versioned: at any version), loaded from its
/// constructor as TRestEventProcess
class VersionedBase : public TRestMetadata {
   public:
    std::string fColor = "red";
    VersionedBase(const std::string& instanceName, const YAML::Node& node)
        : TRestMetadata(instanceName, node) {
        LoadConfig();
    }
    std::string GetClassName() const override { return "VersionedBase"; }
    void UpgradeConfig(YAML::Node& node, int version) const override {
        TRestMetadata::UpgradeConfig(node, version);
        RenameKey(node, "colour", "color");
    }
    void LoadConfig() override { UpdateParamsFromYAML<VersionedBase>(fNode); }
    void Initialize() override {}
};

/// Configuration version 3: `size` renamed `length` in version 2, `old` removed in version 3
class Versioned : public VersionedBase {
   public:
    int fLength = 0;
    Versioned(const std::string& instanceName, const YAML::Node& node) : VersionedBase(instanceName, node) {
        LoadConfig();
    }
    std::string GetClassName() const override { return "Versioned"; }
    int GetConfigVersion() const override { return 3; }
    void UpgradeConfig(YAML::Node& node, int version) const override {
        VersionedBase::UpgradeConfig(node, version);
        if (version < 2) RenameKey(node, "size", "length");
        if (version < 3) RemoveKey(node, "old", "not used");
    }
    void LoadConfig() override {
        VersionedBase::LoadConfig();
        UpdateParamsFromYAML<Versioned>(fNode);
        UpdateYAMLFromParams<Versioned>(fNode);
    }
};

const bool kVersionedRegistered = [] {
    auto& fields = TRestMetadataFieldRegistry::Instance();
    fields.RegisterField<VersionedBase>("color", &VersionedBase::fColor);
    fields.RegisterField<Versioned>("length", &Versioned::fLength);
    MetadataClassRegistry::Instance().Register("Versioned",
                                               [](const std::string& instanceName, const YAML::Node& params) {
                                                   return std::make_unique<Versioned>(instanceName, params);
                                               });
    return true;
}();

/// The message of the exception thrown by f, empty if none
template <typename Function>
std::string ErrorOf(Function f) {
    try {
        f();
    } catch (const std::exception& error) {
        return error.what();
    }
    return "";
}

const char* kTestConfig =
    "class: TestMetadata\n"
    "count: 3\n"
    "energy: 5.9 MeV\n"
    "label: myLabel\n"
    "names: [a, b]\n"
    "weights: {x: 0.5, y: 2}\n";

}  // namespace

TEST(Metadata, RegistryCreatesByClass) {
    ASSERT_TRUE(kTestMetadataRegistered);
    auto& registry = MetadataClassRegistry::Instance();
    EXPECT_TRUE(registry.Contains("TestMetadata"));
    EXPECT_TRUE(registry.Contains("TRestCut"));
    EXPECT_TRUE(registry.Contains("TRestRun"));
    EXPECT_TRUE(registry.Contains("TRestManager"));
    EXPECT_FALSE(registry.Contains("TRestNotAClass"));

    auto metadata = registry.Create("test", YAML::Load(kTestConfig));
    ASSERT_NE(metadata, nullptr);
    EXPECT_EQ(metadata->GetClassName(), "TestMetadata");
    EXPECT_EQ(metadata->GetName(), "test");
    auto* test = dynamic_cast<TestMetadata*>(metadata.get());
    ASSERT_NE(test, nullptr);
    EXPECT_EQ(test->fCount, 3);

    EXPECT_THROW(registry.Create("x", YAML::Load("count: 3")), std::runtime_error);  // no class
    EXPECT_THROW(registry.Create("x", YAML::Load("class: TRestNotAClass")), std::runtime_error);
}

TEST(Metadata, RegisteredFieldsAreRead) {
    TestMetadata test("test", YAML::Load(kTestConfig));
    EXPECT_EQ(test.fCount, 3);
    EXPECT_DOUBLE_EQ(test.fEnergy, 5900.);  // in REST units (keV)
    EXPECT_EQ(test.fLabel, "myLabel");
    EXPECT_EQ(test.fNames, (std::vector<std::string>{"a", "b"}));
    EXPECT_DOUBLE_EQ(test.fWeights.at("y"), 2.);

    // Not given: the default
    TestMetadata defaults("defaults", YAML::Load("class: TestMetadata"));
    EXPECT_EQ(defaults.fCount, 1);
    EXPECT_DOUBLE_EQ(defaults.fEnergy, 2.);
    EXPECT_EQ(defaults.fLabel, "default");
    EXPECT_TRUE(defaults.fNames.empty());

    const auto keys = TRestMetadataFieldRegistry::Instance().GetFieldKeys(&test);
    EXPECT_EQ(keys, (std::set<std::string>{"count", "energy", "label", "names", "weights"}));

    // A value given or the default (in a node not yet written by UpdateYAMLFromParams, which LoadConfig of
    // TestMetadata calls); a key that is not a field is an error
    TestMetadata given("given", YAML::Load("count: 3"));
    given.SetYAMLNode(YAML::Load("count: 3"));
    EXPECT_TRUE(given.IsFieldGiven("count"));
    EXPECT_FALSE(given.IsFieldGiven("energy"));
    EXPECT_THROW(given.IsFieldGiven("cont"), std::logic_error);
}

TEST(Metadata, UnknownKeysThrow) {
    const YAML::Node node = YAML::Load("class: TestMetadata\ncount: 3\nbogus: 1\ntypo: 2\n");
    const std::string message = ErrorOf([&] { MetadataClassRegistry::Instance().Create("test", node); });
    EXPECT_NE(message.find("'bogus'"), std::string::npos) << message;
    EXPECT_NE(message.find("'typo'"), std::string::npos) << message;
    EXPECT_NE(message.find("count"), std::string::npos) << message;  // the valid keys listed

    // Created directly it is not checked until CheckConfig
    TestMetadata test("test", node);
    EXPECT_EQ(test.fCount, 3);
    EXPECT_THROW(test.CheckConfig(), std::runtime_error);

    // class, name, verbose and configVersion are always accepted; not checked when created from a file
    // (check false)
    EXPECT_NO_THROW(MetadataClassRegistry::Instance().Create(
        "test", YAML::Load("class: TestMetadata\nname: other\nverbose: warning\nconfigVersion: 1\n")));
    EXPECT_NO_THROW(MetadataClassRegistry::Instance().Create("TestMetadata", "test", node, false));
}

TEST(Metadata, ConfigVersions) {
    ASSERT_TRUE(kVersionedRegistered);
    auto& registry = MetadataClassRegistry::Instance();
    const auto create = [&registry](const std::string& yaml, bool check = true) {
        return registry.Create("Versioned", "versioned", YAML::Load(yaml), check);
    };
    const auto count = [](const std::string& text, const std::string& word) {
        size_t n = 0;
        for (size_t at = text.find(word); at != std::string::npos; at = text.find(word, at + 1)) n++;
        return n;
    };

    // Without configVersion: version 1, every old key upgraded with one warning each (the base class and
    // the derived one both load the node) and the current version written
    const YAML::Node old = YAML::Load("{class: Versioned, verbose: warning, size: 4, colour: blue, old: 1}");
    ::testing::internal::CaptureStdout();
    std::unique_ptr<TRestMetadata> metadata;
    EXPECT_NO_THROW(metadata = registry.Create("Versioned", "versioned", old));
    const std::string output = ::testing::internal::GetCapturedStdout();
    EXPECT_EQ(count(output, "'size' is now 'length'"), 1u) << output;
    EXPECT_EQ(count(output, "'colour' is now 'color'"), 1u) << output;
    EXPECT_EQ(count(output, "'old' removed"), 1u) << output;
    auto* versioned = dynamic_cast<Versioned*>(metadata.get());
    ASSERT_NE(versioned, nullptr);
    EXPECT_EQ(versioned->fLength, 4);
    EXPECT_EQ(versioned->fColor, "blue");
    EXPECT_FALSE(old["size"] || old["colour"] || old["old"]);
    EXPECT_EQ(old["length"].as<int>(), 4);
    EXPECT_EQ(old["configVersion"].as<int>(), 3);
    // Created directly (no class: the constructor of the base upgrades too)
    EXPECT_EQ(Versioned("v", YAML::Load("{size: 5, colour: blue}")).fLength, 5);

    // Only the changes after its version: in version 2 `size` is unknown, `old` still removed
    EXPECT_THROW(create("{class: Versioned, configVersion: 2, size: 4}"), std::runtime_error);
    EXPECT_NO_THROW(create("{class: Versioned, configVersion: 2, length: 4, old: 1}"));
    // At the current version a removed key is unknown; the changes of the base apply at any version
    EXPECT_THROW(create("{class: Versioned, configVersion: 3, old: 1}"), std::runtime_error);
    metadata = create("{class: Versioned, configVersion: 3, colour: green}");
    EXPECT_EQ(dynamic_cast<Versioned*>(metadata.get())->fColor, "green");

    // The old and the new name: an error
    const std::string both = ErrorOf([&] { create("{class: Versioned, size: 1, length: 2}"); });
    EXPECT_NE(both.find("'size' and 'length'"), std::string::npos) << both;
    // A version that is not a positive integer
    EXPECT_THROW(create("{class: Versioned, configVersion: 0}"), std::runtime_error);
    EXPECT_THROW(create("{class: Versioned, configVersion: two}"), std::runtime_error);

    // Newer than the class: a warning, its version kept; its new keys an error unless created from a file
    const YAML::Node newer = YAML::Load("{class: Versioned, configVersion: 4, length: 2}");
    EXPECT_NO_THROW(registry.Create("Versioned", "versioned", newer));
    EXPECT_EQ(newer["configVersion"].as<int>(), 4);
    EXPECT_THROW(create("{class: Versioned, configVersion: 4, width: 1}"), std::runtime_error);
    EXPECT_NO_THROW(create("{class: Versioned, configVersion: 4, width: 1}", false));
}

TEST(Metadata, InvalidValuesThrow) {
    EXPECT_THROW(TestMetadata("test", YAML::Load("count: many")), std::runtime_error);
    EXPECT_THROW(TestMetadata("test", YAML::Load("energy: 5 apples")), std::runtime_error);
    EXPECT_THROW(TestMetadata("test", YAML::Load("names: {a: 1}")), std::runtime_error);
    const std::string message = ErrorOf([] { TestMetadata("myTest", YAML::Load("count: many")); });
    EXPECT_NE(message.find("myTest"), std::string::npos) << message;
    EXPECT_NE(message.find("count"), std::string::npos) << message;

    // Units of another quantity than those of the field: an error; a plain number is in REST units
    const std::string units = ErrorOf([] { TestMetadata("myTest", YAML::Load("energy: 5 mm")); });
    EXPECT_NE(units.find("'energy'"), std::string::npos) << units;
    EXPECT_NE(units.find("keV"), std::string::npos) << units;
    EXPECT_DOUBLE_EQ(TestMetadata("test", YAML::Load("energy: 5 MeV")).fEnergy, 5000.);
    EXPECT_DOUBLE_EQ(TestMetadata("test", YAML::Load("energy: 5")).fEnergy, 5.);
}

TEST(Metadata, NameAndVerbose) {
    TestMetadata named("instance", YAML::Load("name: custom\nverbose: debug\n"));
    EXPECT_EQ(named.GetName(), "custom");
    EXPECT_EQ(named.GetVerboseLevel(), Level::REST_Debug);
    EXPECT_EQ(named.GetLogContext().level, Level::REST_Debug);

    // Without verbose: the global one, written in the node
    const Level global = TRestLogManager::globalVerboseLevel;
    TestMetadata plain("instance", YAML::Load("count: 2"));
    EXPECT_EQ(plain.GetName(), "instance");
    EXPECT_EQ(plain.GetVerboseLevel(), global);
    EXPECT_EQ(plain.GetYAMLNode()["verbose"].as<std::string>(),
              TRestLogManager::GetStringFromVerbose(global));

    EXPECT_THROW(TestMetadata("instance", YAML::Load("verbose: loud")), std::runtime_error);
}

TEST(Metadata, UpdateYAMLRoundTrip) {
    TestMetadata test("test", YAML::Load(kTestConfig));
    // The node has the values used, units converted
    EXPECT_DOUBLE_EQ(test.GetYAMLNode()["energy"].as<double>(), 5900.);

    test.fCount = 7;
    test.fEnergy = 1.5;
    test.fNames.push_back("c");
    test.fWeights["z"] = 3;
    YAML::Node written(YAML::NodeType::Map);
    test.UpdateYAMLFromParams<TestMetadata>(written);
    EXPECT_EQ(written["count"].as<int>(), 7);
    EXPECT_DOUBLE_EQ(written["energy"].as<double>(), 1.5);
    EXPECT_EQ(written["names"].size(), 3u);

    // Read back from the YAML written (also after a dump)
    TestMetadata copy("copy", YAML::Load(YAML::Dump(written)));
    EXPECT_EQ(copy.fCount, 7);
    EXPECT_DOUBLE_EQ(copy.fEnergy, 1.5);
    EXPECT_EQ(copy.fLabel, "myLabel");
    EXPECT_EQ(copy.fNames, test.fNames);
    EXPECT_EQ(copy.fWeights, test.fWeights);
}

TEST(Metadata, ListOfMetadataWritten) {
    ASSERT_TRUE(kTestListRegistered);
    // A single map: one element, written back in its own node (it stays a map, not a sequence)
    TestList single("list", YAML::Load("class: TestList\nitems: {count: 4}\n"));
    ASSERT_EQ(single.fItems.size(), 1u);
    EXPECT_EQ(single.fItems[0].fCount, 4);
    EXPECT_EQ(single.fItems[0].fLabel, "default");
    single.fItems[0].fCount = 6;
    YAML::Node singleNode = single.GetYAMLNode();
    single.UpdateYAMLFromParams<TestList>(singleNode);
    ASSERT_TRUE(singleNode["items"].IsMap());
    EXPECT_EQ(singleNode["items"]["count"].as<int>(), 6);
    EXPECT_EQ(singleNode["items"]["label"].as<std::string>(), "default");  // the defaults written

    // A sequence: each element with its values, an element added written after them
    TestList list("list", YAML::Load("class: TestList\nitems: [{count: 2}, {count: 3, label: b}]\n"));
    ASSERT_EQ(list.fItems.size(), 2u);
    EXPECT_EQ(list.fItems[1].fLabel, "b");
    list.fItems[1].fCount = 9;
    list.fItems.emplace_back("items", YAML::Load("count: 5"));
    YAML::Node written = list.GetYAMLNode();
    list.UpdateYAMLFromParams<TestList>(written);
    ASSERT_TRUE(written["items"].IsSequence());
    ASSERT_EQ(written["items"].size(), 3u);
    EXPECT_EQ(written["items"][0]["count"].as<int>(), 2);
    EXPECT_EQ(written["items"][1]["count"].as<int>(), 9);
    EXPECT_EQ(written["items"][1]["label"].as<std::string>(), "b");
    EXPECT_EQ(written["items"][2]["count"].as<int>(), 5);

    // Read back from the YAML written
    TestList copy("copy", YAML::Load(YAML::Dump(written)));
    ASSERT_EQ(copy.fItems.size(), 3u);
    EXPECT_EQ(copy.fItems[1].fCount, 9);
    EXPECT_EQ(copy.fItems[2].fCount, 5);

    // Each element must be a map
    EXPECT_THROW(TestList("list", YAML::Load("class: TestList\nitems: [3]\n")), std::runtime_error);
}

TEST(Metadata, KeysWrittenInAFixedOrder) {
    // By class in the order of the type names, in a class in registration order
    ASSERT_TRUE(kOrderRegistered);
    OrderA order;
    YAML::Node written(YAML::NodeType::Map);
    order.UpdateYAMLFromParams<OrderA>(written);
    std::vector<std::string> keys;
    for (const auto& item : written) keys.push_back(item.first.as<std::string>());
    EXPECT_EQ(keys, (std::vector<std::string>{"beta", "alpha", "zeta"}));
    // The keys already in the node keep their place
    YAML::Node existing = YAML::Load("{zeta: 5}");
    order.UpdateYAMLFromParams<OrderA>(existing);
    keys.clear();
    for (const auto& item : existing) keys.push_back(item.first.as<std::string>());
    EXPECT_EQ(keys, (std::vector<std::string>{"zeta", "beta", "alpha"}));
    EXPECT_EQ(existing["zeta"].as<int>(), 1);
}

TEST(Metadata, WriteAndReadFromFile) {
    const fs::path dir = TestUtils::WorkDir();
    const std::string fileName = (dir / "metadata.root").string();

    TestMetadata test("test", YAML::Load(kTestConfig));
    test.fCount = 11;  // written with the current values
    TRestCut cut("fiducial", YAML::Load("class: TRestCut\nconditions: {e: \"ana_energy > 25\"}\n"));
    {
        TFile file(fileName.c_str(), "RECREATE");
        test.WriteMetadata(&file);
        cut.WriteMetadata(&file);
        TRestMetadata::WriteMetadata(&file, "empty", YAML::Node());  // nothing for an empty node
        file.Close();
    }
    {
        TFile file(fileName.c_str(), "READ");
        const YAML::Node node = TRestMetadata::ReadMetadata(&file, "test");
        ASSERT_TRUE(node.IsMap());
        EXPECT_EQ(node["class"].as<std::string>(), "TestMetadata");
        EXPECT_EQ(node["count"].as<int>(), 11);
        EXPECT_DOUBLE_EQ(node["energy"].as<double>(), 5900.);
        EXPECT_EQ(node["configVersion"].as<int>(), 1);  // also the version 1
        EXPECT_TRUE(TRestMetadata::ReadMetadata(&file, "missing").IsNull());
        EXPECT_TRUE(TRestMetadata::ReadMetadata(&file, "empty").IsNull());
        // Read-only file
        EXPECT_THROW(test.WriteMetadata(&file), std::runtime_error);

        // The metadata of the file as objects
        TRestMetadataStore store;
        store.Load(&file);
        EXPECT_EQ(store.GetAll().size(), 2u);
        auto* stored = dynamic_cast<TestMetadata*>(store.Get("test"));
        ASSERT_NE(stored, nullptr);
        EXPECT_EQ(stored->fCount, 11);
        EXPECT_DOUBLE_EQ(stored->fEnergy, 5900.);
        auto* storedCut = dynamic_cast<TRestCut*>(store.GetClass("TRestCut"));
        ASSERT_NE(storedCut, nullptr);
        EXPECT_EQ(storedCut->GetName(), "fiducial");
        EXPECT_EQ(storedCut->GetExpression(), "(ana_energy > 25)");
        EXPECT_EQ(store.GetOfType<TestMetadata>().size(), 1u);
        EXPECT_EQ(store.Get("missing"), nullptr);

        TRestMetadataStore skipped;
        skipped.Load(&file, nullptr, {"TRestCut"});
        EXPECT_EQ(skipped.GetAll().size(), 1u);
        EXPECT_EQ(skipped.GetClass("TRestCut"), nullptr);
        skipped.Clear();
        EXPECT_TRUE(skipped.IsEmpty());
        file.Close();
    }
    EXPECT_THROW(TRestMetadata::WriteMetadata(nullptr, "x", YAML::Load("a: 1")), std::runtime_error);
}

TEST(Metadata, SectionOfFileWithItsParameters) {
    const fs::path dir = TestUtils::WorkDir();
    TestUtils::WriteFile(dir / "cuts.yaml",
                         "parameters:\n"
                         "  threshold: 25\n"
                         "fiducial:\n"
                         "  class: TRestCut\n"
                         "  conditions:\n"
                         "    energy: \"ana_energy > ${PARAM:threshold}\"\n");

    // The parameters of the main configuration are kept
    TRestYAMLUtils::ResolveRefs(YAML::Load("parameters: {main: 1}\nx: \"${PARAM:main}\"\n"));
    TRestCut cut((dir / "cuts.yaml").string(), "fiducial");
    EXPECT_EQ(cut.GetName(), "fiducial");
    EXPECT_EQ(cut.fConditions.at("energy"), "ana_energy > 25");
    const auto parameters = TRestYAMLUtils::GetParameters();
    EXPECT_EQ(parameters.count("main"), 1u);
    EXPECT_EQ(parameters.count("threshold"), 0u);

    // A section not in the file (was an empty metadata without name)
    EXPECT_THROW(TRestCut((dir / "cuts.yaml").string(), "fiducal"), std::runtime_error);
}

TEST(Metadata, ManagerCreatesItsMetadata) {
    const YAML::Node node = YAML::Load(
        "class: TRestManager\n"
        "verbose: warning\n"
        "cutA:\n"
        "  class: TRestCut\n"
        "  conditions: {a: \"x > 1\"}\n"
        "cutB:\n"
        "  class: TRestCut\n"
        "  verbose: debug\n"
        "  conditions: {b: \"y < 2\"}\n"
        "test:\n"
        "  class: TestMetadata\n"
        "  count: 5\n");
    TRestManager manager("manager", node);

    const auto cuts = manager.GetMetadataOfType<TRestCut>();
    ASSERT_EQ(cuts.size(), 2u);
    EXPECT_EQ(cuts[0]->GetName(), "cutA");  // in declaration order
    EXPECT_EQ(cuts[1]->GetName(), "cutB");
    // Without its own verbose, the one of the manager
    EXPECT_EQ(cuts[0]->GetVerboseLevel(), Level::REST_Warning);
    EXPECT_EQ(cuts[1]->GetVerboseLevel(), Level::REST_Debug);

    auto* test = dynamic_cast<TestMetadata*>(manager.GetMetadataClass("TestMetadata"));
    ASSERT_NE(test, nullptr);
    EXPECT_EQ(test->fCount, 5);
    EXPECT_EQ(manager.GetMetadataClass("TRestRun"), nullptr);

    EXPECT_EQ(manager.FindMetadata<TRestCut>("cutB", "test", "cut")->GetName(), "cutB");
    EXPECT_EQ(manager.FindMetadata<TestMetadata>("", "test", "metadata"), test);          // the only one
    EXPECT_THROW(manager.FindMetadata<TRestCut>("", "test", "cut"), std::runtime_error);  // several
    EXPECT_THROW(manager.FindMetadata<TRestCut>("cutC", "test", "cut"), std::runtime_error);
}

TEST(Metadata, ManagerChecksKeys) {
    // A metadata of the manager with an unknown key
    EXPECT_THROW(TRestManager("manager", YAML::Load("cut:\n  class: TRestCut\n  bogus: 1\n")),
                 std::runtime_error);
    // An unknown key of the manager itself (created by class, as restManager does)
    const std::string message = ErrorOf([] {
        MetadataClassRegistry::Instance().Create(
            "manager", YAML::Load("class: TRestManager\nbogus: 1\ncut: {class: TRestCut}\n"));
    });
    EXPECT_NE(message.find("'bogus'"), std::string::npos) << message;
}
