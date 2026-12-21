#include "TRestTools.h"

#include <TClass.h>
#include <TFile.h>
#include <TGeoManager.h>
#include <TGeoMatrix.h>
#include <TGeoNode.h>
#include <TGeoVolume.h>
#include <TKey.h>
#include <TMD5.h>
#include <TObjString.h>
#include <TObject.h>
#include <sys/file.h>
#include <unistd.h>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

#include "TRestLogManager.h"
#include "TRestSystemOfUnits.h"

namespace fs = std::filesystem;

std::vector<std::string> TRestTools::GetFilesMatchingPattern(const std::string& filePattern) {
    std::vector<std::string> outputFileNames;

    if (filePattern.empty()) {
        RESTWarning << "Warning pattern cannot be empty" << RESTendl;
        return outputFileNames;
    }

    fs::path path(filePattern);

    // Separate path and file pattern
    fs::path directory = path.parent_path();
    std::string filenamePattern = path.filename().string();

    if (directory.empty()) {
        directory = ".";  // Use current directory if path is missing
    }

    std::regex regex_pattern(TRestTools::PatternToRegex(filenamePattern), std::regex::icase);

    // A directory that cannot be read (e.g. it does not exist) has no files: the callers report it
    std::error_code error;
    fs::directory_iterator it(directory, error);
    for (const fs::directory_iterator end; !error && it != end; it.increment(error)) {
        std::error_code status;
        if (!it->is_regular_file(status)) continue;
        if (std::regex_match(it->path().filename().string(), regex_pattern)) {
            outputFileNames.push_back(it->path().string());
        }
    }
    if (error) {
        RESTWarning << "GetFilesMatchingPattern: cannot read the directory " << directory.string() << " ("
                    << error.message() << ")" << RESTendl;
    }
    // Sorted: the directory order depends on the file system
    std::sort(outputFileNames.begin(), outputFileNames.end());
    return outputFileNames;
}

bool TRestTools::StringToBool(std::string booleanString) {
    // Convert the full string to uppercase in a single pass.
    std::transform(booleanString.begin(), booleanString.end(), booleanString.begin(), ::toupper);

    return booleanString == "TRUE" || booleanString == "ON" || booleanString == "1";
}

std::pair<std::string, std::string> TRestTools::SeparatePathAndName(const std::string& fullname) {
    fs::path path(fullname);
    return {path.parent_path().string(), path.filename().string()};
}

std::string TRestTools::GetTimeStampFromUnixTime(const double tm) {
    char tmpstm[32];  //"YYYY-MM-DD HH:MM:SS" + \0 (more for years > 9999)
    std::time_t time = static_cast<std::time_t>(tm);

    // localtime_r: std::localtime uses a static buffer (not thread safe)
    std::tm local{};
    if (!localtime_r(&time, &local)) return "";
    if (std::strftime(tmpstm, sizeof(tmpstm), "%Y-%m-%d %H:%M:%S", &local) == 0) return "";

    return std::string(tmpstm);
}

double TRestTools::GetCurrentTime() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::system_clock::now().time_since_epoch())
               .count() /
           1.e6;
}

double TRestTools::StringToTimeStamp(const std::string& date) {
    std::tm time{};
    const char separator = date.find('/') != std::string::npos ? '/' : '-';
    const std::string format = std::string("%d") + separator + "%d" + separator + "%d %d:%d:%d";
    const int fields = std::sscanf(date.c_str(), format.c_str(), &time.tm_year, &time.tm_mon, &time.tm_mday,
                                   &time.tm_hour, &time.tm_min, &time.tm_sec);
    if (fields != 3 && fields != 5 && fields != 6) {
        throw std::runtime_error("TRestTools::StringToTimeStamp: not a valid date \"" + date +
                                 "\" (YYYY/MM/DD or YYYY-MM-DD, optionally HH:MM or HH:MM:SS)");
    }
    time.tm_year -= 1900;
    time.tm_mon--;
    time.tm_isdst = -1;
    return static_cast<double>(std::mktime(&time));
}

