# cache-eviction-bench (Research Project)

**Research Question:** How close does the lock-free-friendly **SIEVE** algorithm (NSDI 2024) get to **Belady's OPT/MIN** lower bound compared to **FIFO**, **LRU**, and **Clock** across Zipfian, scan-polluted, and working-set-shift workloads?

## References

1. L. A. Belady, *A Study of Replacement Algorithms for a Virtual-Storage Computer*, **IBM Systems Journal**, vol. 5, no. 2, pp. 78–101, 1966.
2. N. Megiddo and D. S. Modha, *ARC: A Self-Tuning, Low Overhead Replacement Cache*, **USENIX FAST '03**, 2003.
3. Y. Zhang, J. Yang, Y. Yue, Y. Vigfusson, and K. V. Rashmi, *SIEVE is Simpler than LRU: an Efficient Turn-Key Eviction Algorithm for Web Caches*, **USENIX NSDI 2024**.

## Build & Reproduce

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/cache_bench > results/results.csv
```

*(Exact local benchmark CSV is populated after compiling with GCC/CMake.)*

## License

MIT License — see [LICENSE](LICENSE).
