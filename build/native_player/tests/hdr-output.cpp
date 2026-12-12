// Run the player's actual shader and D3D11 interop in a hidden OpenGL window.
// On a headless runner, still check the settings and SDR display detection.
#include "../hdr-output.cpp"
#include <array>
#include <cassert>
#include <cmath>
#include <vector>

using Pixel = std::array<float,4>;
static float nits(uint16_t half) {
    assert(half < 0x7c00); // finite and nonnegative
    return half < 1024 ? std::ldexp(80.f*half,-24)
                       : std::ldexp(80.f*(1.f+float(half&1023)/1024.f),int(half>>10)-15);
}

// Stand in for LWRP's color attachment and the input to its grading pass.
// Use the same binding checks, render events and FP16 packing as gameplay.
static void record(hdr::Output &out, int w, int h, const std::vector<Pixel> &source,
                   const std::vector<Pixel> &grade, int unit=1) {
    auto bind = hdr::proc<PFNGLBINDTEXTUREUNITPROC>("glBindTextureUnit");
    auto upload = hdr::proc<PFNGLTEXTURESUBIMAGE2DPROC>("glTextureSubImage2D");
    auto create = hdr::proc<PFNGLCREATEFRAMEBUFFERSPROC>("glCreateFramebuffers");
    auto attach = hdr::proc<PFNGLNAMEDFRAMEBUFFERTEXTUREPROC>("glNamedFramebufferTexture");
    auto destroy = hdr::proc<PFNGLDELETEFRAMEBUFFERSPROC>("glDeleteFramebuffers");
    GLuint images[2]{}, fb{};
    out.gl.textures(GL_TEXTURE_2D,2,images);
    for(int i=0;i<2;++i) {
        out.gl.storage(images[i],1,GL_RGBA16F,w,h);
        upload(images[i],0,0,0,w,h,GL_RGBA,GL_FLOAT,(i ? grade : source).data());
    }
    create(1,&fb);
    attach(fb,GL_COLOR_ATTACHMENT0,images[1],0);
    out.gl.bind(GL_DRAW_FRAMEBUFFER,fb);
    bind(unit,images[0]);
    hdr::afterPostProcess(0);
    assert(!out.haveLight && !out.lightDisabled); // no grading shader
    const char *fragment = R"(#version 450
        uniform sampler2D _MainTex;
        uniform sampler2D _AutoExposureTex;
        out vec4 color;
        void main() {
            color=texelFetch(_MainTex,ivec2(gl_FragCoord.xy),0)*texelFetch(_AutoExposureTex,ivec2(0),0);
        })";
    auto program=out.gl.compile(GL_FRAGMENT_SHADER,1,&fragment);
    out.gl.use(program);
    out.gl.flag(out.gl.location(program,"_MainTex"),unit);
    hdr::checkGL("test lighting inputs");
    hdr::afterPostProcess(0);
    assert(out.haveLight && !out.lightDisabled);
    GLint restored{};
    glGetIntegerv(GL_CURRENT_PROGRAM,&restored);
    assert(GLuint(restored)==program);
    out.gl.use(0);
    out.gl.destroy(program);
    bind(unit,0);
    out.gl.bind(GL_DRAW_FRAMEBUFFER,0);
    destroy(1,&fb);
    glDeleteTextures(2,images);
}