bool TRestTools::fileExists(const std::string& filename) {
    // Without throwing: a name that cannot be a file (e.g. too long, a restRoot -e command) does not exist
    std::error_code error;
    return std::filesystem::exists(filename, error);
}

std::string TRestTools::GetFullPath(const std::string& filename) {
    std::string targetPath = filename.empty() ? "." : filename;

    try {
        // Convert the input string into a standard filesystem path
        std::filesystem::path relativePath(targetPath);
        // Convert the relative path to an absolute path
        std::filesystem::path absolutePath = std::filesystem::absolute(relativePath).lexically_normal();
        // Convert the absolute path back to a standard string and return it
        return absolutePath.string();
    } catch (const std::filesystem::filesystem_error& e) {
        // Fallback or error logging can be placed here if needed
        // For now, it returns an empty string if an unexpected filesystem error occurs
        return "";
    }
}

bool TRestTools::isRootFile(const std::string& filename) {
    if (!TRestTools::fileExists(filename)) {
        return false;
    }

    std::ifstream file(filename, std::ios::binary);
    if (!file.is_open()) {
        return false;
    }

    char magic[4];
    file.read(magic, 4);

    if (!file) {
        return false;
    }

    return (magic[0] == 'r' && magic[1] == 'o' && magic[2] == 'o' && magic[3] == 't');
}

bool TRestTools::isValidTRestRun(const std::string& filename, bool quiet) {
    if (!TRestTools::isRootFile(filename)) return false;

    std::unique_ptr<TFile> file(TFile::Open(filename.c_str(), "READ"));
    if (!file || file->IsZombie()) {
        if (!quiet) RESTError << "isValidTRestRun: " << filename << " is zombie or invalid" << RESTendl;
        return false;
    }

    TObject* analysisTree = file->Get("AnalysisTree");
    if (!analysisTree) {
        if (!quiet) RESTWarning << "isValidTRestRun: " << filename << ": AnalysisTree not found" << RESTendl;
        file->Close();
        return false;
    }

    TDirectory* metadataDir = file->GetDirectory("RESTMetadataStore");
    if (!metadataDir) {
        if (!quiet) {
            RESTWarning << "isValidTRestRun: " << filename << ": no RESTMetadataStore directory" << RESTendl;
        }
        file->Close();
        return false;
    }

    metadataDir->cd();

    TList* keysInDir = metadataDir->GetListOfKeys();
    bool hasRestRunMetadata = false;

    if (keysInDir) {
        for (int i = 0; i < keysInDir->GetEntries(); ++i) {
            TKey* key = dynamic_cast<TKey*>(keysInDir->At(i));
            if (!key) continue;

            std::string instanceName = key->GetName();

            // Only the TObjString (YAML) are read, owned here
            if (std::string(key->GetClassName()) != "TObjString") continue;
            std::unique_ptr<TObjString> yamlObj(metadataDir->Get<TObjString>(instanceName.c_str()));
            if (!yamlObj) continue;

            try {
                YAML::Node testConfig = YAML::Load(yamlObj->GetString().Data());
                if (testConfig && testConfig.IsMap() && testConfig["class"] &&
                    testConfig["class"].as<std::string>() == "TRestRun") {
                    hasRestRunMetadata = true;
                    break;
                }
            } catch (const YAML::Exception&) {
                // Not valid YAML metadata: ignored
            }
        }
    }
    if (!hasRestRunMetadata && !quiet) {
        RESTWarning << "isValidTRestRun: " << filename << ": no valid TRestRun metadata" << RESTendl;
    }

    file->Close();
    return hasRestRunMetadata;
}

