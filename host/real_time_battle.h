#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include "mod_quickbar.h"

namespace bunker::battle {

// All times are in battle updates (30 Hz normal, 60 Hz at double speed). The native player
// can run zero, one or several of these between two samples of desktop input.
using Id = uint32_t;
constexpr int maxActors = 16;
constexpr int windup = 44, invulnerable = 21, dodgeRecovery = 36, dashDuration = 10;
// Initial contact estimates on the quest field. A repeated move uses
// the measured delay of each hit, including later strikes in a sequence.
constexpr int cueLead = 13, basicCueDelay = 31-cueLead, skillCueDelay = 47-cueLead;
constexpr int perfectTicks = 4, counterWindow = 30, breakDuration = 75;
constexpr int manualRecovery = 24, allyRecovery = 150, enemyRecovery = 166;
constexpr int startGap = 16, warningGap = 22, inputBuffer = 9;
constexpr int handoffTicks = 9;
constexpr int maxActions = 3;

enum class SkillShot : uint8_t { None, First, Second, Ultimate };

// QuestSetupBattleSkill creates one-based SkillHash orders. Only the two
// active slots and the costume skill have player camera moves.
constexpr SkillShot skillShot(int category,int order) {
    if (category==5 && order==1) return SkillShot::Ultimate;
    if (category==1 && order==1) return SkillShot::First;
    if (category==1 && order==2) return SkillShot::Second;
    return SkillShot::None;
}

enum class Story : uint32_t {
    Main=1, Sub=2, Event=3, Arena=4, Content=5, Extra=6, BigHunt=7,
    Portal=8, CharacterViewer=9, SideStory=10
};

constexpr bool supported(Story story, unsigned battleType, bool master, bool repeat, bool tutorial) {
    if (battleType!=1 || !master || repeat || tutorial) return false;
    return story==Story::Main || story==Story::Sub || story==Story::Event ||
           story==Story::Extra || story==Story::SideStory;
}

struct Input {
    bool attack = false, held = false, dodge = false, cancel = false;
    int change = 0;
    bool cycle = false, pad = false, moving = false;
    float horizontal = 0, vertical = 0;
    bool walking = false;
    unsigned techniques = 0;
};

struct Vec3 { float x, y, z; };

// A position sample from the last Unity frame. It belongs only to that
// fighter and target, even if a switch happens between physics updates.
struct MotionSample {
    unsigned wave = 0;
    Id player = 0, target = 0;
    Vec3 goal{};
    float distance = 0;
    bool stepping = false;
};

struct Footwork {
    MotionSample sample{};
    bool close = false, moving = false, walk = false;
    int changed = 0;
    void update(MotionSample next,unsigned wave,Id player,Id target,int tick,const Input &in) {
        if (!player || !target || next.wave!=wave || next.player!=player || next.target!=target ||
            !(next.distance>.01f && next.distance<100.f) || in.cancel) {
            *this={};
            return;
        }
        if (next.player!=sample.player || next.wave!=sample.wave) *this={};
        if (next.target!=sample.target) close=false;
        sample=next;
        close=next.distance<=(close ? 4.5f : 3.6f);
        if (moving!=in.moving) changed=tick;
        moving=in.moving;
        walk=in.walking;
    }
    // Use the controller's walk and run cycles at their authored speeds.
    // Start in a walk for three ticks and let the native brake finish a stop.
    int level(int tick) const { return close || walk || !moving || tick-changed<3 ? 1 : 2; }
    float weight(int tick) const {
        const int age=std::clamp(tick-changed,0,3);
        return moving ? .55f+.15f*age : .75f-.25f*age;
    }
    static float approach(float normal) {
        // The engine tests this against the actual remaining gap after
        // subtracting both bodies and weapon reach. Retargets are harmless.
        return normal>.18f ? .18f : normal;
    }
};

// Values crossing the boundary to the desktop player. No managed references.
struct Display {
    unsigned wave = 0;
    int slot = 0;
    int warning = -1;
    int dodgeLeft = 0;
    int dashLeft = 0;
    int evadeLeft = 0;
    bool ready = false, buffered = false, guarded = false, canSwitch = true;
    Id player = 0, target = 0, threat = 0;
    int health = 0, targetHealth = 0, portrait = 0;
    bool attacking = false, pad = false;
    uint8_t partyMask = 0, partySize = 0;
    bool cleared = false;
    SkillShot shot = SkillShot::None;
    uint16_t shotAge = 0;
    bool quickBasic = false;
    bool dodgeCue = false, extending = false;
    bool recover = false, riposte = false, counterReady = false, perfect = false;
    bool finalWave = false, transitioning = false;
    int stage = 0, stagger = 0, broken = 0, impactAge = -1, impactStrength = 0;
    int contactAt = -1, perfectAt = -1;
    int dodgeAt = -1;
    float dodgeX = 0, dodgeY = 0;
    bool steerable = false;
    bool takingOver = false, startMoving = false;
    int basicEndedAt = -1;
    QuickBar bar{};
};

struct Actor {
    Id id = 0;
    int slot = 0, agility = 1000;
    bool ally = false, active = false, busy = false;
};

struct Roster {
    std::array<Actor, maxActors> members{};
    int count = 0;
    const Actor *find(Id id) const {
        for (int i=0; i<count; ++i)
            if (members[i].id == id) return &members[i];
        return nullptr;
    }
    // Both BattleAllySkillPresenter and BattleAllyCostumeSkillPresenter use
    // the outside two of three indices for a two-person party. Their indices
    // are different from the actor's party order in that layout.
    int presenter(Id current) const {
        const auto *owner = find(current);
        if (!owner || !owner->ally) return 0;
        int size = 0;
        for (int i=0; i<count; ++i) if (members[i].ally) ++size;
        if (size == 1) return 3;
        if (size == 2) return owner->slot == 1 ? 3 : 1;
        return owner->slot;
    }

