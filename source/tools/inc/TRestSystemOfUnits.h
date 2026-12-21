#ifndef TRESTSYSTEMOFUNITS_H
#define TRESTSYSTEMOFUNITS_H

#include <Math/Vector3D.h>
#include <TMath.h>
#include <yaml-cpp/yaml.h>

#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "TRestLogManager.h"

/// \brief System of units of REST: the values are stored in the REST units keV, us, mm, kg, V, T, bar, rad
/// and MHz (1/us), and the configuration gives them with units ("300 V", "1 kV/cm", "5.9 keV", "100 kHz"),
/// converted with ParseUnit and ParseValueWithUnits (TRestWithUnits for the configuration fields).
///
/// \author Javier Galán <javier.galan@unizar.es>
/// \author Kaixiang Ni
/// \author JuanAn García <juanangp@unizar.es>
namespace REST_Units {

/// Physical quantity of a unit
enum Physical_Unit {
    Energy,
    Time,
    Length,
    Mass,
    Voltage,
    MagneticField,
    Pressure,
    Angle,
    Frequency,
    NOT_A_UNIT = -1
};

/// Units known: symbol -> (quantity, factor to the REST unit of the quantity), e.g. "cm" -> (Length, 10).
/// Constant: read by several threads (use find or at)
inline const std::map<std::string, std::pair<Physical_Unit, double>> REST_Units_Map = {
    // ================== Energy (base = keV) ==================
    {"meV", {Energy, 1e-6}},
    {"eV", {Energy, 1e-3}},
    {"keV", {Energy, 1.}},  // base
    {"MeV", {Energy, 1e3}},
    {"GeV", {Energy, 1e6}},
    {"TeV", {Energy, 1e9}},
    {"J", {Energy, 6.241509e15}},
    {"kJ", {Energy, 6.241509e18}},

    // ================== Time (base = us) ==================
    {"ns", {Time, 1e-3}},
    {"us", {Time, 1.}},  // base
    {"ms", {Time, 1e3}},
    {"s", {Time, 1e6}},
    {"hr", {Time, 3600e6}},
    {"day", {Time, 86400e6}},
    {"yr", {Time, 31557600e6}},

    // ================== Length (base = mm) ==================
    {"nm", {Length, 1e-6}},
    {"um", {Length, 1e-3}},
    {"mm", {Length, 1.}},  // base
    {"cm", {Length, 10.}},
    {"m", {Length, 1000.}},
    {"km", {Length, 1e6}},

    // ================== Mass (base = kg) ==================
    {"mg", {Mass, 1e-6}},
    {"g", {Mass, 1e-3}},
    {"kg", {Mass, 1.}},  // base
    {"ton", {Mass, 1000.}},

    // ================== Voltage (base = V) ==================
    {"mV", {Voltage, 1e-3}},
    {"V", {Voltage, 1.}},  // base
    {"kV", {Voltage, 1000.}},

    // ================== Magnetic field (base = T) ==================
    {"mT", {MagneticField, 1e-3}},
    {"T", {MagneticField, 1.}},  // base
    {"G", {MagneticField, 1e-4}},

    // ================== Pressure (base = bar) ==================
    {"bar", {Pressure, 1.}},  // base
    {"mbar", {Pressure, 1e-3}},
    {"atm", {Pressure, 1.01325}},
    {"Pa", {Pressure, 1e-5}},
    {"kPa", {Pressure, 1e-2}},
    {"MPa", {Pressure, 10.}},
    {"torr", {Pressure, 1.33322e-3}},

    // ================== Angle (base = rad) ==================
    {"rad", {Angle, 1.}},  // base
    {"deg", {Angle, TMath::DegToRad()}},
    {"degree", {Angle, TMath::DegToRad()}},
    {"arcmin", {Angle, TMath::DegToRad() / 60.}},
    {"arcsec", {Angle, TMath::DegToRad() / 3600.}},

    // ======== Frequency and activity (base = MHz = 1/us, the inverse of the time unit) ========
    {"Hz", {Frequency, 1e-6}},
    {"kHz", {Frequency, 1e-3}},
    {"MHz", {Frequency, 1.}},  // base
    {"GHz", {Frequency, 1e3}},
    // Activity: decays per second, as Hz
    {"uBq", {Frequency, 1e-12}},
    {"mBq", {Frequency, 1e-9}},
    {"Bq", {Frequency, 1e-6}},
    {"kBq", {Frequency, 1e-3}},
    {"MBq", {Frequency, 1.}},
};

/// Dimension of a units expression: the exponent of each base quantity (indexed by Physical_Unit, from Energy
/// to Angle); a frequency is a time^-1 (MHz = 1/us), e.g. "V/mm" is Voltage^1 Length^-1
using Dimension = std::array<int, Frequency>;

/// Factor to REST units and dimension of a units expression
struct Units {
    double factor = 1;      ///< Factor to REST units
    Dimension dimension{};  ///< Exponent of each base quantity
};

/// \brief Factor to REST units and dimension of a units expression (e.g. "kV/cm", "keV^2"); 1 and no
/// dimension if empty. Throws std::invalid_argument if a unit is unknown or the expression is not valid.
Units ParseUnits(const std::string& UnitsExpr);

/// A physical quantity, as the dimension of its units packed in an integer (7 bits per exponent), so that
/// it can be a template argument (TRestWithUnits; C++17 has no class template arguments). A base quantity
/// of Physical_Unit converts to it (ToQuantity; Frequency is Time^-1) and quantities combine with * and /,
/// e.g. Voltage / Length / Pressure for a reduced field
enum class Quantity : std::uint64_t {};

/// \brief The dimension of a quantity
constexpr Dimension GetDimension(Quantity quantity) {
    Dimension dimension{};
    const auto code = static_cast<std::uint64_t>(quantity);
    for (size_t i = 0; i < dimension.size(); i++) {
        const int exponent = static_cast<int>((code >> (7 * i)) & 0x7F);
        dimension[i] = exponent < 64 ? exponent : exponent - 128;
    }
    return dimension;
}
/// \brief The quantity of a dimension (exponents from -64 to 63)
constexpr Quantity MakeQuantity(const Dimension& dimension) {
    std::uint64_t code = 0;
    for (size_t i = 0; i < dimension.size(); i++) {
        code |= (static_cast<std::uint64_t>(dimension[i]) & 0x7F) << (7 * i);
    }
    return static_cast<Quantity>(code);
}

/// \brief A base quantity (NOT_A_UNIT: without dimension)
constexpr Quantity ToQuantity(Physical_Unit unit) {
    Dimension dimension{};
    if (unit == Frequency) {
        dimension[Time] = -1;
    } else if (unit != NOT_A_UNIT) {
        dimension[unit] = 1;
    }
    return MakeQuantity(dimension);
}
/// \brief The quantity itself
constexpr Quantity ToQuantity(Quantity quantity) { return quantity; }

/// \brief The product of two quantities (the sum of their dimensions)
constexpr Quantity operator*(Quantity a, Quantity b) {
    Dimension dimension = GetDimension(a);
    const Dimension other = GetDimension(b);
    for (size_t i = 0; i < dimension.size(); i++) dimension[i] += other[i];
    return MakeQuantity(dimension);
}
/// \brief The quotient of two quantities (the difference of their dimensions)
constexpr Quantity operator/(Quantity a, Quantity b) {
    Dimension dimension = GetDimension(a);
    const Dimension other = GetDimension(b);
    for (size_t i = 0; i < dimension.size(); i++) dimension[i] -= other[i];
    return MakeQuantity(dimension);
}
// With a base quantity: a Quantity (not the integer arithmetic of the enumeration)
constexpr Quantity operator*(Physical_Unit a, Physical_Unit b) { return ToQuantity(a) * ToQuantity(b); }
constexpr Quantity operator/(Physical_Unit a, Physical_Unit b) { return ToQuantity(a) / ToQuantity(b); }
constexpr Quantity operator*(Quantity a, Physical_Unit b) { return a * ToQuantity(b); }
constexpr Quantity operator/(Quantity a, Physical_Unit b) { return a / ToQuantity(b); }
constexpr Quantity operator*(Physical_Unit a, Quantity b) { return ToQuantity(a) * b; }
constexpr Quantity operator/(Physical_Unit a, Quantity b) { return ToQuantity(a) / b; }

inline constexpr Quantity Dimensionless{};                   ///< A number without dimension (a direction)
inline constexpr Quantity Velocity = Length / Time;          ///< mm/us
inline constexpr Quantity ElectricField = Voltage / Length;  ///< V/mm
/// Units of any quantity, not checked (e.g. a range of an observable); not combined with others
inline constexpr Quantity AnyQuantity = static_cast<Quantity>(std::uint64_t{1} << 63);

/// \brief The REST units of a quantity, e.g. "V/mm", "mm/us", "MHz" (Time^-1); "" without dimension, "any
/// units" for AnyQuantity
std::string GetRESTUnits(Quantity quantity);

/// \brief Factor to REST units of a units expression (ParseUnits)
double ParseUnit(const std::string& UnitsExpr);

/// \brief A value in REST units written in the SI unit of the quantity (eV, s, m, g, V, T, bar, rad, Hz) with
/// an SI prefix (n, u, m, k, M, G, T) and 2 decimals, e.g. FormatAs(5.9, Energy) = "5.90 keV"; "0" for 0
/// and the plain number for NOT_A_UNIT.
template <typename T>
inline std::string FormatAs(T value, Physical_Unit quantity) {
    double val = static_cast<double>(value);
    if (val == 0.0) return "0";

    std::string baseUnitSymbol;
    double factorToBase = 1.0;

    if (quantity == Energy) {
        baseUnitSymbol = "eV";
        factorToBase = 1.0 / REST_Units_Map.at("eV").second;  // keV -> eV
    } else if (quantity == Time) {
        baseUnitSymbol = "s";
        factorToBase = 1.0 / REST_Units_Map.at("s").second;  // us -> s
    } else if (quantity == Length) {
        baseUnitSymbol = "m";
        factorToBase = 1.0 / REST_Units_Map.at("m").second;  // mm -> m
    } else if (quantity == Voltage) {
        baseUnitSymbol = "V";
        factorToBase = 1.0 / REST_Units_Map.at("V").second;  // V -> V (1.0)
    } else if (quantity == Mass) {
        baseUnitSymbol = "g";
        factorToBase = 1.0 / REST_Units_Map.at("g").second;  // kg -> g
    } else if (quantity == MagneticField) {
        baseUnitSymbol = "T";
        factorToBase = 1.0 / REST_Units_Map.at("T").second;  // T -> T (1.0)
    } else if (quantity == Pressure) {
        baseUnitSymbol = "bar";
        factorToBase = 1.0 / REST_Units_Map.at("bar").second;  // bar -> bar (1.0)
    } else if (quantity == Angle) {
        baseUnitSymbol = "rad";
        factorToBase = 1.0 / REST_Units_Map.at("rad").second;  // rad -> rad (1.0)
    } else if (quantity == Frequency) {
        baseUnitSymbol = "Hz";
        factorToBase = 1.0 / REST_Units_Map.at("Hz").second;  // MHz -> Hz
    } else {
        return std::to_string(val);
    }

    double valueInSI = val * factorToBase;
    const double absValue = std::abs(valueInSI);

    std::string prefix = "";
    double scaleFactor = 1.0;

    if (absValue < 1e-6) {
        prefix = "n";
        scaleFactor = 1e9;
    } else if (absValue < 1e-3) {
        prefix = "u";
        scaleFactor = 1e6;
    } else if (absValue < 1.0) {
        prefix = "m";
        scaleFactor = 1e3;
    } else if (absValue < 1e3) {
        prefix = "";
        scaleFactor = 1.0;
    } else if (absValue < 1e6) {
        prefix = "k";
        scaleFactor = 1e-3;
    } else if (absValue < 1e9) {
        prefix = "M";
        scaleFactor = 1e-6;
    } else if (absValue < 1e12) {
        prefix = "G";
        scaleFactor = 1e-9;
    } else {
        prefix = "T";
        scaleFactor = 1e-12;
    }

    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2) << (valueInSI * scaleFactor) << " " << prefix << baseUnitSymbol;
    return ss.str();
}

