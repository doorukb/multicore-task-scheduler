# Multicore Task Scheduler

[![CI](https://github.com/doorukb/Parallel-processing/actions/workflows/ci.yml/badge.svg)](https://github.com/doorukb/Parallel-processing/actions/workflows/ci.yml)

A scheduler that simulates a multi-core CPU using real OS primitives: each
"core" is a forked child process, the scheduler talks to it over a pair of
pipes, and task completion is signaled asynchronously with real-time
signals (`SIGRTMIN+n`) rather than blocking reads.

## Build & run

```sh
make                                          # builds bin/scheduler
make test                                      # builds and runs the test suite (144 checks)
./bin/scheduler <num_tasks> <max_bits> <min_cores> <max_cores> <policy>
# policy: fifo | priority | rr
./bin/scheduler 60 8 1 4 priority
```

## How it works

- **Process model.** The scheduler starts with `<min_cores>` forked children,
  each running `runCore()`. Two pipes per core (`mainToCore`, `coreToMain`)
  give bidirectional communication. Cores can be added or removed at runtime
  up to `<max_cores>`.
- **Auto-scaling.** Each main-loop iteration calls `maybeAutoScale()`:
  - **Scale up** when `queue_depth > active_cores * 2` and below `max_cores`
  - **Scale down** when the queue stays empty for 50 ticks and an idle core
    above `min_cores` can be retired
  - Scaling events print as `[scale] spawned core N (active=X/Y)`
- **Task streaming.** Tasks are injected in phases (initial burst of 8, then
  refilled each loop while queue depth stays below 12) rather than all at
  once. This keeps the queue backed up long enough for scale-up to trigger.
- **Task queue.** Tasks are held in `g_queue`, a circular buffer (`TaskQueue`)
  drained according to the chosen `SchedulingPolicy`: `FIFO`, `PRIORITY`
  (lowest priority value first), or `ROUND_ROBIN`.
- **Task types.** Six bit-twiddling operations dispatched on the core side:
  `extract_bits`, `popcount`, `parity`, `reverse_bits`, `rotate_left`, and
  `clz` (count leading zeros). Heavier types sleep longer to simulate uneven
  work and produce interesting utilization stats.
- **Async completion.** The scheduler never blocks waiting on a specific
  core. A core finishes a task, writes the result to its pipe, and sends
  `SIGRTMIN+coreIndex` to the parent; the parent's main loop checks
  `msg_num_cores[i] > 0` each iteration and only reads from a pipe once a
  signal says there's something there. Meanwhile it keeps assigning queued
  tasks to whichever cores are idle.
- **Graceful shutdown.** `SIGINT` / `SIGTERM` set a shutdown flag: no new
  tasks are streamed, the queue is drained, in-flight work completes, then
  pipes close and children exit. Normal completion uses the same pipe-close
  path after all tasks finish.
- **Statistics.** Every task's enqueue/assign/complete timestamps are logged
  (`clock_gettime(CLOCK_MONOTONIC, ...)`), and `showStatistics()` reports
  wall-clock time, throughput, average/max/p50/p95 task latency, queue-wait
  time, per-core utilization, per-type counts with average latency, and a
  scaling summary (scale-up/down events, final active core count).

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
dispatch by type, auto-scale predicates, stream enqueue, core spawn/retire,
extended statistics, argument validation, and full end-to-end task cycles —
144 checks in total. Run with `make test`.
