// Bunker's controller code (controller_actions.c, controller_rules.c), a new
// player's voice language step (voice_language.c) and the free camera (free_cam.c) in the Linux player. The phones hook EventSystem.Update; here the player's input
// calls it once a frame on Unity's main thread (desktop_input.h). The IL2CPP
// entries it asks for are this library's own exports (api.S), which run the
// original code.
#include "../native_player/desktop-pad.h"
#include "play_controller.h"
#include "title_frame.h"
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <ctime>
#include "../../host/real_time_controls.h"
#include "../../host/real_time_scene.h"
#include "../native_player/control_hints.h"
#include "../../host/mod_story.h"
#include "../native_player/external-scenes.h"
#include "../../host/fields/game_runtime.h"
#include "../../host/desktop_pacing.h"
static reincomp::stories::Player modStories;
bool linuxStoryInput(const reincomp::stories::Input &input) {
    bool hit=reincomp::game::input(input);
    return external_scenes::input(input) || modStories.input(input) || hit;
}
extern "C" {
void *il2cpp_resolve_icall(const char *);
#include "controller_actions.h"
#include "free_cam.h"
#include "voice_language.h"
#define IL2CPP(name) void il2cpp_##name();
#define IL2CPP_NAMES(X) X(domain_get) X(domain_get_assemblies) X(assembly_get_image) X(class_from_name) \
    X(class_get_method_from_name) X(class_get_field_from_name) X(field_get_value) X(class_get_type) X(type_get_object) \
    X(object_get_class) X(object_new) X(object_unbox) X(runtime_invoke) X(array_length) X(array_object_header_size) \
    X(runtime_class_init) X(field_static_get_value) X(field_static_set_value) X(gchandle_new) X(gchandle_new_weakref) \
    X(gc_wbarrier_set_field) X(gchandle_get_target) X(gchandle_free) X(class_get_parent) X(class_get_methods) X(method_get_name) \
    X(method_get_param_count) X(field_get_offset) X(array_new) X(class_get_element_class) \
    X(method_get_object) X(method_get_from_reflection) \
    X(string_chars) X(string_length) X(thread_attach) X(get_corlib) X(string_new) X(method_get_param) \
    X(type_get_name) X(free) X(class_from_system_type) X(object_get_virtual_method) \
    /* the automation hook (pad_native.cpp) */ \
    X(class_get_name) X(class_get_namespace) X(class_is_subclass_of) X(class_get_fields) X(class_from_type) \
    X(class_is_enum) X(class_is_valuetype) X(type_get_type) X(field_get_name) X(field_get_type) X(field_get_flags) \
    X(field_set_value) X(method_get_return_type)
IL2CPP_NAMES(IL2CPP)
#undef IL2CPP
}

static_assert(int(desktop_pad::B)==PAD_BTN_B && int(desktop_pad::L3)==PAD_BTN_L3 && int(desktop_pad::X)==PAD_BTN_X &&
              int(desktop_pad::Y)==PAD_BTN_Y && int(desktop_pad::LB)==PAD_BTN_LB && int(desktop_pad::RB)==PAD_BTN_RB &&
              int(desktop_pad::LT)==PAD_BTN_LT && int(desktop_pad::RT)==PAD_BTN_RT && int(desktop_pad::R3)==PAD_BTN_R3 &&
              int(desktop_pad::Menu)==PAD_BTN_MENU && int(desktop_pad::DpadUp)==PAD_BTN_DPAD_UP &&
              int(desktop_pad::DpadRight)==PAD_BTN_DPAD_RIGHT && int(desktop_pad::A)==PAD_BTN_A &&
              int(desktop_pad::Key)==BUNKER_PAD_KEY && int(desktop_pad::HostBack)==BUNKER_PAD_HOST_BACK &&
              int(desktop_pad::Battle)==PAD_SCREEN_BATTLE && int(desktop_pad::Menus)==PAD_SCREEN_MENUS,
              "desktop-pad.h must match Bunker's controller rules");
static_assert(sizeof(play_controller::CoreState)==sizeof(PadState) &&
              offsetof(play_controller::CoreState,park_x)==offsetof(PadState,park_x) &&
              offsetof(play_controller::CoreState,popover)==offsetof(PadState,popover),
              "play_controller::CoreState must be Bunker's PadState");

namespace {
void *resolve(const char *name) {
    static const struct { const char *name; void (*entry)(); } entries[]={
#define ENTRY(name) {"il2cpp_" #name, il2cpp_##name},
        IL2CPP_NAMES(ENTRY)
#undef ENTRY
    };
    for (const auto &e:entries)
        if (!std::strcmp(e.name,name)) return reinterpret_cast<void *>(e.entry);
    // Unity's internal calls, for the game side that asks for them by name (pad-native-game.h's registry).
    if (!std::strcmp(name,"il2cpp_resolve_icall")) return reinterpret_cast<void *>(il2cpp_resolve_icall);
    return nullptr;
}
}

// The same API for the Bunker modules outside this file (bunker_events.cpp's roulette).
void *linuxBunkerResolve(const char *name) { return resolve(name); }
// The native controller's game side (pad_native.cpp).
const pad_native::Game *linuxPadNative();
void linuxPadNativeSettings(const char *text);
void linuxPadBackground(bool on);
void linuxAutomationFrame();
namespace {
void state(play_controller::CoreState *out) {
    PadState s{};
    bunker_pad_state(&s);
    std::memcpy(out,&s,sizeof s);
}
bunker::battle::Scene battleScene;
void settings(const char *text,float *out) {
    control_hints::refresh(battleScene.view,text);
    linuxPadNativeSettings(text);
    PadSettings s;
    pad_settings_parse(text,&s);
    bunker_pad_settings(&s);
    const float values[]={s.cursor_speed,s.dead_zone,float(s.direct_buttons),float(s.walk_toggle),float(s.touchpad),float(s.ring_fade)};
    std::memcpy(out,values,sizeof values);
}
}

