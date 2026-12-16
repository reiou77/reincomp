#pragma once
#include "runner.h"
#include "../../sdk/reincomp_mod.h"

// The Global player owns the hook addresses and all guest access. Field
// programs have no way to add hooks, call functions or pass native addresses.
namespace reincomp::field::desktop {
constexpr unsigned chapterName=0x8273cd10,questName=0x8272ed04;
constexpr unsigned currentScene=0x82c52620,playEventMaps=0x8275b4c0;
static ReincompHost guest{};
static Runner runner;
static ReincompSceneInput controls{};
static int startRun(ReincompCall *c) {
    auto p=runner.quest(unsigned(c->x[1]));
    if(!p)p=runner.quest(unsigned(c->x[0]));
    if(p)runner.fresh=p->quest;
    return 0;
}
static int setup(ReincompCall *c) {
    auto p=runner.chapter(unsigned(c->x[1]));
    runner.select(p,p?c->x[0]:0);
    return p!=nullptr;
}
static int loaded(ReincompCall *c) {
    auto &card=runner.card;
    return card.request.load() && card.owner.load()==c->x[0] && card.painting.load()!=c->x[1];
}
static int title(ReincompCall *c) {
    unsigned id=uint32_t(c->x[0]);
    bool chapter=c->pc==chapterName;
    auto pack=chapter?runner.chapter(id):runner.quest(id);
    if(!pack)return 0;
    uint64_t address=guest.symbol("il2cpp_string_new");
    uint64_t text=uintptr_t((chapter?pack->title:pack->subtitle).c_str());
    if(!address)return 0;
    auto result=guest.call(address,&text,1);
    if(!result)return 0;
    c->x[0]=result;
    return 1;
}
static int stage(ReincompCall *c) {
    unsigned id=uint32_t(c->x[1]);
    auto p=runner.scene(id);
    if(!p || p->scene(id)->battle || !c->x[2])return 0;
    // Give only new field scenes the shared, dormant EventMapProperty.
    uint64_t args[]={c->x[0],0,1,0};
    auto key=guest.call(0x82c34e00,args,4);
    if(!key)return 0;
    guest.write(c->x[2],&key,sizeof(key));
    c->x[0]=1;
    return 1;
}
static int play(ReincompCall *) {
    uint64_t method=0;
    auto scene=unsigned(guest.call(currentScene,&method,1));
    runner.request(scene);
    return runner.walking.load();
}
static int sample(const ReincompSceneInput *i) {
    controls=*i;
    return runner.walking.load();
}
static void frame(const ReincompSceneHost *h) {
    try {
        if(!host) {
            host=h;
            verify(unity.init(host->api,host->log),"External field player could not bind Unity");
        }
        runner.render(controls,false);
    } catch(const std::exception &e) {
        h->log(e.what());
        runner.request(0);
        unity.failed=false;
    }
}
} // namespace reincomp::field::desktop

extern "C"
#ifdef _WIN32
__declspec(dllexport)
#else
__attribute__((visibility("default")))
#endif
int ReincompFieldsV1(const ReincompHost *api,ReincompMod *out) {
    using namespace reincomp::field::desktop;
    if(api->api!=REINCOMP_MOD_API || std::strcmp(api->region,"global"))return 0;
#ifdef _WIN32
    const auto root=_wgetenv(L"REINCOMP_PLAYER_DATA");
#else
    const auto root=std::getenv("REINCOMP_PLAYER_DATA");
#endif
    if(!root||!*root)return 0;
    try {runner.enter(std::filesystem::path(root)/"pods",root);}
    catch(const std::exception &e) {std::fprintf(stderr,"External fields: %s\n",e.what());return 0;}
    static const ReincompScene scene{sample,frame};
    if(!external_scenes::ReincompRegisterSceneV1(&scene))return 0;
    guest=*api;
    static const ReincompHook hooks[]={{chapterName,title},{questName,title},{playEventMaps,play},
        {0x82c34f8c,stage},{0x82b025cc,setup},{0x82afe320,loaded},{0x82c5696c,startRun}};
    out->hooks=hooks;
    out->count=std::size(hooks);
    return 1;
}
