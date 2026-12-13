// Display's Supersampling on Linux: the 3D scene drawn at one and a half or two times the window and shrunk
// to it. The game has no anti-aliasing of its own; each window pixel then averages several drawn ones.
//
// As on Windows (native_player/fsr31-camera.cpp, which has the history): LWRP is told to draw the scene at
// that scale of the window (its own render scale, held for the scene camera only), and its final blit shrinks
// the larger picture. The post-processing stack works at the camera's own size: it shrinks the larger scene
// to that size and draws its finished picture with the camera's pixel rectangle as the viewport, into the
// colour texture the render scale made larger. The picture fills a corner of it, over the scene as it was.
// That picture is the supersampled one, so when the stack's command buffer runs, two blits are added after
// its own draws: the corner to a texture of the window's size, and that over the whole colour texture, read
// without blending. The interface is then drawn at the larger size and the final blit shrinks both.
//
// The percent comes from the launcher's display file (display_settings.cpp) and a change applies at once.
// The calls below are wrapped where Unity registers its internal calls (engine_bridge.cpp).
#include "bridge.h"
#include "supersample_rules.h"
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>

using P = void *;
using Callback = std::function<void(State &)>;
extern "C" {
P il2cpp_resolve_icall(const char *);
const char16_t *il2cpp_string_chars(P);
int32_t il2cpp_string_length(P);
P il2cpp_string_new_utf16(const char16_t *,int32_t);
P il2cpp_object_get_class(P);
P il2cpp_class_get_field_from_name(P,const char *);
size_t il2cpp_field_get_offset(P);
uint32_t il2cpp_gchandle_new(P,bool);
void il2cpp_gchandle_free(uint32_t);
}