int main() {
    hdr::Levels values{};
    assert(!values.read(nullptr));
    assert(!values.read("1000,203,160junk"));
    assert(!values.read("1000,0,160"));
    assert(!values.read("4001,203,160"));
    assert(!values.read("400,80,401"));
    assert(!values.read("900,260,210,-1"));
    assert(!values.read("900,260,210,201"));
    assert(!values.read("900,260,210,125,30,20"));
    assert(!values.read("900,260,210,125,-181,0,100,100"));
    assert(!values.read("900,260,210,125,0,101,100,100"));
    assert(!values.read("900,260,210,125,0,0,151,100"));
    assert(!values.read("900,260,210,125,0,0,100,49"));
    assert(!values.read("900,260,210,125,0,0,100,100,"));
    assert(values.read("900,260,210,0,-180,-100,50,150"));
    assert(values.color==0 && values.hue==-180 && values.warmth==-100 &&
           values.contrast==50 && values.midtones==150);
    assert(!values.read("900,260,210,125x"));
    assert(values.read("900,260,210,125") && values.color==125);
    assert(values.hue==0 && values.warmth==0 && values.contrast==100 && values.midtones==100);
    assert(values.read("4000,400,80"));
    assert(values.read("400,160,140") && values.color==100);
    auto &screen = hdr::screen;
    assert(!screen.find(nullptr));
    auto window = CreateWindowW(L"STATIC",L"HDR test",WS_POPUP,0,0,57,39,nullptr,nullptr,nullptr,nullptr);
    if (!window || !screen.find(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST))) {
        std::puts("No active HDR monitor. Skipping hardware test.");
        return 0;
    }
    auto dc = GetDC(window);
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    assert(SetPixelFormat(dc, ChoosePixelFormat(dc, &pfd), &pfd));
    auto context = wglCreateContext(dc);
    assert(wglMakeCurrent(dc, context));
    if (!wglGetProcAddress("wglDXOpenDeviceNV")) {
        std::puts("GPU does not support OpenGL/D3D11 interop. Skipping hardware test.");
        return 0;
    }
    {
        hdr::window = window;
        hdr::active = std::make_unique<hdr::Output>();
        auto &out = *hdr::active;
        out.start(window, screen, values);
        out.resize(screen, 64, 64);
        out.resize(screen, 57, 39); // partial compute groups on both axes
        glClearColor(0,0,0,1);
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_SCISSOR_TEST);
        glScissor(0,30,10,9);
        glClearColor(1,1,1,1);
        glClear(GL_COLOR_BUFFER_BIT);
        glScissor(20,36,1,1); // isolated glint
        glClear(GL_COLOR_BUFFER_BIT);
        glScissor(4,30,4,9); // near white on the same surface
        glClearColor(.98f,.98f,.98f,1);
        glClear(GL_COLOR_BUFFER_BIT);
        out.snapshot(out.inputs[0]);
        out.captured = true;
        glScissor(50,0,7,8);
        glClearColor(1,1,1,1);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);
        out.present();
        // Read back the GPU texture after interop. The first D3D row
        // contains the scene patch, the last contains the white UI patch.
        D3D11_TEXTURE2D_DESC desc{};
        out.shared->GetDesc(&desc);
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        hdr::ComPtr<ID3D11Texture2D> staging;
        hdr::check(out.device->CreateTexture2D(&desc, nullptr, &staging), "test readback");
        auto verify = [&](bool camera) {
            out.commands->CopyResource(staging.Get(), out.shared.Get());
            D3D11_MAPPED_SUBRESOURCE pixels{};
            hdr::check(out.commands->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &pixels), "map test frame");
            auto first = static_cast<const uint16_t *>(pixels.pData);
            auto third = first + pixels.RowPitch/2*2;
            auto last = first + pixels.RowPitch/2*38;
            // scRGB half floats for 140, 160 and 400 nits.
            constexpr uint16_t ui=0x3f00, paper=0x4000, peak=0x4500;
            assert(first[4*30] == 0 && last[4*56] == ui);
            assert(first[0] == (camera ? paper : ui));
            assert(first[4*5] < first[0] && first[4*5] > 0);
            assert(third[4*20] == (camera ? peak : ui));
            out.commands->Unmap(staging.Get(), 0);
        };
        verify(true);
        hdr::toggle();
        hdr::render(hdr::Stage::Present);
        assert(!out.attached && !out.captured);
        hdr::toggle();
        hdr::render(hdr::Stage::Present); // menu or missing camera, no stale scene highlights
        assert(out.attached);
        verify(false);

        constexpr int w=57,h=39;
        using Byte = std::array<uint8_t,4>;
        std::vector<Byte> scene(w*h), frame(w*h);
        auto read = [&] {
            auto upload = hdr::proc<PFNGLTEXTURESUBIMAGE2DPROC>("glTextureSubImage2D");
            upload(out.inputs[0],0,0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,scene.data());
            upload(out.inputs[1],0,0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,frame.data());
            out.captured=true;
            out.convert();
            assert(!out.captured && !out.haveLight);
            out.commands->CopyResource(staging.Get(),out.shared.Get());
            D3D11_MAPPED_SUBRESOURCE pixels{};
            hdr::check(out.commands->Map(staging.Get(),0,D3D11_MAP_READ,0,&pixels),"map lighting");
            auto row = reinterpret_cast<const uint16_t *>(
                static_cast<const char *>(pixels.pData)+(h-1)*pixels.RowPitch);
            std::array<Pixel,w> result{};
            for(int x=0;x<w;++x)
                for(int c=0;c<3;++c)result[x][c]=nits(row[4*x+c]);
            out.commands->Unmap(staging.Get(),0);
            return result;
        };
        std::vector<Pixel> source(w*h), grade(w*h);
        // Different radiances all clip to the same SDR white. Native light
        // must resolve them in order while preserving the diffuse endpoint.
        const float ramp[]={1.f,1.1f,1.5f,2.f,4.f,12.f,60.f,800.f};
        for(int x=0;x<8;++x){
            float v=ramp[x];
            source[x]=grade[x]={v,v,v,1};
            scene[x]={255,255,255,255};
        }
        grade[8]=grade[9]={.8f,.8f,.8f,1};
        source[8]=grade[8]; source[9]={3,3,3,1};
        scene[8]=scene[9]={231,231,231,255};
        // Two shadow values rounded to the same 8-bit pixel.
        grade[10]=source[10]={.0201f,.0201f,.0201f,1};
        grade[11]=source[11]={.0204f,.0204f,.0204f,1};
        scene[10]=scene[11]={39,39,39,255};
        source[12]=grade[12]={4,2,1,1};
        scene[12]={255,255,255,255};
        source[13]=grade[13]={100,100,100,1}; // stale camera behind a black frame
        frame=scene;
        frame[14]={255,255,255,255}; // white UI covering black
        record(out,w,h,source,grade);
        auto row=read();
        assert(row[0][0]==160 && row[7][0]<400);
        for(int x=1;x<8;++x)assert(row[x][0]>row[x-1][0]);
        assert(std::abs(row[8][0]-128)<.2f && row[9][0]>row[8][0]);
        assert(row[10][0]<row[11][0] && std::abs(row[11][0]-3.264f)<.01f);
        assert(row[12][0]>160 && row[12][0]==2*row[12][1] && row[12][0]==4*row[12][2]);
        assert(row[13][0]==0 && row[14][0]==140);
        // Battle effects can move the scene sampler. The same scene must
        // produce the same output across a shader variant change.
        record(out,w,h,source,grade,2);
        assert(read()==row);

        // Chroma adjustment leaves neutral highlights and UI alone. The
        // hue and luminance of the colored light should remain stable.
        assert(!hdr::updateLevels({400,160,140,201}));
        assert(hdr::updateLevels({400,160,140,125}));
        hdr::render(hdr::Stage::Menu);
        assert(out.levels.color==125);
        record(out,w,h,source,grade);
        auto richer=read();
        auto luma=[](const Pixel& v){return .2126f*v[0]+.7152f*v[1]+.0722f*v[2];};
        assert(richer[0]==row[0] && richer[7]==row[7] && richer[14]==row[14]);
        assert(richer[12][0]>row[12][0] && richer[12][2]<row[12][2]);
        assert(std::abs(luma(richer[12])-luma(row[12]))<.2f && richer[12][0]<=400);
        assert(std::abs((richer[12][0]-richer[12][1])-2*(richer[12][1]-richer[12][2]))<.6f);

        auto adjust=[&](hdr::Levels levels){
            assert(hdr::updateLevels(levels));
            hdr::render(hdr::Stage::Menu);
            record(out,w,h,source,grade);
            auto pixels=read();
            assert(pixels[13]==row[13] && pixels[14]==row[14]);
            for(const auto &pixel:pixels)
                for(float c:pixel)assert(std::isfinite(c) && c>=0 && c<=400);
            return pixels;
        };
        auto mono=adjust({400,160,140,0});
        assert(mono[12][0]==mono[12][1] && mono[12][1]==mono[12][2]);
        assert(std::abs(luma(mono[12])-luma(row[12]))<.2f);
        auto rotated=adjust({400,160,140,100,120});
        assert(rotated[0]==row[0] && rotated[12][1]>rotated[12][0]);
        assert(std::abs(luma(rotated[12])-luma(row[12]))<.2f);
        assert(adjust({400,160,140,100,-180})==adjust({400,160,140,100,180}));
        auto warm=adjust({400,160,140,100,0,75});
        auto cool=adjust({400,160,140,100,0,-75});
        assert(warm[0][0]>warm[0][2] && cool[0][2]>cool[0][0]);
        assert(std::abs(luma(warm[0])-luma(row[0]))<.2f);
        auto contrast=adjust({400,160,140,100,0,0,125});
        assert(contrast[10][0]<row[10][0] && contrast[8][0]>row[8][0] && contrast[0]==row[0]);
        auto lift=adjust({400,160,140,100,0,0,100,125});
        assert(lift[10][0]>row[10][0] && lift[8][0]>row[8][0] && lift[0]==row[0]);
        for(int angle=-180;angle<=180;angle+=30){
            auto tint=adjust({400,160,140,100,angle,100});
            assert(std::abs(luma(tint[12])-luma(row[12]))<.2f);
            for(int sign : {-1,1}){
                auto maximum=adjust({400,160,140,200,angle,sign*100,100+sign*50,100-sign*50});
                for(int i=1;i<8;++i)assert(luma(maximum[i])>luma(maximum[i-1]));
            }
        }
        assert(adjust({400,160,140})==row);

        // Applying calibration is atomic and leaves the original capture
        // path available on the next frame.
        assert(!hdr::updateLevels({400,0,140}));
        assert(hdr::updateLevels({400,180,120}));
        hdr::render(hdr::Stage::Menu);
        assert(out.levels.paper==180 && out.levels.ui==120);
        scene.assign(w*h,{255,255,255,255});
        frame=scene;
        source.assign(w*h,{800,800,800,1});
        record(out,w,h,source,source);
        row=read();
        assert(row[0][0]>=180 && row[0][0]<205); // full-screen flash
        // A saturated flash must also be limited on a high peak display.
        // The green channel alone can carry most of a white flash's energy.
        assert(hdr::updateLevels({1450,180,120}));
        hdr::render(hdr::Stage::Menu);
        scene.assign(w*h,{0,255,0,255});
        frame=scene;
        source.assign(w*h,{0,800,0,1});
        record(out,w,h,source,source,2);
        row=read();
        assert(row[0][0]==0 && row[0][1]>=180 && row[0][1]<280 && row[0][2]==0);
        assert(hdr::updateLevels({400,180,120}));
        hdr::render(hdr::Stage::Menu);
        // Internal resolution can be smaller than the window. A bright
        // neighbor must not bleed into the dark side of an upscaled edge.
        scene.assign(w*h,{0,0,0,255});
        scene[0]={255,255,255,255};
        scene[1]={170,170,170,255};
        frame=scene;
        source.assign(38*26,{0,0,0,1});
        source[0]={8,8,8,1};
        record(out,38,26,source,source);
        row=read();
        assert(row[0][0]>180 && row[0][0]<=400);
        assert(std::abs(row[1][0]-72.36f)<.1f && row[2][0]==0);
    }
    hdr::shutdown();
    wglMakeCurrent(nullptr,nullptr);
    wglDeleteContext(context);
    ReleaseDC(window,dc);
    DestroyWindow(window);
    std::puts("HDR GPU readback passed.");
}
