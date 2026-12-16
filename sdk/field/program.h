#pragma once
// Header-only authoring helpers. The player never links a quest's source.
#include "frame.h"
#include <array>

namespace reincomp::field {
inline Input input;
inline Output output;
alignas(4) inline uint8_t motion[bankLimit];

inline void require(bool ok) {if(!ok)__builtin_trap();}
template<class T,size_t N> T &append(T (&values)[N],uint32_t &count) {
    require(count<N);
    return values[count++];
}
inline Actor &actor(const char *name) {
    auto &a=append(output.actors,output.actorCount);
    a.model.set(name);
    return a;
}
struct Scenery {
    void load(const char *key,float emphasis=1) {
        output.world.set(key);
        output.emphasis=emphasis;
    }
    Part &operator[](const char *key) const {
        for(unsigned i=0;i<output.partCount;++i)
            if(output.parts[i].name.is(key))return output.parts[i];
        auto &part=append(output.parts,output.partCount);
        part.name.set(key);
        return part;
    }
};
struct TrackData {
    const uint8_t *p;
    size_t n;
    const uint8_t *take(size_t length) {
        require(length<=n);
        auto start=p;p+=length;n-=length;
        return start;
    }
    template<class T> T get() {
        T value;std::memcpy(&value,take(sizeof(T)),sizeof(T));return value;
    }
    Name name() {
        auto length=get<uint32_t>();
        Name key;
        require(length<sizeof key.bytes);
        std::memcpy(key.bytes,take(length),length);
        return key;
    }
};
inline TrackData tracks(const char *name) {
    for(unsigned i=0;i<input.modelCount;++i) {
        auto &m=input.models[i];
        if(m.name.is(name)) {
            require(m.offset<=bankLimit && m.bytes<=bankLimit-m.offset);
            return {motion+m.offset,m.bytes};
        }
    }
    __builtin_trap();
}
struct Element {
    int index=-1;
    Widget &item() const {
        require(unsigned(index)<output.widgetCount);
        return output.widgets[index];
    }
    void show(bool v) const {item().shown=v;}
    void move(float x,float y) const {item().x=x;item().y=y;}
    void dims(float w,float h) const {item().width=w;item().height=h;}
    void say(const char *s) const {if(s)item().text.set(s);}
    void color(Color c) const {item().color=c;}
};
inline Element box(int owner,float x,float y,float width,float height,
                   Color c={},const char *border=nullptr,float fontSize=0,int align=0x202) {
    Element e{int(output.widgetCount)};
    auto &w=append(output.widgets,output.widgetCount);
    w.parent=owner;w.fontSize=fontSize;w.alignment=align;
    e.dims(width,height);e.move(x,y);e.color(c);
    if(border)w.image.set(border);
    return e;
}
inline Element label(int owner,float x,float y,float width,Color color,float size,int align=0x202) {
    return box(owner,x,y,width,size*1.65f,color,nullptr,size,align);
}
inline void play(const char *name,float gain,float pan=0,Mixer mixer=Effects) {
    auto &cue=append(output.cues,output.cueCount);
    cue.clip.set(name);cue.gain=gain;cue.pan=pan;cue.mixer=mixer;
}
inline Output &step(void (*update)()) {
    require(input.version==abi);
    if(input.first)output=Output{};
    output.cueCount=0;output.checkpoint=Output::NoChange;
    update();
    return output;
}
} // namespace reincomp::field

// A fresh instance is created for each scene. The player only copies bytes
// through these three offsets, and rechecks every output before presenting it.
#ifdef __wasm__
#define REINCOMP_FIELD(update) \
extern "C" __attribute__((export_name("field"))) uint32_t run_field(int op) { \
    using namespace reincomp::field; \
    if(op==0)return uintptr_t(&input); \
    if(op==1)return uintptr_t(motion); \
    return uintptr_t(&step(update)); \
}
#else
#define REINCOMP_FIELD(update)
#endif
