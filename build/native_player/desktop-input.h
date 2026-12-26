#include "../../game/guest.h"
#include "../../host/mod_story_input.h"
#include "control_latch.h"
#include "pad-native.h"
#include "../../host/pad_layout.h"
namespace desktop_input {
// The native focus and movement rules every player shares, and the game side's half of them.
static pad_native::Router padNative;
static const pad_native::Game &nativeGame(){
    static const pad_native::Game game=[]{
        pad_native::Game g;
        const auto dll=GetModuleHandleW(L"GameAssembly.dll");
        g.focus=reinterpret_cast<decltype(g.focus)>(GetProcAddress(dll,"DesktopPadFocus"));
        g.move=reinterpret_cast<decltype(g.move)>(GetProcAddress(dll,"DesktopPadMove"));
        static auto moving=reinterpret_cast<int(*)()>(GetProcAddress(dll,"DesktopPadMoving"));
        if(moving)g.moving=[]{return moving()!=0;};
        return g;
    }();
    return game;
}
static ControlBindings bindings{};
static ControlLatch latch;
// A complete tap can fall between two Win32 polls. Keep only initial down
// messages from the game window, and consume them once on the same clock as
// held shortcuts. Unity's key-down event can arrive a frame later.
static std::atomic<uint64_t> pendingKeys[4]{};
static uint64_t frameKeys[4]{};
static void keyPress(unsigned vk){
    if(vk<256)pendingKeys[vk/64].fetch_or(uint64_t(1)<<(vk%64),std::memory_order_relaxed);
}
static void beginKeys(bool focused){
    for(unsigned i=0;i<4;++i){
        auto bits=pendingKeys[i].exchange(0,std::memory_order_relaxed);
        frameKeys[i]=focused ? bits : 0;
    }
}
static bool physicalKey(int vk){
    return GetAsyncKeyState(vk)<0 ||
           (unsigned(vk)<256 && (frameKeys[vk/64] & (uint64_t(1)<<(vk%64))));
}
static int nativeKey(int code){
    if(code>='a' && code<='z')return code-'a'+'A';
    if(code>=282 && code<=293)return VK_F1+code-282;
    if(code==304)return VK_SHIFT;
    if(code==280)return VK_PRIOR;
    if(code==281)return VK_NEXT;
    return code;
}
static int unityKey(int vk){
    if(vk>='A' && vk<='Z')return vk-'A'+'a';
    if(vk>=VK_F1 && vk<=VK_F12)return 282+vk-VK_F1;
    if(vk==VK_SHIFT || vk==VK_LSHIFT)return 304;
    if(vk==VK_PRIOR)return 280;
    if(vk==VK_NEXT)return 281;
    return vk;
}
static bool allowedKey(int code){
    return code>=0 && !(code==13 && GetAsyncKeyState(VK_MENU)<0) &&
           !(code=='b' && GetAsyncKeyState(VK_CONTROL)<0);
}
static bool boundKey(int scope,int vk){
    if(!bindings.active)return physicalKey(vk);
    const int code=cb_key(&bindings,scope,unityKey(vk));
    const bool held=allowedKey(code) && physicalKey(nativeKey(code));
    return scope==CB_CAMERA ? held : latch.key(code,held);
}
// XInput bits by Bunker's button numbers (PadButton). The last two are its own
// button (Back, or View) and the touchpad pressed, which does what A does.
static constexpr WORD padMasks[]={0,XINPUT_GAMEPAD_X,XINPUT_GAMEPAD_Y,XINPUT_GAMEPAD_B,
    XINPUT_GAMEPAD_LEFT_SHOULDER,XINPUT_GAMEPAD_RIGHT_SHOULDER,0,0,XINPUT_GAMEPAD_LEFT_THUMB,
    XINPUT_GAMEPAD_RIGHT_THUMB,XINPUT_GAMEPAD_START,XINPUT_GAMEPAD_DPAD_UP,XINPUT_GAMEPAD_DPAD_RIGHT,
    XINPUT_GAMEPAD_A,XINPUT_GAMEPAD_DPAD_LEFT,XINPUT_GAMEPAD_DPAD_DOWN,XINPUT_GAMEPAD_BACK,XINPUT_GAMEPAD_A};
// A game program's layout in place of the bindings. True when it applied.
static bool layOut(XINPUT_GAMEPAD &pad,bool touchpadClick,const reincomp::game::PadNow &now,
                   reincomp::game::PadRemap &state){
    float values[reincomp::game::padButtonCount]{};
    for(int i=1;i<reincomp::game::PadClick;++i)values[i]=(pad.wButtons&padMasks[i])?255.f:0.f;
    values[6]=pad.bLeftTrigger;values[7]=pad.bRightTrigger;
    values[reincomp::game::PadClick]=touchpadClick?255.f:0.f;
    const bool mapped=state.apply(now,values,255);
    for(WORD mask:padMasks)pad.wButtons&=~mask;
    for(int i=1;i<reincomp::game::padButtonCount;++i)if(values[i]>=128)pad.wButtons|=padMasks[i];
    pad.bLeftTrigger=BYTE(values[6]);pad.bRightTrigger=BYTE(values[7]);
    return mapped;
}
static void mapPad(XINPUT_GAMEPAD &pad,int scope){
    if(!bindings.active || scope<0 || scope>=CB_COUNT)return;
    float values[CB_PAD_END]{};
    for(int i=1;i<CB_PAD_END;++i)values[i]=(pad.wButtons&padMasks[i])?255.f:0.f;
    values[6]=pad.bLeftTrigger;values[7]=pad.bRightTrigger;
    if(scope!=CB_CAMERA)latch.filter(values,64.f);
    cb_buttons(&bindings,scope,values);
    for(int i=1;i<CB_PAD_END;++i){
        if(values[i]>=128)pad.wButtons|=padMasks[i];
        else pad.wButtons&=~padMasks[i];
    }
    pad.bLeftTrigger=BYTE(values[6]);pad.bRightTrigger=BYTE(values[7]);
}
static bool storyCovered=false;
using bunker::desktop_touch::Contact;
using bunker::desktop_touch::Point;
using bunker::desktop_touch::Touch;
using bunker::desktop_touch::thumb;
static int (*frame)(), (*width)(), (*height)(), (*physicalCount)();
static float (*deltaTime)(), (*screenDpi)();
static void (*mousePosition)(float *);
static void (*mouseScroll)(float *);
static void (*physicalTouch)(int,Touch *);
static uint8_t (*mouseHeld)(int), (*mouseDown)(int), (*mouseUp)(int), (*keyHeld)(int), (*keyDown)(int);
static Contact pointer, movement, padPointer;
static bunker::desktop_touch::Pinch pinch;
static int realCount;
static std::vector<Touch> fingers;
// The field HUD and DarkScrollRect both expect Android's primary finger ID
// to be zero. Share the ID pool across devices for the lifetime of a press.
static constexpr int64_t mouseFinger = int64_t{1} << 32, padFinger = mouseFinger + 1,
                         pinchFingers[2] = {mouseFinger + 2, mouseFinger + 3};
static std::vector<std::optional<int64_t>> fingerIds;
static int fingerId(int64_t source) {
    auto slot = std::find(fingerIds.begin(), fingerIds.end(), source);
    if (slot == fingerIds.end()) {
        slot = std::find(fingerIds.begin(), fingerIds.end(), std::nullopt);
        if (slot == fingerIds.end()) slot = fingerIds.emplace(slot, source);
        else *slot = source;
    }
    return static_cast<int>(slot - fingerIds.begin());
}
static void sampleFingers(void (*read)(int,Touch *)){
    fingers.resize(realCount);
    for(int i=0;i<realCount;++i)read(i,&fingers[i]);
    for(auto &id:fingerIds) {
        if (!id) continue;
        if (*id == mouseFinger) { if (!pointer.held) id.reset(); }
        else if (*id == padFinger) { if (!padPointer.held) id.reset(); }
        else if (*id == pinchFingers[0] || *id == pinchFingers[1]) { if (!pinch.first.held) id.reset(); }
        else if (std::none_of(fingers.begin(), fingers.end(), [&](const Touch &t) {
            return static_cast<uint32_t>(t.id) == *id;
        })) id.reset();
    }
    for (auto &finger : fingers) finger.id = fingerId(static_cast<uint32_t>(finger.id));
}
static bool padBack, lastBack;
static bunker::battle::Controls combat;
static bunker::desktop_touch::BattleMouse battleMouse;
static bunker::desktop_touch::BattleRing battleRing;
// The game side of the controller's direct buttons (GameAssembly.dll): Bunker's controller code.
struct PadLink {
    HWND (*window)()=nullptr;
    void (*request)(int)=nullptr;
    int (*screen)(float *)=nullptr;
    void (*covered)(bool)=nullptr;
    void (*settings)(const char *,float *)=nullptr;
    void (*scroll)(float,float,float,float)=nullptr;
    unsigned (*backs)()=nullptr;
    bool resolved=false;
    void resolve(){
        if(resolved)return;
        resolved=true;
        const auto dll=GetModuleHandleW(L"GameAssembly.dll");
        window=reinterpret_cast<HWND(*)()>(GetProcAddress(dll,"DesktopPadWindow"));
        request=reinterpret_cast<void(*)(int)>(GetProcAddress(dll,"DesktopPadRequest"));
        screen=reinterpret_cast<int(*)(float *)>(GetProcAddress(dll,"DesktopPadScreen"));
        covered=reinterpret_cast<void(*)(bool)>(GetProcAddress(dll,"DesktopPadCovered"));
        settings=reinterpret_cast<void(*)(const char *,float *)>(GetProcAddress(dll,"DesktopPadSettings"));
        scroll=reinterpret_cast<void(*)(float,float,float,float)>(GetProcAddress(dll,"DesktopPadScroll"));
        backs=reinterpret_cast<unsigned(*)()>(GetProcAddress(dll,"DesktopPadHostBacks"));
    }
};
static PadLink padLink;
// Escape is the game's Back. With the pop-up over an item open it closes only the pop-up: each press goes
// first to the game side (B with HostBack), which closes the pop-up if one is open and says whether it did.
// The game hears of the press once that is known (at once, as a rule: the game side runs right after this
// side in the frame), as a Back of its own, and not at all when it closed the pop-up. An answer that does
// not come within 100 ms (the game side was covered) lets the press through.
struct EscapeKey {
    enum Phase { Idle, Asking, Withheld, Passing } phase=Idle;
    unsigned ticket=0;
    ULONGLONG askedAt=0, quietUntil=0;
    int downFrame=-1, upFrame=-1;
    bool wasPressed=false;
    void decide(int frame,ULONGLONG now){
        if(phase!=Asking)return;
        const unsigned answer=padLink.backs?padLink.backs():ticket;
        if((answer>>1)!=(ticket>>1))phase=(answer&1)?Withheld:Passing;
        else if(now-askedAt>=100)phase=Passing;
        if(phase==Passing)downFrame=frame;
    }
    // Once a frame. pressed: Escape is down and the game has the keyboard.
    void sample(bool pressed,int frame,ULONGLONG now){
        const bool began=pressed && !wasPressed;
        wasPressed=pressed;
        if(began && phase==Idle && padLink.request && padLink.backs){
            ticket=padLink.backs();
            padLink.request(desktop_pad::B|desktop_pad::HostBack);
            phase=Asking;askedAt=now;downFrame=upFrame=-1;
        }
        decide(frame,now);
        if(pressed)return;
        // Unity can report a press after Windows has seen it end: for a moment its own reports are not another press.
        if(phase==Withheld){phase=Idle;quietUntil=now+250;}
        else if(phase==Passing && upFrame<0)upFrame=std::max(frame,downFrame+1);
        else if(phase==Passing && frame>upFrame){phase=Idle;quietUntil=now+250;}
    }
    // What the game is told of Escape for edge (0 held, 1 pressed, 2 released): 0 or 1, or -1 for Unity's own answer.
    int report(int edge,int frame,ULONGLONG now){
        decide(frame,now);
        switch(phase){
        case Idle: return now<quietUntil?0:-1;
        case Asking: case Withheld: return 0;
        case Passing:
            if(edge==1)return frame==downFrame;
            if(edge==2)return frame==upFrame;
            return frame>=downFrame && (upFrame<0 || frame<upFrame);
        }
        return -1;
    }
};
static EscapeKey escapeKey;
// Escape pressed in one of the game's web pages, which gave the keyboard back to the game (DesktopPageEscape).
// The key went to the page, so Unity never saw it, and a tap can end before the next frame polls it.
static std::atomic<ULONGLONG> pageEscapeAt{};
static void pageEscape(){pageEscapeAt.store(GetTickCount64());}
static int frameNumber;
static desktop_pad::Tuning tuning;
// Pod Programs' Controller page writes the file; a change applies within a second.
static void loadTuning(){
    static ULONGLONG next=0;
    static FILETIME seen{};
    static bool had=false;
    const auto now=GetTickCount64();
    if(now<next || !padLink.settings)return;
    next=now+1000;
    static const std::wstring path=[]{
        // The launcher names another file with a Bunker server on another computer.
        if(const auto *file=_wgetenv(L"REINCOMP_CONTROLLER_CONF"))return std::wstring(file);
        const auto *data=_wgetenv(L"REINCOMP_PLAYER_DATA");
        return data?std::wstring(data)+L"\\pods\\controller.conf":std::wstring();
    }();
    if(path.empty())return;
    WIN32_FILE_ATTRIBUTE_DATA info{};
    const bool exists=GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&info)!=0;
    if(exists==had && (!exists || !CompareFileTime(&info.ftLastWriteTime,&seen)))return;
    had=exists;seen=info.ftLastWriteTime;
    std::string text;
    // Read it whole: a custom pointer image is one line of tens of kilobytes, and settings written
    // after it (or appended by hand) would be lost to a fixed-size read.
    if(exists)if(auto file=_wfopen(path.c_str(),L"rb")){
        char buffer[16384];
        for(size_t got;(got=std::fread(buffer,1,sizeof(buffer),file))>0;)text.append(buffer,got);
        std::fclose(file);
    }
    float values[6]{1,1,1,1,1,1};
    cb_parse(&bindings,text.c_str());
    padLink.settings(text.c_str(),values);
    tuning=desktop_pad::settings(values,text);
    desktop_gamepad::setBackground(tuning.enabled && tuning.background);
    if(!tuning.enabled)desktop_gamepad::shutdown();
}
static bool skipRequested, autoRunRequested;
// A button held while focus returns or a controller reconnects is not a new press.
struct Shortcut {
    bool keyReady=false, padReady=false;
    bool sample(bool game,bool connected,bool key,bool button){
        const bool pressed=game && ((key && keyReady) || (connected && button && padReady));
        keyReady=game && !key;
        padReady=game && connected && !button;
        return pressed;
    }
};
// The free camera (Bunker's free_cam.c, in GameAssembly.dll), when Pod Programs > Mods allows it. While it is on
// the keys, the right mouse button, the wheel and the controller fly the camera and are not the game's
// (free-cam-controls.h says which). The left mouse button still presses the game's buttons.
struct FreeCam {
    void (*toggle)()=nullptr;
    void (*follow)(int)=nullptr;
    int (*profilePad)(float,float,float,float)=nullptr;
    int (*active)()=nullptr;
    void (*input)(const float *)=nullptr;
    bool resolved=false;
    free_cam_controls::Controls controls;
    void resolve(){
        if(resolved)return;
        resolved=true;
        const auto dll=GetModuleHandleW(L"GameAssembly.dll");
        toggle=reinterpret_cast<void(*)()>(GetProcAddress(dll,"DesktopFreeCamToggle"));
        follow=reinterpret_cast<void(*)(int)>(GetProcAddress(dll,"DesktopFreeCamFollow"));
        active=reinterpret_cast<int(*)()>(GetProcAddress(dll,"DesktopFreeCamActive"));
        profilePad=reinterpret_cast<decltype(profilePad)>(GetProcAddress(dll,"DesktopFollowPad"));
        input=reinterpret_cast<void(*)(const float *)>(GetProcAddress(dll,"DesktopFreeCamInput"));
    }
    // True while the camera is flown: the controller and the wheel are used up here.
    bool sample(bool game,bool connected,XINPUT_GAMEPAD &pad,WORD chord,Point mouse,bool look,float *wheel,float dt,float dead,bool keyboard){
        resolve();
        if(!toggle || !active || !input)return false;
        const auto held=[&](int vk){return game && keyboard && boundKey(CB_CAMERA,vk);};
        auto cameraPad=pad;
        mapPad(cameraPad,CB_CAMERA);
        free_cam_controls::Keys keys;
        keys.toggle=held(VK_F6);
        keys.relative=held(VK_F7); keys.fixed=held(VK_F8);
        keys.left=held('A'); keys.right=held('D'); keys.forward=held('W'); keys.back=held('S');
        keys.up=held('E') || held(VK_SPACE); keys.down=held('Q') || held(VK_CONTROL);
        keys.fast=held(VK_SHIFT); keys.zoom=held(VK_MENU);
        free_cam_controls::Pad stick;
        if(connected){
            const WORD sticks=XINPUT_GAMEPAD_LEFT_THUMB|XINPUT_GAMEPAD_RIGHT_THUMB;
            const auto move=thumb(pad.sThumbLX,pad.sThumbLY,int(XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE*dead));
            const auto aim=thumb(pad.sThumbRX,pad.sThumbRY,int(XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE*dead));
            stick.connected=true;
            stick.sticks=(chord&sticks)==sticks;
            stick.fast=(cameraPad.wButtons&XINPUT_GAMEPAD_A)!=0;
            stick.x=(cameraPad.wButtons&XINPUT_GAMEPAD_X)!=0; stick.y=(cameraPad.wButtons&XINPUT_GAMEPAD_Y)!=0;
            stick.rb=(pad.wButtons&XINPUT_GAMEPAD_RIGHT_SHOULDER)!=0;
            stick.lx=move.x; stick.ly=move.y; stick.rx=aim.x; stick.ry=aim.y;
            stick.lt=cameraPad.bLeftTrigger/255.f; stick.rt=cameraPad.bRightTrigger/255.f;
        }
        const bool switched=controls.toggled(game,keys,stick);
        if(switched)toggle();
        const int cameraMode=active();
        const bool flying=cameraMode==1;
        const auto choice=controls.follow(game,flying,keys,stick);
        if(!switched && follow && choice!=free_cam_controls::Follow::None)follow(static_cast<int>(choice));
        if(controls.consumeX())pad.wButtons&=~XINPUT_GAMEPAD_X;
        if(controls.consumeY())pad.wButtons&=~XINPUT_GAMEPAD_Y;
        if(controls.consumeRB())pad.wButtons&=~XINPUT_GAMEPAD_RIGHT_SHOULDER;
        const bool center=controls.recenter(game && cameraMode==2 && !switched,
            held(VK_HOME) || (connected && (pad.wButtons&XINPUT_GAMEPAD_RIGHT_THUMB)));
        if(!flying && cameraMode!=2){controls.rest();return false;}
        if(cameraMode==2 && profilePad){
            const float raw=game && connected ? 1.f/32767 : 0.f;
            if(profilePad(pad.sThumbLX*raw,pad.sThumbLY*raw,pad.sThumbRX*raw,pad.sThumbRY*raw))
                stick.rx=stick.ry=0;
        }
        float values[free_cam_controls::Values];
        controls.read(game,keys,stick,{mouse.x,mouse.y,look,wheel[1]},dt,values);
        if(cameraMode==2){
            if(center && follow)
                follow(static_cast<int>(free_cam_controls::Follow::Recenter));
            if(connected){
                pad.sThumbRX=pad.sThumbRY=0;
                if(!stick.sticks)pad.wButtons&=~XINPUT_GAMEPAD_RIGHT_THUMB;
            }
            if(game)input(values);
            return false;
        }
        if(connected){
            // Back still opens the Bunker.
            const WORD keep=pad.wButtons&XINPUT_GAMEPAD_BACK;
            pad={};
            pad.wButtons=keep;
        }
        wheel[0]=wheel[1]=0;
        input(values);
        return true;
    }
};
static FreeCam freeCam;
static bool flying;
static bool mouseBackHeld, mouseBackDown, mouseBackUp;
static bool sparseMouse=std::getenv("REINCOMP_COMPARE_MENU_POINTER")==nullptr, needMouse=true;
static uint64_t mouseChecks=0, idleChecks=0;
enum class MouseAction { Down, Move, Up };
struct MouseEdge { MouseAction action; Point client; };
static std::mutex edgeMutex;
static std::deque<MouseEdge> edges;
static std::atomic<bool> hasEdges{};
// WM_MOUSEWHEEL can reach the player while Unity reports an empty mouseScrollDelta.
// Keep the pointer from the message, even if polling has already moved on.
struct WheelMotion {
    Point at{};
    float steps=0;
};
static WheelMotion pendingWheel;
static void mouseWheel(float x,float y,int delta){
    std::lock_guard lock(edgeMutex);
    pendingWheel.at={x,y};
    pendingWheel.steps+=float(delta)/WHEEL_DELTA;
}
static WheelMotion takeWheel(){
    std::lock_guard lock(edgeMutex);
    const auto result=pendingWheel;
    pendingWheel={};
    return result;
}
// Keep at most two positions between Unity samples: the farthest excursion
// and the endpoint. A fast drag can return to the pressed button in one frame.
struct MousePath {
    bool held=false, moved=false;
    Point start{}, farthest{}, last{};
    float distanceSquared=0;

