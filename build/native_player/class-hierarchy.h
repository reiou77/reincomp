#pragma once
#include <array>
#include <cstdint>

namespace class_hierarchy {
// Unity asks the same questions about components and UI interfaces every
// frame. Class metadata lives for the IL2CPP domain. Only the thread that
// initialised that domain uses this cache, and clears it on initialisation.
// HasParent includes the class itself, unlike IsSubclassOf.
enum class Query : uint8_t { Subclass, SubclassOrInterface, HasParent };

class Cache {
    struct Check {
        const void *type = nullptr, *parent = nullptr;
        Query query{};
        bool result = false;
    };
    std::array<Check, 512> checks{};
public:
    template <class Original> bool check(const void *type, const void *parent, Query query, Original &&original) {
        if (!type || !parent) return original();
        const auto t = reinterpret_cast<uintptr_t>(type) >> 3, p = reinterpret_cast<uintptr_t>(parent) >> 3;
        auto &slot = checks[(t ^ (t >> 9) ^ (p * 31) ^ (p >> 7) ^ uintptr_t(query)) % checks.size()];
        if (slot.type == type && slot.parent == parent && slot.query == query) return slot.result;
        // The original also prepares the hierarchy on first use.
        const bool result = original();
        slot = {type, parent, query, result};
        return result;
    }
    void clear() { checks.fill({}); }
};
}