    // The game's order is stable even as actors cross the screen. Keep a
    // manual selection until it dies, then lock onto the next living enemy.
    Id enemy(Id current, bool cycle) const {
        const Actor *a = find(current);
        if (a && !a->ally && a->active && !cycle) return current;
        const int start = a ? int(a - members.data()) + 1 : 0;
        for (int i=0; i<count; ++i) {
            const auto &candidate = members[(start+i)%count];
            if (!candidate.ally && candidate.active) return candidate.id;
        }
        return 0;
    }

    // The leader is centred, with actors two and three on either side.
    // Follow the visible portraits for both the pips and previous/next.
    static int column(int slot) { return slot==2 ? 0 : slot==1 ? 1 : 2; }

    Id neighbour(Id current, int direction) const {
        const auto self = find(current);
        if (!self || !direction) return 0;
        Id next = 0;
        int nearest = 4;
        for (int i=0; i<count; ++i) {
            const auto &a = members[i];
            if (!a.ally || !a.active || a.id == current) continue;
            const int distance = (3 + direction * (column(a.slot) - column(self->slot))) % 3;
            if (distance > 0 && distance < nearest) {
                nearest = distance;
                next = a.id;
            }
        }
        return next;
    }
};

struct Clock {
    Id id = 0;
    int flows = 0;
    bool ally = false, basic = false;
    int readyAt = 0, manualAt = 0, dodgeAt = -dodgeRecovery, evadedAt = -60;
    int perfectAt = -60, counterUntil = 0, stagger = 0, brokenUntil = 0;
    bool tagUsed = false, riposte = false;
    int stage = 0, lastContact = -1, playAt = 0;
    int basicEndedAt = -1;
    bool takingOver = false;
    float dodgeX = 0, dodgeY = 0;
    Id move = 0;
    SkillShot skill = SkillShot::None;
};

struct Battle {
    int tick = 0;
    Id control = 0, incoming = 0, preparing = 0;
    int strikeAt = 0, nextWarning = 0, nextStart = 0, bufferedUntil = 0;
    int chain = 0;
    int handoffUntil = 0;
    bool held = false;
    bool moving = false, requireRelease = false;
    Id followUp = 0;
    int tagWait = 0;
    int impactAt = -60, impactStrength = 0;
    unsigned capacity = 0;
    SkillShot shot = SkillShot::None;
    int shotAt = 0;
    std::array<Clock,maxActors> clocks{};
    struct Hit {
        uintptr_t token = 0;
        Id from = 0, to = 0;
        int damage = 0, cueAt = 0;
        int ordinal = 0;
    };
    std::array<Hit,32> hits{};
    // Keep outbound contacts separate. Their damage has already been applied
    // by the game. Only the timeline event may drive feedback and recovery.
    std::array<Hit,32> outgoing{};
    struct Timing { Id move = 0; int ordinal = 0, delay = 0; };
    std::array<Timing,32> timings{};
    unsigned timingIndex = 0;

