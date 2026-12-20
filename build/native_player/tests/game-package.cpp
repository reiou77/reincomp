// Decodes game-v1 packages without Unity, the interpreter or any game file.
// The header layout is the one written by build/native_player/external_mods/game.py.
#include "../../../host/fields/game_vm.h"
#include <cassert>
#include <cstring>
#include <iostream>
using namespace reincomp::game;
namespace {
reincomp::field::Bytes package(unsigned clips) {
    reincomp::field::Bytes out;
    auto put=[&](const void *p,size_t n){auto c=static_cast<const unsigned char *>(p);out.insert(out.end(),c,c+n);};
    auto name=[&](const char *text){char slot[64]{};std::strcpy(slot,text);put(slot,64);};
    const uint32_t outfits=0;
    put("RGH1",4);name("hero");put(&clips,4);put(&outfits,4);
    for(unsigned i=0;i<clips;i++){name(("clip"+std::to_string(i)).c_str());name("idle");}
    static constexpr unsigned char module[]={0,97,115,109,1,0,0,0};
    put(module,sizeof module);
    return out;
}
bool rejected(unsigned clips) {
    try {Package::decode(package(clips));} catch(const std::exception &) {return true;}
    return false;
}
}
int main() {
    for(unsigned count:{0u,1u,16u,17u,64u}) {
        auto p=Package::decode(package(count));
        assert(p.clips.size()==count);
        if(count)assert(p.clips.back().name=="clip"+std::to_string(count-1));
    }
    assert(rejected(65) && rejected(1000));
    // A player built before the raise says "Unsupported game hook version" only
    // for a different tag; for this tag it fails at the count, with the generic text.
    try {Package::decode(package(65));assert(false);}
    catch(const std::exception &e) {assert(std::string(e.what())=="Invalid external field data");}
    std::cout<<"game-v1 package decode passed\n";
}
