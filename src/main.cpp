// Empirical cache eviction benchmark: FIFO, LRU, Clock, SIEVE, and Belady MIN (OPT).
// References:
//   - Belady (1966), IBM Systems Journal: A study of replacement algorithms for a virtual-storage computer.
//   - Megiddo & Modha (2003), USENIX FAST: ARC: A Self-Tuning, Low Overhead Replacement Cache.
//   - Zhang et al. (2024), USENIX NSDI: SIEVE is Simpler than LRU.

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <deque>
#include <iomanip>
#include <iostream>
#include <limits>
#include <list>
#include <random>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct Result {
    std::string trace;
    std::string policy;
    std::size_t capacity;
    double hit_ratio;
    double elapsed_ms;
};

static double run_fifo(const std::vector<int>& trace, std::size_t cap) {
    std::deque<int> q;
    std::unordered_set<int> s;
    std::size_t hits = 0;
    for (int k : trace) {
        if (s.count(k)) { ++hits; continue; }
        if (q.size() == cap) { s.erase(q.front()); q.pop_front(); }
        q.push_back(k);
        s.insert(k);
    }
    return static_cast<double>(hits) / static_cast<double>(trace.size());
}

static double run_lru(const std::vector<int>& trace, std::size_t cap) {
    std::list<int> lru;
    std::unordered_map<int, std::list<int>::iterator> map;
    std::size_t hits = 0;
    for (int k : trace) {
        auto it = map.find(k);
        if (it != map.end()) {
            ++hits;
            lru.splice(lru.begin(), lru, it->second);
            continue;
        }
        if (lru.size() == cap) {
            map.erase(lru.back());
            lru.pop_back();
        }
        lru.push_front(k);
        map[k] = lru.begin();
    }
    return static_cast<double>(hits) / static_cast<double>(trace.size());
}

static double run_clock(const std::vector<int>& trace, std::size_t cap) {
    std::vector<int> keys(cap, -1);
    std::vector<bool> ref(cap, false);
    std::unordered_map<int, std::size_t> pos;
    std::size_t hand = 0, filled = 0, hits = 0;
    for (int k : trace) {
        auto it = pos.find(k);
        if (it != pos.end()) { ++hits; ref[it->second] = true; continue; }
        if (filled < cap) {
            keys[filled] = k;
            ref[filled] = false;
            pos[k] = filled;
            ++filled;
            continue;
        }
        while (ref[hand]) {
            ref[hand] = false;
            hand = (hand + 1) % cap;
        }
        pos.erase(keys[hand]);
        keys[hand] = k;
        ref[hand] = false;
        pos[k] = hand;
        hand = (hand + 1) % cap;
    }
    return static_cast<double>(hits) / static_cast<double>(trace.size());
}

static double run_sieve(const std::vector<int>& trace, std::size_t cap) {
    struct Node { int key; bool visited; };
    std::list<Node> q;  // front = newest, back = oldest
    std::unordered_map<int, std::list<Node>::iterator> map;
    auto hand = q.end();
    std::size_t hits = 0;
    for (int k : trace) {
        auto it = map.find(k);
        if (it != map.end()) {
            ++hits;
            it->second->visited = true;  // O(1), no list reordering!
            continue;
        }
        if (q.size() == cap) {
            if (hand == q.end()) hand = std::prev(q.end());
            while (hand->visited) {
                hand->visited = false;
                if (hand == q.begin()) hand = std::prev(q.end());
                else --hand;
            }
            auto victim = hand;
            if (victim == q.begin()) hand = q.end();
            else hand = std::prev(victim);
            map.erase(victim->key);
            q.erase(victim);
        }
        q.push_front(Node{k, false});
        map[k] = q.begin();
    }
    return static_cast<double>(hits) / static_cast<double>(trace.size());
}

