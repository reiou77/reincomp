#pragma once
#include "../../game/guest.h"
#include "../../runtime/cooperative_poll.h"
#include <array>
#include <atomic>
#include <cstdint>

// Global 3.7.1's IL2CPP type table. Reflection queries in animation and UI
// repeatedly compare the same types along long hash probe chains. The caller
// still owns the table lock, computes the hash and reads the managed result.
// Hint only a bucket number, never an object, metadata or storage pointer.
extern "C" Memory *GAME_SUB(825a19fc)(State &, addr_t, Memory *);
namespace reflection_lookup {
constexpr addr_t findBucket = GAME_PC(825a19fc);
constexpr addr_t lookupReturn = GAME_PC(825a199c);

inline Memory *find(State &s, addr_t pc, Memory *memory) {
    const auto table = s.gpr.x0.qword, key = s.gpr.x1.qword;
    // Restrict this to the read-only find in sub_825a194c and real type
    // keys. Insertions and the empty/deleted key tags use the original.
    if (s.gpr.x30.qword != lookupReturn || __bunker_guest_poll_requested() ||
        !table || !key || __remill_read_memory_32(memory, key))
        return GAME_SUB(825a19fc)(s, pc, memory);
    const auto type = __remill_read_memory_64(memory, key + 8);
    if (!type) return GAME_SUB(825a19fc)(s, pc, memory);

    static std::array<std::atomic<uint32_t>, 1024> hints{};
    auto &hint = hints[((type >> 3) ^ (type >> 13) ^ (type >> 23)) % hints.size()];
    const uint32_t index = hint.load(std::memory_order_relaxed) - 1;
    // Re-read the current table even on a hit. After a resize, slot reuse or
    // competing update, the bucket must still be live and contain the identical
    // Il2CppType. Structural equality stays in IL2CPP.
    if (index != UINT32_MAX && index < __remill_read_memory_64(memory, table + 0x50)) {
        const auto buckets = __remill_read_memory_64(memory, table + 0x48);
        const auto entry = buckets + uint64_t(index) * 24;
        if (buckets && !__remill_read_memory_32(memory, entry) && __remill_read_memory_64(memory, entry + 8) == type) {
            s.gpr.x0.qword = index;
            s.gpr.x1.qword = UINT64_MAX; // found, no insertion slot
            s.gpr.pc.qword = lookupReturn;
            return memory;
        }
    }
    auto *result = GAME_SUB(825a19fc)(s, pc, memory);
    if (s.gpr.pc.qword == lookupReturn && s.gpr.x1.qword == UINT64_MAX && s.gpr.x0.qword < UINT32_MAX)
        hint.store(uint32_t(s.gpr.x0.qword) + 1, std::memory_order_relaxed);
    return result;
}
}
