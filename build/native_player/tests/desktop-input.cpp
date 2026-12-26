// Compile with MinGW: g++ -std=c++17 -O2 desktop-input.cpp -ldinput8 -ldxguid -lhid -o desktop-input.exe
#include <windows.h>
#include <xinput.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <deque>
#include <mutex>
#include <optional>
#include <vector>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include "../../../host/real_time_controls.h"
#include "../desktop-touch.h"
#include "../battle-mouse.h"
#include "../desktop-gamepad.h"
#include "../../../host/keyboard_touch.h"
#include "../../../host/web_controller.h"
#include "../../../host/pad_layout.h"

struct Register {union {uint64_t qword;uint32_t dword;};};
struct State {struct {Register x0,x1,x30;} gpr;};
using Call=void(*)(State &,void *);
using P=void *;
template<class R,class... A> void invoke(State &s,void *fn){
    if constexpr(std::is_void_v<R>)reinterpret_cast<void(*)(int,P)>(fn)(s.gpr.x0.dword,reinterpret_cast<P>(s.gpr.x1.qword));
    else s.gpr.x0.qword=reinterpret_cast<R(*)(int)>(fn)(s.gpr.x0.dword);
}
static bool focus=true,connected=false;
static HWND keyboardFocus=HWND(1);
static int windowsKey=0;
static BOOL keyboardInfo(DWORD,GUITHREADINFO *info){info->hwndFocus=keyboardFocus;return TRUE;}
static SHORT heldWindowsKey(int key){return key==windowsKey?SHORT(0x8000):0;}
static bool walkTurnEnabled=false;
static bool dashboardOpen=false;
static reincomp::game::PadNow gameLayout;  // what a game program laid out; none by default
static FARPROC playerExport(HMODULE module,LPCSTR name){
    if(!std::strcmp(name,"DesktopWebTargetAt"))
        return reinterpret_cast<FARPROC>(+[](HWND,POINT,uint32_t *dashboard)->uint32_t{
            return *dashboard=dashboardOpen?1:0;
        });
    if(!std::strcmp(name,"GamePadNow"))
        return reinterpret_cast<FARPROC>(+[](int,reincomp::game::PadNow *out){*out=gameLayout;});
    if(!std::strcmp(name,"SetDesktopWalkTurn"))
        return reinterpret_cast<FARPROC>(+[](bool enabled){walkTurnEnabled=enabled;});
    return GetProcAddress(module,name);
}
static RECT clientBounds{0,0,640,360};
static POINT cursor{260,145};
static int warps=0;
static BOOL readBounds(HWND,RECT *r){*r=clientBounds;return TRUE;}
static BOOL readCursor(POINT *p){*p=cursor;return TRUE;}
static BOOL toClient(HWND,POINT *p){p->x-=100;p->y-=55;return TRUE;}
static BOOL toScreen(HWND,POINT *p){p->x+=100;p->y+=55;return TRUE;}
static BOOL moveCursor(int x,int y){cursor={x,y};++warps;return TRUE;}
static DWORD mockState(DWORD user,XINPUT_STATE *out);
static XINPUT_GAMEPAD pad{},firstPad{};
static bool firstConnected=false;
static DWORD mockState(DWORD user,XINPUT_STATE *out){
    if(firstConnected && user==0){out->Gamepad=firstPad;return ERROR_SUCCESS;}
    if(!connected || user!=2)return ERROR_DEVICE_NOT_CONNECTED;
    out->Gamepad=pad;return ERROR_SUCCESS;
}
static DWORD owner(HWND,DWORD *pid){*pid=focus?GetCurrentProcessId():0;return 1;}
static HWND childWindow(HWND parent,HWND,LPCWSTR,LPCWSTR){return parent==HWND(2)?HWND(1):nullptr;}
static ULONGLONG clockMs=100;
namespace controller_cursor {
static BYTE alpha;
static POINT at;
static int draws;
static bool display(HWND window,POINT client,BYTE opacity){
    assert(window==HWND(1));
    ++draws;alpha=opacity;at=client;
    return opacity!=0;
}
}
static int launcherToggles=0;
static BOOL postInputMessage(HWND window,UINT message,WPARAM w,LPARAM l){
    assert(window==HWND(1) && message==bunker::web_controller::ToggleLauncher && !w && !l);
    ++launcherToggles;
    return TRUE;
}
namespace desktop_gamepad {
static bool sonyConnected=false;
static DIJOYSTATE sony{};
static POINT recordedSwipe{};
static bool readRecordedPad(HWND,XINPUT_GAMEPAD &state,POINT &swipe,bool &click){
    if(!sonyConnected)return false;
    swipe=recordedSwipe;recordedSwipe={};
    click=(sony.rgbButtons[13]&0x80)!=0;
    state=playStationState(sony);return true;
}
}
#define GetForegroundWindow() HWND(1)
#define GetGUIThreadInfo keyboardInfo
#define GetAsyncKeyState heldWindowsKey
#define GetProcAddress playerExport
#define GetClientRect readBounds
#define GetCursorPos readCursor
#define ScreenToClient toClient
#define ClientToScreen toScreen
#define SetCursorPos moveCursor
#define GetWindowThreadProcessId owner
#define FindWindowExW childWindow
#define GetTickCount64() clockMs
#define XInputGetState mockState
#define PostMessageW postInputMessage
#define readPlayStation readRecordedPad
#include "../free-cam-controls.h"
#include "../desktop-input.h"
#undef readPlayStation
#undef GetForegroundWindow
#undef GetGUIThreadInfo
#undef GetAsyncKeyState
#undef GetProcAddress
#undef GetClientRect
#undef GetCursorPos
#undef ScreenToClient
#undef ClientToScreen
#undef SetCursorPos
#undef GetWindowThreadProcessId
#undef FindWindowExW
#undef GetTickCount64
#undef XInputGetState
#undef PostMessageW

