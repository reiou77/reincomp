#pragma once
// GPU scene capture and highlight mapping shared by the desktop presenters.
// Called on the player's GL thread. The platform owns the output texture and
// must release it before the GL context is destroyed.
#include "hdr-profile.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace hdr {
namespace {
void log(const char *, ...);
void checkGL(const char *operation) {
    if (auto error = glGetError())
        throw std::runtime_error(std::string(operation)+" GL error "+std::to_string(error));
}
template<class T> T proc(const char *name) {
#ifdef _WIN32
    auto address = reinterpret_cast<uintptr_t>(wglGetProcAddress(name));
#else
    auto address = reinterpret_cast<uintptr_t>(glXGetProcAddress(reinterpret_cast<const GLubyte *>(name)));
#endif
    if (address <= 3 || address == UINTPTR_MAX)
        throw std::runtime_error(std::string("driver lacks ")+name);
    return reinterpret_cast<T>(address);
}

// The post-processing draw leaves both its input and graded output in
// floating point. Preserve the grade, plus the original intensity in alpha,
// before Unity returns either texture to its temporary pool.
constexpr const char *packLighting = R"(#version 450
layout(local_size_x=8, local_size_y=8) in;
layout(binding=0, rgba16f) uniform readonly image2D light;
layout(binding=1, rgba16f) uniform readonly image2D graded;
layout(binding=2, rgba16f) uniform writeonly image2D saved;
void main() {
    ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    if (any(greaterThanEqual(p,imageSize(saved)))) return;
    vec3 rgb = imageLoad(graded,p).rgb;
    vec3 source = imageLoad(light,p).rgb;
    float intensity = max(max(source.r,source.g),source.b);
    vec4 v = vec4(rgb,intensity);
    if (any(isnan(v)) || any(isinf(v))) v = vec4(0.);
    imageStore(saved,p,clamp(v,0.,65504.));
})";

// Measure bright coverage in the camera image, independently of HUD, text,
// letterboxing and fades. A single workgroup reduces a 64x64 sample grid.
// Only the highlight shoulder adapts. No exposure history crosses a cut.
constexpr const char *measureScene = R"(#version 450
layout(local_size_x=16, local_size_y=16) in;
layout(binding=0, rgba8) uniform readonly image2D scene;
layout(binding=1, r32f) uniform writeonly image2D coverage;
shared float partial[256];
void main() {
    ivec2 size = imageSize(scene);
    float sum = 0.;
    for (int y=0; y<64; y+=16) for (int x=0; x<64; x+=16) {
        ivec2 p = (2*(ivec2(gl_LocalInvocationID.xy)+ivec2(x,y))+1)*size/128;
        vec3 rgb = imageLoad(scene,p).rgb;
        float channel = max(max(rgb.r,rgb.g),rgb.b);
        float key = mix(dot(rgb,vec3(.2126,.7152,.0722)),channel,.25);
        // A saturated flash can fill the screen with only one channel.
        // Count it at roughly half the weight of an equally large white.
        sum += smoothstep(.78,.99,max(key,.88*channel));
    }
    uint i = gl_LocalInvocationIndex;
    partial[i] = sum;
    for (uint n=128u; n>0u; n>>=1u) {
        barrier();
        if (i<n) partial[i] += partial[i+n];
    }
    if (i==0u) imageStore(coverage,ivec2(0),vec4(partial[0]/4096.));
})";

