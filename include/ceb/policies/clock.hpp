#pragma once

#include "ceb/types.hpp"

#include <unordered_map>
#include <vector>

namespace ceb {

class ClockPolicy final : public CachePolicy {
public:
    explicit ClockPolicy(std::size_t capacity)
        : CachePolicy(capacity), keys_(capacity, 0), ref_(capacity, false) {}

    [[nodiscard]] std::string name() const override { return "Clock"; }

    bool access(std::int64_t key) override {
        if (capacity_ == 0) return false;
        auto it = pos_.find(key);
        if (it != pos_.end()) {
            ref_[it->second] = true;
            return true;
        }
        if (filled_ < capacity_) {
            keys_[filled_] = key;
            ref_[filled_] = false;
            pos_[key] = filled_;
            ++filled_;
            return false;
        }
        while (ref_[hand_]) {
            ref_[hand_] = false;
            hand_ = (hand_ + 1) % capacity_;
        }
        pos_.erase(keys_[hand_]);
        keys_[hand_] = key;
        ref_[hand_] = false;
        pos_[key] = hand_;
        hand_ = (hand_ + 1) % capacity_;
        ++evictions_;
        return false;
    }

    void reset() override {
        std::fill(keys_.begin(), keys_.end(), 0);
        std::fill(ref_.begin(), ref_.end(), false);
        pos_.clear();
        hand_ = 0;
        filled_ = 0;
        evictions_ = 0;
    }

private:
    std::vector<std::int64_t> keys_;
    std::vector<bool> ref_;
    std::unordered_map<std::int64_t, std::size_t> pos_;
    std::size_t hand_ = 0;
    std::size_t filled_ = 0;
};

}  // namespace ceb