static int tick,h=720,w=1280,physical=0;
static void checkDualSenseReports(){
    for(bool bluetooth:{false,true}){
        desktop_gamepad::DualSenseReport touch;
        BYTE report[78]{};
        report[0]=bluetooth?0x31:1;
        auto p=report+(bluetooth?2:1);
        DWORD size=bluetooth?78:64;
        POINT delta{};
        p[7]=0xf2;p[8]=0x60;
        p[32]=4;p[33]=50;p[34]=0x40;p[35]=1;p[36]=0x80;
        assert(touch.sample(report,size,delta) && !delta.x && !delta.y);
        assert(touch.pad.wButtons==(XINPUT_GAMEPAD_DPAD_RIGHT|XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_B|XINPUT_GAMEPAD_X|
                                   XINPUT_GAMEPAD_Y|XINPUT_GAMEPAD_BACK|XINPUT_GAMEPAD_LEFT_THUMB));
        p[33]=90;p[34]=0x80;
        assert(touch.sample(report,size,delta) && delta.x==40 && delta.y==4);
        assert(!touch.takeClick(false)); // sliding a finger never presses the pad
        p[9]=2;assert(touch.sample(report,size,delta));
        p[9]=0;assert(touch.sample(report,size,delta));
        assert(touch.takeClick(false) && !touch.takeClick(false)); // both edges between frames
        p[9]=2;assert(touch.sample(report,size,delta));
        assert(touch.takeClick(false) && touch.takeClick(false)); // hold without another report
        assert(!touch.takeClick(true) && !touch.takeClick(false)); // held across refocus
        p[9]=0;assert(touch.sample(report,size,delta) && !touch.takeClick(false));
        p[32]=0x80;p[36]=6;p[37]=170;
        assert(touch.sample(report,size,delta) && delta.x==40); // new contact, second slot
        p[37]=150;assert(touch.sample(report,size,delta) && delta.x==20);
        p[32]=7;assert(touch.sample(report,size,delta) && touch.finger==-1);
        p[32]=0x80;assert(touch.sample(report,size,delta) && delta.x==20);
        assert(!touch.sample(report,10,delta)); // Bluetooth simple report has no touch data
    }
}
static float x=51,y=84;
static bool down,held,up;
static std::array<bool,512> keys{};
static std::array<bool,512> pressed{};
static bool sideDown,sideHeld,sideUp;
static bool rightDown,rightHeld;
static std::array<int,2> deviceIds{100,101};
static void readPhysical(int i,desktop_input::Touch *out){
    auto &t=*out;
    t={};t.id=deviceIds.at(i);t.position={float(20*i),100};t.phase=bunker::desktop_touch::Moved;
}
static void checkBrowserController(){
    namespace web=bunker::web_controller;
    // The player dispatches launcher HDR/shadow messages before WebView input.
    static_assert(web::Press>WM_APP+0x375);
    desktop_input::BrowserPad browser;
    static POINT at;
    static uint32_t target,dashboard;
    struct Delivered {uint32_t view; web::Action action; POINT point; int scroll;};
    std::vector<Delivered> events;
    auto hit=+[](HWND,POINT p,uint32_t *overlay){assert(p.x==at.x && p.y==at.y);*overlay=dashboard;return target;};
    auto post=[&](HWND,uint32_t v,web::Action m,POINT p,int dy){events.push_back({v,m,p,dy});};
    auto sample=[&](WORD buttons,bool connected=true,bool aiming=false){
        XINPUT_GAMEPAD input{};input.wButtons=buttons;
        browser.route(HWND(1),connected,input,at,.02f,hit,post,aiming);
        return input.wButtons;
    };
    target=10;at={40,50};assert(sample(XINPUT_GAMEPAD_A)==0);
    assert(events.size()==1&&events.back().action==web::Press);
    target=20;at={60,80};assert(sample(XINPUT_GAMEPAD_A)==0);
    assert(events.back().view==10&&events.back().action==web::Move&&events.back().point.y==80);
    sample(0);assert(events.back().view==10&&events.back().action==web::Release);
    target=0;assert(sample(XINPUT_GAMEPAD_A)==XINPUT_GAMEPAD_A);
    target=20;assert(sample(XINPUT_GAMEPAD_A)==XINPUT_GAMEPAD_A);
    sample(0);assert(events.size()==3);
    assert(sample(XINPUT_GAMEPAD_DPAD_DOWN)==0&&events.back().action==web::Scroll&&events.back().scroll>0);
    assert(sample(XINPUT_GAMEPAD_DPAD_UP)==0&&events.back().scroll<0);
    sample(XINPUT_GAMEPAD_A);sample(0,false);assert(events.back().action==web::Cancel);
    target=0;assert(sample(XINPUT_GAMEPAD_A)==0);sample(0);
    assert(sample(XINPUT_GAMEPAD_A)==XINPUT_GAMEPAD_A);sample(0);
    dashboard=30;assert(sample(XINPUT_GAMEPAD_B)==0&&events.back().action==web::Back&&events.back().view==30);
    dashboard=0;assert(sample(XINPUT_GAMEPAD_B)==0);sample(0);
    assert(sample(XINPUT_GAMEPAD_B)==XINPUT_GAMEPAD_B);
    dashboard=30;
    XINPUT_GAMEPAD unplugged{};
    assert(browser.route(HWND(1),false,unplugged,at,.02f,hit,post));
    sample(0);
    events.clear();
    // A dashboard is navigable without a pointer hit. Repeat directions
    // after a delay, but send exactly one activation for a held button.
    assert(!sample(XINPUT_GAMEPAD_DPAD_RIGHT));
    assert(events.size()==1 && events.back().view==30 && events.back().action==web::FocusRight);
    clockMs+=350;sample(XINPUT_GAMEPAD_DPAD_RIGHT);assert(events.size()==1);
    clockMs+=10;sample(XINPUT_GAMEPAD_DPAD_RIGHT);assert(events.size()==2);
    clockMs+=110;sample(XINPUT_GAMEPAD_DPAD_RIGHT);assert(events.size()==3);
    sample(XINPUT_GAMEPAD_DPAD_UP);assert(events.back().action==web::FocusUp);
    sample(XINPUT_GAMEPAD_DPAD_LEFT);assert(events.back().action==web::FocusLeft);
    sample(XINPUT_GAMEPAD_DPAD_DOWN);assert(events.back().action==web::FocusDown);
    assert(!sample(XINPUT_GAMEPAD_A) && !sample(XINPUT_GAMEPAD_A));
    assert(events.size()==7 && events.back().action==web::Activate);
    sample(0);target=30;
    sample(XINPUT_GAMEPAD_A,true,true);
    assert(events.size()==9 && events[7].action==web::PointerMode && events[8].action==web::Press);
    sample(0);assert(events.back().action==web::Release);
    XINPUT_GAMEPAD scroll{};scroll.sThumbLY=-32767;
    assert(browser.route(HWND(1),true,scroll,at,.02f,hit,post));
    assert(!scroll.sThumbLY && events.back().action==web::Scroll && events.back().scroll>0);
    sample(XINPUT_GAMEPAD_DPAD_RIGHT);sample(0,false);
    assert(!browser.selecting);
    sample(0);sample(XINPUT_GAMEPAD_DPAD_DOWN);sample(XINPUT_GAMEPAD_A);
    dashboard=target=0;
    assert(!sample(XINPUT_GAMEPAD_A) && !browser.selecting);
    sample(0);assert(sample(XINPUT_GAMEPAD_A)==XINPUT_GAMEPAD_A);
    clockMs=100;
}
static void multipleControllers(){
    using namespace desktop_gamepad;
    Selector<2> selector;
    Sample pads[2]{};
    assert(selector.choose(pads)==-1);
    pads[0].connected=pads[1].connected=true;
    pads[0].pad.sThumbLX=-21000;
    assert(selector.choose(pads)==0);
    pads[1].pad.wButtons=XINPUT_GAMEPAD_A;
    assert(selector.choose(pads)==1);
    assert(selector.choose(pads)==1);
    pads[0].swipe={4,3};
    assert(selector.choose(pads)==0);
    pads[0].swipe={};
    pads[1].click=true;
    assert(selector.choose(pads)==1);
    pads[1]={};
    assert(selector.choose(pads)==0);
}

