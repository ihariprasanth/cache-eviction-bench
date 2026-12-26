// cache-eviction-bench v2.0
// Modular C++20 benchmark suite comparing FIFO, LRU, Clock, 2Q, ARC, S3-FIFO,
// W-TinyLFU, SIEVE, and Belady MIN (OPT) across:
//   - Multi-seed capacity sweeps (Miss Ratio Curves w/ mean & 95% CI)
//   - Variable object sizes + TTL expiration (OHR vs BHR)
//   - Multi-threaded shared-cache throughput & p50/p95/p99 latency
//   - Custom trace file replay (plain keys, CSV, ARC block-range format)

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
#include "ceb/types.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static std::vector<std::unique_ptr<ceb::CachePolicy>> make_all_policies(std::size_t cap) {
    std::vector<std::unique_ptr<ceb::CachePolicy>> out;
    out.push_back(std::make_unique<ceb::FifoPolicy>(cap));
    out.push_back(std::make_unique<ceb::LruPolicy>(cap));
    out.push_back(std::make_unique<ceb::ClockPolicy>(cap));
    out.push_back(std::make_unique<ceb::TwoQPolicy>(cap));
    out.push_back(std::make_unique<ceb::ArcPolicy>(cap));
    out.push_back(std::make_unique<ceb::S3FifoPolicy>(cap));
    out.push_back(std::make_unique<ceb::WTinyLfuPolicy>(cap));
    out.push_back(std::make_unique<ceb::SievePolicy>(cap));
    return out;
}

static ceb::PolicyResult eval_policy(ceb::CachePolicy& policy, const std::vector<std::int64_t>& keys) {
    policy.reset();
    ceb::PolicyResult res;
    res.requests = keys.size();
    for (std::int64_t k : keys) {
        if (policy.access(k)) ++res.hits;
        else ++res.misses;
    }
    res.evictions = policy.evictions();
    return res;
}

static std::unique_ptr<ceb::CachePolicy> make_policy_by_name(const std::string& name, std::size_t cap) {
    std::string low = name;
    std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (low == "fifo") return std::make_unique<ceb::FifoPolicy>(cap);
    if (low == "lru") return std::make_unique<ceb::LruPolicy>(cap);
    if (low == "clock") return std::make_unique<ceb::ClockPolicy>(cap);
    if (low == "2q" || low == "twoq") return std::make_unique<ceb::TwoQPolicy>(cap);
    if (low == "arc") return std::make_unique<ceb::ArcPolicy>(cap);
    if (low == "s3fifo" || low == "s3-fifo") return std::make_unique<ceb::S3FifoPolicy>(cap);
    if (low == "wtinylfu" || low == "w-tinylfu") return std::make_unique<ceb::WTinyLfuPolicy>(cap);
    if (low == "sieve") return std::make_unique<ceb::SievePolicy>(cap);
    return nullptr;
}

struct Stats {
    double mean = 0.0;
    double ci95 = 0.0;
};

static Stats compute_stats(const std::vector<double>& vals) {
    if (vals.empty()) return {};
    double sum = 0.0;
    for (double v : vals) sum += v;
    double mean = sum / static_cast<double>(vals.size());
    if (vals.size() == 1) return {mean, 0.0};
    double var = 0.0;
    for (double v : vals) var += (v - mean) * (v - mean);
    var /= static_cast<double>(vals.size() - 1);
    double se = std::sqrt(var / static_cast<double>(vals.size()));
    // Approximate t_0.975 for small samples (df=4 -> 2.776, df=9 -> 2.262).
    double t = vals.size() <= 5 ? 2.776 : 2.262;
    return {mean, t * se};
}

static void run_self_test() {
    std::vector<std::int64_t> sample = {1, 2, 3, 4, 1, 2, 5, 1, 2, 3, 4, 5};
    auto opt = ceb::run_belady_opt(sample, 3);
    for (auto& p : make_all_policies(3)) {
        auto r = eval_policy(*p, sample);
        if (opt.hit_ratio() + 1e-9 < r.hit_ratio()) {
            std::cerr << "Self-test FAILED: " << p->name() << " beat OPT\n";
            std::exit(1);
        }
    }
    std::cout << "Self-test passed (all 8 policies <= Belady OPT " << std::fixed << std::setprecision(4) << opt.hit_ratio() << ")\n";
}

