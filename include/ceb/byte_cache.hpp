#pragma once

#include "ceb/types.hpp"

#include <iterator>
#include <list>
#include <string>
#include <unordered_map>
#include <vector>

namespace ceb {

enum class BytePolicyKind { FIFO, LRU, Clock, SIEVE };

inline std::string byte_policy_name(BytePolicyKind k) {
    switch (k) {
        case BytePolicyKind::FIFO: return "FIFO";
        case BytePolicyKind::LRU: return "LRU";
        case BytePolicyKind::Clock: return "Clock";
        case BytePolicyKind::SIEVE: return "SIEVE";
    }
    return "Unknown";
}

// Variable-object-size + TTL-aware cache simulator.
// Tracks both Object Hit Ratio (OHR) and Byte Hit Ratio (BHR), evictions, and TTL expirations.
inline BytePolicyResult run_byte_ttl_cache(const std::vector<Request>& trace,
                                           std::size_t capacity_bytes,
                                           BytePolicyKind kind) {
    struct Entry {
        std::int64_t key = 0;
        std::size_t size = 0;
        std::uint64_t expire_at = 0;  // 0 = never expires
        bool visited = false;
    };

    BytePolicyResult res;
    std::list<Entry> q;  // front = newest, back = oldest
    std::unordered_map<std::int64_t, std::list<Entry>::iterator> map;
    auto hand = q.end();
    std::size_t used_bytes = 0;

    auto erase_node = [&](std::list<Entry>::iterator it) {
        if (it == hand) {
            hand = (it == q.begin()) ? q.end() : std::prev(it);
        }
        used_bytes -= it->size;
        map.erase(it->key);
        q.erase(it);
    };

    for (const auto& req : trace) {
        ++res.requests;
        res.total_bytes += req.size_bytes;
        if (req.size_bytes > capacity_bytes || capacity_bytes == 0) continue;

        if (auto it = map.find(req.key); it != map.end()) {
            auto node = it->second;
            if (node->expire_at != 0 && req.timestamp >= node->expire_at) {
                ++res.ttl_expirations;
                erase_node(node);
            } else {
                ++res.object_hits;
                res.hit_bytes += req.size_bytes;
                if (kind == BytePolicyKind::LRU) {
                    q.splice(q.begin(), q, node);
                } else if (kind == BytePolicyKind::SIEVE || kind == BytePolicyKind::Clock) {
                    node->visited = true;
                }
                continue;
            }
        }

        // Evict until req.size_bytes fits.
        while (used_bytes + req.size_bytes > capacity_bytes && !q.empty()) {
            if (kind == BytePolicyKind::FIFO || kind == BytePolicyKind::LRU) {
                erase_node(std::prev(q.end()));
                ++res.evictions;
            } else if (kind == BytePolicyKind::Clock) {
                if (hand == q.end()) hand = std::prev(q.end());
                if (hand->visited) {
                    hand->visited = false;
                    hand = (hand == q.begin()) ? std::prev(q.end()) : std::prev(hand);
                } else {
                    auto victim = hand;
                    erase_node(victim);
                    ++res.evictions;
                }
            } else {  // SIEVE
                if (hand == q.end()) hand = std::prev(q.end());
                while (hand->visited) {
                    hand->visited = false;
                    hand = (hand == q.begin()) ? std::prev(q.end()) : std::prev(hand);
                }
                auto victim = hand;
                erase_node(victim);
                ++res.evictions;
            }
        }

        std::uint64_t exp = (req.ttl > 0) ? (req.timestamp + req.ttl) : 0;
        q.push_front(Entry{req.key, req.size_bytes, exp, false});
        map[req.key] = q.begin();
        used_bytes += req.size_bytes;
    }

    return res;
}

}  // namespace ceb
