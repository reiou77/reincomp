// Unity 2019 presents an SDR OpenGL backbuffer. Keep it intact and put a
// linear scRGB visual over it, below the window's WebView child windows.
// Everything that touches GL runs on Unity's graphics thread.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <dcomp.h>
#include <wrl/client.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>
#include <algorithm>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include "hdr-output.h"
#include "hdr-vulkan.h"

namespace hdr {
namespace {
using Microsoft::WRL::ComPtr;

void log(const char *message, ...) {
    static auto file = []() -> FILE * {
        const auto data = _wgetenv(L"REINCOMP_PLAYER_DATA");
        return data ? _wfopen((std::filesystem::path(data)/L"hdr.log").c_str(), L"w") : nullptr;
    }();
    if (file) {
        va_list args;
        va_start(args, message);
        std::vfprintf(file, message, args);
        va_end(args);
        std::fputc('\n', file);
        std::fflush(file);
    }
}
void check(HRESULT result, const char *operation) {
    if (FAILED(result)) {
        char error[128];
        std::snprintf(error, sizeof(error), "%s failed (0x%08lx)", operation, result);
        throw std::runtime_error(error);
    }
}
struct D3DInterop {
    PFNWGLDXOPENDEVICENVPROC open = proc<decltype(open)>("wglDXOpenDeviceNV");
    PFNWGLDXCLOSEDEVICENVPROC close = proc<decltype(close)>("wglDXCloseDeviceNV");
    PFNWGLDXREGISTEROBJECTNVPROC share = proc<decltype(share)>("wglDXRegisterObjectNV");
    PFNWGLDXUNREGISTEROBJECTNVPROC unshare = proc<decltype(unshare)>("wglDXUnregisterObjectNV");
    PFNWGLDXLOCKOBJECTSNVPROC lock = proc<decltype(lock)>("wglDXLockObjectsNV");
    PFNWGLDXUNLOCKOBJECTSNVPROC unlock = proc<decltype(unlock)>("wglDXUnlockObjectsNV");
};

struct Screen {
    ComPtr<IDXGIFactory2> factory;
    ComPtr<IDXGIAdapter1> adapter;
    HMONITOR monitor{};
    float peak{};

    bool find(HMONITOR current) {
        monitor = current;
        check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "DXGI factory");
        for (UINT i=0; factory->EnumAdapters1(i, &adapter) == S_OK; ++i) {
            ComPtr<IDXGIOutput> output;
            for (UINT j=0; adapter->EnumOutputs(j, &output) == S_OK; ++j) {
                ComPtr<IDXGIOutput6> display;
                DXGI_OUTPUT_DESC1 desc{};
                if (FAILED(output.As(&display)) || FAILED(display->GetDesc1(&desc)) ||
                    !desc.AttachedToDesktop || desc.Monitor != current) continue;
                peak = desc.MaxLuminance;
                return desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
            }
        }
        return false;
    }
};

struct Output : Converter {
    D3DInterop dx;
    bool attached{};
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> commands;
    ComPtr<IDCompositionDevice> compositor;
    ComPtr<IDCompositionTarget> target;
    ComPtr<IDCompositionVisual> visual;
    ComPtr<IDXGISwapChain1> swap;
    ComPtr<ID3D11Texture2D> shared, back;
    HANDLE interop{}, object{};
    void releaseImages() {
        if (object && current()) dx.unshare(interop,object);
        object=nullptr;
        releaseTextures();
        shared.Reset();
        back.Reset();
    }
    ~Output() {
        presenting = false;
        if (attached) {
            target->SetRoot(nullptr);
            compositor->Commit();
        }
        releaseImages();
        if (current() && interop) dx.close(interop);
    }
    void setLevels(const Screen &screen, Levels requested) {
        configure(requested,screen.peak);
    }
    void start(HWND window, const Screen &screen, Levels requested) {
        setLevels(screen,requested);
        check(D3D11CreateDevice(screen.adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
              nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &commands), "D3D11 device");
        interop = dx.open(device.Get());
        if (!interop) throw std::runtime_error("OpenGL and D3D11 cannot share this GPU");
        ComPtr<IDXGIDevice> dxgi;
        check(device.As(&dxgi), "DXGI device");
        check(DCompositionCreateDevice(dxgi.Get(), IID_PPV_ARGS(&compositor)), "DirectComposition");
        check(compositor->CreateTargetForHwnd(window, FALSE, &target), "window target");
        check(compositor->CreateVisual(&visual), "HDR visual");
        startMapping();
    }

