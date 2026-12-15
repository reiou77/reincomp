// NVIDIA DLSS Super Resolution. Linux links this into the upscaler plugin directly.
// Built with MSVC against NVIDIA's NGX static library (nvsdk_ngx_s.lib),
// which the release fetches from NVIDIA's DLSS SDK at its pinned version.
// Fsr31.dll loads this file only when the player chose DLSS.
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#define DLSS_EXPORT __declspec(dllexport)
#else
#define DLSS_EXPORT
#endif
#include "dlss-bridge.h"
#include <nvsdk_ngx_vk.h>
#include <nvsdk_ngx_helpers_vk.h>
#include <cstdio>
#include <cstring>
#include <string>

static_assert(DLSS_BRIDGE_PRESET_K == NVSDK_NGX_DLSS_Hint_Render_Preset_K, "DLSS preset K changed its value");

namespace {
// A project ID for applications without an NVIDIA application ID.
const char *const project = "6e2a3b51-4c9f-4b8e-9d3a-7c1f0e5a2b84";
NVSDK_NGX_Parameter *parameters;
NVSDK_NGX_Handle *feature;
VkDevice initialized;

int fail(char *message, size_t size, const char *what, NVSDK_NGX_Result result = NVSDK_NGX_Result_Fail) {
    if (message && size) std::snprintf(message, size, "%s (0x%08x)", what, unsigned(result));
    return 1;
}

NVSDK_NGX_Resource_VK resource(const DlssBridgeImage& image, bool writable) {
    return NVSDK_NGX_Create_ImageView_Resource_VK(image.view, image.image, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
                                                  image.format, image.width, image.height, writable);
}

void fileVersion(const wchar_t *folder, char *out, size_t size) {
    if (!out || !size) return;
#ifndef _WIN32
    (void)folder;
    std::snprintf(out, size, "%s", REINCOMP_DLSS_VERSION);
#else
    std::snprintf(out, size, "unknown");
    std::wstring path = std::wstring(folder) + L"\\nvngx_dlss.dll";
    DWORD ignored = 0, length = GetFileVersionInfoSizeW(path.c_str(), &ignored);
    if (!length) return;
    std::string block(length, '\0');
    VS_FIXEDFILEINFO *info = nullptr;
    UINT infoSize = 0;
    if (GetFileVersionInfoW(path.c_str(), 0, length, block.data()) &&
        VerQueryValueW(block.data(), L"\\", reinterpret_cast<void**>(&info), &infoSize) && info)
        std::snprintf(out, size, "%u.%u.%u", HIWORD(info->dwFileVersionMS), LOWORD(info->dwFileVersionMS),
                      HIWORD(info->dwFileVersionLS));
#endif
}

void shutdown() {
    if (feature) NVSDK_NGX_VULKAN_ReleaseFeature(feature);
    if (parameters) NVSDK_NGX_VULKAN_DestroyParameters(parameters);
    if (initialized) NVSDK_NGX_VULKAN_Shutdown1(initialized);
    feature = nullptr;
    parameters = nullptr;
    initialized = nullptr;
}
}

extern "C" DLSS_EXPORT int DlssBridgeExtensions(uint32_t *instanceCount, const char *const **instance,
                                                          uint32_t *deviceCount, const char *const **device,
                                                          char *message, size_t size) {
    unsigned int ic = 0, dc = 0;
    const char **ie = nullptr, **de = nullptr;
    const auto result = NVSDK_NGX_VULKAN_RequiredExtensions(&ic, &ie, &dc, &de);
    if (NVSDK_NGX_FAILED(result)) return fail(message, size, "NGX did not list its Vulkan extensions", result);
    *instanceCount = ic; *instance = ie;
    *deviceCount = dc; *device = de;
    return 0;
}

