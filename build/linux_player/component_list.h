#pragma once
#include "../../game/guest.h"
// Unity 2019's GetComponentsForListInternal (Component.GetComponents(Type, List<T>))
// clears the entire unused capacity of the output List<T>, one
// il2cpp_gc_wbarrier_set_field per slot. Unity UI pools these lists, so one
// large query (a 4-star costume emblem's prefab, a long menu) leaves a pooled
// list with a large capacity, and every later query that gets it clears all of
// it again: Graphic.Raycast asks for each graphic under the pointer every frame.
// On Linux each of those stores is a call into the IL2CPP module, and the menus
// slowed to a slideshow after a few 4-star summons until the game restarted.
// The Windows player avoids the same loop (runtime-adapter.cpp,
// fillLargeComponentList); these are its rules.
#include "../native_player/unity-object.h"
#include <cstddef>
#include <cstdint>

namespace component_list {
using P = void *;
// The List<T> and one-dimensional reference array layouts of the Global 3.7.1 IL2CPP.
struct Array { P klass, monitor, bounds; size_t length; };
struct List { P klass, monitor; Array *items; int32_t size; uint32_t version; };

struct Engine {
    P (*gameObject)(P component);                     // UnityEngine.Component::get_gameObject
    Array *(*components)(P gameObject, P type, uint8_t useSearchTypeAsArrayReturnType, uint8_t recursive,
                         uint8_t includeInactive, uint8_t reverse, P resultList); // GameObject::GetComponentsInternal
    P (*first)(P gameObject, P type);                 // GameObject::TryGetComponentInternal, or null
    void (*store)(Array *array, P *slot, P value);    // a managed reference store
};

// Unity UI's calls that only query interfaces, by their return addresses in the
// game code. Other lists can hold null entries for missing scripts, which a
// single-component lookup cannot count.
inline bool interfaceQuery(uint64_t caller) {
    return caller == GAME_PC(844f4e38) || caller == GAME_PC(844f5c04)   // ILayoutGroup, ILayoutController
        || caller == GAME_PC(83d33400) || caller == GAME_PC(83d32670);  // IMeshModifier, IMaterialModifier
}

// Fills the list as Unity does when its backing array has more than 64 slots,
// touching only the slots the result and the previous Count use. False leaves
// the call to Unity (a small list, a destroyed component, or a result that
// needs a larger array).
inline bool fill(const Engine &engine, P owner, P type, P destination, bool uiInterface) {
    auto list = static_cast<List *>(destination);
    if (!list || !list->items || list->items->length <= 64 || !type || !nativeUnityObjectAlive(owner)) return false;
    // Use the engine's own single-object search, including interface matches
    // and component ordering. Leave capacity growth to the ordinary list path.
    P object = engine.gameObject(owner);
    if (!object) return false;
    auto slots = reinterpret_cast<P *>(list->items + 1);
    int count = 0;
    // UI layout and graphic updates usually find no components implementing their
    // interface. Unity's single-component query reports that without an array.
    if (!uiInterface || !engine.first || engine.first(object, type)) {
        Array *result = engine.components(object, type, true, false, true, false, nullptr);
        if (!result || result->length > list->items->length) return false;
        count = static_cast<int>(result->length);
        auto matches = reinterpret_cast<P *>(result + 1);
        for (int i = 0; i < count; ++i) engine.store(list->items, slots + i, matches[i]);
    }
    // Slots beyond the old Count are already empty. Clear only live references
    // displaced by the query, keeping both the list and its backing array.
    for (int i = count; i < list->size; ++i) engine.store(list->items, slots + i, nullptr);
    list->size = count;
    ++list->version;
    return true;
}
}