bool TRestTools::isDataSet(const std::string& filename) {
    if (!TRestTools::isRootFile(filename)) return false;
    std::unique_ptr<TFile> file(TFile::Open(filename.c_str(), "READ"));
    if (!file || file->IsZombie()) return false;
    // The runs of the dataset (TRestDataSet), a TObjString
    std::unique_ptr<TObjString> runs(file->Get<TObjString>("RESTDataSetInfo"));
    return file->GetKey("AnalysisTree") && runs;
}

namespace {
/// Reading a TGeoManager deletes gGeoManager (TGeoManager::Init) and makes it the current one: the readings
/// are serialized and gGeoManager is kept. Recursive: also held around the navigation of a geometry and the
/// setup of the threads of restManager (GetGeometryMutex), which read geometries
std::recursive_mutex gGeometryMutex;

/// Reads the geometry with gGeoManager kept (it becomes the geometry read only if there was none); the
/// caller holds gGeometryMutex
TGeoManager* ReadGeometryLocked(TDirectory* folder, const std::string& key) {
    TGeoManager* currentGeometry = gGeoManager;
    gGeoManager = nullptr;
    TGeoManager* geometry = nullptr;
    folder->GetObject(key.c_str(), geometry);
    gGeoManager = currentGeometry ? currentGeometry : geometry;
    return geometry;
}

/// Deletes a geometry keeping gGeoManager and gGeoIdentity (~TGeoManager sets both to nullptr) unless it was
/// the current one; the caller holds gGeometryMutex
void DeleteGeometryLocked(TGeoManager* geometry) {
    if (!geometry) return;
    TGeoManager* currentGeometry = gGeoManager;
    TGeoIdentity* currentIdentity = gGeoIdentity;
    // gGeoIdentity is a matrix of a geometry (e.g. the last one read): it dies with it
    const TObjArray* matrices = geometry->GetListOfMatrices();
    const bool ownsIdentity = currentIdentity && matrices && matrices->IndexOf(currentIdentity) >= 0;
    delete geometry;
    if (currentGeometry == geometry) return;
    gGeoManager = currentGeometry;
    if (!ownsIdentity) {
        gGeoIdentity = currentIdentity;
    } else if (currentGeometry && currentGeometry->GetListOfMatrices() &&
               currentGeometry->GetListOfMatrices()->GetEntriesFast() > 0) {
        gGeoIdentity = dynamic_cast<TGeoIdentity*>(currentGeometry->GetListOfMatrices()->At(0));
    }
}
}  // namespace

void TRestTools::CopyDirectory(TDirectory* source, TDirectory* target) {
    if (!source || !target) return;
    for (auto* object : *source->GetListOfKeys()) {
        auto* key = static_cast<TKey*>(object);
        const TClass* type = TClass::GetClass(key->GetClassName());
        if (!type) continue;
        if (type->InheritsFrom(TDirectory::Class())) {
            TDirectory* folder = target->GetDirectory(key->GetName());
            if (!folder) folder = target->mkdir(key->GetName());
            CopyDirectory(source->GetDirectory(key->GetName()), folder);
            continue;
        }
        if (type->InheritsFrom(TGeoManager::Class())) {
            // Reading a geometry deletes gGeoManager (TGeoManager::Init) and makes it the current one: read
            // and deleted with the geometry lock, gGeoManager and gGeoIdentity kept
            std::lock_guard<std::recursive_mutex> lock(gGeometryMutex);
            TGeoManager* currentGeometry = gGeoManager;
            TGeoIdentity* currentIdentity = gGeoIdentity;
            gGeoManager = nullptr;
            auto* geometry = dynamic_cast<TGeoManager*>(key->ReadObj());
            gGeoManager = currentGeometry;
            if (geometry) {
                target->cd();
                geometry->Write(key->GetName(), TObject::kOverwrite);
            }
            DeleteGeometryLocked(geometry);
            gGeoIdentity = currentIdentity;
            continue;
        }
        std::unique_ptr<TObject> copy(key->ReadObj());
        if (copy) {
            target->cd();
            copy->Write(key->GetName(), TObject::kOverwrite);
        }
    }
}

