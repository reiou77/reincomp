#include "../desktop-bundle.h"
#include <cassert>
#include <vector>

static void reads() {
    const std::string source = std::string("UnityFS\0", 8) + std::string(DesktopBundle::chunk + 21, 'x');
    const auto file = std::filesystem::path("bundle.fixture");
    assert(!DesktopBundle::file(file, 8).data);
    std::ofstream(file, std::ios::binary) << "UnityFS";
    assert(!DesktopBundle::file(file, 8).data);
    std::ofstream(file, std::ios::binary) << source.substr(0, 8);
    assert(DesktopBundle::file(file, 8).size == 8);
    assert(!DesktopBundle::file(file, 16).data);
    std::ofstream(file, std::ios::binary) << source;
    auto whole = DesktopBundle::file(file, 16);
    assert(whole.size == source.size() && !std::memcmp(whole.data.get(), source.data(), source.size()));
    std::ofstream(file, std::ios::binary) << "UnityFSx" << source;
    assert(!DesktopBundle::file(file, 8).data);
    std::filesystem::remove(file);

    std::vector<char> pinned(DesktopBundle::chunk);
    size_t offset = 0;
    auto stream = DesktopBundle::stream(source.size(), pinned.data(), [&](int want) {
        assert(want <= DesktopBundle::chunk && offset + want <= source.size());
        const int got = offset ? want : 3;
        std::memcpy(pinned.data(), source.data() + offset, got);
        offset += got;
        return got;
    });
    assert(stream.size == source.size() && !std::memcmp(stream.data.get(), source.data(), source.size()));
    int calls = 0;
    auto invalid = [&](int) { ++calls; pinned[0] = 'X'; return 8; };
    assert(!DesktopBundle::stream(7, pinned.data(), invalid).data);
    assert(!DesktopBundle::stream(DesktopBundle::limit + 1, pinned.data(), invalid).data);
    assert(!DesktopBundle::stream(source.size(), pinned.data(), invalid).data && calls == 1);
    for (int bad : {0, -1, 17}) {
        try {
            DesktopBundle::stream(16, pinned.data(), [&](int) { return bad; });
            assert(false);
        } catch (const std::runtime_error &) {}
    }
}

int main() {
    reads();
    unsigned char digest[32]{};
    for (unsigned i = 0; i < 32; ++i) digest[i] = i * 8;
    digest[31] = 255;
    const std::string base = "0008101820283038404850586068707880889098a0a8b0b8c0c8d0d8e0e8f0ff-";
    assert(desktopBundleKey(digest, 0) == base + "00000000");
    assert(desktopBundleKey(digest, 0xfedcba98) == base + "fedcba98");
    assert(convertedBundleKey(base + "00001234") == base + "00001234");

    const std::string clue = "385ce9591e9b8414b86679689bd05c2474a532964f1a373486067fa5dcb953b1-00000000";
    const std::string soldier = "3f6acbdb0d2932cee23909f78d5f123526963323fcd7af9f1f78ee601bf760b9-12345678";
    assert(convertedBundleKey(clue) == clue + ".waypoint1");
    assert(convertedBundleKey(soldier) == soldier + ".layout1");
    const auto folder = std::filesystem::path("external-files");
    std::filesystem::create_directory(folder);
    const auto first = std::string(64,'a') + ".bundle", last = std::string(64,'b') + ".bundle";
    const auto index = std::filesystem::path("external-bundles.tsv");
    std::ofstream(index) << clue.substr(0,64) << "\t" << first << "\n"
                         << clue.substr(0,64) << "\t" << last << "\n";
    std::ofstream(folder/first) << "first";
    std::ofstream(folder/last) << "last";
    const ModBundles mods(index);
    assert(mods.replacement(convertedBundleKey(clue)+".winbundle") == folder/last);
    assert(mods.replacement(clue+".linuxbundle") == folder/last);
    assert(mods.replacement(soldier+".winbundle").empty());
    std::filesystem::remove(folder/last);
    assert(mods.replacement(clue+".winbundle").empty());
    std::filesystem::remove(folder/first);
    std::filesystem::remove(folder);
    std::filesystem::remove(index);
}
