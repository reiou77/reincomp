#include "../../build/native_player/reflection-lookup.h"
#include <atomic>
#include <cassert>
#include <cstddef>
#include <thread>

namespace {
struct Key { uint32_t tag, padding; addr_t type; };
struct Bucket { Key key; addr_t value; };
struct Table { char padding[0x48]; Bucket *entries; size_t capacity; };
static_assert(sizeof(Bucket) == 24 && offsetof(Table, entries) == 0x48 && offsetof(Table, capacity) == 0x50);
constexpr addr_t absent = UINT64_MAX;
std::atomic<unsigned> calls{};
}

// Stand in for the original guest lookup. Return distinct insertion and
// successful lookup results so both register values are checked.
extern "C" Memory *sub_825a19fc(State &s, addr_t pc, Memory *memory) {
    ++calls;
    assert(pc == reflection_lookup::findBucket);
    const auto &table = *reinterpret_cast<Table *>(s.gpr.x0.qword);
    const auto &key = *reinterpret_cast<Key *>(s.gpr.x1.qword);
    s.gpr.x0.qword = absent;
    s.gpr.x1.qword = 123;
    for (size_t i = 0; i < table.capacity; ++i) {
        const auto &entry = table.entries[i].key;
        if (entry.tag == key.tag && entry.type == key.type) {
            s.gpr.x0.qword = i;
            s.gpr.x1.qword = absent;
            break;
        }
    }
    s.gpr.pc.qword = s.gpr.x30.qword;
    return memory;
}

int main() {
    constexpr Key type{0, 0, 0x1000}, collision{0, 0, type.type + (uint64_t(1) << 33)};
    Bucket entries[3]{{collision, 7}, {}, {type, 8}};
    Table table{{}, entries, 3};
    auto find = [](Table &map, Key key, addr_t expected, addr_t lr = reflection_lookup::lookupReturn) {
        State s{};
        s.gpr.x0.qword = addr_t(&map);
        s.gpr.x1.qword = addr_t(&key);
        s.gpr.x30.qword = lr;
        auto *memory = reinterpret_cast<Memory *>(&s);
        auto *result = reflection_lookup::find(s, reflection_lookup::findBucket, memory);
        assert(result == memory && s.gpr.pc.qword == lr);
        assert(s.gpr.x0.qword == expected && s.gpr.x1.qword == (expected == absent ? 123 : absent));
    };
    find(table, type, 2);
    find(table, type, 2);
    assert(calls == 1);
    find(table, type, 2, 0x1234); // other callers always run the original
    find(table, collision, 0);
    find(table, collision, 0);
    find(table, type, 2);
    assert(calls == 4);
    // Index 2 is now out of range, then occupied by a deleted key.
    table.capacity = 2;
    find(table, type, absent);
    table.capacity = 3;
    entries[2].key.tag = 2;
    find(table, type, absent);
    find(table, entries[2].key, 2);
    assert(calls == 7);
    Bucket resized[5]{{type, 9}};
    table = {{}, resized, 5};
    find(table, type, 0);
    find(table, type, 0);
    assert(calls == 8);
    {
        recomp::PollRequest request;
        recomp::PollBinding binding(request, [](State &, auto, const auto &) {});
        request.Request();
        find(table, type, 0); // A warm hit must still allow the original entry poll.
        assert(calls == 9);
    }
    // One hint shared by two independent tables with different positions.
    entries[2].key = type;
    Table other{{}, entries, 3};
    std::thread worker([&] {
        for (int i = 0; i < 10000; ++i) find(other, type, 2);
    });
    for (int i = 0; i < 10000; ++i) find(table, type, 0);
    worker.join();
}
