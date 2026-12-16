#ifndef REINCOMP_MOD_H
#define REINCOMP_MOD_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define REINCOMP_MOD_API 1
#ifdef _WIN32
#define REINCOMP_EXPORT __declspec(dllexport)
#else
#define REINCOMP_EXPORT __attribute__((visibility("default")))
#endif

/* All addresses are for the running edition's ARM64 guest. The register
   snapshot is borrowed for one callback, and changes to x/v are copied back. */
typedef struct {
    uint64_t pc, caller, x[8];
    uint8_t v[8][16];
} ReincompCall;

typedef struct {
    uint64_t address;
    int (*enter)(ReincompCall *); /* 0 continues, nonzero returns to caller */
} ReincompHook;

typedef struct {
    uint32_t wave, player, threat;
    int32_t warning, dodge_left, ready;
    int32_t attack, held, dodge, change, cycle;
} ReincompBattle;

typedef struct {
    uint32_t api;
    const char *region; /* "global" or "jp" */
    const char *id;
    const char *(*option)(const char *key); /* UTF-8, during init only */
    /* Only inside a guest callback on its calling thread. Up to six integer arguments. */
    uint64_t (*call)(uint64_t address, const uint64_t *args, size_t count);
    uint64_t (*symbol)(const char *il2cpp_export);
    void (*read)(void *destination, uint64_t address, size_t bytes);
    void (*write)(uint64_t address, const void *source, size_t bytes);
} ReincompHost;

typedef struct {
    const ReincompHook *hooks;
    size_t count;
    void (*battle)(ReincompBattle *); /* optional real-time input filter */
} ReincompMod;

/* Return zero to decline. The host copies the descriptor and hooks at once. */
REINCOMP_EXPORT int reincomp_init(const ReincompHost *host, ReincompMod *out);
#ifdef __cplusplus
}
#endif
#endif