std::string TRestTools::DescribeGeometry(TGeoManager* geometry) {
    std::string text;
    if (!geometry) return text;
    for (auto* object : *geometry->GetListOfVolumes()) {
        const auto* volume = static_cast<TGeoVolume*>(object);
        const TGeoShape* shape = volume->GetShape();
        text += Format("%s %s %s %.9g\n", volume->GetName(), shape ? shape->ClassName() : "",
                       volume->GetMaterial() ? volume->GetMaterial()->GetName() : "",
                       shape ? shape->Capacity() : 0.);
        for (int i = 0; i < volume->GetNdaughters(); i++) {
            const TGeoNode* node = volume->GetNode(i);
            const double* position = node->GetMatrix()->GetTranslation();
            text += Format("  %s %.9g %.9g %.9g\n", node->GetName(), position[0], position[1], position[2]);
        }
    }
    return text;
}

std::string TRestTools::GetGeometryHash(TGeoManager* geometry) {
    const std::string description = DescribeGeometry(geometry);
    TMD5 md5;
    md5.Update(reinterpret_cast<const UChar_t*>(description.data()), description.size());
    md5.Final();
    return md5.AsString();
}

void TRestTools::WriteGeometry(TDirectory* folder, TGeoManager* geometry, const std::string& key) {
    if (!folder || !geometry) return;
    TDirectory::TContext context(folder);
    geometry->Write(key.c_str(), TObject::kOverwrite);
    TObjString hash(GetGeometryHash(geometry).c_str());
    hash.Write((key + "MD5").c_str(), TObject::kOverwrite);
}

TGeoManager* TRestTools::ReadGeometry(TDirectory* folder, const std::string& key) {
    if (!folder || !folder->GetKey(key.c_str())) return nullptr;
    static std::map<std::string, TGeoManager*> geometries;
    // The path includes the file name (file.root:/folder); the UUID of the file and the position of the
    // key tell a file or a geometry written again (e.g. by a test regenerating an output) from the one read
    const TFile* file = folder->GetFile();
    const std::string id = std::string(folder->GetPath()) + "/" + key + ";" +
                           (file ? file->GetUUID().AsString() : "") + ";" +
                           std::to_string(folder->GetKey(key.c_str())->GetSeekKey());
    std::lock_guard<std::recursive_mutex> lock(gGeometryMutex);
    const auto it = geometries.find(id);
    if (it != geometries.end()) return it->second;
    TGeoManager* geometry = ReadGeometryLocked(folder, key);
    if (geometry) geometries[id] = geometry;
    return geometry;
}

TGeoManager* TRestTools::ReadGeometryCopy(TDirectory* folder, const std::string& key) {
    if (!folder || !folder->GetKey(key.c_str())) return nullptr;
    std::lock_guard<std::recursive_mutex> lock(gGeometryMutex);
    return ReadGeometryLocked(folder, key);
}

std::string TRestTools::ReadGeometryHash(TDirectory* folder, const std::string& key) {
    if (!folder || !folder->GetKey(key.c_str())) return "";
    std::unique_ptr<TObjString> stored(folder->Get<TObjString>((key + "MD5").c_str()));
    if (stored) return stored->GetString().Data();
    // Written before the hash: a copy of the geometry is read (gGeoManager kept)
    const GeometryPtr geometry(ReadGeometryCopy(folder, key));
    return geometry ? GetGeometryHash(geometry.get()) : "";
}

std::recursive_mutex& TRestTools::GetGeometryMutex() { return gGeometryMutex; }

void TRestTools::DeleteGeometry(TGeoManager* geometry) {
    if (!geometry) return;
    std::lock_guard<std::recursive_mutex> lock(gGeometryMutex);
    DeleteGeometryLocked(geometry);
}

