// The game's Win32 window owns its title, icons and Bunker's WebView2 pane.
#include <commctrl.h>
#include <filesystem>
#include <memory>
#include "../../host/bunker_view.h"
#include "../../host/web_controller.h"
#include "game-pages.h"
#include "window-size.h"
#include "hdr-output.h"
#include "scene-shadows.h"
#include "mouse-cursor.h"

namespace player_window {
static mouse_cursor::Pointer pointer;
static std::unique_ptr<bunker::windows::BunkerView> bunker;
static std::atomic<HWND> attached;
static std::atomic<HHOOK> setupHook;
static std::atomic<uint32_t> pendingResolution;
static uint32_t packShadows(scene_shadows::Settings s) {
    return (uint32_t(s.map)<<16) | (uint32_t(s.strength)<<8) | s.detail;
}
static std::atomic<uint32_t> &shadowOptions() {
    static std::atomic<uint32_t> options{[] {
        scene_shadows::Settings s;
        const char *value=std::getenv("REINCOMP_SCENE_SHADOWS");
        if (!value || std::sscanf(value,"%d,%d,%d",&s.map,&s.strength,&s.detail)!=3 || !s.valid()) s={};
        return packShadows(s);
    }()};
    return options;
}
static scene_shadows::Settings shadows() {
    auto word=shadowOptions().load(std::memory_order_relaxed);
    return {int(word>>16),int(word>>8 & 255),int(word & 255)};
}
using window_size::Mode;
static window_size::Fullscreen fullscreen;
static HWND launcherWindow(){
    static HWND window=[]{
        const auto *handle=_wgetenv(L"REINCOMP_WINDOW_PARENT");
        return handle?reinterpret_cast<HWND>(_wcstoui64(handle,nullptr,10)):nullptr;
    }();
    return window;
}

static bool setMode(HWND window,Mode mode,LPARAM size=0){
    if(mode!=Mode::Windowed && fullscreen.mode==Mode::Windowed){
        if(const auto *data=_wgetenv(L"REINCOMP_PLAYER_DATA"))window_size::save(window,data);
    }
    return fullscreen.set(window,mode,size);
}

static LRESULT CALLBACK events(HWND window,UINT message,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR){
    if (message==WM_APP+0x375) {
        scene_shadows::Settings s{int(LOWORD(w)),int(LOWORD(l)),int(HIWORD(l))};
        if (w>UINT16_MAX || uint64_t(l)>UINT32_MAX || !s.valid()) return 0;
        shadowOptions().store(packShadows(s),std::memory_order_relaxed);
        return 1;
    }
    if(message==WM_APP+0x374){
        // Matches displaySettings.hdrMessage in the 64-bit Windows launcher.
        const uint64_t levels=w, colors=l;
        return hdr::updateLevels({LOWORD(levels),HIWORD(levels),LOWORD(levels>>32),HIWORD(levels>>32),
                                  LOWORD(colors)-180,HIWORD(colors)-100,LOWORD(colors>>32),HIWORD(colors>>32)});
    }
    if(message==WM_APP+0x373 && w<=UINT32_MAX && GetEnvironmentVariableW(L"REINCOMP_HDR",nullptr,0))
        return hdr::updateLevels({LOWORD(w),HIWORD(l),LOWORD(l),HIWORD(w) ? HIWORD(w) : 100});
    if(message==WM_KEYDOWN && w==VK_F9 && !(l&(LPARAM(1)<<30)) &&
       GetEnvironmentVariableW(L"REINCOMP_HDR",nullptr,0)){
        hdr::toggle();
        return 0;
    }
    if(message==WM_WINDOWPOSCHANGING && fullscreen.mode!=Mode::Windowed){
        const auto result=DefSubclassProc(window,message,w,l);
        fullscreen.constrain(window,*reinterpret_cast<WINDOWPOS *>(l));
        return result;
    }
    if(message==WM_SETCURSOR && reinterpret_cast<HWND>(w)==window && LOWORD(l)==HTCLIENT){
        // Leave link, text and resize cursors to WebView2 and the frame.
        if(auto cursor=pointer.get(window)){SetCursor(cursor);return TRUE;}
    }
    if ((message==WM_EXITSIZEMOVE || message==WM_CLOSE) && fullscreen.mode==Mode::Windowed && !launcherWindow()){
        if (const auto *data=_wgetenv(L"REINCOMP_PLAYER_DATA")) window_size::save(window,data);
    }
    if(message==WM_APP+0x370){
        RECT client{};
        if(auto parent=launcherWindow(); parent && GetParent(window)==parent &&
           GetClientRect(parent,&client) && client.right>0 && client.bottom>0){
            SetWindowPos(window,nullptr,0,0,client.right,client.bottom,SWP_NOZORDER|SWP_NOACTIVATE);
            pendingResolution.store((uint32_t(client.right)<<16)|uint32_t(client.bottom),std::memory_order_release);
        }
        return 0;
    }
    if(message==WM_APP+0x36f){
        // Activation can reach the launcher while Unity is loading. Transfer
        // focus on Unity's thread only if the launcher still owns focus.
        auto parent=GetParent(window);
        auto focused=GetFocus();
        if(parent && GetForegroundWindow()==GetAncestor(window,GA_ROOT) && (!focused || focused==parent))
            SetFocus(window);
        return 0;
    }
    if ((message==WM_SYSKEYDOWN || message==WM_SYSKEYUP) && w==VK_RETURN && (l&(LPARAM(1)<<29))){
        if(message==WM_SYSKEYDOWN && !(l&(LPARAM(1)<<30))){
            if(auto parent=launcherWindow())PostMessageW(parent,WM_APP+104,0,0);
            else setMode(window,fullscreen.toggle(),fullscreen.exclusiveSize);
        }
        return 0;
    }
    if(message==WM_APP+0x36e && w){
        if(w==0 || w>65535 || l<=0 || l>65535)return 0;
        pendingResolution.store((uint32_t(w)<<16)|uint32_t(l),std::memory_order_release);
        return 1;
    }
    if(message==window_size::applyDisplay){
        const auto mode=Mode(w&~WPARAM(2));
        if(w>6 || (mode!=Mode::Windowed && mode!=Mode::Borderless && mode!=Mode::Exclusive))return 0;
        if((w&2) && !(mode==Mode::Exclusive && !l) && (!HIWORD(l) || !LOWORD(l)))return 0;
        if(auto parent=launcherWindow()){
            if(!PostMessageW(parent,message,w,l))return 0;
            // A borderless host always fills the monitor; the child can still
            // accept a new render resolution when the user explicitly selects one.
            if(w==3)pendingResolution.store(uint32_t(l));
        }else{
            if(!setMode(window,mode,mode==Mode::Exclusive?l:0))return -1;
            if((w&2) && mode==Mode::Windowed)window_size::resizeClient(window,HIWORD(l),LOWORD(l));
        }
        return 1;
    }
    if(message==WM_DEVICECHANGE || message==WM_INPUT_DEVICE_CHANGE){
        if(auto changed=reinterpret_cast<void(*)()>(GetProcAddress(GetModuleHandleW(L"EngineCalls.dll"),"DesktopGamepadsChanged")))changed();
    }
    if(message==bunker::web_controller::PageEscape){
        static auto escape=reinterpret_cast<void(*)()>(GetProcAddress(GetModuleHandleW(L"EngineCalls.dll"),"DesktopPageEscape"));
        if(escape)escape();
        return 0;
    }
    if(message==game_pages::dispatch){game_pages::consume(window,bunker&&bunker->IsVisible());return 0;}
    if(message==WM_APP+0x36d){
        game_pages::overlay(w!=0);
        if(auto parent=launcherWindow())PostMessageW(parent,window_size::coverDisplay,w,0);
        else {fullscreen.covered=w!=0;PostMessageW(window,window_size::refreshDisplay,0,0);}
        return 0;
    }
    if(message==WM_ACTIVATE && fullscreen.mode==Mode::Exclusive)
        PostMessageW(window,window_size::refreshDisplay,LOWORD(w)==WA_INACTIVE,0);
    if(message==window_size::refreshDisplay){fullscreen.present(window,!w && GetForegroundWindow()==window);return 0;}
    if(message==WM_SIZE && std::getenv("REINCOMP_HDR")) hdr::prepareSurface(window);
    if(message==WM_SIZE || message==WM_ACTIVATE || (message>=bunker::web_controller::Press && message<=bunker::web_controller::Back)){
        for(auto &[name,page]:game_pages::pages)if(page.view->Message(window,message,w,l))return 0;
    }
    bool handled=bunker && bunker->Message(window,message,w,l);
    if(!handled && message==WM_KEYDOWN && !(l&(LPARAM(1)<<30)) &&
       !(bunker && bunker->IsVisible()) && GetFocus()==window &&
       !(w=='B' && GetKeyState(VK_CONTROL)<0)){
        static auto press=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(GetModuleHandleW(L"EngineCalls.dll"),"DesktopKeyPress"));
        if(press)press(unsigned(w));
    }
    if(!handled && message==WM_MOUSEWHEEL && !(bunker && bunker->IsVisible())){
        static auto wheel=reinterpret_cast<void(*)(float,float,int)>(GetProcAddress(GetModuleHandleW(L"EngineCalls.dll"),"DesktopMouseWheel"));
        // Unlike the button messages, wheel coordinates are signed screen pixels.
        POINT point{short(LOWORD(l)),short(HIWORD(l))};
        RECT bounds{};
        uint32_t dashboard=0;
        using bunker::windows::BunkerView;
        if(wheel && ScreenToClient(window,&point) && GetClientRect(window,&bounds) && PtInRect(&bounds,point) &&
           !(BunkerView::HasControllerArea() && (BunkerView::ControllerTarget(window,point.x,point.y,&dashboard) || dashboard))){
            wheel(float(point.x)/bounds.right,float(bounds.bottom-1-point.y)/bounds.bottom,GET_WHEEL_DELTA_WPARAM(w));
            return 0;
        }
    }
    const bool drag=message==WM_MOUSEMOVE && (w&MK_LBUTTON);
    if(!handled && (message==WM_LBUTTONDOWN || message==WM_LBUTTONDBLCLK || message==WM_LBUTTONUP || drag) &&
       !(bunker && bunker->IsVisible())){
        static auto edge=reinterpret_cast<void(*)(bool,float,float)>(GetProcAddress(GetModuleHandleW(L"EngineCalls.dll"),"DesktopMouseEdge"));
        static auto move=reinterpret_cast<void(*)(float,float)>(GetProcAddress(GetModuleHandleW(L"EngineCalls.dll"),"DesktopMouseDrag"));
        RECT bounds{};
        if(edge && GetClientRect(window,&bounds) && bounds.right>0 && bounds.bottom>0){
            const auto x=static_cast<short>(LOWORD(l)),y=static_cast<short>(HIWORD(l));
            const float px=float(x)/bounds.right,py=float(bounds.bottom-1-y)/bounds.bottom;
            if(drag){if(move)move(px,py);}
            else edge(message!=WM_LBUTTONUP,px,py);
        }
    }
    if(message==WM_NCDESTROY){
        pointer.reset(LoadCursor(nullptr,IDC_ARROW));
        fullscreen.release();
        RemoveWindowSubclass(window,events,id);
        game_pages::pages.clear();
        bunker.reset();
        attached=nullptr;
        fullscreen={};
    }
    const auto result=handled?0:DefSubclassProc(window,message,w,l);
    if(message==WM_MOUSEMOVE && !handled && !(bunker && bunker->IsVisible()))
        pointer.afterMove(window,l);
    return result;
}
static void attach(HWND window){
    if(!SetWindowSubclass(window,events,1,0))return;
    if (launcherWindow())
        PostMessageW(window,WM_APP+0x370,0,0);
    else {
        if (_wgetenv(L"REINCOMP_WINDOW_MAXIMIZED"))
            PostMessageW(window,WM_SYSCOMMAND,SC_MAXIMIZE,0);
        if (_wgetenv(L"REINCOMP_NATIVE_FULLSCREEN"))
            PostMessageW(window,window_size::applyDisplay,1,0);
    }
    if(const auto *size=_wgetenv(L"REINCOMP_EXCLUSIVE_SIZE")){
        int width=0,height=0;
        if(!wcscmp(size,L"native") || swscanf(size,L"%dx%d",&width,&height)==2)
            PostMessageW(window,window_size::applyDisplay,UINT(Mode::Exclusive),MAKELPARAM(height,width));
    }
    attached=window;
    if(std::getenv("REINCOMP_HDR")) hdr::prepareSurface(window);
    SetWindowTextW(window,L"Nier Reincarnation");
    for(int small:{0,1}){
        auto icon=LoadImageW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(101),IMAGE_ICON,
                             GetSystemMetrics(small?SM_CXSMICON:SM_CXICON),GetSystemMetrics(small?SM_CYSMICON:SM_CYICON),LR_SHARED);
        if(icon)SendMessageW(window,WM_SETICON,small?ICON_SMALL:ICON_BIG,reinterpret_cast<LPARAM>(icon));
    }
    if(const auto *path=_wgetenv(L"REINCOMP_INSTALL_ROOT")){
        std::filesystem::path root(path);
        bunker=std::make_unique<bunker::windows::BunkerView>((root/"pods/WebView2Loader.dll").wstring(),
                (root/"data/bunker-view.json").wstring(),(root/"data/webview").wstring());
        bunker->LauncherTheme((root/"data/launcher.json").wstring());
        PostMessageW(window,game_pages::dispatch,0,0);
    }
}
static bool isPlayer(HWND window){
    wchar_t name[64]{};
    return GetClassNameW(window,name,64) && !wcscmp(name,L"UnityWndClass") && !GetWindow(window,GW_OWNER);
}
static LRESULT CALLBACK onWindowThread(int code,WPARAM w,LPARAM l){
    if(code==HC_ACTION){
        auto window=reinterpret_cast<CWPSTRUCT *>(l)->hwnd;
        if(isPlayer(window)){
            UnhookWindowsHookEx(setupHook);
            setupHook=nullptr;
            attach(window);
        }
    }
    return CallNextHookEx(nullptr,code,w,l);
}
static void install(){
    // The main Unity window can live on a different thread in the player.
    // Install its subclass on the owning message thread.
    static ULONGLONG next=0;
    if(GetTickCount64()<next)return;
    next=GetTickCount64()+1000;
    if(attached || setupHook)return;
    auto find=[](HWND window,LPARAM)->BOOL{
        DWORD pid=0;
        auto thread=GetWindowThreadProcessId(window,&pid);
        if(pid!=GetCurrentProcessId() || !isPlayer(window))return TRUE;
        if(thread==GetCurrentThreadId())attach(window);
        else{
            setupHook=SetWindowsHookExW(WH_CALLWNDPROC,onWindowThread,nullptr,thread);
            if(setupHook)PostMessageW(window,WM_NULL,0,0);
        }
        return FALSE;
    };
    if(const auto *value=_wgetenv(L"REINCOMP_WINDOW_PARENT")){
        auto parent=reinterpret_cast<HWND>(_wcstoui64(value,nullptr,10));
        if(parent && IsWindow(parent))EnumChildWindows(parent,find,0);
    }
    if(!attached && !setupHook)EnumWindows(find,0);
}
}
extern "C" __declspec(dllexport) void EnqueueGamePage(bunker::windows::GamePageAction action,const wchar_t *id,
        const wchar_t *value,int x,int y,int w,int h,const wchar_t *extra){
    if(!id||!*id)return;
    {std::lock_guard lock(game_pages::mutex);
     game_pages::commands.push_back({action,id,value?value:L"",x,y,w,h,game_pages::screenW,game_pages::screenH,extra?extra:L""});}
    if(auto window=player_window::attached.load())PostMessageW(window,game_pages::dispatch,0,0);
}
extern "C" __declspec(dllexport) int QueryGamePage(const wchar_t *id,int query,wchar_t *out,int capacity){
    if(query==0)return game_pages::screenW;
    if(query==1)return game_pages::screenH;
    std::lock_guard lock(game_pages::mutex);
    auto it=game_pages::status.find(id?id:L"");if(it==game_pages::status.end())return 0;
    if(query==2)return it->second.back;
    if(query==3)return it->second.forward;
    const auto &value=it->second.url;
    if(out&&capacity>int(value.size()))std::copy(value.c_str(),value.c_str()+value.size()+1,out);
    return static_cast<int>(value.size());
}
// Background gamepad input must use our Unity client, never another app's
// foreground window. Leave web views alone so they cannot take focus.
extern "C" __declspec(dllexport) HWND DesktopPadWindow(){
    return bunker::windows::BunkerView::HasControllerArea() ? nullptr : player_window::attached.load();
}
extern "C" __declspec(dllexport) uint32_t DesktopWebTargetAt(HWND window,POINT at,uint32_t *dashboard){
    *dashboard=0;
    if(!bunker::windows::BunkerView::HasControllerArea())return 0;
    return bunker::windows::BunkerView::ControllerTarget(window,at.x,at.y,dashboard);
}
extern "C" __declspec(dllexport) uint32_t DesktopWebTarget(HWND window,POINT *at,uint32_t *dashboard){
    using bunker::windows::BunkerView;
    *dashboard=0;
    if(!BunkerView::HasControllerArea())return 0;
    if(!GetCursorPos(at)||!ScreenToClient(window,at))return 0;
    return BunkerView::ControllerTarget(window,at->x,at->y,dashboard);
}