    void move(Point at){
        if(at.x==last.x && at.y==last.y)return;
        const float dx=at.x-start.x,dy=at.y-start.y;
        const float distance=dx*dx+dy*dy;
        if(distance>=distanceSquared){
            distanceSquared=distance;
            farthest=at;
        }
        last=at;
        moved=true;
    }
    void flush(){
        if(!moved)return;
        if(farthest.x!=last.x || farthest.y!=last.y)edges.push_back({MouseAction::Move,farthest});
        edges.push_back({MouseAction::Move,last});
        start=farthest=last;
        distanceSquared=0;
        moved=false;
    }
};
static MousePath mousePath;
static void mouseDrag(float x,float y){
    std::lock_guard lock(edgeMutex);
    if(!mousePath.held)return;
    mousePath.move({x,y});
    if(mousePath.moved)hasEdges.store(true,std::memory_order_release);
}
static void mouseEdge(bool down,float x,float y){
    std::lock_guard lock(edgeMutex);
    const Point at{x,y};
    if(down){
        mousePath={true,false,at,at,at,0};
    }else if(mousePath.held){
        mousePath.move(at);
        mousePath.flush();
        mousePath.held=false;
    }
    edges.push_back({down?MouseAction::Down:MouseAction::Up,at});
    hasEdges.store(true,std::memory_order_release);
}
static void samplePointer(bool down,bool held,bool up,bool cancel,Point position,int w,int h,float dt){
    constexpr int id=0; // Replaced with the allocated ID if the contact is visible.
    static bool windowPress=false;
    static Point dragOrigin{};
    static bool crossedThreshold=false;
    auto motion=[&](Point at){
        if(windowPress && !crossedThreshold){
            const float dx=at.x-dragOrigin.x,dy=at.y-dragOrigin.y;
            const float distance=std::hypot(dx,dy);
            // Clear the game's ten-pixel drag threshold even after the
            // intermediate position is rounded to a screen pixel.
            const float threshold=std::max(12.f,std::min(w,h)*.0125f);
            if(distance>=threshold){
                crossedThreshold=true;
                // ScrollRect anchors its content at the first drag event.
                // Give a coalesced swipe a threshold crossing before its
                // endpoint, so OnDrag can measure the remaining displacement.
                if(distance>threshold+2.f)
                    return Point{dragOrigin.x+dx*(threshold/distance),dragOrigin.y+dy*(threshold/distance)};
            }
        }
        return at;
    };
    if(hasEdges.load(std::memory_order_acquire)){
        std::lock_guard lock(edgeMutex);
        if(cancel){edges.clear();mousePath={};}
        for(;;){
            if(edges.empty())mousePath.flush();
            if(edges.empty())break;
            const auto edge=edges.front();
            Point at{edge.client.x*w,edge.client.y*h};
            if(edge.action!=MouseAction::Down && pointer.held &&
               (std::fabs(at.x-pointer.touch.position.x)>1 || std::fabs(at.y-pointer.touch.position.y)>1)){
                const Point position=motion(at);
                if(edge.action==MouseAction::Move && position.x==at.x && position.y==at.y){
                    edges.pop_front();
                    hasEdges.store(!edges.empty() || mousePath.moved,std::memory_order_release);
                }
                pointer.sample(id,false,true,false,false,at,position,dt);
                return;
            }
            edges.pop_front();
            hasEdges.store(!edges.empty() || mousePath.moved,std::memory_order_release);
            if(edge.action==MouseAction::Move)continue;
            const bool pressed=edge.action==MouseAction::Down;
            if(pressed==pointer.held)continue;
            windowPress=pressed;
            if(pressed){dragOrigin=at;crossedThreshold=false;}
            pointer.sample(id,pressed,pressed,!pressed,false,at,at,dt);
            return;
        }
        hasEdges.store(mousePath.moved,std::memory_order_release);
    }
    // A Windows press uses client-normalized coordinates. Unity's polled
    // mouse position can still use the previous surface for a frame after
    // resizing; mixing the two turns a stationary tap into a drag.
    if(windowPress && pointer.held && !cancel){
        std::lock_guard lock(edgeMutex);
        position={mousePath.last.x*w,mousePath.last.y*h};
    }
    if(!pointer.held || cancel || up || !held)windowPress=false;
    pointer.sample(id,down,held,up,cancel,position,windowPress?motion(position):position,dt);
}

