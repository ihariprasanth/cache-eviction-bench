#pragma once

#include "ceb/types.hpp"

#include <algorithm>
#include <list>
#include <unordered_map>

namespace ceb {

// ARC: Megiddo & Modha (2003), USENIX FAST '03.
// Maintains T1 (recent), T2 (frequent), and ghost lists B1, B2 with adaptive target p.
class ArcPolicy final : public CachePolicy {
public:
    explicit ArcPolicy(std::size_t capacity) : CachePolicy(capacity) {}

    [[nodiscard]] std::string name() const override { return "ARC"; }

    bool access(std::int64_t key) override {
        if (capacity_ == 0) return false;

        // Case 1: Hit in T1 -> move to MRU of T2.
        if (auto it = t1_map_.find(key); it != t1_map_.end()) {
            t1_.erase(it->second);
            t1_map_.erase(it);
            t2_.push_front(key);
            t2_map_[key] = t2_.begin();
            return true;
        }
        // Case 1b: Hit in T2 -> move to MRU of T2.
        if (auto it = t2_map_.find(key); it != t2_map_.end()) {
            t2_.splice(t2_.begin(), t2_, it->second);
            return true;
        }

        // Case 2: Hit in ghost B1 -> increase target p (favor recency).
        if (auto it = b1_map_.find(key); it != b1_map_.end()) {
            std::size_t delta = (b1_.size() >= b2_.size())
                                    ? 1
                                    : std::max<std::size_t>(1, b2_.size() / b1_.size());
            p_ = std::min(p_ + delta, capacity_);
            replace(false);
            b1_.erase(it->second);
            b1_map_.erase(it);
            t2_.push_front(key);
            t2_map_[key] = t2_.begin();
            return false;
        }

        // Case 3: Hit in ghost B2 -> decrease target p (favor frequency).
        if (auto it = b2_map_.find(key); it != b2_map_.end()) {
            std::size_t delta = (b2_.size() >= b1_.size())
                                    ? 1
                                    : std::max<std::size_t>(1, b1_.size() / b2_.size());
            p_ = (p_ > delta) ? (p_ - delta) : 0;
            replace(true);
            b2_.erase(it->second);
            b2_map_.erase(it);
            t2_.push_front(key);
            t2_map_[key] = t2_.begin();
            return false;
        }

        // Case 4: Complete miss (not in T1, T2, B1, B2).
        const std::size_t l1 = t1_.size() + b1_.size();
        const std::size_t l2 = t2_.size() + b2_.size();
        if (l1 == capacity_) {
            if (t1_.size() < capacity_) {
                evict_ghost_b1();
                replace(false);
            } else {
                evict_t1_only();
            }
        } else if (l1 < capacity_) {
            const std::size_t total = l1 + l2;
            if (total >= capacity_) {
                if (total >= 2 * capacity_) {
                    evict_ghost_b2();
                }
                replace(false);
            }
        }
        t1_.push_front(key);
        t1_map_[key] = t1_.begin();
        return false;
    }

    void reset() override {
        t1_.clear();
        t2_.clear();
        b1_.clear();
        b2_.clear();
        t1_map_.clear();
        t2_map_.clear();
        b1_map_.clear();
        b2_map_.clear();
        p_ = 0;
        evictions_ = 0;
    }

private:
    void evict_t1_only() {
        if (t1_.empty()) return;
        std::int64_t victim = t1_.back();
        t1_.pop_back();
        t1_map_.erase(victim);
        ++evictions_;
    }

    void evict_ghost_b1() {
        if (b1_.empty()) return;
        std::int64_t old = b1_.back();
        b1_.pop_back();
        b1_map_.erase(old);
    }

    void evict_ghost_b2() {
        if (b2_.empty()) return;
        std::int64_t old = b2_.back();
        b2_.pop_back();
        b2_map_.erase(old);
    }

    void replace(bool in_b2) {
        if (!t1_.empty() && ((t1_.size() > p_) || (in_b2 && t1_.size() == p_))) {
            std::int64_t victim = t1_.back();
            t1_.pop_back();
            t1_map_.erase(victim);
            b1_.push_front(victim);
            b1_map_[victim] = b1_.begin();
            ++evictions_;
        } else if (!t2_.empty()) {
            std::int64_t victim = t2_.back();
            t2_.pop_back();
            t2_map_.erase(victim);
            b2_.push_front(victim);
            b2_map_[victim] = b2_.begin();
            ++evictions_;
        }
    }

    std::size_t p_ = 0;
    std::list<std::int64_t> t1_, t2_, b1_, b2_;
    std::unordered_map<std::int64_t, std::list<std::int64_t>::iterator> t1_map_, t2_map_, b1_map_, b2_map_;
};

}  // namespace ceb
