#include <algorithm>
#include <chrono>
#include "../../host/desktop_pacing.h"
#include <memory>
#include <utility>
#include <vector>
#include "inspect-player-scene.h"
#include "frame-times.h"
#include "player-window.h"
static P findScreenComponent(const char *ns, const char *name, P &type);
static P screenObjectField(P object, const char *name);
#include "desktop-skip.h"
#include "screen-route.h"
#include "desktop-move.h"
// Picturebook input snaps a reversal to RunPanLevel regardless of drag length.
// Use the game's walk level for that turn while a desktop walk gesture is held.
extern "C" __declspec(dllexport) void SetDesktopWalkTurn(bool walking){
    static P level=[]{
        auto cls=desktop_skip::type("Dark.Animation","ActorControllerWithGesturePan");
        if(!cls)return P{};
        il2cpp_runtime_class_init(cls);
        return il2cpp_class_get_field_from_name(cls,"RunPanLevel");
    }();
    if(!level)return;
    static int original;
    if(walking)invoke("il2cpp_field_static_get_value",level,&original);
    int desired=walking?1:original;
    invoke("il2cpp_field_static_set_value",level,&desired);
}
static std::chrono::steady_clock::time_point titleStarted{};
static uint32_t routeTitleHandle=0;
static uint32_t routeAutoHandle=0;
static bool autoDelivered=false;
static thread_local std::unique_ptr<FILE,decltype(&std::fclose)> actorTraceLog{nullptr,&std::fclose};
static thread_local int actorTraceFrame=-1;
static void finishActorTraceFrame(int current){
    if(actorTraceLog && current!=actorTraceFrame)actorTraceLog.reset();
}
// Read the actor itself during input tests. Some story cameras stay fixed
// while the character can move within the shot.
extern "C" __declspec(dllexport) void TraceInputActor(P object){
    static auto frame=reinterpret_cast<int(*)()>(registry.at("UnityEngine.Time::get_frameCount"));
    const int id=frame();
    if(id%30 || !object)return;
    static P position=nullptr;
    if(!position){
        auto type=reinterpret_cast<P>(invoke("il2cpp_object_get_class",object));
        position=il2cpp_class_get_method_from_name(type,"get_Position",0);
    }
    P error=nullptr;
    auto box=position?reinterpret_cast<P>(invoke("il2cpp_runtime_invoke",position,object,nullptr,&error)):nullptr;
    if(!box || error)return;
    auto values=reinterpret_cast<const float *>(invoke("il2cpp_object_unbox",box));
    finishActorTraceFrame(id);
    if(!actorTraceLog){
        actorTraceLog.reset(std::fopen("desktop-input.log","a"));
        actorTraceFrame=id;
    }
    if(actorTraceLog){
        std::fprintf(actorTraceLog.get(),"frame=%d actor=%p position=%.5f,%.5f,%.5f\n",id,object,values[0],values[1],values[2]);
        // Keep each position visible to live readers and crash diagnostics.
        std::fflush(actorTraceLog.get());
    }
}
#ifdef REINCOMP_BUNKER_MODULES
#include "subquest-list.h"
extern "C" {
#include "title_now.h"
#ifdef REINCOMP_NOTICE_DOTS
#include "notice_dots.h"
#endif
#ifdef REINCOMP_FRAME_STATS
#include "frame_stats.h"
#endif
#include "badge_pace.h"
#include "render_effects.h"
#include "render_pace.h"
#include "flying_mom.h"
#include "roulette_ads.h"
#include "bunker_button.h"
#include "battle_mods.h"
void desktop_battle_update(void *);
void desktop_arena_tap(unsigned,void *);
void desktop_header_start(void *);
void desktop_header_update(void *);
void desktop_header_tap(void *);
#include "arena_season.h"
#include "big_hunt_season.h"
#include "controller_actions.h"
#include "voice_language.h"
#include "free_cam.h"
}
#ifdef REINCOMP_FRAME_STATS
#include "frame-picture.h"
#endif
#include "desktop-pad.h"
#include "desktop-focus.h"
#include "desktop-automation.h"
static void *bunkerApi(const char *name){
    return reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"GameAssembly.dll"),name));
}
static void bunkerLog(const char *message){std::fprintf(stderr,"%s\n",message);}
#include "../../host/real_time_scene.h"
#include "control_hints.h"
#include "../../host/mod_story.h"
#include "external-scenes.h"
#include "../../host/fields/game_runtime.h"
static reincomp::stories::Player modStories;
extern "C" __declspec(dllexport) bool ModStoryInput(const reincomp::stories::Input *input) {
    bool hit=reincomp::game::input(*input);
    return external_scenes::input(*input) || modStories.input(*input) || hit;
}
// A game program's controller layout, for desktop-input.h.
extern "C" __declspec(dllexport) void GamePadNow(int screen,reincomp::game::PadNow *out) {
    *out=reincomp::game::sharedPad().now(screen);
}
namespace battle_hud {
static bunker::battle::Scene scene;
extern "C" __declspec(dllexport) void RealTimeBattleHud(const bunker::battle::Display *d,bunker::battle::MotionSample *motion) {
    scene.update(d,GetTickCount64(),motion);
}
static void render() {
    scene.render(bunkerApi,bunkerLog,GetTickCount64());
}
static void late(P brain) {
#ifdef FREE_CAM_HAS_FOLLOW
    const bool customCamera=free_cam_mode()!=FREE_CAM_OFF;
#else
    const bool customCamera=free_cam_active()!=0;
#endif
    scene.late(bunkerApi,bunkerLog,brain,GetTickCount64(),customCamera);
}
} // namespace battle_hud
// The controller's direct buttons: Bunker's own code (controller_actions.c), fed by EngineCalls.dll
// (desktop-input.h) and run from the frame callback in place of the hook the phones use.
static_assert(int(desktop_pad::B)==PAD_BTN_B && int(desktop_pad::L3)==PAD_BTN_L3 && int(desktop_pad::X)==PAD_BTN_X && int(desktop_pad::Y)==PAD_BTN_Y && int(desktop_pad::LB)==PAD_BTN_LB &&
              int(desktop_pad::RB)==PAD_BTN_RB && int(desktop_pad::LT)==PAD_BTN_LT && int(desktop_pad::RT)==PAD_BTN_RT &&
              int(desktop_pad::R3)==PAD_BTN_R3 && int(desktop_pad::Menu)==PAD_BTN_MENU &&
              int(desktop_pad::DpadUp)==PAD_BTN_DPAD_UP && int(desktop_pad::DpadRight)==PAD_BTN_DPAD_RIGHT &&
              int(desktop_pad::Key)==BUNKER_PAD_KEY && int(desktop_pad::HostBack)==BUNKER_PAD_HOST_BACK && int(desktop_pad::A)==PAD_BTN_A && int(desktop_pad::Battle)==PAD_SCREEN_BATTLE &&
              int(desktop_pad::Menus)==PAD_SCREEN_MENUS,"desktop-pad.h must match Bunker's controller rules");
