#pragma once
// Present the game's OpenGL scene on desktops where WGL/D3D11 interop
// isn't available. Vulkan is optional. No loader or HDR surface means the
// player continues to present its own unmodified SDR swap chain.
#define VK_NO_PROTOTYPES
#ifdef _WIN32
#define VK_USE_PLATFORM_WIN32_KHR
#else
#define VK_USE_PLATFORM_XLIB_KHR
#include <dlfcn.h>
#endif
#include "../../third_party/vulkan-headers/include/vulkan/vulkan.h"
#include "hdr-gl.h"
#include <cstring>
#include <limits>
#include <vector>

namespace hdr {
namespace {
void vkCheck(VkResult result,const char *what) {
    if (result!=VK_SUCCESS)
        throw std::runtime_error(std::string(what)+" Vulkan result "+std::to_string(int(result)));
}

template<class T,class F> std::vector<T> enumerate(F get) {
    uint32_t count=0;
    vkCheck(get(&count,nullptr),"query list");
    std::vector<T> values(count);
    if (count) vkCheck(get(&count,values.data()),"read list");
    values.resize(count);
    return values;
}

bool advertised(const std::vector<VkExtensionProperties> &extensions,const char *name) {
    return std::any_of(extensions.begin(),extensions.end(),[=](const auto &e){
        return std::strcmp(e.extensionName,name)==0;
    });
}

// A 10-bit framebuffer by itself is not evidence of HDR. Both format and
// transfer function must match, even on displays with wide-gamut SDR.
VkSurfaceFormatKHR hdrFormat(const std::vector<VkSurfaceFormatKHR> &formats) {
    for (auto f:formats)
        if (f.colorSpace==VK_COLOR_SPACE_HDR10_ST2084_EXT &&
            (f.format==VK_FORMAT_A2B10G10R10_UNORM_PACK32 || f.format==VK_FORMAT_A2R10G10B10_UNORM_PACK32))
            return f;
    for (auto f:formats)
        if (f.colorSpace==VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT &&
            f.format==VK_FORMAT_R16G16B16A16_SFLOAT) return f;
    return {};
}

// The Vulkan surface belongs to a child of the game window. The parent is
// owned by GL and remains interactive, including when switching back to SDR.
struct Layer {
#ifdef _WIN32
    static constexpr const char *extension=VK_KHR_WIN32_SURFACE_EXTENSION_NAME;
    using Parent=HWND;
    HWND window{};
    static HWND child(HWND parent) {
        RECT area{};
        if (!GetClientRect(parent,&area)) return nullptr;
        return CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TRANSPARENT,L"STATIC",L"",
                               WS_CHILD|WS_DISABLED,0,0,area.right,area.bottom,parent,nullptr,
                               GetModuleHandleW(nullptr),nullptr);
    }
    void create(Parent childWindow,int,int) {
        window=childWindow;
        if (!IsWindow(window)) throw std::runtime_error("missing HDR output window");
    }
    void resize(int,int) {} // WM_SIZE runs on the thread that owns the player window.
    void show(bool visible) {
        // Never wait for the window thread while Unity waits for a render.
        if (IsWindow(window)) SetWindowPos(window,HWND_BOTTOM,0,0,0,0,
            SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_ASYNCWINDOWPOS|(visible?SWP_SHOWWINDOW:SWP_HIDEWINDOW));
    }
    ~Layer() { show(false); }
#else
    static constexpr const char *extension=VK_KHR_XLIB_SURFACE_EXTENSION_NAME;
    using Parent=Window;
    Display *display{};
    Window window{};
    void create(Parent parent,int w,int h) {
        display=XOpenDisplay(DisplayString(glXGetCurrentDisplay()));
        if (!display) throw std::runtime_error("cannot connect to X11 for HDR");
        // No input event selections. X11 propagates input to the game.
        window=XCreateSimpleWindow(display,parent,0,0,w,h,0,0,0);
        if (!window) throw std::runtime_error("cannot create HDR output window");
        XLowerWindow(display,window);
        XSync(display,False);
    }
    void resize(int w,int h) {
        XResizeWindow(display,window,w,h);
        XSync(display,False);
    }
    void show(bool visible) {
        if (visible) XMapWindow(display,window);
        else XUnmapWindow(display,window);
        XFlush(display);
    }
    ~Layer() { if (display) XCloseDisplay(display); }
#endif
};

struct VulkanOutput : Converter {
    Layer layer;
    bool metadata=false, shown=false;
    VkInstance instance{};
    VkPhysicalDevice physical{};
    VkDevice device{};
    VkSurfaceKHR surface{};
    VkSurfaceFormatKHR format{};
    VkQueue queue{};
    uint32_t family{};
    VkSwapchainKHR swap{};
    std::vector<VkImage> images;
    VkCommandPool pool{};
    VkCommandBuffer commands{};
    VkBuffer staging{};
    VkDeviceMemory memory{};
    VkFence copied{};
    VkSemaphore acquired{};
    std::vector<VkSemaphore> finished;
    void *pixels{};
    GLsizei bytes{};
    PFNGLGETTEXTUREIMAGEPROC download=proc<decltype(download)>("glGetTextureImage");
    PFNGLBINDBUFFERPROC bindBuffer=proc<decltype(bindBuffer)>("glBindBuffer");
    PFN_vkGetInstanceProcAddr lookup{};
    template<class F> F get(const char *name) const {
        auto address=lookup(instance,name);
        if (!address) throw std::runtime_error(std::string("Vulkan driver lacks ")+name);
        return reinterpret_cast<F>(address);
    }
#define HDR_VK_FN(name) PFN_vk##name name{};
#define HDR_VK_API(X) \
    X(DestroyInstance) X(DestroySurfaceKHR) X(EnumeratePhysicalDevices) \
    X(GetPhysicalDeviceSurfaceSupportKHR) X(GetPhysicalDeviceSurfaceFormatsKHR) \
    X(EnumerateDeviceExtensionProperties) X(GetPhysicalDeviceMemoryProperties) \
    X(GetPhysicalDeviceQueueFamilyProperties) X(GetPhysicalDeviceSurfaceCapabilitiesKHR) \
    X(CreateDevice) X(DestroyDevice) X(DeviceWaitIdle) X(GetDeviceQueue) \
    X(CreateSwapchainKHR) X(DestroySwapchainKHR) X(GetSwapchainImagesKHR) \
    X(CreateCommandPool) X(DestroyCommandPool) X(ResetCommandPool) X(AllocateCommandBuffers) \
    X(CreateBuffer) X(DestroyBuffer) X(GetBufferMemoryRequirements) X(BindBufferMemory) \
    X(AllocateMemory) X(FreeMemory) X(MapMemory) X(UnmapMemory) \
    X(CreateFence) X(WaitForFences) X(ResetFences) X(DestroyFence) \
    X(CreateSemaphore) X(DestroySemaphore) X(AcquireNextImageKHR) \
    X(BeginCommandBuffer) X(CmdPipelineBarrier) X(CmdCopyBufferToImage) X(EndCommandBuffer) \
    X(QueueSubmit) X(QueuePresentKHR)
    HDR_VK_API(HDR_VK_FN)
#undef HDR_VK_FN

