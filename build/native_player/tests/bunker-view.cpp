// With no arguments the test needs no WebView2 installation. An optional
// Windows install path also exercises a retry with its real loader.
#include "../../../host/bunker_view.h"
#include "../../../host/web_controller.h"
#include <cassert>
#include <filesystem>
#include <fstream>

using bunker::windows::BunkerView;
namespace fs=std::filesystem;

static void ctrlB(HWND window,BunkerView &view){
    BYTE keys[256]{};
    assert(GetKeyboardState(keys));
    const auto previous=keys[VK_CONTROL];
    keys[VK_CONTROL]=0x80;
    assert(SetKeyboardState(keys));
    assert(view.Message(window,WM_KEYDOWN,'B',0));
    keys[VK_CONTROL]=previous;
    assert(SetKeyboardState(keys));
}

int main(int argc,char **argv){
    HWND window=CreateWindowExW(0,L"STATIC",L"Bunker test",WS_OVERLAPPEDWINDOW,
        0,0,640,480,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    assert(window);
    auto data=fs::current_path()/(L"BunkerViewTest-"+std::to_wstring(GetCurrentProcessId()));
    assert(fs::create_directory(data));
    const auto loader=data/L"missing.dll";
    _wputenv_s(L"REINCOMP_LAUNCHER_URL",L"http://127.0.0.1:1/test-session/");
    BunkerView view(loader.wstring(),(data/L"state").wstring(),(data/L"webview").wstring());
    view.LauncherTheme((data/L"launcher.json").wstring());
    MSG msg{};
    for(int i=0;i<2;++i){
        if(!i)ctrlB(window,view);
        else assert(view.Message(window,bunker::web_controller::ToggleLauncher,0,0));
        // The dialog is posted, never opened from a WebView2 callback.
        assert(PeekMessageW(&msg,window,WM_APP,0xbfff,PM_REMOVE));
        assert(!view.IsVisible()&&!BunkerView::HasControllerArea());
        assert(!PeekMessageW(&msg,window,WM_APP,0xbfff,PM_REMOVE));
    }
    std::ifstream log(data/L"webview.log");
    for(int i=0;i<2;++i){
        std::string line;
        assert(std::getline(log,line) && line.find("WebView2Loader.dll")!=line.npos &&
               line.find("0x8007007e")!=line.npos && line.find("test-session")==line.npos);
    }
    log.close();
    if(argc==2){
        fs::copy_file(fs::path(argv[1])/"pods/WebView2Loader.dll",loader);
        ctrlB(window,view);
        const auto end=GetTickCount64()+20000;
        while(!BunkerView::HasControllerArea()&&GetTickCount64()<end){
            while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){
                TranslateMessage(&msg);DispatchMessageW(&msg);
            }
            Sleep(10);
        }
        assert(view.IsVisible()&&BunkerView::HasControllerArea());
        assert(view.Message(window,bunker::web_controller::ToggleLauncher,0,0));
        assert(!view.IsVisible()&&!BunkerView::HasControllerArea());
    }else{
        fs::remove(data/"webview.log");
        fs::remove(data);
    }
    view.Message(window,WM_DESTROY,0,0);
    DestroyWindow(window);
}