int TRestTools::GetRunNumberAuto() {
    // Same directory as the history, settings and downloads: $REST_HOME/.rest, or $HOME/.rest
    std::filesystem::path runFilePath;
    try {
        runFilePath = std::filesystem::path(GetRESTUserDirectory()) / "runNumber";
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("TRestTools::GetRunNumberAuto: could not access the REST user "
                                             "directory (") +
                                 e.what() + ")");
    }

    int fd = ::open(runFilePath.c_str(), O_RDWR | O_CREAT, 0666);
    if (fd == -1) {
        throw std::runtime_error("TRestTools::GetRunNumberAuto: Failed to open or create runNumber file: " +
                                 runFilePath.string() + " (" + std::strerror(errno) + ")");
    }

    // Lock the file exclusively to handle multi-process concurrency safely
    ::flock(fd, LOCK_EX);

    int currentRunNr = 0;
    if (std::filesystem::exists(runFilePath) && std::filesystem::file_size(runFilePath) > 0) {
        std::ifstream in(runFilePath);
        if (in.is_open()) in >> currentRunNr;
    }

    // Increment the run number for the next execution
    int nextRunNr = currentRunNr + 1;

    // Overwrite the file with the new incremented value
    std::ofstream out(runFilePath, std::ios::trunc);
    if (out.is_open()) {
        out << nextRunNr << "\n";
        out.flush();
    } else {
        RESTError << "Failed to update runNumber file: " << runFilePath << RESTendl;
        ::flock(fd, LOCK_UN);
        ::close(fd);
        throw std::runtime_error("TRestTools::GetRunNumberAuto: Failed to update runNumber file: " +
                                 runFilePath.string());
    }

    ::flock(fd, LOCK_UN);
    ::close(fd);

    // Return the current allocated run number to the process
    return currentRunNr;
}

std::string TRestTools::SearchFileInPath(const std::vector<std::string>& paths, const std::string& filename) {
    if (fs::exists(filename)) return filename;

    // Breadth first, each level sorted: the shallowest match, the same on every file system
    constexpr int maxDepth = 5;
    for (const auto& p : paths) {
        std::vector<fs::path> level = {fs::path(p)};
        for (int depth = 0; depth <= maxDepth && !level.empty(); depth++) {
            std::vector<fs::path> next;
            for (const auto& directory : level) {
                std::error_code error;
                if (fs::exists(directory / filename, error)) return (directory / filename).string();
                if (depth == maxDepth) continue;
                // The subdirectories, not the links to directories (as recursive_directory_iterator)
                fs::directory_iterator it(directory, fs::directory_options::skip_permission_denied, error);
                for (const fs::directory_iterator end; !error && it != end; it.increment(error)) {
                    std::error_code type;
                    if (it->is_directory(type) && !it->is_symlink(type)) next.push_back(it->path());
                }
            }
            std::sort(next.begin(), next.end());
            level = std::move(next);
        }
    }
    return "";
}

std::vector<std::string> TRestTools::Split(const std::string& s, char delim) {
    std::vector<std::string> tokens;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, delim)) tokens.push_back(item);
    return tokens;
}

int TRestTools::CountString(const std::string& in, const std::string& substring) {
    if (substring.empty() || in.empty()) {
        return 0;
    }

    int count = 0;
    size_t nPos = in.find(substring, 0);

    while (nPos != std::string::npos) {
        count++;
        nPos = in.find(substring, nPos + substring.length());
    }

    return count;
}

bool TRestTools::isANumber(const std::string& str) {
    if (str.empty()) return false;

    const std::string cleanStr = Trim(str);
    if (cleanStr.empty()) return false;

    // A decimal number only: strtod also reads "nan", "inf" and hexadecimal numbers ("0x1p3")
    if (cleanStr.find_first_not_of("0123456789+-.eE") != std::string::npos) return false;
    char* endptr = nullptr;
    std::strtod(cleanStr.c_str(), &endptr);

    return (endptr != nullptr && *endptr == '\0');
}

