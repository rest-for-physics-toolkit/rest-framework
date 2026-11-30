#include <TFile.h>
#include <TGraphErrors.h>

#include <exception>
#include <iostream>
#include <string>
#include <vector>

#include "TRestHaloCombine.h"
#include "TRestHaloEvent.h"
#include "TRestRun.h"
#include "TRestTools.h"

/// \brief Combines all the spectra (TRestHaloEvent) of the files of a pattern with TRestHaloCombine (the
/// weighted average of each bin with the uncertainties of the spectra) and writes the result as the
/// TGraphErrors `graphName` (frequency in MHz, value and uncertainty in the unit of the spectra) in
/// outputFile. That file can be read again by TRestHaloGraphToEventProcess (graphPrefix the graph name,
/// frequencyUnits "MHz", inputUnit and outputUnit the unit of the spectra, uncertainties "graph").
///
/// \param filePattern REST files with the tree TRestHaloEvent (a file or a pattern, e.g. "R00012_*.root").
/// \param outputFile ROOT file written (recreated).
/// \param graphName Name of the graph written.
/// \return 0 on success, 1 on error (the reason is printed).
///
///    restRoot
///    REST_Halo_CombineSpectra("R00012_*_Halo.root", "Combined_R00012.root")
int REST_Halo_CombineSpectra(const std::string& filePattern, const std::string& outputFile,
                             const std::string& graphName = "CombinedSpectrum") {
    try {
        const std::vector<std::string> files = TRestTools::GetFilesMatchingPattern(filePattern);
        if (files.empty()) {
            std::cerr << "REST_Halo_CombineSpectra: no file matches " << filePattern << std::endl;
            return 1;
        }

        TRestHaloCombine combine;
        std::string unit;
        for (const auto& fileName : files) {
            TRestRun run(fileName);
            if (!run.HasEvent("TRestHaloEvent")) {
                std::cerr << "REST_Halo_CombineSpectra: no TRestHaloEvent in " << fileName << std::endl;
                return 1;
            }
            for (long long entry = 0; entry < run.GetEntries(); entry++) {
                run.GetEntry(entry);
                const auto& event = run.GetEvent<TRestHaloEvent>("TRestHaloEvent");
                combine.AddEvent(event);
                unit = event.GetUnitName();
            }
            run.CloseFiles();
        }

        const TRestHaloEvent combined = combine.Combine();
        const auto frequencies = combined.GetFrequencies();
        TGraphErrors graph(static_cast<int>(frequencies.size()), frequencies.data(),
                           combined.GetValues().data(), nullptr, combined.GetUncertainties().data());
        graph.SetName(graphName.c_str());
        const std::string title = "Combination of " + std::to_string(combine.GetNumberOfEvents()) +
                                  " spectra;Frequency (MHz);Value (" + unit + ")";
        graph.SetTitle(title.c_str());

        TFile output(outputFile.c_str(), "RECREATE");
        if (output.IsZombie()) {
            std::cerr << "REST_Halo_CombineSpectra: cannot write " << outputFile << std::endl;
            return 1;
        }
        graph.Write();
        output.Close();
        std::cout << "REST_Halo_CombineSpectra: " << combine.GetNumberOfEvents() << " spectra of "
                  << files.size() << " files combined in " << outputFile << " (" << graphName << ", "
                  << frequencies.size() << " bins)" << std::endl;
    } catch (const std::exception& e) {
        std::cerr << "REST_Halo_CombineSpectra: " << e.what() << std::endl;
        return 1;
    }
    return 0;
}
