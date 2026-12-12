// Run in a temporary directory. Simulate a managed stream whose Read calls
// can split the UnityFS header and return fewer bytes than requested.
#include "../asset_bundles.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;
using P = void *;
static std::string bytes = std::string("UnityFS\0", 8) + std::string(524288, 'x');
static std::string loaded;
static std::vector<char> pinned;
static int64_t position;
static int handles;
static bool failRead;

extern "C" {
P il2cpp_get_corlib() { return nullptr; }
P il2cpp_class_from_name(P, const char *, const char *) { return nullptr; }
P il2cpp_object_get_class(P p) { return p; }
P il2cpp_class_get_method_from_name(P, const char *name, int) { return const_cast<char *>(name); }
P il2cpp_object_get_virtual_method(P, P method) { return method; }
P il2cpp_object_unbox(P p) { return p; }
P il2cpp_array_new(P, size_t size) { pinned.resize(size); return pinned.data(); }
uint32_t il2cpp_array_object_header_size() { return 0; }
uint32_t il2cpp_gchandle_new(P, bool) { ++handles; return 1; }
void il2cpp_gchandle_free(uint32_t token) { assert(token == 1); --handles; }
P il2cpp_string_new(const char *value) { loaded = value; return &loaded; }
const char16_t *il2cpp_string_chars(P p) { return static_cast<std::u16string *>(p)->data(); }
int32_t il2cpp_string_length(P p) { return static_cast<std::u16string *>(p)->size(); }
P il2cpp_runtime_invoke(P target, P stream, P *args, P *error) {
    std::string_view method(static_cast<char *>(target));
    static uint8_t seekable = 1;
    static int64_t length = bytes.size();
    static int got;
    if (method == "get_CanSeek") return &seekable;
    if (method == "get_Position") return &position;
    if (method == "get_Length") return &length;
    if (method == "set_Position") {
        position = *static_cast<int64_t *>(args[0]);
        return nullptr;
    }
    assert(method == "Read" && handles == 1);
    if (failRead && position) { *error = stream; return nullptr; }
    got = std::min(*static_cast<int *>(args[2]), position ? 17003 : 5);
    assert(position + got <= length && size_t(got) <= pinned.size());
    std::memcpy(pinned.data(), bytes.data() + position, got);
    position += got;
    return &got;
}
}

static P loadFile(P path, uint32_t crc, uint64_t offset) {
    if (path == &loaded) assert(!crc && !offset && fs::is_regular_file(loaded));
    return path;
}
static P loadStream(P stream, uint32_t, uint32_t) { return stream; }

int main() {
    const auto root = fs::current_path();
    const auto cache = root / "reincomp/linux-bundles-v1";
    fs::create_directories(cache);
    setenv("XDG_CACHE_HOME", root.c_str(), 1);
    setenv("PATH", "", 1); // A hit must work even without a Python worker.
    auto dest = cache / "872f6bd58f1f8fc9f2433356e3b4c9d70578fdc601cf4acfe1d440116412ede6-0102030f.linuxbundle";
    std::ofstream(dest) << "converted";
    std::ofstream("input.bundle", std::ios::binary) << bytes;
    std::u16string path = u"input.bundle";
    LinuxAssetBundles loader;
    auto find = [](const char *) { return reinterpret_cast<P>(loadFile); };
    auto file = loader.bind("UnityEngine.AssetBundle::LoadFromFile_Internal", reinterpret_cast<P>(loadFile), find);
    auto stream = loader.bind("UnityEngine.AssetBundle::LoadFromStreamAsyncInternal", reinterpret_cast<P>(loadStream), find);
    auto load = [](const auto &bridge, P source, uint32_t crc = 0x0102030f, uint64_t offset = 0) {
        State s{};
        s.gpr.x0.qword = reinterpret_cast<uintptr_t>(source);
        s.gpr.x1.qword = crc;
        s.gpr.x2.qword = offset;
        bridge(s);
        assert(!handles && !position);
        return reinterpret_cast<P>(s.gpr.x0.qword);
    };
    assert(load(file, &path) == &loaded && loaded == dest);
    assert(load(stream, &bytes) == &loaded && loaded == dest);
    assert(load(file, &path, 0x0102030f, 8) == &path);
    std::fprintf(stderr, "Exercising expected missing worker and stream errors\n");
    assert(load(file, &path, 0) == &path);
    failRead = true;
    assert(load(stream, &bytes) == &bytes);
    failRead = false;
    bytes.back() = 'y';
    assert(load(stream, &bytes) == &bytes);
    fs::remove(dest);
    assert(load(file, &path) == &path);
}