int TRestTools::StringToInteger(const std::string& in) {
    const std::string text = Trim(in);
    if (text.empty()) return 0;

    try {
        // The whole text is the number: "10x5" or "12abc" are not numbers
        size_t used = 0;
        const bool hexadecimal = text.rfind("0x", 0) == 0 || text.rfind("0X", 0) == 0;
        const double value =
            hexadecimal ? static_cast<double>(std::stoll(text, &used, 16)) : std::stod(text, &used);
        if (used != text.size()) throw std::invalid_argument("not a number");
        // Truncated toward zero: the value must be in the range of int (NaN is not)
        constexpr double lowest = static_cast<double>(std::numeric_limits<int>::min()) - 1;
        constexpr double highest = static_cast<double>(std::numeric_limits<int>::max()) + 1;
        if (!(value > lowest && value < highest)) throw std::out_of_range("out of the range of int");
        return static_cast<int>(value);
    } catch (const std::exception& e) {
        RESTError << "StringToInteger - Error '" << in << "': " << e.what() << RESTendl;
        return 0;
    }
}

long TRestTools::GetRandomSeed() {
    thread_local std::random_device rd;
    thread_local std::mt19937_64 engine(rd());
    std::uniform_int_distribution<long> dist(1, std::numeric_limits<long>::max());

    return dist(engine);
}

std::string TRestTools::PatternToRegex(const std::string& pattern) {
    std::string regex_pattern;
    for (char c : pattern) {
        if (c == '*') {
            regex_pattern += ".*";  // '*' -> Wildcard
        } else if (std::string_view(".^$|()[]{}+?\\").find(c) != std::string_view::npos) {
            // Special characters of a regex only: escaping another one (e.g. \_) is an error in libc++
            regex_pattern += "\\";
            regex_pattern += c;
        } else {
            regex_pattern += c;
        }
    }
    return regex_pattern;
}

std::string TRestTools::ReplaceDelimited(const std::string& text, char open, char close,
                                         const TextReplacement& replacement) {
    std::string result;
    size_t position = 0;
    while (true) {
        const size_t first = text.find(open, position);
        const size_t last = first == std::string::npos ? first : text.find(close, first + 1);
        if (last == std::string::npos) {
            result += text.substr(position);
            break;
        }
        result += text.substr(position, first - position);
        const auto value = replacement(text.substr(first + 1, last - first - 1));
        result += value ? *value : text.substr(first, last - first + 1);
        position = last + 1;
    }
    return result;
}

std::string TRestTools::ReplaceIdentifiers(const std::string& expression, const std::string& identifier,
                                           const TextReplacement& replacement) {
    const std::regex regex(identifier);
    std::string result;
    size_t last = 0;
    for (auto it = std::sregex_iterator(expression.begin(), expression.end(), regex);
         it != std::sregex_iterator(); ++it) {
        const size_t position = it->position();
        const char previous = position > 0 ? expression[position - 1] : ' ';
        if (std::isdigit(static_cast<unsigned char>(previous)) || previous == '.') continue;
        const auto value = replacement(it->str());
        if (!value) continue;
        result += expression.substr(last, position - last) + *value;
        last = position + it->length();
    }
    return result + expression.substr(last);
}

std::string TRestTools::Trim(const std::string& str, const std::string& characters) {
    const size_t first = str.find_first_not_of(characters);
    if (first == std::string::npos) return "";
    return str.substr(first, str.find_last_not_of(characters) - first + 1);
}

// Helper function to remove spaces and special characters from a string
std::string TRestTools::CleanString(const std::string& str) {
    std::string s = str;
    s.erase(std::remove_if(s.begin(), s.end(),
                           [](unsigned char c) {
                               return std::isspace(c) || c == '/' || c == '\\' || c == ':' || c == '*' ||
                                      c == '?' || c == '"' || c == '<' || c == '>' || c == '|';
                           }),
            s.end());
    return s;
}

