// Exercise shared handheld rendering and audio without an iOS SDK.
#define REINCOMP_HANDHELD_SCENE
#include "../../../host/fields/handheld.h"
#include <cassert>
#include <cstdio>
using namespace reincomp::field;

static void skin() {
    SkinPalette rig;
    SkinPalette::BindPose identity{{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
    auto offset=identity;
    offset.column[12]=-2;
    rig.inverse={identity,offset};
    rig.pose.resize(2);
    rig.update(0,{},{});
    rig.update(1,{2,0,0},roll(pi*.5f));
    std::vector<V> source{{3,0,0},{3,0,0},{8,9,10}};
    Influences weights{{1,2,0},{{1,1},{.25f,0},{.75f,1}}};
    rig.check(weights,source.size());
    V points[3]{};
    rig.deform(source,weights,points);
    assert((points[0]-V{2,1,0}).length()<.00001f);
    assert((points[1]-V{2.25f,.75f,0}).length()<.00001f);
    assert((points[2]-source[2]).length()==0);
    rig.update(1,{2,0,0},{});
    rig.deform(source,weights,points);
    assert((points[0]-source[0]).length()==0);
    weights.bones[0].index=2;
    try {rig.check(weights,source.size());assert(false);} catch(const std::runtime_error &) {}
}

static void clips() {
    const uint8_t source[]{0,128,0,0,255,127};
    Block pcm{source,sizeof source};
    auto mono=wave(pcm,0);
    auto left=wave(pcm,-1),right=wave(pcm,1);
    assert(mono.size()==50 && left.size()==56 && right.size()==56);
    assert(std::memcmp(mono.data(),"RIFF",4)==0 && std::memcmp(mono.data()+8,"WAVEfmt ",8)==0);
    assert(mono[20]==1 && mono[22]==1 && left[22]==2);
    assert(mono[24]+256*mono[25]==24000 && mono[34]==16 && mono[40]==6);
    assert(std::memcmp(mono.data()+44,source,6)==0);
    for(int i=0;i<6;i+=2) {
        auto pos=44+2*i;
        assert(std::memcmp(left.data()+pos,source+i,2)==0);
        assert(std::memcmp(right.data()+pos+2,source+i,2)==0);
        assert(!left[pos+2] && !left[pos+3] && !right[pos] && !right[pos+1]);
    }
    assert(LocalClips::url("/tmp/flight deck/test#1.wav")=="file:///tmp/flight%20deck/test%231.wav");
}

// On mobile, the battle instantiates its geometry with the renderers off.
// They appear later and can be re-enabled again by a skill animation.
struct Renderer {
    uint64_t header[2]{};
    uintptr_t native=1;
    bool on=false;
    int writes=0;
};
static uint8_t getShown(P r) {return static_cast<Renderer *>(r)->on;}
static void setShown(P r,uint8_t on) {
    auto &renderer=*static_cast<Renderer *>(r);
    renderer.on=on;renderer.writes++;
}
static uint8_t inactive(P) {return false;}
static P resolveRenderer(const char *name) {
    if(!std::strcmp(name,"UnityEngine.Renderer::get_enabled"))return reinterpret_cast<P>(getShown);
    if(!std::strcmp(name,"UnityEngine.Renderer::set_enabled"))return reinterpret_cast<P>(setShown);
    if(!std::strcmp(name,"UnityEngine.GameObject::get_activeInHierarchy"))return reinterpret_cast<P>(inactive);
    return nullptr;
}
static void wave() {
    ReincompSceneHost api{nullptr,resolveRenderer,nullptr};
    host=&api;
    Renderer model,body,hidden,retired;
    Cast live;
    live.actor=&model;
    live.masked={&body,&hidden,&retired};
    live.suppressed.resize(3);
    Target target{};
    live.capture(target);
    assert(target.found && !target.visible);
    assert(!body.writes && !hidden.writes);
    body.on=true;
    retired.on=true;
    live.capture(target);
    assert(!body.on && !retired.on && body.writes==1);
    body.on=true;
    live.capture(target);
    assert(!body.on && body.writes==2);
    retired.native=0;
    live.restore();
    assert(body.on && body.writes==3 && !hidden.writes && retired.writes==1);
    live.restore();
    assert(body.writes==3);
    host=nullptr;
}

// Try Again updates the quest ID before Unity unloads the old event map.
// The outgoing graph remains callable and cannot be reused for the new run.
static P retained=nullptr;
static unsigned retain(P map,int) {assert(!retained);retained=map;return 1;}
static void release(unsigned handle) {assert(handle==1 && retained);retained=nullptr;}
static P target(unsigned handle) {assert(handle==1);return retained;}
static void retry() {
    auto original=unity;
    unity.gchandle_new=retain;
    unity.gchandle_free=release;
    unity.gchandle_get_target=target;
    Renderer outgoing,root,replacement;
    EventMap map;
    assert(!map.claim(nullptr) && !map.live(&root));
    assert(map.claim(&outgoing) && map.live(nullptr) && map.live(&root));
    assert(!map.claim(&outgoing));
    root.native=0;
    assert(!map.live(&root) && !map.claim(&outgoing));
    outgoing.native=0;
    assert(!map.live(nullptr) && !map.claim(&outgoing));
    assert(map.claim(&replacement) && map.live(&replacement));
    map.clear();
    map.clear();
    assert(!retained && !map.current());
    unity=original;
}

int main() {
    skin();
    clips();
    wave();
    retry();
    std::puts("Phone joints, weighted vertices, WAV channels, battle visibility and map restart passed");
}
