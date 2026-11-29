# Benchmark harness

`lob_bench` measures the matching engine on a recorded request stream and
reports latency percentiles and throughput. Everything below was added in
this fork; the upstream project timed requests inside
`Process_Orders/OrderPipeline.cpp` and analysed the resulting CSV with
`Process_Orders/data_visualisation.py`.

## What is timed

The request file is parsed into a flat array before the clock starts, so one
sample covers exactly one call into `Book` (for example `addLimitOrder`) and
nothing else: no text parsing, no I/O. The upstream loop parsed each line with
an `istringstream` inside the timed region and wrote a CSV line per request,
so upstream figures and the figures here are not directly comparable. Compare
variants of the book with each other, using this harness for both.

Each run makes two passes over the stream, each on a freshly primed book:

1. **Throughput pass.** The requests are replayed back to back with no
   per-request timing; `steady_clock` around the loop gives requests/s.
2. **Latency pass.** Each request is timed on its own (below). With the
   fenced timer reads this loop takes about a third longer than the untimed
   one on the test machine, which is why it is not used for throughput.

The harness builds against upstream's `Book` as well, so the baseline is
measured the same way. `Book::reserve()` and `Book::capacity()` are used only
when they exist (they are new in this fork).

## Clock

Per-request latency is read from the CPU timestamp counter, calibrated against
`std::chrono::steady_clock` over 300 ms at start-up. The reads are serialised:
`lfence; rdtsc; lfence` before the request and `rdtscp; lfence` after it, so
the CPU cannot start the request early or retire the second read before the
request has finished. Fences are not free: the median cost of an empty pair of
reads is measured at start-up (20 ns on the test machine), printed, and
subtracted from every sample.

- On the test machine (AMD Ryzen 5 5600H) the TSC advances in steps of about
  33 ticks at 3.29 GHz, so individual samples are quantised to roughly 10 ns.
  `steady_clock` on Windows ticks every 100 ns, which is coarser than most of
  the operations being measured; that is why the upstream CSV contains only
  multiples of 100.
- The Windows results in `results/` (everything outside `results/linux/`)
  predate the fences: those reads cost roughly 10 ns per sample, were included
  in the reported latencies, and requests/s came from the timed loop.
- Wall time, and therefore requests per second, is measured with
  `steady_clock` around the whole loop.

## Reducing noise

`--pin <core>` sets the thread affinity to one core and raises the process to
`HIGH_PRIORITY_CLASS` on Windows (`sched_setaffinity` on Linux).

All comparisons in this repository were run as interleaved A/B (or A/B/C)
sequences: run 1 of each binary, then run 2 of each, and so on, so every
variant sees the same background load, thermal state and clock behaviour.
The median of seven such runs is reported.

## Growth inside the timed loop

An earlier version of this README said `max` was dominated by OS preemption.
For this fork that was wrong. The order map started at 32,768 slots and
doubled at half load, so it rehashed once inside the timed loop, at request
10,531 of the seed-42 stream: a single pause of 620 to 675 µs in the Linux
measurements. The order pool also allocated three new chunks inside the loop.
That fits the Windows runs in `results/ab_flatmap/`, where the fork's max was
303 to 339 µs in all seven runs against a median of 193 µs for upstream.

`lob_bench` now calls `Book::reserve()` before priming (`--reserve-orders`,
default 32,768; `--reserve-levels`, default 512 per map). Peak use in the
seed-42 stream is 21,144 live orders and 186 buy, 186 sell and 264 stop levels.
It also compares `Book::capacity()` before and after the timed loop, and
flags the run if any map or pool grew. With the reserve, one pinned run here
went from a 621 µs max to 63 µs; p50 to p99.9 did not move.

`max` is still a single sample and still noisy (one of the seven upstream runs
in `results/linux/` hit 2.5 ms), so compare medians of p99.9 first.

## Data

- `Generate_Orders/initialOrders.txt` (upstream's file, 11,000 resting orders
  around price 300) primes the book before the clock starts.
- `Generate_Orders/orders.txt` is produced by
  `lob_generate --orders 5000000 --seed 42`. The same seed reproduces the
  file byte for byte (checked with md5). It is about 135 MB and ignored by
  git. While generating, every cancel and modify is validated against the
  live book, so each request in the stream is applicable when replayed.

Request mix of the 5,000,000-request stream:

| request type     | count   | share  |
|------------------|--------:|-------:|
| AddLimit         | 953,142 | 19.06% |
| ModifyLimit      | 901,542 | 18.03% |
| CancelLimit      | 595,450 | 11.91% |
| AddStop          | 461,637 |  9.23% |
| AddStopLimit     | 441,719 |  8.83% |
| CancelStop       | 369,764 |  7.40% |
| ModifyStop       | 369,377 |  7.39% |
| CancelStopLimit  | 358,563 |  7.17% |
| ModifyStopLimit  | 299,033 |  5.98% |
| Market           | 124,901 |  2.50% |
| AddMarketLimit   | 124,872 |  2.50% |

## Usage

```
lob_bench [--initial Generate_Orders/initialOrders.txt]
          [--orders  Generate_Orders/orders.txt]
          [--runs 5] [--pin 4] [--label name] [--csv out.csv]
          [--reserve-orders 32768] [--reserve-levels 512]
```

The report has one row per run, a "median run" row (median by wall time), and
a per-request-type table for the final run. `--csv` writes one row per run,
including the timer overhead that was subtracted. Lines with fewer fields than
their request type needs are skipped and reported on stderr.

## Results layout

| path                     | contents                                                                   |
|--------------------------|----------------------------------------------------------------------------|
| `results/baseline.*`     | pinned 5-run report for the upstream book, built with this harness         |
| `results/final.*`        | pinned 5-run report for this fork (object pools + flat hash maps)          |
| `results/ab_pool/`       | 7 interleaved runs, upstream vs object pools                               |
| `results/ab_flatmap/`    | 7 interleaved runs, upstream vs object pools vs object pools + flat maps   |
| `results/linux/`         | 7 interleaved runs, upstream vs object pools vs this branch, current harness (`.csv` and full `.txt` report per run) |

Machine for the Windows results: AMD Ryzen 5 5600H (6 cores, 3.3 GHz base),
16 GB RAM, Windows 11, g++ 16.1 (MSYS2 mingw64), CMake Release (`-O3`).

Machine for `results/linux/`: the same laptop on Linux Mint 22 (kernel 6.8),
g++ 13.3 at `-O3 -DNDEBUG`, `amd-pstate-epp` with the
`balance_performance` preference, boost on, mains power, pinned to core 4
with `taskset` and `--pin 4`. A desktop session with a browser was running.
The three variants are upstream at `af6e534`, object pools only at
`29d18ab`, and this branch.
