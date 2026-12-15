#pragma once
// The native Vulkan backend exposes the FSR 3.1 component API. Unlike the
// Windows loader, it expects the caller to supply the three intermediate
// images normally shared with frame generation.
#include <FidelityFX/host/backends/vk/ffx_vk.h>
#include <FidelityFX/host/ffx_fsr3upscaler.h>
#include <stdexcept>

namespace fsr31 {
struct Upscaler::FsrContext {
    FfxFsr3UpscalerContext context{};
    FfxInterface backend{};
    std::vector<uint8_t> scratch;
    FfxResourceInternal intermediate[3]{};
    unsigned allocated{};
    bool created{};

    static void check(FfxErrorCode code, const char *where) {
        if (code != FFX_OK) throw std::runtime_error(std::string(where) + " returned " + std::to_string(code));
    }

    void open(const Device& d, uint32_t w, uint32_t h, uint32_t outW, uint32_t outH, bool reversed) {
        VkDeviceContext vk{d.device, d.gpu, d.getProc, d.getInstanceProc, d.instance};
        auto device = ffxGetDeviceVK(&vk);
        // One backend context (id 0), shared by the upscaler and its intermediate images.
        scratch.resize(ffxGetScratchMemorySizeVK(d.gpu, 1));
        check(ffxGetInterfaceVK(&backend, device, scratch.data(), scratch.size(), 1), "ffxGetInterfaceVK");
        FfxFsr3UpscalerContextDescription desc{};
        desc.backendInterface = backend;
        desc.flags = FFX_FSR3UPSCALER_ENABLE_AUTO_EXPOSURE;
        if (reversed) desc.flags |= FFX_FSR3UPSCALER_ENABLE_DEPTH_INVERTED;
        desc.maxRenderSize = {w, h};
        desc.maxUpscaleSize = {outW, outH};
        check(ffxFsr3UpscalerContextCreate(&context, &desc), "ffxFsr3UpscalerContextCreate");
        created = true;
        FfxFsr3UpscalerSharedResourceDescriptions resources{};
        check(ffxFsr3UpscalerGetSharedResourceDescriptions(&context, &resources), "FSR intermediate formats");
        for (auto *image : {&resources.dilatedDepth, &resources.dilatedMotionVectors, &resources.reconstructedPrevNearestDepth}) {
            check(backend.fpCreateResource(&backend, image, 0, &intermediate[allocated]), "FSR intermediate image");
            ++allocated;
        }
    }
    ~FsrContext() {
        while (allocated) backend.fpDestroyResource(&backend, intermediate[--allocated], 0);
        if (created) ffxFsr3UpscalerContextDestroy(&context);
    }
    FfxFsr3UpscalerDispatchDescription dispatch(VkCommandBuffer commands, const Frame& frame) {
        auto resource = [](const Image& image, FfxResourceStates state = FFX_RESOURCE_STATE_COMPUTE_READ) {
            return ffxGetResourceVK(image.handle, ffxGetImageResourceDescriptionVK(image.handle, image.description), nullptr, state);
        };
        FfxFsr3UpscalerDispatchDescription pass{};
        pass.commandList = ffxGetCommandListVK(commands);
        pass.color = resource(frame.color);
        pass.depth = resource(frame.depth);
        pass.motionVectors = resource(frame.motion);
        pass.output = resource(frame.output, FFX_RESOURCE_STATE_UNORDERED_ACCESS);
        pass.dilatedDepth = backend.fpGetResource(&backend, intermediate[0]);
        pass.dilatedMotionVectors = backend.fpGetResource(&backend, intermediate[1]);
        pass.reconstructedPrevNearestDepth = backend.fpGetResource(&backend, intermediate[2]);
        return pass;
    }
    void record(const FfxFsr3UpscalerDispatchDescription& pass) {
        check(ffxFsr3UpscalerContextDispatch(&context, &pass), "ffxFsr3UpscalerContextDispatch");
    }
};
}