namespace {
using namespace linux_supersample;
std::atomic<int> wanted{0};
bool broken=false;
// A call the engine lacks, or a pipeline that is not the game's, ends supersampling for this run.
struct Missing { const char *what; };
template<class F> F engine(const char *name) {
    auto call=reinterpret_cast<F>(il2cpp_resolve_icall(name));
    if (!call) throw Missing{name};
    return call;
}
std::u16string text(P value) {
    if (!value) return {};
    const int n=il2cpp_string_length(value);
    return n>0 && n<256 ? std::u16string(il2cpp_string_chars(value),size_t(n)) : std::u16string();
}
int property(std::u16string_view name) {
    static const auto id=engine<int(*)(P)>("UnityEngine.Shader::PropertyToID");
    return id(il2cpp_string_new_utf16(name.data(),int32_t(name.size())));
}
std::u16string bufferName(P cmd) {
    static const auto name=engine<P(*)(P)>("UnityEngine.Rendering.CommandBuffer::get_name");
    return text(name(cmd));
}
// Unity 2019.4's RenderTargetIdentifier and RenderTextureDescriptor.
struct Target {
    int type=2, name=-1, instance=0;
    void *buffer=nullptr;
    int mip=0,face=-1,slice=0;
};
static_assert(sizeof(Target)==40);
struct Descriptor {
    int width,height,samples=1,volume=1,mips=1,format,stencil=0,depthBits=0;
    int dimension=2,shadow=0,vr=0,flags=32,memoryless=0;
};
static_assert(sizeof(Descriptor)==0x34);

P camera=nullptr, finalCommand=nullptr, asset=nullptr;
int active=0, width=0, height=0;       // this camera's percent and pixel size
float originalScale=1;
bool modified=false;
Target colour{};                       // the camera's colour texture, as the final blit names it
bool colourKnown=false;
Stack stack;
struct Picture { P texture=nullptr; uint32_t handle=0; Target target{}; int width=0,height=0; } picture;

void restore() {
    if (modified) {
        std::memcpy(static_cast<char *>(asset)+0x48,&originalScale,sizeof(float));
        modified=false;
    }
    camera=nullptr; finalCommand=nullptr;
}
void fail(const char *what) {
    restore();
    if (!broken) std::fprintf(stderr,"Supersampling switched off: %s\n",what);
    broken=true;
}

// Before a camera culls: the scene camera that fills the window gets the larger render scale.
void prepare(P cam) {
    restore();
    const int now=percent(wanted.load(std::memory_order_relaxed));
    if (!now || broken || !cam) return;
    static const auto activeScene=engine<void(*)(int *)>("UnityEngine.SceneManagement.SceneManager::GetActiveScene_Injected");
    static const auto sceneName=engine<P(*)(int)>("UnityEngine.SceneManagement.Scene::GetNameInternal");
    // Mama's room and the out-of-game tabs share the "default" scene. Their text and banners are
    // drawn by the perspective scene camera: they stay at the window's size.
    static int lastScene=0;
    static bool known=false, menu=false;
    int scene=0;
    activeScene(&scene);
    if (!known || scene!=lastScene) { known=true; lastScene=scene; menu=text(sceneName(scene))==u"default"; }
    if (menu) return;
    static const auto target=engine<P(*)(P)>("UnityEngine.Camera::get_targetTexture");
    static const auto ortho=engine<uint8_t(*)(P)>("UnityEngine.Camera::get_orthographic");
    static const auto stereo=engine<uint8_t(*)(P)>("UnityEngine.Camera::get_stereoEnabled");
    static const auto kind=engine<int(*)(P)>("UnityEngine.Camera::get_cameraType");
    if (target(cam) || ortho(cam) || stereo(cam) || kind(cam)!=1) return;
    static const auto pipeline=engine<P(*)()>("UnityEngine.Rendering.GraphicsSettings::get_INTERNAL_currentRenderPipeline");
    P current=pipeline();
    if (!current) return;
    static P verified=nullptr;
    if (il2cpp_object_get_class(current)!=verified) {
        P type=il2cpp_object_get_class(current), scale=il2cpp_class_get_field_from_name(type,"m_RenderScale");
        if (!scale || il2cpp_field_get_offset(scale)!=0x48) throw Missing{"the active pipeline's render scale"};
        verified=type;
    }
    static const auto pixelWidth=engine<int(*)(P)>("UnityEngine.Camera::get_pixelWidth");
    static const auto pixelHeight=engine<int(*)(P)>("UnityEngine.Camera::get_pixelHeight");
    static const auto screenWidth=engine<int(*)()>("UnityEngine.Screen::get_width");
    static const auto screenHeight=engine<int(*)()>("UnityEngine.Screen::get_height");
    const int w=pixelWidth(cam), h=pixelHeight(cam);
    if (w<=0 || h<=0 || w!=screenWidth() || h!=screenHeight()) return;
    static const auto rect=engine<void(*)(P,float *)>("UnityEngine.Camera::get_rect_Injected");
    float whole[4]{};
    rect(cam,whole);
    if (std::abs(whole[0])>1.e-5f || std::abs(whole[1])>1.e-5f || std::abs(whole[2]-1.f)>1.e-5f || std::abs(whole[3]-1.f)>1.e-5f) return;
    // The scale is read after culling and holds for this camera only (restore puts it back).
    camera=cam; asset=current; active=now; width=w; height=h;
    stack=Stack{};
    std::memcpy(&originalScale,static_cast<char *>(asset)+0x48,sizeof(float));
    const float scale=now/100.f;
    std::memcpy(static_cast<char *>(asset)+0x48,&scale,sizeof(float));
    modified=true;
    static int told=0;
    if (told!=now) { std::fprintf(stderr,"Supersampling: scene drawn at %d%% of %dx%d\n",now,w,h); told=now; }
}

// A texture of the window's size for the stack's picture, read without blending.
void preparePicture(int w,int h) {
    if (picture.texture && picture.width==w && picture.height==h) return;
    static const auto create=engine<P(*)(const Descriptor *)>("UnityEngine.RenderTexture::GetTemporary_Internal_Injected");
    static const auto release=engine<void(*)(P)>("UnityEngine.RenderTexture::ReleaseTemporary");
    static const auto idOffset=engine<int(*)()>("UnityEngine.Object::GetOffsetOfInstanceIDInCPlusPlusObject")();
    static const auto realize=engine<uint8_t(*)(P)>("UnityEngine.RenderTexture::Create");
    static const auto isCreated=engine<uint8_t(*)(P)>("UnityEngine.RenderTexture::IsCreated");
    static const auto setFilter=engine<void(*)(P,int)>("UnityEngine.Texture::set_filterMode");
    if (picture.texture) { release(picture.texture); il2cpp_gchandle_free(picture.handle); picture=Picture{}; }
    Descriptor d{};
    d.width=w; d.height=h;
    d.format=48; // GraphicsFormat.R16G16B16A16_SFloat
    P texture=create(&d);
    if (!texture) throw Missing{"a texture for the stack's picture"};
    picture.texture=texture;
    picture.handle=il2cpp_gchandle_new(texture,false);
    void *object=nullptr;
    std::memcpy(&object,static_cast<char *>(texture)+2*sizeof(void *),sizeof(object));
    if (!object || idOffset<=0 || idOffset>256) throw Missing{"the texture's identity"};
    picture.target=Target{};
    picture.target.type=-2;
    std::memcpy(&picture.target.instance,static_cast<char *>(object)+idOffset,sizeof(int));
    if (!isCreated(texture) && !realize(texture)) throw Missing{"the texture for the stack's picture"};
    setFilter(texture,0); // FilterMode.Point
    picture.width=w; picture.height=h;
}

// The final blit names the camera's colour texture as its source.
void globalTexture(P cmd,int id,const Target *target) {
    if (!camera || !target) return;
    static const int blit=property(u"_BlitTex");
    if (id!=blit || !finalBlit(bufferName(cmd))) return;
    colour=*target; colourKnown=true; finalCommand=cmd;
}
// Before a command buffer runs (cmd null: the frame was submitted).
void executed(P cmd) {
    const bool ran=stack.executed(cmd);
    if (ran && camera && colourKnown) {
        struct Vec2 { float x,y; };
        static const auto blit=engine<void(*)(P,const Target *,const Target *,P,int,const Vec2 *,const Vec2 *,int,int)>(
            "UnityEngine.Rendering.CommandBuffer::Blit_Identifier_Injected");
        // Twice: each pixel of the picture becomes four equal ones, which the final blit averages back to
        // that pixel. One and a half: every other pixel takes a quarter of its neighbour.
        preparePicture(width,height);
        const Vec2 part{corner(width,active),corner(height,active)}, whole{1,1}, origin{0,0};
        blit(cmd,&colour,&picture.target,nullptr,-1,&part,&origin,0,0);
        blit(cmd,&picture.target,&colour,nullptr,-1,&whole,&origin,0,0);
    }
    // A submit also closes the camera's scope when a renderer skips its final blit.
    if (camera && (!cmd || cmd==finalCommand)) restore();
}
template<class Work> void guarded(Work work) {
    if (broken) return;
    try { work(); } catch (const Missing &missing) { fail(missing.what); }
}
}

