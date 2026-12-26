#pragma once

#include "ceb/types.hpp"

#include <algorithm>
#include <deque>
#include <list>
#include <unordered_map>
#include <unordered_set>

namespace ceb {

// 2Q: Johnson & Shasha (1994), VLDB '94.
// A1in (FIFO 25%), Am (LRU 75%), and A1out (ghost FIFO 50%).
class TwoQPolicy final : public CachePolicy {
public:
    explicit TwoQPolicy(std::size_t capacity)
        : CachePolicy(capacity),
          kin_(capacity <= 1 ? capacity : std::max<std::size_t>(1, capacity / 4)),
          kmain_(capacity - kin_),
          kout_(std::max<std::size_t>(1, capacity / 2)) {}

    [[nodiscard]] std::string name() const override { return "2Q"; }

    bool access(std::int64_t key) override {
        if (capacity_ == 0) return false;
        if (am_map_.contains(key)) {
            am_.splice(am_.begin(), am_, am_map_[key]);
            return true;
        }
        if (a1in_set_.contains(key)) {
            return true;
        }

        if (kmain_ == 0) {
            if (a1in_.size() >= capacity_) {
                a1in_set_.erase(a1in_.front());
                a1in_.pop_front();
                ++evictions_;
            }
            a1in_.push_back(key);
            a1in_set_.insert(key);
            return false;
        }

        if (a1out_set_.contains(key)) {
            reclaim();
            am_.push_front(key);
            am_map_[key] = am_.begin();
            return false;
        }

        reclaim();
        a1in_.push_back(key);
        a1in_set_.insert(key);
        return false;
    }

    void reset() override {
        a1in_.clear();
        a1in_set_.clear();
        a1out_.clear();
        a1out_set_.clear();
        am_.clear();
        am_map_.clear();
        evictions_ = 0;
    }

private:
    void reclaim() {
        if (a1in_.size() + am_.size() < capacity_) return;
        if (a1in_.size() > kin_ || am_.empty()) {
            std::int64_t y = a1in_.front();
            a1in_.pop_front();
            a1in_set_.erase(y);
            if (!a1out_set_.contains(y)) {
                while (a1out_.size() >= kout_) {
                    a1out_set_.erase(a1out_.front());
                    a1out_.pop_front();
                }
                a1out_.push_back(y);
                a1out_set_.insert(y);
            }
            ++evictions_;
        } else {
            am_map_.erase(am_.back());
            am_.pop_back();
            ++evictions_;
        }
    }

    std::size_t kin_ = 0;
    std::size_t kmain_ = 0;
    std::size_t kout_ = 0;
    std::deque<std::int64_t> a1in_, a1out_;
    std::unordered_set<std::int64_t> a1in_set_, a1out_set_;
    std::list<std::int64_t> am_;
    std::unordered_map<std::int64_t, std::list<std::int64_t>::iterator> am_map_;
};

}  // namespace ceb