// Helper to replace all occurrences of a substring
void TRestTools::ReplaceAll(std::string& str, const std::string& from, const std::string& to) {
    if (from.empty()) return;
    size_t start_pos = 0;
    while ((start_pos = str.find(from, start_pos)) != std::string::npos) {
        str.replace(start_pos, from.length(), to);
        start_pos += to.length();
    }
}

std::string TRestTools::ToLower(std::string str) {
    std::transform(str.begin(), str.end(), str.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return str;
}

std::string TRestTools::NormalizeOption(const std::string& field, const std::string& value,
                                        const std::vector<std::string>& options) {
    const std::string lower = ToLower(value);
    for (const auto& option : options) {
        if (ToLower(option) == lower) return option;
    }
    std::string list;
    for (const auto& option : options) list += (list.empty() ? "\"" : ", \"") + option + "\"";
    throw std::invalid_argument("Invalid " + field + " \"" + value + "\", options: " + list);
}

std::string TRestTools::Format(const char* format, ...) {
    va_list args;
    va_start(args, format);
    va_list argsCopy;
    va_copy(argsCopy, args);
    const int size = std::vsnprintf(nullptr, 0, format, argsCopy);
    va_end(argsCopy);
    std::string result(size > 0 ? size : 0, '\0');
    if (size > 0) std::vsnprintf(result.data(), size + 1, format, args);
    va_end(args);
    return result;
}

uint64_t TRestTools::ParseSizeToBytes(const std::string& size) {
    std::string text;
    for (const char c : size) {
        if (!std::isspace(static_cast<unsigned char>(c))) text += std::tolower(static_cast<unsigned char>(c));
    }
    // Number: digits with an optional decimal part (e.g. "1.5GB"), parsed here (independent of the locale)
    size_t pos = 0;
    size_t nDigits = 0;
    bool point = false;
    long double value = 0;
    long double scale = 1;
    while (pos < text.size()) {
        const unsigned char c = text[pos];
        if (std::isdigit(c)) {
            nDigits++;
            if (point) {
                scale /= 10;
                value += (c - '0') * scale;
            } else {
                value = value * 10 + (c - '0');
            }
        } else if (c == '.' && !point) {
            point = true;
        } else {
            break;
        }
        pos++;
    }
    if (nDigits == 0) {
        throw std::runtime_error("TRestTools::ParseSizeToBytes: no number in the size \"" + size + "\"");
    }

    const std::string unit = text.substr(pos);
    long double factor = 0;
    if (unit.empty() || unit == "b") {
        factor = 1;
    } else if (unit == "kb" || unit == "k") {
        factor = 1024.;
    } else if (unit == "mb" || unit == "m") {
        factor = 1024. * 1024.;
    } else if (unit == "gb" || unit == "g") {
        factor = 1024. * 1024. * 1024.;
    }
    // Rounded to bytes
    if (factor > 0) return static_cast<uint64_t>(std::llround(value * factor));
    throw std::runtime_error("TRestTools::ParseSizeToBytes: unknown unit \"" + unit + "\" in the size \"" +
                             size + "\" (B, kB, MB or GB)");
}

std::string TRestTools::ToTimeStringLong(double seconds) {
    const auto absSeconds = std::abs(seconds);

    char buffer[32];
    double valueToFormat = seconds;
    std::string_view unit;

    if (absSeconds < 60) {
        unit = " seconds";
    } else if (absSeconds < 3600) {
        valueToFormat = seconds / 60.0;
        unit = " minutes";
    } else if (absSeconds < 86400) {
        valueToFormat = seconds / 3600.0;
        unit = " hours";
    } else if (absSeconds < 604800) {
        valueToFormat = seconds / 86400.0;
        unit = " days";
    } else {
        valueToFormat = seconds / 604800.0;
        unit = " weeks";
    }

    auto [ptr, ec] =
        std::to_chars(buffer, buffer + sizeof(buffer), valueToFormat, std::chars_format::fixed, 2);

    if (ec == std::errc{}) {
        return std::string(buffer, ptr - buffer) + std::string(unit);
    }

    return "0.00 seconds";
}

std::string TRestTools::CleanExpression(const std::string& expr) {
    std::string clean = expr;

    clean.erase(std::remove_if(clean.begin(), clean.end(),
                               [](unsigned char c) { return std::isspace(c) || c == '\r' || c == '\n'; }),
                clean.end());

    return clean;
}

std::string TRestTools::GetRESTUserDirectory() {
    const char* home = std::getenv("REST_HOME");
    if (!home) home = std::getenv("HOME");
    if (!home) throw std::runtime_error("GetRESTUserDirectory: neither REST_HOME nor HOME are defined");
    const std::filesystem::path directory = std::filesystem::path(home) / ".rest";
    std::filesystem::create_directories(directory);
    return directory.string();
}

bool TRestTools::IsURL(const std::string& location) {
    return location.rfind("http://", 0) == 0 || location.rfind("https://", 0) == 0;
}

std::string TRestTools::GetLocalFile(const std::string& location) {
    return IsURL(location) ? DownloadFile(location) : location;
}

std::string TRestTools::DownloadFile(const std::string& url) {
    // The URL goes into a shell command (between single quotes): only the URL characters (RFC 3986) without
    // ' (nor $, `, \, spaces or control characters) are accepted, with a scheme (http://...) first (not an
    // option of curl)
    const size_t scheme = url.find("://");
    if (scheme == std::string::npos || scheme == 0 || scheme + 3 >= url.size() ||
        !std::isalpha(static_cast<unsigned char>(url[0])) ||
        !std::all_of(url.begin(), url.begin() + scheme,
                     [](unsigned char c) { return std::isalnum(c) || c == '+' || c == '-' || c == '.'; })) {
        throw std::runtime_error("DownloadFile: invalid URL " + url);
    }
    static const std::string allowed = "-._~:/?#[]@!&()*+,;=%";
    for (const char character : url) {
        if (!std::isalnum(static_cast<unsigned char>(character)) &&
            allowed.find(character) == std::string::npos) {
            throw std::runtime_error("DownloadFile: URL with an unsafe character ('" +
                                     std::string(1, character) + "'): " + url);
        }
    }
    const std::filesystem::path directory = std::filesystem::path(GetRESTUserDirectory()) / "download";
    std::string name = url.substr(scheme + 3);
    for (char& character : name) {
        if (character == '/' || character == ':' || character == '?' || character == '&') character = '_';
    }
    const std::filesystem::path fileName = directory / name;
    if (std::filesystem::exists(fileName)) return fileName.string();

    std::filesystem::create_directories(directory);
    // Unique per process and call (threads): pid, thread and counter
    static std::atomic<unsigned long> downloads{0};
    const std::filesystem::path partial =
        fileName.string() + ".part" + std::to_string(getpid()) + "_" +
        std::to_string(std::hash<std::thread::id>{}(std::this_thread::get_id())) + "_" +
        std::to_string(downloads++);
    if (partial.string().find('\'') != std::string::npos) {
        throw std::runtime_error("DownloadFile: download path with a quote: " + partial.string());
    }
    const std::string command = "curl -sSfL -o '" + partial.string() + "' '" + url + "'";
    std::cout << "Downloading " << url << " to " << fileName.string() << std::endl;
    if (std::system(command.c_str()) != 0 || !std::filesystem::exists(partial)) {
        std::filesystem::remove(partial);
        throw std::runtime_error("DownloadFile: cannot download " + url + " (curl)");
    }
    std::filesystem::rename(partial, fileName);
    return fileName.string();
}