static std::atomic<bool> desktopPadCovered{};
extern "C" __declspec(dllexport) void DesktopPadRequest(int button){bunker_pad_request(button);}
extern "C" __declspec(dllexport) void DesktopPadCovered(bool covered){desktopPadCovered.store(covered,std::memory_order_relaxed);}
// The screen (PAD_SCREEN_*), with 0x100 set when the ring belongs at at[0],at[1] (shares of the screen from the bottom left).
extern "C" __declspec(dllexport) int DesktopPadScreen(float *at){
    PadState state{};
    bunker_pad_state(&state);
    at[0]=state.park_x;at[1]=state.park_y;
    return state.screen|(state.park?desktop_pad::RingPlace:0)|(state.confirm?desktop_pad::CanConfirm:0)|(state.popover?desktop_pad::Popover:0);
}
// Scrolls the list under x,y (shares of the screen from the bottom left) by shares of what it shows, right and down positive.
extern "C" __declspec(dllexport) void DesktopPadScroll(float x,float y,float right,float down){bunker_pad_scroll(x,y,right,down);}
// How the Backs sent with HostBack went (bunker_pad_host_backs): twice their number, plus 1 when the last closed the pop-up.
extern "C" __declspec(dllexport) unsigned DesktopPadHostBacks(){return bunker_pad_host_backs();}
// background_gamepad=on and the pad not switched off: the game keeps running behind other windows.
static std::atomic<int> padInBackground{-1};
// controller.conf's text, as Pod Programs wrote it; out: the six settings in the file's order.
extern "C" __declspec(dllexport) void DesktopPadSettings(const char *text,float *out){
    PadSettings settings;
    pad_settings_parse(text,&settings);
    {
        const std::string_view conf=text?text:"";
        padInBackground=desktop_pad::setting(conf,"background_gamepad=")=="on" && desktop_pad::setting(conf,"gamepad=")!="off";
        // The movement stick to the game's own pan listener in place of a finger (desktop-move.h).
        desktop_move::configure(conf);
    }
    control_hints::refresh(battle_hud::scene.view,text);
    bunker_pad_settings(&settings);
    const float values[]={settings.cursor_speed,settings.dead_zone,float(settings.direct_buttons),float(settings.walk_toggle),
                          float(settings.touchpad),float(settings.ring_fade)};
    std::copy(std::begin(values),std::end(values),out);
}
// A new player's voice language (Bunker's voice_language.c): the phones hook EventSystem.Update;
// here the frame drives it, on Unity's main thread. Once per device: the marker lies beside the saves.
static void desktopVoiceFrame(){
#ifndef REINCOMP_JP
    static const bool ready=voice_language_init(bunkerApi,bunkerLog,"../data/server/voice_language.asked",0)==0 &&
                            voice_language_prepare()==0;
    if(ready)voice_language_frame();
#endif
}
// background_gamepad=on: the pad keeps working while another window is in front, so the game has to
// keep running there too. Unity's own background mode otherwise ticks it only on window messages, at
// about 3 frames a second, and short presses fall between frames. Off again restores the game's value.
static void applyRunInBackground(){
    const int want=padInBackground.load(std::memory_order_relaxed);
    static int applied=-1,original=-1;
    if(want<0 || want==applied)return;
    static P application=desktop_skip::type("UnityEngine","Application");
    if(!application)return;
    if(original<0){
        P box=nullptr;
        bool value=false;
        if(!desktop_skip::call(application,nullptr,"get_runInBackground",{},&box) || !desktop_skip::value(box,value))return;
        original=value;
    }
    bool on=want || original;
    if(desktop_skip::call(application,nullptr,"set_runInBackground",{&on}))applied=want;
}
static void desktopPadFrame(){
    static const bool prepared=(bunker_pad_prepare(bunkerApi),true);
    (void)prepared;
    applyRunInBackground();
    bool covered=desktopPadCovered.load(std::memory_order_relaxed);
    using bunker::windows::BunkerView;
    // A page of the game's own (a notice) lies over the middle of the game: the buttons under it are not for pressing.
    if(!covered && BunkerView::HasControllerArea()){
        const auto window=player_window::attached.load();
        RECT bounds{};
        uint32_t dashboard=0;
        covered=!GetClientRect(window,&bounds) ||
                BunkerView::ControllerTarget(window,bounds.right/2,bounds.bottom/2,&dashboard) || dashboard;
    }
    bunker_pad_frame(nullptr,covered);
}
extern "C" __declspec(dllexport) bool BunkerShowRoulette(P object,P method){
    static const bool ready=roulette_ads_init(bunkerApi,bunkerLog,nullptr)==0;
    if(ready)roulette_ads_show(object,method);
    return ready;
}
extern "C" void *desktop_bunker_tap_address(){
    static auto address=reinterpret_cast<uintptr_t(*)()>(GetProcAddress(GetModuleHandleW(L"GuestRuntime.dll"),"NativeBunkerTapAddress"));
    return address?reinterpret_cast<void *>(address()):nullptr;
}
extern "C" __declspec(dllexport) void BunkerHeaderTap(P self){desktop_header_tap(self);}
extern "C" void *desktop_arena_tap_address(unsigned row){
    static auto address=reinterpret_cast<uintptr_t(*)(unsigned)>(GetProcAddress(GetModuleHandleW(L"GuestRuntime.dll"),"NativeArenaTapAddress"));
    return address?reinterpret_cast<void *>(address(row)):nullptr;
}
extern "C" __declspec(dllexport) void BunkerArenaTap(unsigned row,P target){desktop_arena_tap(row,target);}
static void showBunkerFromHeader(){
    if(auto window=player_window::attached.load())PostMessageW(window,bunker::web_controller::ToggleLauncher,0,0);
}
// The free camera (Bunker's free_cam.c): EngineCalls.dll reads the keys, mouse and controller
// (desktop-input.h) and the camera is placed after each CinemachineBrain.LateUpdate.
static std::atomic<P> brainLateUpdate{};
extern "C" __declspec(dllexport) void DesktopFreeCamToggle(){free_cam_toggle();}
#ifdef FREE_CAM_HAS_FOLLOW
extern "C" __declspec(dllexport) void DesktopFreeCamFollow(int command){
    if(command==3){external_follow_request();return;}
    if(command==2){external_follow_recenter();return;}
    free_cam_request_follow(command ? FREE_CAM_FIXED : FREE_CAM_RELATIVE);
}
#endif
extern "C" __declspec(dllexport) int DesktopFollowPad(float lx,float ly,float rx,float ry){
    return external_follow_pad(lx,ly,rx,ry);
}
extern "C" __declspec(dllexport) int DesktopFreeCamActive(){return external_follow_active()?2:free_cam_active();}
// right, up, forward, look right, look down (degrees), speed steps, zoom (degrees), fast.
extern "C" __declspec(dllexport) void DesktopFreeCamInput(const float *values){
    FreeCamInput input{{values[0],values[1],values[2]},{values[3],values[4]},values[5],values[6],values[7]!=0};
    free_cam_input(&input);
}
static void prepareFreeCamera(){
    static bool tried=false;
    if(tried)return;
    size_t count=0;
    auto assemblies=static_cast<P *>(il2cpp_domain_get_assemblies(il2cpp_domain_get(),&count));
    for(size_t i=0;i<count;++i){
        P brain=il2cpp_class_from_name(il2cpp_assembly_get_image(assemblies[i]),"Cinemachine","CinemachineBrain");
        if(!brain)continue;
        tried=true;
        const bool ready=free_cam_init(bunkerApi,bunkerLog,"../data/server/free_cam.conf",0)==0 && free_cam_prepare()==0;
        if(ready)brainLateUpdate.store(free_cam_late_method(),std::memory_order_release);
        bunkerLog(ready?"Bunker free camera: ready":"Bunker free camera: could not resolve the camera's driver");
        return;
    }
}
static bool desktopHeaderReady=false;
static std::atomic<P> campaignBadgeUpdate{},headerStart{},headerUpdate{},flyingMomUpdate{},battleHudUpdate{};
static bool battleHudUpdated=false; // Both Unity updates run on the main thread.
static size_t campaignBadgeLabelOffset,specialBadgeLabelOffset;
static std::atomic<P> specialBadgeUpdate{};
#include "animated-ui.h"
static void prepareBunkerMenuCallbacks(){
    if(campaignBadgeUpdate.load(std::memory_order_relaxed) && headerStart.load(std::memory_order_relaxed))return;
    subquest_list::prepare();
    animated_ui::prepare();
    prepareFreeCamera();
    size_t count=0;
    auto assemblies=static_cast<P *>(il2cpp_domain_get_assemblies(il2cpp_domain_get(),&count));
    for(size_t i=0;i<count;++i){
        P image=il2cpp_assembly_get_image(assemblies[i]);
        P type=il2cpp_class_from_name(image,"Dark.View.UserInterface.Outgame","CampaignSingleBadge");
        if(!type)continue;
        P battle=il2cpp_class_from_name(image,"Dark.View.HeadUpDisplay","BattleSystemMenuPresenter");
        const bool arenaReady=battle && desktop_arena_tap_address(0) &&
            battle_mods_init(bunkerApi,bunkerLog,"../data/server/battle_mods.conf")==0 && battle_mods_ui_init(bunkerApi,bunkerLog)==0;
        if(arenaReady)battleHudUpdate.store(il2cpp_class_get_method_from_name(battle,"Update",0),std::memory_order_release);
        bunkerLog(arenaReady?"Bunker Arena mods: ready":"Bunker Arena mods: could not resolve the original battle HUD");
        P mama=il2cpp_class_from_name(image,"Subsystem.MiniGame.FlyingMom","FlyingMomPresenter");
        if(mama)flyingMomUpdate.store(il2cpp_class_get_method_from_name(mama,"Update",0),std::memory_order_release);
        P header=il2cpp_class_from_name(image,"Dark.View.HeadUpDisplay.Header","HeaderButtons");
        if(header){
            bunker_filter_directory("../data/server");
            desktopHeaderReady=desktop_bunker_tap_address() && bunker_button_init(bunkerApi,bunkerLog,showBunkerFromHeader)==0;
            bunkerLog(desktopHeaderReady?"Bunker header button: ready":"Bunker header button: could not resolve the original header");
            headerStart.store(il2cpp_class_get_method_from_name(header,"Start",0),std::memory_order_release);
            if(desktopHeaderReady)headerUpdate.store(il2cpp_class_get_method_from_name(header,"Update",0),std::memory_order_release);
        }
        P field=il2cpp_class_get_field_from_name(type,"_remainingTimeLabel");
        P method=il2cpp_class_get_method_from_name(type,"Update",0);
        if(field && method){
            campaignBadgeLabelOffset=il2cpp_field_get_offset(field);
            campaignBadgeUpdate.store(method,std::memory_order_release);
        }
        if(P special=il2cpp_class_from_name(image,"Dark.View.UserInterface.Outgame","CampaignSpecialBadge")){
            P label=il2cpp_class_get_field_from_name(special,"_remainingTimeLabel");
            P update=il2cpp_class_get_method_from_name(special,"Update",0);
            if(label && update){
                specialBadgeLabelOffset=il2cpp_field_get_offset(label);
                specialBadgeUpdate.store(update,std::memory_order_release);
            }
        }
        return;
    }
}
template<class Call> static P updateFlyingMom(P presenter,Call &call,P *exception){
    static auto rate=reinterpret_cast<int(*)()>(registry.at("UnityEngine.Application::get_targetFrameRate"));
    static auto delta=reinterpret_cast<float(*)()>(registry.at("UnityEngine.Time::get_deltaTime"));
    static auto unscaled=reinterpret_cast<float(*)()>(registry.at("UnityEngine.Time::get_unscaledDeltaTime"));
    static auto began=reinterpret_cast<bool(*)()>(GetProcAddress(GetModuleHandleW(L"EngineCalls.dll"),"FlyingMomTapBegan"));
    static auto setDelta=reinterpret_cast<void(*)(float)>(GetProcAddress(GetModuleHandleW(L"EngineCalls.dll"),"FlyingMomSetDelta"));
    if(rate()<=30 || !began || !setDelta)return call();
    static FlyingMomClock clock{};
    static P last=nullptr;
    if(last!=presenter){last=presenter;clock={};}
    if(!flying_mom_clock_tick(&clock,unscaled(),delta(),began())){
        if(exception)*exception=nullptr;
        return nullptr;
    }
    setDelta(clock.step_time);
    struct Restore {void (*set)(float);~Restore(){set(-1.f);}} restore{setDelta};
    return call();
}
static void applyBunkerSeasons(){
    static const bool hunt=big_hunt_season_init(bunkerApi,bunkerLog)==0;
    static const bool arena=arena_season_init(bunkerApi,bunkerLog)==0;
    if(hunt)big_hunt_season_name();
    if(arena)arena_season_dates();
}
static bool skipUnchangedCampaignBadge(P method,P object){
    if(!object || !method)return false;
    const bool special=method==specialBadgeUpdate.load(std::memory_order_acquire);
    if(!special && method!=campaignBadgeUpdate.load(std::memory_order_acquire))return false;
    // Unity invokes this MonoBehaviour's Update on the main thread. Use
    // Bunker's badge and label identity check before formatting its timer.
    static BadgePace pace{};
    P label=nullptr;
    std::memcpy(&label,static_cast<const char *>(object)+(special?specialBadgeLabelOffset:campaignBadgeLabelOffset),sizeof(label));
    return !badge_pace_due(&pace,object,label,GetTickCount64()/1000);
}
static void pollBunkerTitle(){
    // The launcher runs the player in game/. A relative path also works under
    // a Unicode installation name with the mobile module's narrow file API.
    static const bool ready=std::getenv("REINCOMP_INSTALL_ROOT") && title_now_init(bunkerApi,bunkerLog,"../data/server/title.now")==0;
    static ULONGLONG next=0;
    const auto now=GetTickCount64();
    if(ready && now>=next){next=now+1000;title_now_tick();}
}
// Mama's notice dots (Bunker's notice_dots.c): the phones tick it from the header's Update, up to 60 times a
// second. It counts those ticks to search the whole scene once a second, so a faster game must not tick it more.
static void pollNoticeDots(){
#ifdef REINCOMP_NOTICE_DOTS
    static const bool ready=notice_dots_init(bunkerApi,bunkerLog)==0;
    static ULONGLONG next=0;
    const auto now=GetTickCount64();
    if(ready && now>=next){next=now+15;notice_dots_tick();}
#endif
}
// Display > Frame rate overlay (Bunker's frame_stats.c): the phones feed it from EventSystem.Update.
static void frameStats(){
#ifdef REINCOMP_FRAME_STATS
    static const bool ready=frame_stats_init(bunkerApi,bunkerLog)==0;
    if(!ready)return;
    frame_stats_picture([](FrameStatsPicture *picture){
        static const auto stats=reinterpret_cast<frame_picture::Stats>(
            GetModuleHandleW(L"Fsr31.dll")?GetProcAddress(GetModuleHandleW(L"Fsr31.dll"),"FsrStats"):nullptr);
        frame_picture::fill(*picture,stats);
        if(hdr::presenting.load())frame_picture::markHdr(*picture);
    });
    frame_stats_show(player_window::frameStatsCorner().load(std::memory_order_relaxed));
    frame_stats_frame();
#endif
}
// Display's shadows, reflections and bloom: as the game started, and again
// when a save of the Display page changes them (render_effects_change, which
// compile_player.py adds to Bunker's module, puts the presets' own effects
// back first).
extern "C" int render_effects_change(int off);
static void applyBunkerEffects(){
    static int result=0,applied=-1;
    const int mask=live_display::current().effectsOff;
    static const bool ready=render_effects_init(bunkerApi,bunkerLog,mask)==0;
    if(!ready)return;
    if(applied<0)applied=mask;
    else if(mask!=applied){
        applied=mask;
        result=render_effects_change(mask);
    }
    if(!result && titleStarted.time_since_epoch().count())
        result=render_effects_apply();
}
// The other Display settings a save changes while the game runs: textures,
// HDR on or off, and what the other two libraries need to know.
static void applyLiveDisplay(const live_display::Settings &live){
    static uint32_t seen=~0u;
    const bool first=seen==~0u;
    if(seen==live.pack())return;
    const auto before=live_display::Settings::unpack(first?live.pack():seen);
    seen=live.pack();
    static const auto guest=GetModuleHandleW(L"GuestRuntime.dll");
    static const auto setRate=reinterpret_cast<void(*)(int)>(GetProcAddress(guest,"NativeSetFrameRate"));
    static const auto setIdle=reinterpret_cast<void(*)(int)>(GetProcAddress(guest,"NativeSetIdlePacing"));
    static const auto setPacer=reinterpret_cast<void(*)(int)>(GetProcAddress(GetModuleHandleW(L"EngineCalls.dll"),"SetNativePresentRate"));
    // The render-thread pacer carries limits of 121 to 165, from the start and after any save.
    if(setPacer)setPacer(live_display::pacedRate(live));
    if(first)return; // the start's other settings came with the environment
    if(setRate)setRate(live.fps);
    if(setIdle)setIdle(live.idle);
    if(live.textureSkip>=0){
        static const auto limit=[]{auto it=registry.find("UnityEngine.QualitySettings::get_masterTextureLimit");
            return it==registry.end()?nullptr:reinterpret_cast<int(*)()>(it->second);}();
        static const auto setLimit=[]{auto it=registry.find("UnityEngine.QualitySettings::set_masterTextureLimit");
            return it==registry.end()?nullptr:reinterpret_cast<void(*)(int)>(it->second);}();
        if(limit && setLimit && limit()!=live.textureSkip)setLimit(live.textureSkip);
    }
    if(live.hdr!=before.hdr)hdr::show(live.hdr);
    std::fprintf(stderr,"Display: saved settings applied while playing (limit %d, V-Sync %d, effects off %d, idle %d, textures %d, HDR %d)\n",
                 live.fps,live.vsync,live.effectsOff,live.idle,live.textureSkip,live.hdr);
}
// The saved BGM, sound effect and voice volumes. AudioManager.Awake applies
// them through Unity's AudioMixer before the mixer takes changes, so the game
// started at the standard levels while Settings showed the saved ones. On
// Android every OnApplicationPause applies them again (WindowSystemRoot), and
// a phone pauses and resumes often; this player never pauses until it closes.
// Apply them again as Settings' Confirm does: a couple of frames after the
// AudioManager exists, long before the title music, then at a few later
// points in case the mixer was still loading, the last once the title screen
// is up. Each pass sets the same levels, so a repeat changes nothing.
static void applySavedVolume(){
    using Clock=std::chrono::steady_clock;
    static int passes=0;
    static int frames=0;
    static Clock::time_point seen{};
    if(passes>=5)return;
    static P manager=desktop_skip::type("Dark.Audio","AudioManager");
    static P field=[]{
        P parent=manager?il2cpp_class_get_parent(manager):nullptr;  // MonoBehaviourSingleton<AudioManager>
        return parent?il2cpp_class_get_field_from_name(parent,"_instance"):P{};
    }();
    if(!field){passes=5;return;}
    P instance=nullptr;
    invoke("il2cpp_field_static_get_value",field,&instance);
    if(!instance)return;  // not created yet: look again next frame
    const auto now=Clock::now();
    if(seen==Clock::time_point{})seen=now;
    ++frames;
    const bool title=titleStarted.time_since_epoch().count() && now>=titleStarted+std::chrono::milliseconds(500);
    const bool due[]={frames>=3,frames>=15,now>=seen+std::chrono::seconds(1),now>=seen+std::chrono::seconds(3),title};
    if(!due[passes])return;
    ++passes;
    // The BGM level the mixer has, before and after, for the player's logs.
    static P mixerField=manager?il2cpp_class_get_field_from_name(manager,"_audioMixerManager"):nullptr;
    P mixer=nullptr;
    if(mixerField)std::memcpy(&mixer,static_cast<char *>(instance)+il2cpp_field_get_offset(mixerField),sizeof(mixer));
    auto bgm=[&]{
        float level=-1;
        if(mixer)desktop_skip::value(desktop_skip::get(mixer,"get_BgmVolumeUserSettings"),level);
        return level;
    };
    const float before=bgm();
    const bool applied=desktop_skip::call(manager,instance,"ApplyVolumeSettings",{});
    std::fprintf(stderr,"Audio: saved volume settings %s, pass %d, %lld ms after the AudioManager (BGM mixer level %.2f -> %.2f)\n",
                 applied?"applied":"could not be applied",passes,
                 static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(now-seen).count()),before,bgm());
}
// A zero target leaves the normal desktop frame limiter in control.
static int desktopIdleTarget(int fps,int &interval,bool shortcut){
    if(!live_display::current().idle || fps<=30 || !interval || !titleStarted.time_since_epoch().count())return 0;
    // Bunker keeps battles at full speed. Resolve the same live battle fields
    // as its mobile render_pace module, against the original class metadata.
    struct Battle {P instance;size_t context,game;};
    static const auto battle=[]()->Battle{
        auto assembly=il2cpp_domain_assembly_open(il2cpp_domain_get(),"Assembly-CSharp");
        if(!assembly)return {};
        P image=il2cpp_assembly_get_image(assembly);
        auto find=[&](const char *ns,const char *type,const char *name){
            P klass=il2cpp_class_from_name(image,ns,type);
            return klass?il2cpp_class_get_field_from_name(klass,name):nullptr;
        };
        P counter=il2cpp_class_from_name(image,"Dark.Game.TurnBattle","TurnbaseFrameCounterController");
        if(!counter)return {};
        il2cpp_runtime_class_init(counter);
        P field=il2cpp_class_get_field_from_name(counter,"_instance");
        P context=find("Adam.Framework.GameKit.TurnBattle","BattleComponent","_battleContext");
        P game=find("Adam.Framework.GameKit.TurnBattle","BattleContext","_game");
        return field && context && game?Battle{field,il2cpp_field_get_offset(context),il2cpp_field_get_offset(game)}:Battle{};
    }();
    if(!battle.instance)return 0;
    static auto touch=reinterpret_cast<bool(*)()>(GetProcAddress(GetModuleHandleW(L"EngineCalls.dll"),"DesktopTouchActive"));
    static auto apply=reinterpret_cast<void(*)(int)>(GetProcAddress(GetModuleHandleW(L"GuestRuntime.dll"),"NativeSetRenderInterval"));
    static auto delta=reinterpret_cast<float(*)()>(registry.at("UnityEngine.Time::get_unscaledDeltaTime"));
    if(!touch || !apply)return 0;
    P counter=nullptr,context=nullptr,game=nullptr;
    invoke("il2cpp_field_static_get_value",battle.instance,&counter);
    if(counter)std::memcpy(&context,static_cast<char *>(counter)+battle.context,sizeof(context));
    if(context)std::memcpy(&game,static_cast<char *>(context)+battle.game,sizeof(game));
    // Story fights can run without the mobile frame counter's _game. The
    // desktop battle HUD also tracks the live BattleContext across waves.
    const bool inBattle=std::exchange(battleHudUpdated,false) || game || battle_mods_context();
    static RenderPace pace{};
    // Repair the game's old 30 Hz preset (NativeRenderInterval leaves it to
    // this). Never publish the desktop idle divisor to OnDemandRendering:
    // Unity decides whether to run cameras before it queries the interval
    // again for later rendering stages.
    const int gameInterval=render_pace_decide(&pace,fps,interval,delta(),shortcut || touch(),inBattle,0,0,0);
    if(gameInterval!=interval)apply(gameInterval);
    interval=gameInterval;
    // Pace whole frames. A slow update uses up its share of the 30 Hz period
    // automatically, without skipping another N updates at the selected fps.
    // A game preset that already draws at 30 Hz or slower needs no extra cap.
    if(pace.idle<RENDER_PACE_IDLE_SECONDS || interval>(fps-1)/30)return 0;
    return 30*interval;
}
#endif
static double mainThreadMilliseconds(){
    FILETIME created{},ended{},kernel{},user{};
    if(!GetThreadTimes(GetCurrentThread(),&created,&ended,&kernel,&user))return 0;
    ULARGE_INTEGER k{},u{};
    k.LowPart=kernel.dwLowDateTime;k.HighPart=kernel.dwHighDateTime;
    u.LowPart=user.dwLowDateTime;u.HighPart=user.dwHighDateTime;
    return (k.QuadPart+u.QuadPart)/10000.0;
}
// Apply the prepared installation's measured preference only in the loaded
// 3D field. Restore the calling thread's prior mask when it leaves the field.
static void applyFieldAffinity(unsigned state,FILE *log){
    static const int cpu=[]{
        const char *value=std::getenv("REINCOMP_NATIVE_MAIN_CPU");
        if(!value || !*value)return -1;
        char *end=nullptr;long parsed=std::strtol(value,&end,10);
        return end && !*end && parsed>=0 && parsed<64?int(parsed):-1;
    }();
    static DWORD_PTR previous=0;
    static bool unavailable=false;
    if(cpu<0 || unavailable)return;
    const bool field=(state&13)==13;
    if(field && !previous){
        GROUP_AFFINITY allowed{};
        const DWORD_PTR desired=DWORD_PTR(1)<<cpu;
        if(GetThreadGroupAffinity(GetCurrentThread(),&allowed) && allowed.Group==0 && (allowed.Mask&desired))
            previous=SetThreadAffinityMask(GetCurrentThread(),desired);
        if(!previous)unavailable=true;
        if(log)std::fprintf(log,"3D main thread logical CPU %d applied=%d\n",cpu,bool(previous));
    }else if(!field && previous){
        if(SetThreadAffinityMask(GetCurrentThread(),previous))previous=0;
    }
}
// The default scene draws the out-of-game menus through the scene camera.
static bool menuScene = false;
static void observePlayerFrame(){
#ifdef FREE_CAM_HAS_FOLLOW
    free_cam_begin_frame();
#endif
    using Clock=std::chrono::steady_clock;
    static const auto frame=reinterpret_cast<int(*)()>(registry.at("UnityEngine.Time::get_frameCount"));
    static const auto width=reinterpret_cast<int(*)()>(registry.at("UnityEngine.Screen::get_width"));
    static const auto height=reinterpret_cast<int(*)()>(registry.at("UnityEngine.Screen::get_height"));
    static const auto level=reinterpret_cast<int(*)()>(registry.at("UnityEngine.QualitySettings::GetQualityLevel"));
    static const auto target=reinterpret_cast<int(*)()>(registry.at("UnityEngine.Application::get_targetFrameRate"));
    static const auto setTarget=reinterpret_cast<void(*)(int)>(registry.at("UnityEngine.Application::set_targetFrameRate"));
    static const auto setSize=reinterpret_cast<void(*)(int,int,int,int)>(registry.at("UnityEngine.Screen::SetResolution"));
    static const auto setVsync=reinterpret_cast<void(*)(int)>(registry.at("UnityEngine.QualitySettings::set_vSyncCount"));
    static const auto vsync=reinterpret_cast<int(*)()>(registry.at("UnityEngine.QualitySettings::get_vSyncCount"));
    static const auto fullScreenMode=reinterpret_cast<int(*)()>(registry.at("UnityEngine.Screen::get_fullScreenMode"));
    static const bool borderless=GetEnvironmentVariableW(L"REINCOMP_NATIVE_FULLSCREEN",nullptr,0)!=0;
    static const bool interactive=GetEnvironmentVariableW(L"REINCOMP_INTERACTIVE_WINDOW",nullptr,0)!=0;
    static auto actor=reinterpret_cast<unsigned(*)()>(GetProcAddress(GetModuleHandleW(L"GuestRuntime.dll"),"NativeActorConditions"));
    static auto applyInterval=reinterpret_cast<int(*)(int)>(GetProcAddress(GetModuleHandleW(L"GuestRuntime.dll"),"NativeRenderInterval"));
    static const auto scene=reinterpret_cast<void(*)(int *)>(registry.at("UnityEngine.SceneManagement.SceneManager::GetActiveScene_Injected"));
    static const auto sceneName=reinterpret_cast<P(*)(int)>(registry.at("UnityEngine.SceneManagement.Scene::GetNameInternal"));
    static const auto screenshot=reinterpret_cast<void(*)(P,int,int)>(registry.at("UnityEngine.ScreenCapture::CaptureScreenshot"));
    static FILE *log=std::fopen("frame-state.log","w");
    static frame_times::Log frameTimes;
    static const bool capture=GetEnvironmentVariableW(L"REINCOMP_NATIVE_CAPTURE",nullptr,0)!=0;
    static const bool inspect=GetEnvironmentVariableW(L"REINCOMP_TEST_TITLE_MOVIE",nullptr,0)!=0;
    static const bool titleDetails=GetEnvironmentVariableW(L"REINCOMP_NATIVE_INSPECT_TITLE",nullptr,0)!=0;
    static const bool checkpoint=GetEnvironmentVariableW(L"REINCOMP_NATIVE_CHECKPOINT",nullptr,0)!=0;
    // Display's settings as they are now: the start's, or the last save's (live-display.h).
    const auto live=live_display::current();
    const int requestedRate=live.fps;
    static auto start=Clock::now(),previous=start,window=start;
    static int lastFrame=-1,lastScene=-1,captures=0;
    static unsigned inspections=0;
    static bool titleInspected=false;
    static bool detailWritten=false;
    static std::vector<double> intervals;
    static double windowCpu=mainThreadMilliseconds();
    static unsigned foreground=0,focusSamples=0;
    auto id=frame();
    if(lastFrame==id)return;
    // Before the frame reads its input. Set below with V-Sync.
    static double heldLimit=0;
    static desktop_pacing::Limit limit;
    desktop_pacing::hold(limit,heldLimit,[](double ms){
        static const HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,2,TIMER_ALL_ACCESS); // CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
        LARGE_INTEGER relative;relative.QuadPart=-static_cast<LONGLONG>(ms*10000.);
        if(timer && SetWaitableTimer(timer,&relative,0,nullptr,nullptr,FALSE))WaitForSingleObject(timer,INFINITE);
        else if(ms>2)Sleep(static_cast<DWORD>(ms-1));
    });
    static const bool traceActors=std::getenv("REINCOMP_TRACE_DESKTOP_INPUT")!=nullptr;
    if(traceActors)finishActorTraceFrame(id);
