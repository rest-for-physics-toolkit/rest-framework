# The restDAQ package

This package is used to take data with AFTER/AGET electronics and write it as REST run files, ready to be
processed with the raw library.

It supports ARC, FEMINOS, DCC and TCM, and is based on the `mclient` program of Denis Calvet: it is FEMDAQ
adapted to rest-for-physics-toolkit (same executable, `femclient`).

## Build

Optional package: `cmake -DREST_DAQ=ON ...`. It needs readline (`libreadline-dev`) and prometheus-cpp, found
with `find_package` (e.g. `-DCMAKE_PREFIX_PATH=<prometheus-cpp install>`), otherwise downloaded with
FetchContent.

## Usage

```bash
femclient restDAQ.yaml                  # interactive console (history in `$REST_HOME/.rest/femclient_history`, or `~/.rest` without REST_HOME)
femclient restDAQ.yaml -e commands.txt  # commands of a file
femclient restDAQ.yaml --tcm            # commands to the TCM
femclient restDAQ.yaml --read-only      # fopen, fclose and addMetadata do nothing
femclient restDAQ.yaml --set name=value # parameters of the configuration
femclient --version                     # version of the code (also printed at the start)
```

The configuration file can also be given with `-c`/`--config-file`. A command file (`-e`, `exec`) has one
command per line, as typed in the console; empty lines and lines starting with `#` are skipped (see
`examples/commands.txt`). A failed command (wrong arguments, an error code in the reply of a FEM, e.g. an
invalid command) writes its error and the session continues. A FEM (or the TCM, the DCC) that does not reply
in 10 s stops the run in progress and the command file (the console writes the error and continues). CTRL-C
aborts the run in progress (and a `sleep` in progress) and ends the interactive console; the files are closed
at exit. A command file goes on to its end after CTRL-C, without `fopen`, `startDAQ` nor `Pedestals` (no new
run): its configuration commands are executed (e.g. those taking the electronics out of the DAQ mode), its
later `sleep`s too. CTRL-C during `addMetadata` ends femclient. The exit code is 1 when femclient is aborted
(a wrong command line or configuration, a command file stopped by a timeout, CTRL-C during `addMetadata`).
Before each command to the TCM or the DCC the datagrams left by a previous one (a late reply) are discarded,
and only the datagrams of its address are taken as replies.

The commands are those of `mclient` (sent to the active FEMs) plus:

* `fopen [all|root|log]`: opens a new run (the REST file and/or a log file per FEM, `<file>_FEM<id>.log`).
  Issue `addMetadata` before. The data path (`mainDataPath`) must exist.
* `fclose`: closes the files.
* `addMetadata`: asks for the runTag, the runType and each `runInfo` key of the TRestRun, and writes them in
  the configuration file.
* `startDAQ`: acquisition loop, until `nEvents` or `time` of the TRestRawDAQMetadata (or CTRL-C); then the
  event builder writes the data left and stops, so the files can be closed. DCC: flags `internal` (trigger)
  and `ZS` (zero suppression).
* `stopDAQ`: stops the event builder (nothing if `startDAQ` already stopped it; kept for the scripts).
* `Pedestals [nTriggers=100] [mean=250] [stdDev=5.0]`: pedestal loop (DCC).
* `credits show`, `credits restore [frameThr reqFrames]`: request credits (ARC/FEMINOS).
* `fem <id>|*`: active FEMs (`fem <id>` leaves only that FEM active).
  `verbose silent|error|warning|info|debug` (levels of rest-for-physics-toolkit). `exec <file>`. `sleep <s>`.
  `quit` or `exit`.
* DCC: `asic <id> gain 0x<g> time 0x<t>` is translated into the write of the register of the ASIC.

## Configuration

See `examples/restDAQ.yaml`: a TRestRawDAQMetadata (electronics, FEMs, limits of the run, Prometheus address)
and a TRestRun (run number, tags, `runInfo`, `mainDataPath`, `outputFileName`). A new run number in each
`fopen` with `runNumber: auto` (a counter in `$REST_HOME/.rest/runNumber`, shared by all the data directories)
or `runNumber: incremental` (the largest run number of the files in the data directory + 1, as FEMDAQ; the
files are those matching the file name of `outputFileName`, which must have `[runNumber]`; 0 in an empty
directory). The subruns (files) of each run are numbered from 1: when a file reaches `maxFileSize` the next
subrun is opened. `subRunNumber` is not a key of the configuration (an error).

## Output

