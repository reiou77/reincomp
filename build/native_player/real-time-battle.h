// Global and JP 3.7.1, ARM64. Keep Unity's native battle state machines,
// skill effects and results. Schedule manual actions and time enemy contacts.
#pragma once
#include "../../game/guest.h"
#include <fstream>
#include "external-player.h"
#include "../../host/real_time_battle.h"
#include "../../host/mod_tactics.h"

namespace real_time_battle {
using namespace bunker::battle;

extern "C" Memory *GAME_SUB(82a5f604)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(832852c4)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(82bb1d8c)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(832852d4)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(82c96430)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(8324bb4c)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(83e713b0)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(8324ecc8)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(8324c17c)(State &,addr_t,Memory *);

using Exchange = void (*)(const Display *,Input *);
static Exchange exchange;
using View = void (*)(const Display *,MotionSample *);
static View draw;
static Id lastTarget;
static Battle fight;
static unsigned wave;
static unsigned sceneId;
static uint64_t nextWaveUntil;
static bool waveCleared;
static int lastFrame;
static bool enabled;
static bool steering;
static Footwork feet;
static addr_t conductor;
static thread_local addr_t switchTo, scheduled;
static thread_local bool dequeued;

template<typename... Args>
static void trace(const char *event, Args... values) {
    static const bool verbose = std::getenv("REINCOMP_TRACE_REAL_TIME") != nullptr;
    if (verbose) if (auto log = std::fopen("real-time-battle.log","a")) {
        std::fprintf(log,"%llu %u %d %s",static_cast<unsigned long long>(GetTickCount64()),wave,fight.tick,event);
        (std::fprintf(log," %lld",static_cast<long long>(values)),...);
        std::fputc('\n',log);
        std::fclose(log);
    }
}

static addr_t field(addr_t pc,addr_t data) { return threads->Run(pc,{data,0}); }
static addr_t get(addr_t pc) { return threads->Run(pc,{0}); }
static Id hash(addr_t actor) { return actor ? Id(field(GAME_PC(83e6e17c),actor)) : 0; }
static addr_t controlled() { return get(GAME_PC(82c967a4)); }

static Memory *returnValue(State &s, Memory *memory, addr_t value) {
    s.gpr.x0.qword = value;
    s.gpr.pc.qword = s.gpr.x30.qword;
    return memory;
}

// Never substitute a party member when the engine itself is handling a death.
static Memory *selectActor(State &s,addr_t pc,Memory *memory) {
    if (switchTo && s.gpr.x30.qword == GAME_PC(82c96330))
        return returnValue(s,memory,switchTo);
    return GAME_SUB(82c96430)(s,pc,memory);
}

// SkillAIRequest normally sends a second, automatic skill request for the
// player if Auto is enabled. Manual requests use a different entry point.
static Memory *skillAI(State &s,addr_t pc,Memory *memory) {
    if (GetCurrentThreadId() == owner && enabled && s.gpr.x30.qword == GAME_PC(82a5f9a0) &&
        s.gpr.x0.qword == controlled())
        return returnValue(s,memory,0);
    return GAME_SUB(8324bb4c)(s,pc,memory);
}

// Let a manual attack start while a different actor waits to cast. Only
// hide the queued skill from this one call to CalculatorOrder.PlayActorOrder.
// The queue and the skill's original targets stay intact.
static Memory *peekImmediate(State &s,addr_t pc,Memory *memory) {
    if (scheduled && s.gpr.x30.qword==GAME_PC(8324ab7c))
        return returnValue(s,memory,0);
    return GAME_SUB(832852d4)(s,pc,memory);
}

// Still consume one entry from the game's default queue, so its ordinary
// refill, status and death bookkeeping continue. Interrupt and active skills
// bypass this function. Only a successful pop spends the attack input.
static Memory *chooseAttacker(State &s,addr_t pc,Memory *memory) {
    memory = GAME_SUB(832852c4)(s,pc,memory);
    if (scheduled && s.gpr.pc.qword == GAME_PC(8324acb0) && s.gpr.x0.qword) {
        s.gpr.x0.qword = scheduled;
        dequeued = true;
    }
    return memory;
}

// The native default-skill table has parallel attack and probability slots,
// ordered by hit count. Start immediately with one hit and extend only
// after the player has held through the preceding motion.
static Memory *basicVariant(State &s,addr_t pc,Memory *memory) {
    const auto slots=s.gpr.x1.qword;
    const bool manual=scheduled && dequeued && slots && hash(scheduled)==fight.control;
    const int size=manual ? field_metadata::read<int>(slots+0x18) : 0;
    int index=-1;
    if (size>0 && size<=32) {
        index=std::min(fight.chain,size-1);
        while (index>=0 && !field_metadata::read<addr_t>(slots+32+index*8)) --index;
    }
    // Consume the ordinary roll to keep the game's random sequence intact.
    memory=GAME_SUB(82bb1d8c)(s,pc,memory);
    if (index>=0 && s.gpr.pc.qword==GAME_PC(8324aea0)) {
        trace("variant",fight.control,index,size);
        s.gpr.x0.qword=index;
    }
    return memory;
}

// CalculateAttack normally subtracts HP while building the hit list,
// before the animation even starts. Delay only the controlled fighter's
// damage. The hit token is an identity, never dereferenced across frames.
static void prepareHit(State &s) {
    if (GetCurrentThreadId()!=owner || !enabled || s.gpr.x30.qword!=GAME_PC(83241b5c)) return;
    const auto info=s.gpr.x21.qword;
    const int damage=int(s.gpr.x2.qword);
    if (!info || damage<=0 || !field_metadata::read<uint8_t>(info+0x18)) return;
    const Id from=field_metadata::read<Id>(info+0x10), to=field_metadata::read<Id>(info+0x14);
    if (to!=hash(s.gpr.x1.qword) || damage!=field_metadata::read<int>(info+0x28)) return;
    if (from==fight.control) {
        fight.track(info,from,to);
        // Scale the hit record with the original damage call. Leave
        // damage application, defeat and quest bookkeeping to the game.
        const auto *enemy=fight.clock(to);
        if (enemy && !enemy->ally && enemy->brokenUntil>fight.tick) {
            const int raw=int(s.gpr.x3.qword);
            const int power=Battle::bonus(damage), unclamped=Battle::bonus(std::max(raw,damage));
            std::memcpy(reinterpret_cast<void *>(info+0x28),&power,sizeof power);
            std::memcpy(reinterpret_cast<void *>(info+0x2c),&unclamped,sizeof unclamped);
            s.gpr.x2.qword=power;
            s.gpr.x3.qword=unclamped;
            trace("break-hit",from,to,damage,power);
        }
        return;
    }
    if (fight.defer(info,from,to,damage)) {
        trace("windup",from,to,damage);
        s.gpr.x2.qword=0;
    }
}

static void land(const Battle::Hit &hit) {
    auto map=get(GAME_PC(8327fa5c));
    auto actor=map ? threads->Run(GAME_PC(8328395c),{map,hit.to,0}) : 0;
    auto status=actor ? get(GAME_PC(83281498)) : 0;
    if (!status) return;
    int hp=int(field(GAME_PC(83e7608c),actor));
    if (hp<=0) return;
    auto amount=addr_t(std::min(hit.damage,hp));
    threads->Run(GAME_PC(832478e4),{status,actor,amount,amount,0,1,0});
    trace("land",hit.from,hit.to,hp,field(GAME_PC(83e7608c),actor));
}

// Use the same bounded, pause-aware advance as the cooltime dispatcher.
// Its next update handles ready events, the HUD and queued casts.
static void rewardEvade(Id player) {
    const auto manager=get(GAME_PC(8327e464));
    const auto list=manager ? field(GAME_PC(8328983c),manager) : 0;
    if (!list) return;
    const auto array=field_metadata::read<addr_t>(list+0x10);
    const auto count=field_metadata::read<int>(list+0x18);
    if (!array || count<=0 || count>256 || field_metadata::read<addr_t>(array+0x18)<unsigned(count)) return;
    for (int i=0;i<count;++i) {
        const auto skill=field_metadata::read<addr_t>(array+32+i*8);
        if (!skill || Id(field(GAME_PC(83b11b1c),skill))!=player) continue;
        const int maximum=int(field(GAME_PC(83b11d5c),skill));
        if (maximum<=0 || maximum>100000000) continue;
        const int advance=std::max(1,maximum/10);
        threads->Run(GAME_PC(82c8aa08),{skill,addr_t(advance),0});
        trace("charge",player,advance,maximum);
    }
}

// The animation publishes one list per impact. Consume each hit once,
// even when multiple listeners ask for the action key in the same frame.
static void impactList(addr_t action) {
    if (GetCurrentThreadId()!=owner || !enabled || !action) return;
    const auto list=field_metadata::read<addr_t>(action+0x10);
    if (!list) return;
    auto n=field_metadata::read<int>(list+0x18);
    auto items=field_metadata::read<addr_t>(list+0x10);
    if (!items || n<=0 || n>256 || field_metadata::read<int>(items+0x18)<n) return;
    for (int i=0;i<n;++i) {
        const auto info=field_metadata::read<addr_t>(items+32+i*8);
        if (!info) continue;
        const Id from=field_metadata::read<Id>(info+0x10),to=field_metadata::read<Id>(info+0x14);
        if (fight.contact(info,from,to)) {
            auto *enemy=fight.clock(to);
            trace("contact",from,to,enemy->stagger,enemy->brokenUntil,fight.impactStrength);
            continue;
        }
        const auto hit=fight.take(info);
        if (!hit.token) continue;
        fight.learn(hit);
        if (!fight.evading(hit.to) || field_metadata::read<Id>(info+0x10)!=hit.from ||
            field_metadata::read<Id>(info+0x14)!=hit.to || field_metadata::read<int>(info+0x1c)!=2) {
            land(hit);
            continue;
        }
        // Report a miss to the normal reaction, damage-number and hit FX
        // listeners. Leave references and other actors' results untouched.
        std::memset(reinterpret_cast<void *>(info+0x18),0,1); // IsHit
        // Power, UnClampedPower, RatioOfDamageToMaxHp and IsCritical.
        std::memset(reinterpret_cast<void *>(info+0x28),0,3*sizeof(int32_t)+1);
        if (fight.perfectEvade(hit.to)) {
            trace("perfect",hit.to,hit.from);
            rewardEvade(hit.to);
        }
        trace("evade",hit.from,hit.to,hit.damage);
    }
}
static void impactKey(State &s) { impactList(s.gpr.x0.qword); }
static void impactListener(State &s) { impactList(s.gpr.x1.qword); }
static void flowChanged(State &s) {
    if (GetCurrentThreadId()!=owner || !enabled) return;
    const auto actor = s.gpr.x1.qword;
    if (actor && s.gpr.x30.qword==GAME_PC(82a5f7c8)) {
        const Id id = hash(actor);
        fight.reserve(id);
        trace("reserve",id);
    } else if (!actor && s.gpr.x30.qword==GAME_PC(833cf354)) {
        const Id id = hash(field(GAME_PC(8315c1cc),s.gpr.x0.qword));
        // Some nonvisual flows don't dispatch a timeline event.
        for (auto &h:fight.hits) if (h.token && h.from==id) {
            trace("fallback",id,h.to);
            land(fight.take(h.token));
        }
        fight.release(id);
        trace("release",id);
    }
}

static void playing(State &s) {
    if (GetCurrentThreadId()!=owner || !enabled || s.gpr.x30.qword!=GAME_PC(833c194c)) return;
    const Id id = hash(s.gpr.x2.qword);
    SkillShot shot = SkillShot::None;
    // SkillActFlowManager.Play(parameterSkill, fromParameterActor, ...).
    // Read the actual cast here, after queueing, cancellation and targeting.
    // SkillHash._battleSkillType holds the category and one-based slot.
    if (id && id==fight.control && s.gpr.x1.qword) {
        const auto skill = field(GAME_PC(83b1175c),s.gpr.x1.qword);
        const auto type = skill ? field_metadata::read<addr_t>(skill+0x18) : 0;
        if (type) shot = skillShot(field_metadata::read<int>(type+0x10),field_metadata::read<int>(type+0x14));
    }
    const auto *c=fight.clock(id);
    const Id move=c && !c->ally && s.gpr.x1.qword ?
        Id(field(GAME_PC(83b127c0),s.gpr.x1.qword)) : 0;
    fight.playing(id,shot,move);
    trace("play",id,int(shot));
}

// IsEnablePublishEventActorDoSkill normally waits for each target's
// entire attack to finish. Only relax its *target* check for opposing
// basics. The caster check, team death, counters and specials stay native.
static Memory *targetAttacking(State &s,addr_t pc,Memory *memory) {
    if (s.gpr.x30.qword==GAME_PC(8324ea5c) && GetCurrentThreadId()==owner && enabled) {
        const auto target = s.gpr.x0.qword;
        const Id from = hash(s.gpr.x24.qword), to = hash(target);
        if (fight.exchanging(from,to) && field(GAME_PC(83e7608c),target)) {
            trace("exchange",from,to);
            return returnValue(s,memory,0);
        }
    }
    return GAME_SUB(83e713b0)(s,pc,memory);
}

// A nonlethal flinch must not interrupt the other attacker's timeline.
// Keep HP changes, effects, death and cleanup on the native path.
static Memory *damageMotion(State &s,addr_t pc,Memory *memory) {
    if (GetCurrentThreadId()==owner && enabled && (s.gpr.x7.qword&1) && s.gpr.x3.qword && s.gpr.x4.qword) {
        const Id to = hash(s.gpr.x3.qword);
        const Id from = Id(field(GAME_PC(83b11b1c),s.gpr.x4.qword));
        if (fight.exchanging(from,to)) {
            trace("trade-hit",from,to,field(GAME_PC(83e7608c),s.gpr.x3.qword));
            return returnValue(s,memory,0);
        }
    }
    return GAME_SUB(8324ecc8)(s,pc,memory);
}


// The only managed references in this roster live on the stack for this
// synchronous update. The scheduler keeps actor hashes across frames.
struct LiveRoster : Roster {
    addr_t parameters[maxActors]{};
    bool livingAlly = false, livingEnemy = false;

