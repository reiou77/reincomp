// Test the actual window back buffer. WGL extension strings alone do not
// predict whether GL_FRAMEBUFFER_SRGB works on Windows llvmpipe.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static bool sample(bool encode, int red, int green, int blue) {
    if (encode)
        glEnable(GL_FRAMEBUFFER_SRGB);
    else
        glDisable(GL_FRAMEBUFFER_SRGB);
    glColor3f(0.50f, 0.18f, 0.04f);
    glBegin(GL_TRIANGLES);
    glVertex2f(-1, -1);
    glVertex2f(3, -1);
    glVertex2f(-1, 3);
    glEnd();

    unsigned char pixel[4] = {};
    glReadPixels(32, 32, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    std::printf("sRGB %s  RGB (%d, %d, %d)\n", encode ? "on" : "off", pixel[0], pixel[1], pixel[2]);
    return glGetError() == GL_NO_ERROR && std::abs(pixel[0] - red) <= 1 &&
           std::abs(pixel[1] - green) <= 1 && std::abs(pixel[2] - blue) <= 1;
}

int main() {
    HWND window = CreateWindowW(L"STATIC", L"llvmpipe sRGB", WS_POPUP,
                                0, 0, 64, 64, nullptr, nullptr, nullptr, nullptr);
    if (!window) return 2;
    HDC dc = GetDC(window);
    PIXELFORMATDESCRIPTOR format = {};
    format.nSize = sizeof(format);
    format.nVersion = 1;
    format.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    format.iPixelType = PFD_TYPE_RGBA;
    format.cColorBits = 32;
    format.cAlphaBits = 8;
    format.cDepthBits = 24;
    format.cStencilBits = 8;
    const int index = ChoosePixelFormat(dc, &format);
    if (!index || !SetPixelFormat(dc, index, &format)) return 2;
    HGLRC context = wglCreateContext(dc);
    if (!context || !wglMakeCurrent(dc, context)) return 2;
    const auto renderer = reinterpret_cast<const char *>(glGetString(GL_RENDERER));
    if (!renderer || !std::strstr(renderer, "llvmpipe")) {
        std::fprintf(stderr, "Expected llvmpipe. Run beside the two Mesa DLLs.\n");
        return 2;
    }
    std::printf("%s, %s, pixel format %d\n", renderer, glGetString(GL_VERSION), index);
    glDisable(GL_DITHER);
    glDrawBuffer(GL_BACK);
    glReadBuffer(GL_BACK);
    glViewport(0, 0, 64, 64);
    const bool scene = sample(true, 188, 118, 56);
    const bool overlay = sample(false, 128, 46, 10);
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(context);
    ReleaseDC(window, dc);
    DestroyWindow(window);
    return scene && overlay ? 0 : 1;
}
