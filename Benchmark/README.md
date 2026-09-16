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

## Clock

Per-request latency is read from the CPU timestamp counter (`rdtsc`),
calibrated against `std::chrono::steady_clock` over 300 ms at start-up.

- On the test machine (AMD Ryzen 5 5600H) the TSC advances in steps of about
  33 ticks at 3.29 GHz, so individual samples are quantised to roughly 10 ns.
  `steady_clock` on Windows ticks every 100 ns, which is coarser than most of
  the operations being measured; that is why the upstream CSV contains only
  multiples of 100.
- The two `rdtsc` reads cost roughly 10 ns per sample and are included in the
  reported latencies.
- Wall time, and therefore requests per second, is measured with
  `steady_clock` around the whole loop.

## Reducing noise

`--pin <core>` sets the thread affinity to one core and raises the process to
`HIGH_PRIORITY_CLASS` on Windows (`sched_setaffinity` on Linux).

All comparisons in this repository were run as interleaved A/B (or A/B/C)
sequences: run 1 of each binary, then run 2 of each, and so on, so every
variant sees the same background load, thermal state and clock behaviour.
The median of seven such runs is reported. `max` is dominated by rare OS
preemption and is not a useful comparison metric; p99.9 is.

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
```

The report has one row per run, a "median run" row (median by wall time), and
a per-request-type table for the final run. `--csv` writes one row per run.

## Results layout

| path                     | contents                                                                   |
|--------------------------|----------------------------------------------------------------------------|
| `results/baseline.*`     | pinned 5-run report for the upstream book, built with this harness         |
| `results/final.*`        | pinned 5-run report for this fork (object pools + flat hash maps)          |
| `results/ab_pool/`       | 7 interleaved runs, upstream vs object pools                               |
| `results/ab_flatmap/`    | 7 interleaved runs, upstream vs object pools vs object pools + flat maps   |

Machine for all recorded results: AMD Ryzen 5 5600H (6 cores, 3.3 GHz base),
16 GB RAM, Windows 11, g++ 16.1 (MSYS2 mingw64), CMake Release (`-O3`).