    addr_t actor(Id id) const {
        auto *a = find(id);
        return a ? parameters[a-members.data()] : 0;
    }

    int percentage(Id id) const {
        const auto data = actor(id);
        if (!data) return 0;
        const int maximum = int(field(GAME_PC(83e75c74),data));
        const int hp = int(field(GAME_PC(83e7608c),data));
        return maximum>0 && hp>0 ? int(std::clamp<int64_t>(100LL*hp/maximum,1,100)) : 0;
    }

    Id lockOn(Id player,bool cycle) const {
        const auto self = actor(player);
        const auto party = self ? field(GAME_PC(83e6ee90),self) : 0;
        if (!party) return 0;
        const Id active = field(GAME_PC(83b10f44),party) ? Id(field(GAME_PC(83b11064),party)) : 0;
        const Id next = tactics().target(fight,*this,active,cycle);
        // Use the same selection and change notification as a tap on the
        // enemy HUD. Some scripted encounters provide no target callback.
        if (next && active!=next && field(GAME_PC(83b11184),party))
            threads->Run(GAME_PC(8324d950),{party,next,0});
        return field(GAME_PC(83b10f44),party) ? Id(field(GAME_PC(83b11064),party)) : 0;
    }

    bool read() {
        const addr_t manager = get(GAME_PC(8327fa5c));
        if (!manager) return false;
        // ManagerActor.GetParameterActors -> List<ParameterActor>, in the
        // same order used by BattleSetupActorOrderDefaultSkill.OnStateBegin.
        auto list = field_metadata::read<addr_t>(manager+0x10);
        if (!list) return false;
        count = field_metadata::read<int>(list+0x18);
        auto array = field_metadata::read<addr_t>(list+0x10);
        if (!array || count<=0 || count>maxActors ||
            field_metadata::read<addr_t>(array+0x18)<unsigned(count)) return false;
        for (int i=0; i<count; ++i) {
            auto actor = parameters[i] = field_metadata::read<addr_t>(array+0x20+8*i);
            if (!actor) return false;
            auto &a = members[i];
            a.id = hash(actor);
            a.ally = field(GAME_PC(82c96980),actor) != 0;
            a.slot = int(field(GAME_PC(83e6e4fc),actor));
            a.agility = int(field(GAME_PC(83e770ec),actor));
            const bool alive = field(GAME_PC(83e6e74c),actor) && field(GAME_PC(83e7608c),actor);
            if (alive) (a.ally ? livingAlly : livingEnemy) = true;
            a.active = alive && field(GAME_PC(83e6ea08),actor) && !field(GAME_PC(83e6eba4),actor);
            a.busy = field(GAME_PC(83e713b0),actor) || field(GAME_PC(83e7aba0),actor);
            if (!a.id || find(a.id)!=&a || (a.ally && (a.slot<1 || a.slot>3))) return false;
        }
        return true;
    }
};

static bool tutorial() {
    auto container = get(GAME_PC(8327fd68));
    // Avoid calling the lazy getter, which would create a manager on demand.
    auto manager = container ? field_metadata::read<addr_t>(container+0x148) : 0;
    return manager && field_metadata::read<addr_t>(manager+0x18);
}

static void selectPortrait(int index) {
    static int last = 0;
    if (index==last) return;
#ifdef _WIN32
    static auto select = reinterpret_cast<void (*)(int)>(
        GetProcAddress(GetModuleHandleW(L"GameAssembly.dll"),"DesktopBattleSelection"));
#else
    static auto select = DesktopBattleSelection;
#endif
    if (select) {
        select(index);
        trace("portrait",index);
    }
    last = index;
}

static bool freeMovement() {
    if (!steering || !feet.sample.player || feet.sample.stepping ||
        feet.sample.player!=fight.control || fight.preparing==fight.control) return false;
    const auto *c=fight.clock(fight.control);
    return c && !c->flows && fight.tick-c->dodgeAt>=dashDuration;
}

// Only the free-run mover's call to Move. Leave follow, attack, knockback
// and the field explorer using the movement level requested by the game.
static void gait(State &s) {
    if (s.gpr.x30.qword!=GAME_PC(82c029c8) || GetCurrentThreadId()!=owner || !freeMovement() || !feet.moving) return;
    const auto actor=controlled();
    const auto ctrl=s.gpr.x0.qword;
    if (!actor || !ctrl || field(GAME_PC(83e78e58),actor)!=ctrl) return;
    const int level=feet.level(fight.tick);
    // The normal mover enables strafing for level 1 and disables it for
    // level 2. A walk accelerating into a run should face travel instead.
    if ((s.gpr.x1.qword==1)!=feet.close)
        threads->Run(GAME_PC(82d5d8ac),{ctrl,addr_t(feet.close),0});
    s.gpr.x1.qword=level;
    trace("gait",fight.control,level,feet.close,int(feet.sample.distance*100));
}

// Use the selected enemy for the native turn and strafe blend, instead
// of the centre of the enemy group. The original returns a float3.
static Memory *faceTarget(State &s,addr_t pc,Memory *memory) {
    const auto caller=s.gpr.x30.qword;
    if ((caller==GAME_PC(82c02924) || caller==GAME_PC(82c0974c)) &&
        GetCurrentThreadId()==owner && freeMovement() && feet.close &&
        s.gpr.x0.qword && s.gpr.x0.qword==controlled()) {
        const auto goal=feet.sample.goal;
        std::memcpy(&s.simd.v[0],&goal.x,4);
        std::memcpy(&s.simd.v[1],&goal.y,4);
        std::memcpy(&s.simd.v[2],&goal.z,4);
        s.gpr.pc.qword=caller;
        return memory;
    }
    return GAME_SUB(8324c17c)(s,pc,memory);
}

// CalculatorActor.PlayStepToSkillTarget compares the gap beyond the
// skill's reach with this threshold. Preserve the native capsule checks,
// completion callback, hit timing and the no-step branch at contact.
static void approach(State &s) {
    if (GetCurrentThreadId()!=owner || !steering || !s.gpr.x0.qword || s.gpr.x3.qword) return;
    const auto *c=fight.clock(fight.control);
    if (!c || !c->basic || !c->flows || Id(field(GAME_PC(83b11b1c),s.gpr.x0.qword))!=fight.control) return;
    float normal;
    std::memcpy(&normal,&s.simd.v[0],4);
    const float threshold=Footwork::approach(normal);
    std::memcpy(&s.simd.v[0],&threshold,4);
    trace("approach",fight.control,int(normal*100),int(threshold*100));
}

// Ease only the start and brake of ordinary locomotion. Steady travel
// and native steps retain their original displacement per animation frame.
static void locomotion(State &s) {
    if (s.gpr.x30.qword!=GAME_PC(82d5fc64) || GetCurrentThreadId()!=owner || !freeMovement()) return;
    const float weight=feet.weight(fight.tick);
    if (weight==1.f || fight.tick-feet.changed>3) return;
    const auto actor = controlled();
    const auto controller = s.gpr.x19.qword;
    if (!actor || controller!=field(GAME_PC(83e78e58),actor) || !field(GAME_PC(82d5d66c),controller)) return;
    float scale;
    std::memcpy(&scale,&s.simd.v[0],sizeof scale);
    scale *= weight;
    std::memcpy(&s.simd.v[0],&scale,sizeof scale);
}

static void hide() {
    steering = false;
    feet={};
    selectPortrait(0);
    if (exchange) exchange(nullptr,nullptr);
    if (draw) draw(nullptr,nullptr);
    lastTarget = 0;
    fight.bufferedUntil = 0;
    fight.shot = SkillShot::None;
}

static bool configured();

static void begin(addr_t instance, addr_t battle, unsigned number, int frame) {
    hide();
    nextWaveUntil=0;
    waveCleared=false;
    conductor = instance;
    wave = number;
    fight = {};
    lastFrame = frame-1;
    // Latch the Mods switch once per wave. Never change schedulers in the
    // middle of a skill, even if the player edits the setting mid-battle.
    if (!configured()) {
        enabled=false;
        trace("stock");
        return;
    }
    const auto story = get(GAME_PC(83281094));
    const auto type = field(GAME_PC(83e825d8),battle);
    // Ordinary main, sub, event, extra and side quests. Keep PvP, Big Hunt,
    // the viewer, tutorials and automatic repeat runs on the original path.
    enabled = supported(Story(story),unsigned(type),field(GAME_PC(83e80250),battle),
                        get(GAME_PC(832806fc)),tutorial());
    if (enabled) fight.capacity=unsigned(field(GAME_PC(83e806fc),battle));
    sceneId=unsigned(field(GAME_PC(83e81dc4),battle));
    trace(enabled?"begin":"stock",sceneId,story,type,frame,fight.capacity);
    if (enabled && (tactics().size || tactics().techniques.enabled)) {
        unsigned slots=0;
        for (int i=0;i<4;++i) if (tactics().techniques.moves[i].count) slots|=1u<<i;
        trace("external",tactics().size,tactics().scoped,slots);
    }
}

static Memory *update(State &s,addr_t pc,Memory *memory) {
    auto original = [&]{return GAME_SUB(82a5f604)(s,pc,memory);};
    if (GetCurrentThreadId()!=owner || s.gpr.x30.qword!=GAME_PC(82a5fdc0)) return original();
    if (!exchange) {
#ifdef _WIN32
        exchange = reinterpret_cast<Exchange>(GetProcAddress(GetModuleHandleW(L"EngineCalls.dll"),"RealTimeBattleFrame"));
        draw = reinterpret_cast<View>(GetProcAddress(GetModuleHandleW(L"GameAssembly.dll"),"RealTimeBattleHud"));
#else
        exchange = RealTimeBattleFrame;
        draw = RealTimeBattleHud;
#endif
        if (!exchange) return original();
    }
    const auto battle = get(GAME_PC(832784f4));
    if (!battle) return original();
    const auto self = s.gpr.x0.qword;
    const auto number = unsigned(field(GAME_PC(83e80560),battle));
    const auto frame = int(get(GAME_PC(83280df8)));
    if (conductor!=self || wave!=number || frame<lastFrame) begin(self,battle,number,frame);
    if (!enabled) return original();
    const int elapsed = std::clamp(frame-lastFrame,0,4);
    lastFrame = frame;
    const bool interrupt = get(GAME_PC(8324ace4)) != 0;
    if (get(GAME_PC(83280b80)) || field(GAME_PC(83e81934),battle) || !field(GAME_PC(83e821ec),battle) ||
        field(GAME_PC(83e828b4),battle) || field(GAME_PC(83e81374),battle)==3) {
        hide();
        return original();
    }

    LiveRoster r;
    const addr_t current = controlled();
    const Id focus = hash(current);
    if (!r.read() || !r.find(focus)) {
        hide();
        trace("no-roster",focus);
        return original();
    }
    const int running = int(field(GAME_PC(83e826f8),battle));
    if (!running) {
        // Covers an engine cancellation that disposed a flow without resetting it.
        fight.preparing = 0;
        fight.hits = {};
        fight.outgoing = {};
        for (auto &c : fight.clocks) c.flows = 0;
    }
    tactics().advance(fight,r,focus,elapsed,wave,[&](Id id){ return r.percentage(id); });
    const auto orders = get(GAME_PC(8327fb94));
    if (!orders) return original();
    const auto immediate = interrupt ? 0 : field(GAME_PC(832852d4),orders);
    const Id source = immediate ? Id(field(GAME_PC(83b11b1c),immediate)) : 0;
    const auto *caster = r.find(source);
    const auto *clock = fight.clock(source);
    const bool hostile = caster && caster->active && !caster->ally;
    if (hostile && !clock->flows) tactics().announce(fight,*caster);
    auto display = fight.display(r,wave,running,source,lastTarget);
    display.cleared = !r.livingEnemy;
    tactics().techniques.populate(display,fight.tick);
    waveCleared=display.cleared && r.livingAlly;
    Input input;
    exchange(&display,&input);
    external_mods::battle(display,input);
    if (!display.cleared) tactics().techniques.apply(input,fight.tick);
    if (input.techniques) trace("technique",input.techniques>>5,tactics().techniques.index+1);
    steering = !input.cancel && (r.livingEnemy || display.transitioning) && r.livingAlly;
    if (input.change && !input.cancel && r.livingEnemy && r.livingAlly) {
        const Id next = r.neighbour(focus,input.change);
        if (next) {
            switchTo = r.actor(next);
            field(GAME_PC(82c962a0),current);
            switchTo = 0;
            fight.select(hash(controlled()));
            if (focus!=fight.control && fight.tagged(lastTarget)) trace("tag",fight.control,lastTarget);
            trace("switch",focus,next,fight.control);
        }
    }
    selectPortrait(r.presenter(fight.control));
    const auto player = r.find(fight.control);
    tactics().suggest(fight,r,input);
    if (player && player->active && fight.input(input)) trace("dodge",fight.control,display.warning);
    const Id target = r.lockOn(fight.control,input.cycle && !input.cancel);
    if (target!=lastTarget || input.cycle) trace("target",lastTarget,target,input.cycle);
    lastTarget = target;
    if (draw) {
        auto hud = fight.display(r,wave,running,source,target);
        hud.target = target;
        hud.health = r.percentage(fight.control);
        hud.targetHealth = r.percentage(target);
        hud.pad = input.pad;
        hud.cleared = !r.livingEnemy;
        tactics().techniques.populate(hud,fight.tick);
        if (hud.recover && !display.recover) trace("recover",fight.control,hud.contactAt);
        MotionSample motion;
        if (!steering) hud.steerable=false;
        draw(&hud,&motion);
        feet.update(motion,wave,fight.control,target,fight.tick,input);
    }
    if (input.attack) trace("press",fight.control,display.ready);
    if (fight.tick%60==1) trace("state",fight.control,running,fight.incoming,display.warning,display.ready);
    const bool request = field(GAME_PC(83e811c8),battle)!=0;
    // Non-roster casts such as companion skills have no personal clock.
    if (immediate && !caster && (fight.preparing || running>=maxActions))
        return returnValue(s,memory,0);
    if (interrupt || (immediate && !caster)) {
        if (!request && !running) threads->Run(GAME_PC(83e8125c),{battle,1,0});
        return original();
    }
    // Two commands for the same actor share DoSkillIsReceived and its
    // target list. Wait for release, even when a skill is already queued.
    if (immediate && !fight.preparing && running<maxActions && !clock->flows &&
        (!hostile || fight.tick>=fight.strikeAt) && (hostile || request || !running)) {
        if (!request) threads->Run(GAME_PC(83e8125c),{battle,1,0});
        memory = original();
        if (clock->flows) {
            if (hostile) tactics().started(fight,*caster,false);
            trace("special",source,running,hostile);
        }
        return memory;
    }
    // A lethal hit can precede the wave-end callback by several updates.
    if (!r.livingAlly || !r.livingEnemy) return returnValue(s,memory,0);
    const auto choice = tactics().prefer(fight,r,fight.choose(r,running,source,target));
    if (!choice || !field(GAME_PC(83285354),orders)) return returnValue(s,memory,0);
    if (immediate) trace("pending",source,choice);
    if (!request) threads->Run(GAME_PC(83e8125c),{battle,1,0});
    dequeued = false;
    scheduled = r.actor(choice);
    memory = original();
    scheduled = 0;
    if (dequeued) {
        tactics().started(fight,*r.find(choice));
        trace("attack",choice,fight.control,running,request);
    }
    return memory;
}

static bool configured() {
    bool local=std::getenv("REINCOMP_LOCAL_STORIES")!=nullptr;
#ifdef _WIN32
    const auto root = _wgetenv(L"REINCOMP_PLAYER_DATA");
    if (!root) return false;
    const auto path=std::filesystem::path(root)/"server";
    tactics().load(local?path:std::filesystem::path{});
    const bool remote=std::getenv("REINCOMP_PLAY_REMOTE")!=nullptr;
    const auto player=external_read_player((local||remote)?_wfopen((path/(remote?"remote-player.conf":"external-player.conf")).c_str(),L"r"):nullptr);
    std::ifstream config(path/"real_time_battles.conf");
#else
    const auto root = std::getenv("REINCOMP_PLAYER_DATA");
    if (!root || !*root) return false;
    const auto path=std::string(root)+"/save/real_time_battles.conf";
    tactics().load(local?std::filesystem::path(path).parent_path():std::filesystem::path{});
    const auto player=external_player((local || std::getenv("REINCOMP_PLAY_REMOTE"))?path.c_str():nullptr);
    std::ifstream config(path);
#endif
    if (tactics().scoped || tactics().techniques.enabled) return true;
    if (player.real_time>=0) return player.real_time!=0;
    std::string setting;
    return std::getline(config,setting) && setting=="enabled=on";
}

static void destroyed(State &s) {
    if (GetCurrentThreadId()!=owner || s.gpr.x0.qword!=conductor) return;
    trace("end");
    if (enabled && waveCleared && wave<fight.capacity) nextWaveUntil=GetTickCount64()+8000;
    enabled = false;
    conductor = 0;
    hide();
}

// IsPlayCondition is the wave banner's constant-true predicate. Leave
// the first intro, asset loading, victory events and spawn logic intact.
static Memory *waveBanner(State &s,addr_t,Memory *memory) {
    if (GetCurrentThreadId()==owner && nextWaveUntil && GetTickCount64()<nextWaveUntil) {
        const auto battle=get(GAME_PC(832784f4));
        if (battle && field(GAME_PC(83e81dc4),battle)==sceneId &&
            field(GAME_PC(83e80560),battle)==wave+1) {
            trace("skip-banner",wave+1);
            return returnValue(s,memory,0);
        }
    }
    return returnValue(s,memory,1);
}

static constexpr bunker_events::Adaptation adaptations[] = {
    {GAME_PC(82a5f604),"battleOrder",update,nullptr},
    {GAME_PC(832852c4),"battleAttacker",chooseAttacker,nullptr},
    {GAME_PC(82bb1d8c),"battleVariant",basicVariant,nullptr},
    {GAME_PC(832478e4),"battlePrepareHit",nullptr,prepareHit},
    {GAME_PC(832ccfe8),"battleImpact",nullptr,impactKey},
    {GAME_PC(8386ea64),"battleHitListener",nullptr,impactListener},
    {GAME_PC(832852d4),"battleImmediate",peekImmediate,nullptr},
    {GAME_PC(82c96430),"battleSwitch",selectActor,nullptr},
    {GAME_PC(8324bb4c),"battleSkillAI",skillAI,nullptr},
    {GAME_PC(83e713b0),"battleTarget",targetAttacking,nullptr},
    {GAME_PC(8324ecc8),"battleMotion",damageMotion,nullptr},
    {GAME_PC(84d866e8),"battleLocomotion",nullptr,locomotion},
    {GAME_PC(82d51d64),"battleGait",nullptr,gait},
    {GAME_PC(8324c17c),"battleFacing",faceTarget,nullptr},
    {GAME_PC(82c95508),"battleApproach",nullptr,approach},
    {GAME_PC(83163874),"battleFlow",nullptr,flowChanged},
    {GAME_PC(8386e230),"battlePlaying",nullptr,playing},
    {GAME_PC(8334bdd4),"battleWaveBanner",waveBanner,nullptr},
    {GAME_PC(82a60074),"battleEnd",nullptr,destroyed}
};
static void install() {
    for (const auto &a:adaptations) {
        if (a.entry) recomp::AddGuestDirectEntry(a.address,a.entry);
        else recomp::AddGuestProbe(a.address,a.probe);
    }
}
} // namespace real_time_battle
