#pragma once
#include <string_view>
// What the input side (EngineCalls.dll) and the game side (GameAssembly.dll) agree on for the
// controller's direct buttons. The numbers are Bunker's controller_rules.h, checked where
// GameAssembly.dll includes both (native-frame-log.h).
namespace desktop_pad {
enum Button { X=1, Y=2, B=3, LB=4, RB=5, LT=6, RT=7, L3=8, R3=9, Menu=10, DpadUp=11, DpadRight=12, A=13 };
// Added to a button pressed as its key: it acts in battles and menus whatever "direct buttons" says.
enum { Key=0x80 };
// Added to B: this player delivers Back itself (as Escape), so the game side only closes what Back does not reach.
enum { HostBack=0x40 };
// DesktopPadScreen's answer: the screen in the low byte, then these.
enum { RingPlace=0x100, CanConfirm=0x200, Popover=0x400 };
enum Screen { Field, Battle, Menus };
// tools/controller.conf as Pod Programs' Controller page writes it.
struct Tuning {
    float cursor=1, dead=1;
    bool direct=true, walk=true, touchpad=true, fade=true, hidden=false, background=false, enabled=true;
};
// These desktop extensions are independent of the six shared controller settings.
inline std::string_view setting(std::string_view text,std::string_view key) {
    std::string_view value;
    while (!text.empty()) {
        const auto end=text.find_first_of("\r\n");
        const auto line=text.substr(0,end);
        if (line.substr(0,key.size())==key) value=line.substr(key.size());
        if (end==text.npos) break;
        text.remove_prefix(end+1);
    }
    return value;
}
inline bool hiddenRing(std::string_view text) { return setting(text,"ring_fade=")=="hidden"; }
inline Tuning settings(const float *values,std::string_view text) {
    return {values[0],values[1],values[2]!=0,values[3]!=0,values[4]!=0,values[5]!=0,
            hiddenRing(text),setting(text,"background_gamepad=")=="on",setting(text,"gamepad=")!="off"};
}
}
