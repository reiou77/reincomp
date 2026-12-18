// The desktop players share this policy. Simulate the managed heap and
// notify it of Unity's asset cleanup without requiring a game installation.
#include "../../../host/load_gc.h"
#include <cassert>
#include <initializer_list>

namespace {
constexpr int64_t MiB=1024*1024;
bool reduced=true,disabled=false,incremental=false;
int queries=0,collections=0,presetReads=0;
int64_t heap=256*MiB,used=246*MiB;
const load_gc::Api api{
    [] { ++queries; return disabled; },
    [] { ++queries; return incremental; },
    [] { ++queries; return used; },
    [] { ++queries; return heap; },
    [](int generation) { assert(generation==2); ++collections; }
};
}

int main() {
    for (int fps : {0,30,60,90,120,144,240}) {
        assert(load_gc::environment(false,fps).empty());
        auto vars=load_gc::environment(true,fps);
        if (fps==120) {
            assert(vars.size()==1 && vars.at("GC_INITIAL_HEAP_SIZE")=="436207616");
        } else assert(vars.empty());
    }
    load_gc::Policy policy;
    auto frame=[&](int fps=120){policy.frame(fps,[]{++presetReads;return reduced;},api);};
    for (int i=0;i<72000;++i) frame();
    assert(!presetReads && !queries && !collections);
    for (int target : {0,30,45}) {
        policy.finishedWalk(); frame(target); frame();
    }
    policy.finishedWalk(); policy.frame(120,nullptr,api);
    assert(!presetReads && !queries && !collections);
    reduced=false;
    policy.finishedWalk(); frame();
    reduced=true;
    frame(); // A skipped opportunity cannot become a gameplay collection.
    assert(presetReads==1 && !queries && !collections);
    disabled=true;
    policy.finishedWalk(); frame();
    disabled=false;
    incremental=true;
    policy.finishedWalk(); frame();
    incremental=false;
    for (int64_t value : {-MiB,int64_t(0),200*MiB,heap+MiB,heap-24*MiB-1}) {
        used=value;
        policy.finishedWalk(); frame();
    }
    heap=48*MiB; used=32*MiB;
    policy.finishedWalk(); frame();
    assert(queries && !collections);
    heap=192*MiB; used=168*MiB; // Exactly 1/8 of the heap and 24 MiB free.
    for (int i=0;i<3;++i) policy.finishedWalk();
    assert(!collections);
    frame();
    assert(collections==1);
    queries=0;
    policy.finishedWalk(); frame();
    policy.next={}; // Simulate the cooldown elapsing.
    for (int i=0;i<72000;++i) frame();
    assert(!queries && collections==1);
    policy.finishedWalk(); frame(60);
    assert(collections==2);
    // Only a Deck 120 launch with the larger heap can use the wider reserve.
    assert(!load_gc::needsCollection(256*MiB,416*MiB,false));
    assert(!load_gc::needsCollection(256*MiB-1,416*MiB,true));
    assert(load_gc::needsCollection(256*MiB,416*MiB,true));
    assert(!load_gc::needsCollection(256*MiB,320*MiB,true));
    assert(!load_gc::needsCollection(256*MiB,512*MiB,true));
    policy.next={};
    heap=416*MiB; used=256*MiB-1;
    policy.finishedWalk(); frame();
    used=256*MiB;
    policy.finishedWalk(); frame(90);
    policy.finishedWalk(); frame(144);
    assert(collections==2);
    policy.finishedWalk(); frame();
    assert(collections==(desktop_pacing::deck()?3:2));
    std::puts("PASS load GC: pressure, preset, collector mode and one-shot cleanup gates");
}