static void write_sweep_csv(const fs::path& out_path, std::size_t trace_len, int num_seeds) {
    const std::vector<std::size_t> caps = {16, 32, 64, 128, 256};
    const std::vector<std::pair<std::string, std::function<std::vector<std::int64_t>(std::uint32_t)>>> workloads = {
        {"zipf_0.9", [&](std::uint32_t seed) { return ceb::make_zipf_keys(trace_len, 500, 0.9, seed); }},
        {"scan_polluted", [&](std::uint32_t seed) { return ceb::make_scan_keys(trace_len, 48, 800, seed); }},
        {"working_set_shift", [&](std::uint32_t seed) { return ceb::make_shift_keys(trace_len, seed); }},
    };

    std::ofstream out(out_path);
    out << "trace,policy,capacity,seeds,mean_hit_ratio,ci95_hit_ratio,mean_miss_ratio,mean_elapsed_ms\n";
    for (const auto& [wname, gen] : workloads) {
        std::vector<std::vector<std::int64_t>> seed_traces;
        for (int s = 0; s < num_seeds; ++s) {
            seed_traces.push_back(gen(static_cast<std::uint32_t>(42 + s * 17)));
        }
        for (std::size_t cap : caps) {
            std::vector<std::string> names = {"FIFO", "LRU", "Clock", "2Q", "ARC", "S3-FIFO", "W-TinyLFU", "SIEVE", "Belady_OPT"};
            for (const auto& pname : names) {
                std::vector<double> hrs;
                std::vector<double> times;
                for (int s = 0; s < num_seeds; ++s) {
                    auto t0 = std::chrono::steady_clock::now();
                    double hr = 0.0;
                    if (pname == "Belady_OPT") {
                        hr = ceb::run_belady_opt(seed_traces[static_cast<std::size_t>(s)], cap).hit_ratio();
                    } else {
                        auto pol = make_policy_by_name(pname, cap);
                        hr = eval_policy(*pol, seed_traces[static_cast<std::size_t>(s)]).hit_ratio();
                    }
                    auto t1 = std::chrono::steady_clock::now();
                    hrs.push_back(hr);
                    times.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
                }
                auto hst = compute_stats(hrs);
                auto tst = compute_stats(times);
                out << wname << "," << pname << "," << cap << "," << num_seeds << ","
                    << std::fixed << std::setprecision(5) << hst.mean << ","
                    << hst.ci95 << "," << (1.0 - hst.mean) << ","
                    << std::setprecision(3) << tst.mean << "\n";
            }
        }
    }
    std::cout << "Wrote " << out_path.string() << "\n";
}

static void write_byte_ttl_csv(const fs::path& out_path) {
    auto trace = ceb::make_cdn_byte_ttl_trace(30000, 400, 42);
    const std::vector<std::size_t> budgets_kb = {256, 512, 1024, 2048, 4096};
    const std::vector<ceb::BytePolicyKind> kinds = {
        ceb::BytePolicyKind::FIFO,
        ceb::BytePolicyKind::LRU,
        ceb::BytePolicyKind::Clock,
        ceb::BytePolicyKind::SIEVE,
    };

    std::ofstream out(out_path);
    out << "capacity_kb,policy,object_hit_ratio,byte_hit_ratio,evictions,ttl_expirations\n";
    for (std::size_t kb : budgets_kb) {
        for (auto kind : kinds) {
            auto r = ceb::run_byte_ttl_cache(trace, kb * 1024, kind);
            out << kb << "," << ceb::byte_policy_name(kind) << ","
                << std::fixed << std::setprecision(5) << r.object_hit_ratio() << ","
                << r.byte_hit_ratio() << "," << r.evictions << "," << r.ttl_expirations << "\n";
        }
    }
    std::cout << "Wrote " << out_path.string() << "\n";
}

static void write_thread_csv(const fs::path& out_path) {
    auto keys = ceb::make_zipf_keys(50000, 500, 0.9, 42);
    auto results = ceb::run_concurrent_suite(keys, 128, {1, 2, 4, 8});
    std::ofstream out(out_path);
    out << "policy,threads,capacity,total_ops,elapsed_ms,ops_per_sec,hit_ratio,p50_us,p95_us,p99_us\n";
    for (const auto& r : results) {
        out << r.policy << "," << r.threads << "," << r.capacity << "," << r.total_ops << ","
            << std::fixed << std::setprecision(3) << r.elapsed_ms << ","
            << std::setprecision(1) << r.ops_per_sec << ","
            << std::setprecision(5) << r.hit_ratio << ","
            << std::setprecision(3) << r.p50_us << "," << r.p95_us << "," << r.p99_us << "\n";
    }
    std::cout << "Wrote " << out_path.string() << "\n";
}

