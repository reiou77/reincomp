// The ordinary NPC field has an optional path. Without one the game's
// TurnBattleRootTransformMover takes both axes relative to the camera.
// Preserve the level's real walls, floor, and all character collisions.
#pragma once
#include "real_time_view.h"
#include <cstdlib>

namespace bunker::battle {
// Where a wave's enemies stand in a real-time fight (positions on the
// floor, y unchanged): neighbours at least minGap apart, opened out from
// their centre by at most maxOpen, and the nearest at least minFront ahead
// of the party's centre, moved back by at most maxBack.
struct Formation {
    static constexpr float minGap=3.2f, maxOpen=1.75f, minFront=5.f, maxBack=3.f;
    static void spread(Vec3 *p,int n,Vec3 party) {
        if (n<=0) return;
        Vec3 c{};
        for (int i=0;i<n;++i) { c.x+=p[i].x/n; c.z+=p[i].z/n; }
        float closest=1e9f;
        for (int i=0;i<n;++i) for (int j=i+1;j<n;++j)
            closest=std::min(closest,std::hypot(p[i].x-p[j].x,p[i].z-p[j].z));
        if (n>1 && closest>.01f) {
            const float open=std::clamp(minGap/closest,1.f,maxOpen);
            for (int i=0;i<n;++i) { p[i].x=c.x+(p[i].x-c.x)*open; p[i].z=c.z+(p[i].z-c.z)*open; }
        }
        float ax=c.x-party.x, az=c.z-party.z;
        const float span=std::hypot(ax,az);
        if (span<.5f) return;
        ax/=span; az/=span;
        float front=1e9f;
        for (int i=0;i<n;++i) front=std::min(front,(p[i].x-party.x)*ax+(p[i].z-party.z)*az);
        const float back=std::clamp(minFront-front,0.f,maxBack);
        for (int i=0;i<n;++i) { p[i].x+=ax*back; p[i].z+=az*back; }
    }
};

struct Arena {
    Unity u{};
    Object find{}, field{}, path{}, freeArea{}, start{}, end{}, colliderOn{}, setCollider{};
    Object partyViews{}, componentTr{}, parent{}, rect{}, scale{}, setScale{}, anchored{}, setAnchored{};
    Object manager{}, list{}, root{}, controller{}, position{}, setPosition{}, actorPos{}, setActorPos{};
    Object ray{}, bounds{}, transformClass{}, ally{}, lookup{};
    Object actorId{}, camera{}, forward{}, strategy{}, inMotion{}, face{}, crab{};
    Object avoidClip{}, oneShot{}, slotBusy{};
    Object status{}, setFacing{}, getCrab{}, stepSpeed{}, setStepSpeed{};
    Object stopMotion{}, idle{}, blendIdle{}, idling{};
    uint32_t paced = 0;
    float rate=1;
    bool paceRequested=false;
    struct Step { Object get{}, supported{}, move{}, playing{}; } front, back;
    bool dodging=false, retreating=false;
    MotionSample motion{};
    Id stepped = 0;
    int started = -1;
    int settled = -1;
    Object skillTimeline{}, assetPlayer{}, director{}, component{}, rateType{}, setSpeed{};
    size_t playerOffset{}, currentOffset{}, speedOffset{};
    Object clipLength{}, clipTime{};
    bool returning = false, carryFormation = false;
    size_t anchorOffset{};
    size_t areaOffset{}, distanceOffset{};
    Vec3 centre{};
    float radius = 0;
    struct Start {
        uint32_t anchor = 0;
        Vec3 home{};
    };
    std::array<Start,3> formation{};
    bool saved = false, cleared = false, spread = false;
    uint32_t accelerated = 0;
    Id attacker = 0;
    float appliedSpeed = 1;
    uint32_t bar = 0;
    Vec3 originalScale{};
    Point originalPos{};
    void (*writeRef)(Object,Object *,Object) = nullptr;
    bool prepared = false;
    unsigned wave = 0;
    struct Lane {
        uint32_t field{}, area{}, edges[2]{};
        bool initial[2]{};
    };
    std::array<Lane,8> lanes{};

