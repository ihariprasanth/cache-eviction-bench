#pragma once

#include "ceb/types.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <list>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ceb {

// W-TinyLFU (Einziger et al. 2017, Caffeine-inspired):
//   - Window LRU (~1% of cap, min 1)
//   - Main SLRU: probation (~20%) + protected (~80%)
//   - Frequency filter: Doorkeeper + 4-row Count-Min Sketch (4-bit saturating counters)
class WTinyLfuPolicy final : public CachePolicy {
public:
    explicit WTinyLfuPolicy(std::size_t capacity)
        : CachePolicy(capacity),
          window_cap_(capacity <= 2 ? capacity : std::max<std::size_t>(1, capacity / 100)),
          main_cap_(capacity - window_cap_),
          protected_cap_(main_cap_ <= 1 ? 0 : std::max<std::size_t>(1, (main_cap_ * 4) / 5)),
          reset_threshold_(std::max<std::size_t>(64, capacity * 10)),
          sketch_width_(next_pow2(std::max<std::size_t>(64, capacity * 8))) {
        for (auto& row : cms_) row.assign(sketch_width_, 0);
    }

    [[nodiscard]] std::string name() const override { return "W-TinyLFU"; }

    bool access(std::int64_t key) override {
        if (capacity_ == 0) return false;
        record_freq(key);

        if (auto it = window_map_.find(key); it != window_map_.end()) {
            window_.splice(window_.begin(), window_, it->second);
            return true;
        }
        if (auto it = protected_map_.find(key); it != protected_map_.end()) {
            protected_.splice(protected_.begin(), protected_, it->second);
            return true;
        }
        if (auto it = probation_map_.find(key); it != probation_map_.end()) {
            probation_.erase(it->second);
            probation_map_.erase(it);
            if (protected_cap_ > 0) {
                protected_.push_front(key);
                protected_map_[key] = protected_.begin();
                if (protected_.size() > protected_cap_) {
                    std::int64_t demoted = protected_.back();
                    protected_.pop_back();
                    protected_map_.erase(demoted);
                    probation_.push_front(demoted);
                    probation_map_[demoted] = probation_.begin();
                }
            } else {
                probation_.push_front(key);
                probation_map_[key] = probation_.begin();
            }
            return true;
        }

        // Miss: insert into window LRU.
        window_.push_front(key);
        window_map_[key] = window_.begin();
        if (window_.size() > window_cap_) {
            std::int64_t cand = window_.back();
            window_.pop_back();
            window_map_.erase(cand);

            if (main_cap_ == 0) {
                ++evictions_;
                return false;
            }
            if (probation_.size() + protected_.size() < main_cap_) {
                probation_.push_front(cand);
                probation_map_[cand] = probation_.begin();
            } else {
                std::int64_t victim = probation_.empty() ? protected_.back() : probation_.back();
                bool victim_from_probation = !probation_.empty();
                if (estimate_freq(cand) >= estimate_freq(victim)) {
                    if (victim_from_probation) {
                        probation_.pop_back();
                        probation_map_.erase(victim);
                    } else {
                        protected_.pop_back();
                        protected_map_.erase(victim);
                    }
                    probation_.push_front(cand);
                    probation_map_[cand] = probation_.begin();
                }
                ++evictions_;
            }
        }
        return false;
    }

    void reset() override {
        window_.clear();
        probation_.clear();
        protected_.clear();
        window_map_.clear();
        probation_map_.clear();
        protected_map_.clear();
        doorkeeper_.clear();
        for (auto& row : cms_) std::fill(row.begin(), row.end(), 0);
        samples_ = 0;
        evictions_ = 0;
    }

private:
    static std::size_t next_pow2(std::size_t v) {
        std::size_t p = 1;
        while (p < v) p <<= 1;
        return p;
    }

    std::size_t hash_row(std::int64_t key, std::size_t row) const {
        static constexpr std::array<std::uint64_t, 4> seeds = {
            0x9e3779b97f4a7c15ULL, 0xbf58476d1ce4e5b9ULL,
            0x94d049bb133111ebULL, 0x517cc1b727220a95ULL};
        std::uint64_t x = static_cast<std::uint64_t>(key) ^ seeds[row];
        x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
        x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
        x = x ^ (x >> 31);
        return static_cast<std::size_t>(x) & (sketch_width_ - 1);
    }

    void record_freq(std::int64_t key) {
        if (!doorkeeper_.contains(key)) {
            doorkeeper_.insert(key);
        } else {
            for (std::size_t r = 0; r < 4; ++r) {
                std::size_t idx = hash_row(key, r);
                if (cms_[r][idx] < 15) ++cms_[r][idx];
            }
        }
        if (++samples_ >= reset_threshold_) {
            doorkeeper_.clear();
            for (auto& row : cms_) {
                for (auto& cell : row) cell >>= 1;
            }
            samples_ >>= 1;
        }
    }

    [[nodiscard]] std::uint8_t estimate_freq(std::int64_t key) const {
        std::uint8_t est = 15;
        for (std::size_t r = 0; r < 4; ++r) {
            est = std::min(est, cms_[r][hash_row(key, r)]);
        }
        return static_cast<std::uint8_t>(est + (doorkeeper_.contains(key) ? 1 : 0));
    }

    std::size_t window_cap_ = 0;
    std::size_t main_cap_ = 0;
    std::size_t protected_cap_ = 0;
    std::size_t reset_threshold_ = 0;
    std::size_t sketch_width_ = 64;
    std::size_t samples_ = 0;

    std::list<std::int64_t> window_, probation_, protected_;
    std::unordered_map<std::int64_t, std::list<std::int64_t>::iterator> window_map_, probation_map_, protected_map_;
    std::unordered_set<std::int64_t> doorkeeper_;
    std::array<std::vector<std::uint8_t>, 4> cms_;
};

}  // namespace ceb