// Both backbuffer snapshots contain encoded sRGB. A change after the camera
// pass indicates an overlay. scRGB 1.0 represents 80 nits.
constexpr const char *shader = R"(#version 450
layout(local_size_x=8, local_size_y=8) in;
layout(binding=0, rgba8) uniform readonly image2D scene;
layout(binding=1, rgba8) uniform readonly image2D frame;
layout(binding=2, rgba16f) uniform writeonly image2D outputHDR;
layout(binding=3, rgba16f) uniform readonly image2D lighting;
layout(binding=4, r32f) uniform readonly image2D coverage;
layout(location=0) uniform vec3 nits;
layout(location=1) uniform bool camera;
layout(location=2) uniform bool nativeLight;
layout(location=3) uniform int colorPercent;
layout(location=4) uniform vec3 wheel; // cosine, sine, red/blue offset
layout(location=6) uniform bool pq;
layout(location=5) uniform vec3 tone;  // contrast, midtone scale, adjustment enabled
float largest(vec3 v) { return max(max(v.r,v.g),v.b); }
const vec3 weights = vec3(.2126,.7152,.0722);
// Rotate the blue and red color differences at constant Rec.709 luminance.
// The green difference follows from the same weights. Warmth can tint
// neutrals, while the hue rotation alone cannot.
vec3 sceneGrade(vec3 rgb) {
    float y = clamp(dot(rgb,weights),0.,nits.x);
    if (y <= 0.) return vec3(0.);
    vec2 uv = (rgb.br-y)/vec2(1.8556,1.5748);
    uv = wheel.x*uv + wheel.y*vec2(-uv.y,uv.x);
    vec3 delta;
    delta.br = uv*vec2(1.8556,1.5748) + wheel.z*y*vec2(-1.,1.);
    delta.g = -dot(delta.rb,weights.rb)/weights.g;
    // A monotone contrast curve pivots around middle grey. Keep black,
    // paper white and the highlight roll-off fixed at every setting.
    if (y < nits.y && (tone.x!=1. || tone.y!=1.)) {
        float v = y/nits.y;
        float light = pow(v,tone.x)*tone.y;
        float target = nits.y*light/(light+pow(1.-v,tone.x));
        delta *= target/y;
        y = target;
    }
    // Scale the whole chroma vector back to the display gamut. Clipping
    // channels individually would change hue and flatten saturated lights.
    float gain = 1.;
    float hi = largest(delta), lo = largest(-delta);
    if (hi > nits.x-y) gain = (nits.x-y)/hi;
    if (lo > y) gain = min(gain,y/lo);
    return clamp(y+delta*gain,0.,nits.x);
}
// Apply saturation after the other adjustments. Back off smoothly as
// any channel approaches black or the display peak.
vec3 sceneChroma(vec3 rgb) {
    if (tone.z!=0.) rgb = sceneGrade(rgb);
    if (colorPercent==100) return rgb;
    float y = dot(rgb,weights);
    float boost = float(colorPercent-100)*.01;
    if (boost>0.) {
        float hi = largest(rgb), lo = -largest(-rgb);
        float room = min(lo/max(y-lo,.001),max(0.,nits.x-hi)/max(hi-y,.001));
        boost *= room/(room+boost);
    }
    return clamp(rgb+(rgb-y)*boost,0.,nits.x);
}
vec3 mapLight(vec4 light, vec3 linear, float headroom) {
    float peak = largest(light.rgb);
    if (headroom <= 0.) return linear*nits.y;
    // Respect the authored grade in shadows. Compressed scenes retain their
    // original lighting signal even when their brightest sky is below 1.0.
    float guide = max(0.,light.a-max(1.,peak));
    // The authored scene can exceed 700 at a portal. Bound the influence
    // of ungraded light, then roll the result off with unit slope at white.
    float energy = max(0.,peak-1.) + .40*guide/(1.+.04*guide)*smoothstep(.42,.95,peak);
    float extra = headroom*(1.-inversesqrt(1.+2.*energy/headroom));
    // Retain full-resolution detail, restoring channel ratios lost to SDR
    // clipping only where the grade itself exceeds 1.
    vec3 base = linear * max(light.rgb,vec3(1.))/max(peak,1.);
    return nits.y*(base + extra*base/max(largest(base),.001));
}
vec4 lightSample(ivec2 p, vec3 linear, float headroom) {
    vec4 light = imageLoad(lighting,p);
    float error = largest(abs(min(light.rgb,1.)-linear));
    float weight = 1./(1.+100.*error*error);
    float match = 1.-smoothstep(.025,.16,error);
    return weight*vec4(mix(linear*nits.y,mapLight(light,linear,headroom),match),1.);
}
vec3 sceneColor(ivec2 p, ivec2 size, vec3 linear, float headroom) {
    ivec2 source = imageSize(lighting);
    if (all(equal(source,size))) {
        vec4 light = imageLoad(lighting,p);
        // Keep FP16 gradients where the two views agree to within sRGB
        // rounding. A tighter tolerance in shadows protects black fades.
        vec3 grade = min(light.rgb,1.);
        vec3 delta = abs(grade-linear);
        float rounding = largest(delta/(sqrt(linear)+.04));
        vec3 base = mix(grade,linear,smoothstep(.005,.009,rounding));
        float match = 1.-smoothstep(.02,.10,largest(delta));
        return mix(linear*nits.y,mapLight(light,base,headroom),match);
    }
    if (largest(linear)<.26) return linear*nits.y;
    // Reconstruct the highlight at output resolution after DLSS or FSR.
    // Weight each tap by its agreement with the final image. Roll off
    // individual taps before interpolation so very hot points cannot bleed.
    vec2 pos = clamp((vec2(p)+.5)*vec2(source)/vec2(size)-.5,vec2(0.),vec2(source-1));
    ivec2 a = ivec2(pos), b = min(a+1,source-1);
    vec2 f = fract(pos);
    vec4 sum = mix(mix(lightSample(a,linear,headroom),lightSample(ivec2(b.x,a.y),linear,headroom),f.x),
                   mix(lightSample(ivec2(a.x,b.y),linear,headroom),lightSample(b,linear,headroom),f.x),f.y);
    return sum.rgb/sum.a;
}
// SDR has no signal distinguishing a glint from a white wall. Keep bright
// surfaces at paper white and reserve boost for isolated points of light.
float highlight(ivec2 p, ivec2 size, vec3 rgb, vec3 linear) {
    float bright = smoothstep(.55,1.,dot(linear,weights));
    if (bright == 0.) return 0.;
    int r = max(1, min(size.x,size.y)/100);
    vec3 sum = vec3(0.);
    for (int y=-1; y<=1; ++y) for (int x=-1; x<=1; ++x) {
        if (x==0 && y==0) continue;
        ivec2 q = clamp(p+r*ivec2(x,y),ivec2(0),size-1);
        sum += imageLoad(scene,q).rgb;
    }
    float contrast = dot(rgb-sum*.125,weights);
    return bright * smoothstep(.48,.90,contrast);
}
void main() {
    ivec2 p = ivec2(gl_GlobalInvocationID.xy), size = imageSize(frame);
    if (any(greaterThanEqual(p,size))) return;
    vec3 rgb = imageLoad(frame,p).rgb;
    vec3 linear = mix(pow((rgb+.055)/1.055,vec3(2.4)), rgb/12.92, lessThanEqual(rgb,vec3(.04045)));
    float change = camera ? largest(abs(rgb-imageLoad(scene,p).rgb)) : 1.;
    float overlay = smoothstep(0., 8./255., change);
    vec3 color = linear*nits.z;
    if (overlay < 1.) {
        // Sparse lights can use the whole peak. Limit large bright areas
        // relative to paper white, even on very high peak displays.
        float area = max(0.,imageLoad(coverage,ivec2(0)).r-.05);
        float range = (nits.x-nits.y)/nits.y;
        float headroom = range/(1.+10.*range*area*area);
        vec3 mapped;
        if (nativeLight) {
            mapped = sceneColor(p,size,linear,headroom);
        } else {
            mapped = linear * nits.y * (1.+headroom*highlight(p,size,rgb,linear));
        }
        color = mix(sceneChroma(mapped),color,overlay);
    }
    if (pq) {
        // Linear Rec.709 nits to BT.2020 followed by ST 2084. GLSL
        // matrices are column-major. Do not feed sRGB values to the EOTF.
        vec3 wide = mat3(.627404,.069097,.016391,
                         .329283,.919540,.088013,
                         .043313,.011363,.895596)*color;
        vec3 l = pow(clamp(wide/10000.,0.,1.),vec3(2610./16384.));
        color = pow((3424./4096.+(2413./128.)*l)/(1.+(2392./128.)*l),vec3(2523./32.));
    } else {
        color /= 80.;
    }
    imageStore(outputHDR,ivec2(p.x,size.y-1-p.y),vec4(color,1.));
})";

