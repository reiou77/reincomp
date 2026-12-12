// Exercise the actual GL compute shader on any GL 4.5 display. Present only
// when Vulkan advertises a matching HDR surface, including on X11 or Proton.
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#else
#include <GL/glx.h>
#endif
#include "../hdr-vulkan.h"
#include <cassert>
#include <cstdarg>

namespace hdr {
namespace {
void log(const char *message, ...) {
    va_list args;
    va_start(args,message);
    std::vprintf(message,args);
    va_end(args);
    std::puts("");
}
}
}

static int pqCode(double nits) {
    double y=std::pow(nits/10000.,2610./16384.);
    return int(std::round(1023.*std::pow((3424./4096.+(2413./128.)*y)/(1.+(2392./128.)*y),2523./32.)));
}

static void draw(hdr::Converter &out) {
    glClearColor(0,0,0,1);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_SCISSOR_TEST);
    glScissor(0,29,10,10);
    glClearColor(1,1,1,1);
    glClear(GL_COLOR_BUFFER_BIT);
    glScissor(24,30,1,1);
    glClear(GL_COLOR_BUFFER_BIT);
    glScissor(32,22,6,6);
    glClearColor(1,0,0,1);
    glClear(GL_COLOR_BUFFER_BIT);
    out.snapshot(out.inputs[0]);
    out.captured=true;
    glScissor(50,0,7,8);
    glClearColor(1,1,1,1);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
}

static void checkPixels(const uint32_t *pixels,bool bgra) {
    auto check=[&](int x,int y,double red,double green,double blue){
        uint32_t pixel=pixels[y*57+x];
        int a=pixel&1023,b=(pixel>>10)&1023,c=(pixel>>20)&1023;
        if (bgra) std::swap(a,c);
        assert((pixel>>30)==3);
        assert(std::abs(a-pqCode(red))<=2);
        assert(std::abs(b-pqCode(green))<=2);
        assert(std::abs(c-pqCode(blue))<=2);
    };
    check(0,0,260,260,260);
    check(24,8,900,900,900);
    check(35,14,.627404*260,.069097*260,.016391*260);
    check(53,36,210,210,210);
    check(15,15,0,0,0);
}

