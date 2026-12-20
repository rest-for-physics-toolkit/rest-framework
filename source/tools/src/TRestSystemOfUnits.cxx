#include "TRestSystemOfUnits.h"

#include <TError.h>
#include <TGeoManager.h>

#include <algorithm>
#include <cctype>
#include <locale>
#include <sstream>
#include <stdexcept>

#include "TRestTools.h"

namespace REST_Units {

/// The factor is the product of the factors of the units, each to its exponent (divided after a '/'), and the
/// dimension the sum of their dimensions (a frequency unit counts as time^-1)
Units ParseUnits(const std::string& UnitsExpr) {
    Units units;
    if (UnitsExpr.empty()) return units;

    std::string cleanExpr = TRestTools::CleanExpression(UnitsExpr);

    double totalFactor = 1.0;
    bool currentMultiply = true;

    size_t i = 0;
    while (i < cleanExpr.length()) {
        if (cleanExpr[i] == '*') {
            currentMultiply = true;
            i++;
            continue;
        } else if (cleanExpr[i] == '/') {
            currentMultiply = false;
            i++;
            continue;
        }

        size_t startBase = i;
        while (i < cleanExpr.length() && std::isalpha(static_cast<unsigned char>(cleanExpr[i]))) {
            i++;
        }
        std::string base = cleanExpr.substr(startBase, i - startBase);

        if (base.empty()) {
            throw std::invalid_argument("invalid units '" + UnitsExpr +
                                        "': unexpected character at position " + std::to_string(i) + " of '" +
                                        cleanExpr + "'");
        }

        int exp = 1;
        if (i < cleanExpr.length() && cleanExpr[i] == '^') {
            i++;  // skip the '^'
            size_t startExp = i;
            if (i < cleanExpr.length() && (cleanExpr[i] == '-' || cleanExpr[i] == '+')) {
                i++;
            }
            while (i < cleanExpr.length() && std::isdigit(static_cast<unsigned char>(cleanExpr[i]))) {
                i++;
            }
            try {
                exp = std::stoi(cleanExpr.substr(startExp, i - startExp));
            } catch (...) {
                throw std::invalid_argument("invalid units '" + UnitsExpr + "': invalid exponent");
            }
        }

        auto it = REST_Units_Map.find(base);
        if (it == REST_Units_Map.end()) {
            throw std::invalid_argument("invalid units '" + UnitsExpr + "': unknown unit '" + base + "'");
        }
        const double unitFactor = std::pow(it->second.second, exp);

        if (currentMultiply) {
            totalFactor *= unitFactor;
        } else {
            totalFactor /= unitFactor;
        }
        const int power = currentMultiply ? exp : -exp;
        if (it->second.first == Frequency) {
            units.dimension[Time] -= power;
        } else {
            units.dimension[it->second.first] += power;
        }
    }

    units.factor = totalFactor;
    return units;
}

double ParseUnit(const std::string& UnitsExpr) { return ParseUnits(UnitsExpr).factor; }

namespace {
/// The number at the start of a text (in its units) and the text after it, trimmed; nullopt if the text
/// does not start with a number
std::optional<std::pair<double, std::string>> SplitNumber(const std::string& text) {
    // The longest number at the start: "10eV" is 10 and "eV" (an incomplete exponent is not part of the
    // number), which a stream (>> double) fails to read. Read without the locale (classic). Not
    // std::from_chars: the libc++ of Xcode 16 has no floating point from_chars
    const char* begin = text.data();
    const char* end = text.data() + text.size();
    while (begin != end && std::isspace(static_cast<unsigned char>(*begin))) begin++;
    const auto digits = [end](const char* p) {
        while (p != end && std::isdigit(static_cast<unsigned char>(*p))) p++;
        return p;
    };
    const char* rest = begin;
    if (rest != end && (*rest == '+' || *rest == '-')) rest++;
    const char* mantissa = rest;
    rest = digits(rest);
    bool hasDigits = rest != mantissa;
    if (rest != end && *rest == '.') {
        const char* fraction = rest + 1;
        rest = digits(fraction);
        hasDigits = hasDigits || rest != fraction;
    }
    if (!hasDigits) return std::nullopt;
    if (rest != end && (*rest == 'e' || *rest == 'E')) {
        const char* exponent = rest + 1;
        if (exponent != end && (*exponent == '+' || *exponent == '-')) exponent++;
        const char* exponentEnd = digits(exponent);
        if (exponentEnd != exponent) rest = exponentEnd;
    }
    std::istringstream number(std::string(begin, rest));
    number.imbue(std::locale::classic());
    double value = 0;
    if (!(number >> value)) return std::nullopt;
    return std::make_pair(value, TRestTools::Trim(std::string(rest, end)));
}
}  // namespace

std::optional<double> ParseValueWithUnits(const std::string& text) {
    const auto split = SplitNumber(text);
    if (!split) return std::nullopt;
    double value = split->first;
    if (!split->second.empty()) {
        try {
            value *= ParseUnit(split->second);
        } catch (const std::invalid_argument&) {
            return std::nullopt;
        }
    }
    return value;
}

std::string GetRESTUnits(Quantity quantity) {
    // The REST unit of each base quantity, in the order of Physical_Unit
    static const std::array<std::string, Frequency> kSymbols = {"keV", "us", "mm",  "kg",
                                                                "V",   "T",  "bar", "rad"};
    if (quantity == AnyQuantity) return "any units";
    const Dimension dimension = GetDimension(quantity);
    auto power = [](const std::string& symbol, int exponent) {
        return exponent == 1 ? symbol : symbol + "^" + std::to_string(exponent);
    };
    std::string numerator, denominator;
    for (size_t i = 0; i < dimension.size(); i++) {
        if (dimension[i] > 0) numerator += (numerator.empty() ? "" : "*") + power(kSymbols[i], dimension[i]);
        if (dimension[i] < 0) denominator += "/" + power(kSymbols[i], -dimension[i]);
    }
    if (numerator.empty() && denominator == "/us") return "MHz";
    if (numerator.empty() && !denominator.empty()) numerator = "1";
    return numerator + denominator;
}

void CheckDimension(const std::string& text, Quantity expected) {
    if (expected == AnyQuantity) return;
    const auto split = SplitNumber(text);
    if (!split || split->second.empty()) return;
    Dimension given{};
    try {
        given = ParseUnits(split->second).dimension;
    } catch (const std::invalid_argument&) {
        return;  // Not valid units: the conversion throws
    }
    if (given != GetDimension(expected)) {
        const std::string units = GetRESTUnits(expected);
        const std::string what = units.empty() ? "a number without dimension" : "in units of " + units;
        throw std::invalid_argument("'" + TRestTools::Trim(text) + "' is not " + what);
    }
}

bool SetGeoManagerDefaultUnits() {
    static const bool done = [] {
        // ROOT locks the default units once geometry elements exist. Its message "Changing system of units
        // to Geant4 units" (Info) is not printed: it is expected, at the start of every REST program
        const Int_t errorLevel = gErrorIgnoreLevel;
        gErrorIgnoreLevel = std::max<Int_t>(errorLevel, kWarning);
        TGeoManager::LockDefaultUnits(kFALSE);
        TGeoManager::SetDefaultUnits(TGeoManager::kG4Units);
        TGeoManager::LockDefaultUnits(kTRUE);
        gErrorIgnoreLevel = errorLevel;
        return true;
    }();
    return done;
}

// Also applied when the library is loaded (e.g. from plain ROOT sessions).
static const bool kGeoManagerDefaultUnitsSet = SetGeoManagerDefaultUnits();

}  // namespace REST_Units