    void clearFlow(Id id) {
        for (auto &h:hits) if (h.from==id) h={};
        for (auto &h:outgoing) if (h.from==id) h={};
    }
    void track(uintptr_t token,Id from,Id to) {
        auto *c=clock(from), *enemy=clock(to);
        if (!token || from!=control || !c || c->flows!=1 || !enemy || enemy->ally) return;
        for (auto &h:outgoing) if (!h.token) {
            h={token,from,to};
            return;
        }
    }
    bool contact(uintptr_t token,Id from,Id to) {
        for (auto &h:outgoing) if (token && h.token==token && h.from==from && h.to==to) {
            h={};
            auto *c=clock(from), *enemy=clock(to);
            if (!c || !enemy || !c->flows || from!=control) return false;
            impactAt=tick;
            impactStrength=c->skill==SkillShot::Ultimate ? 3 :
                (c->riposte || c->stage==3 || !c->basic) ? 2 : 1;
            c->lastContact=tick;
            // Award once per target on its final strike, even for an area skill.
            for (auto &other:outgoing)
                if (other.token && other.from==from && other.to==to) return true;
            if (enemy->brokenUntil>tick) return true;
            enemy->stagger+=c->skill==SkillShot::Ultimate ? 70 : c->riposte ? 40 :
                !c->basic ? 30 : c->stage==3 ? 60 : c->stage==2 ? 25 : 15;
            if (enemy->stagger>=100) {
                enemy->stagger=0;
                enemy->brokenUntil=tick+breakDuration;
                enemy->readyAt=std::max(enemy->readyAt,enemy->brokenUntil);
                enemy->tagUsed=false;
                if (incoming==to) incoming=0;
                impactStrength=3;
            }
            return true;
        }
        return false;
    }
    bool tagged(Id target) {
        auto *c=clock(control), *enemy=clock(target);
        if (!c || !enemy || enemy->ally || enemy->brokenUntil<=tick || enemy->tagUsed) return false;
        enemy->tagUsed=true;
        followUp=target;
        tagWait=90;
        bufferedUntil=std::min(enemy->brokenUntil,tick+counterWindow);
        return true;
    }
    bool perfectEvade(Id id) {
        auto *c=clock(id);
        if (!c || !evading(id)) return false;
        c->evadedAt=tick;
        if (tick-c->dodgeAt>perfectTicks || c->perfectAt>=c->dodgeAt) return false;
        c->perfectAt=tick;
        c->counterUntil=tick+counterWindow;
        return true;
    }
    static int bonus(int damage) {
        return int(std::min<int64_t>(INT32_MAX,int64_t(damage)+damage/4));
    }
    void learn(const Hit &h) {
        const auto *c=clock(h.from);
        if (!c || !c->move || tick<=c->playAt || tick-c->playAt>180) return;
        for (auto &t:timings) if (t.move==c->move && t.ordinal==h.ordinal) {
            t.delay=tick-c->playAt;
            return;
        }
        timings[timingIndex++%timings.size()]={c->move,h.ordinal,tick-c->playAt};
    }

    bool defer(uintptr_t token,Id from,Id to,int damage) {
        auto *attacker=clock(from);
        if (!token || !attacker || attacker->ally || attacker->flows!=1 ||
            to!=control || damage<=0) return false;
        int ordinal=0;
        for (const auto &h:hits) if (h.token && h.from==from) ++ordinal;
        for (auto &h:hits) if (!h.token) {
            h={token,from,to,damage,tick+(attacker->basic ? basicCueDelay : skillCueDelay),ordinal};
            return true;
        }
        return false;
    }
    Hit take(uintptr_t token) {
        for (auto &h:hits) if (h.token==token) {
            Hit copy=h;
            h={};
            return copy;
        }
        return {};
    }

    Clock *clock(Id id) {
        for (auto &c : clocks) if (id && c.id == id) return &c;
        return nullptr;
    }

