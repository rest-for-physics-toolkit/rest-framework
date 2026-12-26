#ifndef TRESTDATASET_H
#define TRESTDATASET_H

#include <ROOT/RDataFrame.hxx>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "TRestMetadata.h"
#include "TRestMetadataStore.h"
#include "TRestRunInfo.h"

class TFile;
class TRestCut;

/// \class TRestDataSet
/// \brief Selection of the analysis trees of several runs (or of several datasets, merged) in a single tree,
/// with the description of each run (TRestRunInfo): every entry has the index of its run (`runIndex`), so the
/// information of the runs is never lost or summarized.
///
/// The details are described in the class documentation (TRestDataSet.cxx).
///
/// \author Javier Galán <javier.galan.lacarra@cern.ch>
/// \author JuanAn García <juanangp@unizar.es>
class TRestDataSet : public TRestMetadata {
   public:
    /// A run of the dataset
    struct Run {
        /// The description of the run, from the TRestRun stored in the run file (no file opened), e.g.
        /// run->GetRunNumber(), run->GetParameter("runInfo.meshVoltage"), run->PrintMetadata()
        std::shared_ptr<TRestRunInfo> run;
        /// File the run was read from (the run file, also when it comes from another dataset)
        std::string fileName;
        /// Entries of the analysis tree of the run file
        long long entries = 0;
        /// Entries in the dataset (after the cuts), set by Write
        long long selectedEntries = 0;
        /// Index of its processing in GetProcessings()
        int processing = 0;
    };

   private:
    /// The runs of the dataset, in the order of runIndex
    std::vector<Run> fRuns;
    /// The different processings of the runs (Run::processing): each one the configuration of the
    /// TRestEventProcessManager of the run files (without eventsToProcess, nThreads and verbose) and of the
    /// dataset processes applied to them (AddToProcessings), instance -> configuration
    std::vector<YAML::Node> fProcessings;
    /// Input files of the last Generate (all those matching filePattern; the data frame reads only those
    /// with runs selected)
    std::vector<std::string> fInputFiles;
    /// Entries of the analysis trees of the input files read (progress of Write)
    long long fInputEntries = 0;
    /// Columns written by Write
    std::vector<std::string> fColumns;
    /// `columns` as written (ordered: a column can use the previous ones)
    std::vector<std::pair<std::string, std::string>> fColumnExpressions;
    /// Configuration of the TRestCut applied, written with the dataset
    std::vector<std::pair<std::string, YAML::Node>> fCutConfigs;
    /// Configuration of the dataset of the input file (opened), as TRestRun::fInputFileNode
    YAML::Node fInputFileNode;
    /// Metadata of the input file: instance -> configuration; the dataset and its TRestCut of a dataset file
    /// opened, those of the first input file with runs selected in Generate (e.g. the processing of a run
    /// file), written with the dataset
    YAML::Node fInputMetadata;
    /// File of fInputMetadata, its readouts (folder Readouts) and geometry (Geometry) are written with the
    /// dataset
    std::string fMetadataFile;
    /// The metadata of fMetadataFile as objects, created the first time they are asked for
    mutable TRestMetadataStore fMetadataStore;  //!
    /// Whether fMetadataStore was already created
    mutable bool fMetadataStoreLoaded = false;  //!
    /// \brief Creates the metadata of fMetadataFile (but its TRestRun and TRestDataSet), with their objects
    void LoadMetadataStore() const;
    /// Whether the data frame is a dataset file opened (Open), not generated: Write keeps its configuration
    /// and the metadata of the file
    bool fOpened = false;
    /// Base data frame (on the input files or the dataset file opened)
    std::unique_ptr<ROOT::RDataFrame> fFrame;  //!
    /// Data frame of the dataset: fFrame with the selection, cuts and columns
    ROOT::RDF::RNode fDataFrame = ROOT::RDataFrame(0);  //!

    /// \brief Warning with the parameters that differ between the processings of the runs (fProcessings),
    /// their values (the long lists shortened) and runs
    void WarnProcessingDifferences() const;

    /// \brief Reads the registered fields of fNode (and the columns)
    void ReadConfig();

    /// \brief Opens a dataset file as it is (no run selection nor cuts): its runs and its AnalysisTree as
    /// data frame, and its stored configuration in fInputFileNode (the configuration of this instance is not
    /// changed). Throws if it is not a dataset.
    void Open(const std::string& fileName);

