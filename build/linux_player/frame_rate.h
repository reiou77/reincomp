#pragma once
// The game's render interval above its 30 FPS, on Linux as on Windows.
//
// The game's performance presets set OnDemandRendering.renderFrameInterval to
// Application.targetFrameRate / Config.UnSavePowerTargetRenderFrameRate (30),
// so with Display at 60 Unity ran two updates for every frame it drew and at
// 144 four: the Linux player drew about 30 frames a second at any setting
// while paying for every update (a Steam Deck at 144 reached about 25). The
// Windows player repairs both statics each frame (runtime-host.cpp
// NativeRenderInterval); game_frame_rate.h's ApplyData does the work for both.
// Low has its own 10 FPS divisor. Pass the previous target too, in case
// the game applied Low just before a live change of the Display cap.
// The game's own rate ("game", 0) and 30 or less are left to the game.
#include "../../host/game_frame_rate.h"

namespace linux_frame_rate {
inline void apply(int fps,int previous=0) {
    static bunker::windows::frame_rate::RenderRate owned;
    if (fps > 30) bunker::windows::frame_rate::ApplyData(fps,true,&owned,previous);
}
}