#ifdef REINCOMP_BUNKER_MODULES
    pollBunkerTitle();
    pollNoticeDots();
    applyBunkerEffects();
    applyLiveDisplay(live);
    if(titleStarted.time_since_epoch().count())frameStats();
#endif
    applySavedVolume();
    player_window::install();
    static uint32_t liveSeen=live.pack();
    const bool liveChanged=liveSeen!=live.pack();
    liveSeen=live.pack();
    if(const auto size=player_window::pendingResolution.exchange(0,std::memory_order_acq_rel)){
        if(width()!=int(size>>16) || height()!=int(size&0xffff))
            setSize(int(size>>16),int(size&0xffff),fullScreenMode(),0);
    }
    game_pages::frame(width(),height());
    static auto desktopInput=reinterpret_cast<void(*)()>(GetProcAddress(GetModuleHandleW(L"EngineCalls.dll"),"AdvanceDesktopInput"));
    if(desktopInput)desktopInput();
    static auto skipPressed=reinterpret_cast<bool(*)()>(GetProcAddress(GetModuleHandleW(L"EngineCalls.dll"),"ConsumeDesktopSkip"));
    const bool skip=skipPressed && skipPressed();
    if(skip)desktop_skip::press(desktop_skip::Action::Skip,width(),height());
    static auto autoRunPressed=reinterpret_cast<bool(*)()>(GetProcAddress(GetModuleHandleW(L"EngineCalls.dll"),"ConsumeDesktopAutoRun"));
    const bool autoRun=autoRunPressed && autoRunPressed();
    if(autoRun)desktop_skip::press(desktop_skip::Action::AutoRun,width(),height());
