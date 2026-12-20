/// Unit tests of the system of units (TRestSystemOfUnits.h): REST_Units::ParseUnit, ParseUnits, the
/// quantities and CheckDimension, ParseValueWithUnits, FormatAs, the TRestWithUnits configuration type
/// (yaml-cpp conversion) and the constants of TRestConstants.h. Everything in memory.

#include <Math/Vector3D.h>
#include <TMath.h>
#include <TRestConstants.h>
#include <TRestSystemOfUnits.h>
#include <TRestYAMLUtils.h>
#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

#include <cmath>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

using namespace REST_Units;

TEST(Units, ParseUnitFactors) {
    // REST units: keV, us, mm, kg, V, T, bar, rad, MHz (1/us)
    EXPECT_DOUBLE_EQ(ParseUnit("keV"), 1.);
    EXPECT_DOUBLE_EQ(ParseUnit("MeV"), 1e3);
    EXPECT_DOUBLE_EQ(ParseUnit("eV"), 1e-3);
    EXPECT_DOUBLE_EQ(ParseUnit("cm"), 10.);
    EXPECT_DOUBLE_EQ(ParseUnit("m"), 1000.);
    EXPECT_DOUBLE_EQ(ParseUnit("ns"), 1e-3);
    EXPECT_DOUBLE_EQ(ParseUnit("s"), 1e6);
    EXPECT_DOUBLE_EQ(ParseUnit("mbar"), 1e-3);
    EXPECT_DOUBLE_EQ(ParseUnit("G"), 1e-4);
    EXPECT_DOUBLE_EQ(ParseUnit("deg"), TMath::DegToRad());
    EXPECT_DOUBLE_EQ(ParseUnit("kHz"), 1e-3);
    EXPECT_DOUBLE_EQ(ParseUnit("kHz") * ParseUnit("ms"), 1.);  // a rate times a time
    EXPECT_DOUBLE_EQ(ParseUnit("Bq"), ParseUnit("Hz"));        // an activity, decays per second
    EXPECT_DOUBLE_EQ(ParseUnit("mBq") * ParseUnit("s"), 1e-3);
    // Empty: no units
    EXPECT_DOUBLE_EQ(ParseUnit(""), 1.);
}

TEST(Units, ParseUnitExpressions) {
    EXPECT_DOUBLE_EQ(ParseUnit("kV/cm"), 100.);
    EXPECT_DOUBLE_EQ(ParseUnit("V / cm"), 0.1);  // whitespace ignored
    EXPECT_DOUBLE_EQ(ParseUnit("m^2"), 1e6);
    EXPECT_DOUBLE_EQ(ParseUnit("cm^-1"), 0.1);
    EXPECT_DOUBLE_EQ(ParseUnit("keV*us"), 1.);
    EXPECT_DOUBLE_EQ(ParseUnit("mm/us"), 1.);
}

TEST(Units, ParseUnitInvalid) {
    EXPECT_THROW(ParseUnit("apples"), std::invalid_argument);
    EXPECT_THROW(ParseUnit("2cm"), std::invalid_argument);   // a number is not a unit
    EXPECT_THROW(ParseUnit("cm^x"), std::invalid_argument);  // invalid exponent
    EXPECT_THROW(ParseUnit("kev"), std::invalid_argument);   // case sensitive
}

