#ifdef _WIN32
#define VK_USE_PLATFORM_WIN32_KHR
#else
#include <GL/glx.h>
#include <unistd.h>
#endif
#include "fsr31-interop.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace fsr31 {
namespace {
void vkCheck(VkResult result, const char *where) {
    if (result != VK_SUCCESS) throw std::runtime_error(std::string(where)+" returned "+std::to_string(result));
}
void glCheck(const char *where) {
    if (auto err = glGetError()) throw std::runtime_error(std::string(where)+" GL error "+std::to_string(err));
}
template<class F> F proc(const char *name) {
#ifdef _WIN32
    auto addr = reinterpret_cast<uintptr_t>(wglGetProcAddress(name));
#else
    auto addr = reinterpret_cast<uintptr_t>(glXGetProcAddressARB(reinterpret_cast<const GLubyte *>(name)));
#endif
    if (addr <= 3 || addr == UINTPTR_MAX) throw std::runtime_error(std::string("OpenGL driver lacks ")+name);
    return reinterpret_cast<F>(addr);
}
#ifdef _WIN32
constexpr auto memoryHandle = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
constexpr auto semaphoreHandle = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT;
#else
constexpr auto memoryHandle = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
constexpr auto semaphoreHandle = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT;
bool glExtension(const char *name) {
    const auto get = proc<PFNGLGETSTRINGIPROC>("glGetStringi");
    GLint count = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &count);
    for (int i = 0; i < count; ++i) {
        const auto ext = get(GL_EXTENSIONS, i);
        if (ext && !std::strcmp(reinterpret_cast<const char *>(ext), name)) return true;
    }
    return false;
}
// Successful imports transfer the file descriptor to OpenGL.
void imported(int fd, const char *where) {
    if (auto error = glGetError()) {
        close(fd);
        throw std::runtime_error(std::string(where)+" GL error "+std::to_string(error));
    }
}
#endif
struct GL {
    PFNGLGETUNSIGNEDBYTEI_VEXTPROC uuid = proc<decltype(uuid)>("glGetUnsignedBytei_vEXT");
    PFNGLCREATEMEMORYOBJECTSEXTPROC createMemory = proc<decltype(createMemory)>("glCreateMemoryObjectsEXT");
    PFNGLMEMORYOBJECTPARAMETERIVEXTPROC memoryParam = proc<decltype(memoryParam)>("glMemoryObjectParameterivEXT");
#ifdef _WIN32
    PFNGLIMPORTMEMORYWIN32HANDLEEXTPROC importMemory = proc<decltype(importMemory)>("glImportMemoryWin32HandleEXT");
#else
    PFNGLIMPORTMEMORYFDEXTPROC importMemory = proc<decltype(importMemory)>("glImportMemoryFdEXT");
#endif
    PFNGLDELETEMEMORYOBJECTSEXTPROC deleteMemory = proc<decltype(deleteMemory)>("glDeleteMemoryObjectsEXT");
    PFNGLCREATETEXTURESPROC createTextures = proc<decltype(createTextures)>("glCreateTextures");
    PFNGLTEXTURESTORAGEMEM2DEXTPROC storage = proc<decltype(storage)>("glTextureStorageMem2DEXT");
    PFNGLTEXTUREPARAMETERIPROC textureParam = proc<decltype(textureParam)>("glTextureParameteri");
    PFNGLGENSEMAPHORESEXTPROC genSignals = proc<decltype(genSignals)>("glGenSemaphoresEXT");
#ifdef _WIN32
    PFNGLIMPORTSEMAPHOREWIN32HANDLEEXTPROC importSignal = proc<decltype(importSignal)>("glImportSemaphoreWin32HandleEXT");
#else
    PFNGLIMPORTSEMAPHOREFDEXTPROC importSignal = proc<decltype(importSignal)>("glImportSemaphoreFdEXT");
#endif
    PFNGLDELETESEMAPHORESEXTPROC deleteSignals = proc<decltype(deleteSignals)>("glDeleteSemaphoresEXT");
    PFNGLWAITSEMAPHOREEXTPROC wait = proc<decltype(wait)>("glWaitSemaphoreEXT");
    PFNGLSIGNALSEMAPHOREEXTPROC signal = proc<decltype(signal)>("glSignalSemaphoreEXT");
};
GL& gl() { static GL api; return api; }
const GLenum inputLayouts[4] = {GL_LAYOUT_SHADER_READ_ONLY_EXT, GL_LAYOUT_SHADER_READ_ONLY_EXT,
                                 GL_LAYOUT_SHADER_READ_ONLY_EXT, GL_LAYOUT_GENERAL_EXT};