   public:
    /// Dataset file already generated, opened as it is (as TRestDataSet(fileName)); its stored
    /// configuration is not changed (fInputFileNode)
    std::string fInputFileName = "";
    /// Files the dataset is generated from (Generate): pattern with * (TRestTools::
    /// GetFilesMatchingPattern) of run files or datasets
    std::string fFilePattern = "";
    /// Patterns (*) of the analysis tree columns written, e.g. "trackLineAnalysis_*". Empty: all.
    /// eventID, subEventID, timeSeconds, available timeNanoSecs and runIndex are always written
    std::vector<std::string> fObservables = {};
    /// Conditions on the TRestRunInfo of each run (name: expression, as TRestCut) to select the runs
    std::map<std::string, std::string> fRunConditions = {};
    /// Names of the TRestCut applied to the entries
    std::vector<std::string> fCutNames = {};
    /// `columns`: name: expression of the new columns (observables and run parameters)
    YAML::Node fColumnsConfig;
    /// File the dataset is written to (Write; REST_GenerateDataSet if it is not given to the macro)
    std::string fOutputFileName = "";
    /// Code that wrote the dataset (Write): `codeVersion`, `codeCommit` and `codeClean` (REST_Version); the
    /// code of each run is in its run file. Not inputs of the configuration
    std::string fCodeVersion = "";
    std::string fCodeCommit = "";  ///< `codeCommit`: commit of the code that wrote the dataset
    bool fCodeClean = false;       ///< `codeClean`: the code had no uncommitted changes

    TRestDataSet();  ///< Default constructor (empty dataset).
    /// \brief A dataset file, opened as it is (as TRestRun(inputFileName)); throws if it is not a dataset
    explicit TRestDataSet(const std::string& fileName);
    /// \brief Constructs from a YAML node (LoadConfig; nothing is generated until Generate).
    TRestDataSet(const std::string& instanceName, const YAML::Node& node);
    /// \brief Constructs from a section of a YAML file (LoadConfig).
    TRestDataSet(const std::string& fileName, const std::string& sectionName);

    /// \brief Returns "TRestDataSet".
    std::string GetClassName() const override { return "TRestDataSet"; }

    /// \brief Reads the fields and, with an inputFileName, opens that dataset file.
    void LoadConfig() override;
    /// \brief Nothing to initialize.
    void Initialize() override {}
    /// \brief Configuration of the dataset: the one of this instance or, for a dataset file opened without
    /// configuration (TRestDataSet(fileName)), the one stored in the file
    void PrintMetadata() const override;
    /// \brief Summary: input and output, number of runs, times, entries, and a line per run
    void PrintDataSetInfo() const;
    /// \brief The configuration, the TRestCut, the metadata of the input file, the TRestRunInfo of every run
    /// and the summary (PrintDataSetInfo)
    void PrintAllMetadata() const;

    /// \brief Configuration of the dataset (see PrintMetadata)
    YAML::Node GetConfig() const;
    /// \brief Metadata of the input file (see fInputMetadata): instance -> configuration
    YAML::Node GetInputMetadata() const { return fInputMetadata; }

    /// \brief The metadata of the dataset (those of its first run, see fInputMetadata) as objects, with their
    /// objects loaded from the file (TRestMetadata::LoadFromFile): e.g. the readouts of its
    /// TRestDetectorReadoutManager or the geometry of its TRestGeant4Metadata. Their classes must be
    /// registered (libraries loaded, as in restRoot and restManager).
    const TRestMetadataStore& GetMetadataStore() const;
    /// \brief The first metadata of a class, nullptr if none
    TRestMetadata* GetMetadataClass(const std::string& className) const {
        return GetMetadataStore().GetClass(className);
    }
    /// \brief The metadata of class T or derived from it, e.g.
    /// dataSet.GetMetadataOfType<TRestDetectorReadoutManager>()
    template <class T>
    std::vector<T*> GetMetadataOfType() const {
        return GetMetadataStore().GetOfType<T>();
    }

    /// \brief Selects the runs of the files of filePattern and builds the data frame. The inputs are either
    /// run files (output of restManager, with AnalysisTree and TRestRun) or datasets (merged: their runs
    /// are joined); the metadata are read directly from the files, no TRestRun is opened. Throws if a run
    /// is repeated (same runNumber and subRunNumber, or the same file for runs without number).
    /// \param cuts TRestCut available (those of `cuts` are taken by name, it is an error if one is missing).
    void Generate(const std::vector<TRestCut*>& cuts = {});

    /// \brief Adds a column to the data frame (also written), the expression can use observables and run
    /// parameters (see ExpandExpression), e.g. "trackLineAnalysis_Energy / runInfo.gain"
    void Define(const std::string& name, const std::string& expression);