TEST(Units, Quantities) {
    auto quantity = [](const std::string& units) { return MakeQuantity(ParseUnits(units).dimension); };
    EXPECT_DOUBLE_EQ(ParseUnits("kV/cm").factor, 100.);
    EXPECT_EQ(quantity("kV/cm"), Voltage / Length);
    EXPECT_EQ(quantity("kV/cm"), ElectricField);
    EXPECT_EQ(quantity("mm/ns"), Velocity);
    EXPECT_EQ(quantity("kV/cm/bar"), Voltage / Length / Pressure);
    EXPECT_EQ(quantity("mm/MeV"), Length / Energy);
    EXPECT_EQ(quantity("Bq"), ToQuantity(Frequency));
    EXPECT_EQ(Frequency * Time, Dimensionless);  // a frequency is a time^-1
    EXPECT_EQ(quantity("m^2"), Length * Length);
    EXPECT_EQ(quantity(""), Dimensionless);
    EXPECT_NE(quantity("keV"), ToQuantity(Length));
    EXPECT_NE(quantity("V"), ElectricField);
    // The exponents packed in the quantity, negative ones included
    EXPECT_EQ(GetDimension(Velocity)[Length], 1);
    EXPECT_EQ(GetDimension(Velocity)[Time], -1);
    EXPECT_EQ(GetDimension(Length * Length / Time / Time / Time)[Time], -3);
    EXPECT_EQ(MakeQuantity(GetDimension(ElectricField / Pressure)), ElectricField / Pressure);

    // The REST units of a quantity
    EXPECT_EQ(GetRESTUnits(ElectricField / Pressure), "V/mm/bar");
    EXPECT_EQ(GetRESTUnits(Velocity), "mm/us");
    EXPECT_EQ(GetRESTUnits(ToQuantity(Frequency)), "MHz");
    EXPECT_EQ(GetRESTUnits(Length * Length / Time), "mm^2/us");
    EXPECT_EQ(GetRESTUnits(Dimensionless), "");

    // A number with units of another quantity throws; a plain number (REST units), a text that is not a
    // number, invalid units (left to the conversion) and AnyQuantity are not checked
    EXPECT_NO_THROW(CheckDimension("1 kV/cm", ElectricField));
    EXPECT_THROW(CheckDimension("1 kV", ElectricField), std::invalid_argument);
    EXPECT_THROW(CheckDimension("2 mm", Velocity), std::invalid_argument);
    EXPECT_NO_THROW(CheckDimension("5", ElectricField));
    EXPECT_NO_THROW(CheckDimension("90 deg", ToQuantity(Angle)));
    EXPECT_NO_THROW(CheckDimension("100 kHz", ToQuantity(Frequency)));
    EXPECT_NO_THROW(CheckDimension("5 apples", ToQuantity(Energy)));
    EXPECT_NO_THROW(CheckDimension("gamma", ToQuantity(Energy)));
    EXPECT_NO_THROW(CheckDimension("1 mm/cm", Dimensionless));
    EXPECT_THROW(CheckDimension("1 mm", Dimensionless), std::invalid_argument);
    EXPECT_NO_THROW(CheckDimension("1 mm", AnyQuantity));
    try {
        CheckDimension("1 kV", ElectricField);
    } catch (const std::invalid_argument& error) {
        EXPECT_EQ(std::string(error.what()), "'1 kV' is not in units of V/mm");
    }
}

TEST(Units, WithUnitsYAML) {
    const YAML::Node node = YAML::Load(
        "energy: 5.9 keV\n"
        "voltage: 1 kV\n"
        "plain: 42\n"
        "wrong: 5 apples\n"
        "field: 1 kV\n"
        "any: 1 kV\n"
        "lengths: [1 cm, 2 keV]\n");
    EXPECT_DOUBLE_EQ(node["energy"].as<TRestWithUnits<Energy>>(), 5.9);
    EXPECT_DOUBLE_EQ(TRestYAMLUtils::GetParam<TRestWithUnits<Voltage>>(node, "voltage"), 1000.);
    EXPECT_DOUBLE_EQ(node["plain"].as<TRestWithUnits<Energy>>(), 42.);
    using LengthValue = TRestWithUnits<Length>;
    EXPECT_DOUBLE_EQ(TRestYAMLUtils::GetParam<LengthValue>(node, "missing", LengthValue(3.)), 3.);
    EXPECT_THROW(node["wrong"].as<TRestWithUnits<Energy>>(), YAML::BadConversion);

    // Units of another quantity: an error with the units expected, also in a sequence; none with AnyQuantity.
    // Keys not read before: reading one replaces it by the plain number in REST units
    EXPECT_THROW(node["field"].as<TRestWithUnits<Energy>>(), std::invalid_argument);
    EXPECT_THROW(node["lengths"].as<std::vector<LengthValue>>(), std::invalid_argument);
    EXPECT_DOUBLE_EQ(node["any"].as<TRestWithUnits<AnyQuantity>>(), 1000.);

    // One type per quantity, however it is written
    static_assert(std::is_same_v<TRestWithUnits<Length / Time>, TRestWithUnits<Velocity>>);
    static_assert(std::is_same_v<TRestWithUnits<Frequency>, TRestWithUnits<Dimensionless / Time>>);
    static_assert(!std::is_same_v<TRestWithUnits<Length>, TRestWithUnits<Time>>);

    // Written back as the plain number in REST units
    YAML::Node out;
    out["value"] = TRestWithUnits<Energy>(2.5);
    EXPECT_DOUBLE_EQ(out["value"].as<double>(), 2.5);

    // Usable as a double
    TRestWithUnits<Energy> withUnits;
    withUnits = 4.;
    const double doubled = withUnits * 2;
    EXPECT_DOUBLE_EQ(doubled, 8.);
}

TEST(Units, Constants) {
    EXPECT_TRUE(std::isnan(TRestConstants::REST_nan));
    EXPECT_TRUE(std::isnan(TRestConstants::REST_nan_f));
    EXPECT_DOUBLE_EQ(TRestConstants::lightSpeed, 2.99792458E8);
    EXPECT_GT(TRestConstants::hBar, 0.);
}