    void select(Id id) {
        if (control != id) {
            handoffUntil = control && id ? tick+handoffTicks : 0;
            // A newly controlled companion should not inherit the AI's
            // much longer delay between basic attacks.
            if (auto *c = clock(id)) {
                c->readyAt = std::min(c->readyAt,c->manualAt);
                c->takingOver = c->basic && c->flows==1;
            }
            // A hold belongs to the outgoing fighter. A new press may still
            // attack immediately, and a stagger tag keeps its own follow-up.
            requireRelease = control && (held || requireRelease);
            control = id;
            bufferedUntil = 0;
            moving=held=false;
            followUp=0;
            chain=0;
            shot = SkillShot::None;
        }
    }

    // The skill computers share a target workspace until playback begins.
    // Serialize preparation, but let separate animations run concurrently.
    void reserve(Id id) {
        if (auto *c = clock(id)) {
            c->basic = false;
            c->basicEndedAt=-1;
            c->takingOver=false;
            c->lastContact=-1;
            c->stage=0;
            c->move=0;
            c->skill=SkillShot::None;
            c->riposte=false;
            ++c->flows;
        }
        preparing = id;
    }

    bool exchanging(Id source, Id target) {
        auto *a = clock(source);
        auto *b = clock(target);
        return a && b && a->ally!=b->ally && a->flows==1 && b->flows==1 && a->basic && b->basic;
    }

    void playing(Id id, SkillShot skill = SkillShot::None,Id move=0) {
        if (id == preparing) preparing = 0;
        if (auto *c=clock(id)) {
            c->playAt=tick;
            c->skill=skill;
            c->move=move;
            for (auto &h:hits) if (h.token && h.from==id) {
                h.cueAt=tick+(c->basic ? basicCueDelay : skillCueDelay);
                for (auto &t:timings) if (move && t.move==move && t.ordinal==h.ordinal)
                    h.cueAt=tick+std::max(0,t.delay-cueLead);
            }
        }
        if (id == control) {
            // A manually queued skill can take the place of the tag attack.
            // Don't dispatch another automatic basic when the skill ends.
            if (followUp && skill!=SkillShot::None) {
                bufferedUntil=0;
                followUp=0;
            }
            shot = skill;
            shotAt = tick;
        }
    }

    void release(Id id) {
        if (id==preparing) preparing=0;
        if (id==control) shot=SkillShot::None;
        if (auto *c = clock(id); c && c->flows) {
            --c->flows;
            if (!c->flows) {
                if (c->basic && c->skill==SkillShot::None) {
                    c->basicEndedAt=tick;
                    if (id==control && c->takingOver) handoffUntil=tick+handoffTicks;
                }
                clearFlow(id);
            }
        }
    }

    bool evading(Id id) {
        auto *c = clock(id);
        return c && tick - c->dodgeAt < invulnerable;
    }

    void advance(const Roster &roster, Id selected, int elapsed) {
        if (followUp) {
            auto *target=roster.find(followUp);
            if (!target || !target->active) {
                followUp=0;
                bufferedUntil=0;
            }
        }
        // The shared preparation slot can remain occupied for an entire
        // hostile animation. Protect a committed tag for up to three extra
        // seconds while neither a basic nor a skill can start.
        if (followUp && selected==control && preparing && tagWait && buffered()) {
            auto *enemy=clock(followUp);
            if (enemy && enemy->brokenUntil>tick) {
                const int blocked=std::min(tagWait,elapsed);
                tagWait-=blocked;
                bufferedUntil+=blocked;
                enemy->brokenUntil+=blocked;
                enemy->readyAt=std::max(enemy->readyAt,enemy->brokenUntil);
            }
        }
        tick += elapsed;
        select(selected);
        const auto *player = roster.find(control);
        const auto *owner = clock(control);
        if (!player || !player->active || !owner || !owner->flows) shot = SkillShot::None;
        for (auto &c : clocks)
            if (c.id && !roster.find(c.id)) c = {};
        for (int i=0; i<roster.count; ++i) {
            const auto &a = roster.members[i];
            if (clock(a.id)) continue;
            for (auto &c : clocks) if (!c.id) {
                c.id = a.id;
                c.ally = a.ally;
                c.readyAt = a.ally ? (a.id == selected ? 0 : 24 + a.slot*8) : windup + a.slot*4;
                break;
            }
        }
        const auto *enemy = roster.find(incoming);
        if (!enemy || !enemy->active) incoming = 0;
        if (!incoming && tick >= nextWarning) {
            int earliest = tick + windup + 1;
            for (int i=0; i<roster.count; ++i) {
                const auto &a = roster.members[i];
                if (!a.active || a.ally || a.busy) continue;
                const auto &c = *clock(a.id);
                if (!c.flows && c.readyAt < earliest) {
                    incoming = a.id;
                    earliest = c.readyAt;
                    strikeAt = tick + windup;
                }
            }
        }
    }

