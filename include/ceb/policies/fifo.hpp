#pragma once

#include "ceb/types.hpp"

#include <deque>
#include <unordered_set>

namespace ceb {

class FifoPolicy final : public CachePolicy {
public:
    explicit FifoPolicy(std::size_t capacity) : CachePolicy(capacity) {}

    [[nodiscard]] std::string name() const override { return "FIFO"; }

    bool access(std::int64_t key) override {
        if (capacity_ == 0) return false;
        if (set_.contains(key)) return true;
        if (queue_.size() == capacity_) {
            set_.erase(queue_.front());
            queue_.pop_front();
            ++evictions_;
        }
        queue_.push_back(key);
        set_.insert(key);
        return false;
    }

    void reset() override {
        queue_.clear();
        set_.clear();
        evictions_ = 0;
    }

private:
    std::deque<std::int64_t> queue_;
    std::unordered_set<std::int64_t> set_;
};

}  // namespace ceb
