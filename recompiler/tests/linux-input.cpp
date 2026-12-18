#include "../../build/linux_player/desktop_input.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

namespace {
int number=0,real=0;
bool mouse=false,press=false,release=false,right=false,left=false,focused=true;
bool rightButton=false;
float mouseY=250;
bool control=false,letter=false,view=false,options=false;
bool tapped=false;
using bunker::desktop_touch::Touch;
}

int main() {
    char folder[]="/tmp/linux-input-XXXXXX";
    assert(mkdtemp(folder));
    const std::string device=std::string(folder)+"/js0",conf=std::string(folder)+"/controller.conf";
    assert(mkfifo(device.c_str(),0600)==0);
    const int writer=open(device.c_str(),O_RDWR|O_NONBLOCK);
    assert(writer>=0 && setenv("REINCOMP_PAD_DIR",folder,1)==0);
    assert(setenv("REINCOMP_PAD_NAME","Xbox",1)==0);
    const auto send=[&](uint8_t type,uint8_t index,short value){
        js_event event{0,value,type,index};
        assert(write(writer,&event,sizeof event)==sizeof event);
    };
    LinuxDesktopInput input;
    auto reg=[&](const char *name,auto f){return input.bind(name,reinterpret_cast<void *>(+f));};
    reg("UnityEngine.Time::get_frameCount",[]{return number;});
    reg("UnityEngine.Time::get_unscaledDeltaTime",[]{return .016f;});
    reg("UnityEngine.Screen::get_width",[]{return 960;});
    reg("UnityEngine.Screen::get_height",[]{return 540;});
    reg("UnityEngine.Application::get_isFocused",[]()->uint8_t{return focused;});
    reg("UnityEngine.Input::get_mousePosition_Injected",[](float *p){p[0]=320;p[1]=mouseY;});
    reg("UnityEngine.Input::GetMouseButton",[](int i)->uint8_t{return i==1 ? rightButton : mouse;});
    auto clicked=reg("UnityEngine.Input::GetMouseButtonDown",[](int i)->uint8_t{return i==1 ? rightButton : press;});
    reg("UnityEngine.Input::GetKeyDownInt",[](int key)->uint8_t{return tapped && (key==306 || key=='b');});
    reg("UnityEngine.Input::GetMouseButtonUp",[](int)->uint8_t{return release;});
    reg("UnityEngine.Input::GetKeyInt",[](int key)->uint8_t{
        return (right && key=='d') || (left && key=='a') || (control && key==306) || (letter && key=='b') || (view && key==336) || (options && key==339);
    });
    auto count=reg("UnityEngine.Input::get_touchCount",[]{return real;});
    auto get=reg("UnityEngine.Input::GetTouch_Injected",[](int index,Touch *p){assert(index==0);p->id=8;});
    State state{};
    Touch contact{};
    auto touches=[&](bool field=false){state.gpr.x30.qword=field ? GAME_PC(827da4f0) : 0;count(state);return state.gpr.x0.qword;};
    auto first=[&](){state.gpr.x0.qword=0;state.gpr.x1.qword=reinterpret_cast<addr_t>(&contact);get(state);return contact;};
    using namespace bunker::desktop_touch;
    assert(touches()==0);
    ++number; press=mouse=true; assert(touches()==1 && first().phase==Began && contact.id==0 && contact.position.x==320);
    ++number; press=false; assert(touches()==1 && first().phase==Stationary);
    ++number; mouse=false; release=true; assert(touches()==1 && first().phase==Ended);
    ++number; release=false; right=true; assert(touches()==0 && touches(true)==1 && first().phase==Began && contact.id==0);
    assert(contact.position.x==108 && contact.position.y==108);
    ++number; assert(touches(true)==1 && first().phase==Moved && contact.position.x>108);
    ++number; focused=false; assert(touches(true)==1 && first().phase==Canceled);
    ++number; focused=true; right=false; real=1; mouse=true; assert(touches()==1 && first().id==8);
    ++number; real=0; assert(touches()==0);
    // The Bunker shortcut: one toggle per press, Unity's size on change, and no game input under the pane.
    struct Pane : BunkerViewPort {
        std::vector<std::string> sent; bool open=false;
        bool send(std::string_view line) override { sent.emplace_back(line); return true; }
        bool poll() override { return open; }
    } pane;
    input.attach(&pane);
    int handoffs=0;
    input.onBunkerOpen=[&]{++handoffs;};
    ++number; mouse=false; assert(touches()==0 && pane.sent==std::vector<std::string>({"screen 960 540","cursor 0 local auto"}));
    pane.sent.clear();
    ++number; control=letter=true; assert(touches()==0 && pane.sent==std::vector<std::string>{"toggle"});
    ++number; assert(touches()==0 && pane.sent.size()==1 && handoffs==0);
    ++number; control=letter=false; pane.open=true; press=mouse=true; assert(touches()==0 && !pane.sent.empty());
    ++number; press=false; right=true; assert(touches()==0 && touches(true)==0 && input.bunkerCovers());
    assert(handoffs==1);
    ++number; pane.open=false; mouse=false; right=false; touches(); ++number; touches(); view=true; pane.sent.clear();
    for (int i=0;i<301;++i) { ++number; touches(); }
    assert(std::count(pane.sent.begin(),pane.sent.end(),"toggle")==1);
    ++number; view=false; touches(); ++number; options=true;
    touches();assert(std::count(pane.sent.begin(),pane.sent.end(),"toggle")==1);
    send(JS_EVENT_BUTTON,6,1);
    for (int i=0;i<301;++i) { ++number; touches(); }
    assert(std::count(pane.sent.begin(),pane.sent.end(),"toggle")==2);
    // A tap shorter than a frame still opens it, and Unity's own mouse reads see nothing under the pane.
    send(JS_EVENT_BUTTON,6,0); options=false; ++number; touches(); pane.sent.clear();
    ++number; tapped=true; touches(); ++number; tapped=false; touches();
    assert(std::count(pane.sent.begin(),pane.sent.end(),"toggle")==1);
    // Closing the pane with the keys still down does not open it again.
    ++number; pane.open=true; touches(); pane.sent.clear();
    ++number; pane.open=false; control=letter=true; touches(); ++number; touches();
    assert(handoffs==2);
    assert(std::count(pane.sent.begin(),pane.sent.end(),"toggle")==0);
    ++number; control=letter=false; touches(); ++number; control=letter=true; touches();
    assert(std::count(pane.sent.begin(),pane.sent.end(),"toggle")==1);
    control=letter=false; ++number; touches();
    auto buttonDown=[&]{state.gpr.x0.qword=0;clicked(state);return state.gpr.x0.qword;};
    ++number; mouse=press=true; pane.open=false; assert(buttonDown()==1);
    ++number; pane.open=true; assert(buttonDown()==0);
    bunker::battle::Controls controls;
    bunker::battle::Display display{1,1};
    bunker::battle::Input actions;
    input.play.combat=&controls;
    auto tick=[&] {
        timespec t{};
        clock_gettime(CLOCK_MONOTONIC,&t);
        controls.frame(&display,&actions,uint64_t(t.tv_sec)*1000+t.tv_nsec/1000000);
        ++number;
    };
    pane.open=mouse=press=false;
    tick();touches();tick();
    right=true; assert(touches(true)==1 && first().phase==Began);
    const float origin=contact.position.x;
    tick(); assert(touches(true)==1 && first().position.x>origin);
    right=false;left=true;tick();assert(touches(true)==1 && first().position.x<origin);
    left=false;tick();touches(true);tick();
    mouse=press=true;assert(!buttonDown() && !touches());
    tick();assert(actions.attack && actions.held);
    press=false;rightButton=true;assert(!touches());
    tick();assert(actions.dodge && actions.held && !actions.attack);
    assert(!touches());tick();assert(!actions.dodge);
    rightButton=mouse=false;assert(!touches());
    tick();assert(!actions.held);
    mouseY=54;mouse=press=true;assert(buttonDown() && touches()==1 && first().phase==Began);
    tick();assert(!actions.attack && !actions.held);
    mouseY=250;press=false;assert(touches()==1);
    tick();assert(!actions.held);
    mouse=false;touches();tick();
    pane.open=true;rightButton=true;touches();tick();assert(actions.cancel && !actions.dodge);
    // Exercise the joystick -> field and UI paths with the keyboard, mouse
    // and Bunker shortcut active on a different window.
    input.play.combat=nullptr;
    pane.open=rightButton=focused=false; ++number; touches(); pane.sent.clear();
    send(JS_EVENT_AXIS,0,32767);
    send(JS_EVENT_BUTTON,6,1);
    ++number;assert(!touches(true));
    auto file=std::fopen(conf.c_str(),"w");assert(file);
    std::fputs("background_gamepad=on\n",file);std::fclose(file);
    input.play.settingsPath=conf;
    input.play.core.settings=[](const char *,float *){};
    left=control=letter=mouse=press=true;
    ++number;assert(touches(true)==1 && first().phase==Began && !buttonDown());
    ++number;assert(touches(true)==1 && first().delta.x>0 && !touches());
    send(JS_EVENT_BUTTON,0,1);
    ++number;assert(touches()==1 && first().phase==Began && first().position.x==480);
    assert(std::count(pane.sent.begin(),pane.sent.end(),"toggle")==0);
    pane.open=true;
    ++number;assert(touches()==1 && first().phase==Canceled);
    ++number;assert(!touches(true));
    close(writer); unlink(device.c_str()); unlink(conf.c_str()); rmdir(folder);
    std::puts("PASS native mouse taps, field-only WASD movement, focus cancellation, physical touchscreen priority, Bunker shortcut");
}