    void resize(const Screen &screen, int w, int h) {
        if (w == width && h == height) return;
        releaseImages();
        constexpr auto format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        if (!swap) {
            DXGI_SWAP_CHAIN_DESC1 desc{};
            desc.Width = w;
            desc.Height = h;
            desc.Format = format;
            desc.SampleDesc.Count = 1;
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.BufferCount = 2;
            desc.Scaling = DXGI_SCALING_STRETCH;
            desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
            desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
            check(screen.factory->CreateSwapChainForComposition(device.Get(), &desc, nullptr, &swap), "FP16 swap chain");
        } else {
            check(swap->ResizeBuffers(0, w, h, format, 0), "resize HDR buffers");
        }
        ComPtr<IDXGISwapChain3> color;
        check(swap.As(&color), "HDR swap chain");
        check(color->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709), "scRGB color space");
        check(swap->GetBuffer(0, IID_PPV_ARGS(&back)), "HDR backbuffer");
        D3D11_TEXTURE2D_DESC texture{};
        texture.Width = w;
        texture.Height = h;
        texture.MipLevels = texture.ArraySize = texture.SampleDesc.Count = 1;
        texture.Format = format;
        texture.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS;
        check(device->CreateTexture2D(&texture, nullptr, &shared), "shared FP16 texture");
        allocateInputs(w,h);
        glGenTextures(1, &result);
        object = dx.share(interop, shared.Get(), result, GL_TEXTURE_2D, WGL_ACCESS_WRITE_DISCARD_NV);
        if (!object) throw std::runtime_error("cannot share HDR texture with OpenGL");
        checkGL("HDR textures");
    }

    void convert() {
        if (!dx.lock(interop, 1, &object)) throw std::runtime_error("cannot lock HDR texture");
        mapScene();
        if (!dx.unlock(interop, 1, &object)) throw std::runtime_error("cannot unlock HDR texture");
        checkGL("convert to scRGB");
    }

    void present() {
        snapshot(inputs[1]);
        convert();
        commands->CopyResource(back.Get(), shared.Get());
        check(swap->Present(0, 0), "HDR present");
        if (!attached) {
            check(visual->SetContent(swap.Get()), "HDR content");
            check(target->SetRoot(visual.Get()), "attach HDR visual");
            check(compositor->Commit(), "commit HDR visual");
            attached = true;
            presenting = true;
            log("HDR active: scRGB FP16 %dx%d, peak %d, paper white %d, UI %d nits, color %d%%",
                width, height, levels.peak, levels.paper, levels.ui, levels.color);
            logColors();
        }
    }
    void showSDR() {
        captured = haveLight = false;
        if (!attached) return;
        check(target->SetRoot(nullptr), "hide HDR visual");
        check(compositor->Commit(), "restore SDR");
        attached = false;
        presenting = false;
        log("SDR: HDR paused with F9");
    }
};

// The camera event runs before Unity draws screen-space canvases. Only the
// player's GDI SwapBuffers call sees the finished image. Intercept that one
// import, preserving Unity's normal swap even if presentation fails.
BOOL WINAPI presentFrame(HDC dc);
using Swap = decltype(&SwapBuffers);
Swap *swapSlot{};
bool replaceSwap(Swap *slot, Swap from, Swap to) {
    DWORD protection{};
    if (!VirtualProtect(slot, sizeof(Swap), PAGE_READWRITE, &protection)) return false;
    auto previous = InterlockedCompareExchangePointer(reinterpret_cast<void **>(slot),
        reinterpret_cast<void *>(to), reinterpret_cast<void *>(from));
    DWORD unused;
    VirtualProtect(slot, sizeof(Swap), protection, &unused);
    return previous == reinterpret_cast<void *>(from);
}
void observeSwap() {
    if (swapSlot) return;
    auto base = reinterpret_cast<BYTE *>(GetModuleHandleW(L"UnityPlayer.dll"));
    if (!base) throw std::runtime_error("Unity player unavailable");
    auto headers = reinterpret_cast<IMAGE_NT_HEADERS *>(base+reinterpret_cast<IMAGE_DOS_HEADER *>(base)->e_lfanew);
    auto imports = headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    auto dll = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR *>(base+imports.VirtualAddress);
    for (DWORD i=0; i<imports.Size/sizeof(*dll) && dll[i].Name; ++i) {
        if (_stricmp(reinterpret_cast<char *>(base+dll[i].Name), "gdi32.dll")) continue;
        auto slots = reinterpret_cast<Swap *>(base+dll[i].FirstThunk);
        for (auto p=slots; *p; ++p) {
            if (*p == &SwapBuffers && replaceSwap(p, &SwapBuffers, presentFrame)) {
                swapSlot = p;
                return;
            }
        }
    }
    throw std::runtime_error("Unity SwapBuffers unavailable");
}

std::atomic<bool> stopped{};
std::atomic<bool> bypass{};
std::atomic<HWND> window{};
std::mutex renderLock;
Levels requested;
// Owned by the graphics thread. Unity can tear down GL before DLL detach.
std::unique_ptr<Output> active;
std::unique_ptr<VulkanOutput> vulkan;
std::atomic<HWND> child{};
Converter *converter() {
    return active ? static_cast<Converter *>(active.get()) : vulkan.get();
}
Screen screen;