const GLenum writeLayouts[4] = {GL_LAYOUT_GENERAL_EXT, GL_LAYOUT_GENERAL_EXT, GL_LAYOUT_GENERAL_EXT, GL_LAYOUT_GENERAL_EXT};
}

void Interop::selectDevice() {
    // DLSS runs only on NVIDIA GPUs. Elsewhere the game plays without an
    // upscaler: NVIDIA's runtime is not loaded, and FSR is not used in its place.
    if (choice_ == Choice::Dlss) {
        const auto vendor = reinterpret_cast<const char*>(glGetString(GL_VENDOR));
        const std::string name = vendor ? vendor : "";
        if (name.find("NVIDIA") == std::string::npos)
            throw std::runtime_error("NVIDIA DLSS needs an NVIDIA GPU, and this one is from " + (name.empty() ? std::string("an unknown vendor") : name) +
                                     ": the game plays without an upscaler. Choose AMD FSR in Pod Programs > Display instead");
    }
#ifndef _WIN32
    if (!glExtension("GL_EXT_memory_object_fd"))
        throw std::runtime_error("OpenGL lacks external memory FD support");
#endif
    uint8_t uuid[VK_UUID_SIZE]{};
    gl().uuid(GL_DEVICE_UUID_EXT, 0, uuid);
    glCheck("OpenGL GPU UUID");
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Nier Reincarnation";
    app.apiVersion = VK_API_VERSION_1_2;
    // DLSS names the extensions it needs before the instance exists.
    std::vector<std::string> instanceWanted, deviceWanted;
    Upscaler::extensions(choice_, instanceWanted, deviceWanted);
#ifndef _WIN32
    // The Vulkan backend emits labels when the loader returns the entry points.
    if (std::find(instanceWanted.begin(), instanceWanted.end(), VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == instanceWanted.end())
        instanceWanted.emplace_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
#endif
    uint32_t available = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &available, nullptr);
    std::vector<VkExtensionProperties> instanceHas(available);
    vkEnumerateInstanceExtensionProperties(nullptr, &available, instanceHas.data());
    std::vector<const char*> instanceExtensions;
    for (const auto& name : instanceWanted)
        if (std::any_of(instanceHas.begin(), instanceHas.end(), [&](const auto& e){ return name == e.extensionName; }))
            instanceExtensions.push_back(name.c_str());
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &app;
    info.enabledExtensionCount = uint32_t(instanceExtensions.size());
    info.ppEnabledExtensionNames = instanceExtensions.data();
    vkCheck(vkCreateInstance(&info, nullptr, &instance_), "vkCreateInstance");
    uint32_t count = 0;
    vkCheck(vkEnumeratePhysicalDevices(instance_, &count, nullptr), "enumerate GPUs");
    std::vector<VkPhysicalDevice> devices(count);
    vkCheck(vkEnumeratePhysicalDevices(instance_, &count, devices.data()), "read GPUs");
    VkPhysicalDeviceProperties chosen{};
    for (auto gpu : devices) {
        VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
        VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &id};
        vkGetPhysicalDeviceProperties2(gpu, &props);
        if (std::memcmp(uuid, id.deviceUUID, sizeof(uuid)) == 0) { gpu_ = gpu; chosen = props.properties; break; }
    }
    if (!gpu_) throw std::runtime_error("Vulkan could not match the game's OpenGL GPU");
    vkGetPhysicalDeviceQueueFamilyProperties(gpu_, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu_, &count, families.data());
    for (family_ = 0; family_ < count; ++family_)
        if ((families[family_].queueFlags & (VK_QUEUE_GRAPHICS_BIT|VK_QUEUE_COMPUTE_BIT)) == (VK_QUEUE_GRAPHICS_BIT|VK_QUEUE_COMPUTE_BIT)) break;
    if (family_ == count) throw std::runtime_error("GPU lacks a graphics/compute queue");
    const float priority = 1;
    VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    q.queueFamilyIndex = family_; q.queueCount = 1; q.pQueuePriorities = &priority;
    vkEnumerateDeviceExtensionProperties(gpu_, nullptr, &available, nullptr);
    std::vector<VkExtensionProperties> deviceHas(available);
    vkEnumerateDeviceExtensionProperties(gpu_, nullptr, &available, deviceHas.data());
    auto has = [&](const char *name) {
        return std::any_of(deviceHas.begin(), deviceHas.end(), [&](const auto& e){ return !std::strcmp(name, e.extensionName); });
    };
    // Every feature the GPU has is enabled, as before, now with those of the
    // extensions AMD's FidelityFX backend uses (see the list below).
    VkPhysicalDeviceSubgroupSizeControlFeaturesEXT subgroups{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES_EXT};
    VkPhysicalDeviceSynchronization2FeaturesKHR sync2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR};
    VkPhysicalDeviceCoherentMemoryFeaturesAMD coherent{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COHERENT_MEMORY_FEATURES_AMD};
    VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceVulkan11Features v11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, &v12};
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &v11};
    auto chain = [&](void *next) {
        static_cast<VkBaseOutStructure*>(next)->pNext = static_cast<VkBaseOutStructure*>(features.pNext);
        features.pNext = next;
    };
    if (has(VK_EXT_SUBGROUP_SIZE_CONTROL_EXTENSION_NAME)) chain(&subgroups);
    if (has(VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME)) chain(&sync2);
    if (has(VK_AMD_DEVICE_COHERENT_MEMORY_EXTENSION_NAME)) chain(&coherent);
    vkGetPhysicalDeviceFeatures2(gpu_, &features);
