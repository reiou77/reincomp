// Link with runtime/runtime.cpp. Exercise the same cache with lifted entries,
// host imports and hooks, without any game data.
#include "../../runtime/runtime.h"
#include <array>
#include <cassert>
#include <stdexcept>
#include <thread>
#include <utility>

namespace {
using recomp::Runtime;
constexpr addr_t low = 0x2000, high = 0xecf00002000; // same low word and 12-bit cache slot
constexpr addr_t observed = 0x3000, replaced = 0x4000, redirected = 0x5000, direct = 0x6000;

Memory *trace(State &s, addr_t pc, Memory *memory) {
    s.gpr.x0.qword += pc;
    s.gpr.pc.qword = s.gpr.x30.qword;
    return memory;
}
Memory *replacement(State &s, addr_t pc, Memory *memory) {
    assert(pc == direct);
    return trace(s, 7, memory);
}
void check(Runtime &runtime, addr_t pc, uint64_t expected) {
    State state{};
    state.gpr.x30.qword = 0x8000;
    auto *memory = reinterpret_cast<Memory *>(&state);
    auto *result = runtime.Run(state, pc, memory);
    assert(result == memory && state.gpr.pc.qword == 0x8000);
    assert(state.gpr.x0.qword == expected);
}

template<class F> void rejects(F add) {
    try { add(); }
    catch (const std::invalid_argument &) { return; }
    assert(false);
}

void checkTraceBatches() {
    Runtime runtime;
    runtime.AddTraces(nullptr, 0);
    runtime.AddImport(low, [](State &s) { s.gpr.x0.qword = 77; });
    constexpr auto first = high + 12;
    runtime.AddTraces({{first + 8, trace}, {first, trace}});
    check(runtime, first, first); // Warm a pointer slot before the table moves.
    check(runtime, low, 77);
    std::vector<recomp::Trace> batch;
    for (unsigned i = 65536; i; --i) batch.push_back({first + 8 + 4*i, trace});
    batch.push_back({first + 4, trace});
    runtime.AddTraces(std::move(batch));
    for (auto pc : {first, first + 4, first + 8, first + 8 + 4*65536}) {
        assert(runtime.HasGuestTrace(pc));
        check(runtime, pc, pc);
    }
    constexpr auto next = first - 4;
    rejects([&] { runtime.AddTraces({{next, trace}, {first, trace}}); });
    rejects([&] { runtime.AddTraces({{next, trace}, {next, trace}}); });
    rejects([&] { runtime.AddTraces({{next, nullptr}}); });
    rejects([&] { runtime.AddTraces({{low, trace}}); });
    rejects([&] { runtime.AddTraces(nullptr, 1); });
    rejects([&] { runtime.AddImport(first, [](State &) {}); });
    assert(!runtime.HasGuestTrace(next));
    check(runtime, first, first);
    check(runtime, low, 77);
    Runtime copy(runtime);
    runtime = Runtime{};
    check(copy, first, first);
}
}

int main() {
    checkTraceBatches();
    Runtime runtime;
    const recomp::Trace entries[]{{low, trace}, {observed, trace}, {direct, trace}, {redirected, trace}};
    runtime.AddTraces(entries, std::size(entries));
    runtime.AddImport(high, [](State &s) { s.gpr.x0.qword += 5; });
    runtime.AddImport(replaced, [](State &s) { s.gpr.x0.qword += 11; });
    // Even targets resolved during setup must see hooks on publication.
    check(runtime, observed, observed);
    check(runtime, replaced, 11);
    check(runtime, direct, direct);
    recomp::AddGuestProbe(observed, [](State &s) { ++s.gpr.x0.qword; });
    recomp::AddGuestProbe(high, [](State &s) { ++s.gpr.x0.qword; });
    recomp::AddGuestOverride(replaced, [](State &s) { s.gpr.x0.qword = 3; });
    recomp::AddGuestRedirect(redirected, [](State &s) { s.gpr.x0.qword = 9; return low; });
    recomp::AddGuestDirectEntry(direct, replacement);
    recomp::PublishGuestOverrides();
    for (int i = 0; i < 3; ++i) {
        check(runtime, observed, observed + 1);
        check(runtime, replaced, 3);
        check(runtime, direct, 7);
        check(runtime, redirected, low + 9);
        check(runtime, high, 6);
    }

    // The upper PC bits also matter for an unhooked trace sharing a slot.
    Runtime other;
    const recomp::Trace wide[]{{low + 4, trace}, {high + 4, trace}};
    other.AddTraces(wide, std::size(wide));
    other.AddImport(low, [](State &s) { s.gpr.x0.qword = 77; });
    std::array<std::thread, 4> workers;
    for (auto &worker : workers) worker = std::thread([&] {
        for (int i = 0; i < 1000; ++i) {
            check(other, low + 4, low + 4);
            check(other, high + 4, high + 4);
            check(other, low, 77);
        }
    });
    for (auto &worker : workers) worker.join();
    runtime = other;
    check(runtime, low, 77);
    Runtime moved(std::move(runtime));
    check(moved, low, 77);
    // All runtimes own their slots, including beyond the old 16-cache limit.
    std::array<Runtime, 20> many;
    for (size_t i = 0; i < many.size(); ++i) {
        many[i].AddImport(low, [i](State &s) { s.gpr.x0.qword = i + 1; });
        check(many[i], low, i + 1);
    }
    for (size_t i = 0; i < many.size(); i += 2) many[i] = Runtime{};
    for (size_t i = 1; i < many.size(); i += 2) check(many[i], low, i + 1);
}
