#include "../../game/guest.h"
// 3.7.1 story and menu hooks. The roulette and Guerrilla hooks follow
// Bunker's display_patch.c and guerrilla_unlock.c.
// Shared by both players. The includer supplies what differs: threads->Run
// (a call into the game), modules->Symbol(handle, name) (an IL2CPP export),
// owner and GetCurrentThreadId (Unity's main thread), GetTickCount64 (a
// millisecond clock) and field_metadata::read; the Linux player's layer is
// build/linux_player/bunker_events.cpp, and off Windows also
// showBunkerRoulette(object, method).
#include "unity-object.h"

namespace bunker_events {
#ifndef REINCOMP_JP
extern "C" Memory *sub_83291fb4(State &,addr_t,Memory *);
#endif
extern "C" Memory *GAME_SUB(82b01eb0)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(830ce360)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(8281dbe0)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(827c6f24)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(827c5cb8)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(827c5d48)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(827c5d6c)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(82b229ec)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(8281ef90)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(8281efb4)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(82788d88)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(82821fcc)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(840fce24)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(8532e408)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(835bc388)(State &,addr_t,Memory *);

template<class Awaiter=int32_t>
static Memory *completeQueuedTask(State &s,Memory *memory,addr_t task,addr_t awaiter){
    const int32_t completed=-2;
    const Awaiter emptyAwaiter{};
    recomp::WriteGuestMemory(awaiter,&emptyAwaiter,sizeof(emptyAwaiter));
    recomp::WriteGuestMemory(task,&completed,sizeof(completed));
    s.gpr.x0.qword=task+8; // AsyncUniTaskMethodBuilder.SetResult()
    s.gpr.x1.qword=0;
    return GAME_SUB(840fce24)(s,GAME_PC(840fce24),memory);
}

static Memory *resumePicturebookForceIdle(State &s,addr_t pc,Memory *memory){
    using field_metadata::read;
    // The queued Action invokes the runner, which tail-calls MoveNext with
    // its embedded state machine just past the two-pointer object header.
    const auto runner=s.gpr.x0.qword;
    const auto task=runner?runner+0x10:0;
    const auto state=task?read<int32_t>(task):-1;
    if(state==0 || state==1){ // Resuming from one of ForceIdleAsync's two yields.
        const auto player=read<addr_t>(task+0x20);
        const auto timeline=player?read<addr_t>(player+0x28):0;
        const auto director=timeline && read<uint8_t>(timeline+0x60)?read<addr_t>(timeline+0x48):0;
        if(director && !nativeUnityObjectAlive(reinterpret_cast<const void *>(director))){
            // The scene unloaded while this task was queued. Finish exactly as
            // its cancellation branch does, before reading time or idling the actor.
            return completeQueuedTask(s,memory,task,task+0x38);
        }
    }
    return GAME_SUB(8281dbe0)(s,pc,memory);
}

static Memory *resumeBattleEventSequence(State &s,addr_t pc,Memory *memory){
    using field_metadata::read;
    const auto runner=s.gpr.x0.qword;
    const auto task=runner?runner+0x10:0;
    if(task && read<int32_t>(task)==0){
        // PlayStartAsync yielded before manually updating the battle HUD state
        // machine. A quest retry can destroy it before the continuation runs.
        const auto controller=read<addr_t>(task+0x18);
        const auto machine=controller?read<void *>(controller+0x18):nullptr;
        if(machine && !nativeUnityObjectAlive(machine))
            return completeQueuedTask(s,memory,task,task+0x28);
    }
    return GAME_SUB(82821fcc)(s,pc,memory);
}

static bool randomAnimatorUnloaded(addr_t task){
    using field_metadata::read;
    const auto player=read<addr_t>(task+0x18);
    const auto animator=player?read<addr_t>(player+0x40):0;
    return animator && !nativeUnityObjectAlive(reinterpret_cast<const void *>(animator));
}

static Memory *resumeWaitTap(State &s,addr_t pc,Memory *memory){
    using field_metadata::read;
    const auto runner=s.gpr.x0.qword;
    const auto task=runner?runner+0x10:0;
    if(task && read<int32_t>(task)==0){
        // WaitTapAsync yields a frame before showing the tap prompt. Its
        // CanvasGroup can be destroyed while the continuation is queued.
        const auto view=read<addr_t>(task+0x18);
        const auto animation=view?read<addr_t>(view+0x20):0;
        const auto canvas=animation?read<addr_t>(animation+0x18):0;
        if(canvas && !nativeUnityObjectAlive(reinterpret_cast<const void *>(canvas)))
            return completeQueuedTask(s,memory,task,task+0x30);
    }
    return GAME_SUB(827c6f24)(s,pc,memory);
}

static Memory *resumeVerticalTabEntry(State &s,addr_t pc,Memory *memory){
    using field_metadata::read;
    const auto runner=s.gpr.x0.qword;
    const auto task=runner?runner+0x10:0;
    if(task && read<int32_t>(task)==0){
        // VerticalTab.PlayIn yields between rows. Starting a quest can unload
        // the menu before the next frame's Transform.GetChild call.
        const auto tab=read<void *>(task+0x18);
        if(tab){
            const auto content=read<void *>(reinterpret_cast<addr_t>(tab)+0x40);
            if(!nativeUnityObjectAlive(tab) || (content && !nativeUnityObjectAlive(content)))
                return completeQueuedTask(s,memory,task,task+0x44);
        }
    }
    return GAME_SUB(827c5cb8)(s,pc,memory);
}

static bool worldMapNotificationUnloaded(addr_t task,bool startingHide){
    using field_metadata::read;
    const auto cell=read<addr_t>(task+0x18);
    if(!cell)return false;
    if(!nativeUnityObjectAlive(reinterpret_cast<const void *>(cell)))return true;
    const auto layout=read<void *>(cell+0x38);
    if(layout && !nativeUnityObjectAlive(layout))return true;
    const auto animator=startingHide?read<void *>(cell+0x30):nullptr;
    return animator && !nativeUnityObjectAlive(animator);
}
static Memory *resumeWorldMapNotificationHide(State &s,addr_t pc,Memory *memory){
    const auto runner=s.gpr.x0.qword;
    const auto task=runner?runner+0x10:0;
    const auto phase=task?field_metadata::read<int32_t>(task):-1;
    // HideAsync yields during its delay and while shrinking the layout row.
    if((phase==0 || phase==1) && worldMapNotificationUnloaded(task,false))
        return completeQueuedTask(s,memory,task,task+0x30);
    return GAME_SUB(827c5d48)(s,pc,memory);
}
static Memory *resumeWorldMapNotificationShow(State &s,addr_t pc,Memory *memory){
    const auto runner=s.gpr.x0.qword;
    const auto task=runner?runner+0x10:0;
    // After the display timer, ShowAsync starts HideAsync on this same cell.
    // Its later phase only consumes the completed hide task's result.
    if(task && field_metadata::read<int32_t>(task)==0 && worldMapNotificationUnloaded(task,true))
        return completeQueuedTask(s,memory,task,task+0x28);
    return GAME_SUB(827c5d6c)(s,pc,memory);
}

static Memory *selectOrganizationListContent(State &s,addr_t pc,Memory *memory){
    // OnEndListIn restores the initial selection after the entrance animation.
    // A filter change can destroy that thumbnail before its callback runs.
    const auto caller=s.gpr.x30.qword;
    const auto thumbnail=reinterpret_cast<const void *>(s.gpr.x1.qword);
    if(caller==GAME_PC(82ea0660) && thumbnail && !nativeUnityObjectAlive(thumbnail)){
        s.gpr.pc.qword=caller;
        return memory;
    }
    return GAME_SUB(82b229ec)(s,pc,memory); // ContentSelector.Select
}

static Memory *resumeRandomAnimationTrigger(State &s,addr_t pc,Memory *memory){
    const auto runner=s.gpr.x0.qword;
    const auto task=runner?runner+0x10:0;
    // UpdateTriggerAsync resumes after its random delay and calls SetTrigger
    // before the next cancellation check. This awaiter holds a task reference.
    if(task && field_metadata::read<int32_t>(task)==1 && randomAnimatorUnloaded(task))
        return completeQueuedTask<addr_t>(s,memory,task,task+0x30);
    return GAME_SUB(8281ef90)(s,pc,memory);
}

static Memory *resumeRandomAnimationWait(State &s,addr_t pc,Memory *memory){
    const auto runner=s.gpr.x0.qword;
    const auto task=runner?runner+0x10:0;
    // WaitAnimationAsync polls its Animator after a frame yield.
    if(task && field_metadata::read<int32_t>(task)==0 && randomAnimatorUnloaded(task))
        return completeQueuedTask(s,memory,task,task+0x28);
    return GAME_SUB(8281efb4)(s,pc,memory);
}

static Memory *resumeHudAnimation(State &s,addr_t pc,Memory *memory){
    using field_metadata::read;
    const auto runner=s.gpr.x0.qword;
    const auto task=runner?runner+0x10:0;
    if(task && read<int32_t>(task)==1){
        // AnimationData.PlayAsync waits for HeadUpDisplayAnimationPlayer.Update
        // to clear IsPlayingFirstLoop. Unity stops updating a destroyed player.
        const auto data=read<addr_t>(task+0x18);
        const auto player=data?read<addr_t>(data+0x10):0;
        if(player && !nativeUnityObjectAlive(reinterpret_cast<const void *>(player))){
            const uint8_t stopped=0;
            recomp::WriteGuestMemory(player+0x40,&stopped,sizeof(stopped));
        }
    }
    // MoveNext handles cancellation, invokes the completion callback and
    // settles the original task, including any exception from the callback.
    return GAME_SUB(82788d88)(s,pc,memory);
}

static Memory *setMarkerAnimatorBool(State &s,addr_t pc,Memory *memory){
    // AnimationMarker.Update can run once more as the field unloads for battle.
    // Its timer has already been updated when it writes the Animator parameter.
    const auto caller=s.gpr.x30.qword;
    const auto animator=s.gpr.x0.qword;
    if(caller==GAME_PC(835f68d4) && animator && !nativeUnityObjectAlive(reinterpret_cast<const void *>(animator))){
        s.gpr.pc.qword=caller;
        return memory;
    }
    return GAME_SUB(8532e408)(s,pc,memory);
}

static Memory *finishWaypointMovement(State &s,addr_t pc,Memory *memory){
    using field_metadata::read;
    const auto caller=s.gpr.x30.qword;
    const auto strategy=s.gpr.x0.qword;
    auto result=GAME_SUB(835bc388)(s,pc,memory); // MovementStrategy.NotifyFinished
    if(caller!=GAME_PC(83800ba0) || s.gpr.pc.qword!=caller || !strategy)return result;

    // The waypoint strategy runs its completion callbacks before turning to face
    // an optional target. A callback can unload the field that owns that Transform.
    const auto target=read<addr_t>(strategy+0x90);
    if(!target)return result;
    const auto klass=read<addr_t>(target);
    const auto name=read<const char *>(klass+0x10);
    if(!std::strcmp(name,"RotateRotateTargetAfterMovingTransform") &&
       !nativeUnityObjectAlive(read<void *>(target+0x10))){
        const addr_t noTarget=0;
        recomp::WriteGuestMemory(strategy+0x90,&noTarget,sizeof(noTarget));
    }
    return result;
}

static Memory *actorCollider(State &s,addr_t pc,Memory *memory){
    // OnEnter and OnStay compare the incoming collider's GameObject with this
    // result. Either callback can run after the current actor has been unloaded.
    const auto actor=s.gpr.x0.qword;
    const auto caller=s.gpr.x30.qword;
    if((caller==GAME_PC(82983a50) || caller==GAME_PC(8298449c)) && actor && !nativeUnityObjectAlive(reinterpret_cast<const void *>(actor))){
        s.gpr.x0.qword=0;
        s.gpr.pc.qword=caller;
        return memory;
    }
    return GAME_SUB(830ce360)(s,pc,memory);
}

#ifndef REINCOMP_JP // The JP client does not call IronSource.showRewardedVideo.
#ifdef _WIN32
static bool showBunkerRoulette(void *object,void *method){
    using Show=bool(*)(void *,void *);
    static auto show=reinterpret_cast<Show>(GetProcAddress(GetModuleHandleW(L"GameAssembly.dll"),"BunkerShowRoulette"));
    return show && show(object,method);
}
#endif
static Memory *showRoulette(State &s,addr_t pc,Memory *memory){
    if(!showBunkerRoulette(reinterpret_cast<void *>(s.gpr.x0.qword),reinterpret_cast<void *>(s.gpr.x1.qword)))
        return sub_83291fb4(s,pc,memory);
    s.gpr.pc.qword=s.gpr.x30.qword;
    return memory;
}

#endif
static Memory *showTimetable(State &s,addr_t pc,Memory *memory){
    const auto view=s.gpr.x0.qword,caller=s.gpr.x30.qword;
    auto result=GAME_SUB(82b01eb0)(s,pc,memory);
    if(s.gpr.pc.qword!=caller)return result;
    addr_t button=0;
    if(view)recomp::ReadGuestMemory(&button,view+0x90,sizeof(button));
    if(button){
        addr_t entity=0;
        const bool open=threads->Run(GAME_PC(829420e8),{reinterpret_cast<addr_t>(&entity),0})!=0;
        const auto object=threads->Run(GAME_PC(84918de8),{button,0});
        if(object)threads->Run(GAME_PC(84921f20),{object,open,0});
    }
    return result;
}

// A story can cross its collision zone during the balloon fade between two
// states. Keep the last 32 crossings, as on Android. The desktop host keeps
// weak IL2CPP handles so scene unload or collection can invalidate a record.
struct WeakObject {
    addr_t address=0;
    uint32_t id=0;
    void set(addr_t object){
        static const auto release=modules->Symbol(handle,"il2cpp_gchandle_free");
        static const auto make=modules->Symbol(handle,"il2cpp_gchandle_new_weakref");
        if(id)threads->Run(release,{id});
        address=object;
        id=object?static_cast<uint32_t>(threads->Run(make,{object,0})):0;
    }
    addr_t get() const{
        static const auto target=modules->Symbol(handle,"il2cpp_gchandle_get_target");
        return id?threads->Run(target,{id}):0;
    }
};
struct Crossing {WeakObject zone,collider; uint64_t time=0;};
struct Fallback {WeakObject conductor; uint64_t since=0;};
static Crossing crossings[32];
static Fallback fallbacks[8];
static size_t nextCrossing=0,activeFallbacks=0;
static addr_t stayClass=0,enterClass=0;

static void entered(State &s){
    if(GetCurrentThreadId()!=owner || !s.gpr.x0.qword || !s.gpr.x1.qword)return;
    auto &cross=crossings[nextCrossing++%std::size(crossings)];
    cross.zone.set(s.gpr.x0.qword);
    cross.collider.set(s.gpr.x1.qword);
    cross.time=GetTickCount64();
}
static void changingState(State &s){
    using field_metadata::read;
    const auto state=s.gpr.x1.qword;
    if(!state || GetCurrentThreadId()!=owner)return;
    const auto list=read<addr_t>(state+0x48);
    if(!list)return;
    const auto items=read<addr_t>(list+0x10);
    if(!items)return;
    const auto count=std::min(read<int32_t>(list+0x18),8);
    addr_t stay=0,stayZone=0,enterZone=0;
    for(int i=0;i<count;++i){
        const auto conductor=read<addr_t>(items+0x20+i*sizeof(addr_t));
        if(!conductor)continue;
        const auto klass=read<addr_t>(conductor);
        if(!klass)continue;
        if(!stayClass || !enterClass){
            const auto name=read<const char *>(klass+0x10);
            if(!stayClass && name && !std::strcmp(name,"EventTriggerOnStayCollision"))stayClass=klass;
            if(!enterClass && name && !std::strcmp(name,"EventTriggerOnEnterCollision"))enterClass=klass;
        }
        if(klass==stayClass){stay=conductor;stayZone=read<addr_t>(stay+0x50);}
        if(klass==enterClass)enterZone=read<addr_t>(conductor+0x58);
    }
    if(!stayZone || stayZone!=enterZone)return;
    auto *slot=std::find_if(std::begin(fallbacks),std::end(fallbacks),[&](const Fallback &f){
        return !f.conductor.address || f.conductor.address==stay;
    });
    if(slot==std::end(fallbacks))slot=fallbacks;
    if(!slot->conductor.address)++activeFallbacks;
    slot->conductor.set(stay);
    slot->since=GetTickCount64();
}
static void updateStay(State &s){
    using field_metadata::read;
    if(GetCurrentThreadId()!=owner || !activeFallbacks)return;
    const auto self=s.gpr.x0.qword;
    if(!self)return;
    for(auto &f:fallbacks){
        if(f.conductor.address!=self)continue;
        const bool live=f.conductor.get()==self;
        f.conductor.set(0);
        --activeFallbacks;
        if(!live)continue;
        const auto zone=read<addr_t>(self+0x50);
        for(auto &cross:crossings){
            if(!zone || read<uint8_t>(self+0x59))break;
            if(cross.zone.address!=zone || cross.time+10000<f.since || cross.zone.get()!=zone)continue;
            const auto collider=cross.collider.get();
            if(collider && read<addr_t>(collider+0x10))
                threads->Run(GAME_PC(82984420),{self,collider,0}); // EventTriggerOnStayCollision.OnStay
        }
    }
}
// The adaptations, each an entry that runs in place of the method or a probe
// run before it. Both players install this list.
struct Adaptation {addr_t address; const char *name; recomp::Entry entry; void (*probe)(State &);};
static constexpr Adaptation adaptations[]={
    {GAME_PC(8281dbe0),"resumePicturebookForceIdle",resumePicturebookForceIdle,nullptr},
    {GAME_PC(827c6f24),"resumeWaitTap",resumeWaitTap,nullptr},
    {GAME_PC(827c5cb8),"resumeVerticalTabEntry",resumeVerticalTabEntry,nullptr},
    {GAME_PC(827c5d48),"resumeWorldMapNotificationHide",resumeWorldMapNotificationHide,nullptr},
    {GAME_PC(827c5d6c),"resumeWorldMapNotificationShow",resumeWorldMapNotificationShow,nullptr},
    {GAME_PC(82b229ec),"selectOrganizationListContent",selectOrganizationListContent,nullptr},
    {GAME_PC(8281ef90),"resumeRandomAnimationTrigger",resumeRandomAnimationTrigger,nullptr},
    {GAME_PC(8281efb4),"resumeRandomAnimationWait",resumeRandomAnimationWait,nullptr},
    {GAME_PC(82788d88),"resumeHudAnimation",resumeHudAnimation,nullptr},
    {GAME_PC(82821fcc),"resumeBattleEventSequence",resumeBattleEventSequence,nullptr},
    {GAME_PC(830ce360),"actorCollider",actorCollider,nullptr},
    {GAME_PC(8532e408),"setMarkerAnimatorBool",setMarkerAnimatorBool,nullptr},
    {GAME_PC(835bc388),"finishWaypointMovement",finishWaypointMovement,nullptr},
#ifndef REINCOMP_JP
    {0x83291fb4,"showRoulette",showRoulette,nullptr},
#endif
    {GAME_PC(82b01eb0),"showTimetable",showTimetable,nullptr},
    {GAME_PC(8363082c),"entered",nullptr,entered},
    {GAME_PC(83a0ecf8),"changingState",nullptr,changingState},
    {GAME_PC(83a05c64),"updateStay",nullptr,updateStay},
};
static void install(){
    for(const auto &a:adaptations){
        if(a.entry)recomp::AddGuestDirectEntry(a.address,a.entry);
        else recomp::AddGuestProbe(a.address,a.probe);
    }
}
}
