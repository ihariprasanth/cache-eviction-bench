#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <iterator>
#include <list>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ceb {

struct ThreadBenchResult {
    std::string policy;
    std::size_t threads = 1;
    std::size_t capacity = 0;
    std::size_t total_ops = 0;
    double elapsed_ms = 0.0;
    double ops_per_sec = 0.0;
    double hit_ratio = 0.0;
    double p50_us = 0.0;
    double p95_us = 0.0;
    double p99_us = 0.0;
};

namespace detail {

// LRU requires exclusive lock on EVERY hit (list splice mutates doubly-linked list).
class ConcurrentLru {
public:
    explicit ConcurrentLru(std::size_t cap) : cap_(cap) {}

    bool access(std::int64_t key) {
        std::lock_guard<std::mutex> lock(mu_);
        auto it = map_.find(key);
        if (it != map_.end()) {
            order_.splice(order_.begin(), order_, it->second);
            return true;
        }
        if (order_.size() == cap_) {
            map_.erase(order_.back());
            order_.pop_back();
        }
        order_.push_front(key);
        map_[key] = order_.begin();
        return false;
    }

private:
    std::size_t cap_;
    std::mutex mu_;
    std::list<std::int64_t> order_;
    std::unordered_map<std::int64_t, std::list<std::int64_t>::iterator> map_;
};

// SIEVE only sets an atomic visited flag on hit -> multiple readers run concurrently under shared_lock!
class ConcurrentSieve {
public:
    explicit ConcurrentSieve(std::size_t cap) : cap_(cap), hand_(q_.end()) {}

    bool access(std::int64_t key) {
        {
            std::shared_lock<std::shared_mutex> rlock(mu_);
            auto it = map_.find(key);
            if (it != map_.end()) {
                it->second->visited.store(true, std::memory_order_relaxed);
                return true;
            }
        }
        std::unique_lock<std::shared_mutex> wlock(mu_);
        if (auto it = map_.find(key); it != map_.end()) {
            it->second->visited.store(true, std::memory_order_relaxed);
            return true;
        }
        if (q_.size() == cap_) {
            if (hand_ == q_.end()) hand_ = std::prev(q_.end());
            while (hand_->visited.load(std::memory_order_relaxed)) {
                hand_->visited.store(false, std::memory_order_relaxed);
                hand_ = (hand_ == q_.begin()) ? std::prev(q_.end()) : std::prev(hand_);
            }
            auto victim = hand_;
            hand_ = (victim == q_.begin()) ? q_.end() : std::prev(victim);
            map_.erase(victim->key);
            q_.erase(victim);
        }
        q_.emplace_front(key, false);
        map_[key] = q_.begin();
        return false;
    }

private:
    struct Node {
        std::int64_t key;
        std::atomic<bool> visited;
        Node(std::int64_t k, bool v) : key(k), visited(v) {}
    };

    std::size_t cap_;
    std::shared_mutex mu_;
    std::list<Node> q_;
    std::unordered_map<std::int64_t, std::list<Node>::iterator> map_;
    std::list<Node>::iterator hand_;
};

// Clock uses shared_lock + atomic ref flag on hit.
class ConcurrentClock {
public:
    explicit ConcurrentClock(std::size_t cap)
        : cap_(cap), keys_(cap, 0), ref_(std::make_unique<std::atomic<bool>[]>(cap)) {
        for (std::size_t i = 0; i < cap; ++i) ref_[i].store(false, std::memory_order_relaxed);
    }

    bool access(std::int64_t key) {
        {
            std::shared_lock<std::shared_mutex> rlock(mu_);
            auto it = pos_.find(key);
            if (it != pos_.end()) {
                ref_[it->second].store(true, std::memory_order_relaxed);
                return true;
            }
        }
        std::unique_lock<std::shared_mutex> wlock(mu_);
        if (auto it = pos_.find(key); it != pos_.end()) {
            ref_[it->second].store(true, std::memory_order_relaxed);
            return true;
        }
        if (filled_ < cap_) {
            keys_[filled_] = key;
            ref_[filled_].store(false, std::memory_order_relaxed);
            pos_[key] = filled_;
            ++filled_;
            return false;
        }
        while (ref_[hand_].load(std::memory_order_relaxed)) {
            ref_[hand_].store(false, std::memory_order_relaxed);
            hand_ = (hand_ + 1) % cap_;
        }
        pos_.erase(keys_[hand_]);
        keys_[hand_] = key;
        ref_[hand_].store(false, std::memory_order_relaxed);
        pos_[key] = hand_;
        hand_ = (hand_ + 1) % cap_;
        return false;
    }

private:
    std::size_t cap_;
    std::shared_mutex mu_;
    std::vector<std::int64_t> keys_;
    std::unique_ptr<std::atomic<bool>[]> ref_;
    std::unordered_map<std::int64_t, std::size_t> pos_;
    std::size_t hand_ = 0;
    std::size_t filled_ = 0;
};

// FIFO performs zero mutation on hit -> pure shared_lock on hit path.
class ConcurrentFifo {
public:
    explicit ConcurrentFifo(std::size_t cap) : cap_(cap) {}

