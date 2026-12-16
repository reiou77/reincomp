// Minimal value types for offline native tests. Production builds take
// both definitions from the pinned Bunker core.
#pragma once
typedef struct { float position[3], yaw; } FreeCamAnchor;
typedef struct { float position[3], yaw, pitch, fov, speed; } FreeCamPose;