struct GL {
    PFNGLCREATETEXTURESPROC textures = proc<decltype(textures)>("glCreateTextures");
    PFNGLTEXTURESTORAGE2DPROC storage = proc<decltype(storage)>("glTextureStorage2D");
    PFNGLCOPYTEXTURESUBIMAGE2DPROC copy = proc<decltype(copy)>("glCopyTextureSubImage2D");
    PFNGLBINDFRAMEBUFFERPROC bind = proc<decltype(bind)>("glBindFramebuffer");
    PFNGLGETNAMEDFRAMEBUFFERATTACHMENTPARAMETERIVPROC attachment =
        proc<decltype(attachment)>("glGetNamedFramebufferAttachmentParameteriv");
    PFNGLGETTEXTURELEVELPARAMETERIVPROC level = proc<decltype(level)>("glGetTextureLevelParameteriv");
    PFNGLGETTEXTUREPARAMETERIVPROC parameter = proc<decltype(parameter)>("glGetTextureParameteriv");
    PFNGLCREATESHADERPROGRAMVPROC compile = proc<decltype(compile)>("glCreateShaderProgramv");
    PFNGLGETPROGRAMIVPROC info = proc<decltype(info)>("glGetProgramiv");
    PFNGLGETPROGRAMINFOLOGPROC diagnostics = proc<decltype(diagnostics)>("glGetProgramInfoLog");
    PFNGLDELETEPROGRAMPROC destroy = proc<decltype(destroy)>("glDeleteProgram");
    PFNGLUSEPROGRAMPROC use = proc<decltype(use)>("glUseProgram");
    PFNGLGETUNIFORMLOCATIONPROC location = proc<decltype(location)>("glGetUniformLocation");
    PFNGLGETNUNIFORMIVPROC uniform = proc<decltype(uniform)>("glGetnUniformiv");
    PFNGLUNIFORM3FPROC levels = proc<decltype(levels)>("glUniform3f");
    PFNGLUNIFORM1IPROC flag = proc<decltype(flag)>("glUniform1i");
    PFNGLGETINTEGERI_VPROC integer = proc<decltype(integer)>("glGetIntegeri_v");
    PFNGLBINDIMAGETEXTUREPROC image = proc<decltype(image)>("glBindImageTexture");
    PFNGLDISPATCHCOMPUTEPROC dispatch = proc<decltype(dispatch)>("glDispatchCompute");
    PFNGLMEMORYBARRIERPROC barrier = proc<decltype(barrier)>("glMemoryBarrier");

