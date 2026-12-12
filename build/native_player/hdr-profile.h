#pragma once
#include <atomic>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <string_view>
#include <utility>

namespace hdr {
// Unity's scene LUT also works on software renderers and SDR displays.
// Keep a single atomic snapshot for the window, game and render threads.
struct Colors {
    int saturation=100, hue=0, warmth=0, contrast=100, midtones=100;
    uint64_t pack() const {
        return uint64_t(saturation) | (uint64_t(hue+180)<<8) | (uint64_t(warmth+100)<<17)
            | (uint64_t(contrast)<<25) | (uint64_t(midtones)<<33);
    }
    static Colors unpack(uint64_t v) {
        return {int(v&255),int(v>>8&511)-180,int(v>>17&255)-100,int(v>>25&255),int(v>>33&255)};
    }
    bool valid() const {
        return saturation>=0 && saturation<=200 && hue>=-180 && hue<=180 &&
               warmth>=-100 && warmth<=100 && contrast>=50 && contrast<=150 &&
               midtones>=50 && midtones<=150;
    }
};
struct Levels {
    int peak=400, paper=160, ui=140;
    int color=100, hue=0, warmth=0, contrast=100, midtones=100;
    Colors colors() const { return {color,hue,warmth,contrast,midtones}; }
    bool valid() const {
        return peak>=400 && peak<=4000 && paper>=80 && paper<=400 &&
               ui>=80 && ui<=400 && colors().valid();
    }
    bool read(const char *value);
};

inline bool Levels::read(const char *value) {
    if (!value) return false;
    Levels parsed{};
    int *fields[] = {&parsed.peak, &parsed.paper, &parsed.ui, &parsed.color,
                     &parsed.hue, &parsed.warmth, &parsed.contrast, &parsed.midtones};
    const char *end = value + std::string_view(value).size();
    int count = 0;
    for (int *field : fields) {
        auto result = std::from_chars(value,end,*field);
        if (result.ec != std::errc{}) return false;
        ++count;
        if (result.ptr == end) {
            // Previous launchers sent just the three brightness values, then saturation.
            if ((count != 3 && count != 4 && count != 8) || !parsed.valid()) return false;
            *this = parsed;
            return true;
        }
        if (*result.ptr != ',') return false;
        value = result.ptr+1;
    }
    return false;
}

// A running HDR presenter grades its own linear-light result. In SDR, on
// fallback, or during F9 comparison, apply the controls in Unity instead.
inline std::atomic<bool> presenting{};
inline std::atomic<uint64_t> &sceneProfile() {
    static std::atomic<uint64_t> value{[] {
        Levels initial;
        if (!initial.read(std::getenv("REINCOMP_HDR")))
            initial.read(std::getenv("REINCOMP_SCENE_COLOR"));
        return initial.colors().pack();
    }()};
    return value;
}
inline Colors sceneColors() {
    return presenting.load() ? Colors{} : Colors::unpack(sceneProfile().load());
}

// Do not wait for presentation, a monitor change or a window resize to
// complete before acknowledging a save in Bunker.
inline std::mutex settingsLock;
inline std::optional<Levels> pendingLevels;
inline bool updateLevels(Levels levels) {
    if (!levels.valid()) return false;
    std::lock_guard<std::mutex> guard(settingsLock);
    sceneProfile().store(levels.colors().pack());
    pendingLevels=levels;
    return true;
}
inline std::optional<Levels> takeLevels() {
    std::lock_guard<std::mutex> guard(settingsLock);
    return std::exchange(pendingLevels,std::nullopt);
}
}
