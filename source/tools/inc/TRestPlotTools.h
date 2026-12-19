#ifndef REST_TRestPlotTools
#define REST_TRestPlotTools

#include <yaml-cpp/yaml.h>

#include <map>
#include <optional>
#include <regex>
#include <set>
#include <string>

/// \brief Plot helpers: line and fill styles and colors by name, and the Evaluator of the
/// {expression|format} of texts (numbers, texts, statistics of observables and metadata references). Used
/// by TRestAnalysisPlot (labels, output file names and scales); available to the macros.
///
/// \author JuanAn García <juanangp@unizar.es>
namespace TRestPlotTools {

/// Line styles by name (ELineStyle of TAttLine.h)
extern const std::map<std::string, int> kLineStyles;
/// Fill styles by name (EFillStyle of TAttFill.h)
extern const std::map<std::string, int> kFillStyles;
/// Statistic of an observable in a label, e.g. mean(trackLineAnalysis_Angle): function and column
extern const std::regex kStatistic;
/// Column types of the statistics (Mean, StdDev, Min, Max of a scalar number)
extern const std::set<std::string> kScalarTypes;

/// \brief A style: a number, a name of `names` or `defaultValue` (empty, or unknown with a warning)
int ParseStyle(const std::string& value, const std::map<std::string, int>& names, int defaultValue);
/// \brief A color: a number, #rrggbb or a name (red, kRed) with an optional offset (kRed+2); `defaultValue`
/// if empty, or unknown with a warning
int ParseColor(const std::string& value, int defaultValue);

/// \brief Values of the {expression|format} of the labels, output file names and scales: numbers and texts
/// by name, statistics of the observables and the metadata of the input ({instance.key}, {run.key})
class Evaluator {
   public:
    /// Metadata of the first file by instance name, and its TRestRun
    const std::map<std::string, YAML::Node>* metadata = nullptr;
    YAML::Node run;
    std::map<std::string, double> numbers;
    std::map<std::string, std::string> texts;
    /// Statistics of the observables, e.g. "mean(trackLineAnalysis_Angle)"
    std::map<std::string, double> statistics;
    /// Significant digits of a number without format
    int precision = 3;

    /// \brief The text with its {expression|format} replaced ("?" for an expression not evaluated)
    std::string Replace(const std::string& text) const;
    /// \brief Numerical value of an expression (TFormula of the numbers, statistics and references), nullopt
    /// if it cannot be evaluated
    std::optional<double> Evaluate(const std::string& expression) const;

   private:
    /// A number as a double literal of TFormula, in parentheses
    static std::string Number(double value);
    /// Text of a variable or a metadata reference (instance.key...), nullopt if none
    std::optional<std::string> Lookup(const std::string& reference) const;
    /// A number with a format: significant digits, a printf conversion of a double, or the precision
    std::string Format(double value, const std::string& format) const;
    /// The value of an expression, formatted: a single reference to a text as it is
    std::string Value(const std::string& expression, const std::string& format) const;
};

}  // namespace TRestPlotTools

#endif
