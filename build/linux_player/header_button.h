#pragma once
#include <atomic>
#include <cstdint>

struct BunkerViewPort;
namespace linux_header {
void install(BunkerViewPort &view,uintptr_t tapAddress);
void installArena(uintptr_t open,uintptr_t row);
void arenaTap(unsigned row,void *target);
void battleUpdate(void *presenter);
void prepare();
void tap(void *row);
void start(void *row);
void update(void *row);
inline std::atomic<void *> startMethod{},updateMethod{},battleMethod{};
using Step=void (*)(void *);
inline Step after(void *method) {
    if (method==updateMethod.load(std::memory_order_acquire)) return update;
    if (method==startMethod.load(std::memory_order_acquire)) return start;
    if (method==battleMethod.load(std::memory_order_acquire)) return battleUpdate;
    return nullptr;
}
}
