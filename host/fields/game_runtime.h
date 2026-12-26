#pragma once
#include "game_swap.h"
#include "../pad_layout.h"
#include <chrono>
#include <mutex>

namespace reincomp::game {
struct Runtime {
    static double steady() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    Actor actor;
    ActorSwap swap;
    double (*clock)()=steady;
    Program program;
    Menu menu;
    Layout layout;
    Controls controls;
    Package pack;
    field::Path source;
    std::filesystem::file_time_type stamp{};
    bool bound=false,failed=false;
    unsigned retry=0;
    bool active() const {return !pack.wasm.empty() && !failed;}
    // An RGH4 layout outlives its program: kept beside the package, so the menus
    // already follow it at the next start, before the field is walked.
    PadLayout kept{};
    field::Path keptIn;  // the loaded pack's folder
    double nextKeep=0;
    void restoreLayout() {
        keptIn=source;
        kept=PadLayout{};
        if(pack.abi==v4::version) try {
            const auto data=field::readFile(keptIn/"game-pad.bin",sizeof kept);
            PadLayout read;
            verify(data.size()==sizeof read);
            std::memcpy(&read,data.data(),sizeof read);
            validate(read);
            kept=read;
        } catch(const std::exception &) {}  // none yet, or not one of ours
        sharedPad().publish(kept,false);
    }
    void keepLayout(bool now) {
        if(failed || pack.abi!=v4::version || program.first || !std::memcmp(&program.layout,&kept,sizeof kept))return;
        if(!now && clock()<nextKeep)return;
        nextKeep=clock()+1;
        kept=program.layout;
        const auto partial=keptIn/"game-pad.tmp";
        std::ofstream file(partial,std::ios::binary|std::ios::trunc);
        file.write(reinterpret_cast<const char *>(&kept),sizeof kept);
        file.close();
        std::error_code ec;
        if(file)std::filesystem::rename(partial,keptIn/"game-pad.bin",ec);
    }

    void release() {
        keepLayout(true);
        sharedPad().stop();
        actor.clear();
        layout.clear();
        menu.clear();
        program={};
    }
    // The caller enters on the Unity thread. Only poll metadata periodically.
    // A broken program stays disabled until its file is replaced or removed.
    bool refresh(const field::Path &dir,const ReincompSceneHost &h) {
        // A swap left behind by a removed program still needs its late actor
        // switched off, with or without a program.
        if(bound && swap.phase==ActorSwap::Phase::Settling) {
            Bindings guard(h,actor.u);
            unsigned now=0;actor.calm(now);
            try {swap.settle(clock(),now);} catch(const std::exception &) {swap.finish(swap.result);}
        }
        if(retry && dir==source) {--retry;return active();}
        retry=29;
        std::error_code ec;
        auto file=dir/"game-v1.bin";
        auto time=dir.empty()?std::filesystem::file_time_type{}:std::filesystem::last_write_time(file,ec);
        if(dir.empty() || ec)time={};
        if(source==dir && stamp==time)return active();
        source=dir;stamp=time;
        try {
            if(bound) {
                Bindings guard(h,actor.u);
                try {swap.abandon(clock());} catch(const std::exception &) {swap.finish(SwapState::Failed);}
                release();
                actor.forget();
            }
            pack={};failed=false;program={};
            sharedPad().publish(PadLayout{},false);
            if(time==std::filesystem::file_time_type{})return false;
            pack=Package::decode(field::readFile(file,512*1024+maxImageTotal+32768+maxClipBundle));
            if(!bound) {
                verify(h.api && h.engine && actor.bind(h),"No compatible main-game bindings");
                layout.bind(actor.u);
                swap.bind(actor.u,h);
                bound=true;
            }
            restoreLayout();
        } catch(const std::exception &e) {
            failed=true;
            if(h.log)h.log(e.what());
        }
        return active();
    }