// A game program's layout on its own: jobs move, a trigger can do a button's job, and a button held
// while the layout changes does nothing until it is released.
static void checkPadLayout(){
    using namespace reincomp::game;
    PadNow swapped;swapped.context=PadMenus;
    for(unsigned i=0;i<padButtonCount;i++)swapped.map[i]=uint8_t(i);
    swapped.map[PadA]=PadB;swapped.map[PadB]=PadA;swapped.map[PadRT]=PadY;swapped.map[PadX]=PadNone;
    PadRemap state;
    XINPUT_GAMEPAD p{};p.wButtons=XINPUT_GAMEPAD_A;
    assert(desktop_input::layOut(p,false,swapped,state) && p.wButtons==XINPUT_GAMEPAD_B);
    p={};p.wButtons=XINPUT_GAMEPAD_A;
    assert(!desktop_input::layOut(p,false,PadNow{},state) && !p.wButtons);
    p={};assert(desktop_input::layOut(p,false,swapped,state) && !p.wButtons);
    p={};p.wButtons=XINPUT_GAMEPAD_X;p.bRightTrigger=255;
    assert(desktop_input::layOut(p,false,swapped,state) && p.wButtons==XINPUT_GAMEPAD_Y && !p.bRightTrigger);
    // A chord: LB does its job once, when released; LB and RB together pull the right trigger.
    PadNow chorded=swapped;chorded.chord={uint8_t(PadLB),uint8_t(PadRB),uint8_t(PadRT)};chorded.map[PadRT]=PadRT;
    p={};assert(desktop_input::layOut(p,false,chorded,state) && !p.wButtons);
    p={};p.wButtons=XINPUT_GAMEPAD_LEFT_SHOULDER;
    assert(desktop_input::layOut(p,false,chorded,state) && !p.wButtons);
    p={};assert(desktop_input::layOut(p,false,chorded,state) && p.wButtons==XINPUT_GAMEPAD_LEFT_SHOULDER);
    p={};p.wButtons=XINPUT_GAMEPAD_LEFT_SHOULDER|XINPUT_GAMEPAD_RIGHT_SHOULDER;
    assert(desktop_input::layOut(p,false,chorded,state) && !p.wButtons && p.bRightTrigger==255);
    p={};assert(desktop_input::layOut(p,false,chorded,state) && !p.wButtons && !p.bRightTrigger);
}
int main(){
    checkPadLayout();
    multipleControllers();
    _wputenv_s(L"REINCOMP_WINDOW_PARENT",L"2");
    checkBrowserController();
    checkDualSenseReports();
    using namespace desktop_input;
    using namespace bunker::desktop_touch;
    frame=[] {return tick;};width=[] {return w;};height=[] {return h;};deltaTime=[] {return .01f;};
    physicalCount=[] {return physical;};physicalTouch=readPhysical; mousePosition=[](float *p){p[0]=x;p[1]=y;p[2]=0;};
    mouseHeld=[](int i)->uint8_t{return i==3?sideHeld:i==1?rightHeld:(i==0&&held);};
    mouseDown=[](int i)->uint8_t{return i==3?sideDown:i==1?rightDown:(i==0&&down);};
    mouseUp=[](int i)->uint8_t{return i==3?sideUp:(i==0&&up);};keyHeld=[](int k)->uint8_t{return keys.at(k);};
    keyDown=[](int k)->uint8_t{return pressed.at(k);};
    auto read=[](int i){State s{};Touch result{};s.gpr.x0.qword=i;s.gpr.x1.qword=uintptr_t(&result);
        touch(s,reinterpret_cast<P>(readPhysical));return result;};
    auto number=[](uint64_t caller){State s{};s.gpr.x30.qword=caller;count(s,nullptr);return int(s.gpr.x0.qword);};
    auto next=[&] {++tick;clockMs+=10;return number(GAME_PC(827da4f0));};
    assert(inputWindow(HWND(2),HWND(2))==HWND(1));
    assert(!inputWindow(HWND(3),HWND(3)));
    focus=false;assert(!inputWindow(HWND(1),HWND(2)));focus=true;
    for(auto size:{std::pair{960,520},std::pair{1440,900},std::pair{3840,2160}}){
        w=size.first;h=size.second;
        held=true;mouseEdge(true,.75f,.25f);
        assert(next()==1 && read(0).phase==Began);
        assert(next()==1 && read(0).phase==Stationary && read(0).position.x==.75f*w);
        held=false;mouseEdge(false,.75f,.25f);
        assert(next()==1 && read(0).phase==Ended && read(0).position.y==.25f*h);
        assert(next()==0);
    }
    w=1280;h=720;
    assert(next()==0);
    for(HWND owner:{HWND(1),HWND(2)}){
        keyboardFocus=owner;windowsKey='A';
        assert(next()==1 && read(0).phase==Began);
        assert(next()==1 && read(0).delta.x<0);
        windowsKey=0;assert(next()==1 && read(0).phase==Ended);assert(next()==0);
    }
    keyboardFocus=HWND(3);windowsKey='W';assert(next()==0);
    keyboardFocus=HWND(1);windowsKey=0;
    next();windowsKey=VK_SPACE;next();assert(skipRequested);
    skipRequested=false;next();assert(!skipRequested);
    keyboardFocus=HWND(3);next();keyboardFocus=HWND(1);next();assert(!skipRequested);
    windowsKey=0;next();pressed[VK_SPACE]=true;next();assert(!skipRequested);
    pressed[VK_SPACE]=false;windowsKey=VK_SPACE;next();assert(skipRequested);
    skipRequested=false;windowsKey=0;next();
    // Movement shortcuts affect only the floating field stick (never a UGUI finger).
    auto settledRadius=[&]{
        for(int i=0;i<14;++i)next();
        assert(movement.held && number(0x83d27da0)==0);
        const float inset=std::fmin(w,h)*.2f;
        return std::hypot(movement.touch.position.x-inset,movement.touch.position.y-inset);
    };
    for(auto [vk,unity]:{std::pair{VK_UP,273},std::pair{VK_DOWN,274},std::pair{VK_LEFT,276},std::pair{VK_RIGHT,275}}){
        windowsKey=vk;assert(next()==1 && read(0).phase==Began);
        keys[unity]=true;windowsKey=0;assert(nearbyint(settledRadius())==nearbyint(h*.15f));
        keys[unity]=false;next();assert(next()==0);
    }
    keys['w']=keys[275]=true;
    const auto runRadius=settledRadius();
    windowsKey=VK_LSHIFT;const auto walkRadius=settledRadius();
    assert(walkTurnEnabled);
    assert(std::abs(walkRadius-.35f*160/2.54f)<.01f && walkRadius<runRadius && movement.touch.phase==Stationary);
    screenDpi=[](){return 96.f;};
    assert(std::abs(settledRadius()-.35f*96/2.54f)<.01f);
    screenDpi=[](){return 0.f;};
    assert(std::abs(settledRadius()-walkRadius)<.01f);
    windowsKey=0;assert(std::abs(settledRadius()-runRadius)<.01f);
    assert(!walkTurnEnabled);
    windowsKey=VK_TAB;assert(std::abs(settledRadius()-walkRadius)<.01f);
    windowsKey=0;assert(std::abs(settledRadius()-walkRadius)<.01f && walkTurnEnabled);
    focus=false;next();assert(!walkTurnEnabled);
    focus=true;assert(std::abs(settledRadius()-walkRadius)<.01f && walkTurnEnabled);
    windowsKey=VK_TAB;assert(std::abs(settledRadius()-runRadius)<.01f);
    windowsKey=0;next();keyboardFocus=HWND(3);windowsKey=VK_TAB;next();
    keyboardFocus=HWND(1);assert(std::abs(settledRadius()-runRadius)<.01f);
    keys.fill(false);windowsKey=0;next();next();
    keyboardFocus=HWND(3);keys[273]=true;windowsKey='R';
    assert(next()==0 && !autoRunRequested);
    keys.fill(false);keyboardFocus=HWND(1);next();assert(!autoRunRequested);
    windowsKey=0;next();windowsKey='R';next();assert(autoRunRequested);
    autoRunRequested=false;next();assert(!autoRunRequested);windowsKey=0;next();
    static bool unityEscape=false;
    auto escape=[&](int edge){
        State s{};s.gpr.x0.dword=VK_ESCAPE;
        void *original=reinterpret_cast<void *>(+[](int)->uint8_t{return unityEscape;});
        if(edge==0)key<0>(s,original);
        if(edge==1)key<1>(s,original);
        if(edge==2)key<2>(s,original);
        return s.gpr.x0.qword!=0;
    };
    sideDown=sideHeld=true;next();assert(escape(0)&&escape(1)&&!escape(2));
    sideDown=false;next();assert(escape(0)&&!escape(1));
    sideHeld=false;sideUp=true;next();assert(!escape(0)&&escape(2));
    sideUp=false;keyboardFocus=HWND(3);sideDown=true;next();assert(!escape(1));
    sideDown=false;keyboardFocus=HWND(1);next();
    down=held=true;assert(next()==1);auto start=read(0);assert(start.phase==Began && start.id==0);
    down=false;x+=24;y-=7;assert(next()==1);
    auto drag=read(0);assert(drag.id==start.id && drag.phase==Moved && drag.delta.x==24 && drag.delta.y==-7);
    assert(read(0).phase==Moved);assert(next()==1 && read(0).phase==Stationary);
    up=true;held=false;assert(next()==1 && read(0).phase==Ended);up=false;assert(next()==0);
    down=up=true;assert(next()==1 && read(0).phase==Began);down=up=false;
    assert(next()==1 && read(0).phase==Ended);assert(next()==0);
    // The OS can report both ends before Unity samples the mouse position.
    mouseEdge(true,.25f,.75f);mouseEdge(false,.25f,.25f);
    assert(next()==1 && read(0).phase==Began && read(0).position.y==h*.75f);
    assert(next()==1 && read(0).phase==Moved);
    const float scrollAnchor=read(0).position.y;
    // The game's EventSystem starts dragging at ten screen pixels. It
    // anchors the list on that frame and scrolls on the next movement.
    assert(h*.75f-scrollAnchor>10.f && scrollAnchor>h*.25f);
    assert(next()==1 && read(0).phase==Moved && read(0).position.y==h*.25f && read(0).delta.y<0);
    assert(next()==1 && read(0).phase==Ended);
    assert(next()==0);
    mouseEdge(true,.25f,.5f);mouseEdge(false,.25f,(h*.5f+19.f)/h);
    assert(next()==1 && read(0).phase==Began);
    assert(next()==1 && read(0).phase==Moved && read(0).delta.y>10.f);
    assert(next()==1 && read(0).phase==Moved && read(0).delta.y>0.f);
    assert(next()==1 && read(0).phase==Ended);
    assert(next()==0);
    // The two ends can be on the same button even when the user dragged far
    // enough for ScrollRect to consume the click.
    mouseEdge(true,.25f,.5f);
    mouseDrag(.50f,.5f);
    mouseDrag(.75f,.5f);
    mouseDrag(.40f,.5f);
    mouseEdge(false,.25f,.5f);
    assert(next()==1 && read(0).phase==Began);
    assert(next()==1 && read(0).phase==Moved && read(0).position.x>.25f*w && read(0).position.x<.75f*w);
    assert(next()==1 && read(0).phase==Moved && read(0).position.x==.75f*w);
    assert(next()==1 && read(0).phase==Moved && read(0).position.x==.25f*w && read(0).delta.x<0);
    assert(next()==1 && read(0).phase==Ended && read(0).position.x==.25f*w);
    assert(next()==0);
    // Movement from a press that started outside the game must not start a drag.
    mouseDrag(.75f,.5f);assert(next()==0);
    // Once Unity has seen a held drag, releasing must not replay its old peak.
    x=w*.25f;y=h*.5f;held=true;mouseEdge(true,.25f,.5f);
    assert(next()==1 && read(0).phase==Began);
    x=w*.75f;mouseDrag(.75f,.5f);
    assert(next()==1 && read(0).phase==Moved && read(0).position.x<x);
    assert(next()==1 && read(0).phase==Moved && read(0).position.x==x);
    assert(next()==1 && read(0).phase==Stationary);
    x=w*.25f;mouseDrag(.25f,.5f);held=false;mouseEdge(false,.25f,.5f);
    assert(next()==1 && read(0).phase==Moved && read(0).position.x==x);
    assert(next()==1 && read(0).phase==Ended);assert(next()==0);
    pressed['d']=true;assert(next()==1 && read(0).phase==Began);
    pressed['d']=false;assert(next()==1 && read(0).phase==Moved && read(0).delta.x>0);
    assert(next()==1 && read(0).phase==Ended);assert(next()==0);
    keys['w']=true;assert(next()==1 && read(0).position.x==h*.2f && read(0).position.y==h*.2f);
    assert(next()==1 && read(0).delta.y>0);keys['d']=true;assert(next()==1 && read(0).delta.x>0);
    physical=2;assert(next()==3 && read(0).id==0 && read(1).id==1 && read(2).id>1);
    deviceIds={101,100};assert(next()==3 && read(0).id==1 && read(1).id==0);
    deviceIds={101,712};assert(next()==3 && read(0).id==1 && read(1).id==0);
    focus=false;assert(next()==3 && read(2).phase==Canceled);
    keys.fill(false);physical=0;focus=true;assert(next()==0);
    connected=true;clockMs+=1100;pad.sThumbLX=32000;pad.wButtons=XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_B;
    assert(next()==2 && read(0).phase==Began && read(1).phase==Began && read(0).id!=read(1).id && read(0).id==0);
    assert(warps==0 && read(0).position.x==320 && read(0).position.y==538);
    assert(number(0x83d27da0)==1 && read(0).id==0);
    assert(next()==2 && read(1).delta.x>0 && read(0).phase==Stationary && padBack);
    pad.wButtons=0;pad.sThumbLX=1000;assert(next()==2 && read(0).phase==Ended && read(1).phase==Ended);
    assert(!padBack && lastBack);assert(next()==0);
    pad.wButtons=XINPUT_GAMEPAD_START;next();assert(!skipRequested && launcherToggles==0);
    pad.wButtons=XINPUT_GAMEPAD_BACK;next();next();assert(launcherToggles==1 && !skipRequested);
    focus=false;next();focus=true;next();assert(launcherToggles==1);
    pad.wButtons=0;next();
    keyboardFocus=HWND(3); // The game is foreground with keyboard focus in its WebView.
    pad.wButtons=XINPUT_GAMEPAD_BACK;next();assert(launcherToggles==2);
    keyboardFocus=HWND(1);pad.wButtons=0;next();
    // Under a game program's layout Start does View's job and opens Bunker, and View is the program's.
    gameLayout.context=reincomp::game::PadWalking;
    for(unsigned i=0;i<reincomp::game::padButtonCount;i++)gameLayout.map[i]=uint8_t(i);
    gameLayout.map[reincomp::game::PadStart]=reincomp::game::PadView;
    gameLayout.map[reincomp::game::PadView]=reincomp::game::PadNone;
    next();pad.wButtons=XINPUT_GAMEPAD_BACK;next();next();assert(launcherToggles==2);
    pad.wButtons=0;next();pad.wButtons=XINPUT_GAMEPAD_START;next();next();assert(launcherToggles==3 && !skipRequested);
    pad.wButtons=0;next();launcherToggles=2;gameLayout={};next();
    pad.sThumbRX=32767;next();assert(warps==0 && cursor.x==260);
    assert(controller_cursor::alpha==255);
    const auto aimed=controller_cursor::at;
    assert(aimed.x>cursor.x-100 && aimed.y==cursor.y-55);
    pad.sThumbRX=0;pad.wButtons=XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_Y;
    assert(next()==1 && skipRequested && read(0).position.x==aimed.x*2 && warps==0);
    skipRequested=false;next();assert(!skipRequested && read(0).phase==Stationary);
    pad.wButtons=0;next();assert(read(0).phase==Ended && warps==0);next();
    pad.sThumbRX=1000;clockMs+=870;next();
    assert(controller_cursor::alpha>0 && controller_cursor::alpha<255 && warps==0);
    clockMs+=250;next();assert(!controller_cursor::alpha);
    assert(desktop_pad::hiddenRing("cursor_speed=fast\r\nring_fade=hidden\r\n"));
    assert(!desktop_pad::hiddenRing("not_ring_fade=hidden\nring_fade=off\n"));
    tuning.hidden=true;
    pad.sThumbRX=32767;next();
    const auto invisible=controllerCursor.client;
    assert(!controller_cursor::alpha && invisible.x>aimed.x);
    pad.sThumbRX=0;pad.wButtons=XINPUT_GAMEPAD_A;
    assert(next()==1 && read(0).position.x==invisible.x*2 && !controller_cursor::alpha);
    pad.wButtons=0;next();next();
    assert(controllerCursor.park(HWND(1),{.5f,.5f}));
    next();assert(!controller_cursor::alpha && !controllerCursor.atRest());
    clockMs+=1100;next();assert(controllerCursor.atRest());
    tuning.hidden=false;
    pad.sThumbRX=32767;next();assert(controller_cursor::alpha==255);
    const auto saved=controller_cursor::at;
    ++cursor.x;next();assert(!controller_cursor::alpha);
    const int hidden=controller_cursor::draws;
    int hoverChecks=0;
    for(int i=0;i<100;++i){
        ++cursor.x;++x;assert(next()==0);hoverChecks+=needMouse;
    }
    assert(hoverChecks==25 && controller_cursor::draws==hidden && warps==0);
    held=down=true;assert(next()==1 && read(0).phase==Began && needMouse);
    down=false;up=true;held=false;assert(next()==1 && read(0).phase==Ended && needMouse);
    up=false;pad.sThumbRX=0;next();
    pad.wButtons=XINPUT_GAMEPAD_A;assert(next()==1 && read(0).position.x==saved.x*2);
    pad.wButtons=0;next();pad.sThumbRX=32767;next();assert(controller_cursor::alpha==255);
    focus=false;next();assert(!controller_cursor::alpha);
    focus=true;pad.sThumbRX=0;next();
    POINT inside=cursor;cursor.x=42;pad.wButtons=XINPUT_GAMEPAD_A;assert(next()==0);
    cursor=inside;assert(next()==0);pad.wButtons=0;next();
    w=800;h=600;keys['a']=true;assert(next()==1 && read(0).position.x==120 && read(0).position.y==120);
    assert(number(0x83d27da0)==0);
    keys.fill(false);next();next();
    connected=false;
    using namespace desktop_gamepad;
    sonyConnected=true;
    sony.lX=sony.lY=sony.lZ=sony.lRz=32768;sony.rgdwPOV[0]=0xffffffff;
    sony.rgbButtons[1]=0x80;sony.rgbButtons[2]=0x80;
    assert(next()==1 && read(0).id==0 && read(0).phase==Began && padBack);
    physical=1;deviceIds={742};
    assert(next()==2 && read(0).id==1 && read(1).id==0);
    physical=0;
    assert(next()==1 && read(0).id==0 && read(0).phase==Stationary);
    sonyConnected=false;
    assert(next()==1 && read(0).phase==Canceled && !padBack && !lastBack);
    sonyConnected=true;sony.rgbButtons[1]=sony.rgbButtons[2]=0;sony.rgdwPOV[0]=4500;
    assert(next()==1 && read(0).phase==Began);
    assert(next()==1 && read(0).delta.x>0 && read(0).delta.y>0);
    POINT beforeSwipe=cursor;
    recordedSwipe={90,-60};next();
    assert(cursor.x==beforeSwipe.x && cursor.y==beforeSwipe.y && controller_cursor::alpha==255);
    const auto swiped=controller_cursor::at;
    assert(swiped.x==beforeSwipe.x-100+30 && swiped.y==beforeSwipe.y-55-20 && !padPointer.visible);
    sony.rgdwPOV[0]=0xffffffff;next();assert(next()==0);
    // A physical pad click remains available alongside a virtual XInput pad.
    connected=true;pad={};clockMs+=1100;
    sony.rgbButtons[13]=0x80;
    assert(next()==1 && read(0).phase==Began && read(0).position.x==swiped.x*w/640.f);
    pad.wButtons=XINPUT_GAMEPAD_A;assert(next()==1 && read(0).phase==Stationary);
    sony.rgbButtons[13]=0;assert(next()==1 && read(0).phase==Stationary);
    pad.wButtons=0;assert(next()==1 && read(0).phase==Ended);assert(next()==0);
    connected=false;
    sony.lX=0;sony.lY=65535;sony.lZ=65535;sony.lRz=0;
    next();assert(controller_cursor::alpha==255);
    const auto axes=playStationState(sony);
    assert(axes.sThumbLX==-32768 && axes.sThumbLY==-32768 && axes.sThumbRX==32767 && axes.sThumbRY==32767);
    sony.rgbButtons[3]=0x80;next();assert(skipRequested && (playStationState(sony).wButtons&XINPUT_GAMEPAD_Y));
    skipRequested=false;next();assert(!skipRequested);
    sony.rgbButtons[3]=0;sony.rgbButtons[8]=0x80;next();assert(launcherToggles==2);
    sony.rgbButtons[9]=0x80;next();next();assert(launcherToggles==3 && !skipRequested);
    sonyConnected=false;next();sonyConnected=true;next();assert(launcherToggles==3);
    sony.rgbButtons[9]=0;next();sony.rgbButtons[9]=0x80;next();assert(launcherToggles==4);
    sonyConnected=false;next();next();assert(!controller_cursor::alpha && warps==0);
    w=1600;h=900;next();
    keys['d']=true;
    assert(next()==1 && read(0).phase==Began);
    assert(next()==1 && read(0).delta.x>0);
    auto oldPosition=read(0).position;
    w=1000;h=650;
    assert(next()==1 && read(0).phase==Canceled && read(0).position.x==oldPosition.x);
    w=960;assert(next()==0);
    w=900;assert(next()==0);
    assert(next()==1 && read(0).phase==Began && read(0).position.x==130 && read(0).position.y==130);
    assert(next()==1 && read(0).delta.x>0 && read(0).delta.y==0);
    w=h=0;
    assert(next()==1 && read(0).phase==Canceled);
    assert(next()==0);
    keys.fill(false);w=1600;h=900;next();
    connected=true;pad={};pad.sThumbLX=32767;clockMs+=1100;
    assert(next()==1 && read(0).phase==Began);
    const auto full=settledRadius();pad.wButtons=XINPUT_GAMEPAD_LEFT_THUMB;
    const auto slow=settledRadius();assert(slow>0 && slow<full);
    pad.sThumbLX=10000;assert(settledRadius()<slow); // lighter tilt retains analog range
    pad.sThumbLX=0;pad.wButtons=XINPUT_GAMEPAD_DPAD_UP;assert(std::abs(settledRadius()-slow)<.01f);
    pad.wButtons|=XINPUT_GAMEPAD_LEFT_THUMB;assert(std::abs(settledRadius()-full)<.01f);
    pad.wButtons=XINPUT_GAMEPAD_X;next();assert(autoRunRequested);autoRunRequested=false;
    pad.sThumbLX=32767;next();assert(!autoRunRequested);
    DIJOYSTATE buttons{};buttons.rgdwPOV[0]=0xffffffff;buttons.rgbButtons[0]=buttons.rgbButtons[10]=0x80;
    assert(playStationState(buttons).wButtons==(XINPUT_GAMEPAD_X|XINPUT_GAMEPAD_LEFT_THUMB));
    connected=false;
    assert(next()==1 && read(0).phase==Canceled);
    assert(next()==0);
    // The rest of a PlayStation pad: Create is the menu button, since Options opens the Bunker.
    buttons={};buttons.rgdwPOV[0]=0xffffffff;
    for(int index:{4,5,6,7,8,11})buttons.rgbButtons[index]=0x80;
    const auto sonyPad=playStationState(buttons);
    assert(sonyPad.wButtons==(XINPUT_GAMEPAD_LEFT_SHOULDER|XINPUT_GAMEPAD_RIGHT_SHOULDER|XINPUT_GAMEPAD_START|XINPUT_GAMEPAD_RIGHT_THUMB));
    assert(sonyPad.bLeftTrigger==255 && sonyPad.bRightTrigger==255);
    // Direct buttons: a press reaches the game side once, and a key carries its mark.
    static std::vector<int> requests;
    static int shown;
    static bool cover;
    shown=desktop_pad::Field;
    padLink.resolved=true;
    padLink.request=[](int button){requests.push_back(button);};
    padLink.screen=[](float *place){place[0]=place[1]=0;return shown;};
    padLink.covered=[](bool covered){cover=covered;};
    connected=true;pad={};clockMs+=1100;next();next();
    assert(!cover);
    pad.wButtons=XINPUT_GAMEPAD_LEFT_SHOULDER;next();next();
    assert(requests==std::vector<int>{desktop_pad::LB});
    pad.wButtons=0;pad.bRightTrigger=200;next();next();
    assert(requests.size()==2 && requests.back()==desktop_pad::RT);
    pad.bRightTrigger=0;next();
    windowsKey='Q';next();next();
    assert(requests.size()==3 && requests.back()==(desktop_pad::LB|desktop_pad::Key));
    windowsKey=0;next();
    // In the field X and Y keep their own meaning; in a battle they are the game side's.
    pad.wButtons=XINPUT_GAMEPAD_X;next();assert(autoRunRequested && requests.size()==3);autoRunRequested=false;
    pad.wButtons=0;next();
    shown=desktop_pad::Battle;next();
    pad.wButtons=XINPUT_GAMEPAD_X;next();assert(!autoRunRequested && requests.size()==4 && requests.back()==desktop_pad::X);
    pad.wButtons=XINPUT_GAMEPAD_Y;next();assert(!skipRequested && requests.size()==5 && requests.back()==desktop_pad::Y);
    // The D-pad switches Auto there and is not a push on the movement stick.
    pad.wButtons=XINPUT_GAMEPAD_DPAD_UP;
    assert(next()==0 && requests.size()==6 && requests.back()==desktop_pad::DpadUp);
    assert(next()==0);
    shown=desktop_pad::Field;pad.wButtons=0;next();next();
    // A button held as the controller comes back is not a press.
    connected=false;next();pad.wButtons=XINPUT_GAMEPAD_START;connected=true;clockMs+=1100;next();next();
    assert(requests.size()==6);
    // With two controllers connected, the one being used is the one read.
    pad={};firstPad={};firstConnected=true;connected=true;clockMs+=1100;next();next();
    pad.wButtons=XINPUT_GAMEPAD_RIGHT_SHOULDER;clockMs+=1100;next();next();next();
    assert(requests.size()==7 && requests.back()==desktop_pad::RB);
    pad.wButtons=0;next();
    firstPad.wButtons=XINPUT_GAMEPAD_LEFT_SHOULDER;clockMs+=1100;next();next();next();
    assert(requests.size()==8 && requests.back()==desktop_pad::LB);
    // A controller with a drifting stick does not hold the others out: one that is picked up takes over.
    firstPad={};firstPad.sThumbLX=20000;next();next();
    pad.wButtons=XINPUT_GAMEPAD_RIGHT_SHOULDER;next();next();next();
    assert(requests.size()==9 && requests.back()==desktop_pad::RB);
    pad.wButtons=0;next();
    firstPad={};firstConnected=false;
    pad={};connected=false;next();next();
    // A trigger fires once past half travel, and again only after it has gone below a quarter.
    connected=true;pad={};clockMs+=1100;next();next();
    auto fired=requests.size();
    pad.bRightTrigger=200;next();assert(requests.size()==fired+1 && requests.back()==desktop_pad::RT);
    pad.bRightTrigger=100;next();pad.bRightTrigger=200;next();assert(requests.size()==fired+1);
    pad.bRightTrigger=40;next();pad.bRightTrigger=130;next();assert(requests.size()==fired+2 && requests.back()==desktop_pad::RT);
    pad.bLeftTrigger=127;next();assert(requests.size()==fired+2);
    pad.bLeftTrigger=128;next();assert(requests.size()==fired+3 && requests.back()==desktop_pad::LT);
    pad={};next();next();
    // Initial down and up may arrive together between frames. A held key
    // reported by both the window and the poll still fires only once.
    shown=desktop_pad::Field;
    cb_parse(&desktop_input::bindings,"bind.0.141=144\nbind.0.10=5\n");
    next();next();fired=requests.size();
    keyPress('M');next();assert(requests.size()==fired);
    keyPress('P');next();assert(requests.size()==fired+1 && requests.back()==(desktop_pad::Menu|desktop_pad::Key));
    next();next();assert(requests.size()==fired+1);
    windowsKey='P';keyPress('P');next();next();assert(requests.size()==fired+2);
    windowsKey=0;next();keyboardFocus=HWND(3);keyPress('P');next();keyboardFocus=HWND(1);next();next();
    assert(requests.size()==fired+2);
    pad.wButtons=XINPUT_GAMEPAD_START;next();assert(requests.size()==fired+2);
    pad.wButtons=0;next();pad.wButtons=XINPUT_GAMEPAD_RIGHT_SHOULDER;next();
    assert(requests.size()==fired+3 && requests.back()==desktop_pad::Menu);
    pad.wButtons=0;shown=desktop_pad::Menus;next();pad.wButtons=XINPUT_GAMEPAD_RIGHT_SHOULDER;next();
    assert(requests.size()==fired+4 && requests.back()==desktop_pad::RB);
    pad.wButtons=0;cb_parse(&desktop_input::bindings,"");next();next();
    // A with the ring at rest and something to confirm is the game side's; with the ring just aimed it is a tap.
    shown=desktop_pad::Field|desktop_pad::CanConfirm;clockMs+=1100;next();
    fired=requests.size();
    pad.wButtons=XINPUT_GAMEPAD_A;assert(next()==0 && !padPointer.visible);
    assert(requests.size()==fired+1 && requests.back()==desktop_pad::A);
    assert(next()==0 && requests.size()==fired+1); // held: one press
    pad.wButtons=0;next();
    pad.sThumbRX=32767;next();pad.sThumbRX=0;next();
    pad.wButtons=XINPUT_GAMEPAD_A;assert(next()==1 && read(0).phase==Began && requests.size()==fired+1);
    pad.wButtons=0;assert(next()==1 && read(0).phase==Ended);next();
    clockMs+=1100;pad.wButtons=XINPUT_GAMEPAD_A;assert(next()==0 && requests.size()==fired+2);
    pad.wButtons=0;next();
    // Nothing to confirm: a tap where the ring was left.
    shown=desktop_pad::Field;next();
    pad.wButtons=XINPUT_GAMEPAD_A;assert(next()==1 && read(0).phase==Began && requests.size()==fired+2);
    pad.wButtons=0;next();next();
    // A ring that never fades is always where A taps, however long it has been still.
    shown=desktop_pad::Field|desktop_pad::CanConfirm;tuning.fade=false;clockMs+=5000;next();
    pad.wButtons=XINPUT_GAMEPAD_A;assert(next()==1 && read(0).phase==Began && requests.size()==fired+2);
    pad.wButtons=0;next();next();tuning.fade=true;
    // Enter confirms as A does, as a key.
    windowsKey=VK_RETURN;next();assert(requests.size()==fired+3 && requests.back()==(desktop_pad::A|desktop_pad::Key));
    next();assert(requests.size()==fired+3);windowsKey=0;next();
    // B with the pop-up over an item open closes the pop-up only: it is not also the game's Back.
    shown=desktop_pad::Field|desktop_pad::Popover;next();
    dashboardOpen=true;pad.wButtons=XINPUT_GAMEPAD_B;next();
    dashboardOpen=false;next();
    assert(requests.size()==fired+3 && !padBack);
    pad.wButtons=0;next();
    pad.wButtons=XINPUT_GAMEPAD_B;next();
    assert(requests.size()==fired+4 && requests.back()==(desktop_pad::B|desktop_pad::HostBack) && !padBack);
    assert(!escape(1) && !escape(0));
    pad.wButtons=0;next();
    shown=desktop_pad::Field;next();
    pad.wButtons=XINPUT_GAMEPAD_B;next();assert(requests.size()==fired+4 && padBack && escape(1));
    pad.wButtons=0;next();next();
    // Escape asks the game side first: it is the game's Back unless it closed the pop-up.
    static unsigned backs;
    static bool popoverOpen,answering=true;
    padLink.backs=[]{return backs;};
    padLink.request=[](int button){
        requests.push_back(button);
        if((button&desktop_pad::HostBack) && answering)backs=((backs>>1)+1)<<1|unsigned(popoverOpen);
    };
    fired=requests.size();
    windowsKey=VK_ESCAPE;next();
    assert(requests.size()==fired+1 && requests.back()==(desktop_pad::B|desktop_pad::HostBack));
    assert(escape(0) && escape(1) && !escape(2));
    next();assert(escape(0) && !escape(1) && !escape(2) && requests.size()==fired+1);
    windowsKey=0;next();assert(!escape(0) && !escape(1) && escape(2));
    next();assert(!escape(0) && !escape(2));
    unityEscape=true;assert(!escape(1)); // Unity's late report of the same press
    clockMs+=300;next();assert(escape(1));unityEscape=false;
    popoverOpen=true;windowsKey=VK_ESCAPE;next();
    assert(requests.size()==fired+2 && !escape(0) && !escape(1));
    unityEscape=true;assert(!escape(0) && !escape(1));
    next();windowsKey=0;next();assert(!escape(1) && !escape(2));
    next();assert(!escape(0));unityEscape=false;popoverOpen=false;clockMs+=300;next();
    // No answer (the game side was covered): the press goes through after 100 ms.
    answering=false;windowsKey=VK_ESCAPE;next();assert(!escape(0) && !escape(1));
    clockMs+=100;next();assert(escape(0) && escape(1));
    windowsKey=0;next();assert(escape(2) && !escape(0));
    answering=true;next();next();clockMs+=300;next();
    // While the game does not have the keyboard, Escape is not asked about and Unity answers alone.
    keyboardFocus=HWND(3);windowsKey=VK_ESCAPE;fired=requests.size();next();
    assert(requests.size()==fired && !escape(1));unityEscape=true;assert(escape(1));unityEscape=false;
    keyboardFocus=HWND(1);windowsKey=0;next();next();clockMs+=300;next();
    // A game page (an Anecdote's sheet) holds the keyboard, and gives it back to the game window on Escape
    // (bunker_view.cpp, DesktopPageEscape): the press, still held there, is one Back for the game.
    keyboardFocus=HWND(3);windowsKey=VK_ESCAPE;fired=requests.size();next();assert(!escape(1));
    keyboardFocus=HWND(1);desktop_input::pageEscape();next();
    assert(requests.size()==fired+1 && requests.back()==(desktop_pad::B|desktop_pad::HostBack) && escape(1));
    next();assert(!escape(1) && escape(0));windowsKey=0;next();assert(escape(2));
    next();next();clockMs+=300;next();
    // A tap that ended before the next frame (Unity never saw the key: the page had it) is a Back too.
    keyboardFocus=HWND(1);desktop_input::pageEscape();fired=requests.size();next();
    assert(requests.size()==fired+1 && escape(1));
    next();assert(escape(2) && !escape(0));next();next();clockMs+=300;next();
    // One the game never got the keyboard back for, or that is old, is not.
    keyboardFocus=HWND(3);desktop_input::pageEscape();next();keyboardFocus=HWND(1);next();assert(!escape(1));
    desktop_input::pageEscape();clockMs+=600;next();assert(requests.size()==fired+1 && !escape(1));
    next();clockMs+=300;next();
    // Lists: in the menus the left stick and the D-pad scroll both ways and do not move anyone.
    static std::vector<std::array<float,4>> scrolls;
    static float wheelY;
    padLink.scroll=[](float px,float py,float right,float down){scrolls.push_back({px,py,right,down});};
    shown=desktop_pad::Menus;next();next();
    pad.sThumbLY=-32767;assert(next()==0 && !movement.visible);
    assert(scrolls.size()==1 && scrolls.back()[3]>0 && scrolls.back()[2]==0);
    pad.sThumbLY=0;pad.sThumbLX=32767;assert(next()==0 && !movement.visible);
    assert(scrolls.size()==2 && scrolls.back()[2]>0 && scrolls.back()[3]==0);
    pad.sThumbLX=0;pad.wButtons=XINPUT_GAMEPAD_DPAD_LEFT;assert(next()==0);
    assert(scrolls.back()[2]<0 && scrolls.back()[3]==0);
    pad.wButtons=XINPUT_GAMEPAD_DPAD_UP;assert(next()==0 && scrolls.back()[3]<0);
    pad={};next();scrolls.clear();next();next();assert(scrolls.empty());
    // In the field the stick moves as before and scrolls nothing.
    shown=desktop_pad::Field;next();
    pad.sThumbLY=-32767;assert(next()==1 && movement.visible && scrolls.empty());
    pad={};next();next();next();
    // The mouse wheel and Page Up/Down scroll anywhere, at the mouse.
    mouseScroll=[](float *delta){delta[0]=0;delta[1]=wheelY;};
    wheelY=-1;next();assert(scrolls.size()==1 && scrolls.back()[3]==.25f && scrolls.back()[0]==x/w);
    wheelY=0;next();assert(scrolls.size()==1);
    windowsKey=VK_NEXT;next();assert(scrolls.size()==2 && scrolls.back()[3]==.9f);
    next();assert(scrolls.size()==2);windowsKey=0;next();
    windowsKey=VK_PRIOR;next();assert(scrolls.size()==3 && scrolls.back()[3]==-.9f);
    windowsKey=0;next();
    // Summons: the native wheel still works when Unity reports zero, including
    // during a keyboard focus handoff. Use the event location, not the later cursor.
    scrolls.clear();shown=desktop_pad::Menus;
    keyboardFocus=HWND(3);mouseWheel(.125f,.625f,-WHEEL_DELTA);next();
    assert(!cover && scrolls.size()==1 && scrolls.back()[0]==.125f && scrolls.back()[1]==.625f && scrolls.back()[3]==.25f);
    next();assert(cover && scrolls.size()==1);
    keyboardFocus=HWND(1);next();assert(scrolls.size()==1);
    // A high-resolution wheel can report several partial steps in one frame.
    // A simultaneous Unity sample is the same motion, not a second scroll.
    mouseWheel(.5f,.5f,WHEEL_DELTA/4);mouseWheel(.5f,.5f,3*WHEEL_DELTA/4);
    wheelY=1;next();assert(scrolls.size()==2 && scrolls.back()[3]==-.25f);
    wheelY=0;next();assert(scrolls.size()==2);
    // Scrolling in Bunker or when another app owns focus must never reach a
    // banner, even on the first frame back in the game.
    dashboardOpen=true;mouseWheel(.5f,.5f,WHEEL_DELTA);next();dashboardOpen=false;next();
    focus=false;mouseWheel(.5f,.5f,-WHEEL_DELTA);next();focus=true;next();
    assert(scrolls.size()==2);
    static float cameraSpeed;
    freeCam.toggle=[]{};freeCam.active=[]{return 1;};
    freeCam.input=[](const float *values){cameraSpeed=values[free_cam_controls::Speed];};
    mouseWheel(.5f,.5f,WHEEL_DELTA);next();assert(cameraSpeed==1 && scrolls.size()==2);
    freeCam.active=nullptr;next();assert(scrolls.size()==2);
    mouseScroll=nullptr;mouseWheel(.5f,.5f,-WHEEL_DELTA/2);next();
    assert(scrolls.size()==3 && scrolls.back()[3]==.125f);
    // A single fast message or several messages between frames may carry
    // multiple notches. Do not collapse them into one snap or lose their target.
    scrolls.clear();
    mouseWheel(.125f,.625f,-2*WHEEL_DELTA);mouseWheel(.125f,.625f,-WHEEL_DELTA);
    next();next();next();next();
    assert(scrolls.size()==3);
    for(auto &s:scrolls)assert(s[0]==.125f && s[1]==.625f && s[3]==.25f);
    mouseWheel(.5f,.5f,WHEEL_DELTA*3);next();dashboardOpen=true;next();dashboardOpen=false;next();
    assert(scrolls.size()==4 && scrolls.back()[3]==-.25f);
    // Ctrl and the wheel pinch: two fingers spread apart on wheel up, close on wheel down, and lift
    // once the wheel rests. Lists don't scroll meanwhile.
    scrolls.clear();windowsKey=VK_CONTROL;
    assert(next()==0);
    auto gap=[&]{return read(1).position.x-read(0).position.x;};
    auto rests=[&]{int frames=0;while(next()==2 && read(0).phase!=Ended)assert(++frames<40);
                   assert(read(1).phase==Ended);assert(next()==0);};
    mouseWheel(.5f,.5f,WHEEL_DELTA);
    assert(next()==2 && read(0).phase==Began && read(1).phase==Began && read(0).id!=read(1).id);
    assert(read(0).position.y==read(1).position.y);
    const float opened=gap();
    for(int i=0;i<3;++i)assert(next()==2 && read(0).phase!=Began);
    assert(gap()>opened);
    rests();
    mouseWheel(.5f,.5f,-2*WHEEL_DELTA);
    assert(next()==2 && read(0).phase==Began);
    const float closing=gap();
    for(int i=0;i<4;++i)next();
    assert(gap()<closing);
    rests();
    assert(scrolls.empty());
    windowsKey=0;next();
    shown=desktop_pad::Field;next();
    // "Direct buttons" is the game side's to apply (it tells a controller it is in the field): a key
    // stands for its button whatever the screen, and in the field X keeps its own meaning.
    fired=requests.size();
    windowsKey='E';next();assert(requests.size()==fired+1 && requests.back()==(desktop_pad::RB|desktop_pad::Key));
    windowsKey=0;next();
    pad.wButtons=XINPUT_GAMEPAD_X;next();assert(autoRunRequested && requests.size()==fired+1);autoRunRequested=false;
    // With a direct-control battle, consume each shortcut only once. Skills
    // stay accessible and holding X/B through the result cannot press Back.
    pad={};shown=desktop_pad::Battle;next();
    bunker::battle::Display hud{1,1};
    bunker::battle::Input input;
    auto frame=[&] {combat.frame(&hud,&input,clockMs);};
    frame();next();frame();
    fired=requests.size();
    windowsKey='Q';next();frame();assert(input.change==-1);
    next();frame();assert(!input.change);
    windowsKey='E';next();frame();assert(input.change==1);
    windowsKey='T';next();frame();assert(input.cycle);
    next();frame();assert(!input.cycle);
    windowsKey='J';next();frame();assert(input.attack && input.held);
    next();frame();assert(!input.attack && input.held);
    windowsKey='K';next();frame();assert(input.dodge && !input.held);
    next();frame();assert(!input.dodge);
    windowsKey=0;next();frame();
    // A and X exchange places in real time. A former attack remains
    // available as a tap, and K now attacks instead of dodging.
    cb_parse(&desktop_input::bindings,"bind.3.13=1\nbind.3.1=13\nbind.3.138=139\nbind.3.139=138\n");
    next();frame();
    windowsKey='K';next();frame();assert(input.attack && !input.dodge);
    windowsKey=0;next();frame();
    pad.wButtons=XINPUT_GAMEPAD_A;next();frame();assert(input.attack && !input.dodge);
    pad.wButtons=0;next();frame();
    cb_parse(&desktop_input::bindings,"");next();frame();
    // The controller's A over an external technique must reach the same
    // slot as key 6. No duplicate tap may reach the party controls behind it.
    hud.bar.slots[1].label[0]='S';
    frame();
    assert(controllerCursor.park(controllerCursor.owner,{.5f,92.f/720}));
    pad.wButtons=XINPUT_GAMEPAD_A;
    assert(next()==0);frame();
    assert(input.techniques==bunker::battle::QuickBar::key(1) && !input.attack);
    assert(next()==0);frame();assert(!input.techniques);
    pad.wButtons=0;assert(next()==0);frame();assert(!input.techniques);
    windowsKey='6';next();frame();assert(input.techniques==bunker::battle::QuickBar::key(1));
    windowsKey=0;next();frame();assert(!input.techniques);
    hud.bar={};frame();
    // One movement sample must reverse the stick, without dragging it
    // back through the centre over several attack frames.
    keys['a']=true;next();frame();
    assert(next()==1 && read(0).position.x<h*.2f);frame();
    keys['a']=false;keys['d']=true;
    assert(next()==1 && read(0).position.x>h*.2f);frame();
    keys['d']=false;next();frame();next();frame();
    // A press belongs to either the HUD or the arena until it ends.
    x=w*.5f;y=h*.5f;
    down=held=true;
    assert(next()==0);frame();assert(input.attack && input.held && !input.pad);
    State raw{};
    mouseButton(raw,reinterpret_cast<void *>(mouseHeld));assert(!raw.gpr.x0.qword);
    down=false;y=h*.12f;
    assert(next()==0);frame();assert(!input.attack && input.held);
    rightDown=rightHeld=true;
    assert(next()==0);frame();assert(input.dodge && input.held);
    rightDown=false;
    assert(next()==0);frame();assert(!input.dodge);
    held=rightHeld=false;up=true;assert(next()==0);frame();assert(!input.held);
    up=false;next();frame();
    for(auto place:{Point{.5f,.12f},Point{.1f,.5f},Point{.92f,.94f}}){
        x=w*place.x;y=h*place.y;down=held=true;
        assert(next()==1 && read(0).phase==Began);frame();assert(!input.attack && !input.held);
        down=false;x=w*.5f;y=h*.5f;
        assert(next()==1);frame();assert(!input.held);
        held=false;up=true;assert(next()==1);up=false;next();frame();
    }
    // Native taps between frames still work without a Unity button edge.
    mouseEdge(true,.55f,.5f);mouseEdge(false,.55f,.5f);
    assert(next()==0 && next()==0);frame();assert(input.attack && !input.held);
    rightDown=true;next();rightDown=false;next();frame();assert(input.dodge);
    freeCam.active=[]{return 1;};
    rightDown=rightHeld=true;next();frame();assert(input.cancel && !input.dodge);
    freeCam.active=nullptr;rightDown=false;
    next();frame();assert(!input.dodge);
    rightHeld=false;next();frame();
    dashboardOpen=true;down=held=rightDown=true;
    next();frame();assert(input.cancel && !input.attack && !input.dodge);
    dashboardOpen=down=held=rightDown=false;next();frame();
    physical=1;down=held=true;
    assert(next()==1);frame();assert(!input.attack && !input.held);
    physical=0;down=held=false;next();frame();
    down=held=true;assert(next()==0);frame();assert(input.attack);
    combat.frame(nullptr,nullptr,clockMs);
    down=false;assert(next()==0);
    held=false;up=true;assert(next()==0);
    up=false;frame();next();frame();
    pad.wButtons=XINPUT_GAMEPAD_RIGHT_THUMB;next();frame();assert(input.cycle && input.pad);
    pad.wButtons=XINPUT_GAMEPAD_RIGHT_SHOULDER;next();frame();assert(input.change==1);
    pad.wButtons=XINPUT_GAMEPAD_LEFT_SHOULDER;next();frame();assert(input.change==-1);
    assert(requests.size()==fired);
    pad.wButtons=XINPUT_GAMEPAD_DPAD_LEFT;next();frame();
    assert(requests.size()==fired+1 && requests.back()==(desktop_pad::X|desktop_pad::Key));
    pad.wButtons=XINPUT_GAMEPAD_X|XINPUT_GAMEPAD_B;next();frame();
    assert(input.attack && input.held && input.dodge && !padBack);
    next();frame();assert(!input.attack && input.held && !input.dodge && !padBack);
    // A neutral dodge requests the native retreat without a second
    // camera-back gesture. A real stick direction still passes through.
    hud.dashLeft=3;frame();assert(next()==0 && !movement.visible);frame();
    assert(!input.moving && input.horizontal==0 && input.vertical==0);
    pad.sThumbLX=32767;
    assert(next()==1 && movement.visible);frame();
    assert(input.moving && input.horizontal>0 && input.vertical==0);
    pad.sThumbLX=0;next();next();
    combat.frame(nullptr,nullptr,clockMs);
    shown=desktop_pad::Field;next();next();
    assert(!padBack && !autoRunRequested && requests.size()==fired+1);
    pad={};next();next();
    pad.wButtons=XINPUT_GAMEPAD_X;next();assert(autoRunRequested);autoRunRequested=false;
    pad={};connected=false;next();next();
    padLink={};padLink.resolved=true;
    connected=true;pad={};pad.wButtons=XINPUT_GAMEPAD_DPAD_RIGHT;clockMs+=1100;
    assert(next()==1 && read(0).phase==Began);
    keys['d']=true;connected=false;
    assert(next()==1 && read(0).phase==Moved && read(0).delta.x>0);
    keys.fill(false);assert(next()==1 && read(0).phase==Ended);assert(next()==0);
    // Simulate another application using the keyboard and mouse. Only the
    // gamepad may drive the player, and only after an explicit opt-in.
    padLink.window=[]()->HWND{return dashboardOpen?nullptr:HWND(1);};
    const float defaults[]={1,1,1,1,1,1};
    tuning=desktop_pad::settings(defaults,"ring_fade=off\n");
    assert(!tuning.background && !desktop_pad::settings(defaults,"other_background_gamepad=on\n").background);
    assert(!desktop_pad::settings(defaults,"background_gamepad=on\nbackground_gamepad=off").background);
    focus=false; connected=true; clockMs+=1100;
    pad={};pad.sThumbLX=32767;pad.wButtons=XINPUT_GAMEPAD_A;
    assert(next()==0 && !controller_cursor::alpha);
    tuning=desktop_pad::settings(defaults,"background_gamepad=on\r\n");
    assert(tuning.background);
    const int before=launcherToggles;
    keys['a']=true;windowsKey=VK_SPACE;held=down=sideDown=sideHeld=true;
    cursor={-2000,700};mouseWheel(.5f,.5f,WHEEL_DELTA);
    pad.wButtons=XINPUT_GAMEPAD_BACK;pad.sThumbRX=32000;
    assert(next()==1 && movement.held && !pointer.held && !skipRequested && !mouseBackHeld);
    raw.gpr.x0.qword='a';
    desktop_input::key<0>(raw,reinterpret_cast<void *>(keyHeld));assert(!raw.gpr.x0.qword);
    mouseButton(raw,reinterpret_cast<void *>(mouseHeld));assert(!raw.gpr.x0.qword);
    assert(controller_cursor::alpha==255 && controller_cursor::at.x>clientBounds.right/2);
    const auto last=controller_cursor::at;
    cursor.x-=100;
    assert(next()==1 && movement.touch.delta.x>0 && controller_cursor::at.x>last.x);
    pad.wButtons=XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_B;
    next();assert(padPointer.held && padBack && !pointer.held && !skipRequested);
    assert(launcherToggles==before && warps==0);
    dashboardOpen=true;next();assert(!movement.held && !padPointer.held && !padBack);
    dashboardOpen=false;pad={};next();
    assert(next()==0 && !movement.held && !pointer.held);
    connected=false;sonyConnected=true;sony={};
    sony.lX=sony.lY=sony.lZ=sony.lRz=32768;sony.rgdwPOV[0]=0xffffffff;
    sony.rgbButtons[1]=0x80;
    assert(next()==1 && padPointer.held);
    tuning=desktop_pad::settings(defaults,"gamepad=off\nbackground_gamepad=on\n");
    assert(!tuning.enabled);
    next();assert(!padPointer.held && padPointer.touch.phase==Canceled);
    assert(next()==0 && !controller_cursor::alpha);
    focus=true;held=down=sideDown=sideHeld=false;keys.fill(false);windowsKey=0;
    keys['d']=true;next();assert(movement.held && !padPointer.held);
    keys.fill(false);sonyConnected=false;
    next();assert(launcherToggles==before);
    std::puts("Native input passed: WASD/arrows, walk hold/toggle, auto-run shortcuts, mouse Back, touch, controller, focus, web pages, resize, triggers, A and Enter, B and Escape with the pop-up, lists, Ctrl and wheel pinch.");
    return 0;
}
