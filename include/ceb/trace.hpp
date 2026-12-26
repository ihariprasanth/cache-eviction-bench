#pragma once

#include "ceb/types.hpp"

#include <cmath>
#include <cstdint>
#include <fstream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace ceb {

inline std::vector<std::int64_t> make_zipf_keys(std::size_t len, int universe, double alpha, std::uint32_t seed) {
    std::mt19937 rng(seed);
    std::vector<double> weights(static_cast<std::size_t>(universe));
    for (int i = 0; i < universe; ++i) {
        weights[static_cast<std::size_t>(i)] = 1.0 / std::pow(static_cast<double>(i + 1), alpha);
    }
    std::discrete_distribution<int> dist(weights.begin(), weights.end());
    std::vector<std::int64_t> out(len);
    for (auto& x : out) x = dist(rng);
    return out;
}

inline std::vector<std::int64_t> make_scan_keys(std::size_t len, int hot_set, int scan_span, std::uint32_t seed) {
    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> hot(0, hot_set - 1);
    std::uniform_real_distribution<double> coin(0.0, 1.0);
    std::vector<std::int64_t> out;
    out.reserve(len);
    int scan_cursor = hot_set;
    for (std::size_t i = 0; i < len; ++i) {
        if (coin(rng) < 0.7) {
            out.push_back(hot(rng));
        } else {
            out.push_back(scan_cursor++);
            if (scan_cursor >= hot_set + scan_span) scan_cursor = hot_set;
        }
    }
    return out;
}

inline std::vector<std::int64_t> make_shift_keys(std::size_t len, std::uint32_t seed) {
    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> phase1(0, 120);
    std::uniform_int_distribution<int> phase2(500, 620);
    std::vector<std::int64_t> out(len);
    for (std::size_t i = 0; i < len; ++i) {
        out[i] = (i < len / 2) ? phase1(rng) : phase2(rng);
    }
    return out;
}

// CDN-style variable object sizes + TTL expiration workload (deterministic synthetic).
// Keys follow Zipf(0.9); cold/rare tail items skew larger (like video chunks vs HTML assets).
inline std::vector<Request> make_cdn_byte_ttl_trace(std::size_t len, int universe, std::uint32_t seed) {
    std::mt19937 rng(seed);
    std::vector<double> weights(static_cast<std::size_t>(universe));
    std::vector<std::size_t> obj_sizes(static_cast<std::size_t>(universe));
    std::vector<std::uint64_t> obj_ttls(static_cast<std::size_t>(universe));

    // Size buckets in bytes: 1 KB, 4 KB, 16 KB, 64 KB, 256 KB
    static constexpr std::size_t kSizes[5] = {1024, 4096, 16384, 65536, 262144};
    std::discrete_distribution<int> small_dist({45, 35, 15, 4, 1});
    std::discrete_distribution<int> large_dist({10, 15, 25, 30, 20});
    std::discrete_distribution<int> ttl_dist({15, 35, 35, 15});
    static constexpr std::uint64_t kTtls[4] = {150, 500, 1500, 0};  // 0 = persistent

    for (int i = 0; i < universe; ++i) {
        auto idx = static_cast<std::size_t>(i);
        weights[idx] = 1.0 / std::pow(static_cast<double>(i + 1), 0.9);
        bool hot_obj = i < universe / 5;
        obj_sizes[idx] = kSizes[hot_obj ? small_dist(rng) : large_dist(rng)];
        obj_ttls[idx] = kTtls[ttl_dist(rng)];
    }

    std::discrete_distribution<int> key_dist(weights.begin(), weights.end());
    std::vector<Request> out;
    out.reserve(len);
    for (std::size_t t = 0; t < len; ++t) {
        int k = key_dist(rng);
        auto idx = static_cast<std::size_t>(k);
        out.push_back(Request{k, obj_sizes[idx], static_cast<std::uint64_t>(t + 1), obj_ttls[idx]});
    }
    return out;
}

// Loads plain-key lines, CSV ("key[,size[,ttl[,timestamp]]]"), or ARC trace format ("start_block count ignored ts").
inline std::vector<Request> load_trace_file(const std::string& path, std::size_t max_requests = 0) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("Cannot open trace file: " + path);

    std::vector<Request> out;
    std::string line;
    std::uint64_t seq = 0;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        // Skip CSV header if non-numeric.
        if (line.find("key") != std::string::npos || line.find("KEY") != std::string::npos) continue;

        if (line.find(',') != std::string::npos) {
            std::stringstream ss(line);
            std::string tok;
            Request req;
            int col = 0;
            while (std::getline(ss, tok, ',')) {
                if (tok.empty()) { ++col; continue; }
                if (col == 0) req.key = std::stoll(tok);
                else if (col == 1) req.size_bytes = static_cast<std::size_t>(std::stoull(tok));
                else if (col == 2) req.ttl = std::stoull(tok);
                else if (col == 3) req.timestamp = std::stoull(tok);
                ++col;
            }
            if (req.timestamp == 0) req.timestamp = ++seq;
            else ++seq;
            if (req.size_bytes == 0) req.size_bytes = 1;
            out.push_back(req);
            if (max_requests > 0 && out.size() >= max_requests) break;
            continue;
        }

        std::istringstream iss(line);
        std::vector<std::int64_t> nums;
        std::int64_t val = 0;
        while (iss >> val) nums.push_back(val);
        if (nums.empty()) continue;

        // ARC .lis format: start_block num_blocks ignore trace_id
        if (nums.size() >= 2 && nums[1] > 0 && nums[1] <= 1024 && nums.size() <= 4) {
            std::int64_t start = nums[0];
            std::int64_t count = nums[1];
            for (std::int64_t i = 0; i < count; ++i) {
                out.push_back(Request{start + i, 4096, ++seq, 0});
                if (max_requests > 0 && out.size() >= max_requests) return out;
            }
        } else {
            out.push_back(Request{nums[0], 1, ++seq, 0});
            if (max_requests > 0 && out.size() >= max_requests) break;
        }
    }
    return out;
}

}  // namespace ceb
