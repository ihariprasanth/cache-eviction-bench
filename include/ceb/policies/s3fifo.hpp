#pragma once

#include "ceb/types.hpp"

#include <algorithm>
#include <deque>
#include <unordered_map>
#include <unordered_set>

namespace ceb {

// S3-FIFO: Yang et al. (2023), ACM SOSP '23.
// Three static FIFO queues: small (10%), main (90%), and ghost (size = main).
class S3FifoPolicy final : public CachePolicy {
public:
    explicit S3FifoPolicy(std::size_t capacity)
        : CachePolicy(capacity),
          small_cap_(capacity <= 1 ? capacity : std::max<std::size_t>(1, capacity / 10)),
          main_cap_(capacity - small_cap_),
          ghost_cap_(std::max<std::size_t>(1, main_cap_)) {}

    [[nodiscard]] std::string name() const override { return "S3-FIFO"; }

    bool access(std::int64_t key) override {
        if (capacity_ == 0) return false;

        if (auto it = freq_.find(key); it != freq_.end()) {
            it->second = std::min<std::uint8_t>(3, static_cast<std::uint8_t>(it->second + 1));
            return true;
        }

        if (main_cap_ == 0) {
            // Degenerate capacity == 1 fallback.
            if (!small_.empty()) {
                freq_.erase(small_.front());
                small_.pop_front();
                ++evictions_;
            }
            small_.push_back(key);
            freq_[key] = 0;
            return false;
        }

        const bool in_ghost = ghost_set_.contains(key);
        if (in_ghost) {
            ghost_set_.erase(key);
            while (small_.size() + main_.size() >= capacity_) {
                evict();
            }
            main_.push_back(key);
            freq_[key] = 0;
        } else {
            while (small_.size() + main_.size() >= capacity_) {
                evict();
            }
            small_.push_back(key);
            freq_[key] = 0;
        }
        return false;
    }

    void reset() override {
        small_.clear();
        main_.clear();
        ghost_.clear();
        ghost_set_.clear();
        freq_.clear();
        evictions_ = 0;
    }

private:
    void push_ghost(std::int64_t key) {
        if (ghost_set_.contains(key)) return;
        while (ghost_.size() >= ghost_cap_) {
            std::int64_t old = ghost_.front();
            ghost_.pop_front();
            ghost_set_.erase(old);
        }
        ghost_.push_back(key);
        ghost_set_.insert(key);
    }

    void evict_main() {
        while (!main_.empty()) {
            std::int64_t k = main_.front();
            main_.pop_front();
            auto it = freq_.find(k);
            if (it == freq_.end()) continue;
            if (it->second > 0) {
                --it->second;
                main_.push_back(k);
            } else {
                freq_.erase(it);
                ++evictions_;
                return;
            }
        }
    }

    void evict_small() {
        while (!small_.empty()) {
            std::int64_t k = small_.front();
            small_.pop_front();
            auto it = freq_.find(k);
            if (it == freq_.end()) continue;
            if (it->second > 1) {
                if (main_.size() >= main_cap_) {
                    evict_main();
                }
                it->second = 0;
                main_.push_back(k);
            } else {
                freq_.erase(it);
                push_ghost(k);
                ++evictions_;
                return;
            }
        }
    }

    void evict() {
        if (small_.size() >= small_cap_ && !small_.empty()) {
            evict_small();
            if (small_.size() + main_.size() < capacity_) return;
        }
        if (!main_.empty()) {
            evict_main();
        } else {
            evict_small();
        }
    }

    std::size_t small_cap_ = 0;
    std::size_t main_cap_ = 0;
    std::size_t ghost_cap_ = 0;
    std::deque<std::int64_t> small_;
    std::deque<std::int64_t> main_;
    std::deque<std::int64_t> ghost_;
    std::unordered_set<std::int64_t> ghost_set_;
    std::unordered_map<std::int64_t, std::uint8_t> freq_;
};

}  // namespace ceb
