#include "fsr31.h"
#include "fsr31-pass.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#define FSR_EXPORT extern "C" __declspec(dllexport)
#else
#include "../linux_player/upscaler.h"
#include <dlfcn.h>
#define FSR_EXPORT static
#endif

namespace fsr31 {
namespace {
using Object = void*;
#ifdef _WIN32
using Visit = void(*)(void(*)(const char*,void*));
std::map<std::string,void*> functions;
template<class Function> Function icall(const char *name) {
    static auto visit = reinterpret_cast<Visit>(GetProcAddress(GetModuleHandleW(L"GameAssembly.dll"),"VisitRegisteredCalls"));
    if (functions.empty() && visit) visit([](const char *key,void *value){functions.emplace(key,value);});
    return reinterpret_cast<Function>(functions.at(name));
}
template<class Function> Function exported(const char *name) {
    auto result = GetProcAddress(GetModuleHandleW(L"GameAssembly.dll"),name);
    if (!result) throw std::runtime_error(std::string("Missing Unity function ")+name);
    return reinterpret_cast<Function>(result);
}
std::wstring text(Object value) {
    if (!value) return {};
    static const auto length = exported<int(*)(Object)>("il2cpp_string_length");
    static const auto chars = exported<const wchar_t*(*)(Object)>("il2cpp_string_chars");
    const int n = length(value);
    return n>0 && n<256 ? std::wstring(chars(value),n) : std::wstring();
}
int property(const wchar_t *name) {
    static const auto make = exported<Object(*)(const wchar_t*,int)>("il2cpp_string_new_utf16");
    static const auto id = icall<int(*)(Object)>("UnityEngine.Shader::PropertyToID");
    return id(make(name,int(wcslen(name))));
}
#else
Object assemblyHandle{};
template<class Function> Function exported(const char *name) {
    auto result=dlsym(assemblyHandle,name);
    if (!result) throw std::runtime_error(std::string("Missing IL2CPP export ")+name);
    return reinterpret_cast<Function>(result);
}
template<class Function> Function icall(const char *name) {
    static const auto resolve=exported<Object(*)(const char*)>("il2cpp_resolve_icall");
    auto result=resolve(name);
    if (!result) throw std::runtime_error(std::string("Missing Unity function ")+name);
    return reinterpret_cast<Function>(result);
}
// Unity strings are always UTF-16. Linux wchar_t is 32 bits.
std::wstring text(Object value) {
    if (!value) return {};
    static const auto length=exported<int(*)(Object)>("il2cpp_string_length");
    static const auto chars=exported<const char16_t*(*)(Object)>("il2cpp_string_chars");
    const int n=length(value);
    if (n<=0 || n>=256) return {};
    const auto first=chars(value);
    return {first,first+n};
}
int property(std::wstring_view name) {
    static const auto make=exported<Object(*)(const char16_t*,int)>("il2cpp_string_new_utf16");
    static const auto id=icall<int(*)(Object)>("UnityEngine.Shader::PropertyToID");
    std::u16string utf16(name.begin(),name.end());
    return id(make(utf16.data(),int(utf16.size())));
}
#endif
struct Target {
    int type=2, name=-1, instance=0;
    void *buffer=nullptr;
    int mip=0,face=-1,slice=0;
};
static_assert(sizeof(Target)==40);
// Unity 2019.4 RenderTextureDescriptor and RenderTargetIdentifier layouts.
struct Descriptor {
    int width,height,samples=1,volume=1,mips=1,format,stencil=0,depthBits=0;
    int dimension=2,shadow=0,vr=0,flags=32,memoryless=0;
};
static_assert(sizeof(Descriptor)==0x34);
struct Surface {
    Object texture{};
    Target target{};
    uint32_t handle{},name{};
};
Surface targets[3];
uint32_t generation=0;
// Each wrapper belongs to one set of render textures. Keep both the managed
// references and the Unity texture alive across Resources.UnloadUnusedAssets.
struct ExternalOutput {
    Object texture{},properties{};
    uint32_t textureHandle{},propertiesHandle{},name{};
    bool attempted=false;

