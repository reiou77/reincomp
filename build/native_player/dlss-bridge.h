#pragma once
// The C interface of DlssBridge.dll. NVIDIA's NGX library is built for MSVC,
// so the bridge is compiled with MSVC and the MinGW-built Fsr31.dll calls it
// only through these plain C functions. Every function returns 0 on success
// and otherwise writes a reason into message.
#include <stddef.h>
#include <stdint.h>
#include <vulkan/vulkan.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DLSS_BRIDGE_VERSION 2u

// NVIDIA's render presets (NVSDK_NGX_DLSS_Hint_Render_Preset): K is DLSS 4's
// transformer model, NVIDIA's preset for the best image at Quality and DLAA.
#define DLSS_BRIDGE_PRESET_K 11u

typedef struct DlssBridgeImage {
    VkImage image;
    VkImageView view;
    VkFormat format;
    uint32_t width, height;
} DlssBridgeImage;

typedef struct DlssBridgeOpenDesc {
    uint32_t version;  // DLSS_BRIDGE_VERSION
    const wchar_t *dataPath;     // writable folder for NGX logs and its cache
    const wchar_t *runtimePath;  // folder holding the DLSS runtime
    VkInstance instance;
    VkPhysicalDevice gpu;
    VkDevice device;
    PFN_vkGetInstanceProcAddr getInstanceProc;
    PFN_vkGetDeviceProcAddr getDeviceProc;
    VkCommandBuffer commands;  // recording; the feature is created in it
    uint32_t renderWidth, renderHeight, outputWidth, outputHeight;
    uint32_t depthInverted;
    uint32_t preset;  // a DLSS_BRIDGE_PRESET_ value, used at every quality and for DLAA
} DlssBridgeOpenDesc;

typedef struct DlssBridgeFrame {
    DlssBridgeImage color, depth, motion, output;
    float jitterX, jitterY;        // render pixels the jitter moved the picture by
    float motionScaleX, motionScaleY;
    float elapsedMs;
    uint32_t reset;
} DlssBridgeFrame;

// Extensions NGX needs on the instance and device. The arrays stay valid
// while the bridge is loaded. Callable before DlssBridgeInit.
typedef int (*PFN_DlssBridgeExtensions)(uint32_t *instanceCount, const char *const **instance,
                                        uint32_t *deviceCount, const char *const **device,
                                        char *message, size_t size);
// Initialises NGX for the device, checks that DLSS runs on it and creates the
// feature. Writes the DLSS runtime version, e.g. "310.9.16", into version.
typedef int (*PFN_DlssBridgeOpen)(const DlssBridgeOpenDesc *open, char *version, size_t versionSize,
                                  char *message, size_t size);
typedef int (*PFN_DlssBridgeEvaluate)(VkCommandBuffer commands, const DlssBridgeFrame *frame,
                                      char *message, size_t size);
// Releases the feature and shuts NGX down for the device. The device must be idle.
typedef void (*PFN_DlssBridgeClose)(VkDevice device);

#ifndef _WIN32
int DlssBridgeExtensions(uint32_t *, const char *const **, uint32_t *, const char *const **, char *, size_t);
int DlssBridgeOpen(const DlssBridgeOpenDesc *, char *, size_t, char *, size_t);
int DlssBridgeEvaluate(VkCommandBuffer, const DlssBridgeFrame *, char *, size_t);
void DlssBridgeClose(VkDevice);
#endif

#ifdef __cplusplus
}
#endif
