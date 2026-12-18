// The Linux player's render interval above the game's 30 FPS (frame_rate.h),
// without the game: guest memory is a stand-in holding OnDemandRendering's and
// Config's statics where the game keeps them.
//   tests/run.sh BUNKER    (Linux)
#include "../frame_rate.h"
#include "../../../host/desktop_pacing.h"
#include <cstdio>
#include <cstring>
#include <map>

namespace {
int failures=0;
int presetReads=0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#condition); ++failures; } } while (0)
std::map<addr_t,unsigned char> memory;
template<class T> void put(addr_t at,T value) { for (size_t i=0;i<sizeof(T);++i) memory[at+i]=reinterpret_cast<unsigned char *>(&value)[i]; }
template<class T> T get(addr_t at) { T value{}; for (size_t i=0;i<sizeof(T);++i) reinterpret_cast<unsigned char *>(&value)[i]=memory[at+i]; return value; }
// A class slot -> Il2CppClass* -> klass->static_fields (+0xb8), as Statics() reads them.
void statics(addr_t slot,addr_t indirection,addr_t klass,addr_t fields) {
    put<addr_t>(slot,indirection); put<addr_t>(indirection,klass); put<addr_t>(klass+0xb8,fields);
}
constexpr addr_t onDemand=0x10000, config=0x20000;
void game(int interval,int renderRate) {
    memory.clear();
    namespace rate=bunker::windows::frame_rate;
    statics(rate::kOnDemandClassSlot,0x1000,0x2000,onDemand);
    statics(rate::kConfigClassSlot,0x3000,0x4000,config);
    put<int32_t>(onDemand,interval); put<int32_t>(config+4,renderRate);
}
void preset(int level) {
    // The player's Config singleton is a separate chain from its statics.
    statics(GAME_PC(873a0db0),0x5000,0x6000,0x7000);
    put<addr_t>(0x7000,0x8000); put<addr_t>(0x8010,0x9000);
    put<addr_t>(0x9010,0xa000); put<int32_t>(0xa018,level);
    put<int32_t>(config,10);
}
}

namespace recomp {
void ReadGuestMemory(void *destination,addr_t address,size_t size) {
    if (address==GAME_PC(873a0db0)) ++presetReads;
    for (size_t i=0;i<size;++i) static_cast<unsigned char *>(destination)[i]=memory[address+i];
}
void WriteGuestMemory(addr_t address,const void *source,size_t size) { for (size_t i=0;i<size;++i) memory[address+i]=static_cast<const unsigned char *>(source)[i]; }
}
extern "C" Memory *GAME_SUB(82a6527c)(State &,addr_t,Memory *memory) { return memory; }