    void open(Layer::Parent parent,int w,int h) {
#ifdef _WIN32
        static auto loader=LoadLibraryExW(L"vulkan-1.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (loader) lookup=reinterpret_cast<PFN_vkGetInstanceProcAddr>(reinterpret_cast<void *>(GetProcAddress(loader,"vkGetInstanceProcAddr")));
#else
        static auto loader=dlopen("libvulkan.so.1",RTLD_NOW|RTLD_LOCAL);
        if (loader) lookup=reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(loader,"vkGetInstanceProcAddr"));
#endif
        if (!lookup) throw std::runtime_error("no Vulkan loader");
        auto list=get<PFN_vkEnumerateInstanceExtensionProperties>("vkEnumerateInstanceExtensionProperties");
        auto available=enumerate<VkExtensionProperties>([&](uint32_t *n,VkExtensionProperties *p){
            return list(nullptr,n,p);
        });
        const char *extensions[]={VK_KHR_SURFACE_EXTENSION_NAME,Layer::extension,VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME};
        for (auto ext:extensions) if (!advertised(available,ext))
            throw std::runtime_error(std::string("Vulkan does not advertise ")+ext);
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName="Reincarnation";
        app.apiVersion=VK_API_VERSION_1_0;
        VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        info.pApplicationInfo=&app;
        info.enabledExtensionCount=uint32_t(std::size(extensions));
        info.ppEnabledExtensionNames=extensions;
        vkCheck(get<PFN_vkCreateInstance>("vkCreateInstance")(&info,nullptr,&instance),"create instance");
#define HDR_LOAD(name) name=get<PFN_vk##name>("vk" #name);
        HDR_VK_API(HDR_LOAD)
#undef HDR_LOAD
#undef HDR_VK_API
        layer.create(parent,w,h);
#ifdef _WIN32
        VkWin32SurfaceCreateInfoKHR target{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
        target.hinstance=GetModuleHandleW(nullptr);
        target.hwnd=layer.window;
        auto create=get<PFN_vkCreateWin32SurfaceKHR>("vkCreateWin32SurfaceKHR");
#else
        VkXlibSurfaceCreateInfoKHR target{VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR};
        target.dpy=layer.display;
        target.window=layer.window;
        auto create=get<PFN_vkCreateXlibSurfaceKHR>("vkCreateXlibSurfaceKHR");
#endif
        vkCheck(create(instance,&target,nullptr,&surface),"create HDR surface");
        auto gpus=enumerate<VkPhysicalDevice>([&](uint32_t *n,VkPhysicalDevice *p){
            return EnumeratePhysicalDevices(instance,n,p);
        });
        for (auto gpu:gpus) if (selectGPU(gpu)) return;
        throw std::runtime_error("no HDR10 or linear scRGB Vulkan surface for this display");
    }

    bool selectGPU(VkPhysicalDevice gpu) {
        const auto extensions=enumerate<VkExtensionProperties>([&](uint32_t *n,VkExtensionProperties *p){
            return EnumerateDeviceExtensionProperties(gpu,nullptr,n,p);
        });
        if (!advertised(extensions,VK_KHR_SWAPCHAIN_EXTENSION_NAME)) return false;
        uint32_t count{};
        GetPhysicalDeviceQueueFamilyProperties(gpu,&count,nullptr);
        std::vector<VkQueueFamilyProperties> families(count);
        GetPhysicalDeviceQueueFamilyProperties(gpu,&count,families.data());
        for (family=0;family<count;++family) {
            VkBool32 supported=VK_FALSE;
            if (families[family].queueCount && (families[family].queueFlags&VK_QUEUE_GRAPHICS_BIT) &&
                GetPhysicalDeviceSurfaceSupportKHR(gpu,family,surface,&supported)==VK_SUCCESS && supported) break;
        }
        if (family==count) return false;
        auto formats=enumerate<VkSurfaceFormatKHR>([&](uint32_t *n,VkSurfaceFormatKHR *p){
            return GetPhysicalDeviceSurfaceFormatsKHR(gpu,surface,n,p);
        });
        format=hdrFormat(formats);
        if (format.format==VK_FORMAT_UNDEFINED) return false;
        pq=format.colorSpace==VK_COLOR_SPACE_HDR10_ST2084_EXT;
        metadata=pq && advertised(extensions,VK_EXT_HDR_METADATA_EXTENSION_NAME);
        const char *enabled[]={VK_KHR_SWAPCHAIN_EXTENSION_NAME,VK_EXT_HDR_METADATA_EXTENSION_NAME};
        const float priority=1.f;
        VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        q.queueFamilyIndex=family;
        q.queueCount=1;
        q.pQueuePriorities=&priority;
        VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        info.queueCreateInfoCount=1;
        info.pQueueCreateInfos=&q;
        info.ppEnabledExtensionNames=enabled;
        info.enabledExtensionCount=metadata?2:1;
        if (CreateDevice(gpu,&info,nullptr,&device)!=VK_SUCCESS) return false;
        physical=gpu;
        GetDeviceQueue(device,family,0,&queue);
        return true;
    }

    void setLevels(Levels profile) {
        configure(profile);
        if (!metadata || !swap) return;
        VkHdrMetadataEXT hdr{VK_STRUCTURE_TYPE_HDR_METADATA_EXT};
        hdr.displayPrimaryRed={.708f,.292f};
        hdr.displayPrimaryGreen={.170f,.797f};
        hdr.displayPrimaryBlue={.131f,.046f};
        hdr.whitePoint={.3127f,.3290f};
        hdr.maxLuminance=hdr.maxContentLightLevel=float(levels.peak);
        hdr.minLuminance=.001f;
        // The video mastering maximum frame average is unknown for a live scene.
        hdr.maxFrameAverageLightLevel=0;
        get<PFN_vkSetHdrMetadataEXT>("vkSetHdrMetadataEXT")(device,1,&swap,&hdr);
    }

    void start(Layer::Parent parent,int w,int h,Levels profile) {
        open(parent,w,h);
        startMapping();
        configure(profile);
        resize(w,h);
    }
    void resize(int w,int h) {
        if (w==width && h==height) return;
        if (w<=0 || h<=0 || int64_t(w)*h>std::numeric_limits<GLsizei>::max()/8)
            throw std::runtime_error("invalid HDR window size");
        if (swap) {
            showSDR();
            release();
            layer.resize(w,h);
        }
        VkSurfaceCapabilitiesKHR caps{};
        vkCheck(GetPhysicalDeviceSurfaceCapabilitiesKHR(physical,surface,&caps),"query surface");
        if (!(caps.supportedUsageFlags&VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
            !(caps.supportedCompositeAlpha&VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) ||
            !(caps.supportedTransforms&VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR))
            throw std::runtime_error("HDR surface cannot receive the game image");
        VkExtent2D size{uint32_t(w),uint32_t(h)};
        if ((caps.currentExtent.width!=UINT32_MAX &&
             (caps.currentExtent.width!=size.width || caps.currentExtent.height!=size.height)) ||
             size.width<caps.minImageExtent.width || size.height<caps.minImageExtent.height ||
             size.width>caps.maxImageExtent.width || size.height>caps.maxImageExtent.height)
            throw std::runtime_error("HDR extent disagrees with game window");
        VkSwapchainCreateInfoKHR desc{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
        desc.surface=surface;
        desc.minImageCount=caps.minImageCount+1;
        if (caps.maxImageCount) desc.minImageCount=std::min(desc.minImageCount,caps.maxImageCount);
        desc.imageFormat=format.format;
        desc.imageColorSpace=format.colorSpace;
        desc.imageExtent=size;
        desc.imageArrayLayers=1;
        desc.imageUsage=VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        desc.imageSharingMode=VK_SHARING_MODE_EXCLUSIVE;
        desc.preTransform=VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
        desc.compositeAlpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        desc.presentMode=VK_PRESENT_MODE_FIFO_KHR;
        desc.clipped=VK_TRUE;
        vkCheck(CreateSwapchainKHR(device,&desc,nullptr,&swap),"create HDR swap chain");
        images=enumerate<VkImage>([&](uint32_t *n,VkImage *p){
            return GetSwapchainImagesKHR(device,swap,n,p);
        });
        finished.resize(images.size());
        VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        vkCheck(CreateSemaphore(device,&semaphore,nullptr,&acquired),"acquire semaphore");
        // A render fence retires the copy, not the presentation. Reuse a
        // present semaphore only when its very same image is reacquired.
        for (auto &done:finished)
            vkCheck(CreateSemaphore(device,&semaphore,nullptr,&done),"presentation semaphore");
        VkFenceCreateInfo f{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        f.flags=VK_FENCE_CREATE_SIGNALED_BIT;
        vkCheck(CreateFence(device,&f,nullptr,&copied),"transfer fence");
        VkCommandPoolCreateInfo p{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        p.queueFamilyIndex=family;
        vkCheck(CreateCommandPool(device,&p,nullptr,&pool),"create transfer pool");
        VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        a.commandPool=pool;
        a.commandBufferCount=1;
        a.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        vkCheck(AllocateCommandBuffers(device,&a,&commands),"allocate transfer commands");
        bytes=w*h*(pq?4:8);
        VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        buffer.size=bytes;
        buffer.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        buffer.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
        vkCheck(CreateBuffer(device,&buffer,nullptr,&staging),"create transfer buffer");
        VkMemoryRequirements requirements{};
        GetBufferMemoryRequirements(device,staging,&requirements);
        VkPhysicalDeviceMemoryProperties types{};
        GetPhysicalDeviceMemoryProperties(physical,&types);
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.allocationSize=requirements.size;
        constexpr VkMemoryPropertyFlags wanted=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        uint32_t index=0;
        for (;index<types.memoryTypeCount;++index)
            if ((requirements.memoryTypeBits&(1u<<index)) &&
                (types.memoryTypes[index].propertyFlags&wanted)==wanted) break;
        if (index==types.memoryTypeCount) throw std::runtime_error("missing coherent transfer memory");
        alloc.memoryTypeIndex=index;
        vkCheck(AllocateMemory(device,&alloc,nullptr,&memory),"allocate transfer memory");
        vkCheck(BindBufferMemory(device,staging,memory,0),"bind transfer memory");
        vkCheck(MapMemory(device,memory,0,VK_WHOLE_SIZE,0,&pixels),"map transfer memory");
        allocateInputs(w,h);
        gl.textures(GL_TEXTURE_2D,1,&result);
        gl.storage(result,1,GL_RGBA16F,w,h);
        checkGL("HDR conversion texture");
        setLevels(levels);
    }

    // The shared presentation path works across GPU vendors and can use
    // distinct GL and Vulkan devices. Pack on the driver, with no CPU
    // pixel conversion, and restore Unity's readback state afterwards.
    void readImage() {
        constexpr GLenum names[]={GL_PACK_ROW_LENGTH,GL_PACK_SKIP_ROWS,GL_PACK_SKIP_PIXELS,
                                  GL_PACK_SWAP_BYTES,GL_PACK_ALIGNMENT};
        GLint saved[std::size(names)]{},buffer{};
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&buffer);
        if (buffer) bindBuffer(GL_PIXEL_PACK_BUFFER,0);
        for (size_t i=0;i<std::size(names);++i) {
            glGetIntegerv(names[i],&saved[i]);
            glPixelStorei(names[i],names[i]==GL_PACK_ALIGNMENT ? 4 : 0);
        }
        const auto order=format.format==VK_FORMAT_A2R10G10B10_UNORM_PACK32 ? GL_BGRA : GL_RGBA;
        download(result,0,order,pq?GL_UNSIGNED_INT_2_10_10_10_REV:GL_HALF_FLOAT,bytes,pixels);
        for (size_t i=0;i<std::size(names);++i) glPixelStorei(names[i],saved[i]);
        if (buffer) bindBuffer(GL_PIXEL_PACK_BUFFER,buffer);
        checkGL("transfer HDR pixels");
    }

    void transfer(uint32_t index) {
        vkCheck(ResetCommandPool(device,pool,0),"reset transfer commands");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkCheck(BeginCommandBuffer(commands,&begin),"begin HDR transfer");
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        barrier.image=images[index];
        barrier.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        CmdPipelineBarrier(commands,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                           0,0,nullptr,0,nullptr,1,&barrier);
        VkBufferImageCopy copy{};
        copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        copy.imageExtent={uint32_t(width),uint32_t(height),1};
        CmdCopyBufferToImage(commands,staging,barrier.image,barrier.newLayout,1,&copy);
        barrier.oldLayout=barrier.newLayout;
        barrier.newLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask=0;
        CmdPipelineBarrier(commands,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                           0,0,nullptr,0,nullptr,1,&barrier);
        vkCheck(EndCommandBuffer(commands),"end HDR transfer");

        VkPipelineStageFlags wait=VK_PIPELINE_STAGE_TRANSFER_BIT;
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.pWaitDstStageMask=&wait;
        submit.waitSemaphoreCount=1;
        submit.pWaitSemaphores=&acquired;
        submit.commandBufferCount=1;
        submit.pCommandBuffers=&commands;
        submit.signalSemaphoreCount=1;
        submit.pSignalSemaphores=&finished[index];
        vkCheck(ResetFences(device,1,&copied),"reset HDR transfer fence");
        vkCheck(QueueSubmit(queue,1,&submit,copied),"submit HDR transfer");
    }
    void present() {
        snapshot(inputs[1]);
        mapScene();
        checkGL("convert HDR scene");
        constexpr uint64_t timeout=250'000'000; // no indefinite acquisition on a lost/hidden surface
        vkCheck(WaitForFences(device,1,&copied,VK_TRUE,timeout),"wait for HDR transfer");
        readImage();
        uint32_t index=0;
        VkResult status=AcquireNextImageKHR(device,swap,timeout,acquired,VK_NULL_HANDLE,&index);
        if (status!=VK_SUBOPTIMAL_KHR) vkCheck(status,"acquire HDR image");
        transfer(index);
        VkPresentInfoKHR info{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        info.waitSemaphoreCount=1;
        info.pWaitSemaphores=&finished[index];
        info.swapchainCount=1;
        info.pSwapchains=&swap;
        info.pImageIndices=&index;
        status=QueuePresentKHR(queue,&info);
        if (status!=VK_SUBOPTIMAL_KHR) vkCheck(status,"present HDR image");
        if (!shown) {
            layer.show(true);
            shown=true;
            presenting=true;
            log("HDR active: Vulkan %s %dx%d, peak %d, paper white %d, UI %d nits",
                pq?"HDR10 PQ":"linear scRGB",width,height,levels.peak,levels.paper,levels.ui);
            logColors();
        }
    }
    void showSDR() {
        captured=haveLight=false;
        if (shown) {
            layer.show(false);
            shown=false;
            presenting=false;
            log("SDR: Vulkan HDR paused");
        }
    }
    void release() {
        if (!device) return;
        DeviceWaitIdle(device);
        if (pool) DestroyCommandPool(device,pool,nullptr);
        if (copied) DestroyFence(device,copied,nullptr);
        if (acquired) DestroySemaphore(device,acquired,nullptr);
        for (auto f:finished) if (f) DestroySemaphore(device,f,nullptr);
        if (pixels) UnmapMemory(device,memory);
        if (staging) DestroyBuffer(device,staging,nullptr);
        if (memory) FreeMemory(device,memory,nullptr);
        if (swap) DestroySwapchainKHR(device,swap,nullptr);
        pool={}; copied={}; acquired={}; pixels={}; staging={}; memory={}; swap={};
        finished.clear();
        releaseTextures();
    }
    ~VulkanOutput() {
        // Unity can destroy the parent before its render thread stops.
        // XCloseDisplay retires our child even if it is still mapped.
        // Unmapping a child that vanished with its parent is a BadWindow.
        if (shown) presenting=false;
        release();
        if (device) DestroyDevice(device,nullptr);
        if (surface) DestroySurfaceKHR(instance,surface,nullptr);
        if (instance && DestroyInstance) DestroyInstance(instance,nullptr);
    }
};
} // namespace
} // namespace hdr
