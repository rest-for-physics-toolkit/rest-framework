#include "GarfieldUtils.h"

#include <sys/wait.h>
#include <unistd.h>

#include <ctime>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <vector>

#include "Garfield/Random.hh"
#include "TRestEvent.h"
#include "TRestTools.h"
#include "TRestVersion.h"

long ResolveSeed(long& seed) {
    if (seed == 0) seed = TRestTools::GetRandomSeed();
    return seed;
}

void SeedGarfield(long seed, const std::string& name, int index, int subIndex) {
    const auto unitSeed = static_cast<unsigned int>(
        TRestEvent::EventSeed(static_cast<unsigned long>(seed), index, subIndex, name));
    // RndmGaussian draws a pair and keeps the second value for its next call (a static of Garfield++,
    // shared with its library): emptied. A kept value is returned without drawing from the engine, a new
    // pair draws at least two numbers: after one call, the next uniform is the first of the seed only if a
    // value was kept
    Garfield::randomEngine.Seed(unitSeed);
    const double first = Garfield::RndmUniform();
    Garfield::randomEngine.Seed(unitSeed);
    Garfield::RndmGaussian();
    if (Garfield::RndmUniform() != first) Garfield::RndmGaussian();  // the second value of the new pair
    Garfield::randomEngine.Seed(unitSeed);
}

void RunInProcesses(size_t parts, const std::function<bool(size_t part, FILE* output)>& compute,
                    const std::function<bool(size_t part, FILE* input)>& read, const std::string& error) {
    struct Child {
        pid_t pid;
        FILE* pipe;
    };
    std::vector<Child> children;
    for (size_t part = 0; part < parts; part++) {
        int fd[2];
        if (pipe(fd) != 0) throw std::runtime_error(error + "cannot create a pipe");
        std::cout.flush();
        std::fflush(nullptr);
        const pid_t pid = fork();
        if (pid < 0) throw std::runtime_error(error + "cannot create a process");
        if (pid == 0) {
            close(fd[0]);
            int status = 1;
            try {
                FILE* output = fdopen(fd[1], "wb");
                const bool ok = output != nullptr && compute(part, output);
                if (output && fclose(output) == 0 && ok) status = 0;
            } catch (const std::exception& exception) {
                std::cerr << "restGarfield: " << exception.what() << std::endl;
            }
            std::cout.flush();
            // Without the exit handlers of the parent (ROOT)
            _exit(status);
        }
        close(fd[1]);
        children.push_back({pid, fdopen(fd[0], "rb")});
    }
    bool ok = true;
    for (size_t part = 0; part < parts; part++) {
        auto& child = children[part];
        ok = ok && child.pipe && read(part, child.pipe);
        if (child.pipe) fclose(child.pipe);
        int status = 0;
        waitpid(child.pid, &status, 0);
        ok &= WIFEXITED(status) && WEXITSTATUS(status) == 0;
    }
    if (!ok) throw std::runtime_error(error + "a forked process failed");
}

YAML::Node MakeGenerator(const std::string& program, const YAML::Node& configuration) {
    YAML::Node generator =
        configuration.IsMap() ? YAML::Clone(configuration) : YAML::Node(YAML::NodeType::Map);
    generator["program"] = program;
    const std::time_t now = std::time(nullptr);
    char date[32];
    std::strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", std::localtime(&now));
    generator["date"] = date;
    generator["code"] = REST_Version::GetSummary();
    return generator;
}