#ifdef REINCOMP_BUNKER_MODULES
    desktop_pacing::rate=requestedRate;
    desktop_pacing::controller(desktopPadFrame,log);
    battle_hud::render();
    static const ReincompSceneHost sceneHost{bunkerApi, [](const char *name) -> void * {
        if (!name) return nullptr;
        auto it = registry.find(name);
        return it == registry.end() ? nullptr : it->second;
    }, bunkerLog};
    external_scenes::frame(sceneHost);
    reincomp::game::fieldCovered=desktop_focus::fieldPaused;
    reincomp::game::desktopFrame(sceneHost,[]{
        PadState state{};
        bunker_pad_state(&state);
        return modStories.opened || state.screen!=PAD_SCREEN_FIELD || state.popover ||
               reincomp::field::desktop::runner.pending.load()!=0;
    });
    modStories.render(bunkerApi,bunkerLog);
    desktopVoiceFrame();
#endif
    if(frame_cpu::enabled)frame_cpu::begin(id);
    int renderInterval=checkpoint && applyInterval ? applyInterval(requestedRate) : 0;
    static auto reduced=reinterpret_cast<bool(*)()>(GetProcAddress(GetModuleHandleW(L"GuestRuntime.dll"),"NativeReducedGraphics"));
    static const load_gc::Api gc{il2cpp_gc_is_disabled,il2cpp_gc_is_incremental,
        il2cpp_gc_get_used_size,il2cpp_gc_get_heap_size,il2cpp_gc_collect};
    load_gc::policy.frame(checkpoint?requestedRate:0,reduced,gc);
    int idleTarget=0;
