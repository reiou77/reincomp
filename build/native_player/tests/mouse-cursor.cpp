// g++ -std=c++17 -O2 mouse-cursor.cpp -lgdi32 -o mouse-cursor.exe
#include <windows.h>
// Model Unity replacing the client cursor without touching the desktop.
static HCURSOR current;
static HCURSOR readPointer() { return current; }
static void changePointer(HCURSOR cursor) { current=cursor; }
#define GetCursor readPointer
#define SetCursor changePointer
#include "../mouse-cursor.h"
#undef SetCursor
#undef GetCursor
#include <cassert>
#include <cstdio>
#include <vector>

int main() {
    std::string pixels;
    for (int i=0;i<POINTER_SIDE*POINTER_SIDE;++i) pixels+="ff800080";
    DesktopPointer image{};
    assert(!pointer_parse(&image,("themed,32,6,5,"+pixels).c_str()));
    assert(!pointer_parse(&image,"custom,32,0,0,1234"));
    assert(!pointer_parse(&image,("custom,32,96,0,"+pixels).c_str()));
    assert(!pointer_parse(&image,("custom,32,0,0,"+std::string(pixels.size(),'0')).c_str()));
    assert(!pointer_parse(&image,("custom,32,0,0,"+pixels.substr(1)+"x").c_str()));
    assert(pointer_parse(&image,("custom,48,12,24,"+pixels).c_str()));
    for (unsigned dpi:{96,144,192}) {
        HCURSOR cursor=mouse_cursor::create(image,dpi);
        ICONINFO icon{};
        assert(cursor && GetIconInfo(cursor,&icon) && !icon.fIcon);
        int side=MulDiv(48,dpi,96);
        assert(icon.xHotspot==unsigned(side/8) && icon.yHotspot==unsigned(side/4));
        BITMAP bitmap{};
        assert(GetObject(icon.hbmColor,sizeof(bitmap),&bitmap));
        assert(bitmap.bmWidth==side && bitmap.bmHeight==side);
        std::vector<uint32_t> bits(side*side);
        assert(GetBitmapBits(icon.hbmColor,int(bits.size()*4),bits.data()));
        assert(bits.front()==0x80804000 && bits.back()==bits.front());
        DeleteObject(icon.hbmColor);
        DeleteObject(icon.hbmMask);
        assert(DestroyCursor(cursor));
    }
    // Exercise the same file lookup and cache the window uses. No actual
    // cursor is installed on the test machine.
    wchar_t folder[MAX_PATH]{}, path[MAX_PATH]{};
    assert(GetTempPathW(MAX_PATH,folder) && GetTempFileNameW(folder,L"cur",0,path));
    assert(!_wputenv_s(L"REINCOMP_CONTROLLER_CONF",path));
    auto *file=_wfopen(path,L"wb");
    assert(file);
    fprintf(file,"ring_fade=hidden\npointer=custom,48,12,24,%s\n",pixels.c_str());
    assert(!fclose(file));
    mouse_cursor::Pointer pointer;
    const HWND window=GetDesktopWindow();
    const HCURSOR arrow=LoadCursor(nullptr,IDC_ARROW), active=pointer.get(window);
    assert(active && active!=arrow && pointer.get(window)==active);
    current=arrow;
    pointer.afterMove(window,MAKELPARAM(-1,10));
    assert(current==arrow);
    pointer.afterMove(window,MAKELPARAM(10,10));
    assert(current==active);
    assert(DeleteFileW(path));
    Sleep(510);
    assert(pointer.get(window)==arrow && current==arrow);
    puts("Windows cursor pixels, DPI, hotspot, cache and system restore passed");
}