static int run_trace_replay(const std::string& trace_path, const std::string& single_policy, std::size_t cap, bool as_json) {
    auto reqs = ceb::load_trace_file(trace_path);
    std::vector<std::int64_t> keys;
    keys.reserve(reqs.size());
    for (const auto& r : reqs) keys.push_back(r.key);

    struct Row { std::string policy; double hr; double ms; std::size_t evictions; };
    std::vector<Row> rows;

    if (!single_policy.empty() && single_policy != "all") {
        auto t0 = std::chrono::steady_clock::now();
        double hr = 0.0;
        std::size_t ev = 0;
        if (single_policy == "opt" || single_policy == "OPT" || single_policy == "Belady_OPT") {
            auto r = ceb::run_belady_opt(keys, cap);
            hr = r.hit_ratio();
            ev = r.evictions;
        } else {
            auto p = make_policy_by_name(single_policy, cap);
            if (!p) {
                std::cerr << "Unknown policy: " << single_policy << "\n";
                return 2;
            }
            auto r = eval_policy(*p, keys);
            hr = r.hit_ratio();
            ev = r.evictions;
        }
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        rows.push_back({single_policy, hr, ms, ev});
    } else {
        for (auto& p : make_all_policies(cap)) {
            auto t0 = std::chrono::steady_clock::now();
            auto r = eval_policy(*p, keys);
            double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            rows.push_back({p->name(), r.hit_ratio(), ms, r.evictions});
        }
        auto t0 = std::chrono::steady_clock::now();
        auto opt = ceb::run_belady_opt(keys, cap);
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        rows.push_back({"Belady_OPT", opt.hit_ratio(), ms, opt.evictions});
    }

    if (as_json) {
        std::cout << "{\n  \"trace\": \"" << trace_path << "\",\n  \"requests\": " << keys.size()
                  << ",\n  \"capacity\": " << cap << ",\n  \"results\": [\n";
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto& r = rows[i];
            std::cout << "    {\"policy\": \"" << r.policy << "\", \"hit_ratio\": "
                      << std::fixed << std::setprecision(5) << r.hr
                      << ", \"evictions\": " << r.evictions
                      << ", \"elapsed_ms\": " << std::setprecision(3) << r.ms << "}"
                      << (i + 1 < rows.size() ? "," : "") << "\n";
        }
        std::cout << "  ]\n}\n";
    } else {
        std::cout << "policy,requests,capacity,hit_ratio,evictions,elapsed_ms\n";
        for (const auto& r : rows) {
            std::cout << r.policy << "," << keys.size() << "," << cap << ","
                      << std::fixed << std::setprecision(5) << r.hr << ","
                      << r.evictions << "," << std::setprecision(3) << r.ms << "\n";
        }
    }
    return 0;
}

int main(int argc, char* argv[]) {
    bool do_sweep = false;
    bool do_byte_ttl = false;
    bool do_threads = false;
    bool as_json = false;
    bool do_self_test = false;
    std::string trace_path;
    std::string policy = "all";
    std::string out_dir = "data/results";
    std::size_t cap = 64;
    std::size_t trace_len = 25000;
    int seeds = 5;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--self-test") do_self_test = true;
        else if (a == "--sweep") do_sweep = true;
        else if (a == "--byte-ttl") do_byte_ttl = true;
        else if (a == "--threads") do_threads = true;
        else if (a == "--all") { do_sweep = do_byte_ttl = do_threads = true; }
        else if (a == "--json") as_json = true;
        else if (a == "--trace" && i + 1 < argc) trace_path = argv[++i];
        else if (a == "--policy" && i + 1 < argc) policy = argv[++i];
        else if (a == "--out-dir" && i + 1 < argc) out_dir = argv[++i];
        else if (a == "--cap" && i + 1 < argc) cap = static_cast<std::size_t>(std::stoull(argv[++i]));
        else if (a == "--len" && i + 1 < argc) trace_len = static_cast<std::size_t>(std::stoull(argv[++i]));
        else if (a == "--seeds" && i + 1 < argc) seeds = std::stoi(argv[++i]);
        else if (a == "--help" || a == "-h") {
            std::cout << "Usage: cache_bench [--self-test] [--all | --sweep --byte-ttl --threads] "
                      << "[--out-dir DIR] [--len N] [--seeds S] [--trace FILE --cap C --policy P --json]\n";
            return 0;
        }
    }

    if (do_self_test) {
        run_self_test();
        return 0;
    }
    if (!trace_path.empty()) {
        return run_trace_replay(trace_path, policy, cap, as_json);
    }
    if (do_sweep || do_byte_ttl || do_threads) {
        fs::create_directories(out_dir);
        if (do_sweep) write_sweep_csv(fs::path(out_dir) / "sweep_summary.csv", trace_len, seeds);
        if (do_byte_ttl) write_byte_ttl_csv(fs::path(out_dir) / "byte_ttl_results.csv");
        if (do_threads) write_thread_csv(fs::path(out_dir) / "thread_bench.csv");
        return 0;
    }

    // Default quick benchmark (compatible with v1 smoke runs, now with all 9 policies).
    const auto traces = std::vector<std::pair<std::string, std::vector<std::int64_t>>>{
        {"zipf_0.9", ceb::make_zipf_keys(20000, 500, 0.9, 42)},
        {"scan_polluted", ceb::make_scan_keys(20000, 48, 800, 42)},
        {"working_set_shift", ceb::make_shift_keys(20000, 42)},
    };
    std::cout << "trace,policy,capacity,hit_ratio,evictions,elapsed_ms\n";
    for (const auto& [name, keys] : traces) {
        for (auto& p : make_all_policies(cap)) {
            auto t0 = std::chrono::steady_clock::now();
            auto r = eval_policy(*p, keys);
            double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            std::cout << name << "," << p->name() << "," << cap << ","
                      << std::fixed << std::setprecision(4) << r.hit_ratio() << ","
                      << r.evictions << "," << std::setprecision(2) << ms << "\n";
        }
        auto t0 = std::chrono::steady_clock::now();
        auto opt = ceb::run_belady_opt(keys, cap);
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::cout << name << ",Belady_OPT," << cap << ","
                  << std::fixed << std::setprecision(4) << opt.hit_ratio() << ","
                  << opt.evictions << "," << std::setprecision(2) << ms << "\n";
    }
    return 0;
}
