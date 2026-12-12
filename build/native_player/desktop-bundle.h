#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>

// Every byte is overwritten by a successful read. Avoid zeroing up to 256 MiB
// first, and let the caller release the input as soon as the worker owns it.
struct DesktopBundle {
    static constexpr size_t limit = 256U << 20;
    static constexpr int chunk = 256 * 1024;
    std::unique_ptr<unsigned char[]> data;
    size_t size = 0;

    DesktopBundle() = default;
    explicit DesktopBundle(size_t n) : data(new unsigned char[n]), size(n) {}

    static DesktopBundle file(const std::filesystem::path &path, size_t minimum) {
        std::ifstream input(path, std::ios::binary | std::ios::ate);
        const std::streamoff n = input.tellg();
        char header[8];
        if (n < std::streamoff((std::max)(minimum, sizeof(header))) || n > std::streamoff(limit)) return {};
        input.seekg(0);
        if (!input.read(header, sizeof(header)) || std::memcmp(header, "UnityFS", sizeof(header))) return {};
        DesktopBundle bytes{size_t(n)};
        std::memcpy(bytes.data.get(), header, sizeof(header));
        if (!input.read(reinterpret_cast<char *>(bytes.data.get()) + sizeof(header), n - sizeof(header))) return {};
        return bytes;
    }

    // Managed Read can return a partial chunk, including a split header.
    template<class Read> static DesktopBundle stream(size_t length, const void *pinned, Read read) {
        if (length < 8 || length > limit) return {};
        DesktopBundle bytes(length);
        for (size_t offset = 0; offset < length;) {
            const int want = int((std::min<size_t>)(length - offset, chunk));
            const int got = read(want);
            if (got <= 0 || got > want) throw std::runtime_error("incomplete managed bundle stream");
            std::memcpy(bytes.data.get() + offset, pinned, got);
            if (offset < 8 && offset + got >= 8 && std::memcmp(bytes.data.get(), "UnityFS", 8)) return {};
            offset += got;
        }
        return bytes;
    }
};

// Keep both native loaders and desktop_bundles.py on the same cache keys.
inline std::string desktopBundleKey(const unsigned char (&digest)[32], uint32_t crc) {
    constexpr char hex[] = "0123456789abcdef";
    std::string key(73, '-');
    for (unsigned i = 0; i < 32; ++i) {
        key[2*i] = hex[digest[i] >> 4];
        key[2*i+1] = hex[digest[i] & 15];
    }
    for (unsigned i = 0; i < 8; ++i)
        key[72-i] = hex[(crc >> (4*i)) & 15];
    return key;
}

inline std::string convertedBundleKey(const std::string &key) {
    constexpr char moonClue[] = "385ce9591e9b8414b86679689bd05c2474a532964f1a373486067fa5dcb953b1-";
    constexpr char guardianSoldier[] = "3f6acbdb0d2932cee23909f78d5f123526963323fcd7af9f1f78ee601bf760b9-";
    if (key.compare(0, sizeof(moonClue)-1, moonClue) == 0) return key + ".waypoint1";
    if (key.compare(0, sizeof(guardianSoldier)-1, guardianSoldier) == 0) return key + ".layout1";
    return key;
}