#ifndef _WIN32
    // NGX can request the old EXT spelling. Vulkan 1.2 forbids enabling
    // that extension alongside the core bufferDeviceAddress feature.
    if (v12.bufferDeviceAddress) {
        for (auto& name : deviceWanted)
            if (name == VK_EXT_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME) name = VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME;
    }
#endif
    // The 3.1 provider resolves the KHR spellings even on devices where these
    // commands are already part of Vulkan 1.1.
    std::vector<const char*> extensions = {
#ifdef _WIN32
        VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME, VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME,
#else
        VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,
#endif
        VK_KHR_GET_MEMORY_REQUIREMENTS_2_EXTENSION_NAME, VK_KHR_DEDICATED_ALLOCATION_EXTENSION_NAME, VK_KHR_BIND_MEMORY_2_EXTENSION_NAME};
#ifndef _WIN32
    useSemaphores_ = has(VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME) && glExtension("GL_EXT_semaphore_fd");
    if (useSemaphores_) extensions.push_back(VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME);
    else status("Shared semaphores unavailable, synchronizing shared textures with fences");
#endif
    // AMD's FidelityFX backend uses each of these when the GPU lists it, and
    // asks for their commands by their extension names: enable what is there.
    // Leaving subgroup size control off crashed FSR 3 and 4 on a Radeon RX 6600.
    for (const char *name : {VK_EXT_SUBGROUP_SIZE_CONTROL_EXTENSION_NAME, VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME,
                             VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME, VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME,
                             VK_AMD_DEVICE_COHERENT_MEMORY_EXTENSION_NAME, VK_AMD_BUFFER_MARKER_EXTENSION_NAME})
        if (has(name)) extensions.push_back(name);
    for (const auto& name : deviceWanted) {
        if (std::any_of(extensions.begin(), extensions.end(), [&](const char *e){ return name == e; })) continue;
        if (has(name.c_str())) extensions.push_back(name.c_str());
        else status("The GPU lacks %s, which DLSS asks for", name.c_str());
    }
    status("Vulkan device %s (vendor %04x): subgroup size control %s, synchronization2 %s",
           chosen.deviceName, chosen.vendorID, subgroups.subgroupSizeControl ? "on" : "off", sync2.synchronization2 ? "on" : "off");
    VkDeviceCreateInfo device{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    device.pQueueCreateInfos = &q; device.queueCreateInfoCount = 1; device.pNext = &features;
    device.ppEnabledExtensionNames = extensions.data(); device.enabledExtensionCount = uint32_t(extensions.size());
    vkCheck(vkCreateDevice(gpu_, &device, nullptr, &device_), "create Vulkan interop device");
    vkGetDeviceQueue(device_, family_, 0, &queue_);
    // Each step from here to the upscaler's creation writes a line when it is done: a crash inside the GPU driver
    // leaves nothing else, and the last line then says which step it was.
    status("Vulkan device created with %u extensions", unsigned(extensions.size()));
}

