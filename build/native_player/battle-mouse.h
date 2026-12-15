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
                    bool rightDown, bool right) {
        const auto p = pointer.touch.position;
        // Unity pixels start at the bottom left. Leave the party bar,
        // enemy panels on the left and the system controls clickable.
        const bool field = p.x>=w*.19f && p.x<w && p.y>=h*.31f && p.y<h*.86f;
        if (playing && field && pointer.visible && pointer.touch.phase==Began)
            captured |= Keys::Attack;
        if (playing && !rightHeld && (rightDown || right) &&
            at.x>=0 && at.x<w && at.y>=0 && at.y<h)
            captured |= Keys::Dodge;
        rightHeld = right;
        hidden = captured;
        if (hidden & Keys::Attack) pointer.visible = false;
        if (!pointer.held) captured &= ~Keys::Attack;
        if (!right) captured &= ~Keys::Dodge;
        // A down and up can arrive together. Keep that dodge for one poll.
        return playing ? captured | (rightDown ? (hidden & Keys::Dodge) : 0u) : 0u;
    }

    bool consumes(int button) const {
        return (button==0 && (hidden & Keys::Attack)) || (button==1 && (hidden & Keys::Dodge));
    }
};
} // namespace bunker::desktop_touch