    bool init(Resolve resolve, Log log) {
        if (prepared) return !u.failed;
        prepared=true;
        if (!u.init(resolve,log)) return false;
        writeRef = reinterpret_cast<decltype(writeRef)>(resolve("il2cpp_gc_wbarrier_set_field"));
        constexpr auto tb = "Dark.Game.TurnBattle";
        auto locator = u.klass(tb,"FieldLocatorAccessorBattleWithNpc");
        path = u.klass(tb,"MovableFreeAreaPath");
        auto col = u.klass("UnityEngine","Collider");
        manager=u.method(u.klass(tb,"KernelManagerActor"),"GetManager");
        list=u.method(u.klass(tb,"ManagerActor"),"GetParameterActors");
        lookup=u.method(u.klass(tb,"ManagerActor"),"HashToParameter",1);
        auto actor=u.klass(tb,"FieldActor"), ctrl=u.klass("Dark.Animation.Actor","ActorController");
        root=u.method(actor,"FieldTurnBattleActorRootPosition",1);
        ally=u.method(u.klass(tb,"CalculatorActor"),"IsMinePartyActor",1);
        controller=u.method(actor,"FieldTurnBattleActorActorController",1);
        actorId=u.method(actor,"FieldTurnBattleActorActorHash",1);
        avoidClip=u.method(actor,"FieldTurnBattleActorAvoidAnimationClip",1);
        oneShot=u.method(ctrl,"PlayOneShotSlot",3);
        slotBusy=u.method(ctrl,"get_IsInSlotting");
        strategy=u.method(ctrl,"get_ActorMovementStrategy");
        inMotion=u.method(u.klass("Dark.Animation.Actor.Strategy","ActorMovementStrategy"),"get_IsPlaying");
        stopMotion=u.method(u.klass("Dark.Animation.Actor.Strategy","ActorMovementStrategy"),"Stop");
        idle=u.method(ctrl,"get_AnimationIdling");
        idling=u.method(ctrl,"get_IsInIdling");
        blendIdle=u.method(u.klass("Dark.Animation.Actor.Animation","ActorAnimationIdling"),"ForceIdling",2);
        face=u.method(ctrl,"set_Direction",1);
        crab=u.method(ctrl,"set_WithCrabWalk",1);
        getCrab=u.method(ctrl,"get_WithCrabWalk");
        status=u.method(ctrl,"get_ActorStatus");
        setFacing=u.method(u.klass("Dark.Animation.Actor.State","ActorStateStatus"),"set_ViewForward",1);
        stepSpeed=u.method(ctrl,"get_CustomSpeed");
        setStepSpeed=u.method(ctrl,"set_CustomSpeed",1);
        auto step=[&](const char *property,const char *name) {
            auto anim=u.klass("Dark.Animation.Actor.Animation",name);
            return Step{u.method(ctrl,property),u.method(anim,"get_WithSupport"),
                        u.method(anim,"MoveAt",3),u.method(anim,"get_IsPlaying")};
        };
        front=step("get_Frontstep","AnimationFrontstep");
        back=step("get_Backstep","AnimationBackstep");
        actorPos=u.method(ctrl,"get_Position");
        setActorPos=u.method(ctrl,"set_Position",1);
        skillTimeline=u.method(actor,"FieldTurnBattleActorBattleSkillTimelinePlayer",1);
        constexpr auto timelines="Dark.Animation.Timeline.Battle";
        playerOffset=u.offset(u.klass(timelines,"BattleSkillTimelinePlayer"),"_player");
        currentOffset=u.offset(u.klass(timelines,"BattleTimelinePlayer"),"_currentAsset");
        director=u.method(u.klass("Dark.Animation.Timeline","TimelinePlayer"),"get_Director");
        component=u.method(u.klass("UnityEngine","Component"),"GetComponent",1);
        auto playable=u.klass("Dark.Component.Application","SpeedControllerPlayable");
        rateType=u.type(playable);
        speedOffset=u.offset(playable,"_speedWeightByTimelineClip");
        clipLength=u.method(u.klass("UnityEngine.Playables","PlayableDirector"),"get_duration");
        clipTime=u.method(u.klass("UnityEngine.Playables","PlayableDirector"),"get_time");
        setSpeed=u.method(playable,"SetSpeedByTimelineClip",1);
        bounds=u.method(col,"get_bounds");
        ray=u.method(u.klass("UnityEngine","Physics"),"Raycast",6);
        distanceOffset=u.offset(u.klass("UnityEngine","RaycastHit"),"m_Distance");
        field = u.type(locator);
        find = u.method(u.klass("UnityEngine","Object"),"FindObjectsOfType",1);
        freeArea = u.method(locator,"GetMovableFreeArea");
        areaOffset = u.offset(locator,"_movableFreeArea");
        start = u.method(path,"get_StartBoxCollider");
        end = u.method(path,"get_EndBoxCollider");
        colliderOn = u.method(col,"get_enabled");
        setCollider = u.method(col,"set_enabled",1);
        partyViews = u.type(u.klass("Dark.View.HeadUpDisplay","BattleAllyStatusView"));
        componentTr = u.method(u.klass("UnityEngine","Component"),"get_transform");
        auto tr=u.klass("UnityEngine","Transform");
        auto rt=u.klass("UnityEngine","RectTransform");
        transformClass=tr;
        camera=u.method(u.klass("UnityEngine","Camera"),"get_main");
        forward=u.method(tr,"get_forward");
        auto formation=u.klass("Dark.Variable.Game.TurnBattle","BattleActorRootPosition");
        anchorOffset=u.offset(formation,"_rootTransform");
        position=u.method(tr,"get_position");
        setPosition=u.method(tr,"set_position",1);
        parent=u.method(tr,"get_parent");
        scale=u.method(tr,"get_localScale");
        setScale=u.method(tr,"set_localScale",1);
        rect=u.method(rt,"get_rect");
        anchored=u.method(rt,"get_anchoredPosition");
        setAnchored=u.method(rt,"set_anchoredPosition",1);
        return !u.failed;
    }