/// \brief A vector in REST units as "(x, y, z)", each component with FormatAs
inline std::string FormatAs(const ROOT::Math::XYZVector& vector, Physical_Unit quantity) {
    std::ostringstream ss;
    ss << "(" << FormatAs(vector.X(), quantity) << ", " << FormatAs(vector.Y(), quantity) << ", "
       << FormatAs(vector.Z(), quantity) << ")";
    return ss.str();
}

/// \brief Sets the TGeoManager default units to the Geant4 ones (TGeoManager::kG4Units: mm, MeV, ns) and
/// locks them; also done when the library is loaded. Safe to call multiple times (done once).
/// \return true
bool SetGeoManagerDefaultUnits();

/// \brief Value of a number with optional units (e.g. "300 V", "1 kV/cm", "10eV", "-3.5e2 keV") in REST
/// units.
/// \return nullopt if the text does not start with a number or the text after it is not valid units
/// (ParseUnit), e.g. "5 apples".
std::optional<double> ParseValueWithUnits(const std::string& text);

/// \brief Throws std::invalid_argument if a number with units (e.g. "1 kV") is not of the expected quantity
/// (e.g. Voltage / Length). A plain number (in REST units), a text that is not a number, invalid units (an
/// error of the conversion) and AnyQuantity are not checked.
void CheckDimension(const std::string& text, Quantity expected);

}  // namespace REST_Units

