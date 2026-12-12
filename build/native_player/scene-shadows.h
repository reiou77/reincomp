#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include "hdr-profile.h"

// Desktop fields and battles use the same LWRP lighting on both players.
// These settings are read on the game thread and applied to copies of Unity vectors.
namespace scene_shadows {
struct Settings {
    int map=0, strength=100, detail=0;
    hdr::Colors colors{};
    bool valid() const {
        return (map==0 || map==2048 || map==4096) &&
               strength>=0 && strength<=150 && detail>=0 && detail<=100 && colors.valid();
    }
    bool operator==(Settings other) const {
        return map==other.map && strength==other.strength && detail==other.detail && colors.pack()==other.colors.pack();
    }
};

template<class Char> bool isWorld(const Char *name, int length) {
    // The Cage, fields and battles. In particular, leave default, dark_gameplay
    // and picturebooks (pb_...) alone even if they use the scene camera.
    if (!name || length!=8) return false;
    if (!((name[0]=='t' && name[1]=='w') || (name[0]=='f' && name[1]=='d') ||
          (name[0]=='b' && name[1]=='g'))) return false;
    for (int i=2;i<length;++i) if (name[i]<'0' || name[i]>'9') return false;
    return true;
}

// Keep each property ID and its adjustment together across the player/engine
// boundary. A zero word bypasses the adjustment, including at game defaults.
struct ShaderState {
    std::atomic<uint64_t> cast{}, darks{}, hueSatCon{}, filter{};

    void configure(int shadowData, int inverseGamma, int hsv, int colorFilter, Settings s) {
        auto pack=[](int id,int value,int neutral) -> uint64_t {
            if (id<0 || value==neutral) return 0;
            return uint64_t(uint32_t(id))<<32 | uint32_t(value+1);
        };
        cast.store(pack(shadowData,s.strength,100),std::memory_order_relaxed);
        const auto c=s.colors;
        darks.store(pack(inverseGamma,s.detail | (c.midtones<<8),100<<8),std::memory_order_relaxed);
        auto grade=[](hdr::Colors v){return v.saturation | ((v.hue+180)<<8) | (v.contrast<<17);};
        hueSatCon.store(pack(hsv,grade(c),grade({})),std::memory_order_relaxed);
        filter.store(pack(colorFilter,c.warmth+100,100),std::memory_order_relaxed);
    }

    // LWRP records the light strength and grading vectors every frame. Adjust
    // a copy so the scene's original animation and other cameras keep working.
    template<bool Global> void setVector(void *fn,void *target,int id,void *input) const {
        auto set=reinterpret_cast<void(*)(void *,int,void *)>(fn);
        if (!input) return set(target,id,input);
        auto match=[id](uint64_t w){return w && uint32_t(w>>32)==uint32_t(id);};
        auto word=(Global?cast:darks).load(std::memory_order_relaxed);
        enum { Gamma, Grade, Warmth } operation=Gamma;
        if constexpr (!Global) {
            if (!match(word)) {
                word=hueSatCon.load(std::memory_order_relaxed);
                operation=Grade;
            }
            if (!match(word)) {
                word=filter.load(std::memory_order_relaxed);
                operation=Warmth;
            }
        }
        if (!match(word)) return set(target,id,input);
        const int amount=int(uint32_t(word))-1;
        alignas(16) float value[4];
        std::memcpy(value,input,sizeof value);
        if constexpr (Global) {
            // _MainLightShadowData.x is the scene's shadow attenuation, 0..1.
            if (value[0]>=0.f && value[0]<=1.f)
                value[0]=std::min(1.f,value[0]*(amount*.01f));
        } else if (operation==Grade) {
            // Hue is measured in turns. Preserve the scene artist's starting
            // adjustments, even when the controls are changed while playing.
            value[0]+=float(((amount>>8)&511)-180)/360.f;
            if (value[0]>.5f) value[0]-=1.f;
            if (value[0]<-.5f) value[0]+=1.f;
            value[1]*=(amount&255)*.01f;
            value[2]*=(amount>>17)*.01f;
        } else if (operation==Warmth) {
            float offset=(amount-100)*.0025f;
            value[0]*=1.f+offset;
            value[1]*=1.f-offset*(.2126f-.0722f)/.7152f;
            value[2]*=1.f-offset;
        } else {
            // _InvGamma drives the game's own grading LUT. A slightly lower
            // exponent opens near-black detail while preserving black and white.
            float exponent=(1.f-(amount&255)*.0016f)*(1.f-((amount>>8)-100)*.004f);
            for (int i=0;i<3;++i)
                if (value[i]>0.f && std::isfinite(value[i])) value[i]*=exponent;
        }
        set(target,id,value);
    }
};

extern ShaderState shader;
using Resolve = void *(*)(const char *);
void update(Settings settings, int handle, bool world, Resolve engine);
}
