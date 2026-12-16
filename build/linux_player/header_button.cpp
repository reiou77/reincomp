// The game's own HeaderButtons row, shared by the field and the menus.
// The translated delegate calls the guest marker registered by Assembly.
#include "header_button.h"
#include "bunker_view_link.h"
#include "../native_player/unity-object.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

void *linuxBunkerResolve(const char *name);
extern "C" {
#include "bunker_button.h"
#include "battle_mods.h"
void desktop_battle_update(void *);
void desktop_arena_tap(unsigned,void *);
void desktop_header_start(void *);
void desktop_header_update(void *);
void desktop_header_tap(void *);
void *il2cpp_resolve_icall(const char *);
void *il2cpp_domain_get();
void *il2cpp_domain_assembly_open(void *,const char *);
void *il2cpp_assembly_get_image(void *);
void *il2cpp_class_from_name(void *,const char *,const char *);
void *il2cpp_class_get_method_from_name(void *,const char *,int);
void *il2cpp_class_get_field_from_name(void *,const char *);
uint32_t il2cpp_array_object_header_size();
}

namespace linux_header {
namespace {
using P=void *;
using ULONGLONG=uint64_t;
ULONGLONG GetTickCount64() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
// As in display_settings.cpp, the player resolves internal calls to Unity's
// native functions. outgame-header.h caches each one on its first use.
struct Registry { P at(const char *name) const { return il2cpp_resolve_icall(name); } } registry;
template<class... Args> uintptr_t invoke(const char *name,Args... args) {
    return reinterpret_cast<uintptr_t (*)(Args...)>(linuxBunkerResolve(name))(args...);
}
#include "../native_player/outgame-header.h"

BunkerViewPort *window;
uintptr_t marker;
uintptr_t arenaMarkers[2];
void say(const char *message) { std::fprintf(stderr,"%s\n",message); }
void open() { window->send("toggle"); }
}

extern "C" void *desktop_bunker_tap_address() { return reinterpret_cast<void *>(marker); }
extern "C" void *desktop_arena_tap_address(unsigned row) {
    return row<2 ? reinterpret_cast<void *>(arenaMarkers[row]) : nullptr;
}
void installArena(uintptr_t open,uintptr_t row) {
    arenaMarkers[0]=open;
    arenaMarkers[1]=row;
}
void arenaTap(unsigned row,P target) { desktop_arena_tap(row,target); }
void battleUpdate(P presenter) { desktop_battle_update(presenter); }

void install(BunkerViewPort &view,uintptr_t tapAddress) {
    window=&view;
    marker=tapAddress;
}

// The first input frame runs after IL2CPP startup, before the headers start.
void prepare() {
    static bool tried=false;
    if (tried) return;
    tried=true;
    auto assembly=il2cpp_domain_assembly_open(il2cpp_domain_get(),"Assembly-CSharp");
    const char *root=std::getenv("REINCOMP_PLAYER_DATA");
    if (assembly && root && *root && arenaMarkers[0] && arenaMarkers[1]) {
        auto battle=il2cpp_class_from_name(il2cpp_assembly_get_image(assembly),
            "Dark.View.HeadUpDisplay","BattleSystemMenuPresenter");
        auto update=battle ? il2cpp_class_get_method_from_name(battle,"Update",0) : nullptr;
        const auto path=std::string(root)+"/save/battle_mods.conf";
        if (update && battle_mods_init(linuxBunkerResolve,say,path.c_str())==0 &&
            battle_mods_ui_init(linuxBunkerResolve,say)==0) {
            battleMethod.store(update,std::memory_order_release);
            say("Bunker Arena mods: ready");
        } else say("Bunker Arena mods: could not resolve the original battle HUD");
    }
    if (!window) return;
    auto type=assembly ? il2cpp_class_from_name(il2cpp_assembly_get_image(assembly),
        "Dark.View.HeadUpDisplay.Header","HeaderButtons") : nullptr;
    if (!type || bunker_button_init(linuxBunkerResolve,say,open)!=0) {
        say("Bunker header button: could not resolve the original header");
        return;
    }
    startMethod.store(il2cpp_class_get_method_from_name(type,"Start",0),std::memory_order_release);
    updateMethod.store(il2cpp_class_get_method_from_name(type,"Update",0),std::memory_order_release);
    say("Bunker header button: ready");
}

void tap(P row) { desktop_header_tap(row); }
void start(P row) { desktop_header_start(row); }
void update(P row) {
    desktop_header_update(row);
    fitOutgameHeader();
}
}