    bool access(std::int64_t key) {
        {
            std::shared_lock<std::shared_mutex> rlock(mu_);
            if (set_.contains(key)) return true;
        }
        std::unique_lock<std::shared_mutex> wlock(mu_);
        if (set_.contains(key)) return true;
        if (q_.size() == cap_) {
            set_.erase(q_.front());
            q_.pop_front();
        }
        q_.push_back(key);
        set_.insert(key);
        return false;
    }

private:
    std::size_t cap_;
    std::shared_mutex mu_;
    std::deque<std::int64_t> q_;
    std::unordered_set<std::int64_t> set_;
};

template <typename CacheT>
ThreadBenchResult run_concurrent(const std::string& name,
                                 const std::vector<std::int64_t>& keys,
                                 std::size_t cap,
                                 std::size_t num_threads) {
    CacheT cache(cap);
    std::atomic<std::size_t> total_hits{0};
    std::vector<std::vector<double>> samples(num_threads);
    const std::size_t ops_per_thread = keys.size();
    const std::size_t sample_stride = 16;

    // Warm up cache briefly single-threaded? Keep cold start identical for fair comparison.
    auto t_start = std::chrono::steady_clock::now();
    std::vector<std::thread> workers;
    workers.reserve(num_threads);
    for (std::size_t tid = 0; tid < num_threads; ++tid) {
        workers.emplace_back([&, tid]() {
            auto& local_samples = samples[tid];
            local_samples.reserve(ops_per_thread / sample_stride + 4);
            std::size_t local_hits = 0;
            const std::size_t offset = (tid * 9973) % ops_per_thread;
            for (std::size_t i = 0; i < ops_per_thread; ++i) {
                const std::int64_t k = keys[(offset + i) % ops_per_thread];
                if ((i & (sample_stride - 1)) == 0) {
                    auto op0 = std::chrono::steady_clock::now();
                    if (cache.access(k)) ++local_hits;
                    auto op1 = std::chrono::steady_clock::now();
                    local_samples.push_back(std::chrono::duration<double, std::micro>(op1 - op0).count());
                } else {
                    if (cache.access(k)) ++local_hits;
                }
            }
            total_hits.fetch_add(local_hits, std::memory_order_relaxed);
        });
    }
    for (auto& w : workers) w.join();
    auto t_end = std::chrono::steady_clock::now();

    std::vector<double> all_samples;
    for (auto& s : samples) all_samples.insert(all_samples.end(), s.begin(), s.end());
    std::sort(all_samples.begin(), all_samples.end());
    auto pct = [&](double p) -> double {
        if (all_samples.empty()) return 0.0;
        auto idx = static_cast<std::size_t>(p * static_cast<double>(all_samples.size() - 1));
        return all_samples[idx];
    };

    const double elapsed_ms = std::chrono::duration<double, std::milli>(t_end - t_start).count();
    const std::size_t total_ops = ops_per_thread * num_threads;
    return ThreadBenchResult{
        name,
        num_threads,
        cap,
        total_ops,
        elapsed_ms,
        elapsed_ms > 0.0 ? (static_cast<double>(total_ops) / (elapsed_ms / 1000.0)) : 0.0,
        total_ops > 0 ? (static_cast<double>(total_hits.load()) / static_cast<double>(total_ops)) : 0.0,
        pct(0.50),
        pct(0.95),
        pct(0.99),
    };
}

}  // namespace detail

inline std::vector<ThreadBenchResult> run_concurrent_suite(const std::vector<std::int64_t>& keys,
                                                           std::size_t cap,
                                                           const std::vector<std::size_t>& thread_counts) {
    std::vector<ThreadBenchResult> out;
    for (std::size_t t : thread_counts) {
        out.push_back(detail::run_concurrent<detail::ConcurrentFifo>("FIFO", keys, cap, t));
        out.push_back(detail::run_concurrent<detail::ConcurrentLru>("LRU", keys, cap, t));
        out.push_back(detail::run_concurrent<detail::ConcurrentClock>("Clock", keys, cap, t));
        out.push_back(detail::run_concurrent<detail::ConcurrentSieve>("SIEVE", keys, cap, t));
    }
    return out;
}

}  // namespace ceb
