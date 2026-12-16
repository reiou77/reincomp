#pragma once
#include "desktop-touch.h"
#include "../../host/real_time_controls.h"

namespace bunker::desktop_touch {

// Both players translate a left click into a touch. Decide who owns it
// on the first sample, including Windows taps queued between Unity frames.
// Keep consuming a captured press through release even if the wave ends.
struct BattleMouse {
    using Keys = battle::Controls;
    unsigned captured = 0, hidden = 0;
    bool rightHeld = false;

    unsigned sample(bool playing, Contact &pointer, Point at, int w, int h,
                    bool rightDown, bool right, const battle::QuickBar *bar=nullptr) {
        const auto p = pointer.touch.position;
        // Unity pixels start at the bottom left. Leave the party bar,
        // enemy panels on the left and the system controls clickable.
        const bool field = p.x>=w*.19f && p.x<w && p.y>=h*.31f && p.y<h*.86f;
        constexpr auto leftKeys=Keys::Attack | battle::QuickBar::mask;
        if (playing && pointer.visible && pointer.touch.phase==Began) {
            unsigned special=bar?bar->hit(p.x,p.y,w,h):0;
            if (special) captured |= special;
            else if (field) captured |= Keys::Attack;
        }
        if (playing && !rightHeld && (rightDown || right) &&
            at.x>=0 && at.x<w && at.y>=0 && at.y<h)
            captured |= Keys::Dodge;
        rightHeld = right;
        hidden = captured;
        if (hidden & leftKeys) pointer.visible = false;
        if (!pointer.held) captured &= ~leftKeys;
        if (!right) captured &= ~Keys::Dodge;
        // A down and up can arrive together. Keep that dodge for one poll.
        return playing ? captured | (rightDown ? (hidden & Keys::Dodge) : 0u) : 0u;
    }

    bool consumes(int button) const {
        return (button==0 && (hidden & (Keys::Attack | battle::QuickBar::mask))) || (button==1 && (hidden & Keys::Dodge));
    }
};

// The controller ring normally generates a Unity tap. Only capture presses
// that start on a technique. Keep ordinary taps and the confirm shortcut intact.
struct BattleRing {
    bool captured=false, ready=false;

    void sample(battle::Controls *controls, bool live, Contact &ring, int w, int h) {
        live=live && controls && !controls->state.cleared && !controls->pending.cancel;
        if (live && ring.visible && ring.touch.phase==Began) {
            const auto p=ring.touch.position;
            const auto key=controls->state.bar.hit(p.x,p.y,w,h);
            if (key) {
                captured=true;
                if (ready) controls->pending.techniques|=key;
            }
        }
        if (captured) ring.visible=false;
        if (!ring.held) captured=false;
        ready=live && !ring.held;
    }
};
} // namespace bunker::desktop_touch
