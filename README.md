# cache-eviction-bench v2.0

A modular C++20 cache eviction research suite, multi-threaded contention benchmark, variable-size + TTL simulator, trace replayer, SVG chart generator, and interactive browser visualizer comparing **9 eviction policies**:

**FIFO · LRU · Clock · 2Q · ARC · S3-FIFO · W-TinyLFU · SIEVE (NSDI 2024) · Belady OPT (1966)**

**Interactive Live Visualizer:** https://ihariprasanth.github.io/cache-eviction-bench/

## Research Question

How do modern turn-key eviction algorithms (**SIEVE**, **S3-FIFO**, **W-TinyLFU**, **ARC**, **2Q**) compare against classic baselines (**FIFO**, **LRU**, **Clock**) and the offline **Belady OPT** oracle across skewed, scan-polluted, shifting, variable-size/TTL, and multi-threaded workloads — both in **hit/miss ratio** and in **wall-clock throughput / p99 tail latency**?

## References

1. L. A. Belady, *A Study of Replacement Algorithms for a Virtual-Storage Computer*, **IBM Systems Journal**, 5(2):78–101, 1966.
2. T. Johnson and D. Shasha, *2Q: A Low Overhead High Performance Buffer Management Replacement Algorithm*, **VLDB '94**, 1994.
3. N. Megiddo and D. S. Modha, *ARC: A Self-Tuning, Low Overhead Replacement Cache*, **USENIX FAST '03**, 2003.
4. G. Einziger, R. Friedman, and B. Manes, *TinyLFU: A Highly Efficient Cache Admission Policy*, **ACM ToS**, 2017.
5. J. Yang, Y. Zhang, Z. Qiu, Y. Yue, and K. V. Rashmi, *FIFO Queues are All You Need for Cache Eviction (S3-FIFO)*, **ACM SOSP '23**, 2023.
6. Y. Zhang, J. Yang, Y. Yue, Y. Vigfusson, and K. V. Rashmi, *SIEVE is Simpler than LRU: an Efficient Turn-Key Eviction Algorithm for Web Caches*, **USENIX NSDI '24**, 2024.

## Architecture

```text
include/ceb/
├── types.hpp                 # Request, PolicyResult, BytePolicyResult, CachePolicy
├── trace.hpp                 # Synthetic generators + plain/CSV/ARC trace loader
├── byte_cache.hpp            # Variable-size + TTL simulator (OHR vs BHR)
├── concurrent_bench.hpp      # Multi-threaded mutex vs shared_mutex benchmark
└── policies/                 # FIFO, LRU, Clock, 2Q, ARC, S3-FIFO, W-TinyLFU, SIEVE, Belady OPT
src/main.cpp                  # CLI (--sweep, --byte-ttl, --threads, --trace, --json, --self-test)
tests/test_policies.cpp       # CTest unit suite (always-on require(), OPT upper bound, TTL, CSV, threads)
scripts/generate_charts.py    # Zero-dependency CSV -> dark SVG charts + docs/data.js
docs/                         # Tier 3 Interactive Web Visualizer (GitHub Pages)
data/results/                 # Reproducible raw CSV outputs
```

## Miss Ratio Curves (5 Seeds, Mean ± 95% CI)

Measured with `GCC 16.2.0` (`-DCMAKE_BUILD_TYPE=Release`), `30,000` requests per seed across capacities `16, 32, 64, 128, 256` (`5` independent seeds). Raw data: [`data/results/sweep_summary.csv`](data/results/sweep_summary.csv).

![Zipf(0.9) Miss Ratio Curve](docs/charts/mrc_zipf.svg)

![Scan-Polluted Miss Ratio Curve](docs/charts/mrc_scan.svg)

![Working-Set Shift Miss Ratio Curve](docs/charts/mrc_shift.svg)

### Snapshot at `capacity = 64` (Mean Hit Ratio ± 95% CI)

| Policy | `zipf_0.9` | `scan_polluted` | `working_set_shift` | `scan_polluted` Time (ms) |
| --- | ---: | ---: | ---: | ---: |
| FIFO | `0.4334 ± 0.0011` | `0.4345 ± 0.0026` | `0.5260 ± 0.0033` | `2.48` |
| LRU | `0.4866 ± 0.0017` | `0.5173 ± 0.0022` | `0.5273 ± 0.0036` | `4.23` |
| Clock | `0.5017 ± 0.0020` | `0.5589 ± 0.0025` | `0.5273 ± 0.0031` | `3.07` |
| 2Q | `0.5515 ± 0.0027` | `0.6834 ± 0.0017` | `0.5259 ± 0.0032` | `3.01` |
| ARC | `0.5511 ± 0.0023` | **`0.6950 ± 0.0015`** | `0.5268 ± 0.0032` | `5.11` |
| S3-FIFO | `0.5779 ± 0.0020` | `0.6944 ± 0.0014` | `0.5268 ± 0.0052` | `3.35` |
| W-TinyLFU | `0.5753 ± 0.0040` | `0.6948 ± 0.0015` | `0.5231 ± 0.0037` | `6.73` |
| **SIEVE** | **`0.5879 ± 0.0039`** | `0.6946 ± 0.0015` | `0.5225 ± 0.0027` | **`2.42`** |
| Belady OPT (oracle) | `0.7047 ± 0.0012` | `0.7011 ± 0.0014` | `0.8088 ± 0.0014` | `8.91` |

