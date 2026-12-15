#pragma once

#ifdef _WIN32
#include <windows.h>
#endif
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <vulkan/vulkan.h>

namespace fsr31 {

// Appends a line to fsr31.log in the player's data folder.
void status(const char *format, ...);

struct Image {
    VkImage handle;
    VkImageView view;
    VkImageCreateInfo description;
};

// Motion vectors are current-to-previous UV offsets, excluding camera jitter.
// jitterX and jitterY are what the camera added to its projection, in render
// pixels: the picture moves by minus that.
// All images must belong to the supplied device and command buffer's queue family.
struct Frame {
    Image color, depth, motion, output;
    float jitterX, jitterY, elapsedMs, nearClip, farClip, verticalFov;
    float sharpness;
    bool reset;
};

// The player's choice. FSR 4 and DLSS fall back to FSR 3.1 when the GPU,
// its driver or the shipped runtime cannot provide them.
enum class Choice { Fsr3, Fsr4, Dlss };
Choice requestedChoice();

struct Device {
    VkInstance instance;
    VkPhysicalDevice gpu;
    VkDevice device;
    PFN_vkGetInstanceProcAddr getInstanceProc;
    PFN_vkGetDeviceProcAddr getProc;
};

class Upscaler {
public:
    Upscaler();
    Upscaler(const Upscaler&) = delete;
    Upscaler& operator=(const Upscaler&) = delete;
    ~Upscaler();
    void close();
    // Extensions DLSS needs on the interop instance and device. Empty unless
    // DLSS is chosen and its runtime is present.
    static void extensions(Choice choice, std::vector<std::string>& instance, std::vector<std::string>& device);
    // Records any creation work into commands, which the caller submits.
    void open(Choice choice, const Device& device, VkCommandBuffer commands,
              uint32_t renderWidth, uint32_t renderHeight, uint32_t outputWidth, uint32_t outputHeight,
              bool reversedDepth);
    void record(VkCommandBuffer commands, const Frame& frame);
    static void renderSize(unsigned quality, uint32_t width, uint32_t height, uint32_t& x, uint32_t& y);
    // For the log, e.g. "AMD FSR 4.1.2" or "NVIDIA DLSS".
    const std::string& name() const { return name_; }

private:
    void openFfx(bool preferFsr4, const Device& device, uint32_t w, uint32_t h, uint32_t outW, uint32_t outH, bool reversed);
    void openDlss(const Device& device, VkCommandBuffer commands, uint32_t w, uint32_t h, uint32_t outW, uint32_t outH, bool reversed);
    struct Sharpen;
#ifdef _WIN32
    HMODULE library_{};
    void *context_{};
    void *dispatch_{}, *destroy_{};
#else
    struct FsrContext;
    std::unique_ptr<FsrContext> fsr_;
#endif
    Device device_{};
    std::unique_ptr<Sharpen> sharpen_;
    bool sharpenFailed_{};
    VkDevice dlssDevice_{};
    bool dlss_{};
    std::string name_;
};
}