    Object get(uint32_t handle) {
        auto obj = handle ? u.gchandle_get_target(handle) : nullptr;
        return Unity::read<Object>(obj,16) ? obj : nullptr;
    }
    void drop(uint32_t &handle) {
        if (handle) u.gchandle_free(handle);
        handle = 0;
    }
    Object *reference(Object obj) {
        return reinterpret_cast<Object *>(static_cast<uint8_t *>(obj)+areaOffset);
    }
    // Drive the active timeline so the approach, contact events and
    // recovery stay in sync. Pause and game speed have separate weights.
    Object basicDirector(Id id) {
        auto map=u.call(manager);
        auto data=map ? u.call(lookup,map,{&id}) : nullptr;
        auto timeline=data ? u.call(skillTimeline,nullptr,{data}) : nullptr;
        auto player=Unity::read<Object>(timeline,playerOffset);
        auto asset=Unity::read<Object>(player,currentOffset);
        if (!asset) return nullptr; // waiting for the animation to bind
        if (!assetPlayer) assetPlayer=u.method(u.object_get_class(asset),"get_Player");
        auto layer=u.call(assetPlayer,asset);
        return layer ? u.call(director,layer) : nullptr;
    }
    static float basicSpeed(double duration) {
        // Shorten the opener, leaving longer multi-hit strikes readable.
        if (!std::isfinite(duration)) return 1.f;
        return float(std::clamp(duration/.82,1.,2.85));
    }
    static float attackSpeed(const Display &d,double duration,double elapsed) {
        if (!std::isfinite(duration) || duration<=0) return 1.f;
        // On a swap, run the remaining automatic attack through its native
        // events. Never seek past a pending hit or end the conductor early.
        if (d.takingOver && std::isfinite(elapsed) && elapsed>=0 && elapsed<duration)
            return std::max(basicSpeed(duration),float(std::min((duration-elapsed)/.16,12.)));
        if (d.riposte) return std::min(4.f,1.45f*basicSpeed(duration));
        if (d.stage==1) return float(std::clamp(duration/.64,1.,3.6));
        return basicSpeed(duration);
    }
    // Complete the actual return track, including its cleanup callbacks.
    // A dodge takes priority over the ordinary 175 ms steering recovery.
    static float recoverySpeed(float current,double remaining,bool dodge) {
        if (!(remaining>0) || !std::isfinite(remaining)) return current;
        // The native conductor releases one battle update after playback.
        const double seconds=dodge ? .085 : .175 - 1./30;
        return std::max(current,float(std::min(14.,remaining/seconds)));
    }
    void stopBasic() {
        returning=false;
        if (!accelerated) return;
        if (auto ctrl=get(accelerated)) {
            // A scripted speed change during playback takes precedence.
            if (Unity::read<float>(ctrl,speedOffset)==appliedSpeed) {
                float normal=1.f;
                Object ex=nullptr;
                Object args[]{&normal};
                u.runtime_invoke(setSpeed,ctrl,args,&ex);
            }
        }
        drop(accelerated);
        attacker=0;
    }
    void basic(const Display &d) {
        // A killing blow can clear the roster before the return animation
        // completes. Keep the same playback speed through that return.
        Id next=d.quickBasic ? d.player : 0;
        if (next==attacker) {
            if (!next || !d.recover || returning) return;
            auto ctrl=get(accelerated);
            if (!ctrl || Unity::read<float>(ctrl,speedOffset)!=appliedSpeed) return;
            auto output=basicDirector(next);
            if (!Unity::read<Object>(output,16) || u.call(component,output,{rateType})!=ctrl) return;
            const double remaining=u.value<double>(u.call(clipLength,output))-
                                  u.value<double>(u.call(clipTime,output));
            appliedSpeed=recoverySpeed(appliedSpeed,remaining,d.dashLeft>0);
            u.set(setSpeed,ctrl,appliedSpeed);
            returning=true;
            if (u.report && std::getenv("REINCOMP_TRACE_REAL_TIME")) {
                char msg[120];
                std::snprintf(msg,sizeof msg,"Real-time battles: recovery %.3fs at %.2fx",remaining,appliedSpeed);
                u.report(msg);
            }
            return;
        }
        stopBasic();
        if (!next) return;
        auto output=basicDirector(next);
        if (!Unity::read<Object>(output,16)) return;
        auto ctrl=u.call(component,output,{rateType});
        if (!Unity::read<Object>(ctrl,16)) return;
        if (Unity::read<float>(ctrl,speedOffset)!=1.f) return;
        const double duration=u.value<double>(u.call(clipLength,output));
        const double elapsed=d.takingOver ? u.value<double>(u.call(clipTime,output)) : 0.;
        appliedSpeed=attackSpeed(d,duration,elapsed);
        accelerated=u.gchandle_new(ctrl,0);
        if (!accelerated) return;
        attacker=next;
        u.set(setSpeed,ctrl,appliedSpeed);
        if (u.report && !u.failed && std::getenv("REINCOMP_TRACE_REAL_TIME")) {
            char msg[128];
            std::snprintf(msg,sizeof msg,"Real-time battles: basic %u, %.3fs clip at %.2fx",next,duration,appliedSpeed);
            u.report(msg);
        }
    }

