#pragma once

#include "ceb/types.hpp"

#include <list>
#include <unordered_map>

namespace ceb {

class LruPolicy final : public CachePolicy {
public:
    explicit LruPolicy(std::size_t capacity) : CachePolicy(capacity) {}

    [[nodiscard]] std::string name() const override { return "LRU"; }

    bool access(std::int64_t key) override {
        if (capacity_ == 0) return false;
        auto it = map_.find(key);
        if (it != map_.end()) {
            order_.splice(order_.begin(), order_, it->second);
            return true;
        }
        if (order_.size() == capacity_) {
            map_.erase(order_.back());
            order_.pop_back();
            ++evictions_;
        }
        order_.push_front(key);
        map_[key] = order_.begin();
        return false;
    }

    void reset() override {
        order_.clear();
        map_.clear();
        evictions_ = 0;
    }

private:
    std::list<std::int64_t> order_;  // front = MRU, back = LRU
    std::unordered_map<std::int64_t, std::list<std::int64_t>::iterator> map_;
};

}  // namespace ceb
