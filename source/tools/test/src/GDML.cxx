/// Unit tests of the GDML parser (TRestGDMLParser.h): the entities of a GDML (files and texts) expanded,
/// the configuration parameters applied to its constants and text entities (Resolve), and written back into
/// the files (UpdateParameters, restG4 --update-gdml), and imported as a TGeo geometry (Import). Small GDML
/// files are written in a work directory per test.

#include <TGeoManager.h>
#include <TGeoVolume.h>
#include <TRestGDMLParser.h>
#include <TRestTools.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <map>
#include <set>
#include <stdexcept>
#include <string>

#include "TestUtils.h"

namespace fs = std::filesystem;
using TestUtils::ReadFile;
using TestUtils::WorkDir;
using TestUtils::WriteFile;

namespace {
/// A GDML with a file entity (materials.xml), a text entity (gasName) and a constant (thickness)
fs::path WriteGeometry(const fs::path& dir) {
    WriteFile(dir / "materials.xml", "<materials><element name=\"Argon\"/></materials>\n");
    WriteFile(dir / "setup.gdml",
              "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
              "<!DOCTYPE gdml [\n"
              "<!ENTITY materials SYSTEM \"materials.xml\">\n"
              "<!ENTITY gasName \"Argon\">\n"
              "]>\n"
              "<gdml>\n"
              "  <define>\n"
              "    <constant name=\"thickness\" value=\"1\"/>\n"
              "    <constant name=\"other\" value=\"7\"/>\n"
              "  </define>\n"
              "  &materials;\n"
              "  <material name=\"&gasName;\"/>\n"
              "</gdml>\n");
    return dir / "setup.gdml";
}
}  // namespace

TEST(GDML, ResolveEntitiesAndDefaults) {
    const fs::path gdml = WriteGeometry(WorkDir());
    std::set<std::string> applied;
    const std::string text = TRestGDMLParser::Resolve(gdml.string(), {}, &applied);

    EXPECT_EQ(text.find("DOCTYPE"), std::string::npos) << text;
    EXPECT_EQ(text.find("&materials;"), std::string::npos) << text;
    EXPECT_NE(text.find("<element name=\"Argon\"/>"), std::string::npos) << text;       // file included
    EXPECT_NE(text.find("<material name=\"Argon\"/>"), std::string::npos) << text;      // text entity
    EXPECT_NE(text.find("name=\"thickness\" value=\"1\""), std::string::npos) << text;  // default kept
    EXPECT_TRUE(applied.empty());
}

TEST(GDML, ResolveWithParameters) {
    const fs::path gdml = WriteGeometry(WorkDir());
    std::set<std::string> applied;
    const std::string text = TRestGDMLParser::Resolve(
        gdml.string(), {{"thickness", "5 um"}, {"gasName", "Xenon"}, {"notInGDML", "1"}}, &applied);

    // A constant: the number in REST units (mm)
    EXPECT_NE(text.find("name=\"thickness\" value=\"0.005\""), std::string::npos) << text;
    EXPECT_NE(text.find("name=\"other\" value=\"7\""), std::string::npos) << text;
    EXPECT_NE(text.find("<material name=\"Xenon\"/>"), std::string::npos) << text;
    EXPECT_EQ(applied, (std::set<std::string>{"thickness", "gasName"}));

    // A constant must be given a number
    EXPECT_THROW(TRestGDMLParser::Resolve(gdml.string(), {{"thickness", "thick"}}), std::runtime_error);
}

TEST(GDML, UpdateParameters) {
    const fs::path gdml = WriteGeometry(WorkDir());
    std::set<std::string> applied;
    TRestGDMLParser::UpdateParameters(gdml.string(), {{"thickness", "2 cm"}, {"gasName", "Neon"}}, &applied);
    EXPECT_EQ(applied, (std::set<std::string>{"thickness", "gasName"}));

    const std::string text = ReadFile(gdml);
    // Only the values change: the DOCTYPE and the references are kept
    EXPECT_NE(text.find("<!ENTITY gasName \"Neon\">"), std::string::npos) << text;
    EXPECT_NE(text.find("name=\"thickness\" value=\"20\""), std::string::npos) << text;
    EXPECT_NE(text.find("&materials;"), std::string::npos) << text;
    EXPECT_NE(text.find("<material name=\"&gasName;\"/>"), std::string::npos) << text;

    // Resolved again: the new defaults
    const std::string resolved = TRestGDMLParser::Resolve(gdml.string(), {});
    EXPECT_NE(resolved.find("<material name=\"Neon\"/>"), std::string::npos) << resolved;

    EXPECT_THROW(TRestGDMLParser::UpdateParameters("https://example.com/setup.gdml", {}), std::runtime_error);
}

TEST(GDML, ImportKeepsTheCurrentGeometry) {
    const fs::path dir = WorkDir();
    WriteFile(dir / "world.gdml",
              "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
              "<gdml>\n"
              "  <define/>\n"
              "  <materials>\n"
              "    <material name=\"Vacuum\" Z=\"1\"><D value=\"1e-25\"/><atom value=\"1.008\"/></material>\n"
              "  </materials>\n"
              "  <solids><box name=\"worldBox\" x=\"100\" y=\"100\" z=\"100\" lunit=\"mm\"/></solids>\n"
              "  <structure>\n"
              "    <volume name=\"World\">\n"
              "      <materialref ref=\"Vacuum\"/><solidref ref=\"worldBox\"/>\n"
              "    </volume>\n"
              "  </structure>\n"
              "  <setup name=\"Default\" version=\"1.0\"><world ref=\"World\"/></setup>\n"
              "</gdml>\n");
    const std::string gdml = (dir / "world.gdml").string();

    // Owned by the caller, deleted with DeleteGeometry
    TRestTools::GeometryPtr first(TRestGDMLParser::Import(gdml));
    ASSERT_NE(first, nullptr);
    ASSERT_NE(first->GetTopVolume(), nullptr);
    // The first one, unless the test program already had a geometry
    TGeoManager* current = gGeoManager;
    ASSERT_NE(current, nullptr);

    // Another import neither deletes nor replaces the current geometry (TOOL-10)
    TRestTools::GeometryPtr second(TRestGDMLParser::Import(gdml));
    ASSERT_NE(second, nullptr);
    EXPECT_NE(second.get(), first.get());
    EXPECT_EQ(gGeoManager, current);
    EXPECT_STREQ(first->GetTopVolume()->GetName(), "World");
    second.reset();
    EXPECT_EQ(gGeoManager, current);
}

TEST(GDML, MissingFile) {
    const fs::path dir = WorkDir();
    EXPECT_THROW(TRestGDMLParser::Resolve((dir / "missing.gdml").string(), {}), std::runtime_error);
    WriteFile(dir / "broken.gdml",
              "<!DOCTYPE gdml [\n<!ENTITY part SYSTEM \"missing.xml\">\n]>\n<gdml>&part;</gdml>\n");
    EXPECT_THROW(TRestGDMLParser::Resolve((dir / "broken.gdml").string(), {}), std::runtime_error);
}
