/// Plot helpers (TRestPlotTools.h): the style and color names and the Evaluator of the {expression|format}
/// of texts, used by TRestAnalysisPlot.

#include "TRestPlotTools.h"

#include <TAttFill.h>
#include <TAttLine.h>
#include <TColor.h>
#include <TFormula.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "TRestLogManager.h"
#include "TRestSystemOfUnits.h"
#include "TRestTools.h"
#include "TRestYAMLUtils.h"

using TRestTools::Trim;

namespace {
/// EColor of Rtypes.h
const std::map<std::string, int> kColors = {
    {"white", kWhite},   {"black", kBlack},   {"gray", kGray},       {"red", kRed},       {"green", kGreen},
    {"blue", kBlue},     {"yellow", kYellow}, {"magenta", kMagenta}, {"cyan", kCyan},     {"orange", kOrange},
    {"spring", kSpring}, {"teal", kTeal},     {"azure", kAzure},     {"violet", kViolet}, {"pink", kPink}};

/// Identifier, possibly with dots (metadata reference, e.g. run.runTag)
const std::string kReferencePattern = R"([A-Za-z_]\w*(?:\.[A-Za-z_]\w*)*)";
const std::regex kReference(kReferencePattern);
/// printf format of a single floating point conversion (flags, width, precision), with text around it
/// (%% for a percent sign): any other conversion (%s, %d, two of them) is undefined behaviour with a double
const std::regex kDoubleFormat(R"((?:[^%]|%%)*%[-+ #0]*\d*(?:\.\d*)?[eEfFgGaA](?:[^%]|%%)*)");
}  // namespace

