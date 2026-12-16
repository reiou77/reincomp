#pragma once
#include "real_time_battle.h"

namespace bunker::battle {

// Input and the guest order conductor both run on Unity's main thread. Keep
// edges until a simulation tick consumes them. Require a release after a
// reconnect, a menu or a wave transition.
struct Controls {
    enum Button : unsigned { Attack=1, Dodge=2, Previous=4, Next=8, Target=16 };
    struct Device {
        unsigned ready = 0;
        bool repeating = false;

        unsigned poll(unsigned held, bool available) {
            if (!available) {
                *this = {};
                return 0;
            }
            const unsigned down = ready & held;
            ready = ~held;
            repeating = (held & Attack) && (repeating || (down & Attack));
            return down;
        }
    } keyboard, pad;
    Display state;
    Input pending;
    uint64_t updated = 0;

    bool active(uint64_t now) const { return state.wave && now-updated < 250; }

    // Preserve the direction at button down even if another input poll
    // sees the stick released before the battle consumes the dodge.
    float x = 0, y = 0;
    bool latched = false;
    void steer(float horizontal,float vertical,bool walk) {
        x=horizontal;
        y=vertical;
        pending.moving=x || y;
        pending.walking=walk;
        if (!latched) {
            pending.horizontal=x;
            pending.vertical=y;
            latched=pending.dodge;
        }
    }

    void frame(const Display *d, Input *input, uint64_t now) {
        if (!d || !input) {
            *this = {};
            return;
        }
        if (state.wave != d->wave || !active(now)) {
            *this = {};
            pending.cancel = true;
        }
        *input = pending;
        const bool held = pending.held, walk = pending.walking;
        pending = {};
        pending.held = held;
        latched=false;
        steer(x,y,walk);
        state = *d;
        updated = now;
    }

    bool sample(uint64_t now, bool focused, unsigned keys, bool connected, unsigned buttons) {
        const bool live = active(now) && focused;
        const bool lost = !connected && pad.ready;
        const unsigned down = keyboard.poll(keys,live) | pad.poll(buttons,live && connected);
        if (!live || lost) {
            pending = {};
            x=y=0;
            latched=false;
            pending.cancel = true;
            return false;
        }
        // Keep cancellation until the battle has consumed it, even if
        // focus returns before the next simulation step.
        if (pending.cancel) return true;
        pending.attack |= (down & Attack)!=0;
        pending.held = keyboard.repeating || pad.repeating;
        pending.dodge |= (down & Dodge)!=0;
        pending.cycle |= (down & Target)!=0;
        pending.techniques |= down & QuickBar::mask;
        if (down & (Previous|Next)) pending.change = int(bool(down & Next))-int(bool(down & Previous));
        return true;
    }
};
} // namespace bunker::battle