    void restore() {
        stopBasic();
        stopStep();
        motion={};
        stepped=0;
        started=settled=-1;
        dodging=false;
        if (!wave) return;
        // Give native regrouping the initial destinations. Writing the
        // controllers' positions here used to teleport the visible party.
        for (auto &start : formation) {
            if (cleared && !carryFormation) if (auto tr=get(start.anchor)) u.set(setPosition,tr,start.home);
            drop(start.anchor);
        }
        saved=cleared=carryFormation=spread=false;
        for (auto &lane : lanes) {
            if (auto owner = get(lane.field)) {
                auto ref = reference(owner);
                if (!*ref) writeRef(owner,ref,get(lane.area));
            }
            for (int i=0; i<2; ++i) {
                if (auto edge = get(lane.edges[i])) {
                    Object exception = nullptr;
                    Object args[]{&lane.initial[i]};
                    u.runtime_invoke(setCollider,edge,args,&exception);
                }
                drop(lane.edges[i]);
            }
            drop(lane.field);
            drop(lane.area);
        }
        if (auto owner = get(bar)) {
            Object exception = nullptr;
            Object s[]{&originalScale}, p[]{&originalPos};
            u.runtime_invoke(setScale,owner,s,&exception);
            u.runtime_invoke(setAnchored,owner,p,&exception);
        }
        radius = 0;
        drop(bar);
        wave = 0;
    }

    bool ground(Vec3 &p,float height) {
        if (distanceOffset<16 || distanceOffset>140) return false;
        alignas(16) uint8_t hit[128]{};
        Vec3 origin{p.x,height+2.5f,p.z}, down{0,-1,0};
        float distance=5.f;
        int layer=1, ignoreTriggers=1;
        if (!u.value<bool>(u.call(ray,nullptr,{&origin,&down,hit,&distance,&layer,&ignoreTriggers}))) return false;
        const float y=origin.y-Unity::read<float>(hit,distanceOffset-16);
        if (!std::isfinite(y) || std::abs(y-height)>1.25f) return false;
        p.y=y;
        return true;
    }

