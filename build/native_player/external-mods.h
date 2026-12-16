#pragma once
#include "../../sdk/reincomp_mod.h"
#include "../../runtime/runtime.h"
#include "../../host/real_time_battle.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <sstream>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace external_mods {
using Call = std::function<uint64_t(addr_t,const std::vector<addr_t> &)>;
using Find = std::function<addr_t(const char *)>;
inline Call run;
inline Find resolve;
inline std::map<std::string,std::string> options;
inline std::vector<void (*)(ReincompBattle *)> filters;

inline void battle(const bunker::battle::Display &d, bunker::battle::Input &input) {
    if (input.cancel || filters.empty()) return;
    ReincompBattle b{d.wave,d.player,d.threat,d.warning,d.dodgeLeft,d.ready,
                     input.attack,input.held,input.dodge,input.change,input.cycle};
    for (auto filter : filters) filter(&b);
    input.attack = b.attack;
    input.held = b.held;
    input.dodge = b.dodge;
    input.change = (b.change > 0) - (b.change < 0);
    input.cycle = b.cycle;
}

inline bool intercept(State &s, ReincompHook hook) {
    auto &r = s.gpr;
    ReincompCall frame{hook.address,r.x30.qword,
        {r.x0.qword,r.x1.qword,r.x2.qword,r.x3.qword,r.x4.qword,r.x5.qword,r.x6.qword,r.x7.qword},{}};
    std::memcpy(frame.v, s.simd.v, sizeof frame.v);
    const bool replace = hook.enter(&frame) != 0;
    std::memcpy(s.simd.v, frame.v, sizeof frame.v);
    r.x0.qword=frame.x[0]; r.x1.qword=frame.x[1]; r.x2.qword=frame.x[2]; r.x3.qword=frame.x[3];
    r.x4.qword=frame.x[4]; r.x5.qword=frame.x[5]; r.x6.qword=frame.x[6]; r.x7.qword=frame.x[7];
    return replace;
}

inline void connect(recomp::Runtime &runtime,const std::string &id,decltype(&reincomp_init) init) {
#ifdef REINCOMP_JP
    constexpr auto region = "jp";
#else
    constexpr auto region = "global";
#endif
    ReincompHost host{REINCOMP_MOD_API,region,id.c_str(),
        [](const char *key) -> const char * {
            auto it = options.find(key);
            return it == options.end() ? nullptr : it->second.c_str();
        },
        [](uint64_t address,const uint64_t *args,size_t count) -> uint64_t {
            // Six integer arguments are supported by both player bridges.
            if (count>6 || (count && !args) || !recomp::CurrentExecutionState()) return 0;
            return run(address, count ? std::vector<addr_t>(args,args+count) : std::vector<addr_t>{});
        },
        [](const char *name) -> uint64_t {return recomp::CurrentExecutionState() ? resolve(name) : 0;},
        [](void *dst,uint64_t address,size_t n){recomp::ReadGuestMemory(dst,address,n);},
        [](uint64_t address,const void *src,size_t n){recomp::WriteGuestMemory(address,src,n);}
    };
    ReincompMod mod{};
    if (!init || !init(&host,&mod) || (mod.count && !mod.hooks)) {
        std::fprintf(stderr,"External Mods: cannot initialize %s\n",id.c_str());
        return;
    }
    if (mod.battle) filters.push_back(mod.battle);
    for (size_t i=0; i<mod.count; ++i) {
        const auto hook = mod.hooks[i];
        if (!hook.enter || !runtime.HasGuestTrace(hook.address) ||
            !recomp::TryGuestInterceptor(hook.address,[hook](State &s){return intercept(s,hook);}))
            std::fprintf(stderr,"External Mods: %s skipped unavailable entry %#llx\n",
                         id.c_str(),static_cast<unsigned long long>(hook.address));
    }
    std::fprintf(stderr,"External Mods: initialized %s\n",id.c_str());
}

inline void load(recomp::Runtime &runtime, const std::filesystem::path &folder,
                 const std::string &id, const std::string &hash) {
    if (hash.size()!=64 || hash.find_first_not_of("0123456789abcdef")!=std::string::npos) return;
    // Libraries stay loaded until process exit. Only the launcher supplies this
    // list, after verifying the approved bytes. No DLL search in mod folders.
#ifdef _WIN32
    auto lib = LoadLibraryExW((folder/(hash+".dll")).c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto init = lib ? reinterpret_cast<decltype(&reincomp_init)>(GetProcAddress(lib,"reincomp_init")) : nullptr;
#else
    auto lib = dlopen((folder/(hash+".so")).c_str(), RTLD_NOW|RTLD_LOCAL);
    auto init = lib ? reinterpret_cast<decltype(&reincomp_init)>(dlsym(lib,"reincomp_init")) : nullptr;
#endif
    connect(runtime,id,init);
}

// The portable adapter is part of the already loaded player. Its location
// and entry point never come from the pack or the native plugin allowlist.
inline void fields(recomp::Runtime &runtime,const std::filesystem::path &tools) {
    std::error_code ec;
    if(!std::filesystem::is_regular_file(tools/"external-fields.bin",ec))return;
#ifdef _WIN32
    auto player=GetModuleHandleW(L"GameAssembly.dll");
    auto symbol=player?GetProcAddress(player,"ReincompFieldsV1"):nullptr;
#else
    auto player=dlopen("GameAssembly.so",RTLD_NOW|RTLD_NOLOAD);
    auto symbol=dlsym(player?player:RTLD_DEFAULT,"ReincompFieldsV1");
    if(player)dlclose(player);
#endif
    decltype(&reincomp_init) init;
    static_assert(sizeof(init)==sizeof(symbol));
    std::memcpy(&init,&symbol,sizeof(init));
    connect(runtime,"portable fields",init);
}

inline void install(recomp::Runtime &runtime, Call call, Find find) {
#ifdef _WIN32
    const auto data = _wgetenv(L"REINCOMP_PLAYER_DATA");
    const auto wide = _wgetenv(L"REINCOMP_NATIVE_MODS");
    if (!data || !*data) return;
    const auto list = wide ? std::filesystem::path(wide).u8string() : std::string{};
#else
    const auto data = std::getenv("REINCOMP_PLAYER_DATA");
    if (!data || !*data) return;
    const auto plugins = std::getenv("REINCOMP_NATIVE_MODS");
    const auto list = plugins ? plugins : "";
#endif
    const auto folder = std::filesystem::path(data)/"pods"/"external-files";
    run=std::move(call);
    resolve=std::move(find);
    fields(runtime,folder.parent_path());
    std::istringstream lines(list);
    std::string line, id, hash;
    while (std::getline(lines,line)) {
        if (line.empty()) continue;
        if (line.front()=='@') {
            if (!id.empty()) load(runtime,folder,id,hash);
            options.clear();
            id.clear(); hash.clear();
            std::istringstream(line.substr(1)) >> id >> hash;
        } else if (const auto equals = line.find('='); equals!=std::string::npos) {
            options[line.substr(0,equals)] = line.substr(equals+1);
        }
    }
    if (!id.empty()) load(runtime,folder,id,hash);
    options.clear();
}
} // namespace external_mods
