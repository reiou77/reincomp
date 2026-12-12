// The Linux player's il2cpp_gc_wbarrier_set_field rules (write_barrier.h),
// without the game: a thread the collector knows stores directly inside its
// invocation depth, any other thread takes the translated export, and threads
// keep their own registration.
//   tests/run.sh BUNKER    (Linux)
#include "../write_barrier.h"
#include <atomic>
#include <cstdio>
#include <thread>
#include <vector>

namespace {
int failures=0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#condition); ++failures; } } while (0)

int stored=0, translated=0;
unsigned depthDuringStore=0;
std::atomic<unsigned> *watched=nullptr;
void store(void **slot,void *value) { ++stored; *slot=value; if (watched) depthDuringStore=watched->load(); }
void slow(void *,void **slot,void *value) { ++translated; *slot=value; }
}

int main() {
    char object, a, b;
    void *field=nullptr;

    // A thread the collector does not know yet: the translated export, which
    // registers it, and no direct store.
    write_barrier::depth=nullptr;
    write_barrier::set(&object,&field,&a,store,slow);
    CHECK(translated==1 && stored==0 && field==&a);

    // A registered thread: a direct store, inside one more invocation level,
    // restored afterwards (the collector scans the guest stack while it is held).
    std::atomic<unsigned> depth{2};
    write_barrier::depth=&depth;
    watched=&depth;
    write_barrier::set(&object,&field,&b,store,slow);
    CHECK(stored==1 && translated==1 && field==&b);
    CHECK(depthDuringStore==3 && depth.load()==2);
    // A nested callback and an exception both restore the enclosing level.
    try {
        write_barrier::set(&object,&field,&b,[&](void **slot,void *value) {
            CHECK(depth.load()==3);
            write_barrier::set(&object,slot,value,store,slow);
            CHECK(depthDuringStore==4 && depth.load()==3);
            throw 42;
        },slow);
        CHECK(false);
    } catch (int error) { CHECK(error==42 && depth.load()==2); }
    watched=nullptr;

    // Registration is per thread: another thread starts unregistered, and
    // registering it does not change this one.
    std::atomic<unsigned> otherDepth{0};
    bool otherStartedUnregistered=false, otherDirect=false;
    std::thread other([&]{
        otherStartedUnregistered=write_barrier::depth==nullptr;
        write_barrier::depth=&otherDepth;
        void *slot=nullptr;
        bool direct=false;
        write_barrier::set(&object,&slot,&a,[&](void **s,void *v){ direct=true; *s=v; },slow);
        otherDirect=direct && slot==&a;
    });
    other.join();
    CHECK(otherStartedUnregistered && otherDirect && otherDepth.load()==0);
    CHECK(write_barrier::depth==&depth);

    // Many threads storing at once each balance only their own depth.
    std::vector<std::thread> workers;
    std::vector<std::atomic<unsigned>> depths(8);
    std::atomic<int> mismatches{0};
    for (int t=0;t<8;++t) workers.emplace_back([&,t]{
        write_barrier::depth=&depths[t];
        void *slot=nullptr;
        for (int i=0;i<100000;++i)
            write_barrier::set(&object,&slot,&b,[&](void **s,void *v){ if (depths[t].load()!=1) ++mismatches; *s=v; },slow);
    });
    for (auto &w:workers) w.join();
    CHECK(mismatches.load()==0);
    for (auto &d:depths) CHECK(d.load()==0);

    if (failures) { std::fprintf(stderr,"%d failure(s)\n",failures); return 1; }
    std::puts("PASS write barrier: registered threads store directly inside their invocation depth, others register first");
    return 0;
}