    // The floor can extend through open gates, ending in empty space. Use
    // the existing path's two world-space endpoints to centre a wider disk.
    // Only unlock stages where the centre is actually over the level floor.
    bool measure(Object a,Object b) {
        struct Bounds { Vec3 centre,extents; };
        auto p=u.value<Bounds>(u.call(bounds,a)).centre;
        auto q=u.value<Bounds>(u.call(bounds,b)).centre;
        float dx=p.x-q.x, dz=p.z-q.z;
        float span=std::sqrt(dx*dx+dz*dz);
        if (!(span>=3.f && span<=30.f)) return false;
        Vec3 mid{(p.x+q.x)*.5f,(p.y+q.y)*.5f,(p.z+q.z)*.5f};
        if (!ground(mid,mid.y)) return false;
        centre=mid;
        radius=span*.5f+3.f;
        return true;
    }

    bool check(Vec3 &p) {
        float dx=p.x-centre.x, dz=p.z-centre.z;
        float extent=std::sqrt(dx*dx+dz*dz);
        if (!std::isfinite(extent)) return false;
        if (extent<radius-.75f && p.y>=centre.y-.65f) return false;
        Vec3 candidate=p;
        float edge=std::min(radius,extent);
        for (;edge>.1f;edge-=.45f) {
            candidate={centre.x+dx*edge/extent,centre.y,centre.z+dz*edge/extent};
            if (ground(candidate,centre.y)) {
                if (edge==extent && p.y>=candidate.y-.35f) return false;
                if (p.y>=candidate.y-.1f) candidate.y=p.y; // preserve vertical animation
                p=candidate;
                return true;
            }
        }
        p=centre;
        return true;
    }

    // ActorController.GlobalSpeed drives both AnimationPlayer and movement
    // strategy time. Own only a neutral CustomSpeed and yield to other casts.
    void stopStep() {
        if (!paced) return;
        if (auto ctrl=get(paced)) {
            Object error=nullptr;
            auto box=u.runtime_invoke(stepSpeed,ctrl,nullptr,&error);
            if (!error && u.value<float>(box)==rate) {
                float normal=1;
                Object args[]{&normal};
                u.runtime_invoke(setStepSpeed,ctrl,args,&error);
            }
        }
        drop(paced);
        rate=1;
    }
    void pace(Object ctrl,float speed) {
        if (paced && (get(paced)!=ctrl || speed!=rate)) stopStep();
        if (!paced && u.value<float>(u.call(stepSpeed,ctrl))==1.f) {
            paced=u.gchandle_new(ctrl,0);
            if (!paced) return;
            rate=speed;
            u.set(setStepSpeed,ctrl,rate);
        }
        paceRequested=true;
    }
    struct Dash {
        Vec3 direction{};
        bool retreat = false;
    };
    static Dash dash(Vec3 toEnemy,Vec3 heading,float x,float y) {
        const float length=std::hypot(toEnemy.x,toEnemy.z);
        if (!(length>.01f)) return {};
        const float dx=toEnemy.x/length, dz=toEnemy.z/length;
        const float size=std::hypot(x,y)*std::hypot(heading.x,heading.z);
        if (!(size>.001f)) return {{-dx,0,-dz},true};
        Vec3 dir{(x*heading.z+y*heading.x)/size,0,(y*heading.z-x*heading.x)/size};
        return {dir,dir.x*dx+dir.z*dz<-.35f};
    }

