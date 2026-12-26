#pragma once

#include "ceb/types.hpp"

#include <set>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ceb {

// Belady MIN / OPT (1966): offline oracle evicting the key used farthest in the future.
// Uses an ordered set for O(log C) eviction so large capacity sweeps stay fast.
inline PolicyResult run_belady_opt(const std::vector<std::int64_t>& keys, std::size_t capacity) {
    PolicyResult res;
    res.requests = keys.size();
    if (capacity == 0 || keys.empty()) {
        res.misses = keys.size();
        return res;
    }

    const std::size_t n = keys.size();
    std::vector<std::size_t> next_use(n, n + 1);
    std::unordered_map<std::int64_t, std::size_t> last_seen;
    last_seen.reserve(n / 2 + 16);
    for (std::size_t i = n; i-- > 0;) {
        auto it = last_seen.find(keys[i]);
        if (it != last_seen.end()) next_use[i] = it->second;
        last_seen[keys[i]] = i;
    }

    std::unordered_map<std::int64_t, std::size_t> key_next;
    // Ordered descending by (next_use, key) via std::greater so begin() is farthest in future.
    std::set<std::pair<std::size_t, std::int64_t>, std::greater<>> farthest;

    for (std::size_t i = 0; i < n; ++i) {
        const std::int64_t k = keys[i];
        const std::size_t nu = next_use[i];
        auto it = key_next.find(k);
        if (it != key_next.end()) {
            ++res.hits;
            farthest.erase({it->second, k});
            it->second = nu;
            farthest.insert({nu, k});
            continue;
        }
        ++res.misses;
        if (key_next.size() == capacity) {
            auto victim = *farthest.begin();
            farthest.erase(farthest.begin());
            key_next.erase(victim.second);
            ++res.evictions;
        }
        key_next[k] = nu;
        farthest.insert({nu, k});
    }
    return res;
}

}  // namespace ceb
