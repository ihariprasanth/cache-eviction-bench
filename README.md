# cache-eviction-bench (Research Report)

**Research Question:** How close does the lock-free-friendly **SIEVE** algorithm (NSDI 2024) get to **Belady's OPT/MIN** lower bound compared to **FIFO**, **LRU**, and **Clock** across Zipfian, scan-polluted, and working-set-shift workloads?

## References

1. L. A. Belady, *A Study of Replacement Algorithms for a Virtual-Storage Computer*, **IBM Systems Journal**, vol. 5, no. 2, pp. 78–101, 1966.
2. N. Megiddo and D. S. Modha, *ARC: A Self-Tuning, Low Overhead Replacement Cache*, **USENIX FAST '03**, 2003.
3. Y. Zhang, J. Yang, Y. Yue, Y. Vigfusson, and K. V. Rashmi, *SIEVE is Simpler than LRU: an Efficient Turn-Key Eviction Algorithm for Web Caches*, **USENIX NSDI 2024**.

## Measured Experimental Results (`GCC 16.2.0 -O2`, `length=40000`, `capacity=64`, `seed=42`)

| Trace | Policy | Capacity | Hit Ratio | Elapsed (ms) |
| --- | --- | ---: | ---: | ---: |
| `zipf_0.9` | FIFO | 64 | 0.4363 | 4.82 |
| `zipf_0.9` | LRU | 64 | 0.4892 | 7.56 |
| `zipf_0.9` | Clock | 64 | 0.5030 | 3.27 |
| `zipf_0.9` | **SIEVE** | 64 | **0.5910** | 5.05 |
| `zipf_0.9` | Belady OPT (oracle) | 64 | 0.7067 | 5.86 |
| `scan_polluted` | FIFO | 64 | 0.4351 | 4.54 |
| `scan_polluted` | LRU | 64 | 0.5185 | 7.12 |
| `scan_polluted` | Clock | 64 | 0.5605 | 4.00 |
| `scan_polluted` | **SIEVE** | 64 | **0.6953** | 4.33 |
| `scan_polluted` | Belady OPT (oracle) | 64 | 0.7014 | 5.16 |
| `working_set_shift` | FIFO | 64 | 0.5282 | 3.66 |
| `working_set_shift` | LRU | 64 | 0.5317 | 6.41 |
| `working_set_shift` | Clock | 64 | 0.5294 | 3.97 |
| `working_set_shift` | SIEVE | 64 | 0.5223 | 5.63 |
| `working_set_shift` | Belady OPT (oracle) | 64 | 0.8106 | 3.70 |

## Key Findings (Including Negative Result)

1. **Skewed Zipfian advantage**: SIEVE beat LRU by **+10.18 percentage points** (`0.5910` vs. `0.4892`) while running faster (`5.05ms` vs. `7.56ms`) and needing no list reordering on cache hits.
2. **Scan resistance**: On the scan-polluted workload (`70%` hot set + `30%` sequential scan), SIEVE achieved **`0.6953`**, within **0.61 percentage points** of the offline oracle Belady OPT (`0.7014`).
3. **Negative finding — abrupt uniform shift**: On `working_set_shift` (uniform access across two disjoint 121-key sets), SIEVE (`0.5223`) slightly trailed LRU (`0.5317`), Clock (`0.5294`), and FIFO (`0.5282`), showing its lazy retention provides no edge when keys lack popularity skew.

## Limitations

- Single-threaded synthetic traces (no variable object sizes, TTLs, or real multi-threaded lock contention).
- Single seed (`42`) and fixed capacity (`64`).

## Build & Reproduce

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/cache_bench
```

## License

MIT License — see [LICENSE](LICENSE).
