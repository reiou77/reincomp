#include "../../game/guest.h"
#include "remill/Arch/AArch64/Runtime/State.h"
#include <windows.h>
#include <xinput.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <sstream>
#include "../../host/windows_shared_preferences.h"
#include "../../runtime/fast_tls.h"
#include <cstdio>
#include <string>
#include <string_view>
#include <shlwapi.h>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>
#include "desktop-touch.h"
#include "battle-mouse.h"
#include "desktop-gamepad.h"
#include "controller-cursor.h"
#include "../../host/real_time_controls.h"
#include "unity-object.h"
#include "../../host/keyboard_touch.h"
#include "../../host/bunker_ports.h"
#include "../../host/web_controller.h"
#include "octo-login-prewarm.h"
#include "desktop-bundle.h"
#include "scene-shadows.h"
namespace {
using P=void *;
using Call=void(*)(State &,void *);
struct Cursor {
    State &s;
    unsigned gen=0,fp=0;
    uintptr_t stack;
    std::array<uint64_t,8> g;
    explicit Cursor(State &state):s(state),stack(state.gpr.sp.qword),g{state.gpr.x0.qword,state.gpr.x1.qword,state.gpr.x2.qword,state.gpr.x3.qword,
        state.gpr.x4.qword,state.gpr.x5.qword,state.gpr.x6.qword,state.gpr.x7.qword}{}
    template<class T> T read(){
        if constexpr(std::is_floating_point_v<T>){
            if(fp<8){T v;std::memcpy(&v,&s.simd.v[fp++],sizeof v);return v;}
        }else if(gen<8){
            if constexpr(std::is_pointer_v<T>)return reinterpret_cast<P>(g[gen++]);
            else return static_cast<T>(g[gen++]);
        }
        // AAPCS64 passes each overflow scalar in its own eight-byte stack slot.
        T value;
        std::memcpy(&value,reinterpret_cast<const void *>(stack),sizeof value);
        stack+=8;
        return value;
    }
    template<class T> void store(T value){
        if constexpr(std::is_floating_point_v<T>){std::memcpy(&s.simd.v[0],&value,sizeof value);}
        else if constexpr(std::is_pointer_v<T>){s.gpr.x0.qword=reinterpret_cast<uint64_t>(value);}
        else if constexpr(sizeof(T)<=4){s.gpr.x0.qword=static_cast<uint32_t>(value);}
        else{s.gpr.x0.qword=static_cast<uint64_t>(value);}
    }
};
template<class R,class... A> void invoke(State &s,void *fn){
    Cursor cursor(s);
    std::tuple<A...> args{cursor.read<A>()...};
    auto call=reinterpret_cast<R(*)(A...)>(fn);
    if constexpr(std::is_void_v<R>)std::apply(call,args);
    else cursor.store(std::apply(call,args));
}
struct Method {const char *name;uint32_t rva;Call call;};
static const Method methods[]={
#include "engine-calls.inc"
};
// RectMask2D queries every registered graphic on each canvas update. The
// pinned Windows bindings copy the managed receiver through four temporary
// GC-barrier slots before calling these native CanvasRenderer accessors.
// Keep their scene synchronization, dirty flags and missing-object behavior.
static void canvasRendererHasMoved(State &s, void *original) {
    P renderer = nativeUnityObject(reinterpret_cast<P>(s.gpr.x0.qword));
    if (!renderer) return invoke<uint8_t,P>(s, original);
    const auto player = reinterpret_cast<uintptr_t>(original) - 0x3a34d0;
    auto hasMoved = reinterpret_cast<uint8_t(*)(P)>(player + 0x289ff0);
    s.gpr.x0.qword = hasMoved(renderer);
}

static void setCanvasRendererClippingSoftness(State &s, void *original) {
    P renderer = nativeUnityObject(reinterpret_cast<P>(s.gpr.x0.qword));
    if (!renderer) return invoke<void,P,P>(s, original);
    const auto player = reinterpret_cast<uintptr_t>(original) - 0x3a3130;
    auto setSoftness = reinterpret_cast<void(*)(P, const float*)>(player + 0x28b120);
    float softness[2];
    std::memcpy(softness, reinterpret_cast<const void *>(s.gpr.x1.qword), sizeof(softness));
    setSoftness(renderer, softness);
}

// Layout reads RectTransform.rect during scrolling and canvas updates. Unity's
// native accessor returns a pointer to the four floats copied by the binding.
static void rectTransformRect(State &s, void *original) {
    P transform = nativeUnityObject(reinterpret_cast<P>(s.gpr.x0.qword));
    if (!transform) return invoke<void,P,P>(s, original);
    const auto player = reinterpret_cast<uintptr_t>(original) - 0x96f930;
    auto rect = reinterpret_cast<const float *(*)(P)>(player + 0x80a590);
    std::memmove(reinterpret_cast<void *>(s.gpr.x1.qword), rect(transform), 4 * sizeof(float));
}

// The desktop hit-test binding unwraps the rectangle and optional camera through
// temporary GC slots. The native method handles the point, padding and projection.
static void pointInRectangle(State &s, void *original) {
    P rect = nativeUnityObject(reinterpret_cast<P>(s.gpr.x1.qword));
    P cameraObject = reinterpret_cast<P>(s.gpr.x2.qword);
    P camera = nativeUnityObject(cameraObject);
    if (!rect || (cameraObject && !camera)) return invoke<uint8_t,P,P,P,P>(s, original);
    const auto player = reinterpret_cast<uintptr_t>(original) - 0x3a68b0;
    auto contains = reinterpret_cast<uint8_t(*)(P, P, P, P)>(player + 0x283360);
    s.gpr.x0.qword = contains(reinterpret_cast<P>(s.gpr.x0.qword), rect, camera,
                              reinterpret_cast<P>(s.gpr.x3.qword));
}

// Each Transform getter handles its own synchronization and returns the buffer
// its injected binding copies to the caller. The matrix getters use aligned stores.
template<uint32_t Wrapper, uint32_t Method, size_t Components>
static void getTransform(State &s, void *original) {
    P transform = nativeUnityObject(reinterpret_cast<P>(s.gpr.x0.qword));
    if (!transform) return invoke<void,P,P>(s, original);
    const auto player = reinterpret_cast<uintptr_t>(original) - Wrapper;
    auto get = reinterpret_cast<const float *(*)(P, float *)>(player + Method);
    alignas(16) float result[Components];
    std::memcpy(reinterpret_cast<void *>(s.gpr.x1.qword), get(transform, result), sizeof(result));
}

// Unity's Transform bindings return their Vector3 in a separate buffer before
// copying it to the injected output. Keep that ordering when input aliases output.
template<uint32_t Wrapper, uint32_t Method>
static void transformVector(State &s, void *original) {
    P transform = nativeUnityObject(reinterpret_cast<P>(s.gpr.x0.qword));
    if (!transform) return invoke<void,P,P,P>(s, original);
    const auto player = reinterpret_cast<uintptr_t>(original) - Wrapper;
    auto apply = reinterpret_cast<const void *(*)(P, void *, const void *)>(player + Method);
    float result[3];
    const void *value = apply(transform, result, reinterpret_cast<const void *>(s.gpr.x1.qword));
    std::memcpy(reinterpret_cast<void *>(s.gpr.x2.qword), value, sizeof(result));
}

static void getComponentsForList(State &s, void *original) {
    using Fill = bool(*)(P, P, P);
    static auto fill = reinterpret_cast<Fill>(GetProcAddress(GetModuleHandleW(L"GameAssembly.dll"), "FillLargeComponentList"));
    static auto fillInterface = reinterpret_cast<Fill>(GetProcAddress(GetModuleHandleW(L"GameAssembly.dll"), "FillLargeUIInterfaceList"));
    // These Unity UI calls only query interfaces. Other lists can contain null
    // entries for missing scripts, which a single-component lookup cannot count.
    const auto caller = s.gpr.x30.qword;
    const bool interfaceQuery = caller == GAME_PC(844f4e38) || caller == GAME_PC(844f5c04)  // ILayoutGroup, ILayoutController
                             || caller == GAME_PC(83d33400) || caller == GAME_PC(83d32670); // IMeshModifier, IMaterialModifier
    auto search = fillInterface && interfaceQuery ? fillInterface : fill;
    Cursor cursor(s);
    P component = cursor.read<P>();
    P type = cursor.read<P>();
    P list = cursor.read<P>();
    if (!search || !search(component, type, list)) {
        reinterpret_cast<void(*)(P, P, P)>(original)(component, type, list);
    }
}
static void createTexture2D(State &s,void *original){
    constexpr uint32_t rgb8Srgb=3, rgb8Unorm=7;
    // These UI surfaces display camera readbacks that already contain display
    // colors. Sampling an sRGB texture would decode those colors again.
    if(s.gpr.x4.dword==rgb8Srgb && s.gpr.x30.qword==GAME_PC(84d7cce0)){
        // The APK's Texture2D constructors tail-call Internal_Create. Its
        // saved caller identifies the viewer's photo buffer or the shared
        // capture helper. Only the blur material uses the latter adjustment.
        struct Frame {uintptr_t parent,caller;};
        Frame texture{},capture{};
        auto fp=reinterpret_cast<const void *>(s.gpr.x29.qword);
        if(ReadProcessMemory(GetCurrentProcess(),fp,&texture,sizeof(texture),nullptr)){
            const bool viewer=texture.caller==GAME_PC(82a1b124); // CharacterViewer.OnSetup
            const bool blur=texture.caller==GAME_PC(83634cb0) &&
                ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void *>(texture.parent),&capture,sizeof(capture),nullptr) &&
                capture.caller==GAME_PC(832573b8);
            if(viewer || blur)s.gpr.x4.dword=rgb8Unorm;
        }
    }
    invoke<uint8_t,P,int32_t,int32_t,int32_t,int32_t,int32_t,P>(s,original);
}
static P managedPath(const std::wstring &value){
    static auto make=reinterpret_cast<P(*)(const wchar_t *,int)>(GetProcAddress(GetModuleHandleW(L"GameAssembly.dll"),"il2cpp_string_new_utf16"));
    return make(value.c_str(),static_cast<int>(value.size()));
}
// Borrow only for the duration of this engine call. Command buffer names
// are inspected repeatedly while rendering, without allocating a copy.
static std::wstring_view managedStringView(P object){
    if(!object)return {};
    static auto dll=GetModuleHandleW(L"GameAssembly.dll");
    static auto length=reinterpret_cast<int(*)(P)>(GetProcAddress(dll,"il2cpp_string_length"));
    static auto chars=reinterpret_cast<const wchar_t *(*)(P)>(GetProcAddress(dll,"il2cpp_string_chars"));
    const int n=length(object);
    return n>0&&n<32768?std::wstring_view(chars(object),n):std::wstring_view();
}
static std::wstring pathText(P object){
    return std::wstring(managedStringView(object));
}
static auto privateClient(){
    if(auto path=_wgetenv(L"REINCOMP_PLAYER_DATA"))return std::filesystem::path(path);
    wchar_t exe[32768]{};
    GetModuleFileNameW(nullptr,exe,32768);
    return std::filesystem::path(exe).parent_path().parent_path()/"checkpoint-client";
}
#include "desktop-bundles.h"
#include "checkpoint-prefs.h"
#include "client-days.h"
#include "render-timing.h"
#include "native-pacing.h"
#include "free-cam-controls.h"
#include "desktop-input.h"
extern "C" __declspec(dllexport) void RealTimeBattleFrame(
        const bunker::battle::Display *display,bunker::battle::Input *input) {
    desktop_input::combat.frame(display,input,GetTickCount64());
}
#include "fsr31-engine.h"
#include "hdr-engine.h"
static void picturebookMousePosition(State &s,void *original){
    // In Global 3.7.1, Input.get_mousePosition passes its own stack buffer to
    // the native getter. Only the spell's homing effect needs event coordinates.
    auto *position=reinterpret_cast<float *>(s.gpr.x0.qword);
    if(s.gpr.x30.qword==GAME_PC(853f652c) && s.gpr.x0.qword==s.gpr.sp.qword && position){
        auto *stack=reinterpret_cast<const uint8_t *>(position);
        uintptr_t caller;
        std::memcpy(&caller,stack+0x28,sizeof(caller));
        if(caller==GAME_PC(82d758d8)){ // TraceInteract.UpdateHomingPosition
            // This frame preserves its caller's X20. OnPointerDown and OnDrag
            // both keep the PointerEventData for this specific finger there.
            uintptr_t handler,event;
            std::memcpy(&handler,stack+0x68,sizeof(handler));
            if(handler==GAME_PC(82d75fdc) || handler==GAME_PC(82d75de0)){
                std::memcpy(&event,stack+0x50,sizeof(event));
                if(event){
                    // PointerEventData.get_position reads two floats at 0xe8.
                    std::memcpy(position,reinterpret_cast<const void *>(event+0xe8),2*sizeof(float));
                    position[2]=0.f;
                    return;
                }
            }
        }
    }
    invoke<void,P>(s,original);
}
static void picturebookSafeArea(State &s,void *original){
    struct Rect {float x,y,width,height;};
    auto area=reinterpret_cast<Rect *>(s.gpr.x0.qword);
    invoke<void,P>(s,original);
    if(!area || !desktop_input::width || !desktop_input::height)return;
    const int width=desktop_input::width(),height=desktop_input::height();
    // Picturebooks draw black pillars outside the mobile 19.5:9 canvas.
    const float margin=(width-height*(19.5f/9.f))*.5f;
    if(margin<=0 || s.gpr.x30.qword!=GAME_PC(84d77fc4))return;
    // Screen.get_safeArea's frame holds its managed caller. Only adjust
    // CalculatorScreen.GetPictureBookSafeArea, which caps width at x=0.
    uintptr_t caller=0;
    if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(s.gpr.x29.qword+sizeof(uintptr_t)),
                          &caller,sizeof(caller),nullptr) || caller!=GAME_PC(82a12aa8))return;
    const float right=std::min(area->x+area->width,width-margin);
    area->x=std::max(area->x,margin);
    area->width=std::max(0.f,right-area->x);
}
struct FlyingMomDelta {
    float seconds;
    uint32_t active;
};
struct FlyingMomDeltaTag;
static constexpr recomp::ThreadLocalRef<FlyingMomDelta,FlyingMomDeltaTag> flyingMomDelta{};
static std::filesystem::path storagePath(const std::wstring &name){
    const std::wstring prefix=L"/data/user/0/bunker/";
    if(name.compare(0,prefix.size(),prefix))return {};
    auto tail=name.substr(prefix.size());
    std::filesystem::path part(tail);
    if(part.has_root_path() || tail.find_first_of(L"\\:")!=tail.npos)return {};
    for(const auto &s:part)if(s=="..")return {};
    return privateClient()/"storage"/part;
}
static void persistentPath(State &s,void *){s.gpr.x0.qword=reinterpret_cast<uintptr_t>(managedPath(L"/data/user/0/bunker/files"));}
static void cachePath(State &s,void *){s.gpr.x0.qword=reinterpret_cast<uintptr_t>(managedPath(L"/data/user/0/bunker/cache"));}
static void packagedPath(State &s,void *){s.gpr.x0.qword=reinterpret_cast<uintptr_t>(managedPath(L"/data/app/bunker/base.apk"));}
static void streamingPath(State &s,void *){s.gpr.x0.qword=reinterpret_cast<uintptr_t>(managedPath(L"jar:file:///data/app/bunker/base.apk!/assets"));}
template<bool bundled,bool async> static void traceMenuAsset(State &s,void *fn){
    static const auto active=reinterpret_cast<bool(*)()>(GetProcAddress(GetModuleHandleW(L"GameAssembly.dll"),"MenuTransitionActive"));
    const bool tracing=active&&active();
    std::wstring path;
    LARGE_INTEGER start{},end{},hz{};
    if(tracing){
        path=pathText(reinterpret_cast<P>(bundled?s.gpr.x1.qword:s.gpr.x0.qword));
        QueryPerformanceCounter(&start);
    }
    if constexpr(bundled)invoke<P,P,P,P>(s,fn);else invoke<P,P,P>(s,fn);
    if(tracing){
        QueryPerformanceCounter(&end);QueryPerformanceFrequency(&hz);
        if(auto log=std::fopen("menu-assets.log","a")){
            std::fprintf(log,"%.4f %.3f %s %s %ls\n",1000.0*start.QuadPart/hz.QuadPart,
                1000.0*(end.QuadPart-start.QuadPart)/hz.QuadPart,bundled?"bundle":"resource",async?"async":"sync",path.c_str());
            std::fclose(log);
        }
    }
}
static void loadBundle(State &s,void *fn){
    auto path=storagePath(pathText(reinterpret_cast<P>(s.gpr.x0.qword)));
    if(!path.empty()&&!s.gpr.x2.qword&&GetEnvironmentVariableW(L"REINCOMP_DESKTOP_BUNDLES",nullptr,0)){
        auto converted=convertBundleFile(path,s.gpr.x1.dword);
        if(auto mod=modBundle(converted); !mod.empty())converted=std::move(mod);
        if(!converted.empty()){path=std::move(converted);s.gpr.x1.qword=0;}
    }
    if(!path.empty())s.gpr.x0.qword=reinterpret_cast<uintptr_t>(managedPath(path.native()));
    invoke<P,P,uint32_t,uint64_t>(s,fn);
}
static void setAssetUrl(State &s,void *fn){
    auto object=reinterpret_cast<P>(s.gpr.x1.qword);
    auto url=pathText(object);
    if(bunker::ports::routeAssetUrl(url,8080+bunker::ports::windowsOffset())){
        s.gpr.x1.qword=reinterpret_cast<uintptr_t>(managedPath(url));
    }
    auto useFile=[&](const std::filesystem::path &path){
        // Unity 2019's Windows file handler opens the URL's path as written: an
        // escape such as %20 or %5B is taken as part of the file name. So the URL
        // carries the path's own characters (a space, [ and ] are not escaped).
        // UrlCreateFromPathW escaped them, and a folder named "Re[in]carnation"
        // left the game waiting for its first file.
        auto text=path.generic_wstring();
        std::wstring fileUrl=text.compare(0,2,L"//")==0?L"file:"+text:L"file:///"+text;
        s.gpr.x1.qword=reinterpret_cast<uintptr_t>(managedPath(fileUrl));
    };
    auto jar=url.find(L"jar:file:");
    if(jar!=url.npos){
        auto end=url.find_first_of(L"?#",jar);
        auto marker=url.find(L"!/assets/",jar);
        if(marker!=url.npos && (end==url.npos || end>marker+9)){
            auto name=url.substr(marker+9,end==url.npos?url.npos:end-marker-9);
            std::filesystem::path relative(name);
            bool safe=!relative.empty()&&!relative.has_root_path()&&name.find_first_of(L"\\:")==name.npos;
            for(const auto &part:relative)if(part==".."||part==".")safe=false;
            if(safe){
                auto path=privateClient()/"apk-assets"/relative;
                bool found=std::filesystem::is_regular_file(path);
                if(auto log=std::fopen("asset-routing.log","a")){
                    std::fprintf(log,"APK asset %ls found=%d\n",name.c_str(),found);
                    std::fclose(log);
                }
                if(found)useFile(path);
            }
        }else if(auto log=std::fopen("asset-routing.log","a")){
            auto local=url.substr(jar,(std::min)(size_t(200),end==url.npos?url.npos:end-jar));
            std::fprintf(log,"Unmapped Android URL %.200ls\n",local.c_str());std::fclose(log);
        }
    }else if(url.compare(0,7,L"file://")==0){
        auto mapped=storagePath(url.substr(7));
        if(!mapped.empty())useFile(mapped);
    }
    invoke<int32_t,P,P>(s,fn);
}
}
extern "C" __declspec(dllexport) void AfterRenderPipeline(){render_pacing::afterPipeline();}
extern "C" __declspec(dllexport) void AdvanceDesktopInput(){desktop_input::advance();}
extern "C" __declspec(dllexport) bool ConsumeDesktopSkip(){
    const bool pressed=desktop_input::skipRequested;
    desktop_input::skipRequested=false;
    return pressed;
}
extern "C" __declspec(dllexport) bool ConsumeDesktopAutoRun(){
    return std::exchange(desktop_input::autoRunRequested,false);
}
extern "C" __declspec(dllexport) void DesktopGamepadsChanged(){desktop_gamepad::devicesChanged.store(true);}
extern "C" __declspec(dllexport) void ShutdownDesktopGamepads(){desktop_gamepad::shutdown();}
extern "C" __declspec(dllexport) void StartOctoLoginPrewarm(bool titleTapped){
    if(!GetEnvironmentVariableW(L"REINCOMP_DESKTOP_BUNDLES",nullptr,0))return;
    try { octo_login_prewarm::begin(privateClient(),titleTapped); }
    catch(const std::exception &){ /* Disk hints are optional. */ }
}
extern "C" __declspec(dllexport) void FinishOctoLoginPrewarm(){
    try { octo_login_prewarm::finish(); }
    catch(const std::exception &){ /* The next login can use the previous hints. */ }
}
extern "C" __declspec(dllexport) void FlushCheckpointPreferences(){
    std::lock_guard guard(checkpoint_prefs::mutex);
    if (!checkpoint_prefs::dirty) return;
    try {
        checkpoint_prefs::saveLocked();
    } catch (const std::exception &error) {
        std::fprintf(stderr,"Could not flush checkpoint preferences on shutdown: %s\n",error.what());
    }
}
extern "C" __declspec(dllexport) bool DesktopTouchActive(){
    using namespace desktop_input;
    return realCount || pointer.visible || movement.visible || padPointer.visible || flying;
}
extern "C" __declspec(dllexport) bool FlyingMomTapBegan(){
    using namespace desktop_input;
    advance();
    for(const auto *contact:{&pointer,&padPointer})
        if(contact->visible && contact->touch.phase==bunker::desktop_touch::Began)return true;
    for(const auto &finger:fingers){
        if(finger.phase==bunker::desktop_touch::Began)return true;
    }
    return false;
}
extern "C" __declspec(dllexport) void FlyingMomSetDelta(float seconds){
    flyingMomDelta=FlyingMomDelta{seconds,seconds>=0.f};
}
extern "C" __declspec(dllexport) void DesktopKeyPress(unsigned vk){desktop_input::keyPress(vk);}
extern "C" __declspec(dllexport) void DesktopMouseEdge(bool down,float x,float y){desktop_input::mouseEdge(down,x,y);}
extern "C" __declspec(dllexport) void DesktopMouseDrag(float x,float y){desktop_input::mouseDrag(x,y);}
extern "C" __declspec(dllexport) void DesktopMouseWheel(float x,float y,int delta){desktop_input::mouseWheel(x,y,delta);}
extern "C" __declspec(dllexport) void DesktopPageEscape(){desktop_input::pageEscape();}
extern "C" __declspec(dllexport) void CompareMenuPointer(bool sparse,uint64_t *counts){
    counts[0]=desktop_input::mouseChecks;counts[1]=desktop_input::idleChecks;
    desktop_input::mouseChecks=desktop_input::idleChecks=0;
    desktop_input::sparseMouse=sparse;
}
static Call bindEngineCall(const char *key,void *fn) {
    auto it=std::lower_bound(std::begin(methods),std::end(methods),key,[](const Method &m,const char *name){return std::strcmp(m.name,name)<0;});
    auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(L"UnityPlayer.dll"));
    if(it==std::end(methods)||std::strcmp(key,it->name)||it->rva!=reinterpret_cast<uintptr_t>(fn)-base)return nullptr;
    if(GetEnvironmentVariableW(L"REINCOMP_NATIVE_CHECKPOINT",nullptr,0)){
        // Confirm each binding still calls the expected native accessor.
        if(!std::strcmp(key,"UnityEngine.CanvasRenderer::get_hasMoved") &&
           !std::memcmp(static_cast<const char *>(fn)+0x8b,"\xe8\x90\x6a\xee\xff",5))
            return canvasRendererHasMoved;
        if(!std::strcmp(key,"UnityEngine.CanvasRenderer::set_clippingSoftness_Injected") &&
           !std::memcmp(static_cast<const char *>(fn)+0xa6,"\xe8\x45\x7f\xee\xff",5))
            return setCanvasRendererClippingSoftness;
        if(!std::strcmp(key,"UnityEngine.RectTransform::get_rect_Injected") &&
           !std::memcmp(static_cast<const char *>(fn)+0x8c,"\xe8\xcf\xab\xe9\xff",5))
            return rectTransformRect;
        if(!std::strcmp(key,"UnityEngine.RectTransformUtility::PointInRectangle_Injected") &&
           !std::memcmp(static_cast<const char *>(fn)+0xf0,"\xe8\xbb\xc9\xed\xff",5))
            return pointInRectangle;
        if(!std::strcmp(key,"UnityEngine.Transform::get_position_Injected") &&
           !std::memcmp(static_cast<const char *>(fn)+0x91,"\xe8\x2a\xce\x45\x00",5))
            return getTransform<0x9919e0, 0xdee8a0, 3>;
        if(!std::strcmp(key,"UnityEngine.Transform::get_rotation_Injected") &&
           !std::memcmp(static_cast<const char *>(fn)+0x91,"\xe8\x7a\xce\x45\x00",5))
            return getTransform<0x991ad0, 0xdee9e0, 4>;
        if(!std::strcmp(key,"UnityEngine.Transform::get_localPosition_Injected") &&
           !std::memcmp(static_cast<const char *>(fn)+0x91,"\xe8\x5a\xcf\x45\x00",5))
            return getTransform<0x991500, 0xdee4f0, 3>;
        if(!std::strcmp(key,"UnityEngine.Transform::get_localRotation_Injected") &&
           !std::memcmp(static_cast<const char *>(fn)+0x91,"\xe8\xea\xce\x45\x00",5))
            return getTransform<0x9915f0, 0xdee570, 4>;
        if(!std::strcmp(key,"UnityEngine.Transform::get_localScale_Injected") &&
           !std::memcmp(static_cast<const char *>(fn)+0x91,"\xe8\x6a\xce\x45\x00",5))
            return getTransform<0x9916e0, 0xdee5e0, 3>;
        if(!std::strcmp(key,"UnityEngine.Transform::get_localToWorldMatrix_Injected") &&
           !std::memcmp(static_cast<const char *>(fn)+0xab,"\xe8\xe0\xcd\x45\x00",5))
            return getTransform<0x9917d0, 0xdee660, 16>;
        if(!std::strcmp(key,"UnityEngine.Transform::get_worldToLocalMatrix_Injected") &&
           !std::memcmp(static_cast<const char *>(fn)+0xab,"\xe8\xd0\xd0\x45\x00",5))
            return getTransform<0x991bc0, 0xdeed40, 16>;
        if(!std::strcmp(key,"UnityEngine.Transform::InverseTransformPoint_Injected") &&
           !std::memcmp(static_cast<const char *>(fn)+0x9b,"\xe8\x90\xeb\x45\x00",5))
            return transformVector<0x9906d0, 0xdef300>;
        if(!std::strcmp(key,"UnityEngine.Transform::TransformPoint_Injected") &&
           !std::memcmp(static_cast<const char *>(fn)+0x9b,"\xe8\x90\x08\x46\x00",5))
            return transformVector<0x991300, 0xdf1c30>;
        if(!std::strcmp(key,"UnityEngine.Transform::InverseTransformDirection_Injected") &&
           !std::memcmp(static_cast<const char *>(fn)+0x9b,"\xe8\xf0\xeb\x45\x00",5))
            return transformVector<0x9905d0, 0xdef260>;
        if(!std::strcmp(key,"UnityEngine.Component::GetComponentsForListInternal"))return getComponentsForList;
        if(!std::strcmp(key,"UnityEngine.Rendering.CommandBuffer::SetGlobalVector_Injected") ||
           !std::strcmp(key,"UnityEngine.MaterialPropertyBlock::SetVectorImpl_Injected")){
            static const auto state=[]{
                auto get=reinterpret_cast<const scene_shadows::ShaderState *(*)()>(
                    GetProcAddress(GetModuleHandleW(L"GameAssembly.dll"),"DesktopSceneShadows"));
                return get?get():nullptr;
            }();
            if(state){
                if(!std::strcmp(key,"UnityEngine.Rendering.CommandBuffer::SetGlobalVector_Injected"))return [](State &s,void *fn){
                    state->setVector<true>(fn,reinterpret_cast<P>(s.gpr.x0.qword),int(s.gpr.x1.qword),reinterpret_cast<P>(s.gpr.x2.qword));
                };
                return [](State &s,void *fn){
                    state->setVector<false>(fn,reinterpret_cast<P>(s.gpr.x0.qword),int(s.gpr.x1.qword),reinterpret_cast<P>(s.gpr.x2.qword));
                };
            }
        }
        if(auto callback=hdr_engine::bind(key,fsr_engine::bind(key)))return callback;
        if(!std::strcmp(key,"UnityEngine.Texture2D::Internal_CreateImpl"))return createTexture2D;
        // The game's two RenderManager.SetResolution calls always request
        // mobile fullscreen. Windows owns the surface during interactive play.
        if(!std::strcmp(key,"UnityEngine.Screen::SetResolution") &&
           GetEnvironmentVariableW(L"REINCOMP_INTERACTIVE_WINDOW",nullptr,0))return [](State &,void *){};
        if(auto callback=desktop_input::bind(key,fn))return callback;
        if(!std::strcmp(key,"UnityEngine.Input::get_mousePosition_Injected"))return picturebookMousePosition;
        if(!std::strcmp(key,"UnityEngine.Screen::get_safeArea_Injected"))return picturebookSafeArea;
        if(!std::strcmp(key,"UnityEngine.Playables.PlayableDirector::get_time"))return [](State &s,void *original){
            // PicturebookTimelinePlayer.ObserveTimelineStop can resume after scene
            // unload. It holds the duration in d9 and compares it to the time in d0.
            // Report the end of the timeline so its normal stopped callback runs.
            if(s.gpr.x30.qword==GAME_PC(82ca1140) && !nativeUnityObjectAlive(reinterpret_cast<P>(s.gpr.x0.qword))){
                std::memcpy(&s.simd.v[0],&s.simd.v[9],sizeof(double));
                return;
            }
            invoke<double,P>(s,original);
        };
        if(!std::strcmp(key,"UnityEngine.Transform::set_localScale_Injected"))return [](State &s,void *original){
            // SkillIcon.LoadSprite can finish after its quest dialog closes.
            // The Transform setter's saved caller identifies that continuation.
            if(s.gpr.x30.qword==GAME_PC(84d80734) && !nativeUnityObjectAlive(reinterpret_cast<P>(s.gpr.x0.qword))){
                uintptr_t caller=0;
                auto savedCaller=reinterpret_cast<const void *>(s.gpr.x29.qword+sizeof(uintptr_t));
                if(ReadProcessMemory(GetCurrentProcess(),savedCaller,&caller,sizeof(caller),nullptr) &&
                   caller==GAME_PC(82e2b94c))return;
            }
            invoke<void,P,P>(s,original);
        };
        if(!std::strcmp(key,"UnityEngine.Behaviour::get_enabled"))return [](State &s,void *original){
            // StateConductor.Transition can be queued when a picturebook unloads.
            // Its disabled path returns false without starting the next state.
            auto conductor=reinterpret_cast<P>(s.gpr.x0.qword);
            if(s.gpr.x30.qword==GAME_PC(83a06208) && conductor && !nativeUnityObjectAlive(conductor)){
                s.gpr.x0.qword=0;
                return;
            }
            invoke<uint8_t,P>(s,original);
        };
        if(!std::strcmp(key,"UnityEngine.Behaviour::set_enabled"))return [](State &s,void *original){
            const auto caller=s.gpr.x30.qword;
            // These UI callbacks can resume after Unity destroys their view.
            const bool cancelTutorial=caller==GAME_PC(82892fd4) || caller==GAME_PC(82892fe8);
#ifdef REINCOMP_JP
            constexpr bool updateRoulette=false;
#else
            const bool updateRoulette=caller==0x82cf8d78 || caller==0x82cf8dd8;
#endif
            const bool finishSkillIcon=caller==GAME_PC(82e2ba10);
            // ShopMissionPassContent.LoadImageAsync enables its image after
            // the icon load completes, even if the shop has replaced the view.
            const bool finishPassImage=caller==GAME_PC(832d6850);
            if((cancelTutorial || updateRoulette || finishSkillIcon || finishPassImage) &&
               !nativeUnityObjectAlive(reinterpret_cast<P>(s.gpr.x0.qword)))return;
            invoke<void,P,uint8_t>(s,original);
        };
        if(!std::strcmp(key,"UnityEngine.Behaviour::get_isActiveAndEnabled"))return [](State &s,void *original){
            // Late sprite assignments call Graphic.SetAllDirty. A destroyed
            // Graphic has no layout, vertices or material to rebuild.
            const auto caller=s.gpr.x30.qword;
            if((caller==GAME_PC(83d31d8c) || caller==GAME_PC(83d31e94) || caller==GAME_PC(83d31f30)) &&
               s.gpr.x0.qword && !nativeUnityObjectAlive(reinterpret_cast<P>(s.gpr.x0.qword))){
                s.gpr.x0.qword=0;
                return;
            }
            invoke<uint8_t,P>(s,original);
        };
        if(!std::strcmp(key,"UnityEngine.Time::get_deltaTime"))return [](State &s,void *original){
            const auto delta=flyingMomDelta.get();
            if(delta.active)std::memcpy(&s.simd.v[0],&delta.seconds,sizeof(delta.seconds));
            else invoke<float>(s,original);
        };
        if(std::getenv("REINCOMP_TRACE_MENU_ASSETS")){
            if(!std::strcmp(key,"UnityEngine.Resources::Load"))return traceMenuAsset<false,false>;
            if(!std::strcmp(key,"UnityEngine.Resources::LoadAsyncInternal"))return traceMenuAsset<false,true>;
            if(!std::strcmp(key,"UnityEngine.AssetBundle::LoadAsset_Internal"))return traceMenuAsset<true,false>;
            if(!std::strcmp(key,"UnityEngine.AssetBundle::LoadAssetAsync_Internal"))return traceMenuAsset<true,true>;
        }
        if(render_pacing::rate || GetEnvironmentVariableW(L"REINCOMP_NATIVE_RENDER_TIMING",nullptr,0))
            if(auto callback=render_timing::bind(key,fn))return callback;
        static const bool resetClientDays = std::filesystem::is_regular_file(client_days::marker());
        if(resetClientDays && std::string_view(key).find("UnityEngine.PlayerPrefs::")==0)
            return client_days::beforePreference;
        if(GetEnvironmentVariableW(L"REINCOMP_CHECKPOINT_PREFS",nullptr,0))
            if(auto callback=checkpoint_prefs::bind(key))return callback;
        if(GetEnvironmentVariableW(L"REINCOMP_DESKTOP_BUNDLES",nullptr,0)){
            if(!std::strcmp(key,"UnityEngine.AssetBundle::LoadFromStreamAsyncInternal"))return loadDesktopStream<true>;
            if(!std::strcmp(key,"UnityEngine.AssetBundle::LoadFromStreamInternal"))return loadDesktopStream<false>;
        }
        if(!std::strcmp(key,"UnityEngine.Networking.UnityWebRequest::SetUrl"))return setAssetUrl;
        if(!std::strcmp(key,"UnityEngine.Application::get_platform"))return [](State &s,void *original){
            // The APK's UniWebViewInterface constructor selects its Java bridge
            // here. That bridge is provided by webview-jni.h on Windows.
            if(s.gpr.x30.qword==GAME_PC(8371a1ec)){s.gpr.x0.qword=11;return;}
            invoke<int32_t>(s,original);
        };
        if(!std::strcmp(key,"UnityEngine.Application::get_persistentDataPath"))return persistentPath;
        if(!std::strcmp(key,"UnityEngine.Application::get_temporaryCachePath"))return cachePath;
        if(!std::strcmp(key,"UnityEngine.Application::get_dataPath"))return packagedPath;
        if(!std::strcmp(key,"UnityEngine.Application::get_streamingAssetsPath"))return streamingPath;
        if(!std::strcmp(key,"UnityEngine.AssetBundle::LoadFromFile_Internal")||
           !std::strcmp(key,"UnityEngine.AssetBundle::LoadFromFileAsync_Internal"))return loadBundle;
    }
    return it->call;
}