    GLuint link(const char *source) {
        auto program = compile(GL_COMPUTE_SHADER,1,&source);
        GLint linked{};
        info(program,GL_LINK_STATUS,&linked);
        if (!linked) {
            char reason[1024]{};
            diagnostics(program,sizeof(reason),nullptr,reason);
            destroy(program);
            throw std::runtime_error(std::string("HDR shader: ")+reason);
        }
        return program;
    }
};

// Unity shares this context with both compute passes. Restore image bindings,
// including the format and layer of any previously bound array textures.
struct Compute {
    GL &gl;
    GLint previous{}, saved[5][6]{};
    int count;
    Compute(GL &gl, GLuint program, int count) : gl(gl), count(count) {
        glGetIntegerv(GL_CURRENT_PROGRAM,&previous);
        gl.use(program);
        constexpr GLenum binding[] = {GL_IMAGE_BINDING_NAME, GL_IMAGE_BINDING_LEVEL, GL_IMAGE_BINDING_LAYERED,
                                      GL_IMAGE_BINDING_LAYER, GL_IMAGE_BINDING_ACCESS, GL_IMAGE_BINDING_FORMAT};
        for (int i=0; i<count; ++i)
            for (int j=0; j<6; ++j) gl.integer(binding[j], i, &saved[i][j]);
    }
    void run(int width,int height) {
        gl.dispatch((width+7)/8,(height+7)/8,1);
        gl.barrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_UPDATE_BARRIER_BIT);
    }
    ~Compute() {
        for (int i=0; i<count; ++i) {
            auto &b = saved[i];
            gl.image(i,b[0],b[1],b[2],b[3],b[4],b[5]);
        }
        gl.use(previous);
    }
};

