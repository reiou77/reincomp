// Global 3.7.1, ARM64. Interpose on the order conductor, leaving the Unity
// state machines, skill selection, skill playback and battle results intact.
#pragma once
#include "../../game/guest.h"
#include <fstream>
#include "../../host/real_time_battle.h"

namespace real_time_battle {
using namespace bunker::battle;

extern "C" Memory *GAME_SUB(82a5f604)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(832852c4)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(832852d4)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(82c96430)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(8324bb4c)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(83e713b0)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(8324ecc8)(State &,addr_t,Memory *);

using Exchange = void (*)(const Display *,Input *);
static Exchange exchange;
using View = void (*)(const Display *);
static View draw;
static Id lastTarget;
static Battle fight;
static unsigned wave;
static int lastFrame;
static bool enabled;
static bool steering;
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

static void flowChanged(State &s) {
    if (GetCurrentThreadId()!=owner || !enabled) return;
    const auto actor = s.gpr.x1.qword;
    if (actor && s.gpr.x30.qword==GAME_PC(82a5f7c8)) {
        const Id id = hash(actor);
        fight.reserve(id);
        trace("reserve",id);
    } else if (!actor && s.gpr.x30.qword==GAME_PC(833cf354)) {
        const Id id = hash(field(GAME_PC(8315c1cc),s.gpr.x0.qword));
        fight.release(id);
        trace("release",id);
    }
}

static void playing(State &s) {
    if (GetCurrentThreadId()!=owner || !enabled || s.gpr.x30.qword!=GAME_PC(833c194c)) return;
    const Id id = hash(s.gpr.x2.qword);
    fight.playing(id);
    trace("play",id);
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

static void evade(State &s) {
    if (GetCurrentThreadId()!=owner || !enabled || s.gpr.x30.qword!=GAME_PC(834f5fc8) || s.gpr.x1.qword) return;
    const addr_t computer = s.gpr.x0.qword;
    const addr_t target = field(GAME_PC(83870190),computer);
    const Id victim = hash(target);
    if (!fight.clock(victim)) return;
    const addr_t attacker = field(GAME_PC(838701fc),computer);
    if (!attacker || field(GAME_PC(82c96980),attacker)) return;
    const Id source = hash(attacker);
    trace("check",source,victim,fight.control);
    if (!fight.avoids(source,victim)) return;
    // Damage is calculated ahead of the animation, sometimes for several
    // contacts at once. Return the game's own evade result for each check.
    s.gpr.x1.qword = 1;
    fight.clock(victim)->evadedAt = fight.tick;
    trace("evade",source,victim,field(GAME_PC(83e7608c),target));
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
        const Id next = enemy(active,cycle);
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

// ActorController.FixedProcess multiplies locomotion velocity by a scalar
// before applying battle-specific speed adjustments, collisions and bounds.
// Scale that one operation, never the controller's animation playback speed.
static void dash(State &s) {
    if (s.gpr.x30.qword!=GAME_PC(82d5fc64) || GetCurrentThreadId()!=owner || !steering) return;
    auto *c = fight.clock(fight.control);
    if (!c || fight.tick-c->dodgeAt>=dashDuration) return;
    const auto actor = controlled();
    const auto controller = s.gpr.x19.qword;
    if (!actor || controller!=field(GAME_PC(83e78e58),actor) || !field(GAME_PC(82d5d66c),controller)) return;
    float scale;
    std::memcpy(&scale,&s.simd.v[0],sizeof scale);
    trace("dash",fight.control,fight.tick-c->dodgeAt,int(scale*100));
    scale *= 2.8f;
    std::memcpy(&s.simd.v[0],&scale,sizeof scale);
}

static void hide() {
    steering = false;
    selectPortrait(0);
    if (exchange) exchange(nullptr,nullptr);
    if (draw) draw(nullptr);
    lastTarget = 0;
    fight.bufferedUntil = 0;
}

static bool configured();

static void begin(addr_t instance, addr_t battle, unsigned number, int frame) {
    hide();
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
    trace(enabled?"begin":"stock",field(GAME_PC(83e81dc4),battle),story,type,frame);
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
        for (auto &c : fight.clocks) c.flows = 0;
    }
    fight.advance(r,focus,elapsed);
    const auto orders = get(GAME_PC(8327fb94));
    if (!orders) return original();
    const auto immediate = interrupt ? 0 : field(GAME_PC(832852d4),orders);
    const Id source = immediate ? Id(field(GAME_PC(83b11b1c),immediate)) : 0;
    const auto *caster = r.find(source);
    const auto *clock = fight.clock(source);
    const bool hostile = caster && caster->active && !caster->ally;
    if (hostile && !clock->flows) fight.announce(source);
    const auto display = fight.display(r,wave,running,source);
    Input input;
    exchange(&display,&input);
    steering = !input.cancel;
    if (input.change && !input.cancel && r.livingEnemy && r.livingAlly) {
        const Id next = r.neighbour(focus,input.change);
        if (next) {
            switchTo = r.actor(next);
            field(GAME_PC(82c962a0),current);
            switchTo = 0;
            fight.select(hash(controlled()));
            trace("switch",focus,next,fight.control);
        }
    }
    selectPortrait(r.presenter(fight.control));
    const auto player = r.find(fight.control);
    if (player && player->active && fight.input(input)) trace("dodge",fight.control,display.warning);
    const Id target = r.lockOn(fight.control,input.cycle && !input.cancel);
    if (target!=lastTarget || input.cycle) trace("target",lastTarget,target,input.cycle);
    lastTarget = target;
    if (draw) {
        auto hud = fight.display(r,wave,running,source);
        hud.target = target;
        hud.health = r.percentage(fight.control);
        hud.targetHealth = r.percentage(target);
        hud.pad = input.pad;
        hud.cleared = !r.livingEnemy;
        draw(&hud);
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
            if (hostile) fight.started(*caster,false);
            trace("special",source,running,hostile);
        }
        return memory;
    }
    // A lethal hit can precede the wave-end callback by several updates.
    if (!r.livingAlly || !r.livingEnemy) return returnValue(s,memory,0);
    const auto choice = fight.choose(r,running,source);
    if (!choice || !field(GAME_PC(83285354),orders)) return returnValue(s,memory,0);
    if (immediate) trace("pending",source,choice);
    if (!request) threads->Run(GAME_PC(83e8125c),{battle,1,0});
    dequeued = false;
    scheduled = r.actor(choice);
    memory = original();
    scheduled = 0;
    if (dequeued) {
        fight.started(*r.find(choice));
        trace("attack",choice,fight.control,running,request);
    }
    return memory;
}

static bool configured() {
#ifdef _WIN32
    const auto root = _wgetenv(L"REINCOMP_PLAYER_DATA");
    if (!root) return false;
    std::ifstream config(std::filesystem::path(root)/"server"/"real_time_battles.conf");
#else
    const auto root = std::getenv("REINCOMP_PLAYER_DATA");
    if (!root || !*root) return false;
    std::ifstream config(std::string(root)+"/save/real_time_battles.conf");
#endif
    std::string setting;
    return std::getline(config,setting) && setting=="enabled=on";
}

static void destroyed(State &s) {
    if (GetCurrentThreadId()!=owner || s.gpr.x0.qword!=conductor) return;
    trace("end");
    enabled = false;
    conductor = 0;
    hide();
}

static constexpr bunker_events::Adaptation adaptations[] = {
    {GAME_PC(82a5f604),"battleOrder",update,nullptr},
    {GAME_PC(832852c4),"battleAttacker",chooseAttacker,nullptr},
    {GAME_PC(832852d4),"battleImmediate",peekImmediate,nullptr},
    {GAME_PC(82c96430),"battleSwitch",selectActor,nullptr},
    {GAME_PC(8324bb4c),"battleSkillAI",skillAI,nullptr},
    {GAME_PC(83e713b0),"battleTarget",targetAttacking,nullptr},
    {GAME_PC(8324ecc8),"battleMotion",damageMotion,nullptr},
    {GAME_PC(8386fe5c),"battleEvade",nullptr,evade},
    {GAME_PC(84d866e8),"battleDash",nullptr,dash},
    {GAME_PC(83163874),"battleFlow",nullptr,flowChanged},
    {GAME_PC(8386e230),"battlePlaying",nullptr,playing},
    {GAME_PC(82a60074),"battleEnd",nullptr,destroyed}
};
static void install() {
    for (const auto &a:adaptations) {
        if (a.entry) recomp::AddGuestDirectEntry(a.address,a.entry);
        else recomp::AddGuestProbe(a.address,a.probe);
    }
}
} // namespace real_time_battle