## Variable Object Size & TTL (Object vs. Byte Hit Ratio)

Synthetic CDN-style Zipf(`0.9`) workload (`30,000` requests, `400` objects sized `1 KB`–`256 KB`, TTLs `150`/`500`/`1500`/persistent). Raw data: [`data/results/byte_ttl_results.csv`](data/results/byte_ttl_results.csv).

![Variable Object Size and TTL](docs/charts/byte_vs_object.svg)

- At **`1 MB` budget**, **SIEVE** reaches **`0.4529` OHR / `0.2057` BHR** vs. **LRU `0.3449` OHR / `0.1384` BHR** (`+10.8 pp` OHR, `+6.7 pp` BHR).
- At **`4 MB` budget**, **LRU** slightly leads (`0.5696` vs. `0.5608` OHR, `0.3467` vs. `0.3305` BHR) because SIEVE retained more older entries long enough to hit TTL expiry (`1,657` expirations vs. `771`).

## Multi-Threaded Contention (1–8 Worker Threads)

Shared cache (`cap=128`), `50,000` Zipf(`0.9`) ops per thread. `LRU` acquires an exclusive `std::mutex` on every hit (list splice), while `FIFO`, `Clock`, and `SIEVE` use `std::shared_mutex` + `std::atomic<bool>` hit flags. Raw data: [`data/results/thread_bench.csv`](data/results/thread_bench.csv).

![Multi-Threaded Throughput and p99 Latency](docs/charts/throughput_p99.svg)

## Key Findings (Including Honest Negative Results)

1. **Skewed traffic winner:** Under `zipf_0.9`, **SIEVE (`0.5879`)** outperformed **S3-FIFO (`0.5779`)**, **W-TinyLFU (`0.5753`)**, **2Q (`0.5515`)**, **ARC (`0.5511`)**, and **LRU (`0.4866`)** while taking only `3.08 ms` (faster than LRU, 2Q, ARC, and W-TinyLFU).
2. **Near-oracle scan resistance at lowest CPU cost:** On `scan_polluted`, ARC (`0.6950`), W-TinyLFU (`0.6948`), SIEVE (`0.6946`), and S3-FIFO (`0.6944`) all landed within **`0.7 pp`** of Belady OPT (`0.7011`) — crushing LRU (`0.5173`) — with **SIEVE fastest (`2.42 ms`, 2.8× faster than W-TinyLFU)**.
3. **Negative finding #1 — abrupt uniform shift:** On `working_set_shift` (disjoint 121-key uniform phases), SIEVE (`0.5225`) and W-TinyLFU (`0.5231`) slightly trailed Clock (`0.5273`), LRU (`0.5273`), and S3-FIFO (`0.5268`). Without popularity skew, lazy retention offers no advantage.
4. **Negative finding #2 — global `std::shared_mutex` overhead:** Under a single global lock at ~28–36% miss rate on MinGW-W64 Windows threads, `std::shared_mutex` achieved **lower raw throughput** (`0.95 M/s` at 8T) than LRU's simple `std::mutex` (`2.44 M/s`), **even though SIEVE reduced p99 tail latency** at 2T (`27.9` vs. `45.5 µs`), 4T (`115.6` vs. `140.7 µs`), and 8T (`243.2` vs. `301.4 µs`) with `+7.6 pp` higher hit ratio (`71.81%` vs. `64.18%`). This demonstrates why production caches pair SIEVE with **sharded buckets** instead of one global reader-writer lock.

## Limitations

- Public real-world traces (e.g., Twitter/MSR) are not bundled inside the repo due to size and redistribution terms; `--trace <path>` supports replaying plain-key, CSV (`key[,size[,ttl[,ts]]]`), and ARC block-range files directly.
- In `byte_cache.hpp`, `Clock` and `SIEVE` share the same reverse-hand eviction traversal, yielding identical metrics on the variable-size + TTL run; implementing separate circular slot indexing for byte-bounded Clock is a clean future refinement.
- Multi-threaded numbers reflect a single Windows MinGW-W64 host with one global lock (no bucket sharding).

## Build, Test & Reproduce

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure

# Run full experiments (sweep + variable-size/TTL + multi-threaded)
./build/cache_bench --all --len 30000 --seeds 5 --out-dir data/results

# Replay any plain-key, CSV, or ARC-format trace file
./build/cache_bench --trace data/sample_arc_trace.txt --cap 16 --json

# Regenerate all 5 SVG charts + docs/data.js for the interactive visualizer
python3 scripts/generate_charts.py
```

## License

MIT License — see [LICENSE](LICENSE).