play_controller::Core linuxPadCore() {
    play_controller::Core core;
    core.request=bunker_pad_request;
    core.state=state;
    core.scroll=bunker_pad_scroll;
    core.settings=settings;
    core.walk=bunker_pad_walk;
    core.backs=bunker_pad_host_backs;
    core.native=linuxPadNative();
    core.padNow=[](int screen,reincomp::game::PadNow *out){*out=reincomp::game::sharedPad().now(screen);};
    core.background=linuxPadBackground;
    return core;
}

namespace {
void say(const char *line) { std::fprintf(stderr,"%s\n",line); }
// The phones hook EventSystem.Update for the voice step; here the frame drives it. Once per
// device: the marker lies beside the saves ($REINCOMP_PLAYER_DATA/save, as the launcher lays it out).
void voiceFrame() {
#ifndef REINCOMP_JP
    static const bool ready=[] {
        const char *data=std::getenv("REINCOMP_PLAYER_DATA");
        if (!data || !*data) return false;
        const std::string marker=std::string(data)+"/save/voice_language.asked";
        return voice_language_init(resolve,say,marker.c_str(),0)==0 && voice_language_prepare()==0;
    }();
    if (ready) voice_language_frame();
#endif
}
}

// The free camera (Bunker's free_cam.c). The phones hook CinemachineBrain.LateUpdate; here the player sees that
// call at il2cpp_runtime_invoke (game_assembly.cpp) and runs the camera's step after it. The setting lies
// beside the saves, where Pod Programs > Mods writes it.
namespace {
std::atomic<void *> freeCamLateUpdate{};
void freeCamFrame() {
    static bool tried=false;
    if (tried) return;
    tried=true;
    const char *data=std::getenv("REINCOMP_PLAYER_DATA");
    if (!data || !*data) return;
    const std::string path=std::string(data)+"/save/free_cam.conf";
    const bool ready=free_cam_init(resolve,say,path.c_str(),0)==0 && free_cam_prepare()==0;
    if (ready) freeCamLateUpdate.store(free_cam_late_method(),std::memory_order_release);
    say(ready ? "Bunker free camera: ready" : "Bunker free camera: could not resolve the camera's driver");
}
}
namespace {
bunker::battle::Controls battleControls;
uint64_t combatMs() {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC,&now);
    return uint64_t(now.tv_sec)*1000+uint64_t(now.tv_nsec)/1000000;
}
}
bunker::battle::Controls *linuxBattleControls() { return &battleControls; }
void RealTimeBattleFrame(const bunker::battle::Display *state,bunker::battle::Input *out) {
    battleControls.frame(state,out,combatMs());
}
void RealTimeBattleHud(const bunker::battle::Display *state,bunker::battle::MotionSample *motion) {
    battleScene.update(state,combatMs(),motion);
}
void *linuxFreeCamLateUpdate() { return freeCamLateUpdate.load(std::memory_order_acquire); }
void linuxFreeCamLate(void *brain) {
    free_cam_late(brain);
#ifdef FREE_CAM_HAS_FOLLOW
    const bool customCamera=free_cam_mode()!=FREE_CAM_OFF;
#else
    const bool customCamera=free_cam_active()!=0;
#endif
    battleScene.late(resolve,say,brain,combatMs(),customCamera);
}
void linuxFreeCamToggle() { free_cam_toggle(); }
void linuxFreeCamFollow(int command) {
#ifdef FREE_CAM_HAS_FOLLOW
    if (command==3) { external_follow_request(); return; }
    if (command==2) { external_follow_recenter(); return; }
    free_cam_request_follow(command ? FREE_CAM_FIXED : FREE_CAM_RELATIVE);
#else
    (void)command;  // Bunker 1.17.3 and earlier
#endif
}
int linuxFollowPad(float lx,float ly,float rx,float ry) { return external_follow_pad(lx,ly,rx,ry); }
int linuxFreeCamActive() { return external_follow_active() ? 2 : free_cam_active(); }
// free-cam-controls.h's values, in FreeCamInput's order.
void linuxFreeCamInput(const float *values) {
    const FreeCamInput input{{values[0],values[1],values[2]},{values[3],values[4]},values[5],values[6],values[7]!=0};
    free_cam_input(&input);
}

// Unity's main thread, once a frame after the input was read.
void linuxPadFrame(bool covered) {
#ifdef FREE_CAM_HAS_FOLLOW
    free_cam_begin_frame();
#endif
    static const bool prepared=(bunker_pad_prepare(resolve),true);
    (void)prepared;
    desktop_pacing::controller([&]{bunker_pad_frame(nullptr,covered);},stderr);
    voiceFrame();
    linuxAutomationFrame();
    linuxTitleFrame(resolve,say);
    freeCamFrame();
    battleScene.render(resolve,say,combatMs());
    static const ReincompSceneHost sceneHost{resolve,il2cpp_resolve_icall,say};
    external_scenes::frame(sceneHost);
    reincomp::game::desktopFrame(sceneHost,[]{
        PadState state{};
        bunker_pad_state(&state);
        return modStories.opened || state.screen!=PAD_SCREEN_FIELD || state.popover ||
               reincomp::field::desktop::runner.pending.load()!=0;
    });
    modStories.render(resolve,say);
}
