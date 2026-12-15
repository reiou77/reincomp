#include "upscaler.h"
#include "bridge.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <functional>

namespace {
using P = void *;
using Callback = std::function<void(State &)>;

const LinuxUpscaler *load() {
    const char *choice = std::getenv("REINCOMP_UPSCALER");
    if (!choice || (std::strcmp(choice,"dlss") && std::strcmp(choice,"fsr31"))) return nullptr;
    // Unity may have loaded GameAssembly with RTLD_LOCAL. Pass its actual
    // handle to the plugin for IL2CPP lookups, even when launched outside cwd.
    Dl_info info{};
    if (!dladdr(reinterpret_cast<P>(&load), &info)) return nullptr;
    auto assembly = dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD);
    if (!assembly) return nullptr;
    const auto path = std::filesystem::path(info.dli_fname).parent_path() / "tools/Fsr31.so";
    auto plugin = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    auto bind = plugin ? reinterpret_cast<BindUpscaler>(dlsym(plugin, "BindLinuxUpscaler")) : nullptr;
    if (!bind) {
        std::fprintf(stderr, "Upscaling unavailable: %s\n", dlerror());
        dlclose(assembly);
        if (plugin) dlclose(plugin);
        return nullptr;
    }
    // Keep both handles for IL2CPP lookups and queued render events.
    return bind(assembly);
}
}

Callback wrapLinuxSupersample(const char *, Callback);
Callback wrapLinuxDisplay(const char *name, Callback call) {
    static const auto *api = load();
    if (!api) return wrapLinuxSupersample(name, std::move(call));
    if (!call) return call;
    if (!std::strcmp(name,"UnityEngine.Camera::GetCullingParameters_Internal"))
        return [call=std::move(call)](State &s) {
            api->beforeCull(reinterpret_cast<P>(s.gpr.x0.qword));
            call(s);
        };
    if (!std::strcmp(name,"UnityEngine.Rendering.CommandBuffer::SetGlobalTexture_Impl"))
        return [call=std::move(call)](State &s) {
            auto old = s.gpr.x2.qword;
            s.gpr.x2.qword = uintptr_t(api->texture(reinterpret_cast<P>(s.gpr.x0.qword), s.gpr.x1.dword, reinterpret_cast<P>(old)));
            call(s);
            s.gpr.x2.qword = old;
        };
    if (!std::strcmp(name,"UnityEngine.Rendering.CommandBuffer::Blit_Identifier_Injected"))
        return [call=std::move(call)](State &s) {
            auto old = s.gpr.x1.qword;
            s.gpr.x1.qword = uintptr_t(api->blit(reinterpret_cast<P>(s.gpr.x0.qword), reinterpret_cast<P>(old)));
            call(s);
            s.gpr.x1.qword = old;
        };
    if (!std::strcmp(name,"UnityEngine.Rendering.CommandBuffer::Internal_DrawMesh_Injected"))
        return [call=std::move(call)](State &s) {
            auto old = s.gpr.x6.qword;
            s.gpr.x6.qword = uintptr_t(api->draw(reinterpret_cast<P>(s.gpr.x0.qword), reinterpret_cast<P>(old)));
            call(s);
            s.gpr.x6.qword = old;
        };
    if (!std::strcmp(name,"UnityEngine.Rendering.ScriptableRenderContext::ExecuteCommandBuffer_Internal_Injected"))
        return [call=std::move(call)](State &s) {
            api->execute(reinterpret_cast<P>(s.gpr.x1.qword));
            call(s);
        };
    if (!std::strcmp(name,"UnityEngine.Rendering.ScriptableRenderContext::Submit_Internal_Injected"))
        return [call=std::move(call)](State &s) {
            call(s);
            api->execute(nullptr);
        };
    return call;
}