struct Converter {
    GL gl;
#ifdef _WIN32
    HGLRC context = wglGetCurrentContext();
    bool current() const { return context==wglGetCurrentContext(); }
#else
    GLXContext context = glXGetCurrentContext();
    bool current() const { return context==glXGetCurrentContext(); }
#endif
    GLuint program{}, pack{}, measure{}, inputs[2]{}, result{}, lighting{}, coverage{};
    int width{}, height{}, lightWidth{}, lightHeight{};
    bool pq{}, captured{}, haveLight{}, lightDisabled{};
    Levels levels{};
    float hueCos=1.f, hueSin=0.f, midtoneScale=1.f;

    void startMapping() {
        program = gl.link(shader);
        measure = gl.link(measureScene);
        gl.textures(GL_TEXTURE_2D,1,&coverage);
        gl.storage(coverage,1,GL_R32F,1,1);
        checkGL("HDR program");
    }
    void allocateInputs(int w, int h) {
        width=w;
        height=h;
        gl.textures(GL_TEXTURE_2D,2,inputs);
        for (auto id : inputs) gl.storage(id,1,GL_RGBA8,w,h);
    }
    void releaseTextures() {
        if (current()) {
            glDeleteTextures(1,&result);
            glDeleteTextures(2,inputs);
            glDeleteTextures(1,&lighting);
        }
        inputs[0]=inputs[1]=result=lighting=0;
        width=height=lightWidth=lightHeight=0;
        captured=haveLight=false;
    }
    ~Converter() {
        releaseTextures();
        if (current()) {
            if (program) gl.destroy(program);
            if (pack) gl.destroy(pack);
            if (measure) gl.destroy(measure);
            glDeleteTextures(1,&coverage);
        }
    }
    void configure(Levels requested, float peak=0) {
        levels = requested;
        const float angle = levels.hue * (3.14159265f/180.f);
        hueCos = std::cos(angle);
        hueSin = std::abs(levels.hue)==180 ? 0.f : std::sin(angle);
        midtoneScale = std::pow(.18f/.82f,1.f-levels.contrast*.01f) *
                       std::exp2((levels.midtones-100)/50.f);
        if (peak >= 80 && peak < levels.peak) {
            levels.peak = int(peak);
            levels.paper = std::min(levels.peak, levels.paper);
            levels.ui = std::min(levels.peak, levels.ui);
        }
    }
    void logColors() const {
        log("Scene color: saturation %d%%, hue %d, warmth %d, contrast %d%%, midtones %d%%",
            levels.color,levels.hue,levels.warmth,levels.contrast,levels.midtones);
    }
    void snapshot(GLuint texture) {
        GLint read{}, buffer{};
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
        gl.bind(GL_READ_FRAMEBUFFER, 0);
        glGetIntegerv(GL_READ_BUFFER, &buffer);
        glReadBuffer(GL_BACK);
        gl.copy(texture, 0, 0, 0, 0, 0, width, height);
        glReadBuffer(buffer);
        gl.bind(GL_READ_FRAMEBUFFER, read);
        checkGL("capture backbuffer");
    }

    bool floatTexture(GLuint name, GLint &w, GLint &h) {
        if (!name) return false;
        GLint target{}, format{};
        gl.parameter(name,GL_TEXTURE_TARGET,&target);
        if (target != GL_TEXTURE_2D) return false;
        gl.level(name,0,GL_TEXTURE_INTERNAL_FORMAT,&format);
        if (format != GL_RGBA16F) return false;
        gl.level(name,0,GL_TEXTURE_WIDTH,&w);
        gl.level(name,0,GL_TEXTURE_HEIGHT,&h);
        return w>0 && h>0;
    }