// Someone is using this controller: a button, a trigger or a stick away from its centre.
// A trigger counts as pulled once past half travel and as let go only below a quarter, as on the phones
// (Bunker's pad_trigger): one that rests near the middle does not fire again and again.
static bool triggerPulled(bool &pulled,BYTE value){
    if(value>=128)pulled=true;
    else if(value<64)pulled=false;
    return pulled;
}
static bool controller(HWND window,XINPUT_GAMEPAD &result,POINT &swipe,bool &touchpadClick){
    static desktop_gamepad::Selector<XUSER_MAX_COUNT+1> selector;
    static unsigned present=0;
    static ULONGLONG nextSearch=0;
    desktop_gamepad::Sample samples[XUSER_MAX_COUNT+1]{};
    auto &sony=samples[XUSER_MAX_COUNT];
    sony.connected=desktop_gamepad::readPlayStation(window,sony.pad,sony.swipe,sony.click);
    // Asking after an empty slot is slow. Probe missing slots once a second.
    const auto now=GetTickCount64();
    const bool scan=now>=nextSearch;
    if(scan)nextSearch=now+1000;
    for(DWORD i=0;i<XUSER_MAX_COUNT;++i){
        if(!scan && !(present&(1u<<i)))continue;
        XINPUT_STATE state{};
        if(XInputGetState(i,&state)!=ERROR_SUCCESS){present&=~(1u<<i);continue;}
        present|=1u<<i;
        samples[i].pad=state.Gamepad;
        samples[i].connected=true;
    }
    // Test only (REINCOMP_VIRTUAL_PAD=file): an XInput pad in slot 0 read from a text file, for checks
    // where no driver-level virtual pad works. The file holds "lx ly buttons lt rt" (sticks -1..1, up
    // positive; buttons the XInput mask; triggers 0..1). No file, or "off", is a disconnected pad.
    static const char *virtualPad=std::getenv("REINCOMP_VIRTUAL_PAD");
    if(virtualPad && *virtualPad){
        auto &slot=samples[0];
        slot={};
        if(FILE *f=std::fopen(virtualPad,"r")){
            char line[128]{};
            if(std::fgets(line,sizeof line,f) && std::strncmp(line,"off",3)){
                float lx=0,ly=0,lt=0,rt=0;unsigned buttons=0;
                std::sscanf(line,"%f %f %i %f %f",&lx,&ly,reinterpret_cast<int *>(&buttons),&lt,&rt);
                auto axis=[](float v){return SHORT(std::fmax(-32768.f,std::fmin(32767.f,std::round(v*32767.f))));};
                slot.pad.sThumbLX=axis(lx);slot.pad.sThumbLY=axis(ly);
                slot.pad.wButtons=WORD(buttons);
                slot.pad.bLeftTrigger=BYTE(std::fmin(255.f,std::fmax(0.f,lt*255)));
                slot.pad.bRightTrigger=BYTE(std::fmin(255.f,std::fmax(0.f,rt*255)));
                slot.connected=true;
            }
            std::fclose(f);
        }
    }
    const int chosen=selector.choose(samples);
    if(chosen<0)return false;
    result=samples[chosen].pad;
    swipe=samples[chosen].swipe;
    touchpadClick=samples[chosen].click;
    return true;
}
// The controller owns a position in the game client. Never feed it back into
// Windows mouse input: Unity and WebView2 already handle the physical mouse.
struct ControllerCursor {
    HWND owner{};
    Point normalized{};
    POINT client{}, previousMouse{};
    bool positioned=false, sampledMouse=false, showing=false, waitForStick=false;
    ULONGLONG lastAim{};

