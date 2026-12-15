#include "fsr31.h"
#include "dlss-bridge.h"
#include "fsr31-gpu.h"
#include "fsr31-sharpen.h"
#include "fsr31-sharpen.spv.h"
#ifdef _WIN32
#include <ffx_api/ffx_upscale.h>
#include <ffx_api/vk/ffx_api_vk.h>
#else
#include <dlfcn.h>
#include "../linux_player/fsr_context.h"
#endif
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace fsr31 {
namespace {
#ifndef _WIN32
std::filesystem::path pluginFolder() {
    Dl_info info{};
    if (!dladdr(reinterpret_cast<void *>(&pluginFolder), &info)) throw std::runtime_error("missing upscaler directory");
    return std::filesystem::canonical(info.dli_fname).parent_path();
}
#endif
#ifdef _WIN32
void check(uint32_t result, const char *operation) {
    if (result != FFX_API_RETURN_OK)
        throw std::runtime_error(std::string(operation) + " returned " + std::to_string(result));
}
std::filesystem::path gameFolder() {
    const auto root = _wgetenv(L"REINCOMP_INSTALL_ROOT");
    if (!root || !*root) throw std::runtime_error("REINCOMP_INSTALL_ROOT is not set");
    return std::filesystem::path(root) / L"game";
}
HMODULE load(const std::filesystem::path& path) {
    return LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
}
template<class F> F symbol(HMODULE library, const char *name) {
    auto fn = reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(library, name)));
    if (!fn) throw std::runtime_error(std::string("missing ") + name);
    return fn;
}

// The bridge stays loaded for the process: NGX keeps state per device and
// the extension list it returns must outlive the interop instance.
struct Bridge {
    HMODULE library{};
    PFN_DlssBridgeExtensions extensions{};
    PFN_DlssBridgeOpen open{};
    PFN_DlssBridgeEvaluate evaluate{};
    PFN_DlssBridgeClose close{};
    std::string error;
};
Bridge& bridge() {
    static Bridge b = [] {
        Bridge b;
        try {
            b.library = load(gameFolder() / L"DlssBridge.dll");
            if (!b.library) throw std::runtime_error("DlssBridge.dll could not be loaded");
            b.extensions = symbol<PFN_DlssBridgeExtensions>(b.library, "DlssBridgeExtensions");
            b.open = symbol<PFN_DlssBridgeOpen>(b.library, "DlssBridgeOpen");
            b.evaluate = symbol<PFN_DlssBridgeEvaluate>(b.library, "DlssBridgeEvaluate");
            b.close = symbol<PFN_DlssBridgeClose>(b.library, "DlssBridgeClose");
        } catch (const std::exception& e) {
            b.error = e.what();
            b.library = nullptr;
        }
        return b;
    }();
    return b;
}
#else
struct Bridge {
    PFN_DlssBridgeExtensions extensions = DlssBridgeExtensions;
    PFN_DlssBridgeOpen open = DlssBridgeOpen;
    PFN_DlssBridgeEvaluate evaluate = DlssBridgeEvaluate;
    PFN_DlssBridgeClose close = DlssBridgeClose;
};
Bridge& bridge() { static Bridge b; return b; }
#endif
// DLSS 4's transformer model at every quality (dlss-bridge.h).
constexpr uint32_t dlssPreset = DLSS_BRIDGE_PRESET_K;
DlssBridgeImage bridged(const Image& image) {
    return {image.handle, image.view, image.description.format, image.description.extent.width, image.description.extent.height};
}
void vkCheck(VkResult result, const char *operation) {
    if (result != VK_SUCCESS) throw std::runtime_error(std::string(operation) + " returned " + std::to_string(result));
}
}

// RCAS after DLSS (fsr31-sharpen.h). DLSS writes into an image of its own,
// and the sharpening pass reads that and writes the shared output: the pass
// takes the place of DLSS's write, so no copy is added.
struct Upscaler::Sharpen {
    VkDevice device{};
    Image image{};
    VkDeviceMemory memory{};
    VkShaderModule shader{};
    VkDescriptorSetLayout layout{};
    VkPipelineLayout pipelineLayout{};
    VkPipeline pipeline{};
    VkDescriptorPool pool{};
    VkDescriptorSet set{};