extern "C" DLSS_EXPORT int DlssBridgeOpen(const DlssBridgeOpenDesc *open, char *version, size_t versionSize,
                                                    char *message, size_t size) {
    if (!open || open->version != DLSS_BRIDGE_VERSION) return fail(message, size, "DLSS bridge version mismatch");
    if (initialized) return fail(message, size, "DLSS is already open");
    fileVersion(open->runtimePath, version, versionSize);
    const wchar_t *paths[] = {open->runtimePath};
    NVSDK_NGX_FeatureCommonInfo common{};
    common.PathListInfo.Path = paths;
    common.PathListInfo.Length = 1;
    common.LoggingInfo.MinimumLoggingLevel = NVSDK_NGX_LOGGING_LEVEL_OFF;
    auto result = NVSDK_NGX_VULKAN_Init_with_ProjectID(project, NVSDK_NGX_ENGINE_TYPE_CUSTOM, "reincomp",
        open->dataPath, open->instance, open->gpu, open->device, open->getInstanceProc, open->getDeviceProc, &common);
    if (NVSDK_NGX_FAILED(result)) return fail(message, size, "NGX could not start on this GPU", result);
    initialized = open->device;
    result = NVSDK_NGX_VULKAN_GetCapabilityParameters(&parameters);
    if (NVSDK_NGX_FAILED(result)) { shutdown(); return fail(message, size, "NGX capabilities unavailable", result); }
    int available = 0, needsDriver = 0;
    NVSDK_NGX_Parameter_GetI(parameters, NVSDK_NGX_Parameter_SuperSampling_NeedsUpdatedDriver, &needsDriver);
    if (needsDriver) { shutdown(); return fail(message, size, "DLSS needs a newer NVIDIA driver"); }
    result = NVSDK_NGX_Parameter_GetI(parameters, NVSDK_NGX_Parameter_SuperSampling_Available, &available);
    if (NVSDK_NGX_FAILED(result) || !available) {
        int init = 0;
        NVSDK_NGX_Parameter_GetI(parameters, NVSDK_NGX_Parameter_SuperSampling_FeatureInitResult, &init);
        shutdown();
        return fail(message, size, "DLSS is not available on this GPU", NVSDK_NGX_Result(init));
    }
    NVSDK_NGX_DLSS_Create_Params create{};
    create.Feature.InWidth = open->renderWidth;
    create.Feature.InHeight = open->renderHeight;
    create.Feature.InTargetWidth = open->outputWidth;
    create.Feature.InTargetHeight = open->outputHeight;
    // The render size is chosen by the player; DLSS accepts any size within its range.
    create.Feature.InPerfQualityValue = open->renderWidth >= open->outputWidth ? NVSDK_NGX_PerfQuality_Value_DLAA
                                                                                : NVSDK_NGX_PerfQuality_Value_MaxQuality;
    // The preset is a hint per quality mode, read when the feature is created.
    // Every mode gets the one asked for, so a runtime update that changes the
    // defaults does not change the picture.
    for (const char *mode : {NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_DLAA, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Quality,
                             NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Balanced, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Performance,
                             NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_UltraPerformance, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_UltraQuality})
        NVSDK_NGX_Parameter_SetUI(parameters, mode, open->preset);
    create.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_MVLowRes | NVSDK_NGX_DLSS_Feature_Flags_AutoExposure;
    if (open->depthInverted) create.InFeatureCreateFlags |= NVSDK_NGX_DLSS_Feature_Flags_DepthInverted;
    result = NGX_VULKAN_CREATE_DLSS_EXT1(open->device, open->commands, 1, 1, &feature, parameters, &create);
    if (NVSDK_NGX_FAILED(result)) { feature = nullptr; shutdown(); return fail(message, size, "DLSS feature creation failed", result); }
    return 0;
}

extern "C" DLSS_EXPORT int DlssBridgeEvaluate(VkCommandBuffer commands, const DlssBridgeFrame *frame,
                                                        char *message, size_t size) {
    if (!feature) return fail(message, size, "DLSS is not open");
    auto color = resource(frame->color, false), depth = resource(frame->depth, false);
    auto motion = resource(frame->motion, false), output = resource(frame->output, true);
    NVSDK_NGX_VK_DLSS_Eval_Params eval{};
    eval.Feature.pInColor = &color;
    eval.Feature.pInOutput = &output;
    eval.pInDepth = &depth;
    eval.pInMotionVectors = &motion;
    eval.InJitterOffsetX = frame->jitterX;
    eval.InJitterOffsetY = frame->jitterY;
    eval.InRenderSubrectDimensions = {frame->color.width, frame->color.height};
    eval.InReset = frame->reset ? 1 : 0;
    eval.InMVScaleX = frame->motionScaleX;
    eval.InMVScaleY = frame->motionScaleY;
    eval.InPreExposure = 1.f;
    eval.InExposureScale = 1.f;
    eval.InFrameTimeDeltaInMsec = frame->elapsedMs;
    const auto result = NGX_VULKAN_EVALUATE_DLSS_EXT(commands, feature, parameters, &eval);
    if (NVSDK_NGX_FAILED(result)) return fail(message, size, "DLSS evaluation failed", result);
    return 0;
}

extern "C" DLSS_EXPORT void DlssBridgeClose(VkDevice device) {
    if (device == initialized) shutdown();
}