    /// \brief The expression ready for RDataFrame Filter or Define on `frame` (a frame of this dataset, with
    /// runIndex): the run parameters (identifiers that are paths of the TRestRunInfo of the runs, e.g.
    /// runTag, runInfo.meshVoltage) replaced by columns defined in `frame` from runIndex (a number in REST
    /// units if it is a number in all the runs, otherwise a std::string), the dates
    /// date("2022/04/28 00:00") by their Unix time and the values with units (2 keV) by the number in REST
    /// units. Identifiers that are columns of the frame are kept. Used for runConditions, the cuts and the
    /// columns of the dataset, the cuts of the dataset processes and of TRestAnalysisPlot. Throws if a
    /// parameter is not in all the runs.
    std::string ExpandExpression(ROOT::RDF::RNode& frame, const std::string& expression) const;

    /// \brief Replaces the data frame by one derived from it with new columns, also written (e.g. columns
    /// defined with C++ functions by a TRestDataSetProcess)
    void SetDataFrame(ROOT::RDF::RNode frame, const std::vector<std::string>& newColumns);

    /// \brief Writes the dataset: AnalysisTree with the columns, the metadata (this dataset and its
    /// TRestCut) in RESTMetadataStore and the runs in RESTDataSetInfo (a YAML list). A single event loop, no
    /// intermediate files. A dataset file opened keeps its configuration (with this output) and the
    /// metadata of the file (e.g. the dataset processes applied before).
    /// \param fileName Output file, a pattern with [key] (ResolveFilePattern).
    void Write(const std::string& fileName);

    /// \brief A file name pattern with [key] of the runs of the dataset: [runStart] and [runEnd], lowest and
    /// highest runNumber (%05d), [runRange] (runStart_runEnd, or runStart with a single run number), and any
    /// parameter of the runs ([runTag], [runType], [runInfo.key]...) if it is the same in all of them
    /// (otherwise it throws); with a default, [runTag|Mixed], the default if they are not the same (or a run
    /// does not have it). E.g. "D_[runStart]_[runEnd]_[runTag|Mixed].root" -> D_00010_00012_Calibration.root
    std::string ResolveFilePattern(const std::string& pattern) const;

    /// \brief Whether there is a data frame (dataset generated or opened)
    bool HasDataFrame() const { return fFrame != nullptr; }
    /// \brief Data frame of the dataset (generated or opened), with the column runIndex
    ROOT::RDF::RNode GetDataFrame() const { return fDataFrame; }
    /// \brief The runs of the dataset, in the order of runIndex
    const std::vector<Run>& GetRuns() const { return fRuns; }
    /// \brief The different processings of the runs (the same processes, the parameters can differ): the
    /// TRestEventProcessManager of the run files and the dataset processes applied to them (with their
    /// results and cuts), instance -> configuration
    const std::vector<YAML::Node>& GetProcessings() const { return fProcessings; }
    /// \brief The processing of a run (its runIndex), instance -> configuration of its
    /// TRestEventProcessManager and of the dataset processes applied to it
    YAML::Node GetProcessing(size_t runIndex) const;
    /// \brief Adds metadata (instance -> configuration: the TRestDataSetProcessManager, its processes with
    /// their results and their TRestCut) to the processing of every run, written by Write; an instance
    /// already there is replaced. Datasets processed differently and merged keep the processes of each run.
    void AddToProcessings(const YAML::Node& entries);
    /// \brief Columns written by Write
    const std::vector<std::string>& GetColumns() const { return fColumns; }

    /// \brief Parameter of the TRestRunInfo of each run as written (e.g. "runTag", "runInfo.meshVoltage"),
    /// nullopt where it does not exist
    std::vector<std::optional<std::string>> GetRunParameter(const std::string& name) const;
    /// \brief Sum of endTime - startTime of the runs, in seconds
    double GetTotalTime() const;
    /// \brief Sum of the exposureTime of the runs (the real time the simulations represent), in seconds
    double GetTotalExposureTime() const;
    /// \brief Earliest startTime of the runs
    double GetStartTime() const;
    /// \brief Latest endTime of the runs
    double GetEndTime() const;

    /// \brief Runs of a dataset file (RESTDataSetInfo), nullopt if it is not a dataset
    static std::optional<std::vector<Run>> ReadRuns(TFile* file);
    /// \brief The processings of a dataset file (RESTDataSetProcessing), empty if it has none (datasets
    /// written before; then all the runs have the processing of RESTMetadataStore)
    static std::vector<YAML::Node> ReadProcessings(TFile* file);
    /// \brief Replaces the configuration of `instance` in the processings of a dataset file that have it
    /// (e.g. a dataset process refitted, TRestDataSetProcess::UpdateFile); nothing without processings
    static void UpdateProcessings(TFile* file, const std::string& instance, const YAML::Node& config);
    /// \brief The first name (in order) of the setup of a file (what its runs share: processes, branches,
    /// readouts, geometry; name -> description) missing in the other or with another description; nullopt
    /// if they are the same
    static std::optional<std::string> FirstSetupDifference(
        const std::map<std::string, std::string>& reference,
        const std::map<std::string, std::string>& current);
};

#endif
