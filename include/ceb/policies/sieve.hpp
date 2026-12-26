#pragma once

#include "ceb/types.hpp"

#include <iterator>
#include <list>
#include <unordered_map>

namespace ceb {

// SIEVE: Zhang et al. (2024), USENIX NSDI.
// Lazy promotion on hit (visited = true, no list reordering) + moving eviction hand.
class SievePolicy final : public CachePolicy {
public:
    explicit SievePolicy(std::size_t capacity) : CachePolicy(capacity), hand_(queue_.end()) {}

    [[nodiscard]] std::string name() const override { return "SIEVE"; }

    bool access(std::int64_t key) override {
        if (capacity_ == 0) return false;
        auto it = map_.find(key);
        if (it != map_.end()) {
            it->second->visited = true;
            return true;
        }
        if (queue_.size() == capacity_) {
            if (hand_ == queue_.end()) {
                hand_ = std::prev(queue_.end());
            }
            while (hand_->visited) {
                hand_->visited = false;
                if (hand_ == queue_.begin()) {
                    hand_ = std::prev(queue_.end());
                } else {
                    --hand_;
                }
            }
            auto victim = hand_;
            hand_ = (victim == queue_.begin()) ? queue_.end() : std::prev(victim);
            map_.erase(victim->key);
            queue_.erase(victim);
            ++evictions_;
        }
        queue_.push_front(Node{key, false});
        map_[key] = queue_.begin();
        return false;
    }

    void reset() override {
        queue_.clear();
        map_.clear();
        hand_ = queue_.end();
        evictions_ = 0;
    }

private:
    struct Node {
        std::int64_t key;
        bool visited;
    };

    std::list<Node> queue_;  // front = newest, back = oldest
    std::unordered_map<std::int64_t, std::list<Node>::iterator> map_;
    std::list<Node>::iterator hand_;
};

}  // namespace ceb
