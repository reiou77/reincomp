#pragma once

#include "real_time_arena.h"
#include "real_time_camera.h"

namespace bunker::battle {

// A short pulse runs on wall time so even a near-stop has a fixed end.
// Yield immediately if the game changes speed itself (pause, scenes, etc).
struct Tempo {
    Unity u{};
    Object read{}, write{};
    uint64_t until = 0;
    float prior = 1, applied = 0;
    bool initialized = false;
    void release() {
        if (!applied) return;
        if (u.value<float>(u.call(read))==applied) u.set(write,nullptr,prior);
        applied=0;
    }
    void pulse(Resolve api,Log log,uint64_t now,float rate,int ms) {
        if (!initialized) {
            initialized=true;
            if (!u.init(api,log)) return;
            auto time=u.klass("UnityEngine","Time");
            read=u.method(time,"get_timeScale");
            write=u.method(time,"set_timeScale",1);
        }
        release();
        prior=u.value<float>(u.call(read));
        if (prior<.95f || prior>1.05f || u.failed) return;
        until=now+ms;
        applied=prior*rate;
        u.set(write,nullptr,applied);
        if (u.report && std::getenv("REINCOMP_TRACE_REAL_TIME")) {
            char line[96];
            std::snprintf(line,sizeof line,"Real-time battles: tempo %.2f for %d ms",applied,ms);
            u.report(line);
        }
    }
};

// Inputs, scene updates and camera callbacks run on the Unity thread.
// Only copy values from the order conductor. Never retain a guest pointer.
struct Scene {
    View view;
    Arena arena;
    CameraRig rig;
    Tempo tempo;
    Display state;
    uint64_t received = 0, lateAt = 0;
    uint64_t bridgeUntil = 0;
    unsigned lastWave=0;
    int impact=-1, perfect=-1;
    bool ending=false;
    bool touch = false;

    void update(const Display *data,uint64_t now,MotionSample *motion=nullptr) {
        if (motion) *motion=active(now) ? arena.motion : MotionSample{};
        if (!data && state.wave && state.cleared && state.transitioning)
            bridgeUntil=now+6000;
        if (data && data->wave) {
            if (data->wave!=lastWave) {
                impact=perfect=-1;
                ending=false;
                lastWave=data->wave;
            }
            bridgeUntil=0;
        }
        state=data ? *data : Display{};
        received=now;
    }

    bool active(uint64_t now) const {
        return state.wave && state.player && now-received<=250;
    }

    void render(Resolve api,Log log,uint64_t now) {
        if (now>=tempo.until || (!active(now) && !(bridgeUntil>now && tempo.applied>1))) tempo.release();
        if (!active(now)) {
            arena.stopBasic();
            arena.stopStep();
            if (!state.wave) {
                arena.restore();
                if (now>=bridgeUntil) {
                    rig.wave=lastWave=0;
                    rig.posed=false;
                }
            }
            view.hide();
            return;
        }
        if (state.cleared && !ending) {
            ending=true;
            if (state.finalWave) tempo.pulse(api,log,now,.44f,340);
            else if (state.transitioning) tempo.pulse(api,log,now,1.65f,3400);
        } else if (!ending && state.perfect && perfect!=state.perfectAt) {
            perfect=state.perfectAt;
            tempo.pulse(api,log,now,.4f,215);
        } else if (!ending && !tempo.applied && state.contactAt>=0 &&
                   state.contactAt!=impact && state.impactAge<=1 && state.warning<0) {
            impact=state.contactAt;
            tempo.pulse(api,log,now,.18f,state.impactStrength>1 ? 54 : 26);
        }
        if (arena.init(api,log)) arena.frame(state);
        if (view.init(api,log) && now-lateAt>250) view.render(state,touch);
    }

    void late(Resolve api,Log log,Object brain,uint64_t now,bool freeCamera=false) {
        if (!state.wave && now<bridgeUntil && !freeCamera && !rig.bridge(brain,view))
            bridgeUntil=0;
        if (!active(now) || !view.prepared) return;
        if (!freeCamera && rig.init(api,log)) rig.late(brain,state,view);
        view.render(state,touch);
        lateAt=now;
    }
};
} // namespace bunker::battle