int main() {
    // Display at 60: the preset's interval of 60/30 and the 30 Hz render rate are repaired, so every update is drawn.
    game(2,30); linux_frame_rate::apply(60);
    CHECK(get<int32_t>(onDemand)==1); CHECK(get<int32_t>(config+4)==60);
    // Live change from 60 to 120. A preset may already have divided by 60.
    put<int32_t>(onDemand,2); linux_frame_rate::apply(120);
    CHECK(get<int32_t>(onDemand)==1); CHECK(get<int32_t>(config+4)==120);
    linux_frame_rate::apply(90); CHECK(get<int32_t>(config+4)==90);
    // Respect another owner's explicit rate and a different render interval.
    game(2,45); linux_frame_rate::apply(120);
    CHECK(get<int32_t>(onDemand)==2); CHECK(get<int32_t>(config+4)==45);
    game(4,30); linux_frame_rate::apply(120);
    CHECK(get<int32_t>(onDemand)==1); CHECK(get<int32_t>(config+4)==120);
    namespace rate=bunker::windows::frame_rate;
    for (int fps : {40,60,90,120,144,165,240}) {
        // Applying Low from the menu can change the interval without changing
        // the 30 Hz static that the host already replaced. Also cover startup.
        for (int initial : {30,fps}) {
            game(fps/10,initial); preset(4); linux_frame_rate::apply(fps);
            CHECK(get<int32_t>(onDemand)==1); CHECK(get<int32_t>(config+4)==fps);
            CHECK(get<int32_t>(config)==10); CHECK(rate::GraphicsLevel()==4);
        }
        // A matching divisor alone doesn't identify Low.
        for (int other : {0,1,2,3,5,6}) {
            game(fps/10,fps); preset(other); linux_frame_rate::apply(fps);
            CHECK(get<int32_t>(onDemand)==fps/10);
            CHECK(rate::ReducedGraphics()==(other==3));
        }
    }
    game(12,120); linux_frame_rate::apply(120); CHECK(get<int32_t>(onDemand)==12);
    game(12,45); preset(4); linux_frame_rate::apply(120); CHECK(get<int32_t>(onDemand)==12);
    game(5,120); preset(4); linux_frame_rate::apply(120); CHECK(get<int32_t>(onDemand)==5);
    game(3,30); preset(4); linux_frame_rate::apply(0); linux_frame_rate::apply(30);
    CHECK(get<int32_t>(onDemand)==3); CHECK(get<int32_t>(config+4)==30);
    linux_frame_rate::apply(120,30); CHECK(get<int32_t>(onDemand)==1);
    game(1,30); preset(4); linux_frame_rate::apply(90);
    put<int32_t>(onDemand,9); // Low was applied before a live cap change.
    linux_frame_rate::apply(120,90);
    CHECK(get<int32_t>(onDemand)==1); CHECK(get<int32_t>(config+4)==120);
    game(9,120); preset(5); linux_frame_rate::apply(120,90);
    CHECK(get<int32_t>(onDemand)==9);
    // Best must not pay for following the graphics singleton each frame.
    game(1,240); preset(1); presetReads=0;
    for (int i=0;i<240;++i) {
        linux_frame_rate::apply(240,240);
        rate::ApplyData(240,false);
    }
    CHECK(!presetReads); CHECK(get<int32_t>(onDemand)==1);
    // Windows delegates ordinary intervals to Bunker's idle controller.
    game(12,120); preset(4); rate::ApplyData(120,false); CHECK(get<int32_t>(onDemand)==1);
    game(4,120); preset(4); rate::ApplyData(120,false); CHECK(get<int32_t>(onDemand)==4);
    game(12,120); preset(5); rate::ApplyData(120,false); CHECK(get<int32_t>(onDemand)==12);
    using namespace desktop_pacing;
    for(int rate: {60,90,120}) {
        CHECK(syncCount(true,rate,rate)==1);
        CHECK(syncCount(false,rate,rate)==0);
        CHECK(syncCount(true,rate,0)==0);
        Samples stats;
        stats.add(0,0,rate,nullptr);
        for(int i=0;i<599;++i)stats.add(1000./rate,0.1,rate,nullptr);
        CHECK(stats.late==0 && stats.count==599);
        stats.add(2000./rate,1.25,rate,nullptr);
        CHECK(stats.count==0);
        stats.add(2000./rate,1.25,rate,nullptr);
        CHECK(stats.late==1 && stats.peakPad==1.25);
        stats.add(1200,0,rate,nullptr);
        CHECK(!stats.count && !stats.late);
    }
    CHECK(syncCount(true,120,60)==0);
    CHECK(syncCount(true,60,90)==0);
    CHECK(syncCount(true,30,30)==0);
    // At 144 the preset drew every 4th update.
    game(4,30); linux_frame_rate::apply(144);
    CHECK(get<int32_t>(onDemand)==1); CHECK(get<int32_t>(config+4)==144);
    // An interval the game chose for another reason (not fps/30) stays.
    game(3,30); linux_frame_rate::apply(60);
    CHECK(get<int32_t>(onDemand)==3); CHECK(get<int32_t>(config+4)==60);
    // 30, and the game's own rate (0), are the game's.
    game(2,30); linux_frame_rate::apply(30);
    CHECK(get<int32_t>(onDemand)==2); CHECK(get<int32_t>(config+4)==30);
    game(2,30); linux_frame_rate::apply(0);
    CHECK(get<int32_t>(onDemand)==2); CHECK(get<int32_t>(config+4)==30);
    // Before the game's classes exist nothing is written.
    memory.clear(); linux_frame_rate::apply(60);
    CHECK(get<int32_t>(onDemand)==0);
    if (failures) return 1;
    std::puts("PASS frame rate: above 30 FPS every update is drawn, as on Windows");
}