#ifdef REINCOMP_BUNKER_MODULES
    idleTarget=desktopIdleTarget(requestedRate,renderInterval,skip || autoRun);
#endif
    if(routeTitleHandle){
        static auto ready=reinterpret_cast<bool(*)()>(GetProcAddress(GetModuleHandleW(L"GuestRuntime.dll"),"NativeTitleReady"));
        if(ready&&ready()){
            auto title=reinterpret_cast<P>(invoke("il2cpp_gchandle_get_target",routeTitleHandle));
            if(title){
                auto type=reinterpret_cast<P>(invoke("il2cpp_object_get_class",title));
                auto tap=il2cpp_class_get_method_from_name(type,"OnTapTitle",0);
                P error=nullptr;
                if(tap)invoke("il2cpp_runtime_invoke",tap,title,nullptr,&error);
                if(log){std::fprintf(log,"Checkpoint title tap delivered=%d exception=%d\n",!!tap,!!error);std::fflush(log);}
            }
            invoke("il2cpp_gchandle_free",routeTitleHandle);
            routeTitleHandle=0;
        }
    }
    if(checkpoint && (lastFrame<0 || id%120==0)){
        const int desiredMode=(!interactive && borderless)?1:3;
        if(!interactive || (lastFrame<0 && player_window::launcherWindow())){
            const char *w=std::getenv("REINCOMP_WINDOW_WIDTH"),*h=std::getenv("REINCOMP_WINDOW_HEIGHT");
            RECT client{};
            const auto parent=player_window::launcherWindow();
            const bool embedded=parent && GetClientRect(parent,&client) && client.right>0 && client.bottom>0;
            const int desiredW=embedded?client.right:(interactive && w?std::atoi(w):3840);
            const int desiredH=embedded?client.bottom:(interactive && h?std::atoi(h):2160);
            if(width()!=desiredW || height()!=desiredH || (lastFrame<0 && fullScreenMode()!=desiredMode))
                setSize(desiredW,desiredH,desiredMode,0);
        }
    }
    static int previousIdleTarget=0;
    if(checkpoint && (idleTarget || idleTarget!=previousIdleTarget || liveChanged || lastFrame<0 || id%120==0)){
        int desired=idleTarget?idleTarget:requestedRate;
        if(!idleTarget && renderInterval==1 && desired>120 && desired<165 && actor && (actor()&13)==13 &&
           live_display::pacedRate(live)){
            // The render-thread pacer provides the requested rate only in
            // foreground play. Keep Unity's own cap when that pacer is idle.
            DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);
            if(pid==GetCurrentProcessId())desired=165;
        }
        if(desired && target()!=desired)setTarget(desired);
        static const auto desktop=[]()->desktop_pacing::Resolution {
            auto it=registry.find("UnityEngine.Screen::get_currentResolution_Injected");
            return it==registry.end()?nullptr:reinterpret_cast<desktop_pacing::Resolution>(it->second);
        }();
        const int sync=idleTarget?0:desktop_pacing::sync(desired,desktop,live.vsync);
        if(desired && vsync()!=sync)setVsync(sync);
        heldLimit=idleTarget?0:desktop_pacing::ownLimit(requestedRate,desktop_pacing::refreshRate(desktop),live.vsync);
    }
    if(idleTarget!=previousIdleTarget && log){
        std::fprintf(log,"Idle pacing frame=%d idleTarget=%d targetFps=%d renderInterval=%d\n",
                     id,idleTarget,target(),renderInterval);
        std::fflush(log);
    }
    previousIdleTarget=idleTarget;
    auto now=Clock::now();
    int handle=-1;
    scene(&handle);
    static bool world=false;
    if(lastScene!=handle){
        auto name=sceneName(handle);
        auto size=static_cast<int>(name?invoke("il2cpp_string_length",name):0);
        auto chars=name?reinterpret_cast<const wchar_t *>(invoke("il2cpp_string_chars",name)):nullptr;
        menuScene=chars && size==7 && !std::wmemcmp(chars,L"default",7);
        world=scene_shadows::isWorld(chars,size);
        if(log){std::fprintf(log,"Frame %d active scene %d %.*ls\n",id,handle,size,chars?chars:L"");std::fflush(log);}
        frameTimes.enterScene(handle,chars,size);
        intervals.clear();
        window=now;
        windowCpu=mainThreadMilliseconds();
        foreground=focusSamples=0;
    }else if(lastFrame>=0){
        intervals.push_back(std::chrono::duration<double,std::milli>(now-previous).count());
        frameTimes.frame(id,intervals.back(),std::chrono::duration<double,std::milli>(now-start).count(),target());
    }
    lastFrame=id;lastScene=handle;previous=now;
    auto lighting=player_window::shadows();
    lighting.colors=hdr::sceneColors();
    scene_shadows::update(lighting,handle,world,[](const char *name) {
        auto it=registry.find(name);
        return it==registry.end()?nullptr:it->second;
    });
    if(id%32==0){
        DWORD front=0;
        GetWindowThreadProcessId(GetForegroundWindow(),&front);
        ++focusSamples;
        if(front==GetCurrentProcessId())++foreground;
    }
    if(titleDetails&&!detailWritten&&titleStarted!=Clock::time_point{}&&now-titleStarted>=std::chrono::milliseconds(900)){
        detailWritten=true;
        inspectPlayerScene();
    }
    if(capture&&!titleInspected&&titleStarted!=Clock::time_point{}&&now-titleStarted>=std::chrono::seconds(8)){
        titleInspected=true;
        wchar_t exe[32768]{};
        GetModuleFileNameW(nullptr,exe,32768);
        std::wstring path=exe;
        path=path.substr(0,path.find_last_of(L"\\/")+1)+L"title-visible.png";
        screenshot(reinterpret_cast<P>(invoke("il2cpp_string_new_utf16",path.c_str(),path.size())),1,1);
        if(inspect)inspectPlayerScene();
    }
    if(inspect&&inspections<4&&now-start>=std::chrono::seconds(8+12*inspections)){
        ++inspections;
        inspectPlayerScene();
    }
    if(capture&&captures<4&&now-start>=std::chrono::seconds(5+12*captures)){
        wchar_t exe[32768]{};
        GetModuleFileNameW(nullptr,exe,32768);
        std::wstring path=exe;
        path=path.substr(0,path.find_last_of(L"\\/")+1)+L"player-frame-"+std::to_wstring(++captures)+L".png";
        auto managed=reinterpret_cast<P>(invoke("il2cpp_string_new_utf16",path.c_str(),path.size()));
        screenshot(managed,1,1);
    }
    desktop_automation::tick();
    static const bool navigate=std::getenv("REINCOMP_OPEN_SCREEN")!=nullptr;
    if(navigate)openRequestedScreen(actor?actor():0,id,log);
    if(now-window<std::chrono::seconds(5) || intervals.empty())return;
    static auto serviceBattleCleanup=reinterpret_cast<void(*)()>(
        GetProcAddress(GetModuleHandleW(L"GuestRuntime.dll"),"ServiceBattleCleanup"));
    if(serviceBattleCleanup)serviceBattleCleanup();
    const auto state=actor?actor():0;
    applyFieldAffinity(state,log);
    static const bool pointerTrial=std::getenv("REINCOMP_COMPARE_MENU_POINTER")!=nullptr;
    if(pointerTrial && requestedScreenVisible){
        static unsigned windowIndex=0;
        static bool sparse=false;
        static auto compare=reinterpret_cast<void(*)(bool,uint64_t *)>(GetProcAddress(GetModuleHandleW(L"EngineCalls.dll"),"CompareMenuPointer"));
        uint64_t counts[2]{};
        bool next=(windowIndex++/3)%2!=0;
        if(compare)compare(next,counts);
        if(log)std::fprintf(log,"Menu pointer idleFilter=%d checked=%llu suppressed=%llu\n",sparse,
                (unsigned long long)counts[0],(unsigned long long)counts[1]);
        sparse=next;
    }
    if(routeAutoHandle && !autoDelivered && (state&13)==13){
        auto button=reinterpret_cast<P>(invoke("il2cpp_gchandle_get_target",routeAutoHandle));
        P error=nullptr, tap=nullptr;
        if(button){
            auto klass=reinterpret_cast<P>(invoke("il2cpp_object_get_class",button));
            tap=il2cpp_class_get_method_from_name(klass,"OnTapAutoRunButton",0);
            if(tap)invoke("il2cpp_runtime_invoke",tap,button,nullptr,&error);
        }
        autoDelivered=tap && !error;
        if(log)std::fprintf(log,"Checkpoint Auto button frame=%d delivered=%d exception=%d\n",id,autoDelivered,!!error);
        invoke("il2cpp_gchandle_free",routeAutoHandle);
        routeAutoHandle=0;
    }
    static const bool traceInput=std::getenv("REINCOMP_TRACE_DESKTOP_INPUT")!=nullptr;
    if((autoDelivered || traceInput) && (state&13)==13 && log){
        static auto mainCamera=reinterpret_cast<P(*)()>(registry.at("UnityEngine.Camera::get_main"));
        static auto transform=reinterpret_cast<P(*)(P)>(registry.at("UnityEngine.Component::get_transform"));
        static auto position=reinterpret_cast<void(*)(P,float *)>(registry.at("UnityEngine.Transform::get_position_Injected"));
        if(auto camera=mainCamera()){
            if(auto pose=transform(camera)){
                float xyz[3]{};position(pose,xyz);
                std::fprintf(log,"%s camera frame=%d position=%.4f,%.4f,%.4f\n",autoDelivered?"Auto":"Input",id,xyz[0],xyz[1],xyz[2]);
            }
        }
    }
    std::sort(intervals.begin(),intervals.end());
    if(log){
        auto n=intervals.size();
        auto mean=std::chrono::duration<double,std::milli>(now-window).count()/n;
        auto spent=mainThreadMilliseconds()-windowCpu;
        static unsigned lastCaptured=0;
        static auto firstPicturebook=Clock::time_point{};
        if((state&14)==14 && firstPicturebook==Clock::time_point{})firstPicturebook=now;
        const bool sceneVisible=(state&1) || (firstPicturebook!=Clock::time_point{} && now-firstPicturebook>=std::chrono::seconds(45));
        if(capture && sceneVisible && (state&12)==12 && (state&3)!=lastCaptured){
            wchar_t exe[32768]{};
            GetModuleFileNameW(nullptr,exe,32768);
            std::wstring path=exe;
            path=path.substr(0,path.find_last_of(L"\\/")+1)+(state&1?L"bridge-native.png":L"storybook-native.png");
            screenshot(reinterpret_cast<P>(invoke("il2cpp_string_new_utf16",path.c_str(),path.size())),1,1);
            lastCaptured=state&3;
        }
        LARGE_INTEGER counter,frequency;
        QueryPerformanceCounter(&counter);
        QueryPerformanceFrequency(&frequency);
        const double qpcMs=1000.0*counter.QuadPart/frequency.QuadPart;
        auto missed=intervals.end()-std::lower_bound(intervals.begin(),intervals.end(),8.3);
        const auto overEight=intervals.end()-std::upper_bound(intervals.begin(),intervals.end(),8.0);
        std::fprintf(log,"qpcMs=%.4f mode=%d frame=%d scene=%d size=%dx%d unityQuality=%d targetFps=%d actor=%s highest=%d loaded=%d renderInterval=%d intervals=%zu mean=%.3f p95=%.3f p99=%.3f max=%.3f ms mainCPU=%.3f ms/frame over8.3=%zu/%zu foreground=%u/%u over_8ms_budget=%zu/%zu\n",
            qpcMs,fullScreenMode(),id,handle,width(),height(),level(),target(),(state&1)?"3D":(state&2)?"2D":"none",bool(state&4),bool(state&8),renderInterval,n,mean,intervals[(95*n+99)/100-1],intervals[(99*n+99)/100-1],intervals.back(),spent/n,size_t(missed),n,foreground,focusSamples,size_t(overEight),n);
        frame_memory::record(log,id,qpcMs,invoke("il2cpp_gc_get_used_size"),invoke("il2cpp_gc_get_heap_size"));
        std::fflush(log);
    }
    intervals.clear();window=now;windowCpu=mainThreadMilliseconds();foreground=focusSamples=0;
}