namespace TRestPlotTools {

/// ELineStyle of TAttLine.h
const std::map<std::string, int> kLineStyles = {
    {"solid", kSolid}, {"dashed", kDashed}, {"dotted", kDotted}, {"dashDotted", kDashDotted}};

/// EFillStyle of TAttFill.h
const std::map<std::string, int> kFillStyles = {
    {"empty", kFEmpty},       {"solid", kFSolid},           {"dotted", kFDotted1},    {"dotted1", kFDotted1},
    {"dotted2", kFDotted2},   {"dotted3", kFDotted3},       {"hatched1", kFHatched1}, {"hatched2", kHatched2},
    {"hatched3", kFHatched3}, {"hatched4", kFHatched4},     {"wicker", kFWicker},     {"scales", kFScales},
    {"bricks", kFBricks},     {"snowflakes", kFSnowflakes}, {"circles", kFCircles},   {"tiles", kFTiles},
    {"mondrian", kFMondrian}, {"diamonds", kFDiamonds},     {"waves1", kFWaves1},     {"dashed", kFDashed1},
    {"dashed1", kFDashed1},   {"dashed2", kFDashed2},       {"alhambra", kFAlhambra}, {"waves2", kFWaves2},
    {"stars1", kFStars1},     {"stars2", kFStars2},         {"pyramids", kFPyramids}, {"frieze", kFFrieze},
    {"metopes", kFMetopes}};

/// Statistic of an observable, e.g. mean(trackLineAnalysis_Angle); a whole word (not fmax(x))
const std::regex kStatistic(R"(\b(mean|sigma|min|max)\s*\(\s*([A-Za-z_]\w*)\s*\))");
/// Column types of the statistics (Mean, StdDev, Min, Max of a scalar number)
const std::set<std::string> kScalarTypes = {"double",  "Double_t",  "float",          "Float_t",
                                            "int",     "Int_t",     "unsigned int",   "UInt_t",
                                            "long",    "Long_t",    "Long64_t",       "unsigned long",
                                            "ULong_t", "ULong64_t", "long long",      "unsigned long long",
                                            "short",   "Short_t",   "unsigned short", "UShort_t",
                                            "bool",    "Bool_t",    "char",           "Char_t"};

/// Number, name of the map or default (with a warning)
int ParseStyle(const std::string& value, const std::map<std::string, int>& names, int defaultValue) {
    if (value.empty()) return defaultValue;
    if (TRestTools::isANumber(value)) return std::stoi(value);
    const auto it = names.find(value);
    if (it != names.end()) return it->second;
    RESTWarning << "TRestPlotTools: unknown style " << value << RESTendl;
    return defaultValue;
}

/// Number, #rrggbb or name (red, kRed) with an optional offset (kRed+2)
int ParseColor(const std::string& value, int defaultValue) {
    if (value.empty()) return defaultValue;
    if (value[0] == '#') return TColor::GetColor(value.c_str());
    if (TRestTools::isANumber(value)) return std::stoi(value);
    const size_t sign = value.find_first_of("+-");
    std::string name = TRestTools::ToLower(Trim(value.substr(0, sign)));
    if (name.size() > 1 && name[0] == 'k') name = name.substr(1);
    const auto it = kColors.find(name);
    if (it == kColors.end()) {
        RESTWarning << "TRestPlotTools: unknown color " << value << RESTendl;
        return defaultValue;
    }
    if (sign == std::string::npos) return it->second;
    return it->second + std::stoi(value.substr(sign));
}

std::string Evaluator::Replace(const std::string& text) const {
    return TRestTools::ReplaceDelimited(text, '{', '}', [this](const std::string& content) {
        std::string expression = content;
        std::string format;
        // The last '|' that is not part of ||
        const size_t bar = expression.rfind('|');
        if (bar != std::string::npos && (bar == 0 || expression[bar - 1] != '|')) {
            format = Trim(expression.substr(bar + 1));
            expression = expression.substr(0, bar);
        }
        return std::optional<std::string>(Value(Trim(expression), format));
    });
}

std::optional<double> Evaluator::Evaluate(const std::string& expression) const {
    // Statistics first: their observable is not a reference
    std::string withStatistics;
    size_t last = 0;
    for (auto it = std::sregex_iterator(expression.begin(), expression.end(), kStatistic);
         it != std::sregex_iterator(); ++it) {
        const auto value = statistics.find((*it)[1].str() + "(" + (*it)[2].str() + ")");
        if (value == statistics.end()) return std::nullopt;
        withStatistics += expression.substr(last, it->position() - last) + Number(value->second);
        last = it->position() + it->length();
    }
    withStatistics += expression.substr(last);

    // References with a value; the rest (functions, e.g. sqrt or TMath::Pi) are left to TFormula
    bool valid = true;
    const std::string formula = TRestTools::ReplaceIdentifiers(
        withStatistics, kReferencePattern, [&](const std::string& reference) -> std::optional<std::string> {
            const auto number = numbers.find(reference);
            if (number != numbers.end()) return Number(number->second);
            const auto text = Lookup(reference);
            // A metadata reference (instance.key) not found: not
            // evaluated (TFormula would fail with errors of cling)
            if (!text && reference.find('.') != std::string::npos) valid = false;
            if (!text) return std::nullopt;
            const auto value = REST_Units::ParseValueWithUnits(*text);
            if (!value) valid = false;
            return value ? Number(*value) : *text;
        });
    if (!valid) return std::nullopt;

    // A single finite number (e.g. {entries}): its value, without compiling a TFormula (JIT of cling)
    {
        std::string number = Trim(formula);
        if (number.size() > 2 && number.front() == '(' && number.back() == ')') {
            number = number.substr(1, number.size() - 2);
        }
        char* end = nullptr;
        const double value = std::strtod(number.c_str(), &end);
        if (!number.empty() && end != nullptr && *end == '\0' && std::isfinite(value) &&
            number.find_first_not_of("0123456789+-.eE") == std::string::npos)
            return value;
    }

    TFormula function("TRestPlotTools", formula.c_str(), false);
    if (!function.IsValid()) return std::nullopt;
    return function.Eval(0);
}

std::string Evaluator::Number(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    std::string number = buffer;
    // A double literal: TFormula compiles the expression as C++, (3)/(5) would be an integer division
    if (std::isfinite(value) && number.find_first_of(".e") == std::string::npos) number += ".";
    return "(" + number + ")";
}

std::optional<std::string> Evaluator::Lookup(const std::string& reference) const {
    const auto text = texts.find(reference);
    if (text != texts.end()) return text->second;
    const size_t dot = reference.find('.');
    if (dot == std::string::npos) return std::nullopt;

    // The run of the file whatever its instance name (run.runInfo.key: its runInfo)
    const std::string instance = reference.substr(0, dot);
    YAML::Node node;
    if (instance == "run") {
        node.reset(run);
    } else if (metadata && metadata->count(instance)) {
        node.reset(metadata->at(instance));
    }
    if (!node) return std::nullopt;
    node.reset(TRestYAMLUtils::GetNodeAtPath(node, reference.substr(dot + 1)));
    if (!node || !node.IsScalar()) return std::nullopt;
    return node.as<std::string>();
}

std::string Evaluator::Format(double value, const std::string& format) const {
    char buffer[128];
    const bool printfFormat = format.find('%') != std::string::npos;
    if (printfFormat && std::regex_match(format, kDoubleFormat)) {
        std::snprintf(buffer, sizeof(buffer), format.c_str(), value);
    } else if (printfFormat) {
        // Taken from the YAML: only a conversion of a double is safe
        RESTWarning << "TRestPlotTools: format " << format
                    << " is not a single conversion of a number (%e, %f, %g or %a with flags, width "
                       "and precision), the default used"
                    << RESTendl;
        std::snprintf(buffer, sizeof(buffer), "%.*g", precision, value);
    } else if (format.empty() && value == std::round(value) && std::abs(value) < 1e15) {
        // Integers (e.g. entries) without exponent
        std::snprintf(buffer, sizeof(buffer), "%.0f", value);
    } else {
        int digits = precision;
        if (!format.empty()) {
            if (TRestTools::isANumber(format)) {
                // Significant digits of a double: 1 to 17 (more than two characters: 17)
                digits = format.size() > 2 ? 17 : std::clamp(std::stoi(format), 1, 17);
            } else {
                RESTWarning << "TRestPlotTools: unknown format " << format << RESTendl;
            }
        }
        std::snprintf(buffer, sizeof(buffer), "%.*g", digits, value);
    }
    return buffer;
}

std::string Evaluator::Value(const std::string& expression, const std::string& format) const {
    // A single reference to a text is written as it is (formatted if it is a number and has format)
    if (std::regex_match(expression, kReference) && !numbers.count(expression)) {
        if (const auto text = Lookup(expression)) {
            const auto number = format.empty() ? std::nullopt : REST_Units::ParseValueWithUnits(*text);
            return number ? Format(*number, format) : *text;
        }
    }
    if (const auto value = Evaluate(expression)) return Format(*value, format);
    RESTWarning << "TRestPlotTools: cannot evaluate {" << expression << "}" << RESTendl;
    return "?";
}

}  // namespace TRestPlotTools
