#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace ceb {

struct Request {
    std::int64_t key = 0;
    std::size_t size_bytes = 1;
    std::uint64_t timestamp = 0;
    std::uint64_t ttl = 0;  // 0 means no expiration
};

struct PolicyResult {
    std::size_t requests = 0;
    std::size_t hits = 0;
    std::size_t misses = 0;
    std::size_t evictions = 0;

    [[nodiscard]] double hit_ratio() const {
        return requests == 0 ? 0.0 : static_cast<double>(hits) / static_cast<double>(requests);
    }

    [[nodiscard]] double miss_ratio() const {
        return requests == 0 ? 0.0 : static_cast<double>(misses) / static_cast<double>(requests);
    }
};

struct BytePolicyResult {
    std::size_t requests = 0;
    std::size_t object_hits = 0;
    std::size_t total_bytes = 0;
    std::size_t hit_bytes = 0;
    std::size_t evictions = 0;
    std::size_t ttl_expirations = 0;

    [[nodiscard]] double object_hit_ratio() const {
        return requests == 0 ? 0.0 : static_cast<double>(object_hits) / static_cast<double>(requests);
    }

    [[nodiscard]] double byte_hit_ratio() const {
        return total_bytes == 0 ? 0.0 : static_cast<double>(hit_bytes) / static_cast<double>(total_bytes);
    }
};

class CachePolicy {
public:
    explicit CachePolicy(std::size_t capacity) : capacity_(capacity) {}
    virtual ~CachePolicy() = default;

    [[nodiscard]] virtual std::string name() const = 0;
    virtual bool access(std::int64_t key) = 0;  // returns true on hit
    virtual void reset() = 0;

    [[nodiscard]] std::size_t capacity() const { return capacity_; }
    [[nodiscard]] std::size_t evictions() const { return evictions_; }

protected:
    std::size_t capacity_ = 0;
    std::size_t evictions_ = 0;
};

}  // namespace ceb