    Point update(HWND game,Point axes,POINT swipe,bool mouseInput,bool press,float dt,int w,int h,Point fallback,bool focused){
        if(game!=owner){
            if(showing)controller_cursor::display(owner,{},0);
            *this={};
            owner=game;
        }
        RECT bounds{};
        if(!game || !GetClientRect(game,&bounds) || bounds.right<1 || bounds.bottom<1)return fallback;
        POINT screen{};
        const bool located=focused && GetCursorPos(&screen);
        if(!located)sampledMouse=false;
        if(located){
            mouseInput|=sampledMouse && (screen.x!=previousMouse.x || screen.y!=previousMouse.y);
            previousMouse=screen;
            sampledMouse=true;
        }
        const bool stick=axes.x || axes.y;
        if(!stick)waitForStick=false;
        else if(mouseInput)waitForStick=true;
        const bool aiming=!mouseInput && ((stick && !waitForStick) || swipe.x || swipe.y);
        const float cw=float(bounds.right),ch=float(bounds.bottom);
        if(!positioned){
            client=screen;
            if(!located || !ScreenToClient(game,&client))client={bounds.right/2,bounds.bottom/2};
            if(aiming && !PtInRect(&bounds,client))client={bounds.right/2,bounds.bottom/2};
            normalized={client.x/cw,client.y/ch};
            positioned=aiming || (press && PtInRect(&bounds,client));
        }
        const auto now=GetTickCount64();
        if(aiming){
            const float seconds=std::clamp(dt,0.f,.05f);
            normalized.x+=((waitForStick?0.f:axes.x)*seconds+swipe.x/1080.f)*ch/cw;
            normalized.y+=-(waitForStick?0.f:axes.y)*seconds+swipe.y/1080.f;
            lastAim=now;
        }
        if(positioned){
            normalized.x=std::clamp(normalized.x,0.f,(cw-1)/cw);
            normalized.y=std::clamp(normalized.y,0.f,(ch-1)/ch);
            client={std::lround(normalized.x*cw),std::lround(normalized.y*ch)};
        }
        if(aiming || showing){
            const auto elapsed=now-lastAim;
            const BYTE alpha=mouseInput || tuning.hidden?0:!tuning.fade || elapsed<800?255:elapsed>=1000?0:BYTE((1000-elapsed)*255/200);
            showing=controller_cursor::display(game,client,alpha);
        }
        return {client.x*w/cw,(bounds.bottom-1-client.y)*h/ch};
    }
    // Rest the ring on a place the game names (the selected character's portrait), from the top left.
    // The ring has faded: A may then mean a dialog's button or the field's prompt.
    // A ring that never fades (the setting) is always where A taps.
    bool atRest() const {return !positioned || (tuning.fade && GetTickCount64()-lastAim>=1000);}
    bool park(HWND game,Point at){
        if(!game || game!=owner)return false;
        normalized=at;
        positioned=showing=true;
        waitForStick=false;
        lastAim=GetTickCount64();
        return true;
    }
};
static ControllerCursor controllerCursor;
// Keep a press with its original page when the cursor crosses its border
// or the page closes before the player releases the button.
struct BrowserPad {
    HWND window{};
    uint32_t contact{};
    POINT last{};
    bool pressed=false,back=false,consumePress=false,consumeBack=false;
    float fraction=0;
    uint32_t menu=0;
    WORD direction=0;
    ULONGLONG repeatAt=0;
    bool selecting=false;

