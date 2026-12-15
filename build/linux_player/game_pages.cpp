#include "../../game/guest.h"
// The game's own web pages (terms, notices, help) on Linux.
//
// The APK shows them through UniWebView, whose Android half is Java. Windows
// keeps the game's Java calls and answers them with its JNI host; this player
// has no Java side at all, so the calls UniWebViewInterface makes on its Java
// class are answered here instead and each becomes a `page` line to bunker-window
// (bunker_view_link.h). The window's events come back to the game through the
// same listener object the Java side used.
#include "bunker_ports.h"
#include "bunker_view_link.h"
#include "runtime.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <string_view>

namespace {
using P = void *;
extern "C" {
P il2cpp_resolve_icall(const char *);
const char16_t *il2cpp_string_chars(P);
int32_t il2cpp_string_length(P);
P il2cpp_string_new(const char *);
Memory *GAME_REAL(853395b8)(State &,addr_t,Memory *);
Memory *GAME_REAL(85343504)(State &,addr_t,Memory *);
Memory *GAME_REAL(84bc1da8)(State &,addr_t,Memory *);
Memory *GAME_REAL(84bc1edc)(State &,addr_t,Memory *);
Memory *GAME_REAL(84bc1efc)(State &,addr_t,Memory *);
}

BunkerViewLink *window;
const unsigned *portOffset;
int (*screenWidth)(), (*screenHeight)();
P javaClass;  // The AndroidJavaClass object the static constructor made and never uses.

struct Status { std::string url; bool back=false, forward=false; };
std::map<std::string,Status> pages;
std::map<std::string,float> alpha;
// Where each page stands and whether it shows, in Unity screen pixels: a shown
// page over the middle of the screen covers the game for the controller.
struct Place { int x=0, y=0, w=0, h=0; bool shown=false; };
std::map<std::string,Place> places;

std::string utf8(P value) {
    std::string out;
    if (!value) return out;
    auto text=il2cpp_string_chars(value);
    for (int32_t i=0,n=il2cpp_string_length(value); i<n; ++i) {
        uint32_t c=text[i];
        if (c>=0xd800 && c<0xdc00 && i+1<n && text[i+1]>=0xdc00 && text[i+1]<0xe000)
            c=0x10000+((c-0xd800)<<10)+(text[++i]-0xdc00);
        if (c<0x80) out+=char(c);
        else if (c<0x800) { out+=char(0xc0|c>>6); out+=char(0x80|(c&63)); }
        else if (c<0x10000) { out+=char(0xe0|c>>12); out+=char(0x80|((c>>6)&63)); out+=char(0x80|(c&63)); }
        else { out+=char(0xf0|c>>18); out+=char(0x80|((c>>12)&63)); out+=char(0x80|((c>>6)&63)); out+=char(0x80|(c&63)); }
    }
    return out;
}
std::string quoted(const std::string &text) {
    std::string out="\"";
    for (unsigned char c:text) {
        if (c=='"' || c=='\\') { out+='\\'; out+=char(c); }
        else if (c<0x20) { char code[8]; std::snprintf(code,sizeof code,"\\u%04x",c); out+=code; }
        else out+=char(c);
    }
    return out+'"';
}
// A value of the status line the window sends: "key":"text" or "key":true.
std::string field(const std::string &json,const char *key) {
    auto at=json.find("\""+std::string(key)+"\":");
    if (at==json.npos) return {};
    at+=std::strlen(key)+3;
    if (json[at]!='"') return json.substr(at,json.find_first_of(",}",at)-at);
    std::string out;
    for (++at; at<json.size() && json[at]!='"'; ++at) {
        if (json[at]=='\\' && at+1<json.size()) ++at;
        out+=json[at];
    }
    return out;
}
// REINCOMP_TRACE_GAME_PAGES=1 logs each call, as the Windows player does.
void trace(const char *what,const std::string &detail={}) {
    static const bool enabled=std::getenv("REINCOMP_TRACE_GAME_PAGES")!=nullptr;
    if (enabled) std::fprintf(stderr,"Linux game page: %s %s\n",what,detail.c_str());
}
void post(const char *action,const std::string &id,const std::string &text={},const std::string &extra={},
          int x=0,int y=0,int w=0,int h=0) {
    trace(action,id+" "+text);
    window->send("page {\"action\":\""+std::string(action)+"\",\"id\":"+quoted(id)+",\"text\":"+quoted(text)+
               ",\"extra\":"+quoted(extra)+",\"x\":"+std::to_string(x)+",\"y\":"+std::to_string(y)+
               ",\"w\":"+std::to_string(w)+",\"h\":"+std::to_string(h)+"}");
}
int channel(float v) { return int(std::clamp(v,0.0f,1.0f)*255.0f+0.5f); }

// The arguments of a Java call: a managed object[] of strings and boxed values.
struct Arguments {
    P *items=nullptr; uint64_t count=0;
    explicit Arguments(P array) {
        if (!array) return;
        count=*reinterpret_cast<uint64_t *>(static_cast<char *>(array)+0x18);
        items=reinterpret_cast<P *>(static_cast<char *>(array)+0x20);
    }
    template<class T> T boxed(uint64_t index) const {
        T value{};
        if (index<count && items[index]) std::memcpy(&value,static_cast<char *>(items[index])+0x10,sizeof value);
        return value;
    }
    std::string text(uint64_t index) const { return index<count ? utf8(items[index]) : std::string(); }
    int integer(uint64_t index) const { return boxed<int32_t>(index); }
    float real(uint64_t index) const { return boxed<float>(index); }
    bool flag(uint64_t index) const { return boxed<uint8_t>(index)!=0; }
};

// What UniWebViewInterface asks of its Java class, by Java method name. The
// answer is the call's result: nothing, a flag, a number or text.
struct Answer { bool flag=false; float number=0; std::string text; };
Answer call(const std::string &method,const Arguments &a) {
    Answer answer;
    const auto id=a.text(0);
    if (method=="init" || method=="setFrame") {
        auto &p=places[id];
        p.x=a.integer(1); p.y=a.integer(2); p.w=a.integer(3); p.h=a.integer(4);
        post(method=="init" ? "init" : "frame",id,{},{},a.integer(1),a.integer(2),a.integer(3),a.integer(4));
    }
    else if (method=="setSize") { places[id].w=a.integer(1); places[id].h=a.integer(2); post("size",id,{},{},0,0,a.integer(1),a.integer(2)); }
    else if (method=="setPosition") { places[id].x=a.integer(1); places[id].y=a.integer(2); post("position",id,{},{},a.integer(1),a.integer(2)); }
    else if (method=="destroy") { pages.erase(id); alpha.erase(id); places.erase(id); post("destroy",id); }
    else if (method=="load") {
        auto url=a.text(1);
        bunker::ports::routeAssetUrl(url,8080+*portOffset);
        post("load",id,url);
    }
    else if (method=="reload" || method=="stop") post(method.c_str(),id);
    else if (method=="goBack") post("back",id);
    else if (method=="goForward") post("forward",id);
    else if (method=="cleanCache") post("clearcache",id);
    else if (method=="show" || method=="hide") {
        // (name, fade, edge, duration, identifier): whether a transition started; the window reports its end.
        if (!id.empty()) { places[id].shown=method=="show"; post(method.c_str(),id,a.text(4)); answer.flag=true; }
    }
    else if (method=="showWebViewDialog") { places[id].shown=a.flag(1); post(a.flag(1) ? "show" : "hide",id); }
    else if (method=="setHeaderField") post("header",id,a.text(1),a.text(2));
    else if (method=="setOpenLinksInExternalBrowser") post("externallinks",id,{},{},a.flag(1));
    else if (method=="setBackgroundColor") post("background",id,{},{},channel(a.real(1)),channel(a.real(2)),channel(a.real(3)),channel(a.real(4)));
    else if (method=="setWebViewAlpha") { alpha[id]=a.real(1); post("alpha",id,{},{},channel(a.real(1))); }
    else if (method=="getWebViewAlpha") { auto it=alpha.find(id); answer.number=it==alpha.end() ? 1.0f : it->second; }
    else if (method=="getUrl") { auto it=pages.find(id); if (it!=pages.end()) answer.text=it->second.url; }
    else if (method=="canGoBack") { auto it=pages.find(id); answer.flag=it!=pages.end() && it->second.back; }
    else if (method=="canGoForward") { auto it=pages.find(id); answer.flag=it!=pages.end() && it->second.forward; }
    else if (method=="screenWidth") answer.number=float(screenWidth ? screenWidth() : 0);
    else if (method=="screenHeight") answer.number=float(screenHeight ? screenHeight() : 0);
    // The rest has no counterpart in the window, as on Windows: accepted, answering nothing.
    else trace("ignored",method);
    return answer;
}
template<Memory *(*original)(State &,addr_t,Memory *),class Result>
Memory *java(State &s,addr_t pc,Memory *memory,Result result) {
    if (!javaClass || reinterpret_cast<P>(s.gpr.x0.qword)!=javaClass) return original(s,pc,memory);
    result(s,call(utf8(reinterpret_cast<P>(s.gpr.x1.qword)),Arguments(reinterpret_cast<P>(s.gpr.x2.qword))));
    s.gpr.pc.qword=s.gpr.x30.qword;
    return memory;
}
}