namespace REST_Units {
/// \brief A number of a quantity read from the configuration with optional units, stored in REST units
/// (ParseValueWithUnits); it converts to and from double. Used through TRestWithUnits.
template <Quantity Q>
struct WithUnits {
    double value = 0.0;  ///< Value in REST units

    WithUnits() = default;
    /// \brief A value already in REST units
    WithUnits(double v) : value(v) {}

    /// \brief The value, usable as a double
    operator double&() { return value; }
    /// \brief The value, usable as a double
    operator const double&() const { return value; }
    /// \brief Sets the value (in REST units)
    WithUnits& operator=(double v) {
        value = v;
        return *this;
    }
};
}  // namespace REST_Units

/// \brief A number of a quantity read from the configuration with optional units, e.g. `energy: "5.9 keV"` or
/// `energy: 5.9` (REST units) for a TRestWithUnits<REST_Units::Energy>, stored in REST units; it converts to
/// and from double. The quantity is a base one (REST_Units::Time), a combination (Velocity, Length / Time,
/// ElectricField / Pressure, Dimensionless for a direction) or AnyQuantity. Units of another quantity are an
/// error ("'5 mm' is not in units of keV"). The YAML written back (UpdateYAMLFromParams) is the plain number.
template <auto Q>
using TRestWithUnits = REST_Units::WithUnits<REST_Units::ToQuantity(Q)>;
/// A pair (e.g. a range) of numbers with units of a quantity
template <auto Q>
using TRestPairWithUnits = std::pair<TRestWithUnits<Q>, TRestWithUnits<Q>>;

