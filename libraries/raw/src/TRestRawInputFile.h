#ifndef REST_TRestRawInputFile
#define REST_TRestRawInputFile

#include <TFile.h>

#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>

#include "TRestRun.h"

/// Input file of the raw readers (internal to the raw library, not installed)
namespace TRestRawInputFile {

/// \brief The file read by a reader: fileName if given (not empty or "Null"), else the input file of the
/// run; throws without one or if its extension is not `extension` (".root", ".aqs")
inline std::string Resolve(const std::string& context, const TRestRun* run, const std::string& extension,
                           const std::string& fileName = "") {
    std::string name = fileName;
    if ((name.empty() || name == "Null") && run) name = run->GetInputFileName();
    if (name.empty() || name == "Null") {
        throw std::runtime_error(context + ": no input file (inputFileName of the TRestRun)");
    }
    if (std::filesystem::path(name).extension() != extension) {
        throw std::runtime_error(context + ": the input file is not a " + extension + " file: " + name);
    }
    return name;
}

/// \brief The ROOT file opened for reading (closed when destroyed); throws if it cannot be opened
inline std::unique_ptr<TFile> OpenRoot(const std::string& context, const std::string& name) {
    std::unique_ptr<TFile> file(TFile::Open(name.c_str(), "READ"));
    if (!file || file->IsZombie()) {
        throw std::runtime_error(context + ": error opening the input file " + name);
    }
    return file;
}

}  // namespace TRestRawInputFile

#endif