// UniWebViewInterface reaches these both by call and by tail call from another
// translated object. A tail call is a direct jump that never consults the
// dispatch table, so the linker also points those references here (--wrap).
extern "C" {
Memory *GAME_WRAP(853395b8)(State &s,addr_t pc,Memory *memory) {  // AndroidJavaClass..ctor(string)
    if (s.gpr.x30.qword!=GAME_PC(8371a270)) return GAME_REAL(853395b8)(s,pc,memory);
    javaClass=reinterpret_cast<P>(s.gpr.x0.qword);
    trace("Java class left unbuilt");
    s.gpr.pc.qword=s.gpr.x30.qword;
    return memory;
}
Memory *GAME_WRAP(85343504)(State &s,addr_t pc,Memory *memory) {  // CallStatic(string, object[])
    return java<GAME_REAL(85343504)>(s,pc,memory,[](State &,const Answer &){});
}
Memory *GAME_WRAP(84bc1da8)(State &s,addr_t pc,Memory *memory) {  // CallStatic<bool>
    return java<GAME_REAL(84bc1da8)>(s,pc,memory,[](State &s,const Answer &a){ s.gpr.x0.qword=a.flag; });
}
Memory *GAME_WRAP(84bc1edc)(State &s,addr_t pc,Memory *memory) {  // CallStatic<string>
    return java<GAME_REAL(84bc1edc)>(s,pc,memory,[](State &s,const Answer &a){
        s.gpr.x0.qword=reinterpret_cast<uint64_t>(il2cpp_string_new(a.text.c_str()));
    });
}
Memory *GAME_WRAP(84bc1efc)(State &s,addr_t pc,Memory *memory) {  // CallStatic<float>
    return java<GAME_REAL(84bc1efc)>(s,pc,memory,[](State &s,const Answer &a){ std::memcpy(&s.simd.v[0],&a.number,sizeof a.number); });
}
}

