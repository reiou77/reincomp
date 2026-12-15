// Linux GLX/Vulkan integration test. Uses an offscreen context, no Unity or game files.
#define GL_GLEXT_PROTOTYPES
#include <GL/glx.h>
#include "../../native_player/fsr31-pass.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace fsr31;

static GLuint texture(int w, int h, GLenum format, const float *value) {
    GLuint id;
    glCreateTextures(GL_TEXTURE_2D, 1, &id);
    glTextureStorage2D(id, 1, format, w, h);
    glClearTexImage(id, 0, format == GL_R32F ? GL_RED : GL_RGBA, GL_FLOAT, value);
    return id;
}

int main(int argc, char **argv) {
    auto *display = XOpenDisplay(nullptr);
    if (!display) return 77;
    int count = 0;
    const int attrs[] = {GLX_DRAWABLE_TYPE, GLX_PBUFFER_BIT, GLX_RENDER_TYPE, GLX_RGBA_BIT, None};
    auto *configs = glXChooseFBConfig(display, DefaultScreen(display), attrs, &count);
    if (!count) return 77;
    const int size[] = {GLX_PBUFFER_WIDTH, 16, GLX_PBUFFER_HEIGHT, 16, None};
    auto surface = glXCreatePbuffer(display, configs[0], size);
    auto context = glXCreateNewContext(display, configs[0], GLX_RGBA_TYPE, nullptr, True);
    if (!context || !glXMakeCurrent(display, surface, context)) return 77;
    std::printf("GL renderer: %s\n", glGetString(GL_RENDERER));
    bool ok = true;
    const bool fallback = argc==2 && !std::strcmp(argv[1], "--expect-fallback");
    if (fallback && std::strstr(reinterpret_cast<const char *>(glGetString(GL_VENDOR)), "NVIDIA")) return 77;
    const bool dlss = std::getenv("REINCOMP_UPSCALER") && !std::strcmp(std::getenv("REINCOMP_UPSCALER"), "dlss");
    SceneFrame frame{};
    frame.camera = 1;
    frame.nearClip = .1f;
    frame.farClip = 100.f;
    frame.verticalFov = 1.f;
    frame.sharpness = .2f;
    for (int i=0; i<16; i+=5) frame.clipFromWorld[i]=frame.worldFromClip[i]=1.f;
    for (unsigned scale : {2u, 1u}) {
        ++frame.generation;
        frame.renderWidth=dlss && !fallback ? 640 : 192;
        frame.renderHeight=dlss && !fallback ? 360 : 108;
        frame.width=frame.renderWidth*scale;
        frame.height=frame.renderHeight*scale;
        const float color[]={.25f,.5f,.75f,1.f}, black[4]{}, depth=.5f;
        frame.sceneColor=texture(frame.renderWidth,frame.renderHeight,GL_RGBA16F,color);
        frame.sceneDepth=texture(frame.renderWidth,frame.renderHeight,GL_R32F,&depth);
        frame.destination=texture(frame.width,frame.height,GL_RGBA16F,black);
        for (int i=0; i<5; ++i) {
            ++frame.index;
            glClearTexImage(frame.destination,0,GL_RGBA,GL_FLOAT,black);
            renderEvent(Composite,new SceneFrame(frame));
            float pixel[4]{};
            glGetTextureSubImage(frame.destination,0,frame.width/2,frame.height/2,0,1,1,1,GL_RGBA,GL_FLOAT,sizeof(pixel),pixel);
            std::printf("Frame %u: %.3f %.3f %.3f\n",frame.index,pixel[0],pixel[1],pixel[2]);
            for(int j=0;j<3;++j) ok &= std::abs(pixel[j]-color[j]) < .07f;
            ok &= glGetError()==GL_NO_ERROR;
            const bool reconstructed = sharedOutput(frame.generation)!=0;
            if (reconstructed==fallback) ok=false;
        }
        const GLuint names[]={frame.sceneColor,frame.sceneDepth,frame.destination};
        glDeleteTextures(3,names);
    }
    releasePass(0);
    glXMakeCurrent(display,None,nullptr);
    glXDestroyContext(display,context);
    glXDestroyPbuffer(display,surface);
    XFree(configs);
    XCloseDisplay(display);
    return ok ? 0 : 1;
}
