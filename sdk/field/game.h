#pragma once
// game-v2. Little-endian fixed width data, no guest pointers or callbacks.
// Export memory and field(int). Return the Input offset for field(0), 0 for
// field(1), and the updated Output offset for field(2). One VM per field actor.
// A pack declares "abi": 2 to run a guest built with this layout. Define
// REINCOMP_GAME_V1 to build a guest for a pack without it (RGH1), or
// REINCOMP_GAME_V3 for a pack with "abi": 3, which reads the whole controller,
// or REINCOMP_GAME_V4 for a pack with "abi": 4, which also lays it out.
#include <stdint.h>

namespace reincomp::game {
constexpr unsigned maxWidgets = 8;
// Meters per second. The game itself clamps horizontal speed at 30.
constexpr float maxSpeed = 15;
enum Button : uint32_t {
    A=1, B=2, X=4, Y=8, LB=16, RB=32, Up=64, Down=128, Left=256, Right=512,
    Touch=1024,
    // RGH3 only: the triggers, pulled halfway or more, and the stick clicks.
    LT=2048, RT=4096, LS=8192, RS=16384,
    FirstWidget=1u<<16,
    // RGH4 only: the buttons on either side of the centre (Back, Share or
    // Create; Start, Options or Menu) and the touchpad of a DualShock or
    // DualSense pressed.
    View=1u<<24, Start=1u<<25, TouchpadClick=1u<<26
};
enum Capability : uint32_t {
    Movement=1, Animation=2, Costume=4, Overlay=8, MeshSwap=16, Speed=32, Image=64,
    HudLayout=128, Swap=256, Pad=512
};
enum class Drive : uint32_t { Stock, Move, Stop };
// The game's own field HUD elements a program may hide or move: the Mama menu
// button and the touch interact button beside it. The interaction marker over
// objects in the world is not one of them.
enum HudElement : unsigned { MamaButton, AccessButton };
constexpr unsigned hudElements = 2;
enum class Placement : uint32_t { Stock, Hide, Offset };
// Progress of the latest swap request, reported in Input.swapState.
// Unknown: no playable actor in the master data for that id.
enum class SwapState : uint32_t { Idle, Working, Done, Unknown, Failed };
// Output.swap names a costume id, or with this bit an ActorId directly, for a
// character the master data has as an actor but not as a costume.
constexpr uint32_t swapActor = 0x80000000u;

// The original layout. Players still run packs without "abi": 2 with it.
namespace v1 {
constexpr uint32_t version = 0x31484752u; // RGH1
// An RGH1 guest is given only the first 144 bytes of Input.
constexpr unsigned inputSize = 144;
struct Widget {
    float x=0, y=0, width=220, height=52;
    uint32_t color=0x242620ef, button=0;
    char label[80]{};
};
struct Output {
    uint32_t abi=version;
    Drive drive=Drive::Stock;
    float x=0, z=0;
    uint32_t level=0, animation=0, costume=0, count=0;
    Widget widgets[maxWidgets]{};
};
static_assert(sizeof(Widget)==104 && sizeof(Output)==864, "game-v1 layout");
} // namespace v1

namespace v2 {
constexpr uint32_t version = 0x32484752u; // RGH2
// Coordinates are centered, positive up, in a 1280 x 720 safe area.
// A widget with a nonzero button also acts as a virtual controller button.
// A nonzero image draws that one-based entry of the pack's images over the
// background and under the label.
struct Widget {
    float x=0, y=0, width=220, height=52;
    uint32_t color=0x242620ef, button=0, image=0;
    char label[80]{};
};
// Offset moves the element by x and y fractions of the screen's width and
// height, each between -1 and 1, positive right and up. Stock leaves it to
// the game.
struct Hud {
    Placement placement=Placement::Stock;
    float x=0, y=0;
};
// A nonzero speed sets the actor's movement speed in meters per second while
// it moves. Zero returns movement to the playing clip's own speed. hud is
// indexed by HudElement.
// A swap value that is nonzero and differs from the previous frame's asks to
// play as the character of that costume id (EntityMCostume), or of swapActor
// plus an ActorId, in place, keeping position and facing. Input.swap and
// Input.swapState report the outcome.
struct Output {
    uint32_t abi=version;
    Drive drive=Drive::Stock;
    float x=0, z=0;
    uint32_t level=0, animation=0, costume=0, count=0;
    float speed=0;
    Hud hud[hudElements]{};
    uint32_t swap=0;
    Widget widgets[maxWidgets]{};
};
static_assert(sizeof(Hud)==12 && sizeof(Widget)==108 && sizeof(Output)==928, "game-v2 layout");
// An RGH2 guest is given only the first 152 bytes of Input.
constexpr unsigned inputSize = 152;
} // namespace v2

// RGH3 adds the controller's sticks, triggers and stick clicks to Input. Its
// Output is RGH2's, and a widget may also act as one of the new buttons.
namespace v3 {
constexpr uint32_t version = 0x33484752u; // RGH3
using v2::Widget;
struct Output : v2::Output {
    constexpr Output() { abi=version; }
};
static_assert(sizeof(Output)==sizeof(v2::Output), "game-v3 layout");
} // namespace v3

// The player's controller as Bunker numbers it, by position: A is the bottom
// face button (Cross), B the right one (Circle), X the left, Y the top. A
// number names a button, and also the job Bunker gives that button out of the
// box.
enum PadButton : uint8_t {
    PadNone,      // as a job: Bunker ignores the button
    PadX,         // auto-run; first weapon skill in a battle
    PadY,         // skip; second weapon skill
    PadB,         // back and cancel; dodge in a real-time battle
    PadLB, PadRB, // tabs; allies
    PadLT,        // the companion's skill
    PadRT,        // the character's own skill
    PadL3,        // walk
    PadR3,        // next target
    PadStart,     // menu
    PadUp,        // auto battle
    PadRight,     // battle speed
    PadA,         // confirm: acts on what is in focus, else taps at the ring
    PadLeft, PadDown,
    PadView,      // opens Bunker
    PadClick,     // the touchpad pressed; out of the box it does PadA's job
    padButtonCount
};
// Where a layout applies. PadWalking is the field while this program runs on
// it. PadMenus is every menu, and the field while a question, dialog or
// conversation is over it.
enum PadContext : unsigned { PadWalking, PadBattle, PadMenus, PadRealTime, padContexts };
enum PadStick : uint32_t { PadLeftStick=1, PadRightStick=2 };
// Two buttons that share a third job. Each then does its own job when it is
// released, not while it is held, and pressing both does job, for as long as
// both are down, and neither of theirs. first and second are physical buttons;
// a chord whose job is PadNone is off.
struct PadChord { uint8_t first=0, second=0, job=0; };
// What an RGH4 program asks of the controller. It holds until the next frame
// replaces it, also while the program is not running, and the next run of the
// app starts with it.
struct PadLayout {
    uint32_t maps=0;    // one bit for each PadContext that follows map
    uint32_t sticks=0;  // PadStick bits Bunker leaves to the program while walking
    // map[context][button] is the job Bunker gives that button there. A mapped
    // context replaces the player's Bunker controller bindings in it, and a
    // button does nothing until it is released when the layout under it
    // changes. If no button opens Bunker, View does.
    uint8_t map[padContexts][padButtonCount]{};
    // One chord for each context that follows map.
    PadChord chords[padContexts]{};
    // Kept by the host and given back in Input.store: the program's own settings.
    uint8_t store[256]{};
    // Gives a context Bunker's own jobs, ready to be changed.
    void stock(PadContext context) {
        for(unsigned i=0;i<padButtonCount;i++)map[context][i]=uint8_t(i);
        map[context][PadClick]=PadA;
        maps|=1u<<context;
    }
    void set(PadContext context,PadButton button,PadButton job) {
        if(!(maps & (1u<<context)))stock(context);
        map[context][button]=job;
    }
    void chord(PadContext context,PadButton first,PadButton second,PadButton job) {
        if(!(maps & (1u<<context)))stock(context);
        chords[context]={uint8_t(first),uint8_t(second),uint8_t(job)};
    }
};

// RGH4 is RGH3 with the controller layout: a program writes it in Output.pad,
// every frame, and reads what it stored in Input.store. Input.held also has
// View, Start and TouchpadClick. All the buttons are the physical ones,
// whatever the layout.
namespace v4 {
constexpr uint32_t version = 0x34484752u; // RGH4
using v2::Widget;
struct Output : v2::Output {
    constexpr Output() { abi=version; }
    PadLayout pad{};
};
static_assert(sizeof(PadLayout)==348 && sizeof(Output)==sizeof(v2::Output)+sizeof(PadLayout),
              "game-v4 layout");
} // namespace v4

#if defined(REINCOMP_GAME_V1)
using v1::version;
using v1::Widget;
using v1::Output;
#elif defined(REINCOMP_GAME_V3)
using v3::version;
using v3::Widget;
using v3::Output;
#elif defined(REINCOMP_GAME_V4)
using v4::version;
using v4::Widget;
using v4::Output;
#else
using v2::version;
using v2::Widget;
using v2::Output;
#endif

struct Input {
    uint32_t abi=version, first=0, scene=0, capabilities=0;
    uint32_t held=0, pressed=0, released=0, level=0;
    float seconds=0, x=0, y=0, z=0, directionX=0, directionZ=0;
    float pointerX=0, pointerY=0;
    uint32_t animation=0, costume=0, unavailable=0, maxLevel=0;
    char actor[64]{};
    // RGH2 only: the latest swap request, as the guest sent it, and its progress.
    // A request made while another is Working is refused and not queued.
    uint32_t swap=0;
    SwapState swapState=SwapState::Idle;
    // RGH3 only: the sticks past their dead zone, at most 1 long, positive right
    // and up, and the triggers from 0 to 1. All zero without the Pad capability.
    float leftX=0, leftY=0, rightX=0, rightY=0, leftTrigger=0, rightTrigger=0;
    // RGH4 only: PadLayout::store as last written.
    uint8_t store[256]{};
    // RGH4 only: 1 while a question, dialog or menu lies over the field, so
    // the buttons are answering it and the field counts as PadMenus.
    uint32_t covered=0;
    bool chord(uint32_t mask) const {
        return (held & mask)==mask && (pressed & mask)!=0;
    }
};
namespace v3 {
// An RGH3 guest is given only the first 176 bytes of Input.
constexpr unsigned inputSize = 176;
}
static_assert(sizeof(Input)==436 && __builtin_offsetof(Input,swap)==v1::inputSize &&
              __builtin_offsetof(Input,leftX)==v2::inputSize &&
              __builtin_offsetof(Input,store)==v3::inputSize, "game input layout");
} // namespace reincomp::game
