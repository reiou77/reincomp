// Unity 2019 uses SDL and GLX on Linux. For an HDR launch the launcher
// selects this library as SDL's GL driver. All other GL symbols resolve
// through its normal libGL dependency. No system-wide loader changes.
#include "hdr_linux.h"
#include <GL/glx.h>
#include <cstdarg>
#include <filesystem>
#include <memory>
#include "../native_player/hdr-vulkan.h"

namespace hdr {
namespace {
void log(const char *message, ...) {
    static auto file=[]() -> FILE * {
        auto dir=std::getenv("REINCOMP_PLAYER_DATA");
        return dir?std::fopen((std::filesystem::path(dir)/"hdr.log").c_str(),"w"):nullptr;
    }();
    if (!file) return;
    va_list args;
    va_start(args,message);
    std::vfprintf(file,message,args);
    va_end(args);
    std::fputc('\n',file);
    std::fflush(file);
}

std::mutex renderLock;
std::atomic<bool> stopped{};
std::unique_ptr<VulkanOutput> output;
GLXDrawable game{};
bool observedSwap=false;

void fail(const char *message) {
    stopped=true;
    output.reset();
    log("SDR: %s",message);
}
void clearErrors() { for (int i=0;i<16 && glGetError()!=GL_NO_ERROR;++i) {} }

void beforeOverlay(int menuScene) {
    std::lock_guard guard(renderLock);
    if (stopped) return;
    auto current=glXGetCurrentDrawable();
    if (!current || (game && current!=game)) return;
    if (!game) {
        game=current;
        log("HDR requested for GLX window 0x%lx",game);
    }
    // Do not capture lighting or change the grade before the swap callback
    // is known to work. Other SDL backends can still play in SDR.
    if (!observedSwap || bypass) return;
    try {
        clearErrors();
        XWindowAttributes attr{};
        if (!XGetWindowAttributes(glXGetCurrentDisplay(),game,&attr) ||
            attr.map_state!=IsViewable || attr.width<1 || attr.height<1) {
            if (output) output->showSDR();
            return;
        }
        if (!output) {
            Levels levels;
            if (!levels.read(std::getenv("REINCOMP_HDR"))) return fail("invalid HDR levels");
            output=std::make_unique<VulkanOutput>();
            output->start(game,attr.width,attr.height,levels);
        }
        if (!output->current()) return fail("GLX context changed");
        output->resize(attr.width,attr.height);
        if (auto settings=takeLevels()) output->setLevels(*settings);
        if (menuScene) output->captured=output->haveLight=false;
        else {
            output->snapshot(output->inputs[0]);
            output->captured=true;
        }
    } catch (const std::exception &e) { fail(e.what()); }
}
void afterPostProcess(int) {
    std::lock_guard guard(renderLock);
    if (stopped || bypass || !output || output->lightDisabled || !output->current()) return;
    clearErrors();
    try { output->captureLighting(); }
    catch (const std::exception &e) {
        output->haveLight=false;
        output->lightDisabled=true;
        log("Using SDR camera conversion: %s",e.what());
    }
}
void beforeSwap(GLXDrawable drawable) {
    if (!requested || stopped) return;
    std::lock_guard guard(renderLock);
    if (stopped || !game || drawable!=game) return;
    observedSwap=true;
    if (!output || !output->current()) return;
    if (bypass) return output->showSDR();
    try {
        clearErrors();
        output->present();
    } catch (const std::exception &e) { fail(e.what()); }
}
}
void afterCamera(Issue callback,bool menuScene) {
    if (callback && !stopped) callback(beforeOverlay,menuScene);
}
void postProcess(Record callback,void *command) {
    if (callback && command && !stopped && !menu && !bypass) callback(command,afterPostProcess,0);
}
void shutdown() {
    std::lock_guard guard(renderLock);
    stopped=true;
    output.reset();
}
} // namespace hdr

// SDL resolves the core entry point with dlsym or glXGetProcAddressARB
// depending on its build. Always swap the original SDR backbuffer too.
static void swapGame(Display *display,GLXDrawable drawable) {
    static auto original=reinterpret_cast<decltype(&glXSwapBuffers)>(dlsym(RTLD_NEXT,"glXSwapBuffers"));
    hdr::beforeSwap(drawable);
    original(display,drawable);
}
extern "C" __attribute__((visibility("default"))) void glXSwapBuffers(Display *display,GLXDrawable drawable) {
    swapGame(display,drawable);
}
extern "C" __attribute__((visibility("default"))) __GLXextFuncPtr glXGetProcAddressARB(const GLubyte *name) {
    if (name && !std::strcmp(reinterpret_cast<const char *>(name),"glXSwapBuffers"))
        return reinterpret_cast<__GLXextFuncPtr>(swapGame);
    static auto original=reinterpret_cast<decltype(&glXGetProcAddressARB)>(dlsym(RTLD_NEXT,"glXGetProcAddressARB"));
    return original(name);
}
