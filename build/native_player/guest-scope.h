#pragma once
#include <atomic>

namespace native_gc {
// Only the registered thread changes its depth. The collector reads it
// while that thread is stopped to decide whether to scan the guest stack.
// Publish each level without a locked read-modify-write on every callback.
class GuestScope {
    std::atomic<unsigned> &depth;
    const unsigned previous;
public:
    explicit GuestScope(std::atomic<unsigned> &value) noexcept
        : depth(value), previous(value.load(std::memory_order_relaxed)) {
        depth.store(previous + 1, std::memory_order_release);
    }
    ~GuestScope() { depth.store(previous, std::memory_order_release); }
    GuestScope(const GuestScope &) = delete;
    GuestScope &operator=(const GuestScope &) = delete;
};
}