    Sharpen(const Device& gpu, const Image& output, VkCommandBuffer commands) : device(gpu.device) {
        try { create(gpu, output, commands); } catch (...) { destroy(); throw; }
    }
    ~Sharpen() { destroy(); }
    void create(const Device& gpu, const Image& output, VkCommandBuffer commands) {
        auto& d = image.description;
        d = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        d.imageType = VK_IMAGE_TYPE_2D; d.extent = output.description.extent; d.format = output.description.format;
        d.mipLevels = 1; d.arrayLayers = 1; d.samples = VK_SAMPLE_COUNT_1_BIT; d.tiling = VK_IMAGE_TILING_OPTIMAL;
        d.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        vkCheck(vkCreateImage(device, &d, nullptr, &image.handle), "create the DLSS output image");
        VkMemoryRequirements required{};
        vkGetImageMemoryRequirements(device, image.handle, &required);
        VkPhysicalDeviceMemoryProperties types{};
        vkGetPhysicalDeviceMemoryProperties(gpu.gpu, &types);
        uint32_t index = 0;
        for (; index < types.memoryTypeCount; ++index)
            if ((required.memoryTypeBits & (1u << index)) && (types.memoryTypes[index].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) break;
        if (index == types.memoryTypeCount) throw std::runtime_error("the DLSS output image has no device-local memory type");
        VkMemoryAllocateInfo allocate{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, required.size, index};
        vkCheck(vkAllocateMemory(device, &allocate, nullptr, &memory), "allocate the DLSS output image");
        vkCheck(vkBindImageMemory(device, image.handle, memory, 0), "bind the DLSS output image");
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image = image.handle; view.viewType = VK_IMAGE_VIEW_TYPE_2D; view.format = d.format;
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCheck(vkCreateImageView(device, &view, nullptr, &image.view), "create the DLSS output view");

        VkShaderModuleCreateInfo module{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, sizeof(sharpenSpirv), sharpenSpirv};
        vkCheck(vkCreateShaderModule(device, &module, nullptr, &shader), "create the sharpening shader");
        VkDescriptorSetLayoutBinding bindings[2]{};
        for (uint32_t i = 0; i < 2; ++i) bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo setLayout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 2, bindings};
        vkCheck(vkCreateDescriptorSetLayout(device, &setLayout, nullptr, &layout), "create the sharpening bindings");
        VkPushConstantRange strength{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(float)};
        VkPipelineLayoutCreateInfo pipelineInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &layout, 1, &strength};
        vkCheck(vkCreatePipelineLayout(device, &pipelineInfo, nullptr, &pipelineLayout), "create the sharpening layout");
        VkComputePipelineCreateInfo compute{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        compute.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, shader, "main"};
        compute.layout = pipelineLayout;
        vkCheck(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &compute, nullptr, &pipeline), "create the sharpening pass");
        VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2};
        VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 1, 1, &size};
        vkCheck(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool), "create the sharpening descriptor pool");
        VkDescriptorSetAllocateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool, 1, &layout};
        vkCheck(vkAllocateDescriptorSets(device, &setInfo, &set), "allocate the sharpening bindings");
        VkDescriptorImageInfo images[2] = {{VK_NULL_HANDLE, image.view, VK_IMAGE_LAYOUT_GENERAL},
                                           {VK_NULL_HANDLE, output.view, VK_IMAGE_LAYOUT_GENERAL}};
        VkWriteDescriptorSet writes[2]{};
        for (uint32_t i = 0; i < 2; ++i)
            writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, i, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &images[i]};
        vkUpdateDescriptorSets(device, 2, writes, 0, nullptr);
        barrier(commands, VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
                VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    }
    void barrier(VkCommandBuffer commands, VkImageLayout from, VkPipelineStageFlags srcStage, VkAccessFlags srcAccess,
                 VkPipelineStageFlags dstStage, VkAccessFlags dstAccess) {
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, srcAccess, dstAccess, from, VK_IMAGE_LAYOUT_GENERAL,
                               VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, image.handle, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        vkCmdPipelineBarrier(commands, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
    }
    // Before DLSS writes the image: the last frame's sharpening has read it.
    void beforeUpscale(VkCommandBuffer commands) {
        barrier(commands, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
                VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    }
    void record(VkCommandBuffer commands, float strength) {
        barrier(commands, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout, 0, 1, &set, 0, nullptr);
        vkCmdPushConstants(commands, pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(strength), &strength);
        const auto& size = image.description.extent;
        vkCmdDispatch(commands, (size.width + 7) / 8, (size.height + 7) / 8, 1);
    }
    void destroy() {
        if (pool) vkDestroyDescriptorPool(device, pool, nullptr);
        if (pipeline) vkDestroyPipeline(device, pipeline, nullptr);
        if (pipelineLayout) vkDestroyPipelineLayout(device, pipelineLayout, nullptr);
        if (layout) vkDestroyDescriptorSetLayout(device, layout, nullptr);
        if (shader) vkDestroyShaderModule(device, shader, nullptr);
        if (image.view) vkDestroyImageView(device, image.view, nullptr);
        if (image.handle) vkDestroyImage(device, image.handle, nullptr);
        if (memory) vkFreeMemory(device, memory, nullptr);
        pool = VK_NULL_HANDLE; pipeline = VK_NULL_HANDLE; pipelineLayout = VK_NULL_HANDLE; layout = VK_NULL_HANDLE;
        shader = VK_NULL_HANDLE; image = {}; memory = VK_NULL_HANDLE;
    }
};

Choice requestedChoice() {
    const char *value = std::getenv("REINCOMP_UPSCALER");
    if (value && !std::strcmp(value, "fsr4")) return Choice::Fsr4;
    if (value && !std::strcmp(value, "dlss")) return Choice::Dlss;
    return Choice::Fsr3;
}

void Upscaler::renderSize(unsigned quality, uint32_t width, uint32_t height, uint32_t& x, uint32_t& y) {
    // FSR and DLSS share these ratios: native, quality, balanced, performance, ultra performance.
    static constexpr float ratios[] = {1.f, 1.5f, 1.7f, 2.f, 3.f};
    if (quality >= 5 || !width || !height) throw std::invalid_argument("invalid upscaler quality or output size");
    x = std::max(1u, uint32_t(width / ratios[quality]));
    y = std::max(1u, uint32_t(height / ratios[quality]));
}

Upscaler::Upscaler() = default;
Upscaler::~Upscaler() { close(); }
void Upscaler::close() {
#ifdef _WIN32
    if (context_) reinterpret_cast<PfnFfxDestroyContext>(destroy_)(&context_, nullptr);
    if (library_) FreeLibrary(library_);
    context_ = nullptr;
    library_ = nullptr;
#else
    fsr_.reset();
#endif
    sharpen_.reset();
    sharpenFailed_ = false;
    if (dlss_ && bridge().close) bridge().close(dlssDevice_);
    dlss_ = false;
    dlssDevice_ = nullptr;
    name_.clear();
}

void Upscaler::extensions(Choice choice, std::vector<std::string>& instance, std::vector<std::string>& device) {
    if (choice != Choice::Dlss) return;
    auto& b = bridge();
#ifdef _WIN32
    if (!b.library) return;
#endif
    uint32_t ic = 0, dc = 0;
    const char *const *ie = nullptr, *const *de = nullptr;
    char message[256]{};
    if (b.extensions(&ic, &ie, &dc, &de, message, sizeof(message))) {
        status("DLSS extensions unavailable: %s", message);
        return;
    }
    instance.assign(ie, ie + ic);
    device.assign(de, de + dc);
}

void Upscaler::open(Choice choice, const Device& device, VkCommandBuffer commands,
                    uint32_t w, uint32_t h, uint32_t outW, uint32_t outH, bool reversed) {
    if (dlss_ || !name_.empty()) throw std::logic_error("upscaler already opened");
    status("Upscaler asked for: %s", choice == Choice::Dlss ? "DLSS" : choice == Choice::Fsr4 ? "FSR 4" : "FSR 3");
    if (choice == Choice::Dlss) {
        try {
            openDlss(device, commands, w, h, outW, outH, reversed);
            return;
        } catch (const std::exception& e) {
            status("NVIDIA DLSS unavailable, using AMD FSR: %s", e.what());
        }
    }
    openFfx(choice == Choice::Fsr4, device, w, h, outW, outH, reversed);
}

void Upscaler::openDlss(const Device& device, VkCommandBuffer commands,
                        uint32_t w, uint32_t h, uint32_t outW, uint32_t outH, bool reversed) {
    auto& b = bridge();
#ifdef _WIN32
    if (!b.library) throw std::runtime_error(b.error);
    const auto runtime = gameFolder();
    const auto data = _wgetenv(L"REINCOMP_PLAYER_DATA");
    const std::wstring dataPath = data && *data ? data : runtime.wstring();
#else
    const auto runtime = pluginFolder();
    const auto data = std::getenv("REINCOMP_PLAYER_DATA");
    const auto dataPath = (data && *data ? std::filesystem::path(data) : runtime).wstring();
#endif
    DlssBridgeOpenDesc desc{};
    desc.version = DLSS_BRIDGE_VERSION;
    desc.dataPath = dataPath.c_str();
    const std::wstring runtimePath = runtime.wstring();
    desc.runtimePath = runtimePath.c_str();
    desc.instance = device.instance;
    desc.gpu = device.gpu;
    desc.device = device.device;
    desc.getInstanceProc = device.getInstanceProc;
    desc.getDeviceProc = device.getProc;
    desc.commands = commands;
    desc.renderWidth = w; desc.renderHeight = h; desc.outputWidth = outW; desc.outputHeight = outH;
    desc.depthInverted = reversed;
    char version[64]{}, message[256]{};
    desc.preset = dlssPreset;
    if (b.open(&desc, version, sizeof(version), message, sizeof(message))) throw std::runtime_error(message);
    dlss_ = true;
    dlssDevice_ = device.device;
    device_ = device;
    name_ = std::string("NVIDIA DLSS ") + version + ", preset " + char('A' + dlssPreset - 1);
}

void Upscaler::openFfx(bool preferFsr4, const Device& device, uint32_t w, uint32_t h, uint32_t outW, uint32_t outH, bool reversed) {
#ifndef _WIN32
    (void)preferFsr4;
    fsr_ = std::make_unique<FsrContext>();
    fsr_->open(device, w, h, outW, outH, reversed);
    name_ = "AMD FSR " REINCOMP_FSR_VERSION;
#else
    library_ = load(gameFolder() / L"amd_fidelityfx_loader_vk.dll");
    if (!library_) throw std::runtime_error("could not load the AMD FidelityFX Vulkan loader");
    const auto create = symbol<PfnFfxCreateContext>(library_, "ffxCreateContext");
    const auto query = symbol<PfnFfxQuery>(library_, "ffxQuery");
    dispatch_ = reinterpret_cast<void*>(symbol<PfnFfxDispatch>(library_, "ffxDispatch"));
    destroy_ = reinterpret_cast<void*>(symbol<PfnFfxDestroyContext>(library_, "ffxDestroyContext"));
    VkDeviceContext vk{device.device, device.gpu, device.getProc};

    // Pick the version: FSR 4 where the GPU runs it and the player asked for
    // it, otherwise the newest FSR 3. The loader lists only what this device
    // supports, and only when it is given the Vulkan device context.
    uint64_t count = 0;
    ffxQueryDescGetVersions versions{};
    versions.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS;
    versions.createDescType = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
    versions.device = &vk;
    versions.outputCount = &count;
    check(query(nullptr, &versions.header), "FSR version count");
    std::vector<uint64_t> ids(count);
    std::vector<const char*> names(count);
    versions.versionIds = ids.data();
    versions.versionNames = names.data();
    check(query(nullptr, &versions.header), "FSR versions");
    int chosen = -1, best4 = -1, best3 = -1;
    std::string offered;
    for (uint64_t i = 0; i < count; ++i) {
        const char *n = names[i] ? names[i] : "";
        offered += (offered.empty() ? "" : ", ") + std::string(n);
        if (n[0] == '4' && best4 < 0) best4 = int(i);
        if (n[0] == '3' && best3 < 0) best3 = int(i);
    }
    status("FSR versions on this GPU: %s", offered.empty() ? "none" : offered.c_str());
    // The loader's list is not enough for FSR 4: see fsr31-gpu.h.
    VkPhysicalDeviceProperties gpu{};
    reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(device.getInstanceProc(device.instance, "vkGetPhysicalDeviceProperties"))(device.gpu, &gpu);
    if (preferFsr4 && best4 >= 0 && !fsr4Hardware(gpu.vendorID, gpu.deviceName)) {
        status("AMD FSR 4 needs a Radeon RX 7000 or 9000 series GPU, not %s", gpu.deviceName);
        best4 = -1;
    }
    if (preferFsr4 && best4 >= 0) chosen = best4;
    else if (best3 >= 0) chosen = best3;
    else if (count) chosen = 0;
    if (chosen < 0) throw std::runtime_error("no FSR upscaler runs on this GPU");
    if (preferFsr4 && best4 < 0) status("AMD FSR 4 does not run on this GPU; using FSR %s", names[chosen]);

    ffxOverrideVersion override{};
    override.header.type = FFX_API_DESC_TYPE_OVERRIDE_VERSION;
    override.versionId = ids[chosen];
    ffxCreateBackendVKDesc backend{};
    backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
    backend.header.pNext = &override.header;
    backend.deviceContext = vk;
    ffxCreateContextDescUpscale description{};
    description.header = {FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE, &backend.header};
    description.flags = FFX_UPSCALE_ENABLE_AUTO_EXPOSURE;
    if (reversed) description.flags |= FFX_UPSCALE_ENABLE_DEPTH_INVERTED;
    description.maxRenderSize = {w, h};
    description.maxUpscaleSize = {outW, outH};
    status("Creating AMD FSR %s: %ux%u -> %ux%u", names[chosen], w, h, outW, outH);
    check(create(&context_, &description.header, nullptr), "ffxCreateContext");
    name_ = std::string("AMD FSR ") + names[chosen];
    // A crash after this line is not in the creation (a Radeon RX 6600 crashed in its OpenGL driver right after it).
    status("%s created", name_.c_str());
#endif
}

void Upscaler::record(VkCommandBuffer commands, const Frame& frame) {
    const auto input = frame.color.description.extent;
    const auto output = frame.output.description.extent;
    // FSR and DLSS take the jitter as the shift of the rendered picture, in
    // render pixels. The camera adds Frame's jitter to the projection's third
    // column, and with OpenGL's projection (w = -z) that moves the picture the
    // other way (fsr31-camera.cpp; its motion vectors already allow for it).
    const float jitterX = -frame.jitterX, jitterY = -frame.jitterY;
    if (dlss_) {
        const float strength = rcasStrength(frame.sharpness);
        if (strength > 0 && !sharpen_ && !sharpenFailed_) {
            try {
                sharpen_ = std::make_unique<Sharpen>(device_, frame.output, commands);
                status("Sharpening after DLSS: %.0f%% (RCAS strength %.3f)", frame.sharpness * 100, strength);
            } catch (const std::exception& e) {
                // DLSS still draws, unsharpened.
                sharpenFailed_ = true;
                status("Sharpening after DLSS unavailable: %s", e.what());
            }
        }
        const bool sharpen = sharpen_ != nullptr;
        if (sharpen) sharpen_->beforeUpscale(commands);
        DlssBridgeFrame f{bridged(frame.color), bridged(frame.depth), bridged(frame.motion), bridged(sharpen ? sharpen_->image : frame.output),
                          jitterX, jitterY, float(input.width), float(input.height), frame.elapsedMs, frame.reset};
        char message[256]{};
        if (bridge().evaluate(commands, &f, message, sizeof(message))) throw std::runtime_error(message);
        if (sharpen) sharpen_->record(commands, strength);
        return;
    }
#ifdef _WIN32
    auto resource = [](const Image& image, uint32_t state) {
        return ffxApiGetResourceVK(image.handle, ffxApiGetImageResourceDescriptionVK(image.handle, image.description, 0), state);
    };
    ffxDispatchDescUpscale pass{};
    pass.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
    pass.commandList = commands;
    pass.color = resource(frame.color, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    pass.depth = resource(frame.depth, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    pass.motionVectors = resource(frame.motion, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    pass.output = resource(frame.output, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
#else
    auto pass = fsr_->dispatch(commands, frame);
#endif
    pass.renderSize = {input.width, input.height};
    pass.upscaleSize = {output.width, output.height};
    pass.motionVectorScale = {float(input.width), float(input.height)};
    pass.jitterOffset = {jitterX, jitterY};
    pass.sharpness = std::clamp(frame.sharpness, 0.f, 1.f);
    pass.enableSharpening = pass.sharpness > 0;
    pass.frameTimeDelta = frame.elapsedMs;
    pass.preExposure = 1.f;
    pass.reset = frame.reset;
    pass.cameraNear = frame.nearClip;
    pass.cameraFar = frame.farClip;
    pass.cameraFovAngleVertical = frame.verticalFov;
    pass.viewSpaceToMetersFactor = 1.f;
#ifdef _WIN32
    check(reinterpret_cast<PfnFfxDispatch>(dispatch_)(&context_, &pass.header), "ffxDispatch");
#else
    fsr_->record(pass);
#endif
}
}