void Interop::share(unsigned slot, uint32_t w, uint32_t h, VkFormat format, GLenum glFormat) {
    VkExternalMemoryImageCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
    external.handleTypes = memoryHandle;
    static const char *const names[] = {"color", "depth", "motion", "output"};
    const char *const name = slot < 4 ? names[slot] : "frame";
    auto& image = images_[slot];
    image.description = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &external};
    auto& d = image.description;
    d.imageType = VK_IMAGE_TYPE_2D; d.extent = {w,h,1}; d.format = format; d.mipLevels = 1; d.arrayLayers = 1;
    d.samples = VK_SAMPLE_COUNT_1_BIT; d.tiling = VK_IMAGE_TILING_OPTIMAL;
    d.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (slot == Output) d.usage |= VK_IMAGE_USAGE_STORAGE_BIT;
    vkCheck(vkCreateImage(device_, &d, nullptr, &image.handle), "create shared frame texture");
    d.pNext = nullptr;
    VkMemoryRequirements required{};
    vkGetImageMemoryRequirements(device_, image.handle, &required);
    VkPhysicalDeviceMemoryProperties types{};
    vkGetPhysicalDeviceMemoryProperties(gpu_, &types);
    uint32_t index = 0;
    for (; index < types.memoryTypeCount; ++index)
        if ((required.memoryTypeBits & (1u<<index)) && (types.memoryTypes[index].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) break;
    if (index == types.memoryTypeCount) throw std::runtime_error("shared texture has no device-local memory type");
    VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, nullptr, image.handle};
    VkExportMemoryAllocateInfo exports{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO, &dedicated, external.handleTypes};
    VkMemoryAllocateInfo allocate{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &exports, required.size, index};
    vkCheck(vkAllocateMemory(device_, &allocate, nullptr, &memory_[slot]), "allocate shared texture");
    vkCheck(vkBindImageMemory(device_, image.handle, memory_[slot], 0), "bind shared texture");
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = image.handle; view.viewType = VK_IMAGE_VIEW_TYPE_2D; view.format = format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCheck(vkCreateImageView(device_, &view, nullptr, &image.view), "create shared texture view");
    gl().createMemory(1, &glMemory_[slot]);
    GLint yes = GL_TRUE;
    gl().memoryParam(glMemory_[slot], GL_DEDICATED_MEMORY_OBJECT_EXT, &yes);
    glCheck("create OpenGL memory object");
#ifdef _WIN32
    const auto get = reinterpret_cast<PFN_vkGetMemoryWin32HandleKHR>(vkGetDeviceProcAddr(device_, "vkGetMemoryWin32HandleKHR"));
    VkMemoryGetWin32HandleInfoKHR hi{VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR, nullptr, memory_[slot], VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT};
    HANDLE handle = nullptr;
    vkCheck(get(device_, &hi, &handle), "export frame texture");
    status("Shared %s texture %ux%u: created in Vulkan and exported", name, w, h);
    shared_.push_back(handle);
    gl().importMemory(glMemory_[slot], required.size, GL_HANDLE_TYPE_OPAQUE_WIN32_EXT, handle);
    glCheck("glImportMemoryWin32HandleEXT");
#else
    const auto get = reinterpret_cast<PFN_vkGetMemoryFdKHR>(vkGetDeviceProcAddr(device_, "vkGetMemoryFdKHR"));
    if (!get) throw std::runtime_error("missing vkGetMemoryFdKHR");
    VkMemoryGetFdInfoKHR hi{VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR, nullptr, memory_[slot], memoryHandle};
    int fd = -1;
    vkCheck(get(device_, &hi, &fd), "export frame texture");
    gl().importMemory(glMemory_[slot], required.size, GL_HANDLE_TYPE_OPAQUE_FD_EXT, fd);
    imported(fd, "glImportMemoryFdEXT");