    // A step is an existing movement strategy with its own clip, curve and
    // collision handling. Never teleport the fighter or stop a skill to run it.
    void footwork(const Display &d,Object actor,Object ctrl,Object anchor,Vec3 me,Vec3 goal) {
        Vec3 toward{goal.x-me.x,0,goal.z-me.z};
        float distance=std::hypot(toward.x,toward.z);
        if (!(distance>.01f && distance<100.f) || !std::isfinite(goal.y)) return;
        motion={wave,d.player,d.target,goal,distance,false};
        if (!d.steerable || stepped!=d.player || started!=d.dodgeAt) dodging=false;
        if (d.quickBasic && d.contactAt<0) {
            // Off-type attacks and short adjustments can use a native run
            // or backstep instead of the frontstep. Pace the approach only.
            auto mover=u.call(strategy,ctrl);
            if (mover && u.value<bool>(u.call(inMotion,mover)))
                pace(ctrl,d.takingOver ? 5.5f : 4.8f);
        }
        if (!d.steerable || !anchor || u.failed) return;
        const bool switched=stepped && stepped!=d.player;
        if (stepped!=d.player) { stepped=d.player; started=settled=-1; }
        // The regular attack's return to formation can outlive its skill
        // flow. Keep the fighter where the attack ended. On a change of
        // control discard the old follow destination before steering.
        const bool finished=d.basicEndedAt>=0 && d.basicEndedAt!=settled;
        if (finished) settled=d.basicEndedAt;
        if ((finished || switched) && !dodging && !u.value<bool>(u.call(slotBusy,ctrl))) {
            auto mover=u.call(strategy,ctrl);
            const bool travelling=mover && u.value<bool>(u.call(inMotion,mover));
            Vec3 floor=me;
            if ((!travelling || finished) && std::hypot(me.x-centre.x,me.z-centre.z)<=radius &&
                ground(floor,me.y) && std::abs(floor.y-me.y)<.48f) {
                if (travelling) u.call(stopMotion,mover);
                u.set(setPosition,anchor,floor);
            }
        }
        // Speed up just the incoming fighter's idle-to-motion transition.
        // Drop the override as soon as the walk or run cycle takes over.
        if (d.startMoving && !dodging && u.value<bool>(u.call(idling,ctrl)) &&
            !u.value<bool>(u.call(slotBusy,ctrl))) {
            auto mover=u.call(strategy,ctrl);
            if (mover && !u.value<bool>(u.call(inMotion,mover))) pace(ctrl,2.4f);
        }
        if (dodging) {
            // Only finish the exact manual step we started. The native
            // strategy can hold its final pose long after the feet land.
            const auto &step=retreating ? back : front;
            auto clip=u.call(step.get,ctrl);
            auto mover=u.call(strategy,ctrl);
            const bool playing=clip && u.value<bool>(u.call(step.playing,clip));
            if (playing && d.dashLeft>0) {
                motion.stepping=true;
                paceRequested=paced && get(paced)==ctrl;
                return;
            }
            dodging=false;
            if (!mover || d.dodgeLeft<dodgeRecovery-dashDuration-2) return;
            if (!playing && u.value<bool>(u.call(inMotion,mover))) return;
            if (playing) u.call(stopMotion,mover);
            stopStep();
            if (auto stance=u.call(idle,ctrl)) {
                float blend=.08f;
                bool overrideIdle=false;
                u.call(blendIdle,stance,{&blend,&overrideIdle});
            }
            u.set(setPosition,anchor,me);
            return;
        }
        if (d.dashLeft<=0 || d.dodgeAt<0) {
            // Travel and view direction are independent during a strafe.
            // Keep the target even when reversing out of a forward step.
            if (distance<=4.5f && u.value<bool>(u.call(getCrab,ctrl))) {
                auto body=u.call(status,ctrl);
                if (body) u.set(setFacing,body,Vec3{toward.x/distance,0,toward.z/distance});
            }
            return;
        }
        auto mover=u.call(strategy,ctrl);
        if (!mover) return;
        if (started==d.dodgeAt) return;
        if (u.value<bool>(u.call(inMotion,mover))) return;
        auto cam=u.call(camera);
        auto tr=cam ? u.call(componentTr,cam) : nullptr;
        if (!tr) return;
        const auto move=dash(toward,u.value<Vec3>(u.call(forward,tr)),d.dodgeX,d.dodgeY);
        const auto &step=move.retreat ? back : front;
        auto clip=u.call(step.get,ctrl);
        started=d.dodgeAt;
        // Sample the floor along the step and shorten it at an arena edge.
        Vec3 end=me;
        int segments=0;
        for (int i=1;i<=6;++i) {
            Vec3 p{me.x+move.direction.x*i*.35f,me.y,me.z+move.direction.z*i*.35f};
            if (std::hypot(p.x-centre.x,p.z-centre.z)>radius || !ground(p,end.y) ||
                std::abs(p.y-end.y)>.48f) break;
            end=p;
            segments=i;
        }
        // At a wall there may be no safe landing. Use the actor's own
        // evasive gesture if loaded, leaving the formation anchor alone.
        if (segments<2 || !clip || !u.value<bool>(u.call(step.supported,clip))) {
            if (u.value<bool>(u.call(slotBusy,ctrl))) return;
            auto avoid=u.call(avoidClip,nullptr,{actor});
            if (Unity::read<Object>(avoid,16)) {
                float blend=.06f, offset=0;
                u.call(oneShot,ctrl,{avoid,&blend,&offset});
                if (u.report && std::getenv("REINCOMP_TRACE_REAL_TIME"))
                    u.report("Real-time battles: stationary evade");
            }
            return;
        }
        Vec3 looking=move.direction;
        if (move.retreat) { looking.x=-looking.x; looking.z=-looking.z; }
        u.set(crab,ctrl,false);
        u.set(face,ctrl,looking);
        bool timed=true;
        motion.stepping=u.value<bool>(u.call(step.move,clip,{&end,nullptr,&timed}));
        if (motion.stepping) {
            dodging=true;
            retreating=move.retreat;
            u.set(setPosition,anchor,end);
            pace(ctrl,move.retreat ? 3.2f : 4.f);
        }
        if (u.report && std::getenv("REINCOMP_TRACE_REAL_TIME")) {
            char msg[160];
            std::snprintf(msg,sizeof msg,"Real-time battles: %s step %u, %.2f units, direction %.2f %.2f, active %d",
                          move.retreat ? "back" : "front",d.player,segments*.35f,move.direction.x,
                          move.direction.z,int(motion.stepping));
            u.report(msg);
        }
    }