    void captureLighting() {
        haveLight = false;
        // The first command buffer with this name may just copy a texture.
        // Identify the grading pass and ask its current shader for the scene
        // sampler. Chromatic aberration in battle moves _MainTex from 1 to 2.
        GLint current{}, unit=-1;
        glGetIntegerv(GL_CURRENT_PROGRAM,&current);
        if (!current || gl.location(current,"_AutoExposureTex")<0) return;
        GLint mainTex = gl.location(current,"_MainTex");
        if (mainTex<0) return;
        gl.uniform(current,mainTex,sizeof(unit),&unit);
        if (unit<0) return;
        // Reject unrelated cameras and render target layouts.
        GLint fb{}, type{}, graded{}, source{}, w{}, h{}, sw{}, sh{};
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&fb);
        if (!fb) return;
        gl.attachment(fb,GL_COLOR_ATTACHMENT0,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE,&type);
        if (type!=GL_TEXTURE) return;
        gl.attachment(fb,GL_COLOR_ATTACHMENT0,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME,&graded);
        gl.integer(GL_TEXTURE_BINDING_2D,unit,&source);
        if (source==graded || !floatTexture(graded,w,h) || !floatTexture(source,sw,sh) ||
            w!=sw || h!=sh || w>width || h>height || w*4<width || h*4<height ||
            std::abs(w*height-h*width)>2*(width+height)) return;
        if (!pack) pack = gl.link(packLighting);
        if (w!=lightWidth || h!=lightHeight) {
            glDeleteTextures(1,&lighting);
            gl.textures(GL_TEXTURE_2D,1,&lighting);
            gl.storage(lighting,1,GL_RGBA16F,w,h);
            lightWidth=w;
            lightHeight=h;
            log("HDR scene: FP16 lighting and grade %dx%d",w,h);
        }
        {
            Compute pass(gl,pack,3);
            gl.image(0,source,0,GL_FALSE,0,GL_READ_ONLY,GL_RGBA16F);
            gl.image(1,graded,0,GL_FALSE,0,GL_READ_ONLY,GL_RGBA16F);
            gl.image(2,lighting,0,GL_FALSE,0,GL_WRITE_ONLY,GL_RGBA16F);
            pass.run(w,h);
        }
        checkGL("capture scene lighting");
        haveLight = true;
    }

    void mapScene() {
        if (captured) {
            Compute pass(gl,measure,2);
            gl.image(0,inputs[0],0,GL_FALSE,0,GL_READ_ONLY,GL_RGBA8);
            gl.image(1,coverage,0,GL_FALSE,0,GL_WRITE_ONLY,GL_R32F);
            pass.run(1,1);
        }
        {
            Compute pass(gl,program,captured ? 5 : 3);
            gl.levels(0,levels.peak,levels.paper,levels.ui);
            gl.flag(1,captured);
            gl.flag(2,haveLight && captured);
            gl.flag(3,levels.color);
            gl.flag(6,pq);
            gl.levels(4,hueCos,hueSin,levels.warmth*.003f);
            const bool grade = levels.hue || levels.warmth || levels.contrast!=100 || levels.midtones!=100;
            gl.levels(5,levels.contrast*.01f,midtoneScale,grade ? 1.f : 0.f);
            gl.image(0,inputs[0],0,GL_FALSE,0,GL_READ_ONLY,GL_RGBA8);
            gl.image(1,inputs[1],0,GL_FALSE,0,GL_READ_ONLY,GL_RGBA8);
            gl.image(2,result,0,GL_FALSE,0,GL_WRITE_ONLY,GL_RGBA16F);
            if (captured && haveLight) gl.image(3,lighting,0,GL_FALSE,0,GL_READ_ONLY,GL_RGBA16F);
            if (captured) gl.image(4,coverage,0,GL_FALSE,0,GL_READ_ONLY,GL_R32F);
            pass.run(width,height);
        }
        captured = haveLight = false;
    }
};
} // namespace
} // namespace hdr