void installLinuxGamePages(BunkerViewLink &view,const unsigned &offset) {
    window=&view; portOffset=&offset;
    // The static constructor asks which platform this is, makes the listener
    // object, then its Java class. It must see Android for the listener to
    // exist; the Java class is left unbuilt and its calls are answered here.
    // These entries are shared with the game's other Java users, which keep
    // the original.
    recomp::AddGuestDirectEntry(GAME_PC(853395b8),GAME_WRAP(853395b8));
    recomp::AddGuestDirectEntry(GAME_PC(85343504),GAME_WRAP(85343504));
    recomp::AddGuestDirectEntry(GAME_PC(84bc1da8),GAME_WRAP(84bc1da8));
    recomp::AddGuestDirectEntry(GAME_PC(84bc1edc),GAME_WRAP(84bc1edc));
    recomp::AddGuestDirectEntry(GAME_PC(84bc1efc),GAME_WRAP(84bc1efc));
}

// Unity's main thread, once a frame: what the window reported goes to the game.
void deliverLinuxGamePages() {
    if (!window) return;
    for (; !window->statuses.empty(); window->statuses.pop_front()) {
        const auto &json=window->statuses.front();
        auto id=field(json,"id");
        if (!id.empty()) pages[id]={field(json,"url"),field(json,"back")=="true",field(json,"forward")=="true"};
    }
    if (!screenWidth) {
        screenWidth=reinterpret_cast<int(*)()>(il2cpp_resolve_icall("UnityEngine.Screen::get_width"));
        screenHeight=reinterpret_cast<int(*)()>(il2cpp_resolve_icall("UnityEngine.Screen::get_height"));
    }
    if (window->events.empty()) return;
    static const auto find=reinterpret_cast<P(*)(P)>(il2cpp_resolve_icall("UnityEngine.GameObject::Find"));
    static const auto send=reinterpret_cast<void(*)(P,P,P,int)>(il2cpp_resolve_icall("UnityEngine.GameObject::SendMessage"));
    auto listener=find && send ? find(il2cpp_string_new("UniWebViewAndroidStaticListener")) : nullptr;
    for (; !window->events.empty(); window->events.pop_front())
        if (listener) send(listener,il2cpp_string_new("OnJavaMessage"),il2cpp_string_new(window->events.front().c_str()),1);
}

// UniWebViewInterface's static constructor reads the platform to choose its
// Java bridge; only that read sees Android (11), as on Windows.
std::function<void(State &)> bindLinuxGamePages(std::string_view name,void *fn) {
    if (name!="UnityEngine.Application::get_platform" || !fn) return {};
    return [read=reinterpret_cast<int(*)()>(fn)](State &s){
        if (s.gpr.x30.qword==GAME_PC(8371a1ec)) trace("platform read by the static constructor");
        s.gpr.x0.qword=s.gpr.x30.qword==GAME_PC(8371a1ec) ? 11 : uint32_t(read());
    };
}

// Whether one of the game's pages shows over the middle of a W x H screen. The
// pane is the window's to report; this is the game's pages (a notice, help).
bool linuxGamePageCovers(int w,int h) {
    for (const auto &[id,p]:places) {
        auto it=alpha.find(id);
        if (!p.shown || (it!=alpha.end() && it->second<=0)) continue;
        if (p.x<=w/2 && w/2<p.x+p.w && p.y<=h/2 && h/2<p.y+p.h) return true;
    }
    return false;
}