    void keepOnField(const Display &d) {
        auto map=u.call(manager);
        auto actors=map ? u.call(list,map) : nullptr;
        auto array=Unity::read<Object>(actors,16);
        auto count=Unity::read<int>(actors,24);
        if (count<=0 || count>maxActors || Unity::read<uintptr_t>(array,24)<unsigned(count)) return;
        size_t next=0;
        Object player=nullptr, parameter=nullptr, homeAnchor=nullptr;
        Vec3 me{},goal{};
        bool found=false;
        for (int i=0;i<count;++i) {
            auto actor=Unity::read<Object>(array,32+i*sizeof(Object));
            if (!actor) continue;
            // The formation anchor also drives off-screen allies following
            // a swap. Fix it first so the next update keeps the correction.
            auto data=u.call(root,nullptr,{actor});
            auto anchor=Unity::read<Object>(data,anchorOffset);
            Vec3 home{};
            if (Unity::read<Object>(anchor,16) && u.object_get_class(anchor)==transformClass) {
                auto p=home=u.value<Vec3>(u.call(position,anchor));
                if (check(p)) u.set(setPosition,anchor,p);
            }
            auto ctrl=u.call(controller,nullptr,{actor});
            if (!Unity::read<Object>(ctrl,16)) continue;
            auto p=u.value<Vec3>(u.call(actorPos,ctrl));
            if (!saved && next<formation.size() && u.value<bool>(u.call(ally,nullptr,{actor}))) {
                auto &start=formation[next++];
                if (Unity::read<Object>(anchor,16) && u.object_get_class(anchor)==transformClass) {
                    start.anchor=u.gchandle_new(anchor,0);
                    start.home=home;
                }
            }
            if (check(p)) u.set(setActorPos,ctrl,p);
            const Id id=u.value<Id>(u.call(actorId,nullptr,{actor}));
            if (id==d.player) {
                parameter=actor;
                player=ctrl;
                me=p;
                if (Unity::read<Object>(anchor,16) && u.object_get_class(anchor)==transformClass) homeAnchor=anchor;
            } else if (id && id==d.target) {
                goal=p;
                found=true;
            }
        }
        if (player && found) footwork(d,parameter,player,homeAnchor,me,goal);
        saved=true;
    }

    // The turn-based formation packs a wave's enemies about two units apart,
    // even the largest, and a later wave can stand just ahead of the party
    // after it walks on. Once per wave, before the fight starts, open the
    // enemies out from their centre and back from the party (Formation::spread).
    void spreadEnemies() {
        auto map=u.call(manager);
        auto actors=map ? u.call(list,map) : nullptr;
        auto array=Unity::read<Object>(actors,16);
        auto count=Unity::read<int>(actors,24);
        if (count<=0 || count>maxActors || Unity::read<uintptr_t>(array,24)<unsigned(count)) return;
        Object anchors[maxActors]{}, ctrls[maxActors]{};
        Vec3 homes[maxActors]{}, party{};
        int enemies=0, allies=0;
        for (int i=0;i<count;++i) {
            auto actor=Unity::read<Object>(array,32+i*sizeof(Object));
            if (!actor) continue;
            auto data=u.call(root,nullptr,{actor});
            auto anchor=Unity::read<Object>(data,anchorOffset);
            auto ctrl=u.call(controller,nullptr,{actor});
            if (!Unity::read<Object>(anchor,16) || u.object_get_class(anchor)!=transformClass || !Unity::read<Object>(ctrl,16)) return;
            const auto home=u.value<Vec3>(u.call(position,anchor));
            if (u.value<bool>(u.call(ally,nullptr,{actor}))) {
                party={party.x+home.x,party.y+home.y,party.z+home.z};
                ++allies;
            } else {
                anchors[enemies]=anchor;
                ctrls[enemies]=ctrl;
                homes[enemies++]=home;
            }
        }
        if (u.failed || !allies || !enemies) return; // the wave is still being set up
        party={party.x/allies,party.y/allies,party.z/allies};
        Vec3 placed[maxActors];
        std::copy(homes,homes+enemies,placed);
        Formation::spread(placed,enemies,party);
        for (int i=0;i<enemies;++i) {
            auto p=placed[i];
            check(p);
            u.set(setPosition,anchors[i],p);
            u.set(setActorPos,ctrls[i],p);
        }
        spread=!u.failed;
    }

