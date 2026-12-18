// What a controller does in the Bunker pane, as on Windows (ControllerCursor
// and BrowserPad in build/native_player/desktop-input.h): the right stick moves
// a cursor, A presses under it, the left stick or the d-pad scrolls, and B or
// the Bunker button closes the pane. pad_devices.h maps Linux joystick
// capabilities to the same slots for the game and the pane.
// Nothing here touches a device or a window: game.c reads the events and acts
// on the result, and tests/test_pad.c feeds it events of its own.
#pragma once
#include <linux/joystick.h>
#include <math.h>
#include <stdbool.h>
#include <string.h>

enum { PAD_A = 0, PAD_B = 1, PAD_LEFT_X = 0, PAD_LEFT_Y = 1, PAD_RIGHT_X = 3, PAD_RIGHT_Y = 4, PAD_HAT_Y = 7 };

typedef struct {
    int bunker;           // the button that opens and closes the Bunker
    short axis[8];
    bool held[16], armed[16];
    bool pressed, back, menu, touching;
    double fraction;
} Pad;

// Where the controller points, as a fraction of the view. One for all controllers.
typedef struct {
    double x, y, quiet;   // quiet: seconds since the stick or A was last used
    bool placed;
} PadCursor;

typedef struct {
    bool press, move, release, close, ring;
    int scroll;           // pixels, down positive
    double x, y;          // the cursor, in pixels of the view
} PadStep;

// Xbox View is button 6. Sony pads report Options as 9, where an Xbox pad has
// its left stick click. Use the name to recognise Sony's centre buttons.
static inline int pad_bunker_button(const char *name) {
    static const char *const sony[] = {"Sony", "DualSense", "DualShock", "Wireless Controller"};
    for (unsigned i = 0; i < sizeof sony / sizeof *sony; ++i)
        if (strstr(name, sony[i])) return 9;
    return 6;
}

static inline void pad_open(Pad *pad, const char *name) {
    memset(pad, 0, sizeof *pad);
    pad->bunker = pad_bunker_button(name);
}

// A button that is down when the pane opens, as the one that opened it is,
// counts once it has been let go.
static inline void pad_event(Pad *pad, const struct js_event *event) {
    const int kind = event->type & ~JS_EVENT_INIT;
    if (kind == JS_EVENT_BUTTON && event->number < 16) {
        pad->held[event->number] = event->value != 0;
        if (!event->value) pad->armed[event->number] = true;
    } else if (kind == JS_EVENT_AXIS && event->number < 8) pad->axis[event->number] = event->value;
}

// The stick past its dead zone, each axis -1..1, up positive: thumb() in desktop-touch.h.
static inline void pad_thumb(short x, short y, double dead, double *out_x, double *out_y) {
    const double magnitude = hypot(x, y);
    *out_x = *out_y = 0;
    if (magnitude <= dead) return;
    const double scaled = (fmin(magnitude, 32767) - dead) / ((32767 - dead) * magnitude);
    *out_x = x * scaled;
    *out_y = -y * scaled;  // a joystick device counts downwards
}

// One frame, DT seconds after the last. START is where the pointer is, as a
// fraction of the view, for a cursor that has not been used yet.
static inline PadStep pad_step(Pad *pad, PadCursor *cursor, double dt, double width, double height, double start_x, double start_y) {
    PadStep step;
    memset(&step, 0, sizeof step);
    const double seconds = fmin(fmax(dt, 0), .05);
    const bool a = pad->held[PAD_A] && pad->armed[PAD_A], b = pad->held[PAD_B] && pad->armed[PAD_B];
    const bool menu = pad->held[pad->bunker] && pad->armed[pad->bunker];
    double aim_x, aim_y, left_x, left_y;
    pad_thumb(pad->axis[PAD_RIGHT_X], pad->axis[PAD_RIGHT_Y], 8689, &aim_x, &aim_y);
    pad_thumb(pad->axis[PAD_LEFT_X], pad->axis[PAD_LEFT_Y], 7849, &left_x, &left_y);
    const bool aiming = aim_x || aim_y;
    double scroll = left_y;
    if (pad->axis[PAD_HAT_Y] < 0 || pad->held[13]) scroll = 1;
    if (pad->axis[PAD_HAT_Y] > 0 || pad->held[14]) scroll = -1;
    if (!cursor->placed && (aiming || a || scroll)) {
        const bool inside = start_x >= 0 && start_y >= 0 && start_x < 1 && start_y < 1;
        cursor->x = inside ? start_x : .5;
        cursor->y = inside ? start_y : .5;
        cursor->quiet = 1;  // scrolling alone shows no ring
        cursor->placed = true;
    }
    cursor->quiet = aiming || a ? 0 : cursor->quiet + fmax(dt, 0);
    if (aiming) {
        // The full height of the view in a second, at the same speed sideways.
        cursor->x += aim_x * seconds * height / width;
        cursor->y -= aim_y * seconds;
    }
    cursor->x = fmin(fmax(cursor->x, 0), (width - 1) / width);
    cursor->y = fmin(fmax(cursor->y, 0), (height - 1) / height);
    step.x = round(cursor->x * width);
    step.y = round(cursor->y * height);
    if (a && !pad->pressed) pad->touching = step.press = true;
    else if (pad->touching) {
        if (!a) step.release = true;
        else if (aiming) step.move = true;
    }
    if (!a) pad->touching = false;
    pad->pressed = a;
    step.close = (b && !pad->back) || (menu && !pad->menu);
    pad->back = b;
    pad->menu = menu;
    if (scroll) {
        pad->fraction -= scroll * 900 * seconds;
        step.scroll = (int)pad->fraction;
        pad->fraction -= step.scroll;
    } else pad->fraction = 0;
    // The ring fades a second after the stick comes to rest.
    step.ring = cursor->placed && cursor->quiet < 1;
    return step;
}