enum class Stage { Camera, Menu, Present };
void render(Stage stage) {
    if (bypass.load()) {
        if (active) active->showSDR();
        if (vulkan) vulkan->showSDR();
        return;
    }
    auto hwnd=window.load();
    RECT client{};
    if (!GetClientRect(hwnd,&client) || client.right<1 || client.bottom<1 || IsIconic(hwnd)) {
        if (auto out=converter()) out->captured=out->haveLight=false;
        return;
    }
    for (int i=0;i<16 && glGetError()!=GL_NO_ERROR;++i) {}
    auto monitor=MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST);
    static const bool wine=GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"wine_get_version")!=nullptr;
    if (monitor!=screen.monitor || (!wine && (!screen.factory || !screen.factory->IsCurrent()))) {
        active.reset();
        vulkan.reset();
        screen={};
        screen.monitor=monitor;
        // Under Proton the compositor advertises HDR via Vulkan even when
        // DirectComposition or WGL_NV_DX_interop is unavailable.
        if (!wine && !screen.find(monitor)) {
            log("SDR: Windows HDR is off or unavailable on the game display");
            return;
        }
        observeSwap();
        if (!wine) {
            try {
                active=std::make_unique<Output>();
                active->start(hwnd,screen,requested);
                active->resize(screen,client.right,client.bottom);
            } catch (const std::exception &e) {
                active.reset();
                log("Trying Vulkan HDR: %s",e.what());
            }
        }
        if (!active) {
            auto layer=child.load();
            if (!layer || GetParent(layer)!=hwnd) { screen={}; return; }
            vulkan=std::make_unique<VulkanOutput>();
            vulkan->start(layer,client.right,client.bottom,requested);
        }
    }
    auto out=converter();
    if (!out) return;
    if (auto values=takeLevels()) {
        requested=*values;
        if (active) active->setLevels(screen,requested);
        else vulkan->setLevels(requested);
        log("HDR levels: peak %d, paper white %d, UI %d nits, color %d%%",
            out->levels.peak,out->levels.paper,out->levels.ui,out->levels.color);
        out->logColors();
    }
    if (!out->current()) throw std::runtime_error("OpenGL context changed");
    if (active) active->resize(screen,client.right,client.bottom);
    else vulkan->resize(client.right,client.bottom);
    if (stage==Stage::Camera) {
        out->snapshot(out->inputs[0]);
        out->captured=true;
    } else if (stage==Stage::Menu) {
        out->captured=out->haveLight=false;
    } else if (active) active->present();
    else vulkan->present();
}
void tryRender(Stage stage) {
    std::lock_guard<std::mutex> guard(renderLock);
    if (stopped) return;
    try {
        render(stage);
    } catch (const std::exception &e) {
        stopped = true;
        active.reset();
        vulkan.reset();
        log("SDR: %s", e.what());
    }
}

BOOL WINAPI presentFrame(HDC dc) {
    if (!stopped && WindowFromDC(dc) == window.load() && dc == wglGetCurrentDC())
        tryRender(Stage::Present);
    return SwapBuffers(dc);
}
void WINAPI beforeOverlay(int menu) {
    if (stopped) return;
    HWND hwnd = WindowFromDC(wglGetCurrentDC());
    if (!hwnd) return;
    if (!window) window = hwnd;
    if (hwnd == window.load()) tryRender(menu ? Stage::Menu : Stage::Camera);
}
void WINAPI afterPostProcess(int) {
    std::lock_guard<std::mutex> guard(renderLock);
    auto out=converter();
    if (stopped || bypass || !out || out->lightDisabled ||
        out->context != wglGetCurrentContext()) return;
    for (int i=0; i<16 && glGetError()!=GL_NO_ERROR; ++i) {}
    try {
        out->captureLighting();
    } catch (const std::exception &e) {
        out->haveLight=false;
        out->lightDisabled=true;
        log("Using SDR scene conversion: %s",e.what());
    }
}
} // namespace

void prepareSurface(HWND owner) {
    // Create and size the optional Vulkan child on Unity's window thread.
    // It stays hidden unless a Vulkan HDR frame is successfully presented.
    auto layer=child.load();
    if (!layer || GetParent(layer)!=owner) {
        child=Layer::child(owner);
        return;
    }
    RECT rect{};
    if (GetClientRect(owner,&rect) && rect.right>0 && rect.bottom>0)
        SetWindowPos(layer,HWND_BOTTOM,0,0,rect.right,rect.bottom,SWP_NOACTIVATE);
}

void toggle() {
    // Only the window thread changes the flag. The graphics thread owns
    // the visual and can expose Unity's original image on the next frame.
    bypass = !bypass.load();
}
void postProcess(Record record, void *command) {
    if (record && command && !stopped && !bypass) record(command,afterPostProcess,0);
}
void afterCamera(Issue issue, bool menuScene) {
    static const bool enabled = [issue] {
        if (!issue || !requested.read(std::getenv("REINCOMP_HDR"))) {
            log("SDR: invalid HDR settings or missing render event");
            return false;
        }
        return true;
    }();
    if (enabled && !stopped) issue(beforeOverlay, menuScene);
}
void shutdown() {
    std::lock_guard<std::mutex> guard(renderLock);
    stopped = true;
    if (swapSlot) replaceSwap(swapSlot, presentFrame, &SwapBuffers);
    active.reset();
    vulkan.reset();
    screen = {};
}
} // namespace hdr