int main() {
    VkSurfaceFormatKHR sdr{VK_FORMAT_A2B10G10R10_UNORM_PACK32,VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    VkSurfaceFormatKHR pq{sdr.format,VK_COLOR_SPACE_HDR10_ST2084_EXT};
    VkSurfaceFormatKHR linear{VK_FORMAT_R16G16B16A16_SFLOAT,VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT};
    assert(hdr::hdrFormat({sdr}).format==VK_FORMAT_UNDEFINED);
    assert(hdr::hdrFormat({{sdr.format,linear.colorSpace}}).format==VK_FORMAT_UNDEFINED);
    assert(hdr::hdrFormat({sdr,linear}).format==linear.format);
    assert(hdr::hdrFormat({sdr,linear,pq}).colorSpace==pq.colorSpace);
#ifdef _WIN32
    auto window=CreateWindowW(L"STATIC",L"HDR test",WS_POPUP,0,0,57,39,nullptr,nullptr,nullptr,nullptr);
    auto child=hdr::Layer::child(window);
    auto dc=GetDC(window);
    PIXELFORMATDESCRIPTOR desc{};
    desc.nSize=sizeof(desc);
    desc.nVersion=1;
    desc.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER;
    desc.iPixelType=PFD_TYPE_RGBA;
    desc.cColorBits=32;
    assert(SetPixelFormat(dc,ChoosePixelFormat(dc,&desc),&desc));
    auto context=wglCreateContext(dc);
    assert(wglMakeCurrent(dc,context));
    if (!wglGetProcAddress("glCreateTextures")) {
        std::puts("Skipping hardware test on legacy OpenGL.");
        return 0;
    }
#else
    Display *display=XOpenDisplay(nullptr);
    if (!display) { std::puts("No X11 display. Skipping graphics test."); return 0; }
    int attributes[]={GLX_RGBA,GLX_RED_SIZE,8,GLX_GREEN_SIZE,8,GLX_BLUE_SIZE,8,GLX_DOUBLEBUFFER,None};
    auto visual=glXChooseVisual(display,DefaultScreen(display),attributes);
    assert(visual);
    auto root=RootWindow(display,visual->screen);
    XSetWindowAttributes attr{};
    attr.colormap=XCreateColormap(display,root,visual->visual,AllocNone);
    auto window=XCreateWindow(display,root,0,0,57,39,0,visual->depth,InputOutput,visual->visual,CWColormap,&attr);
    auto child=window;
    XMapWindow(display,window);
    XSync(display,False);
    auto context=glXCreateContext(display,visual,nullptr,True);
    assert(context && glXMakeCurrent(display,window,context));
#endif
#ifndef _WIN32
    // Exercise X11 teardown even on CI where the GPU has no HDR surface.
    // Unity can retire its window first, taking the visible child with it.
    {
        auto parent=XCreateSimpleWindow(display,root,0,0,57,39,0,0,0);
        XMapWindow(display,parent);
        XSync(display,False);
        hdr::VulkanOutput overlay;
        overlay.layer.create(parent,57,39);
        overlay.layer.show(true);
        XSync(overlay.layer.display,False);
        overlay.shown=true;
        hdr::presenting=true;
        XDestroyWindow(display,parent);
        XSync(display,False);
    }
    assert(!hdr::presenting);
#endif
    hdr::Levels levels{900,260,210};
    {
        hdr::VulkanOutput out;
        out.startMapping();
        out.configure(levels);
        out.allocateInputs(57,39);
        out.gl.textures(GL_TEXTURE_2D,1,&out.result);
        out.gl.storage(out.result,1,GL_RGBA16F,57,39);
        out.pq=true;
        draw(out);
        out.snapshot(out.inputs[1]);
        out.mapScene();
        std::vector<uint32_t> pixels(57*39);
        out.pixels=pixels.data();
        out.bytes=GLsizei(pixels.size()*4);
        glPixelStorei(GL_PACK_ROW_LENGTH,71);
        for (auto format:{VK_FORMAT_A2B10G10R10_UNORM_PACK32,VK_FORMAT_A2R10G10B10_UNORM_PACK32}) {
            out.format.format=format;
            out.readImage();
            checkPixels(pixels.data(),format==VK_FORMAT_A2R10G10B10_UNORM_PACK32);
        }
        out.pixels=nullptr;
        GLint row=0;
        glGetIntegerv(GL_PACK_ROW_LENGTH,&row);
        assert(row==71);
        glPixelStorei(GL_PACK_ROW_LENGTH,0);
        std::puts("HDR10 PQ pixels, Rec.2020 red, paper white, peak, UI and GL state passed.");
    }
    {
        hdr::VulkanOutput out;
        try { out.start(child,57,39,levels); }
        catch (const std::exception &e) {
            if (out.device) throw;
            assert(!hdr::presenting);
            std::printf("SDR fallback: %s\n",e.what());
            return 0;
        }
        for (int i=0;i<10;++i) {
            if (i==3) out.showSDR();
            if (i==5) {
#ifdef _WIN32
                MoveWindow(child,0,0,43,21,FALSE);
#endif
                out.resize(43,21);
#ifdef _WIN32
                MoveWindow(child,0,0,57,39,FALSE);
#endif
                out.resize(57,39);
            }
            draw(out);
            out.present();
            assert(hdr::presenting);
            if (out.pq) checkPixels(static_cast<const uint32_t *>(out.pixels),
                                   out.format.format==VK_FORMAT_A2R10G10B10_UNORM_PACK32);
        }
        out.showSDR();
        assert(!hdr::presenting);
        std::puts("Vulkan HDR presentation, resize and resume passed.");
    }
#ifdef _WIN32
    wglMakeCurrent(nullptr,nullptr);
    wglDeleteContext(context);
    ReleaseDC(window,dc);
    DestroyWindow(window);
#else
    glXMakeCurrent(display,None,nullptr);
    glXDestroyContext(display,context);
    XDestroyWindow(display,window);
    XFree(visual);
    XCloseDisplay(display);
#endif
}
