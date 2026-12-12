#pragma once
// IL2CPP metadata getters that Unity calls from native code (a method's
// parameter count, an array's or string's length, an object's class...).
// In the pinned image many of these are one load (or one ADD) and RET, the
// same exports the Windows player lowers at build time
// (native_player/metadata_accessors.py). The Linux player finds them in the
// loaded image instead and reads the field itself, skipping a translated call:
// method_get_param_count alone is about a thousand calls a frame. Each thread
// still checks its first result for each getter against the original.
#include <array>
#include <cstdint>
#include <cstring>

namespace metadata_leaves {
struct Leaf {
    uint32_t pc = 0;      // the export's guest address; 0 marks an empty slot
    uint8_t width = 0;    // bytes loaded; 0 returns the field's address
    uint16_t offset = 0;
    uint8_t index = 0;    // the thread's validation bit
};

// The getter at pc (following up to five B), if it is LDR x0/w0, LDRH w0 or
// LDRB w0 from [x0,#imm] or ADD x0,x0,#imm, then RET.
template <class Read32> inline bool decode(Read32 &&read, uint32_t pc, Leaf &out) {
    uint64_t address = pc;
    uint32_t word = 0;
    for (int i = 0; i < 5; ++i) {
        word = read(address);
        if (word >> 26 != 5) break;  // B imm26
        const uint32_t jump = word & 0x03ffffff;
        address += 4 * int64_t(jump < (1u << 25) ? jump : int64_t(jump) - (1 << 26));
    }
    if (read(address + 4) != 0xd65f03c0) return false;  // RET x30
    const uint32_t imm = word >> 10 & 4095, opcode = word & 0xffc003ff;
    uint8_t width;
    switch (opcode) {
    case 0x91000000: width = 0; break;   // ADD x0,x0,#imm12
    case 0xf9400000: width = 8; break;   // LDR x0,[x0,#imm*8]
    case 0xb9400000: width = 4; break;   // LDR w0,[x0,#imm*4]
    case 0x79400000: width = 2; break;   // LDRH w0,[x0,#imm*2]
    case 0x39400000: width = 1; break;   // LDRB w0,[x0,#imm]
    default: return false;
    }
    out.pc = pc;
    out.width = width;
    out.offset = uint16_t(width ? imm * width : imm);
    return true;
}

inline uint64_t read(const Leaf &leaf, uintptr_t object) {
    const uintptr_t address = object + leaf.offset;
    if (!leaf.width) return address;
    uint64_t value = 0;
    std::memcpy(&value, reinterpret_cast<const void *>(address), leaf.width);
    return value;
}

// An open-addressed table from export address to leaf, filled before the
// game runs and read without a lock.
class Table {
public:
    // At most 64 leaves (the validation mask's bits).
    bool add(Leaf leaf) {
        if (count == 64) return false;
        leaf.index = uint8_t(count++);
        for (size_t i = hash(leaf.pc);; i = (i + 1) % slots.size())
            if (!slots[i].pc) { slots[i] = leaf; return true; }
    }
    const Leaf *find(uint32_t pc) const noexcept {
        for (size_t i = hash(pc);; i = (i + 1) % slots.size()) {
            if (slots[i].pc == pc) return &slots[i];
            if (!slots[i].pc) return nullptr;
        }
    }
    unsigned size() const noexcept { return count; }
private:
    static size_t hash(uint32_t pc) noexcept { return (pc >> 2) * 2654435761u % 256; }
    std::array<Leaf, 256> slots{};
    unsigned count = 0;
};
}
