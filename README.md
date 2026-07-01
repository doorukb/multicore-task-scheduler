# Simulated Parallel Processing

A scheduler that simulates a multi-core CPU using real OS primitives: each
"core" is a forked child process, the scheduler talks to it over a pair of
pipes, and task completion is signaled asynchronously with real-time
signals (`SIGRTMIN+n`) rather than blocking reads.

## Build & run

```sh
make                                          # builds bin/scheduler
make test                                      # builds and runs the test suite (122 checks)
./bin/scheduler <num_tasks> <max_bits> <num_cores> <policy>
# policy: fifo | priority | rr
./bin/scheduler 12 6 3 priority
```

## How it works

- **Process model.** `main()` forks `<num_cores>` children, each running
  `runCore()`. Two pipes per core (`mainToCore`, `coreToMain`) give
  bidirectional communication — `<num_cores> * 2` pipes total.
- **Task queue.** Tasks are generated up front and held in `g_queue`, a
  circular buffer (`TaskQueue`) drained according to the chosen
  `SchedulingPolicy`: `FIFO`, `PRIORITY` (lowest priority value first), or
  `ROUND_ROBIN`.
- **Task types.** Each task is one of four bit-twiddling operations,
  dispatched on the core side: `extract_bits` (rightmost *n* bits),
  `popcount`, `parity`, or `reverseBits`.
- **Async completion.** The scheduler never blocks waiting on a specific
  core. A core finishes a task, writes the result to its pipe, and sends
  `SIGRTMIN+coreIndex` to the parent; the parent's main loop just checks
  `msg_num_cores[i] > 0` each iteration and only reads from a pipe once a
  signal says there's something there. Meanwhile it keeps assigning queued
  tasks to whichever cores are idle.
- **Shutdown.** Once every task has a result, the scheduler closes its
  write end of each `mainToCore` pipe; each core's blocking `read()`
  then returns 0, the core exits its loop and `exit(0)`s, and the parent
  `waitpid()`s all of them to avoid zombies before closing the remaining
  pipe ends and printing results.
- **Statistics.** Every task's assign/complete timestamps are logged
  (`clock_gettime(CLOCK_MONOTONIC, ...)`), and `showStatistics()` reports
  wall-clock time, throughput, average/max task latency, per-core
  utilization, and a per-task-type breakdown after the run.

## Bugs fixed in this pass

`main` did not compile — a sign that features were merged in without ever
doing a final clean build:

- **A whole feature was merged with its implementation missing.** `main()`
  referenced `taskLog`, `TaskRecord`, and `showStatistics()` — clearly the
  point of the "Statistics" feature (its commit message literally says
  "execution statistics (timing, throughput, utilization)") — but none of
  the three were ever defined anywhere in the codebase. Implemented all
  three: a `TaskRecord` log indexed by task ID, timestamped in
  `assignTaskToCore()`/`collectResult()`, summarized by `showStatistics()`.
- **Stale test call sites from an earlier merge.** The "task-types" merge
  added a 4th parameter to `parseTaskMessage()` and updated most call
  sites in `test/test_scheduler.c` to match, but missed 3 of them, which
  still called it with the old 3-argument signature and failed to
  compile.
- **Didn't build under standard C.** Neither `scheduler.h` nor
  `test_scheduler.c` defined `_POSIX_C_SOURCE` before including
  `<signal.h>`/`<time.h>`/etc., so POSIX-only APIs this project depends on
  throughout — `siginfo_t`, `sigaction()`, `kill()`, `nanosleep()`,
  `CLOCK_MONOTONIC` — were invisible under a strict `-std=c11` build. It
  only happened to compile under GCC's default GNU mode, which implies
  these as an extension.

Verified after fixing: builds clean under `-std=c11 -Wall -Wextra
-Wpedantic`, runs correctly under `-fsanitize=address,undefined`, and the
full 122-check test suite passes.

## Scheduling policies

| Policy | Behavior |
|---|---|
| `fifo` | Tasks dequeued in the order they were enqueued. |
| `priority` | Lowest `priority` value dequeued first (ties broken by queue order). |
| `rr` | Same dequeue order as FIFO; round-robin only affects which idle core wins ties when multiple are free. |

## Tests

`test/test_scheduler.c` is a from-scratch test framework (no external
dependencies) covering bit operations, message format/parse round-trips,
pipe and fork mechanics, signal handling, all three queue policies, task
dispatch by type, argument validation, and full end-to-end task cycles —
122 checks in total. Run with `make test`.

## Project layout

```
include/scheduler.h     types, globals, public API
src/scheduler.c          everything: queue, pipes, signals, core loop, statistics, CLI entry
test/test_scheduler.c    test suite
Makefile
```