#endif
    status("Shared %s texture: memory imported into OpenGL", name);
    gl().createTextures(GL_TEXTURE_2D, 1, &textures_[slot]);
    gl().storage(textures_[slot], 1, glFormat, w, h, glMemory_[slot], 0);
    glCheck("glTextureStorageMem2DEXT");
    gl().textureParam(textures_[slot], GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl().textureParam(textures_[slot], GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glCheck("import frame texture");
    status("Shared %s texture: ready in OpenGL", name);
}

void Interop::open(Choice choice, uint32_t w, uint32_t h, uint32_t outW, uint32_t outH, bool reversed) {
    if (instance_) throw std::logic_error("FSR interop already opened");
    choice_ = choice;
    selectDevice();
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, family_};
    vkCheck(vkCreateCommandPool(device_, &pool, nullptr, &pool_), "create FSR command pool");
    VkCommandBufferAllocateInfo cmd{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool_, VK_COMMAND_BUFFER_LEVEL_PRIMARY, uint32_t(commands_.size())};
    vkCheck(vkAllocateCommandBuffers(device_, &cmd, commands_.data()), "allocate FSR command buffers");
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
    for(auto& f:submitted_)vkCheck(vkCreateFence(device_, &fence, nullptr, &f), "create FSR fence");
    cmd_=commands_[slot_];
    vkCheck(vkResetFences(device_,1,&submitted_[slot_]),"initialize FSR fence");
    status("Vulkan command buffers and fences created");
    if (useSemaphores_) shareSemaphores();
    share(Color,w,h,VK_FORMAT_R16G16B16A16_SFLOAT,GL_RGBA16F);
    share(Depth,w,h,VK_FORMAT_R32_SFLOAT,GL_R32F);
    share(Motion,w,h,VK_FORMAT_R16G16_SFLOAT,GL_RG16F);
    share(Output,outW,outH,VK_FORMAT_R16G16B16A16_SFLOAT,GL_RGBA16F);
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    vkCheck(vkBeginCommandBuffer(cmd_, &begin), "begin texture initialization");
    // DLSS records the creation of its feature into this first submission.
    upscaler_.open(choice, {instance_, gpu_, device_, vkGetInstanceProcAddr, vkGetDeviceProcAddr}, cmd_,
                   w, h, outW, outH, reversed);
    barriers(false,true);
    submit(true);
    status("First Vulkan commands handed to OpenGL");
    initialized_ = true;
}

void Interop::shareSemaphores() {
    VkExportSemaphoreCreateInfo external{VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO, nullptr, semaphoreHandle};
    VkSemaphoreCreateInfo sem{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &external};
#ifdef _WIN32
    const auto get = reinterpret_cast<PFN_vkGetSemaphoreWin32HandleKHR>(vkGetDeviceProcAddr(device_, "vkGetSemaphoreWin32HandleKHR"));
#else
    const auto get = reinterpret_cast<PFN_vkGetSemaphoreFdKHR>(vkGetDeviceProcAddr(device_, "vkGetSemaphoreFdKHR"));
    if (!get) throw std::runtime_error("missing vkGetSemaphoreFdKHR");
#endif
    gl().genSignals(2, glSignals_.data());
    glCheck("create OpenGL semaphores");
    for (unsigned i = 0; i < 2; ++i) {
        vkCheck(vkCreateSemaphore(device_, &sem, nullptr, &signals_[i]), "create shared semaphore");
#ifdef _WIN32
        VkSemaphoreGetWin32HandleInfoKHR hi{VK_STRUCTURE_TYPE_SEMAPHORE_GET_WIN32_HANDLE_INFO_KHR, nullptr, signals_[i], VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT};
        HANDLE handle = nullptr;
        vkCheck(get(device_, &hi, &handle), "export shared semaphore");
        status("Shared semaphore %u: created in Vulkan and exported", i);
        shared_.push_back(handle);
        gl().importSignal(glSignals_[i], GL_HANDLE_TYPE_OPAQUE_WIN32_EXT, handle);
#else
        VkSemaphoreGetFdInfoKHR hi{VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR, nullptr, signals_[i], semaphoreHandle};
        int fd = -1;
        vkCheck(get(device_, &hi, &fd), "export shared semaphore");
        gl().importSignal(glSignals_[i], GL_HANDLE_TYPE_OPAQUE_FD_EXT, fd);
        imported(fd, "glImportSemaphoreFdEXT");
#endif
    }
    glCheck("import shared semaphores");
    status("Shared semaphores imported into OpenGL");
}

void Interop::barriers(bool acquire, bool first) {
    std::array<VkImageMemoryBarrier,4> transitions{};
    for (unsigned i=0; i<4; ++i) {
        auto& b = transitions[i];
        b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.image = images_[i].handle;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        const auto passLayout = i == Output ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        // Without a GL semaphore layout transition the shared images stay
        // in GENERAL until Vulkan acquires them for the next dispatch.
        b.oldLayout = first ? VK_IMAGE_LAYOUT_UNDEFINED : (acquire && !useSemaphores_ ? VK_IMAGE_LAYOUT_GENERAL : passLayout);
#ifndef _WIN32
        // The upscaler overwrites the entire output. It never reads GL's copy.
        if (acquire && i == Output) b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
#endif
        b.newLayout = acquire ? passLayout : VK_IMAGE_LAYOUT_GENERAL;
        b.srcQueueFamilyIndex = acquire ? VK_QUEUE_FAMILY_EXTERNAL : family_;
        b.dstQueueFamilyIndex = acquire ? family_ : VK_QUEUE_FAMILY_EXTERNAL;
        if (acquire) b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        else if (!first) b.srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    }
    vkCmdPipelineBarrier(cmd_, acquire || first ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
        acquire ? VK_PIPELINE_STAGE_ALL_COMMANDS_BIT : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0,
        0,nullptr,0,nullptr,4,transitions.data());
}