    void setup(unsigned number) {
        restore();
        wave = number;
        if (writeRef && areaOffset) {
            auto locators = u.call(find,nullptr,{field});
            auto count = Unity::read<uintptr_t>(locators,24);
            for (size_t i=0; i<count && i<lanes.size(); ++i) {
                auto owner = Unity::read<Object>(locators,32+i*sizeof(Object));
                auto area = owner ? Unity::read<Object>(owner,areaOffset) : nullptr;
                if (!area) continue;
                auto route = u.call(freeArea,owner);
                if (!route || u.object_get_class(route)!=path) continue;
                Object edges[]{u.call(start,route),u.call(end,route)};
                if (!edges[0] || !edges[1]) continue; // a different wave, still being set up
                if (!measure(edges[0],edges[1])) continue;
                auto &lane = lanes[i];
                lane.field = u.gchandle_new(owner,0);
                lane.area = u.gchandle_new(area,0);
                for (int j=0; j<2; ++j) {
                    lane.initial[j] = u.value<bool>(u.call(colliderOn,edges[j]));
                    lane.edges[j] = u.gchandle_new(edges[j],0);
                }
                if (u.failed || !lane.field || !lane.area || !lane.edges[0] || !lane.edges[1]) continue;
                writeRef(owner,reference(owner),nullptr);
                if (u.report) u.report("Real-time battles: free movement on NPC field");
            }
        }
        // Scale just the shared ally group, keeping all portraits, HP,
        // touch hitboxes and skill callbacks in the same hierarchy.
        auto views=u.call(find,nullptr,{partyViews});
        auto count=Unity::read<uintptr_t>(views,24);
        if (!count || count>3) return;
        auto view=Unity::read<Object>(views,32);
        auto child=view ? u.call(componentTr,view) : nullptr;
        auto group=child ? u.call(parent,child) : nullptr;
        if (!group || u.failed) return;
        struct Rect { float x,y,w,h; };
        auto size=u.value<Rect>(u.call(rect,group));
        if (size.w<900 || size.w>1500 || size.h<100 || size.h>270) return;
        originalScale=u.value<Vec3>(u.call(scale,group));
        originalPos=u.value<Point>(u.call(anchored,group));
        if (!(originalScale.x>.1f && originalScale.y>.1f && originalPos.y>0)) return;
        bar=u.gchandle_new(group,0);
        if (!bar) return;
        const float shrink=.74f;
        u.set(setScale,group,Vec3{originalScale.x*shrink,originalScale.y*shrink,originalScale.z});
        u.set(setAnchored,group,Point{originalPos.x-32,originalPos.y*shrink-10});
    }

    void frame(const Display &state) {
        const auto number=state.wave;
        if (u.failed || !number) { restore(); return; }
        if (wave!=number) setup(number);
        cleared |= state.cleared;
        carryFormation = state.transitioning;
        basic(state);
        // A party switch can re-enable the rail's two contact meshes.
        for (const auto &lane : lanes) if (lane.field)
            for (auto h : lane.edges) {
                auto edge=get(h);
                if (edge && u.value<bool>(u.call(colliderOn,edge))) u.set(setCollider,edge,false);
            }
        motion={};
        paceRequested=false;
        if (radius>0 && !u.failed && !state.cleared && !spread) spreadEnemies();
        if (radius>0 && !u.failed && !state.cleared) keepOnField(state);
        if (!motion.player) dodging=false;
        if (!paceRequested) stopStep();
        if (u.failed) restore();
    }
};
} // namespace bunker::battle
