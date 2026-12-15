#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace bunker::battle {

// All times are in battle updates (30 Hz normal, 60 Hz at double speed). The native player
// can run zero, one or several of these between two samples of desktop input.
using Id = uint32_t;
constexpr int maxActors = 16;
constexpr int windup = 44, invulnerable = 21, dodgeRecovery = 36, dashDuration = 10;
constexpr int basicCueDelay = 13, skillCueDelay = 6;
constexpr int manualRecovery = 24, allyRecovery = 150, enemyRecovery = 166;
constexpr int startGap = 16, warningGap = 22, inputBuffer = 24;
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
    bool cycle = false, pad = false;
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
};

struct Battle {
    int tick = 0;
    Id control = 0, incoming = 0, preparing = 0;
    int strikeAt = 0, nextWarning = 0, nextStart = 0, bufferedUntil = 0;
    int chain = 0;
    bool held = false;
    SkillShot shot = SkillShot::None;
    int shotAt = 0;
    std::array<Clock,maxActors> clocks{};
    struct Hit {
        uintptr_t token = 0;
        Id from = 0, to = 0;
        int damage = 0, cueAt = 0;
    };
    std::array<Hit,32> hits{};

    bool defer(uintptr_t token,Id from,Id to,int damage) {
        auto *attacker=clock(from);
        if (!token || !attacker || attacker->ally || attacker->flows!=1 ||
            to!=control || damage<=0) return false;
        for (auto &h:hits) if (!h.token) {
            // Field basics usually connect 30-33 ticks after playback starts.
            h={token,from,to,damage,tick+(attacker->basic ? basicCueDelay : skillCueDelay)};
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
            // A newly controlled companion should not inherit the AI's
            // much longer delay between basic attacks.
            if (auto *c = clock(id)) c->readyAt = std::min(c->readyAt,c->manualAt);
            control = id;
            bufferedUntil = 0;
            held=false;
            chain=0;
            shot = SkillShot::None;
        }
    }

    // The skill computers share a target workspace until playback begins.
    // Serialize preparation, but let separate animations run concurrently.
    void reserve(Id id) {
        if (auto *c = clock(id)) {
            c->basic = false;
            ++c->flows;
        }
        preparing = id;
    }

    bool exchanging(Id source, Id target) {
        auto *a = clock(source);
        auto *b = clock(target);
        return a && b && a->ally!=b->ally && a->flows==1 && b->flows==1 && a->basic && b->basic;
    }

    void playing(Id id, SkillShot skill = SkillShot::None) {
        if (id == preparing) preparing = 0;
        if (id == control) {
            shot = skill;
            shotAt = tick;
        }
    }

    void release(Id id) {
        playing(id);
        if (auto *c = clock(id); c && c->flows) {
            --c->flows;
            if (!c->flows) for (auto &h:hits) if (h.from==id) h={};
        }
    }

    bool evading(Id id) {
        auto *c = clock(id);
        return c && tick - c->dodgeAt < invulnerable;
    }

    void advance(const Roster &roster, Id selected, int elapsed) {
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
        held=keys.held && !keys.cancel && c;
        if (!held || keys.attack) chain=0;
        if (keys.cancel || !c) {
            bufferedUntil = 0;
            return false;
        }
        if (keys.dodge && tick - c->dodgeAt >= dodgeRecovery) {
            chain=0;
            c->dodgeAt = tick;
            // Don't swing back into a long cast after a defensive dash.
            shot = SkillShot::None;
            bufferedUntil = 0;
            return true;
        }
        if (keys.attack) bufferedUntil = tick + inputBuffer;
        if (keys.held) bufferedUntil = std::max(bufferedUntil,tick);
        return false;
    }

    bool canAttack(const Actor &a) {
        auto *c = clock(a.id);
        return c && !c->flows && a.active && !a.busy && c->readyAt <= tick && tick - c->dodgeAt >= dashDuration;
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
            chain=basic && held ? std::min(2,chain+1) : 0;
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
        // Keep the bar moving towards the actual cue, including the few
        // frames between dequeue and playback. Never prompt on windup alone.
        const int warning=std::max(0,strikeAt-tick)+basicCueDelay+4;
        Display d{wave, a->slot, incoming && warning<=windup ? warning : -1,
                std::max(0,dodgeRecovery-since), std::max(0,dashDuration-since),
                std::max(0,16+c->evadedAt-tick),
                canAttack(*a) && !preparing && running<maxActions && queued!=control && !targetCasting(target),
                buffered(), evading(control), r.neighbour(control,1)!=0};
        d.player = control;
        d.threat = incoming;
        if (auto *source=clock(preparing); source && !source->ally) {
            d.threat=source->id;
            d.warning=source->basic ? basicCueDelay : skillCueDelay;
        }
        for (const auto &h:hits) if (h.token && h.to==control) {
            int left=std::max(0,h.cueAt-tick);
            if (!d.dodgeCue) {
                d.threat=h.from;
                d.warning=left;
                d.dodgeCue=left==0;
            }
        }
        d.portrait = r.presenter(control);
        d.attacking = c->flows != 0;
        // Only accelerate playback, never the wait for the shared skill
        // computer or the next command queued behind the current one.
        d.quickBasic = c->basic && c->flows==1 && preparing!=control &&
                       shot==SkillShot::None && a->active;
        d.extending=d.quickBasic && held && chain>0 && tick-shotAt>=3;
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