    template<class Send>
    bool route(HWND owner,bool connected,XINPUT_GAMEPAD &pad,POINT at,float dt,bunker::web_controller::HitTest hit,Send send,
               bool aiming=false){
        using namespace bunker::web_controller;
        uint32_t dashboard=0;
        const uint32_t target=owner&&hit?hit(owner,at,&dashboard):0;
        const bool a=(pad.wButtons&XINPUT_GAMEPAD_A)!=0,b=(pad.wButtons&XINPUT_GAMEPAD_B)!=0;
        if(menu!=dashboard || !connected){
            menu=dashboard;direction=0;selecting=false;
        }
        if(contact&&(!connected||window!=owner)){
            send(window,contact,Cancel,last,0);contact=0;
        }
        if(!connected){
            consumePress|=pressed;consumeBack|=back;fraction=0;
            return dashboard!=0;
        }
        // The dashboard has spatial focus even when the pointer is outside
        // the window. In-game web pages retain their D-pad wheel gestures.
        if(dashboard){
            if(aiming && selecting){
                send(owner,dashboard,PointerMode,at,0);
                selecting=false;
            }
            static constexpr struct { WORD button; Action action; } arrows[]={
                {XINPUT_GAMEPAD_DPAD_UP,FocusUp},{XINPUT_GAMEPAD_DPAD_DOWN,FocusDown},
                {XINPUT_GAMEPAD_DPAD_LEFT,FocusLeft},{XINPUT_GAMEPAD_DPAD_RIGHT,FocusRight}
            };
            WORD next=0;
            if(!contact && !aiming)for(auto [button,action]:arrows){
                if(!(pad.wButtons&button))continue;
                next=button;
                const auto now=GetTickCount64();
                if(next!=direction || now>=repeatAt){
                    send(owner,dashboard,action,at,0);
                    selecting=true;
                    repeatAt=now+(next!=direction ? 360 : 110);
                }
                break;
            }
            direction=next;
        }
        if(a&&!pressed&&selecting){
            send(owner,dashboard,Activate,at,0);
        }else if(a&&!pressed&&target){
            window=owner;contact=target;last=at;consumePress=true;
            send(window,contact,Press,at,0);
        }else if(contact){
            if(!a)send(window,contact,Release,at,0);
            else if(at.x!=last.x||at.y!=last.y)send(window,contact,Move,at,0);
            last=at;
        }
        if(!a){contact=0;consumePress=false;}
        if(a&&dashboard)consumePress=true;
        if(consumePress)pad.wButtons&=~XINPUT_GAMEPAD_A;
        pressed=a;
        if(b&&!back&&dashboard){consumeBack=true;send(owner,dashboard,Back,at,0);}
        if(!b)consumeBack=false;
        if(consumeBack)pad.wButtons&=~XINPUT_GAMEPAD_B;
        back=b;
        if(target||dashboard){
            float axis=thumb(pad.sThumbLX,pad.sThumbLY,XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE).y;
            if(!dashboard && (pad.wButtons&XINPUT_GAMEPAD_DPAD_UP))axis=1;
            if(!dashboard && (pad.wButtons&XINPUT_GAMEPAD_DPAD_DOWN))axis=-1;
            if(target&&axis){
                fraction-=axis*900.f*std::clamp(dt,0.f,.05f);
                const int delta=static_cast<int>(fraction);
                if(delta){send(owner,target,Scroll,at,delta);fraction-=delta;}
            }else fraction=0;
            pad.sThumbLX=pad.sThumbLY=0;
            pad.wButtons&=~(XINPUT_GAMEPAD_DPAD_UP|XINPUT_GAMEPAD_DPAD_DOWN|XINPUT_GAMEPAD_DPAD_LEFT|XINPUT_GAMEPAD_DPAD_RIGHT);
        }else fraction=0;
        return dashboard!=0;
    }
};
static BrowserPad browserPad;
static bool backgroundInput=false;
// The setup process owns the foreground HWND when Unity is embedded. After
// a border drag, focus can briefly be on that frame instead of its child.
static HWND inputWindow(HWND foreground,HWND parent){
    if(!foreground)return nullptr;
    HWND target=foreground;
    if(parent && foreground==parent)
        target=FindWindowExW(parent,nullptr,L"UnityWndClass",nullptr);
    DWORD pid=0;
    if(target)GetWindowThreadProcessId(target,&pid);
    return pid==GetCurrentProcessId()?target:nullptr;
}
static void advance(){
    if(!frame || !physicalCount || !width || !height || !mouseHeld || !mouseDown || !mouseUp ||
       !mousePosition || !keyHeld || !deltaTime)return;
    static int previous=-1;
    const int current=frame();
    if(previous==current)return;
    previous=current;
    frameNumber=current;
    static HWND parent=[]{
        const auto *value=_wgetenv(L"REINCOMP_WINDOW_PARENT");
        return value?reinterpret_cast<HWND>(_wcstoui64(value,nullptr,10)):nullptr;
    }();
    padLink.resolve();
    loadTuning();
    HWND window=inputWindow(GetForegroundWindow(),parent);
    const bool focused=window!=nullptr;
    backgroundInput=!focused && tuning.enabled && tuning.background;
    if(backgroundInput && padLink.window)window=padLink.window();
    realCount=backgroundInput?0:physicalCount();
    if(!realCount || physicalTouch)sampleFingers(physicalTouch);
    int w=width(), h=height();
    float dt=deltaTime(), mouse[3]{};
    mousePosition(mouse);
    Point pos{mouse[0],mouse[1]};
    GUITHREADINFO gui{sizeof(gui)};
    const bool gameKeys=focused && GetGUIThreadInfo(0,&gui) &&
                        (gui.hwndFocus==window || (parent && gui.hwndFocus==parent));
    beginKeys(gameKeys);
    XINPUT_GAMEPAD pad{};
    POINT swipe{};
    bool touchpadClick=false;
    if(!window)desktop_gamepad::pauseTouchpads();
    bool padConnected=tuning.enabled && window && controller(window,pad,swipe,touchpadClick);
    // Probe (REINCOMP_PAD_MOVE_SCRIPT): a scripted left stick from the game side stands in for a pad.
    static bool scriptWalk=false;
    {
        static const bool scripted=std::getenv("REINCOMP_PAD_MOVE_SCRIPT")!=nullptr;
        static auto script=reinterpret_cast<int(*)(float *,float *,int *)>(
            GetProcAddress(GetModuleHandleW(L"GameAssembly.dll"),"DesktopPadScript"));
        float sx=0,sy=0;int sw=0;
        scriptWalk=false;
        if(scripted && script && window && script(&sx,&sy,&sw)){
            if(!padConnected)pad={};
            padConnected=true;
            pad.sThumbLX=SHORT(sx*32767);pad.sThumbLY=SHORT(sy*32767);
            scriptWalk=sw!=0;
        }
    }
    const bool backgroundPad=backgroundInput && padConnected;
    static auto story=reinterpret_cast<bool (*)(const reincomp::stories::Input *)>(
        GetProcAddress(GetModuleHandleW(L"GameAssembly.dll"),"ModStoryInput"));
    if(story){
        auto held=[](int code){
            int vk=code;
            if(code>='a' && code<='z')vk=code-'a'+'A';
            else if(code==273)vk=VK_UP;
            else if(code==274)vk=VK_DOWN;
            else if(code==275)vk=VK_RIGHT;
            else if(code==276)vk=VK_LEFT;
            else if(code==303 || code==304)vk=VK_SHIFT;
            return keyHeld(code) || (parent && (GetAsyncKeyState(vk)&0x8000));
        };
        auto press=[&](int code){
            static bool previousKeys[305]{};
            bool now=held(code),edge=now&&!previousKeys[code];
            previousKeys[code]=now;
            return edge || (keyDown && keyDown(code));
        };
        auto keys=reincomp::stories::sample(w,h,pos.x,pos.y,dt,gameKeys,mouseDown(0),press,held);
        keys.release=gameKeys && mouseUp(0);
        keys.pointerHeld=gameKeys && mouseHeld(0);
        // Touchscreens need not emulate a mouse. Keep the first physical
        // contact for an entire gesture, even if a second finger lifts first.
        using namespace bunker::desktop_touch;
        for(const auto &finger:fingers) {
            if(!gameKeys || finger.id!=0) continue;
            keys.x=finger.position.x;
            keys.y=finger.position.y;
            keys.click=finger.phase==Began;
            keys.pointerHeld=finger.phase!=Ended && finger.phase!=Canceled;
            keys.release=finger.phase==Ended || finger.phase==Canceled;
            break;
        }
        if(!gameKeys)keys.release=true;
        static reincomp::stories::Controller remote;
        const bool usePad=padConnected && (gameKeys || backgroundPad);
        if(backgroundPad)keys.inactive=false;
        int buttons=usePad?pad.wButtons:0;
        int x=buttons&XINPUT_GAMEPAD_DPAD_LEFT?-32767:buttons&XINPUT_GAMEPAD_DPAD_RIGHT?32767:pad.sThumbLX;
        int y=buttons&XINPUT_GAMEPAD_DPAD_UP?32767:buttons&XINPUT_GAMEPAD_DPAD_DOWN?-32767:pad.sThumbLY;
        remote.update(keys,usePad?x:0,usePad?y:0,buttons&XINPUT_GAMEPAD_A,buttons&XINPUT_GAMEPAD_B,buttons&XINPUT_GAMEPAD_X);
        keys.gameButtons|=(buttons&XINPUT_GAMEPAD_Y?8u:0u)|(buttons&XINPUT_GAMEPAD_LEFT_SHOULDER?16u:0u)|
                          (buttons&XINPUT_GAMEPAD_RIGHT_SHOULDER?32u:0u)|
                          (buttons&XINPUT_GAMEPAD_LEFT_THUMB?8192u:0u)|(buttons&XINPUT_GAMEPAD_RIGHT_THUMB?16384u:0u)|
                          (buttons&XINPUT_GAMEPAD_BACK?uint32_t(reincomp::game::View):0u)|
                          (buttons&XINPUT_GAMEPAD_START?uint32_t(reincomp::game::Start):0u)|
                          (usePad && tuning.touchpad && touchpadClick?uint32_t(reincomp::game::TouchpadClick):0u);
        if(usePad){
            keys.pad=true;
            keys.padLX=pad.sThumbLX/32767.f;keys.padLY=pad.sThumbLY/32767.f;
            keys.padRX=pad.sThumbRX/32767.f;keys.padRY=pad.sThumbRY/32767.f;
            keys.padLT=pad.bLeftTrigger/255.f;keys.padRT=pad.bRightTrigger/255.f;
            keys.padDead=tuning.dead;
        }
        storyCovered=story(&keys);
        if(storyCovered){pad={};padConnected=false;swipe={};touchpadClick=false;}
    }
    bool button=mouseHeld(0)!=0;
    float wheel[2]{};
    if(focused && mouseScroll)mouseScroll(wheel);
    const auto nativeWheel=takeWheel();
    // Both sources can describe the same notch. Give free camera and lists
    // the same single sample, and always drain it when focus is lost.
    if(nativeWheel.steps)wheel[1]=focused?nativeWheel.steps:0;
    const bool mouseAction=button || mouseDown(0) || mouseUp(0) ||
                           mouseHeld(1) || mouseDown(1) || mouseUp(1) ||
                           mouseHeld(2) || mouseDown(2) || mouseUp(2) || wheel[0] || wheel[1] || pinch.visible();
    // Ctrl and the wheel pinch where the game zooms with two fingers (the
    // character and costume viewers, pictures). Free flight keeps Ctrl to sink.
    {
        const bool pinchReady=focused && !flying && !storyCovered;
        const bool pinchWheel=pinchReady && GetAsyncKeyState(VK_CONTROL)<0;
        pinch.sample(pinchReady,pinchWheel?wheel[1]:0,pos,float(std::max(std::min(w,h),1)),dt);
        if(pinchWheel)wheel[0]=wheel[1]=0;
        if(pinch.first.visible){
            pinch.first.touch.id=fingerId(pinchFingers[0]);
            pinch.second.touch.id=fingerId(pinchFingers[1]);
        }
    }
    if(sparseMouse){
        static Point lastHover{-1,-1};
        static int oldWidth=0,oldHeight=0;
        static bool wasFocused=false;
        static ULONGLONG lastCheck=0;
        auto now=GetTickCount64();
        const bool moved=pos.x!=lastHover.x || pos.y!=lastHover.y;
        // Windows draws the pointer continuously. Only throttle translated
        // UI hover raycasts; presses, drags, scrolls and releases are immediate.
        needMouse=w!=oldWidth || h!=oldHeight || focused!=wasFocused || mouseAction ||
                  now-lastCheck>=(moved?33u:75u);
        if(needMouse){lastCheck=now;lastHover=pos;}
        oldWidth=w;oldHeight=h;wasFocused=focused;
    }
    // Unity mirrors the primary physical touch as a mouse on some drivers.
    static bool suppressMouse=false;
    if(realCount)suppressMouse=true;
    else if(!button && !mouseUp(0))suppressMouse=false;
    samplePointer(mouseDown(0),button,mouseUp(0),!focused || suppressMouse || storyCovered,pos,w,h,dt);
    if(pointer.visible)pointer.touch.id=fingerId(mouseFinger);
    static const bool tracePointer=std::getenv("REINCOMP_TRACE_DESKTOP_INPUT")!=nullptr;
    if(tracePointer && pointer.visible && pointer.touch.phase!=bunker::desktop_touch::Stationary){
        POINT client{};RECT bounds{};
        GetCursorPos(&client);ScreenToClient(window,&client);GetClientRect(window,&bounds);
        if(auto log=std::fopen("desktop-input.log","a")){
            std::fprintf(log,"frame=%d focused=%d down=%d up=%d real=%d visible=%d phase=%d touch=%.0f,%.0f delta=%.0f,%.0f unity=%.0f,%.0f/%d,%d client=%ld,%ld/%ld,%ld\n",
                current,focused,mouseDown(0),mouseUp(0),realCount,pointer.visible,int(pointer.touch.phase),
                pointer.touch.position.x,pointer.touch.position.y,pointer.touch.delta.x,pointer.touch.delta.y,
                pos.x,pos.y,w,h,client.x,client.y,bounds.right,bounds.bottom);
            std::fclose(log);
        }
    }
    if(tracePointer && !fingers.empty()){
        for(int index=0;index<realCount;++index){
            const auto &contact=fingers[index];
            if(contact.phase==bunker::desktop_touch::Stationary)continue;
            if(auto log=std::fopen("desktop-input.log","a")){
                std::fprintf(log,"frame=%d physical=%d id=%d phase=%d position=%.0f,%.0f\n",
                    current,realCount,contact.id,int(contact.phase),contact.position.x,contact.position.y);
                std::fclose(log);
            }
        }
    }

    const auto combatNow=GetTickCount64();
    const bool inBattle=combat.active(combatNow);
    // A held attack or dodge must not become Auto Run, a skill or Back
    // when a menu opens or the wave ends. Wait for a physical release.
    static WORD battleButtons=0;
    static bool laidOut=false,paneUp=false;  // last frame's
    static reincomp::game::PadRemap laid;
    battleButtons &= pad.wButtons;
    if (!inBattle && !bindings.active && !laidOut) pad.wButtons &= ~battleButtons;
    if(!tuning.touchpad){swipe={};touchpadClick=false;}
    // The free camera's two sticks are Bunker's chord: under a program's layout they are the jobs.
    auto chord=pad;
    if(laidOut){auto state=laid;layOut(chord,false,laid.last,state);}
    flying=freeCam.sample((gameKeys || backgroundPad) && !storyCovered,padConnected,pad,chord.wButtons,pos,
                          gameKeys && mouseHeld(1)!=0,wheel,dt,tuning.dead,gameKeys);
    if(flying){swipe={};touchpadClick=false;}
    // Which screen the game shows decides what X, Y and the D-pad do; a battle rests the ring on the selected character.
    int screen=desktop_pad::Field;
    bool canConfirm=false,popover=false;
    if((padConnected || bindings.active) && padLink.screen){
        static Point parked{-1,-1};
        float at[2]{};
        const int state=padLink.screen(at);
        screen=state&0xff;
        canConfirm=(state&desktop_pad::CanConfirm)!=0;
        popover=(state&desktop_pad::Popover)!=0;
        if(screen!=desktop_pad::Battle)parked={-1,-1};
        else if((state&desktop_pad::RingPlace) && (at[0]!=parked.x || at[1]!=parked.y) && controllerCursor.park(window,{at[0],1.f-at[1]})){
            parked={at[0],at[1]};
            if(tracePointer)if(auto log=std::fopen("desktop-input.log","a")){
                std::fprintf(log,"frame=%d ring parked=%.3f,%.3f\n",current,at[0],at[1]);
                std::fclose(log);
            }
        }
        static int lastScreen=-1;
        if(tracePointer && screen!=lastScreen)if(auto log=std::fopen("desktop-input.log","a")){
            std::fprintf(log,"frame=%d screen=%d\n",current,screen);
            std::fclose(log);
        }
        lastScreen=screen;
    }
    // A game program's controller layout (host/pad_layout.h) takes the place of the bindings where it has
    // one. Bunker's own pane and the free camera keep their controls.
    static const auto layoutNow=reinterpret_cast<void(*)(int,reincomp::game::PadNow *)>(
        GetProcAddress(GetModuleHandleW(L"GameAssembly.dll"),"GamePadNow"));
    reincomp::game::PadNow layout;
    if(padConnected && !paneUp && !flying && layoutNow)layoutNow(inBattle?CB_REALTIME:screen,&layout);
    laidOut=layOut(pad,touchpadClick,layout,laid);
    if(layout.sticks&reincomp::game::PadLeftStick)pad.sThumbLX=pad.sThumbLY=0;
    if(layout.sticks&reincomp::game::PadRightStick)pad.sThumbRX=pad.sThumbRY=0;
    // Bunker owns keyboard focus while open, so handle its toggle on both
    // sides of the WebView. Require a release after reconnect or refocus.
    static bool launcherButtonReady=false;
    const bool launcherButtonDown=(pad.wButtons&XINPUT_GAMEPAD_BACK)!=0;
    if(focused && padConnected && launcherButtonReady && launcherButtonDown){
        const BOOL posted=PostMessageW(window,bunker::web_controller::ToggleLauncher,0,0);
        if(tracePointer)if(auto log=std::fopen("desktop-input.log","a")){
            std::fprintf(log,"frame=%d launcher toggle posted=%d\n",current,int(posted));
            std::fclose(log);
        }
    }
    launcherButtonReady=focused && padConnected && !launcherButtonDown;
    auto aim=thumb(pad.sThumbRX,pad.sThumbRY,int(XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE*tuning.dead));
    aim.x*=tuning.cursor;aim.y*=tuning.cursor;
    pos=controllerCursor.update(padConnected?window:nullptr,aim,swipe,focused && (mouseAction || realCount),
                                (pad.wButtons&XINPUT_GAMEPAD_A)!=0,dt,w,h,pos,focused);
    if(tracePointer && (swipe.x || swipe.y)){
        if(auto log=std::fopen("desktop-input.log","a")){
            std::fprintf(log,"frame=%d touchpad delta=%ld,%ld position=%.1f,%.1f\n",current,swipe.x,swipe.y,pos.x,pos.y);
            std::fclose(log);
        }
    }
    static const auto hit=reinterpret_cast<bunker::web_controller::HitTest>(
        GetProcAddress(GetModuleHandleW(L"GameAssembly.dll"),"DesktopWebTargetAt"));
    const bool aiming=aim.x || aim.y || swipe.x || swipe.y || touchpadClick;
    const bool dashboard=storyCovered || browserPad.route(window,focused && padConnected,pad,controllerCursor.client,dt,hit,
                                                          bunker::web_controller::post,aiming);
    paneUp=dashboard;
    if(browserPad.selecting && controllerCursor.showing){
        controller_cursor::display(window,{},0);
        controllerCursor.showing=false;
    }
    // Dashboard navigation and launcher shortcuts always use physical controls.
    const int scope=inBattle ? CB_REALTIME : screen;
    latch.begin(bindings,dashboard ? CB_COUNT : flying ? CB_CAMERA : scope,
                [&](int code){return gameKeys && GetAsyncKeyState(nativeKey(code))<0;});
    if(!dashboard && !flying && !laidOut)mapPad(pad,scope);
    // Bunker gets first refusal on Back, even when an item pop-up is
    // visible in the game underneath it. A held B closes only one layer.
    static bool popoverBack=false;
    const bool back=(pad.wButtons&XINPUT_GAMEPAD_B)!=0;
    if(back && !popoverBack && popover && padLink.request)
        padLink.request(desktop_pad::B|desktop_pad::HostBack);
    popoverBack=back && (popover || popoverBack);
    if(popoverBack)pad.wButtons&=~XINPUT_GAMEPAD_B;
    lastBack=padConnected && padBack;
    padBack=(pad.wButtons&XINPUT_GAMEPAD_B)!=0;
    // With the ring at rest, A belongs to a dialog's button or to the field's prompt when the game has one.
    static bool confirming=false,lastConfirm=false;
    const bool confirmHeld=(pad.wButtons&XINPUT_GAMEPAD_A)!=0;
    if(confirmHeld && !lastConfirm){
        confirming=padConnected && !dashboard && canConfirm && controllerCursor.atRest() && padLink.request;
        if(confirming){
            padLink.request(desktop_pad::A);
            if(tracePointer)if(auto log=std::fopen("desktop-input.log","a")){
                std::fprintf(log,"frame=%d confirm input=controller screen=%d\n",current,screen);
                std::fclose(log);
            }
        }
    }
    if(!confirmHeld)confirming=false;
    lastConfirm=confirmHeld;
    if(confirming)pad.wButtons&=~XINPUT_GAMEPAD_A;
    // Native UI focus (desktop-focus.h, through pad-native.h, as on the other players): on menu screens the
    // D-pad moves a focus between the game's own controls and A and B press through their own handlers; the
    // ring marks the focused control. The right stick, the mouse or a touch give A back to the ring.
    {
        pad_native::Input in;
        in.ms=GetTickCount64();in.connected=padConnected;in.covered=dashboard;in.flying=flying;
        in.screen=screen;in.playing=inBattle;in.aiming=aiming;in.pointer=focused && (mouseAction || realCount);
        in.buttons=pad.wButtons;in.ringX=controllerCursor.normalized.x;in.ringY=1.f-controllerCursor.normalized.y;
        unsigned buttons=pad.wButtons;
        pad_native::Output out;
        padNative.focus(nativeGame(),in,buttons,out);
        if(out.park)controllerCursor.park(window,{out.parkX,1.f-out.parkY});
        if(tracePointer && (buttons!=pad.wButtons || out.park))if(auto log=std::fopen("desktop-input.log","a")){
            std::fprintf(log,"frame=%d focus taken=%04x at=%.3f,%.3f ring=%d\n",current,unsigned(pad.wButtons&~buttons),out.parkX,out.parkY,int(controllerCursor.showing));
            std::fclose(log);
        }
        pad.wButtons=WORD(buttons);
    }
    static bool outsidePress=false;
    const bool tapHeld=(pad.wButtons&XINPUT_GAMEPAD_A)!=0;
    if(!tapHeld)outsidePress=false;
    else if(!padPointer.held && (pos.x<0 || pos.y<0 || pos.x>=w || pos.y>=h))outsidePress=true;
    padPointer.sample(0,false,tapHeld&&!outsidePress,false,!padConnected||dashboard,pos,pos,dt);
    if(padPointer.visible)padPointer.touch.id=fingerId(padFinger);
    if(tracePointer && padPointer.visible && padPointer.touch.phase!=bunker::desktop_touch::Stationary){
        if(auto log=std::fopen("desktop-input.log","a")){
            std::fprintf(log,"frame=%d controller phase=%d position=%.1f,%.1f surface=%d,%d\n",
                current,int(padPointer.touch.phase),padPointer.touch.position.x,padPointer.touch.position.y,w,h);
            std::fclose(log);
        }
    }

    bunker::windows::keyboard_touch::Stick keys;
    const bool fieldInput=(gameKeys || backgroundPad) && !dashboard;
    const bool keyboardInput=gameKeys && !dashboard;
    static Shortcut skip, autoRun, walkToggle;
    if(tracePointer){
        static WORD lastButtons=0;
        if(pad.wButtons!=lastButtons)if(auto log=std::fopen("desktop-input.log","a")){
            std::fprintf(log,"frame=%d pad buttons=%04x field=%d keys=%d dashboard=%d\n",current,pad.wButtons,int(fieldInput),int(gameKeys),int(dashboard));
            std::fclose(log);
        }
        lastButtons=pad.wButtons;
    }
    static bool walking=false;
    // Poll shortcuts on one clock. Unity can report a delayed key-down after
    // the Win32 release of the same press.
    const auto heldKey=[&](int vk){return keyboardInput && !flying && boundKey(scope,vk);};
    using Buttons = bunker::battle::Controls;
    unsigned combatKeys=0,padButtons=0;
    if (inBattle) {
        for (int i=0;i<4;++i) if (combat.state.bar.slots[i].label[0] && heldKey('5'+i))
            combatKeys |= bunker::battle::QuickBar::key(i);
        for (const auto &finger:fingers) if (finger.phase==bunker::desktop_touch::Began)
            combatKeys |= combat.state.bar.hit(finger.position.x,finger.position.y,w,h);
        if (heldKey('J')) combatKeys |= Buttons::Attack;
        if (heldKey('K')) combatKeys |= Buttons::Dodge;
        if (heldKey('Q')) combatKeys |= Buttons::Previous;
        if (heldKey('E')) combatKeys |= Buttons::Next;
        if (heldKey('T')) combatKeys |= Buttons::Target;
        if (pad.wButtons & XINPUT_GAMEPAD_X) padButtons |= Buttons::Attack;
        if (pad.wButtons & XINPUT_GAMEPAD_B) padButtons |= Buttons::Dodge;
        if (pad.wButtons & XINPUT_GAMEPAD_LEFT_SHOULDER) padButtons |= Buttons::Previous;
        if (pad.wButtons & XINPUT_GAMEPAD_RIGHT_SHOULDER) padButtons |= Buttons::Next;
        if (pad.wButtons & XINPUT_GAMEPAD_RIGHT_THUMB) padButtons |= Buttons::Target;
    }
    combatKeys |= battleMouse.sample(inBattle && keyboardInput && !flying && !suppressMouse && !combat.state.cleared,
                                    pointer,{mouse[0],mouse[1]},w,h,mouseDown(1),mouseHeld(1),&combat.state.bar);
    const bool playing=combat.sample(combatNow,fieldInput && !flying,combatKeys,padConnected,padButtons);
    battleRing.sample(&combat,playing && padConnected,padPointer,w,h);
    static bool padHints=false;
    if (!padConnected || combatKeys) padHints=false;
    else if (!inBattle || padButtons || std::abs(int(pad.sThumbLX))>XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE ||
             std::abs(int(pad.sThumbLY))>XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) padHints=true;
    combat.pending.pad=padHints;
    static Shortcut leftSkill;
    if (leftSkill.sample(playing,padConnected,false,(pad.wButtons & XINPUT_GAMEPAD_DPAD_LEFT)!=0) && padLink.request)
        padLink.request(desktop_pad::X|desktop_pad::Key);
    if (playing) {
        // X attacks, B dodges. Keep both equipped skill shortcuts available.
        padBack=false;
        battleButtons = pad.wButtons & (XINPUT_GAMEPAD_B|XINPUT_GAMEPAD_X|XINPUT_GAMEPAD_DPAD_LEFT);
        pad.wButtons &= ~battleButtons;
    }
    const bool space=heldKey(VK_SPACE);
    if(skip.sample(fieldInput,padConnected,space,pad.wButtons&XINPUT_GAMEPAD_Y)){
        // In a battle Y is the game side's: skip when there is something to skip, else the second weapon skill.
        if(!space && screen==desktop_pad::Battle && padLink.request)padLink.request(desktop_pad::Y);
        else skipRequested=true;
        if(tracePointer)if(auto log=std::fopen("desktop-input.log","a")){
            std::fprintf(log,"frame=%d skip input=%s\n",current,space?"space":"controller");
            std::fclose(log);
        }
    }
    const bool runKey=heldKey('R');
    if(autoRun.sample(fieldInput,padConnected,runKey,pad.wButtons&XINPUT_GAMEPAD_X)){
        if(!runKey && screen!=desktop_pad::Field && padLink.request)padLink.request(desktop_pad::X);
        else autoRunRequested=true;
    }
    if(walkToggle.sample(fieldInput,padConnected,heldKey(VK_TAB),tuning.walk && (pad.wButtons&XINPUT_GAMEPAD_LEFT_THUMB)))walking=!walking;
    // The buttons that act straight on a battle or a menu, each with its key. The game side decides
    // what a press means on the screen it shows, and drops it where it means nothing.
    struct Direct {
        int key; WORD mask; int trigger; int button;
        Shortcut keyPress{},padPress{};
        bool pulled=false;
    };
    static Direct direct[]={
        {'Q',XINPUT_GAMEPAD_LEFT_SHOULDER,0,desktop_pad::LB},{'E',XINPUT_GAMEPAD_RIGHT_SHOULDER,0,desktop_pad::RB},
        {'4',0,1,desktop_pad::LT},{'3',0,2,desktop_pad::RT},{'T',XINPUT_GAMEPAD_RIGHT_THUMB,0,desktop_pad::R3},
        {'M',XINPUT_GAMEPAD_START,0,desktop_pad::Menu},{'F',XINPUT_GAMEPAD_DPAD_UP,0,desktop_pad::DpadUp},
        {'G',XINPUT_GAMEPAD_DPAD_RIGHT,0,desktop_pad::DpadRight},{'1',0,0,desktop_pad::X},{'2',0,0,desktop_pad::Y}};
    for(auto &d:direct){
        const bool held=d.mask?(pad.wButtons&d.mask)!=0:d.trigger && triggerPulled(d.pulled,d.trigger==1?pad.bLeftTrigger:pad.bRightTrigger);
        const bool key=d.keyPress.sample(fieldInput,false,heldKey(d.key),false);
        const bool button=d.padPress.sample(fieldInput,padConnected,false,held);
        if(!padLink.request || (playing && (d.key=='Q' || d.key=='E' || d.key=='T')))continue;
        if(key)padLink.request(d.button|desktop_pad::Key);
        if(button)padLink.request(d.button);
        if(tracePointer && (key || button))if(auto log=std::fopen("desktop-input.log","a")){
            std::fprintf(log,"frame=%d direct button=%d input=%s screen=%d\n",current,d.button,key?"key":"controller",screen);
            std::fclose(log);
        }
    }
    // Enter confirms as A does, and Back also closes the pop-up over an item, which has no Back of its own.
    static Shortcut enterKey,pageUp,pageDown;
    if(enterKey.sample(fieldInput,false,heldKey(VK_RETURN) && GetAsyncKeyState(VK_MENU)>=0,false) && padLink.request)
        padLink.request(desktop_pad::A|desktop_pad::Key);
    const ULONGLONG pageEscaped=pageEscapeAt.exchange(0);
    const bool fromPage=keyboardInput && pageEscaped && GetTickCount64()-pageEscaped<500;
    escapeKey.sample(heldKey(VK_ESCAPE) || fromPage,current,GetTickCount64());
    // Lists: the left stick and the D-pad in the menus, the mouse wheel and Page Up and Page Down anywhere.
    // Both ways go to the game side, which uses the one the list scrolls along (a list that scrolls only
    // sideways takes an amount down when there is none to the right, so the wheel and Page keys move it too).
    {
        float right=0,down=0;
        Point place{mouse[0]/std::max(w,1),mouse[1]/std::max(h,1)};
        if(pageDown.sample(fieldInput,false,heldKey(VK_NEXT),false))down+=.9f;
        if(pageUp.sample(fieldInput,false,heldKey(VK_PRIOR),false))down-=.9f;
        // Wheel messages can reach the foreground game before a hidden
        // WebView gives back keyboard focus. Keep shortcuts gated.
        static bunker::desktop_touch::ListWheel listWheel;
        if(!focused)place={.5f,.5f};
        else if(nativeWheel.steps)place=nativeWheel.at;
        const float steps=(gameKeys || nativeWheel.steps)?wheel[1]:0;
        const float wheelDown=listWheel.sample(focused && !dashboard && !flying && !button && !down,steps,place);
        down+=wheelDown;
        // The game discards queued scrolls on a covered frame as well as buttons.
        if(padLink.covered)padLink.covered(!fieldInput && !wheelDown);
        if(fieldInput && screen==desktop_pad::Menus){
            auto axis=thumb(pad.sThumbLX,pad.sThumbLY,int(XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE*tuning.dead));
            if(pad.wButtons&XINPUT_GAMEPAD_DPAD_UP)axis.y=1;
            if(pad.wButtons&XINPUT_GAMEPAD_DPAD_DOWN)axis.y=-1;
            if(pad.wButtons&XINPUT_GAMEPAD_DPAD_LEFT)axis.x=-1;
            if(pad.wButtons&XINPUT_GAMEPAD_DPAD_RIGHT)axis.x=1;
            if(axis.x || axis.y){
                const float seconds=std::clamp(dt,0.f,.05f);
                right+=axis.x*1.6f*seconds;down-=axis.y*1.6f*seconds;
                if(controllerCursor.positioned)place={controllerCursor.normalized.x,1.f-controllerCursor.normalized.y};
            }
            // The stick scrolls there; it is not also a push on the movement stick.
            pad.sThumbLX=pad.sThumbLY=0;
            pad.wButtons&=~(XINPUT_GAMEPAD_DPAD_UP|XINPUT_GAMEPAD_DPAD_DOWN|XINPUT_GAMEPAD_DPAD_LEFT|XINPUT_GAMEPAD_DPAD_RIGHT);
        }
        if((right || down) && padLink.scroll){
            padLink.scroll(place.x,place.y,right,down);
            if(tracePointer)if(auto log=std::fopen("desktop-input.log","a")){
                std::fprintf(log,"frame=%d scroll by=%.3f,%.3f at=%.2f,%.2f\n",current,right,down,place.x,place.y);
                std::fclose(log);
            }
        }
    }
    // In a battle the D-pad switches Auto and double speed; it is not also a push on the movement stick.
    if(screen==desktop_pad::Battle)
        pad.wButtons&=~(XINPUT_GAMEPAD_DPAD_UP|XINPUT_GAMEPAD_DPAD_DOWN|XINPUT_GAMEPAD_DPAD_LEFT|XINPUT_GAMEPAD_DPAD_RIGHT);
    if(!fieldInput){skipRequested=false;autoRunRequested=false;}
    const bool backWasHeld=mouseBackHeld;
    const bool backButton=keyboardInput && mouseHeld(3);
    mouseBackDown=keyboardInput && mouseDown(3);
    mouseBackHeld=backButton && (backWasHeld || mouseBackDown);
    mouseBackUp=keyboardInput && (backWasHeld || mouseBackDown) && mouseUp(3);
    // Native movement (desktop-move.h, through pad-native.h; native_movement=on or REINCOMP_PAD_MOVE): the
    // game side moves the character from the stick, as a pan with no touch. What it takes is not also a push
    // on the movement finger below. In a real-time battle it goes to the battle's pan listener; the battle
    // still steers from the stick, but no finger is made of it.
    bool battleStickTaken=false;
    {
        pad_native::Input in;
        in.ms=GetTickCount64();in.connected=padConnected && fieldInput;in.flying=flying;in.screen=screen;
        in.playing=playing;in.otherFinger=movement.held || realCount;
        in.walk=walking || heldKey(VK_LSHIFT) || scriptWalk;in.buttons=pad.wButtons;
        const auto stick=thumb(pad.sThumbLX,pad.sThumbLY,int(XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE*tuning.dead));
        in.x=stick.x;in.y=stick.y;
        unsigned buttons=pad.wButtons;
        pad_native::Output out;
        padNative.move(nativeGame(),in,buttons,out);
        battleStickTaken=out.battleStick;
        if(out.stickTaken)pad.sThumbLX=pad.sThumbLY=0;
        pad.wButtons=WORD(buttons);
    }
    if((focused || backgroundPad) && !dashboard){
        // Unity can miss keyboard state when its window is embedded in the launcher.
        // The host can retain focus after Deploy. A focused WebView owns its own keys.
        auto active=[&](int key,int vk){
            const int code=cb_key(&bindings,scope,key);
            const bool held=keyboardInput && !flying && allowedKey(code) &&
                (keyHeld(code) || (keyDown && keyDown(code)) || (parent && heldKey(vk)));
            return latch.key(code,held);
        };
        keys.Set('W',active('w','W') || (pad.wButtons&XINPUT_GAMEPAD_DPAD_UP));
        keys.Set('A',active('a','A') || (pad.wButtons&XINPUT_GAMEPAD_DPAD_LEFT));
        keys.Set('S',active('s','S') || (pad.wButtons&XINPUT_GAMEPAD_DPAD_DOWN));
        keys.Set('D',active('d','D') || (pad.wButtons&XINPUT_GAMEPAD_DPAD_RIGHT));
        // Unity's arrow KeyCodes have different values from Win32 virtual keys.
        keys.Set(VK_UP,active(273,VK_UP));
        keys.Set(VK_DOWN,active(274,VK_DOWN));
        keys.Set(VK_RIGHT,active(275,VK_RIGHT));
        keys.Set(VK_LEFT,active(276,VK_LEFT));
    }
    auto stick=keys.Target(w,h);
    auto analog=thumb(pad.sThumbLX,pad.sThumbLY,int(XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE*tuning.dead));
    Point origin{stick.origin_x,h-stick.origin_y};
    const float radius=std::fmin(w,h)*.15f;
    const Point steerTarget=stick.active?Point{stick.x,h-stick.y}:Point{origin.x+analog.x*radius,origin.y+analog.y*radius};
    const bool walkInput=(walking || heldKey(VK_LSHIFT) || scriptWalk) && (steerTarget.x!=origin.x || steerTarget.y!=origin.y);
    combat.steer(playing ? steerTarget.x-origin.x : 0,playing ? steerTarget.y-origin.y : 0,walkInput);
    if(battleStickTaken && !stick.active)analog={};
    Point target=stick.active?steerTarget:Point{origin.x+analog.x*radius,origin.y+analog.y*radius};
    if(walkInput){
        // The field measures pans in centimetres. 0.35 cm lies between the
        // gesture dead zone and the first running step, at any window size.
        // Match the game's Display.GetDpi fallback for an unknown screen DPI.
        const float dpi=screenDpi?screenDpi():0.f;
        const float walkRadius=.35f*(dpi>0?dpi:160.f)/2.54f;
        auto limited=bunker::windows::keyboard_touch::Step(origin.x,origin.y,target.x,target.y,walkRadius);
        target={limited.first,limited.second};
    }
    bool moving=stick.active || analog.x || analog.y;
    // The game records the floating stick's center at Began. Its old pixel
    // coordinates are no longer valid after a resize or fullscreen switch.
    static int stickWidth=w,stickHeight=h;
    static bool resizingStick=false,usedController=false;
    resizingStick=(w!=stickWidth || h!=stickHeight) && (movement.held || (resizingStick && moving));
    const bool cancelMovement=(!focused && !backgroundPad) || dashboard || w<=0 || h<=0 ||
        resizingStick || (usedController && !padConnected && !keys.Any());
    stickWidth=w;stickHeight=h;
    usedController=padConnected && (analog.x || analog.y || (pad.wButtons &
        (XINPUT_GAMEPAD_DPAD_UP|XINPUT_GAMEPAD_DPAD_DOWN|XINPUT_GAMEPAD_DPAD_LEFT|XINPUT_GAMEPAD_DPAD_RIGHT)));
    static Point lastTarget{};
    if(moving)lastTarget=target;
    else if(!cancelMovement && movement.held && movement.touch.phase==bunker::desktop_touch::Began){
        // A short key tap can begin and end between Unity updates. The
        // floating stick needs a motion sample after its initial contact.
        moving=true;target=lastTarget;
    }
    // The arena normalizes stick direction. Interpolating a reversal
    // through the centre leaves the fighter moving the old way for several
    // frames. Keep the normal ramp for exploration and deliberate walking.
    if(movement.held && !cancelMovement && (!playing || walkInput)){
        auto p=bunker::windows::keyboard_touch::Step(movement.touch.position.x,movement.touch.position.y,
                                                    target.x,target.y,h*std::fmin(dt,0.05f)*2.4f);
        target={p.first,p.second};
    }
    movement.sample(0x40000001,false,moving,false,cancelMovement,origin,target,dt);
    const bool walkTurn=walkInput && movement.held && !realCount && !pointer.held && !padPointer.held;
    static bool lastWalkTurn=false;
    if(walkTurn!=lastWalkTurn){
        static auto setWalkTurn=reinterpret_cast<void(*)(bool)>(GetProcAddress(GetModuleHandleW(L"GameAssembly.dll"),"SetDesktopWalkTurn"));
        if(setWalkTurn)setWalkTurn(walkTurn);
        lastWalkTurn=walkTurn;
    }
    if(tracePointer && movement.visible && movement.touch.phase!=bunker::desktop_touch::Stationary){
        if(auto log=std::fopen("desktop-input.log","a")){
            std::fprintf(log,"frame=%d movement phase=%d position=%.0f,%.0f delta=%.0f,%.0f\n",
                current,int(movement.touch.phase),movement.touch.position.x,movement.touch.position.y,
                movement.touch.delta.x,movement.touch.delta.y);
            std::fclose(log);
        }
    }
}
static void count(State &s,void *){
    advance();
    if(storyCovered){s.gpr.x0.qword=0;return;}
    // The Global 3.7.1 raw gesture collector calls Input.touchCount here.
    // A keyboard/stick drag belongs to that collector. Passing the same
    // contact to UGUI makes the full-screen HUD claim its pointer ID before
    // the original field gesture detector checks IsPointerOverGameObject.
    const bool fieldGestures=s.gpr.x30.qword==GAME_PC(827da4f0);
    s.gpr.x0.qword=realCount+pointer.visible+padPointer.visible+2*pinch.visible()+(fieldGestures && movement.visible);
}
static void touch(State &s,void *fn){
    advance();
    int index=static_cast<int>(s.gpr.x0.dword);
    if(index>=0 && index<realCount){
        if(fingers.empty())sampleFingers(reinterpret_cast<decltype(physicalTouch)>(fn));
        std::memcpy(reinterpret_cast<void *>(s.gpr.x1.qword),&fingers[index],sizeof(Touch));
        return;
    }
    if(index>=realCount){
        int synthetic=index-realCount;
        // Keep the movement-only contact last so both views use the same
        // indices for the physical fingers, mouse and controller pointer.
        for(const auto *contact:{&pointer,&padPointer,&pinch.first,&pinch.second,&movement}){
            if(contact->visible && synthetic--==0){
                std::memcpy(reinterpret_cast<void *>(s.gpr.x1.qword),&contact->touch,sizeof(Touch));
                return;
            }
        }
    }
    invoke<void,int32_t,P>(s,fn);
}
template<int edge> static void key(State &s,void *fn){
    if(tuning.background)advance();
    if(storyCovered){s.gpr.x0.qword=0;return;}
    if(s.gpr.x0.dword==27){
        advance();
        if(storyCovered){s.gpr.x0.qword=0;return;}
        bool active=edge==0?padBack:edge==1?padBack&&!lastBack:!padBack&&lastBack;
        active|=edge==0?mouseBackHeld:edge==1?mouseBackDown:mouseBackUp;
        const int escape=escapeKey.report(edge,frameNumber,GetTickCount64());
        if(active || escape>=0){s.gpr.x0.qword=active || escape>0;return;}
    }
    if(backgroundInput){s.gpr.x0.qword=0;return;}
    invoke<uint8_t,int32_t>(s,fn);
}
static void mouseButton(State &s,void *fn){
    // StandaloneInputModule also polls the physical buttons directly.
    if(tuning.background || combat.state.wave || battleMouse.hidden || storyCovered || (mouseDown && mouseDown(0)))advance();
    if(backgroundInput || storyCovered || battleMouse.consumes(int(s.gpr.x0.dword))){s.gpr.x0.qword=0;return;}
    invoke<uint8_t,int32_t>(s,fn);
}
static Call bind(const char *keyName,void *fn){
    std::string_view keyNameView(keyName);
    if(keyNameView=="UnityEngine.Time::get_frameCount")frame=reinterpret_cast<decltype(frame)>(fn);
    else if(keyNameView=="UnityEngine.Time::get_unscaledDeltaTime")deltaTime=reinterpret_cast<decltype(deltaTime)>(fn);
    else if(keyNameView=="UnityEngine.Screen::get_width")width=reinterpret_cast<decltype(width)>(fn);
    else if(keyNameView=="UnityEngine.Screen::get_height")height=reinterpret_cast<decltype(height)>(fn);
    else if(keyNameView=="UnityEngine.Screen::get_dpi")screenDpi=reinterpret_cast<decltype(screenDpi)>(fn);
    else if(keyNameView=="UnityEngine.Input::GetMouseButton"){mouseHeld=reinterpret_cast<decltype(mouseHeld)>(fn);return mouseButton;}
    else if(keyNameView=="UnityEngine.Input::GetMouseButtonDown"){mouseDown=reinterpret_cast<decltype(mouseDown)>(fn);return mouseButton;}
    else if(keyNameView=="UnityEngine.Input::GetMouseButtonUp"){mouseUp=reinterpret_cast<decltype(mouseUp)>(fn);return mouseButton;}
    else if(keyNameView=="UnityEngine.Input::get_mousePosition_Injected")mousePosition=reinterpret_cast<decltype(mousePosition)>(fn);
    else if(keyNameView=="UnityEngine.Input::get_mouseScrollDelta_Injected")mouseScroll=reinterpret_cast<decltype(mouseScroll)>(fn);
    else if(keyNameView=="UnityEngine.Input::get_mousePresent")return [](State &s,void *original){
        // Global 3.7.1 StandaloneInputModule.Process, immediately after its
        // BaseInput.mousePresent call. Only its idle ProcessMouseEvent raycast
        // can be deferred. Every other consumer sees physical mouse presence.
        if(sparseMouse && s.gpr.x30.qword==GAME_PC(83d27ba0)){
            advance();++mouseChecks;
            if(!needMouse && !realCount && !pointer.visible && !padPointer.visible && !movement.visible && !pinch.visible()){
                s.gpr.x0.qword=0;++idleChecks;return;
            }
        }
        invoke<uint8_t>(s,original);
    };
    else if(keyNameView=="UnityEngine.Input::get_touchCount"){physicalCount=reinterpret_cast<decltype(physicalCount)>(fn);return count;}
    else if(keyNameView=="UnityEngine.Input::GetTouch_Injected"){physicalTouch=reinterpret_cast<decltype(physicalTouch)>(fn);return touch;}
    else if(keyNameView=="UnityEngine.Input::get_touchSupported")return [](State &s,void *){s.gpr.x0.qword=1;};
    else if(keyNameView=="UnityEngine.Input::GetKeyInt"){keyHeld=reinterpret_cast<decltype(keyHeld)>(fn);return key<0>;}
    else if(keyNameView=="UnityEngine.Input::GetKeyDownInt"){keyDown=reinterpret_cast<decltype(keyDown)>(fn);return key<1>;}
    else if(keyNameView=="UnityEngine.Input::GetKeyUpInt")return key<2>;
    return nullptr;
}
}
