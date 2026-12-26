#include "ceb/byte_cache.hpp"
#include "ceb/concurrent_bench.hpp"
#include "ceb/policies/arc.hpp"
#include "ceb/policies/belady_opt.hpp"
#include "ceb/policies/clock.hpp"
#include "ceb/policies/fifo.hpp"
#include "ceb/policies/lru.hpp"
#include "ceb/policies/s3fifo.hpp"
#include "ceb/policies/sieve.hpp"
#include "ceb/policies/twoq.hpp"
#include "ceb/policies/wtinylfu.hpp"
#include "ceb/trace.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <vector>

static void require(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "TEST FAILURE: " << msg << "\n";
        std::exit(1);
    }
}

static std::size_t count_hits(ceb::CachePolicy& p, const std::vector<std::int64_t>& keys) {
    p.reset();
    std::size_t hits = 0;
    for (auto k : keys) {
        if (p.access(k)) ++hits;
    }
    return hits;
}

static void test_belady_upper_bound() {
    auto zipf = ceb::make_zipf_keys(4000, 120, 0.9, 7);
    auto scan = ceb::make_scan_keys(4000, 24, 300, 11);
    auto shift = ceb::make_shift_keys(4000, 13);

    for (std::size_t cap : {1UL, 2UL, 4UL, 16UL, 32UL}) {
        for (const auto* keys : {&zipf, &scan, &shift}) {
            auto opt = ceb::run_belady_opt(*keys, cap);
            std::vector<std::unique_ptr<ceb::CachePolicy>> policies;
            policies.push_back(std::make_unique<ceb::FifoPolicy>(cap));
            policies.push_back(std::make_unique<ceb::LruPolicy>(cap));
            policies.push_back(std::make_unique<ceb::ClockPolicy>(cap));
            policies.push_back(std::make_unique<ceb::TwoQPolicy>(cap));
            policies.push_back(std::make_unique<ceb::ArcPolicy>(cap));
            policies.push_back(std::make_unique<ceb::S3FifoPolicy>(cap));
            policies.push_back(std::make_unique<ceb::WTinyLfuPolicy>(cap));
            policies.push_back(std::make_unique<ceb::SievePolicy>(cap));
            for (auto& p : policies) {
                std::size_t h = count_hits(*p, *keys);
                if (h > opt.hits) {
                    std::cerr << "FAIL: " << p->name() << " cap=" << cap
                              << " beat OPT (" << h << " > " << opt.hits << ")\n";
                    require(false, "online policy must never beat Belady OPT");
                }
            }
        }
    }
}

static void test_arc_adaptation_and_reset() {
    ceb::ArcPolicy arc(8);
    std::vector<std::int64_t> seq = {1, 2, 3, 4, 5, 6, 7, 8, 1, 2, 9, 10, 1, 2, 3, 4};
    std::size_t h1 = count_hits(arc, seq);
    std::size_t h2 = count_hits(arc, seq);
    require(h1 == h2, "ARC must be deterministic after reset()");
}

static void test_byte_ttl_cache() {
    // Same key expires after TTL=5 -> miss at t=6 even with infinite space.
    std::vector<ceb::Request> reqs = {
        {1, 100, 1, 5},
        {1, 100, 4, 5},   // hit (t=4 < expire_at=6)
        {1, 100, 6, 5},   // expired! (t=6 >= 6)
        {2, 2000, 7, 0},  // oversize (> cap 1024), must miss & not crash
    };
    auto res = ceb::run_byte_ttl_cache(reqs, 1024, ceb::BytePolicyKind::SIEVE);
    require(res.object_hits == 1, "expected 1 object hit before TTL expiry");
    require(res.ttl_expirations == 1, "expected 1 TTL expiration");
    require(res.hit_bytes == 100, "expected 100 hit bytes");
    require(res.total_bytes == 2300, "expected 2300 total bytes");
}

static void test_trace_loader_formats() {
    const std::string csv_path = "tmp_test_trace.csv";
    {
        std::ofstream f(csv_path);
        f << "# comment\nkey,size,ttl,timestamp\n42,4096,100,1\n42,4096,100,2\n99,8192,0,3\n";
    }
    auto reqs = ceb::load_trace_file(csv_path);
    std::remove(csv_path.c_str());
    require(reqs.size() == 3, "expected 3 parsed CSV requests");
    require(reqs[0].key == 42 && reqs[0].size_bytes == 4096 && reqs[0].ttl == 100, "bad row 0 parse");
    require(reqs[2].key == 99 && reqs[2].size_bytes == 8192 && reqs[2].ttl == 0, "bad row 2 parse");
}

static void test_concurrent_safety() {
    auto keys = ceb::make_zipf_keys(5000, 100, 0.9, 99);
    auto results = ceb::run_concurrent_suite(keys, 32, {1, 4});
    require(results.size() == 8, "expected 8 concurrent benchmark rows");
    for (const auto& r : results) {
        require(r.ops_per_sec > 0.0, "ops_per_sec must be > 0");
        require(r.hit_ratio >= 0.0 && r.hit_ratio <= 1.0, "hit_ratio out of [0,1]");
        require(r.p99_us >= r.p50_us, "p99 must be >= p50");
    }
}

int main() {
    test_belady_upper_bound();
    test_arc_adaptation_and_reset();
    test_byte_ttl_cache();
    test_trace_loader_formats();
    test_concurrent_safety();
    std::cout << "ALL 5 UNIT TEST SUITES PASSED\n";
    return 0;
}
