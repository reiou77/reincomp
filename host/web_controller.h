#pragma once
#include <windows.h>
#include <cstdint>

namespace bunker::web_controller {
inline constexpr UINT ToggleLauncher=WM_APP+0x36b;
// 0x374 and 0x375 belong to the launcher's HDR and shadow settings.
// Keep this range disjoint: the player handles display changes before WebView input.
enum Action : UINT {
    Press=WM_APP+0x390, Move, Release, Cancel, Scroll,
    FocusUp, FocusDown, FocusLeft, FocusRight, Activate, PointerMode, Back
};
// Posted to the game window by a game page (bunker_view.cpp) when Escape is pressed in it: the page has
// given the keyboard back, and the press is the game's Back however short it was.
inline constexpr UINT PageEscape=WM_APP+0x372;
using HitTest = uint32_t (*)(HWND,POINT,uint32_t *);
inline void post(HWND window,uint32_t view,Action action,POINT at,int scroll=0){
    const auto value=uint64_t(view)|(uint64_t(static_cast<uint16_t>(scroll))<<32);
    PostMessageW(window,action,static_cast<WPARAM>(value),MAKELPARAM(at.x,at.y));
}
}
