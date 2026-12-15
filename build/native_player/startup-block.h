#pragma once
#include "../../game/guest.h"
#include "../../runtime/cooperative_poll.h"
#include <array>
#include <cstdint>
#include <cstring>

extern "C" Memory *GAME_SUB(84a94978)(State &, addr_t, Memory *);

namespace startup_block {
// Global 3.7.1 processes startup data one block at a time. This
// leaf uses two private stack buffers and makes no calls. Keep intermediate
// rounds in registers and use the game's own tables and schedule on every call.
constexpr addr_t entry = GAME_PC(84a94978);
constexpr addr_t caller = GAME_PC(84a93fec);
using Block = std::array<uint32_t, 4>;

inline uint32_t word(addr_t base, unsigned index) {
    uint32_t value;
    std::memcpy(&value, reinterpret_cast<const void *>(base + 4 * index), sizeof(value));
    return value;
}

struct Column {
    uint32_t partial, second, third;
};
inline Block round(const Block &in, addr_t table, addr_t schedule, Column &last) {
    Block out;
    for (unsigned i = 0; i < 4; ++i) {
        const auto a = word(table, in[i] & 255);
        const auto b = word(table, 256 + ((in[(i+3)&3] >> 8) & 255));
        const auto c = word(table, 512 + ((in[(i+2)&3] >> 16) & 255));
        const auto d = word(table, 768 + (in[(i+1)&3] >> 24));
        last = {a ^ b ^ c, b, c};
        out[i] = last.partial ^ d ^ word(schedule, i);
    }
    return out;
}

inline Memory *run(State &s, addr_t pc, Memory *memory) {
    auto &g = s.gpr;
    const auto object = g.x0.qword, indices = g.x1.qword, schedule = g.x2.qword;
    const auto table = g.x3.qword, finalTable = g.x4.qword, stack = g.sp.qword;
    constexpr uint32_t shifts[] = {3,0,1,2, 2,3,0,1, 1,2,3,0};
    const auto separate = [stack](addr_t address, size_t size) {
        return address && (address < stack ? stack - address >= size : address - stack >= 32);
    };
    // sub_84a93a1c allocates exactly two blocks at SP. All other shapes,
    // permutations, and callers retain the original variable-width routine.
    if (g.x30.qword != caller || __bunker_guest_poll_requested() ||
        !stack || g.x6.qword != stack || g.x5.qword != stack + 16 ||
        !separate(object, 72) || !separate(indices, sizeof(shifts)) || !separate(schedule, 176) ||
        !separate(table, 4096) || !separate(finalTable, 4096) ||
        word(object, 16) != 10 || word(object, 17) != 4 ||
        std::memcmp(reinterpret_cast<const void *>(indices), shifts, sizeof(shifts)))
        return GAME_SUB(84a94978)(s, pc, memory);

    Block block;
    for (unsigned i = 0; i < 4; ++i)
        block[i] = word(stack + 16, i) ^ word(schedule, 40 + i);
    Column inner, final;
    for (unsigned r = 9; r; --r)
        block = round(block, table, schedule + 16*r, inner);
    const auto result = round(block, finalTable, schedule, final);
    for (unsigned i = 0; i < 4; ++i) {
        memory = __remill_write_memory_32(memory, stack + 16 + 4*i, block[i]);
        memory = __remill_write_memory_32(memory, stack + 4*i, result[i]);
    }
    // Match the leaf's post-indexed pointers, scratch registers and final CMP.
    g.x1.qword += 16; g.x2.qword += 16; g.x6.qword += 16;
    g.x7.qword = word(schedule, 7);
    g.x8.qword = 4; g.x9.qword = 4; g.x10.qword = stack + 32;
    g.x11.qword = final.partial; g.x12.qword = final.second; g.x13.qword = final.third;
    g.x14.qword = word(schedule, 3); g.x15.qword = indices + 16;
    g.x16.qword = inner.partial; g.x17.qword = inner.second; g.x18.qword = inner.third;
    s.sr.n = 0; s.sr.z = 1; s.sr.c = 1; s.sr.v = 0;
    g.pc.qword = caller;
    return memory;
}
}