void Interop::submit(bool first) {
    vkCheck(vkEndCommandBuffer(cmd_), "end FSR commands");
    const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.waitSemaphoreCount = first || !useSemaphores_ ? 0 : 1; submit.pWaitSemaphores = &signals_[0]; submit.pWaitDstStageMask = &stage;
    submit.commandBufferCount = 1; submit.pCommandBuffers = &cmd_; submit.signalSemaphoreCount = useSemaphores_ ? 1 : 0; submit.pSignalSemaphores = &signals_[1];
    vkCheck(vkQueueSubmit(queue_, 1, &submit, submitted_[slot_]), "submit FSR to GPU");
    if (!useSemaphores_) {
        vkCheck(vkWaitForFences(device_, 1, &submitted_[slot_], VK_TRUE, 5000000000ULL), "wait for upscaler output");
        return;
    }
    // Between this line and the next one in open() is OpenGL's wait on the shared semaphore alone.
    if (first) status("First Vulkan commands submitted; OpenGL waits for them next");
    gl().wait(glSignals_[1],0,nullptr,4,textures_.data(),writeLayouts);
    glCheck("wait for FSR output");
}

void Interop::dispatch(float x, float y, float ms, float nearClip, float farClip, float fov, float sharp, bool reset) {
    if (!initialized_) throw std::logic_error("FSR is not initialized");
    // Signal flushes Unity's pending GL writes. Let the GPU finish them
    // while the CPU recycles and records this frame's Vulkan commands.
    if (!useSemaphores_) glFinish();
    else gl().signal(glSignals_[0],0,nullptr,4,textures_.data(),inputLayouts);
    glCheck("release scene inputs to FSR");
    slot_=(slot_+1)%commands_.size();
    cmd_=commands_[slot_];
    vkCheck(vkWaitForFences(device_,1,&submitted_[slot_],VK_TRUE,5000000000ULL), "recycle FSR command buffer");
    vkCheck(vkResetFences(device_,1,&submitted_[slot_]), "reset FSR fence");
    vkCheck(vkResetCommandBuffer(cmd_,0), "reset FSR commands");
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    vkCheck(vkBeginCommandBuffer(cmd_, &begin), "begin FSR frame");
    barriers(true,false);
    upscaler_.record(cmd_, {images_[0], images_[1], images_[2], images_[3], x,y,ms,nearClip,farClip,fov,sharp,reset});
    barriers(false,false);
    submit(false);
}

Interop::~Interop() {
    if (device_) {
        glFlush();
        vkDeviceWaitIdle(device_);
        glFinish();
        // The provider must release its Vulkan pipelines before the device.
        upscaler_.close();
        glDeleteTextures(4,textures_.data());
        if (glMemory_[0]) gl().deleteMemory(4,glMemory_.data());
        if (glSignals_[0]) gl().deleteSignals(2,glSignals_.data());
#ifdef _WIN32
        // After the OpenGL objects made from them (see shared_).
        glFinish();
        for (auto handle : shared_) CloseHandle(handle);
        shared_.clear();
#endif
        for (unsigned i=0; i<4; ++i) {
            if (images_[i].view) vkDestroyImageView(device_,images_[i].view,nullptr);
            if (images_[i].handle) vkDestroyImage(device_,images_[i].handle,nullptr);
            if (memory_[i]) vkFreeMemory(device_,memory_[i],nullptr);
        }
        for (auto signal: signals_) if (signal) vkDestroySemaphore(device_,signal,nullptr);
        for(auto f:submitted_)if(f)vkDestroyFence(device_,f,nullptr);
        if (pool_) vkDestroyCommandPool(device_,pool_,nullptr);
        vkDestroyDevice(device_,nullptr);
    }
    if (instance_) vkDestroyInstance(instance_,nullptr);
}
}