    void retire() {
        if(texture){
            static const auto destroy=icall<void(*)(Object,float)>("UnityEngine.Object::Destroy");
            destroy(texture,0.f);
        }
        static const auto free=exported<void(*)(uint32_t)>("il2cpp_gchandle_free");
        if(propertiesHandle)free(propertiesHandle);
        if(textureHandle)free(textureHandle);
        *this={};
    }
    Object bind(uint32_t next,int width,int height) {
        if(!next)return nullptr;
        if(attempted)return name==next ? properties : nullptr;
        attempted=true;
        static const auto domain=exported<Object(*)()>("il2cpp_domain_get");
        static const auto assembly=exported<Object(*)(Object,const char*)>("il2cpp_domain_assembly_open");
        static const auto image=exported<Object(*)(Object)>("il2cpp_assembly_get_image");
        static const auto cls=exported<Object(*)(Object,const char*,const char*)>("il2cpp_class_from_name");
        static const auto method=exported<Object(*)(Object,const char*,int)>("il2cpp_class_get_method_from_name");
        static const auto invoke=exported<Object(*)(Object,Object,Object*,Object*)>("il2cpp_runtime_invoke");
        static const auto allocate=exported<Object(*)(Object)>("il2cpp_object_new");
        static const auto keep=exported<uint32_t(*)(Object,bool)>("il2cpp_gchandle_new");
        static const auto flags=icall<void(*)(Object,int)>("UnityEngine.Object::set_hideFlags");
        static const auto native=icall<void*(*)(Object)>("UnityEngine.Texture::GetNativeTexturePtr");
        static const auto set=icall<void(*)(Object,int,Object)>("UnityEngine.MaterialPropertyBlock::SetTextureImpl");
        static const auto core=assembly(domain(),"UnityEngine.CoreModule");
        static const auto types=core?image(core):nullptr;
        static const auto textureClass=types?cls(types,"UnityEngine","Texture2D"):nullptr;
        static const auto blockClass=types?cls(types,"UnityEngine","MaterialPropertyBlock"):nullptr;
        static const auto create=textureClass?method(textureClass,"CreateExternalTexture",6):nullptr;
        static const auto construct=blockClass?method(blockClass,".ctor",0):nullptr;
        if(!create || !construct)throw std::runtime_error("missing external texture or draw property constructor");
        int rgbaHalf=17;
        bool mipmaps=false,linear=true;
        uintptr_t glName=next;
        Object error=nullptr,args[]{&width,&height,&rgbaHalf,&mipmaps,&linear,&glName};
        texture=invoke(create,nullptr,args,&error);
        if(error || !texture)throw std::runtime_error("could not wrap the FSR output");
        textureHandle=keep(texture,false);
        flags(texture,32); // HideFlags.DontUnloadUnusedAsset
        if(uintptr_t(native(texture))!=next)throw std::runtime_error("external FSR texture name mismatch");
        properties=allocate(blockClass);
        if(!properties)throw std::runtime_error("could not allocate final draw properties");
        propertiesHandle=keep(properties,false);
        invoke(construct,properties,nullptr,&error);
        if(error)throw std::runtime_error("could not initialize final draw properties");
        set(properties,property(L"_BlitTex"),texture);
        set(properties,property(L"_MainTex"),texture);
        name=next;
        status("Direct FSR output ready: %dx%d",width,height);
        return properties;
    }
} externalOutput;
std::array<uint32_t,4> dimensions{};
bool resizing(uint32_t width,uint32_t height) {
    static std::array<uint32_t,2> pending{};
    static std::chrono::steady_clock::time_point since{};
    if(!generation || (dimensions[2]==width && dimensions[3]==height)){
        pending={};
        return false;
    }
    const std::array<uint32_t,2> size{width,height};
    const auto now=std::chrono::steady_clock::now();
    if(size!=pending){pending=size;since=now;}
    // Render natively while a drag is changing the client size. Recreating
    // the Vulkan device for every intermediate WM_SIZE stalls the render queue.
    return now-since<std::chrono::milliseconds(160);
}
void prepareTargets(const SceneFrame& data,bool inPlace=false) {
    std::array<uint32_t,4> next={data.renderWidth,data.renderHeight,data.width,data.height};
    if(next==dimensions && (inPlace || targets[0].texture))return;
    const bool changed=next!=dimensions;
    if(changed)externalOutput.retire();
    static const auto create=icall<Object(*)(const Descriptor*)>("UnityEngine.RenderTexture::GetTemporary_Internal_Injected");
    static const auto release=icall<void(*)(Object)>("UnityEngine.RenderTexture::ReleaseTemporary");
    static const auto idOffset=icall<int(*)()>("UnityEngine.Object::GetOffsetOfInstanceIDInCPlusPlusObject")();
    static const auto native=icall<void*(*)(Object)>("UnityEngine.Texture::GetNativeTexturePtr");
    static const auto realize=icall<uint8_t(*)(Object)>("UnityEngine.RenderTexture::Create");
    static const auto isCreated=icall<uint8_t(*)(Object)>("UnityEngine.RenderTexture::IsCreated");
    static const auto keep=exported<uint32_t(*)(Object,bool)>("il2cpp_gchandle_new");
    static const auto free=exported<void(*)(uint32_t)>("il2cpp_gchandle_free");
    for (unsigned i=0;i<3;++i){
        auto& t=targets[i];
        if(t.texture){release(t.texture);free(t.handle);t=Surface{};}
        // In the menu the current color and depth attachments are available
        // to the render thread and no staging textures are needed.
        if(inPlace)continue;
        Descriptor d{int(i==2?data.width:data.renderWidth),int(i==2?data.height:data.renderHeight)};
        d.format=i==1?49:48;
        t.texture=create(&d);
        if(!t.texture)throw std::runtime_error("Unity could not allocate FSR render textures");
        t.handle=keep(t.texture,false);
        void *object=nullptr;
        std::memcpy(&object,static_cast<char*>(t.texture)+2*sizeof(void*),sizeof(object));
        if(!object || idOffset<=0 || idOffset>256)throw std::runtime_error("Unity render texture identity unavailable");
        t.target.type=-2;
        std::memcpy(&t.target.instance,static_cast<char*>(object)+idOffset,sizeof(int));
        if(!isCreated(t.texture) && !realize(t.texture))throw std::runtime_error("Unity could not create the FSR render target");
        t.name=uint32_t(reinterpret_cast<uintptr_t>(native(t.texture)));
        if(!t.name)throw std::runtime_error("Unity did not expose the OpenGL texture for target "+std::to_string(i));
    }
    dimensions=next;
    if(changed)++generation;
}
std::atomic<bool> failed{};
Object camera{}, command{};
Target source{};
SceneFrame frame{};
// Unity records the event and draws into the same command buffer. Finish the
// choice of output while recording, before ExecuteCommandBuffer submits it.
SceneFrame *recording{};
bool needsCopiedOutput=false;
bool menuCamera=false;
unsigned uiCommands=0;
Matrix originalProjection{};
float originalCameraRect[4]{};
bool internalRect=false;
void restoreRect(){
    if(!internalRect)return;
    static const auto set=icall<void(*)(Object,const float*)>("UnityEngine.Camera::set_rect_Injected");
    set(camera,originalCameraRect);
    internalRect=false;
}
Object asset{};
float originalScale{};
uint8_t originalDepth{};
bool modified=false;
bool jittered=false;
unsigned quality=1, sharpness=20;
int setting(const char *key,int fallback,int limit) {
    const char *value=std::getenv(key);
    if (!value || !*value) return fallback;
    char *end=nullptr;long n=std::strtol(value,&end,10);
    return !*end && n>=0 && n<=limit ? int(n) : fallback;
}
Matrix multiply(const Matrix& a, const Matrix& b) {
    Matrix out{};
    for(unsigned col=0; col<4; ++col) for(unsigned row=0; row<4; ++row)
        for(unsigned k=0; k<4; ++k) out[4*col+row] += a[4*k+row]*b[4*col+k];
    return out;
}
float halton(unsigned index,unsigned base) {
    float value=0, scale=1;
    for(; index; index/=base) {scale/=base;value+=(index%base)*scale;}
    return value-.5f;
}
// Supersampling (REINCOMP_SUPERSAMPLE=150 or 200) runs no upscaler. LWRP is
// told to draw the scene at that scale of the window (its own render scale),
// and its final pass draws the larger picture into the window, so each window
// pixel is the average of several drawn ones: the game has no anti-aliasing
// of its own, and this smooths its stair-stepped edges.
int supersample() {
#ifndef _WIN32
    return 0; // Linux handles live supersampling separately when the plugin is off.
#else
    static const int percent=[]{
        const char *value=std::getenv("REINCOMP_SUPERSAMPLE");
        const int n=value ? std::atoi(value) : 0;
        return n==150 || n==200 ? n : 0;
    }();
    return percent;
#endif
}
bool supersampleBroken=false;
void restore() {
    restoreRect();
    if(jittered){
        static const auto reset=icall<void(*)(Object)>("UnityEngine.Camera::ResetProjectionMatrix");
        static const auto get=icall<void(*)(Object,float*)>("UnityEngine.Camera::get_projectionMatrix_Injected");
        static const auto projection=icall<void(*)(Object,const float*)>("UnityEngine.Camera::set_projectionMatrix_Injected");
        reset(camera);
        Matrix automatic;
        get(camera,automatic.data());
        if(!std::equal(automatic.begin(),automatic.end(),originalProjection.begin(),[](float a,float b){return std::abs(a-b)<1e-6f;}))
            projection(camera,originalProjection.data());
        jittered=false;
    }
    if(modified){
        std::memcpy(static_cast<char*>(asset)+0x48,&originalScale,sizeof(float));
        *(static_cast<uint8_t*>(asset)+0x38)=originalDepth;
        modified=false;
    }
    camera=nullptr;command=nullptr;recording=nullptr;
    menuCamera=false;uiCommands=0;
}
void prepare(Object cam) {
    restore();
    if(failed.load(std::memory_order_relaxed) || !cam)return;
    static const auto activeScene=icall<void(*)(int*)>("UnityEngine.SceneManagement.SceneManager::GetActiveScene_Injected");
    static const auto sceneName=icall<Object(*)(int)>("UnityEngine.SceneManagement.Scene::GetNameInternal");
    activeScene(&frame.scene);
    static std::optional<int> lastScene;
    static bool menu=false;
    if(lastScene!=frame.scene){
        lastScene=frame.scene;
        // Mama's room and the out-of-game tabs share the "default" scene.
        // Their text and banners are drawn by the perspective scene camera.
        menu=text(sceneName(frame.scene))==L"default";
        if(menu)status("Rendering menu at native resolution%s",supersample()?"":" with scene AA before UI");
    }
    if(menu && supersample())return;
    static const auto target=icall<Object(*)(Object)>("UnityEngine.Camera::get_targetTexture");
    static const auto ortho=icall<uint8_t(*)(Object)>("UnityEngine.Camera::get_orthographic");
    static const auto stereo=icall<uint8_t(*)(Object)>("UnityEngine.Camera::get_stereoEnabled");
    static const auto camType=icall<int(*)(Object)>("UnityEngine.Camera::get_cameraType");
    if(target(cam) || ortho(cam) || stereo(cam) || camType(cam)!=1)return;
    static const auto current=icall<Object(*)()>("UnityEngine.Rendering.GraphicsSettings::get_INTERNAL_currentRenderPipeline");
    asset=current();
    if(!asset)return;
    static const auto klass=exported<Object(*)(Object)>("il2cpp_object_get_class");
    static const auto field=exported<Object(*)(Object,const char*)>("il2cpp_class_get_field_from_name");
    static const auto offset=exported<size_t(*)(Object)>("il2cpp_field_get_offset");
    static Object verified=nullptr;
    if(klass(asset)!=verified){
        auto type=klass(asset), scale=field(type,"m_RenderScale"), depth=field(type,"m_RequireDepthTexture");
        if(!scale || !depth || offset(scale)!=0x48 || offset(depth)!=0x38)
            throw std::runtime_error("the active pipeline does not expose LWRP scene resolution and depth");
        verified=type;
        quality=setting("REINCOMP_FSR_QUALITY",1,4);
        sharpness=setting("REINCOMP_FSR_SHARPNESS",20,100);
        status("LWRP camera selected, quality=%u sharpness=%u",quality,sharpness);
    }
    static const auto w=icall<int(*)(Object)>("UnityEngine.Camera::get_pixelWidth");
    static const auto h=icall<int(*)(Object)>("UnityEngine.Camera::get_pixelHeight");
    static const auto screenW=icall<int(*)()>("UnityEngine.Screen::get_width");
    static const auto screenH=icall<int(*)()>("UnityEngine.Screen::get_height");
    int width=w(cam),height=h(cam);
    if(width<=0 || height<=0 || width!=screenW() || height!=screenH())return;
    if(resizing(width,height))return;
    static const auto getRect=icall<void(*)(Object,float*)>("UnityEngine.Camera::get_rect_Injected");
    getRect(cam,originalCameraRect);
    if(std::abs(originalCameraRect[0])>1.e-5f || std::abs(originalCameraRect[1])>1.e-5f ||
       std::abs(originalCameraRect[2]-1.f)>1.e-5f || std::abs(originalCameraRect[3]-1.f)>1.e-5f)return;
    static const auto proj=icall<void(*)(Object,float*)>("UnityEngine.Camera::get_projectionMatrix_Injected");
    static const auto setProjection=icall<void(*)(Object,const float*)>("UnityEngine.Camera::set_projectionMatrix_Injected");
    static const auto view=icall<void(*)(Object,float*)>("UnityEngine.Camera::get_worldToCameraMatrix_Injected");
    static const auto gpuProjection=icall<void(*)(const float*,bool,float*)>("UnityEngine.GL::GetGPUProjectionMatrix_Injected");
    static const auto inverse=icall<void(*)(const float*,float*)>("UnityEngine.Matrix4x4::Inverse_Injected");
    static const auto nearClip=icall<float(*)(Object)>("UnityEngine.Camera::get_nearClipPlane");
    static const auto farClip=icall<float(*)(Object)>("UnityEngine.Camera::get_farClipPlane");
    static const auto fov=icall<float(*)(Object)>("UnityEngine.Camera::get_fieldOfView");
    static const auto count=icall<int(*)()>("UnityEngine.Time::get_frameCount");
    if(supersample()){
        if(supersampleBroken)return;
        // The scale is read after culling and holds for this camera only (restore puts it back).
        // LWRP's final blit shrinks the larger picture to the window.
        camera=cam; frame.width=width; frame.height=height;
        std::memcpy(&originalScale,static_cast<char*>(asset)+0x48,sizeof(float));
        originalDepth=*(static_cast<uint8_t*>(asset)+0x38);
        const float scale=supersample()/100.f;
        std::memcpy(static_cast<char*>(asset)+0x48,&scale,sizeof(float));
        modified=true;
        static bool told=false;
        if(!told){status("Supersampling: scene drawn at %d%% of %dx%d",supersample(),width,height);told=true;}
        return;
    }
    camera=cam;menuCamera=menu;
    frame.index=count(); frame.width=width; frame.height=height; frame.camera=reinterpret_cast<uintptr_t>(cam);
    // UI shares the scene target here. Reducing it would reduce text and
    // banner resolution as well, so use the upscaler's native AA mode.
    Upscaler::renderSize(menu?0:quality,width,height,frame.renderWidth,frame.renderHeight);
    std::memcpy(&originalScale,static_cast<char*>(asset)+0x48,sizeof(float));
    originalDepth=*(static_cast<uint8_t*>(asset)+0x38);
    // The camera rect sizes both the LWRP attachments and the scene
    // viewport. Applying renderScale as well would scale the scene twice.
    const float unit=1.f;
    std::memcpy(static_cast<char*>(asset)+0x48,&unit,sizeof(float));
    *(static_cast<uint8_t*>(asset)+0x38)=1; modified=true;
    proj(cam,originalProjection.data());
    Matrix worldToView,clipFromView;
    view(cam,worldToView.data());gpuProjection(originalProjection.data(),true,clipFromView.data());
    frame.clipFromWorld=multiply(clipFromView,worldToView);
    inverse(frame.clipFromWorld.data(),frame.worldFromClip.data());
    unsigned phase=frame.index%std::max(1u,unsigned(8.f*width/float(frame.renderWidth)*width/float(frame.renderWidth)))+1;
    // Do not jitter menus until the render thread has seen a compatible
    // color/depth pair. Some transition screens have no 3D pass at all.
    if(!menu || menuReady(frame.index)){
        frame.jitterX=halton(phase,2);frame.jitterY=halton(phase,3);
        auto jitter=originalProjection;
        jitter[8] += 2*frame.jitterX/frame.renderWidth; jitter[9] += 2*frame.jitterY/frame.renderHeight;
        setProjection(cam,jitter.data()); jittered=true;
    }else frame.jitterX=frame.jitterY=0;
    frame.nearClip=nearClip(cam);frame.farClip=farClip(cam);frame.verticalFov=fov(cam)*.01745329252f;
    frame.sharpness=sharpness*.01f;frame.reversed=false; // Desktop OpenGL uses forward Z.
    if(frame.renderWidth != frame.width || frame.renderHeight != frame.height){
        static const auto set=icall<void(*)(Object,const float*)>("UnityEngine.Camera::set_pixelRect_Injected");
        const float rect[4]={0,0,float(frame.renderWidth),float(frame.renderHeight)};
        set(cam,rect);
        internalRect=true;
    }
}
}

void status(const char *format,...) {
    static FILE *log=[]() -> FILE* {
#ifdef _WIN32
        const auto data = _wgetenv(L"REINCOMP_PLAYER_DATA");
        return data && *data ? _wfopen((std::filesystem::path(data)/L"fsr31.log").c_str(),L"w") : nullptr;
#else
        const auto data = std::getenv("REINCOMP_PLAYER_DATA");
        return data && *data ? std::fopen((std::filesystem::path(data)/"fsr31.log").c_str(),"w") : stderr;
#endif
    }();
    if(!log)return;
    va_list args;va_start(args,format);std::vfprintf(log,format,args);va_end(args);
    std::fputc('\n',log);std::fflush(log);
}
void disable(const char *reason) {
    if(!failed.exchange(true))status("FSR disabled: %s",reason);
}

// Supersampling: the post-processing stack works at the camera's own size. It shrinks the
// larger scene to that size, and draws its finished picture with the camera's pixel rectangle
// as the viewport into the colour texture the render scale made larger: the picture fills a
// corner of it, over the scene as it was. That picture is the supersampled one, so it is
// copied as it is over the whole texture; the interface is then drawn at the larger size and
// LWRP's final blit shrinks both. Drawing the stack's last pass over the whole texture
// instead stretches the shrunk picture again, and is blurred.
struct Corner {Object texture{}; uint32_t handle{}; Target target{}; int width=0,height=0;} corner;
Target colour{}; bool colourKnown=false;       // the camera's colour texture, from the final blit
struct PostBuffer {Object cmd{}; int draws=0;} post;
Object namedCmd{}; bool namedPost=false;
void prepareCorner(int width,int height) {
    if(corner.texture && corner.width==width && corner.height==height)return;
    static const auto create=icall<Object(*)(const Descriptor*)>("UnityEngine.RenderTexture::GetTemporary_Internal_Injected");
    static const auto release=icall<void(*)(Object)>("UnityEngine.RenderTexture::ReleaseTemporary");
    static const auto idOffset=icall<int(*)()>("UnityEngine.Object::GetOffsetOfInstanceIDInCPlusPlusObject")();
    static const auto realize=icall<uint8_t(*)(Object)>("UnityEngine.RenderTexture::Create");
    static const auto isCreated=icall<uint8_t(*)(Object)>("UnityEngine.RenderTexture::IsCreated");
    static const auto setFilter=icall<void(*)(Object,int)>("UnityEngine.Texture::set_filterMode");
    static const auto keep=exported<uint32_t(*)(Object,bool)>("il2cpp_gchandle_new");
    static const auto free=exported<void(*)(uint32_t)>("il2cpp_gchandle_free");
    if(corner.texture){release(corner.texture);free(corner.handle);corner=Corner{};}
    Descriptor d{width,height};
    d.format=48;
    corner.texture=create(&d);
    if(!corner.texture)throw std::runtime_error("Unity could not allocate the supersampling texture");
    corner.handle=keep(corner.texture,false);
    void *object=nullptr;
    std::memcpy(&object,static_cast<char*>(corner.texture)+2*sizeof(void*),sizeof(object));
    if(!object || idOffset<=0 || idOffset>256)throw std::runtime_error("Unity render texture identity unavailable");
    corner.target.type=-2;
    std::memcpy(&corner.target.instance,static_cast<char*>(object)+idOffset,sizeof(int));
    if(!isCreated(corner.texture) && !realize(corner.texture))throw std::runtime_error("Unity could not create the supersampling texture");
    setFilter(corner.texture,0); // FilterMode.Point
    corner.width=width;corner.height=height;
}
void supersampleDraw(Object cmd) {
    if(cmd!=namedCmd){
        static const auto name=icall<Object(*)(Object)>("UnityEngine.Rendering.CommandBuffer::get_name");
        auto pass=text(name(cmd));
        std::transform(pass.begin(),pass.end(),pass.begin(),::towlower);
        namedCmd=cmd; namedPost=pass.find(L"postprocessing")!=pass.npos;
        if(namedPost)post=PostBuffer{cmd,0};
    }
    if(namedPost && cmd==post.cmd)++post.draws;
}
// Called before a command buffer runs: the copy is added after the stack's own draws.
void supersampleExecuted(Object cmd) {
    const bool stack=cmd && cmd==post.cmd && post.draws>0;
    if(cmd==post.cmd)post=PostBuffer{};
    namedCmd=nullptr;
    if(!stack || !camera || !colourKnown || supersampleBroken)return;
    try {
        struct Vec2 {float x,y;};
        static const auto blit=icall<void(*)(Object,const Target*,const Target*,Object,int,const Vec2*,const Vec2*,int,int)>(
            "UnityEngine.Rendering.CommandBuffer::Blit_Identifier_Injected");
        const int percent=supersample();
        const float scale=percent/100.f;
        // The copy is read without blending. Twice: each pixel of the picture becomes four equal
        // ones, which the final blit averages back to that pixel. One and a half: every other
        // pixel takes a quarter of its neighbour, which measured sharper than a blended copy.
        prepareCorner(int(frame.width),int(frame.height));
        const Vec2 part{frame.width/float(int(frame.width*scale)),frame.height/float(int(frame.height*scale))},whole{1,1},origin{0,0};
        blit(cmd,&colour,&corner.target,nullptr,-1,&part,&origin,0,0);
        blit(cmd,&corner.target,&colour,nullptr,-1,&whole,&origin,0,0);
    } catch(const std::exception& error) {
        supersampleBroken=true;
        status("Supersampling switched off: %s",error.what());
    }
}
FSR_EXPORT void FsrBeforeCull(Object cam) {
    try {prepare(cam);} catch(const std::exception& error){disable(error.what());}
}
FSR_EXPORT const Target* FsrSetTexture(Object cmd,int id,const Target *target) {
    if(!camera || menuCamera || failed.load(std::memory_order_relaxed) || !target)return target;
    try {
        static const int blit=property(L"_BlitTex");
        static const auto name=icall<Object(*)(Object)>("UnityEngine.Rendering.CommandBuffer::get_name");
        if(id!=blit)return target;
        auto pass=text(name(cmd));
        std::transform(pass.begin(),pass.end(),pass.begin(),::towlower);
        if(pass.find(L"final")==pass.npos || pass.find(L"blit")==pass.npos)return target;
        if(supersample()){colour=*target;colourKnown=true;command=cmd;return target;} // LWRP shrinks the scene itself
        restoreRect();
        source=*target;
        static bool identified=false;
        if(!identified){status("Final blit identified, source type=%d property=%d",source.type,source.name);identified=true;}
        struct Vec2 {float x,y;};
        static const auto recordBlit=icall<void(*)(Object,const Target*,const Target*,Object,int,const Vec2*,const Vec2*,int,int)>(
            "UnityEngine.Rendering.CommandBuffer::Blit_Identifier_Injected");
        static const auto issue=icall<void(*)(Object,decltype(&renderEvent),int,void*)>(
            "UnityEngine.Rendering.CommandBuffer::IssuePluginEventAndDataInternal");
        static const int depth=property(L"_CameraDepthTexture");
        Target depthTarget{};depthTarget.type=-4;depthTarget.name=depth;
        prepareTargets(frame);
        frame.generation=generation;
        frame.sceneColor=targets[0].name;frame.sceneDepth=targets[1].name;frame.destination=targets[2].name;
        const Vec2 scale{1,1},offset{0,0};
        auto copy=[&](const Target& a,const Target& b){recordBlit(cmd,&a,&b,nullptr,-1,&scale,&offset,0,0);};
        copy(source,targets[0].target);
        copy(depthTarget,targets[1].target);
        auto pending=std::make_unique<SceneFrame>(frame);
        issue(cmd,renderEvent,Composite,pending.get());
        recording=pending.release();
        needsCopiedOutput=false;
        command=cmd;
        return &targets[2].target;
    }catch(const std::exception& error){disable(error.what());return target;}
}
// The two staging blits above target internal-resolution textures. The
// fullscreen mesh in LWRP's final pass must cover the camera output even if
// Unity retained the last staging viewport across a target switch or resize.
FSR_EXPORT void FsrFinalViewport(Object cmd) {
    if (supersample()) { if (camera) supersampleDraw(cmd); return; }
    if (!camera || !command || cmd != command) return;
    static const auto set = icall<void(*)(Object,const float*)>(
        "UnityEngine.Rendering.CommandBuffer::SetViewport_Injected");
    const float viewport[] = {0.f, 0.f, float(frame.width), float(frame.height)};
    set(cmd, viewport);
}
FSR_EXPORT const Target* FsrBlitSource(Object cmd,const Target *target) {
    if(supersample())return target;
    if(cmd==command && camera && target && target->type==source.type && target->name==source.name &&
       target->instance==source.instance && !failed.load(std::memory_order_relaxed)){
        FsrFinalViewport(cmd);
        needsCopiedOutput=true;
        if(recording)recording->copyOutput=true;
        return &targets[2].target;
    }
    return target;
}
FSR_EXPORT Object FsrDrawProperties(Object cmd,Object block) {
    if(!camera || cmd!=command || !recording)return block;
    if(!block && !failed.load(std::memory_order_relaxed)){
        try {
            const auto name=sharedOutput(recording->generation);
            if(auto properties=externalOutput.bind(name,recording->width,recording->height)){
                recording->directOutput=name;
                recording->copyOutput=needsCopiedOutput;
                return properties;
            }
        }catch(const std::exception& error){status("FSR using copied output: %s",error.what());}
    }
    needsCopiedOutput=true;
    recording->copyOutput=true;
    return block;
}
// LWRP brackets the perspective menu pass with two commands named UI,
// then draws the flat interface on the same target. Resolve the room here.
// Reset the command buffer projection *before* text is drawn. Waiting for
// camera restore at Submit would still make the lettering move each frame.
static void menuCommand(Object cmd) {
    static const auto name=icall<Object(*)(Object)>("UnityEngine.Rendering.CommandBuffer::get_name");
    if(text(name(cmd))!=L"UI" || ++uiCommands!=2)return;
    static const auto issue=icall<void(*)(Object,decltype(&renderEvent),int,void*)>(
        "UnityEngine.Rendering.CommandBuffer::IssuePluginEventAndDataInternal");
    static const auto setProjection=icall<void(*)(Object,const float*)>(
        "UnityEngine.Rendering.CommandBuffer::SetProjectionMatrix_Injected");
    prepareTargets(frame,true);
    auto pending=std::make_unique<SceneFrame>(frame);
    pending->generation=generation;
    pending->copyOutput=false;
    pending->directOutput=0;
    issue(cmd,renderEvent,MenuScene,pending.get());
    pending.release();
    if(jittered)setProjection(cmd,originalProjection.data());
}
FSR_EXPORT void FsrExecute(Object cmd) {
    if(cmd && menuCamera && uiCommands<2 && !failed.load(std::memory_order_relaxed)){
        try {menuCommand(cmd);} catch(const std::exception& error){disable(error.what());}
    }
    // A submit also closes the camera scope when a renderer skips its final blit.
    if(supersample())supersampleExecuted(cmd);
    if(camera && (!cmd || cmd==command))restore();
    static bool retired=false;
    if(!cmd && failed.load(std::memory_order_acquire) && !retired){
        // The last submitted buffer may contain draws using the shared image.
        // Retire it on the render thread after those draws, including fallback.
        retired=true;
        try {
            static const auto issue=icall<void(*)(decltype(&releasePass),int)>("UnityEngine.GL::GLIssuePluginEvent");
            externalOutput.retire();
            issue(releasePass,0);
        }catch(const std::exception& error){status("Could not retire FSR output: %s",error.what());}
    }
}
}

#ifndef _WIN32
namespace fsr31 {
extern "C" __attribute__((visibility("default"))) const LinuxUpscaler *BindLinuxUpscaler(void *assembly) {
    assemblyHandle=assembly;
    static const LinuxUpscaler api{
        FsrBeforeCull,
        [](void *cmd,int id,const void *target)->const void * { return FsrSetTexture(cmd,id,static_cast<const Target *>(target)); },
        [](void *cmd,const void *target)->const void * { return FsrBlitSource(cmd,static_cast<const Target *>(target)); },
        [](void *cmd,void *block) { FsrFinalViewport(cmd); return FsrDrawProperties(cmd,block); },
        FsrExecute
    };
    status("Linux upscaler loaded: %s",requestedChoice()==Choice::Dlss ? "DLSS" : "FSR 3.1");
    return &api;
}
}
#endif
