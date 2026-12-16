// Check the field ABI without a quest, a game install or a WASI toolchain.
#include "../../../host/fields/archive.h"
#include <cassert>
#include <cstdio>

using namespace reincomp::field;

int main() {
    // Four pages, and a single exported i32 -> i32 function returning offset 0.
    // Returning the input buffer lets us verify both sides of the C++/Rust copy.
    const std::vector<uint8_t> loopback{
        0,97,115,109,1,0,0,0, 1,6,1,96,1,127,1,127, 3,2,1,0, 5,4,1,1,4,16,
        7,18,2,6,'m','e','m','o','r','y',2,0,5,'f','i','e','l','d',0,0,
        10,6,1,4,0,65,0,11
    };
    static_assert(sizeof(Input)<=4*65536 && sizeof(Output)<=4*65536);
    Program vm;
    vm.open(loopback,{});
    assert(vm.input.first==1);
    assert(vm.tick().version==abi && vm.input.first==0);
    // Scene is the second input word and transition is the second output word.
    vm.input.scene=Output::Advance;
    assert(vm.tick().transition==Output::Advance);
    vm.input.version=0;
    try { vm.tick(); assert(false); } catch(const std::runtime_error &) {}
    try { vm.open({0},{}); assert(false); } catch(const std::runtime_error &) {}
    assert(!vm.vm);
    vm.input={};
    vm.open(loopback,{});
    assert(vm.tick().transition==Output::Stay);
    std::puts("Portable field input, output, version rejection and restart passed");
}
