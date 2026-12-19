#ifndef RESTGARFIELD_GARFIELDUTILS_H
#define RESTGARFIELD_GARFIELDUTILS_H

/// \file GarfieldUtils.h
/// \brief Helpers shared by the simulations of restGarfield: the seeds of Garfield++, the forked processes
/// and the `generator` metadata of the tables and responses.

#include <yaml-cpp/yaml.h>

#include <cstdio>
#include <functional>
#include <string>

/// \brief The seed of a simulation: `seed` itself, or a random one (TRestTools::GetRandomSeed) set in it if
/// it is 0, so the seed used can be stored.
long ResolveSeed(long& seed);

/// \brief Seeds the generator of Garfield++ (Garfield::randomEngine) for one unit of work, e.g. an
/// avalanche or the electrons of a node, with TRestEvent::EventSeed(seed, index, subIndex, name), and
/// empties the second value of a pair that Garfield::RndmGaussian keeps between calls. The draws then
/// depend only on these arguments, not on the units computed before in the process: the result does not
/// depend on how the units are shared among processes (`--jobs`).
/// \param seed Seed of the simulation (ResolveSeed).
/// \param name Name of the simulation (e.g. "drift"), so that two simulations with the same seed differ.
/// \param index Index of the unit (e.g. the node).
/// \param subIndex Second index of the unit, if any (e.g. the avalanche of a field node).
void SeedGarfield(long seed, const std::string& name, int index, int subIndex = 0);

/// \brief Runs `compute(part, output)` in `parts` forked processes (Garfield++ and Magboltz are not thread
/// safe), each one writing its result to a pipe, then `read(part, input)` in this process for each part in
/// order. A process ends without the exit handlers of the parent (ROOT).
/// \param parts Number of processes.
/// \param compute Computes a part and writes it to the pipe; false (or an exception, printed) if it fails.
/// \param read Reads the result of a part from its pipe; false if it fails.
/// \param error Prefix of the messages of the exceptions.
/// \throws std::runtime_error if a pipe or a process cannot be created, or a part fails.
void RunInProcesses(size_t parts, const std::function<bool(size_t part, FILE* output)>& compute,
                    const std::function<bool(size_t part, FILE* input)>& read, const std::string& error);

/// \brief The `generator` metadata of a table or response: a copy of `configuration` (if it is a map) with
/// the `program`, the `date` and the `code` (REST_Version::GetSummary: version, commit, clean state).
YAML::Node MakeGenerator(const std::string& program, const YAML::Node& configuration = YAML::Node());

#endif
