#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string_view>
#include <thread>
#include <unistd.h>
#include "../../build/native_player/tests/mock-lighting.h"

void applyLinuxDisplay();

namespace {
float elapsed=1.f/30, physics=1.f/30;
int target=30;
}

// No live Unity domain or frame-rate statics are present in this test.
namespace recomp {
void ReadGuestMemory(void *out,uintptr_t,size_t size) { std::memset(out,0,size); }
void WriteGuestMemory(uintptr_t,const void *,size_t) { assert(false); }
}
extern "C" {
void *il2cpp_class_get_parent(void *) { return nullptr; }
void *il2cpp_class_get_method_from_name(void *,const char *,int) { return nullptr; }
void *il2cpp_runtime_invoke(void *,void *,void **,void **) { return nullptr; }
const char16_t *il2cpp_string_chars(void *name) { return static_cast<const char16_t *>(name); }
int32_t il2cpp_string_length(void *) { return 8; }
}

extern "C" void *il2cpp_resolve_icall(const char *name) {
    const std::string_view key=name;
    if (key=="UnityEngine.SceneManagement.SceneManager::GetActiveScene_Injected")
        return reinterpret_cast<void *>(+[](int *handle){*handle=4;});
    if (key=="UnityEngine.SceneManagement.Scene::GetNameInternal")
        return reinterpret_cast<void *>(+[](int)->void *{return const_cast<char16_t *>(u"tw004004");});
    if (key=="UnityEngine.Application::get_targetFrameRate") return reinterpret_cast<void *>(+[]{return target;});
    if (key=="UnityEngine.Application::set_targetFrameRate") return reinterpret_cast<void *>(+[](int hz){target=hz;});
    if (key=="UnityEngine.Time::get_unscaledDeltaTime") return reinterpret_cast<void *>(+[]{return elapsed;});
    if (key=="UnityEngine.Time::get_fixedDeltaTime") return reinterpret_cast<void *>(+[]{return physics;});
    if (key=="UnityEngine.Time::set_fixedDeltaTime") return reinterpret_cast<void *>(+[](float step){physics=step;});
    return lighting_test::resolve(name);
}

int main() {
    char path[]="/tmp/reincomp-field-timing-XXXXXX";
    int fd=mkstemp(path);
    assert(fd>=0);
    close(fd);
    setenv("REINCOMP_DISPLAY_FILE",path,1);
    std::ofstream(path) << "mode=windowed\nfps=120\nshadow_map=2048\nshadow_strength=115\nshadow_detail=30\n";

    auto walk=[](int frames,int fps) {
        elapsed=1.f/fps;
        float distance=0;
        for (int frame=0;frame<frames;++frame) {
            applyLinuxDisplay();
            distance+=physics;
        }
        return distance;
    };
    // A one-second walk at a steady 120 FPS and another with missed frames.
    assert(std::abs(walk(120,120)-1.f)<0.00001f && target==120);
    assert(lighting_test::atlas==2048);
    float distance=walk(60,120);
    distance+=walk(30,60);
    assert(std::abs(distance-1.f)<0.00001f);

    std::this_thread::sleep_for(std::chrono::milliseconds(510));
    std::ofstream(path) << "mode=windowed\nfps=30\n";
    assert(std::abs(walk(30,30)-1.f)<0.00001f && target==30 && physics==1.f/30);
    assert(lighting_test::atlas==1024);
    std::remove(path);
}