void setLinuxSupersample(int value) { wanted.store(percent(value),std::memory_order_relaxed); }

// Wraps the five engine calls the work hangs on; every other call is returned as it came.
Callback wrapLinuxSupersample(const char *name,Callback call) {
    if (!call) return call;
    if (!std::strcmp(name,"UnityEngine.Camera::GetCullingParameters_Internal"))
        return [call=std::move(call)](State &s) {
            guarded([&] { prepare(reinterpret_cast<P>(s.gpr.x0.qword)); });
            call(s);
        };
    if (!std::strcmp(name,"UnityEngine.Rendering.CommandBuffer::SetGlobalTexture_Impl"))
        return [call=std::move(call)](State &s) {
            if (camera) guarded([&] { globalTexture(reinterpret_cast<P>(s.gpr.x0.qword),int(s.gpr.x1.dword),reinterpret_cast<const Target *>(s.gpr.x2.qword)); });
            call(s);
        };
    if (!std::strcmp(name,"UnityEngine.Rendering.CommandBuffer::Internal_DrawMesh_Injected"))
        return [call=std::move(call)](State &s) {
            if (camera) guarded([&] { P cmd=reinterpret_cast<P>(s.gpr.x0.qword); stack.draw(cmd,[cmd] { return bufferName(cmd); }); });
            call(s);
        };
    if (!std::strcmp(name,"UnityEngine.Rendering.ScriptableRenderContext::ExecuteCommandBuffer_Internal_Injected"))
        return [call=std::move(call)](State &s) {
            if (camera) guarded([&] { executed(reinterpret_cast<P>(s.gpr.x1.qword)); });
            call(s);
        };
    if (!std::strcmp(name,"UnityEngine.Rendering.ScriptableRenderContext::Submit_Internal_Injected"))
        return [call=std::move(call)](State &s) {
            call(s);
            if (camera) guarded([] { executed(nullptr); });
        };
    return call;
}