    // A queued hostile skill outranks the next basic attack. Keep any
    // visible warning. Dodge timing starts during actual playback.
    void announce(Id id) {
        if (incoming == id) return;
        if (!incoming) strikeAt = tick + windup;
        incoming = id;
    }

    bool input(const Input &keys) {
        auto *c = clock(control);
        if (!keys.held || keys.attack) requireRelease=false;
        held=keys.held && !requireRelease && !keys.cancel && c;
        moving=keys.moving && !keys.cancel && c;
        if (tick>bufferedUntil) followUp=0;
        if (followUp && keys.cycle) {
            followUp=0;
            bufferedUntil=0;
        }
        if (!held || keys.attack) chain=0;
        if (keys.cancel || !c) {
            followUp=0;
            bufferedUntil = 0;
            return false;
        }
        if (keys.dodge && tick - c->dodgeAt >= dodgeRecovery) {
            followUp=0;
            requireRelease=keys.held;
            held=false;
            chain=0;
            c->dodgeAt = tick;
            c->dodgeX=keys.horizontal;
            c->dodgeY=keys.vertical;
            // Don't swing back into a long cast after a defensive dash.
            shot = SkillShot::None;
            bufferedUntil = 0;
            return true;
        }
        if (keys.attack && !followUp) bufferedUntil = std::max(tick+inputBuffer,c->counterUntil-1);
        if (held) bufferedUntil = std::max(bufferedUntil,tick);
        return false;
    }

    bool canAttack(const Actor &a) {
        auto *c = clock(a.id);
        const bool counter=c && a.id==control && (c->counterUntil>tick || followUp);
        return c && !c->flows && a.active && !a.busy && (counter || c->readyAt <= tick) &&
               tick-c->dodgeAt >= (counter ? 5 : dashDuration);
    }

    bool buffered() const { return bufferedUntil && tick<=bufferedUntil; }

    // Native skill preparation waits for an opposing special to finish.
    // Keep the request in the input buffer, where it can still be dodged
    // out of, instead of reserving a motionless actor for the entire cast.
    bool targetCasting(Id target) {
        auto *c=clock(target);
        return c && !c->ally && c->flows && !c->basic;
    }

    // A decision is provisional until the game successfully dequeues a slot.
    Id choose(const Roster &r, int running, Id queued = 0, Id target = 0) {
        if (preparing || running >= maxActions) return 0;
        const auto *enemy = r.find(incoming);
        if (!queued && enemy && tick >= nextStart && tick >= strikeAt && canAttack(*enemy)) return incoming;
        if (targetCasting(target)) return 0;
        auto *player = r.find(control);
        if (player && control!=queued && buffered() && canAttack(*player)) return control;
        // Leave the last slot for the player or an incoming hit. Avoid
        // starting ally basics during the dodge cue, when preparation
        // could otherwise delay the strike the player timed a dodge for.
        if (queued || tick < nextStart || running>=maxActions-1 ||
            (enemy && strikeAt-tick < invulnerable)) return 0;
        Id candidate = 0;
        int earliest = tick+1;
        for (int i=0; i<r.count; ++i) {
            const auto &a = r.members[i];
            if (!a.ally || a.id == control || !canAttack(a)) continue;
            const int at = clock(a.id)->readyAt;
            if (at < earliest) {
                earliest = at;
                candidate = a.id;
            }
        }
        return candidate;
    }