REST run files with the events in the tree `TRestRawSignalEvent`, written as TRestRawDAQSignalEvent: the
signals plus, for each FEM, its id, event counter, timestamp (10 ns ticks) and number of signals (branches
`fFEMIDs`, `fFEMEventCounts`, `fFEMTimestamps`, `fFEMNSignals`). They are read as plain TRestRawSignalEvent by
restManager, the browser and the macros. The TRestRun (with the code that wrote the file: `codeVersion`, `codeCommit`, `codeClean`) and the
TRestRawDAQMetadata are stored as metadata.

The trees are saved when a file is opened (empty) and then every 1000 events (or 60 s), so the files can be
followed while they are taken with the event display of the connectors library: `restRoot` and
`REST_DAQViewer("analysis.yaml", "file.root")` (TRestDAQViewer), with the readouts and the pulse parameters
of a rest-for-physics-toolkit configuration (template: `libraries/connectors/examples/DAQViewer.yaml`). The
signals of each event, a pad per ASIC:
`REST_Raw_PulsesViewer("file.root")` (TRestBrowser with the plot option `group=72`, raw library).

## Architecture

* `CommandFetcher` reads the commands (readline console or command file) and runs them on a `FEMDAQ`, created
  for the `electronics` of the configuration (`RunConfig`: the TRestRun and the TRestRawDAQMetadata of the
  YAML file): `FEMDAQARCFEM` (ARC, FEMINOS), `FEMDAQDCC` (DCC) or `TCM`.
* Each FEM is a `FEMProxy` (its UDP socket, `FEMSocket`, port 1122, plus the buffers and counters shared by
  the threads), kept in a `std::deque` so the threads can hold references to them.
* ARC/FEMINOS: a receiver thread per FEM, running all the session, puts the data frames in the buffer of the
  FEM and counts the command replies. During `startDAQ` a request thread per active FEM sends the `daq`
  requests (credits: `reqFrames` frames first, then a request of `frameThr` frames every `frameThr` frames
  received); for FEMINOS the sequence numbers of the frames give the frames lost.
* DCC: no receiver thread; the acquisition loop of `startDAQ` triggers and reads each ASIC (`areq`) and
  appends an end-of-event mark with a timestamp of the computer.
* The event builder thread extracts the next event of each active FEM from its buffer (`ARCPacket`,
  `FEMINOSPacket` or `DCCPacket`), joins them in one event (the signals of each FEM, with its event counter
  and timestamp) and writes the events with signals; every 100 events it checks the size of the file.
* Sync check between FEMs (ARC/FEMINOS): the timestamps of the events of the FEMs must agree within 1 us. The
  event ID and the time are the ones of the majority of the FEMs (without majority the ID is the number of the
  event). The changes of state (`[SYNC] ERROR FEMs out of sync`, `FEMs back in sync`) are written in stdout
  and in the logs of the FEMs, a warning is written when some FEMs have their event and others send nothing
  for 10 s, and a summary (events in sync, frames lost per FEM) at the end of the run. The events out of sync
  are counted in Prometheus. A request thread that fails ends the run (the others stop).
* The event builder does not pause while it builds events; at the end of the run it builds the events left
  until none is completed for about 100 ms (ARC/FEMINOS; 200 ms DCC). DCC: the event ID is the 14-bit event
  counter of the packets unwrapped (it repeated every 16384 events).
* The update thread writes the number of events and the rate every `updateRate`, updates Prometheus and ends
  the run at `nEvents` or `time`. At the end of the run the event builder writes the data left and stops.

## Monitoring

A Prometheus server (`prometheusAddress`, default `0.0.0.0:8080`, empty for none; not with `--tcm`) gives the
run number (`run_number`), the rate (`event_rate`), the events (`events_total`) and the events with the FEMs
out of sync (`desync_events_total`), plus the file name (`run_filename_info`, label `filename`) and the YAML
dump of the configuration (`run_metadata_info`, label `metadata`) of the run as labels.

## Tests

With `BUILD_TESTING` (`test/`, ctest label `restDAQ`), without electronics: a FEMINOS data frame and DCC data
packets built in memory are split into events (also incomplete ones, a packet of size 0) and decoded into a
TRestRawSignalEvent; the unwrap of the DCC event counter and the sync vote of the FEMs
(FEMDAQARCFEM::VoteSync) are checked, and the configuration of a run (RunConfig) is read from a YAML file.

The communication with the electronics is not covered by these tests and has to be checked with the DAQ
(FEMs, TCM or DCC connected) after a change of femclient: a command file run to its end, an invalid command
(error code written, the file goes on), a timeout (electronics switched off or unreachable: the file stops,
exit code 1), CTRL-C during an acquisition (the rest of the file without `fopen`, `startDAQ` nor
`Pedestals`) and during `addMetadata` (exit code 1), and a run of several subruns read with the live viewer.