// REINCOMP_COUNT_ENGINE_CALLS: count each engine call the game makes, by name,
// and write the busiest to engine-call-counts.log every two seconds, to find
// what a slow screen asks Unity for every frame. Each bound call gets its own
// counting stub (a slot), so a call never has to be looked up.
namespace engine_call_counts {
constexpr size_t kSlots=4096;
struct Entry { const char *name; Call call; std::atomic<uint64_t> count; };
static Entry entries[kSlots];
static std::atomic<size_t> used{0};
static void dump() {
    static FILE *log=std::fopen("engine-call-counts.log","w");
    if (!log) return;
    std::vector<std::pair<uint64_t,const char *>> top;
    const size_t n=std::min(used.load(),kSlots);
    for (size_t i=0;i<n;++i) if (auto c=entries[i].count.exchange(0)) top.push_back({c,entries[i].name});
    std::sort(top.rbegin(),top.rend());
    SYSTEMTIME t; GetSystemTime(&t);
    std::fprintf(log,"%02u:%02u:%02u.%03uZ",t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
    for (size_t i=0;i<top.size() && i<25;++i) std::fprintf(log," %llu %s;",(unsigned long long)top[i].first,top[i].second);
    std::fputc('\n',log);
    std::fflush(log);
}
static std::atomic<ULONGLONG> dumped{0};
static std::mutex dumping;
static void tick() {
    const auto now=GetTickCount64(), last=dumped.load(std::memory_order_relaxed);
    if (now-last<2000 || !dumping.try_lock()) return;
    if (dumped.load()==last) { if (last) dump(); dumped=now; }
    dumping.unlock();
}
template<size_t I> static void counted(State &s,void *fn) {
    entries[I].count.fetch_add(1,std::memory_order_relaxed);
    tick();
    entries[I].call(s,fn);
}
template<size_t... I> static constexpr std::array<Call,sizeof...(I)> stubs(std::index_sequence<I...>) { return {counted<I>...}; }
static const auto table=stubs(std::make_index_sequence<kSlots>{});
}

extern "C" __declspec(dllexport) Call BindEngineCall(const char *key,void *fn) {
    Call call=bindEngineCall(key,fn);
    static const bool counting=std::getenv("REINCOMP_COUNT_ENGINE_CALLS")!=nullptr;
    if (!counting || !call) return call;
    const size_t slot=engine_call_counts::used.fetch_add(1);
    if (slot>=engine_call_counts::kSlots) return call;
    engine_call_counts::entries[slot].name=_strdup(key);
    engine_call_counts::entries[slot].call=call;
    return engine_call_counts::table[slot];
}
