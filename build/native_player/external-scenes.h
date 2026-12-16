#pragma once
#include <atomic>
#include <mutex>
#include <vector>
#include "../../sdk/reincomp_scene.h"
#include "../../host/mod_story_input.h"

// Native packs register at startup. Publish complete descriptors together,
// including when the guest initializes on a worker before the first frame.
namespace external_scenes {
static std::vector<ReincompScene> pending, live;
static std::atomic<bool> published{false};
static std::mutex registration;

extern "C"
#ifdef _WIN32
__declspec(dllexport)
#else
__attribute__((visibility("default")))
#endif
int ReincompRegisterSceneV1(const ReincompScene *scene) {
    if (!scene || !scene->frame) return 0;
    std::lock_guard<std::mutex> guard(registration);
    for (const auto &r : pending) if (r.frame == scene->frame) return 0;
    pending.push_back(*scene);
    published.store(true, std::memory_order_release);
    return 1;
}

static bool input(const reincomp::stories::Input &i) {
    if (live.empty()) return false;
    ReincompSceneInput sample{i.width, i.height, i.x, i.y, i.dt,
        i.back, i.up, i.down, i.choose, i.click, i.left, i.right, i.slow, i.release,
        i.gamepad, i.inactive, i.vertical};
    for (const auto &scene : live) if (scene.input && scene.input(&sample)) return true;
    return false;
}

static void frame(const ReincompSceneHost &host) {
    if (published.load(std::memory_order_acquire)) {
        std::lock_guard<std::mutex> guard(registration);
        live = pending;
        published.store(false, std::memory_order_release);
    }
    for (const auto &scene : live) scene.frame(&host);
}
} // namespace external_scenes

#include "../../host/fields/desktop.h"