    void started(const Actor &a, bool basic=true) {
        auto *c = clock(a.id);
        if (!c) return;
        c->basic = basic;
        const int base = a.id == control ? manualRecovery : (a.ally ? allyRecovery : enemyRecovery);
        const int agility = std::clamp(a.agility,700,1500);
        c->readyAt = tick + base*1000/agility;
        c->manualAt = tick + manualRecovery*1000/agility;
        nextStart = tick + startGap;
        if (a.id == control) {
            bufferedUntil = 0;
            c->stage=basic ? chain+1 : 0;
            c->riposte=basic && (followUp || c->counterUntil>tick);
            followUp=0;
            c->counterUntil=0;
            chain=basic && held ? (chain+1)%3 : 0;
        }
        if (a.id == incoming) {
            incoming = 0;
            nextWarning = tick + warningGap;
        }
    }

    Display display(const Roster &r, unsigned wave, int running=0, Id queued=0, Id target=0) {
        auto *a = r.find(control);
        auto *c = clock(control);
        if (!a || !c) return {};
        const int since = tick - c->dodgeAt;
        Display d{wave, a->slot, -1,
                std::max(0,dodgeRecovery-since), std::max(0,dashDuration-since),
                std::max(0,16+c->evadedAt-tick),
                canAttack(*a) && !preparing && running<maxActions && queued!=control && !targetCasting(target),
                buffered(), evading(control), r.neighbour(control,1)!=0};
        d.player = control;
        // The scheduler doesn't know the victim. Only show a confirmed
        // attack on this fighter and always count down to the nearest cue.
        for (const auto &h:hits) if (h.token && h.to==control) {
            if (h.from==preparing) continue;
            int left=std::max(0,h.cueAt-tick);
            if (left<=windup && (d.warning<0 || left<d.warning)) {
                d.threat=h.from;
                d.warning=left;
                d.dodgeCue=left==0;
            }
        }
        d.portrait = r.presenter(control);
        d.attacking = c->flows != 0;
        d.steerable=a->active && !d.attacking && preparing!=control && queued!=control;
        if (d.steerable && !a->busy) {
            d.startMoving=moving && since>=dashDuration && tick<handoffUntil;
            // A teammate can still be returning from an earlier attack
            // when selected. Otherwise only settle a just-finished basic.
            const int grace=tick<handoffUntil ? 45 : 3;
            if (c->basicEndedAt>=0 && tick-c->basicEndedAt<=grace)
                d.basicEndedAt=c->basicEndedAt;
        }
        d.dodgeAt=c->dodgeAt;
        d.dodgeX=c->dodgeX;
        d.dodgeY=c->dodgeY;
        // Only accelerate playback, never the wait for the shared skill
        // computer or the next command queued behind the current one.
        d.quickBasic = c->basic && c->flows==1 && preparing!=control &&
                       shot==SkillShot::None && c->skill==SkillShot::None && a->active;
        d.takingOver=d.quickBasic && c->takingOver;
        d.stage=d.quickBasic ? c->stage : 0;
        d.extending=d.quickBasic && held && tick-shotAt>=3;
        d.riposte=d.quickBasic && c->riposte;
        d.counterReady=c->counterUntil>tick || followUp;
        d.perfectAt=c->perfectAt;
        d.perfect=tick-c->perfectAt<18;
        d.impactAge=tick-impactAt;
        d.impactStrength=impactStrength;
        d.contactAt=c->flows ? c->lastContact : -1;
        d.recover=d.quickBasic && c->lastContact>=0 &&
                  ((!held && (moving || c->stage==1)) || since<dashDuration);
        for (auto &h:outgoing) if (h.token && h.from==control) d.recover=false;
        if (const auto *enemy=clock(target)) {
            d.broken=std::clamp(enemy->brokenUntil-tick,0,breakDuration);
            d.stagger=enemy->stagger;
        }
        d.finalWave=capacity && wave==capacity;
        d.transitioning=capacity && wave<capacity;
        d.shot = shot;
        if (shot!=SkillShot::None) d.shotAge = uint16_t(std::min(65535,tick-shotAt));
        for (int i=0;i<r.count;++i) {
            const auto &member = r.members[i];
            if (member.ally) ++d.partySize;
            if (member.ally && member.active && member.slot>=1 && member.slot<=3)
                d.partyMask |= uint8_t(1u << Roster::column(member.slot));
        }
        return d;
    }
};
} // namespace bunker::battle