static double run_belady_opt(const std::vector<int>& trace, std::size_t cap) {
    const std::size_t n = trace.size();
    std::vector<std::size_t> next_use(n, n + 1);
    std::unordered_map<int, std::size_t> last_seen;
    for (std::size_t i = n; i-- > 0;) {
        auto it = last_seen.find(trace[i]);
        if (it != last_seen.end()) next_use[i] = it->second;
        last_seen[trace[i]] = i;
    }
    std::unordered_map<int, std::size_t> cache;  // key -> next index
    std::size_t hits = 0;
    for (std::size_t i = 0; i < n; ++i) {
        int k = trace[i];
        auto it = cache.find(k);
        if (it != cache.end()) {
            ++hits;
            it->second = next_use[i];
            continue;
        }
        if (cache.size() == cap) {
            auto victim = cache.begin();
            for (auto cand = cache.begin(); cand != cache.end(); ++cand) {
                if (cand->second > victim->second) victim = cand;
            }
            cache.erase(victim);
        }
        cache[k] = next_use[i];
    }
    return static_cast<double>(hits) / static_cast<double>(n);
}

static std::vector<int> make_zipf_trace(std::size_t len, int universe, double alpha, std::uint32_t seed) {
    std::mt19937 rng(seed);
    std::vector<double> weights(universe);
    for (int i = 0; i < universe; ++i) weights[i] = 1.0 / std::pow(static_cast<double>(i + 1), alpha);
    std::discrete_distribution<int> dist(weights.begin(), weights.end());
    std::vector<int> out(len);
    for (auto& x : out) x = dist(rng);
    return out;
}

static std::vector<int> make_scan_trace(std::size_t len, int hot_set, int scan_span, std::uint32_t seed) {
    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> hot(0, hot_set - 1);
    std::uniform_real_distribution<double> coin(0.0, 1.0);
    std::vector<int> out;
    out.reserve(len);
    int scan_cursor = hot_set;
    for (std::size_t i = 0; i < len; ++i) {
        if (coin(rng) < 0.7) out.push_back(hot(rng));
        else {
            out.push_back(scan_cursor++);
            if (scan_cursor >= hot_set + scan_span) scan_cursor = hot_set;
        }
    }
    return out;
}

static std::vector<int> make_shift_trace(std::size_t len, std::uint32_t seed) {
    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> phase1(0, 120);
    std::uniform_int_distribution<int> phase2(500, 620);
    std::vector<int> out(len);
    for (std::size_t i = 0; i < len; ++i) {
        out[i] = (i < len / 2) ? phase1(rng) : phase2(rng);
    }
    return out;
}

static void self_test() {
    std::vector<int> sample = {1, 2, 3, 4, 1, 2, 5, 1, 2, 3, 4, 5};
    double opt = run_belady_opt(sample, 3);
    double lru = run_lru(sample, 3);
    double sieve = run_sieve(sample, 3);
    assert(opt >= lru);
    assert(opt >= sieve);
    std::cout << "Self-test passed (opt=" << opt << " lru=" << lru << " sieve=" << sieve << ")\n";
}

int main(int argc, char* argv[]) {
    if (argc > 1 && std::string(argv[1]) == "--self-test") {
        self_test();
        return 0;
    }

    const std::size_t cap = 64;
    const std::vector<std::pair<std::string, std::vector<int>>> traces = {
        {"zipf_0.9", make_zipf_trace(40000, 500, 0.9, 42)},
        {"scan_polluted", make_scan_trace(40000, 48, 800, 42)},
        {"working_set_shift", make_shift_trace(40000, 42)},
    };

    std::cout << "trace,policy,capacity,hit_ratio,elapsed_ms\n";
    for (const auto& [name, trace] : traces) {
        const std::vector<std::pair<std::string, double(*)(const std::vector<int>&, std::size_t)>> policies = {
            {"FIFO", run_fifo},
            {"LRU", run_lru},
            {"Clock", run_clock},
            {"SIEVE", run_sieve},
            {"Belady_OPT", run_belady_opt},
        };
        for (const auto& [pname, fn] : policies) {
            auto t0 = std::chrono::steady_clock::now();
            double hr = fn(trace, cap);
            auto t1 = std::chrono::steady_clock::now();
            double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
            std::cout << name << "," << pname << "," << cap << ","
                      << std::fixed << std::setprecision(4) << hr << ","
                      << std::setprecision(2) << ms << "\n";
        }
    }
    return 0;
}