    void frame(const ReincompSceneHost &h,bool blocked) {
        if(!active())return;
        Bindings guard(h,actor.u);
        try {
            if(swap.busy()) try {
                unsigned now=0;
                bool calm=actor.calm(now) && !blocked;
                swap.step(clock(),calm,now);
            } catch(const std::exception &e) {
                if(h.log)h.log(e.what());
                swap.finish(SwapState::Failed);
            }
            Input sample{};
            P controller=nullptr,model=nullptr;
            if(blocked || controls.inactive || controls.width<=0 || controls.height<=0 ||
               !actor.observe(sample,controller,model) || (!pack.actor.empty() && pack.actor!=sample.actor)) {
                release();
                return;
            }
            if(actor.controller!=controller || actor.model!=model || actor.sceneId!=sample.scene) {
                release();
                actor.attach(controller,model,sample.scene);
                // Load the pack's clip bundle with the scene rather than on
                // the first press. It stays loaded until the package changes.
                actor.openBundle(pack);
                program.open(pack);
            }
            if(layout.ready)sample.capabilities|=HudLayout;
            sample.animation=actor.animation;sample.costume=actor.costume;
            sample.unavailable=actor.unavailable|menu.unavailable;
            swap.report(sample);
            controls.sample(sample,program);
            const bool lays=pack.abi==v4::version;
            bool over=false;
            if(lays) {
                const auto layout=sharedPad().load();
                std::memcpy(sample.store,layout.store,sizeof sample.store);
                const auto covered=fieldCovered.load();
                over=covered && covered();
                sample.covered=over;
            }
            const auto before=program.last;
            const auto &out=program.tick(sample,pack);
            if(lays) {
                sharedPad().publish(program.layout,!over);
                keepLayout(false);
            }
            actor.apply(out,before,sample,pack);
            layout.apply(out);
            if(out.swap && out.swap!=before.swap)swap.request(out.swap,sample.scene,clock());
            menu.show(out,scale(controls.width,controls.height),pack,sample.capabilities&Image);
        } catch(const std::exception &e) {
            failed=true;
            if(h.log)h.log(e.what());
            // A broken program takes no buttons from the player.
            sharedPad().publish(PadLayout{},false);
            field::unity.failed=false;
            try {swap.abandon(clock());} catch(const std::exception &) {swap.finish(SwapState::Failed);}
            try {release();actor.forget();} catch(const std::exception &) {if(h.log)h.log("Game hook cleanup failed");}
        }
    }
};

inline Runtime &runtime() {
    static Runtime r;
    return r;
}

#ifndef REINCOMP_HANDHELD_SCENE
template<class Keys> inline bool input(const Keys &keys) {
    auto &r=runtime();
    r.controls={keys.width,keys.height,keys.gameButtons,keys.dt,keys.x,keys.y,keys.inactive,keys.pointerHeld || keys.click};
    r.controls.pad={keys.pad,keys.padLX,keys.padLY,keys.padRX,keys.padRY,keys.padLT,keys.padRT,keys.padDead};
    if(!r.active() || keys.inactive || !r.controls.touch)return false;
    float factor=scale(keys.width,keys.height);
    return r.program.hit((keys.x-keys.width*.5f)/factor,(keys.y-keys.height*.5f)/factor)!=0;
}
// Reading pad state keeps Unity scene polling alive for two seconds. Ask
// for it only when an installed program actually needs to run.
template<class Blocked> inline void desktopFrame(const ReincompSceneHost &h,Blocked blocked) {
    auto &r=runtime();
    static const auto directory=[]()->field::Path{
#ifdef _WIN32
        auto base=_wgetenv(L"REINCOMP_PLAYER_DATA");
        constexpr auto leaf="server";
#else
        auto base=std::getenv("REINCOMP_PLAYER_DATA");
        constexpr auto leaf="save";
#endif
        if(!base || !*base)return {};
        auto dir=field::Path(base)/leaf;
        if(std::getenv("REINCOMP_PLAY_REMOTE"))return dir/"shared-mods";
        return std::getenv("REINCOMP_LOCAL_STORIES")?dir:field::Path{};
    }();
    if(!directory.empty() && r.refresh(directory,h))r.frame(h,blocked());
}
#else
// The platform UI thread publishes a logical controller snapshot. No Unity
// objects or interpreter state cross this boundary.
inline std::atomic<uint32_t> mobileHeld{0};
extern "C" void rein_game_buttons(unsigned buttons) {
    unsigned keys=0;
    for(auto [bit,key]:std::array<std::pair<unsigned,Button>,19>{{
        {13,A},{3,B},{1,X},{2,Y},{4,LB},{5,RB},{8,LS},{9,RS},{11,Up},{12,Right},{14,Left},{15,Down},
        {16,Up},{18,Down},{17,Left},{19,Right},{10,Start},{22,View},{23,TouchpadClick}}})
        if(buttons & (1u<<bit))keys|=key;
    mobileHeld.store(keys);
}
// Applies a program's layout to the buttons of one frame, on Bunker's controller
// scope. Bits 1 to 15 of held are Bunker's buttons, 22 its own button and 23 the
// touchpad click; jobs gets the same bits back, moved to their jobs, with every
// other bit as it was. sticks: the PadStick bits to leave alone. Returns 1 when
// the layout applied, so that Bunker's own bindings must not.
extern "C" int rein_game_map(int screen,unsigned held,unsigned *jobs,unsigned *sticks) {
    static PadRemap remap;
    constexpr unsigned view=1u<<22, click=1u<<23, buttons=0xfffeu|view|click;
    const auto now=sharedPad().now(screen);
    float values[padButtonCount]{};
    for(unsigned i=1;i<=PadDown;i++)values[i]=held>>i&1;
    values[PadView]=held>>22&1;
    values[PadClick]=held>>23&1;
    const bool mapped=remap.apply(now,values);
    unsigned out=held&~buttons;
    for(unsigned i=1;i<=PadDown;i++)if(values[i]>0)out|=1u<<i;
    if(values[PadView]>0)out|=view;
    if(!mapped && values[PadClick]>0)out|=click;
    *jobs=out;
    *sticks=now.sticks;
    return mapped;
}
// The connected controller's sticks and triggers, as in PadFrame. The platform
// UI thread sends them while the field has the controller, and connected=0 once
// when it does not. A lock keeps the six values from one moment.
struct MobilePad {
    std::mutex lock;
    PadFrame frame{};
    void store(const PadFrame &next) {std::lock_guard<std::mutex> hold(lock);frame=next;}
    PadFrame load() {std::lock_guard<std::mutex> hold(lock);return frame;}
};
inline MobilePad &mobilePad() {static MobilePad pad;return pad;}
extern "C" void rein_game_pad(int connected,float lx,float ly,float rx,float ry,float lt,float rt,float dead) {
    mobilePad().store(connected?PadFrame{true,lx,ly,rx,ry,lt,rt,dead}:PadFrame{});
}
#endif
} // namespace reincomp::game