namespace YAML {
/// \brief yaml-cpp conversion of a number with units: decode checks the quantity of the units, parses them
/// and replaces the node by the plain number in REST units; encode writes the plain number.
///
/// The replacement is done on the node read, although it is given as const (yaml-cpp nodes share their
/// data, so the node of the configuration of the metadata changes too): a field read with units is stored
/// as a plain number in REST units in the YAML of the metadata (fNode, written to the REST files), also by
/// the classes that do not call UpdateYAMLFromParams, so a stored configuration never needs its units again.
template <REST_Units::Quantity Q>
struct convert<REST_Units::WithUnits<Q>> {
    /// \brief Node with the value in REST units
    static Node encode(const REST_Units::WithUnits<Q>& rhs) {
        Node node;
        node = rhs.value;  // Writes back as a clean plain double to the .root file
        return node;
    }

    /// \brief Value of a scalar with optional units; false (yaml-cpp throws) if it is not a number with
    /// valid units. Throws std::invalid_argument if the units are of another quantity.
    static bool decode(const Node& node, REST_Units::WithUnits<Q>& rhs) {
        if (!node || !node.IsScalar()) return false;

        const std::string text = node.as<std::string>();
        REST_Units::CheckDimension(text, Q);
        // Not a number with valid units: false, yaml-cpp throws (TypedBadConversion)
        const auto parsed = REST_Units::ParseValueWithUnits(text);
        if (!parsed) return false;
        const double val = *parsed;
        rhs.value = val;

        // The node read becomes the plain number in REST units (see the class description)
        const_cast<Node&>(node) = val;
        return true;
    }
};
}  // namespace YAML

#endif
