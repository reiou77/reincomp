// The Windows player's story and menu adaptations (native_player/bunker-events.h)
// as the Linux player installs them (bunker_events.cpp): every one is registered,
// at the Windows player's address and as the same kind (an entry in place of the
// method, or a probe before it), and each logs its line.
//   tests/run.sh BUNKER    (Linux; links ../bunker_events.cpp against these stubs)
#include <cfenv>
#include "runtime.h"
#include "../bunker_events.h"
#include "../../../host/real_time_controls.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <utility>

static std::map<addr_t,bool> registered; // address -> probe
namespace recomp {
void ReadGuestMemory(void *destination,addr_t address,size_t size) { std::memcpy(destination,reinterpret_cast<void *>(address),size); }
void WriteGuestMemory(addr_t address,const void *source,size_t size) { std::memcpy(reinterpret_cast<void *>(address),source,size); }
void AddGuestDirectEntry(addr_t address,Entry entry) { assert(entry); assert(registered.emplace(address,false).second); }
void AddGuestProbe(addr_t address,std::function<void(State &)> observer) { assert(observer); assert(registered.emplace(address,true).second); }
}
#define STUB(a) extern "C" Memory *sub_##a(State &,addr_t,Memory *m) { return m; }
STUB(8324c17c)
STUB(83291fb4) STUB(82b01eb0) STUB(830ce360) STUB(8281dbe0) STUB(827c6f24) STUB(827c5cb8) STUB(827c5d48)
STUB(827c5d6c) STUB(82b229ec) STUB(8281ef90) STUB(8281efb4) STUB(82788d88) STUB(82821fcc) STUB(840fce24)
STUB(8532e408) STUB(835bc388)
STUB(82a5f604) STUB(832852c4) STUB(82bb1d8c) STUB(832852d4) STUB(82c96430) STUB(8324bb4c) STUB(83e713b0) STUB(8324ecc8)
#undef STUB
extern "C" void DesktopBattleSelection(int) {}
void RealTimeBattleFrame(const bunker::battle::Display *,bunker::battle::Input *) {}
void RealTimeBattleHud(const bunker::battle::Display *,bunker::battle::MotionSample *) {}
extern "C" int roulette_ads_init(void *(*)(const char *),void (*)(const char *),void (*)(const char *,const char *,const char *)) { return 0; }
extern "C" void roulette_ads_show(void *,void *) {}
void *linuxBunkerResolve(const char *) { return nullptr; }

int main() {
    // The Windows player's registrations (bunker-events.h install(), as of reincomp 0.6.4).
    const std::map<addr_t,bool> windows={
        {0x8281dbe0,false},{0x827c6f24,false},{0x827c5cb8,false},{0x827c5d48,false},{0x827c5d6c,false},
        {0x82b229ec,false},{0x8281ef90,false},{0x8281efb4,false},{0x82788d88,false},{0x82821fcc,false},
        {0x830ce360,false},{0x8532e408,false},{0x835bc388,false},{0x83291fb4,false},{0x82b01eb0,false},
        {0x8363082c,true},{0x83a0ecf8,true},{0x83a05c64,true},
        {0x82a5f604,false},{0x832852c4,false},{0x82bb1d8c,false},{0x832478e4,true},
        {0x832ccfe8,true},{0x8386ea64,true},
        {0x832852d4,false},{0x82c96430,false},{0x8324bb4c,false},
        {0x83e713b0,false},{0x8324ecc8,false},{0x84d866e8,true},{0x83163874,true},
        {0x82d51d64,true},{0x8324c17c,false},{0x82c95508,true},
        {0x8386e230,true},{0x8334bdd4,false},{0x82a60074,true}};
    std::atomic<uint64_t> mainThread{0};
    linux_events::install([](uint64_t,const std::vector<uint64_t> &){ return uint64_t(0); },
                          [](const char *){ return uint64_t(0); },mainThread);
    assert(registered==windows);
    const auto listed=linux_events::adaptations();
    assert(listed.size()==windows.size());
    for (const auto &a:listed) {
        assert(a.name && *a.name);
        assert(windows.at(a.address)==a.probe);
    }
    std::printf("PASS bunker events: Linux installs the Windows player's %zu adaptations\n",listed.size());
}
