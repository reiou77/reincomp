#include "../../build/native_player/startup-block.h"
#include <cassert>
#include <random>

static unsigned fallbacks;
extern "C" Memory *sub_84a94978(State &, addr_t pc, Memory *memory) {
    assert(pc == startup_block::entry);
    ++fallbacks;
    return memory;
}

int main() {
    using namespace startup_block;
    uint32_t object[18]{};
    object[16] = 10;
    object[17] = 4;
    uint32_t shifts[]{3,0,1,2, 2,3,0,1, 1,2,3,0};
    uint32_t schedule[44], tables[2][1024];
    alignas(16) Block stack[4];
    State initial{};
    initial.gpr.x0.qword = reinterpret_cast<addr_t>(object);
    initial.gpr.x1.qword = reinterpret_cast<addr_t>(shifts);
    initial.gpr.x2.qword = reinterpret_cast<addr_t>(schedule);
    initial.gpr.x3.qword = reinterpret_cast<addr_t>(tables[0]);
    initial.gpr.x4.qword = reinterpret_cast<addr_t>(tables[1]);
    initial.gpr.x5.qword = reinterpret_cast<addr_t>(&stack[2]);
    initial.gpr.x6.qword = initial.gpr.sp.qword = reinterpret_cast<addr_t>(&stack[1]);
    initial.gpr.x30.qword = caller;
    auto *memory = reinterpret_cast<Memory *>(&initial);

    std::mt19937 random(731);
    for (int trial = 0; trial < 512; ++trial) {
        for (auto &table : tables) for (auto &v : table) v = random();
        for (auto &v : schedule) v = random();
        for (auto &block : stack) for (auto &v : block) v = random();
        const auto left = stack[0], right = stack[3];
        // Independent reference using the variable permutation and the
        // original two guest buffers, without any application data.
        Block input = stack[2], output;
        for (unsigned i = 0; i < 4; ++i) input[i] ^= schedule[40+i];
        for (int r = 9; r >= 0; --r) {
            for (unsigned i = 0; i < 4; ++i) {
                output[i] = schedule[4*r+i];
                for (unsigned j = 0; j < 4; ++j) {
                    unsigned k = j ? shifts[(j-1)*4+i] : i;
                    output[i] ^= tables[r==0][j*256 + ((input[k] >> (8*j)) & 255)];
                }
            }
            if (r) input = output;
        }
        auto s = initial;
        assert(run(s, entry, memory) == memory && !fallbacks);
        assert(stack[0] == left && stack[3] == right);
        assert(stack[1] == output && stack[2] == input);
        assert(s.gpr.pc.qword == caller && s.gpr.sp.qword == initial.gpr.sp.qword);
        assert(s.gpr.x1.qword == initial.gpr.x1.qword+16 && s.gpr.x6.qword == initial.gpr.x5.qword);
        assert(s.sr.z && s.sr.c && !s.sr.n && !s.sr.v);
    }

    auto original = [&](State s) {
        auto count = fallbacks;
        assert(run(s, entry, memory) == memory && fallbacks == count+1);
    };
    auto s = initial;
    s.gpr.x30.qword += 4;
    original(s);
    s = initial;
    s.gpr.x6.qword += 16;
    original(s);
    s = initial;
    s.gpr.x2.qword = s.gpr.x5.qword;
    original(s);
    object[16] = 12;
    original(initial);
    object[16] = 10;
    object[17] = 6;
    original(initial);
    object[17] = 4;
    shifts[11] = 4;
    original(initial);
    shifts[11] = 0;
    recomp::PollRequest request;
    recomp::PollBinding binding(request, [](State &, auto, const auto &) {});
    request.Request();
    original(initial); // Preserve the original entry poll on a pending request.
}
