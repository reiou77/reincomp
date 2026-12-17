#pragma once
#include "desktop-cursor.h"
#include "window-size.h"
#include <algorithm>
#include <windows.h>
#include <memory>
#include <string>

namespace mouse_cursor {
// Average covered source pixels in premultiplied space. Transparent padding
// must not add a black fringe to a light arrow at small sizes.
inline HCURSOR create(const DesktopPointer &p, unsigned dpi) {
    const int side=MulDiv(p.size,int(dpi),96);
    if (side<1 || side>512) return nullptr;
    BITMAPINFO info{};
    info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=side;
    info.bmiHeader.biHeight=-side;
    info.bmiHeader.biPlanes=1;
    info.bmiHeader.biBitCount=32;
    info.bmiHeader.biCompression=BI_RGB;
    void *bits=nullptr;
    HBITMAP color=CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    if (!color) return nullptr;
    auto *dst=static_cast<uint8_t *>(bits);
    constexpr int unit=POINTER_SIDE, area=unit*unit;
    for (int y=0;y<side;++y) for (int x=0;x<side;++x) {
        const int left=x*unit, top=y*unit;
        int a=0, r=0, g=0, b=0;
        for (int j=top/side;j*side<top+unit;++j) {
            const int dy=(std::min)(top+unit,(j+1)*side)-(std::max)(top,j*side);
            for (int i=left/side;i*side<left+unit;++i) {
                const int dx=(std::min)(left+unit,(i+1)*side)-(std::max)(left,i*side);
                const auto *src=p.rgba+(j*unit+i)*4;
                const int alpha=src[3]*dx*dy;
                a+=alpha;
                r+=alpha*src[0]; g+=alpha*src[1]; b+=alpha*src[2];
            }
        }
        for (int channel:{b,g,r}) *dst++=uint8_t((channel+area*127)/(area*255));
        *dst++=uint8_t((a+area/2)/area);
    }
    HBITMAP mask=CreateBitmap(side,side,1,1,nullptr);
    ICONINFO icon{FALSE,DWORD(p.x*side/unit),DWORD(p.y*side/unit),mask,color};
    HCURSOR result=mask ? CreateIconIndirect(&icon) : nullptr;
    if (mask) DeleteObject(mask);
    DeleteObject(color);
    return result;
}

// Owned exclusively by the Unity window thread. Never replace the shared
// Windows cursor or destroy it when switching back to the system theme.
class Pointer {
    HCURSOR owned=nullptr;
    FILETIME modified{};
    unsigned dpi=0;
    ULONGLONG next=0;
public:
    // Unity can put its own arrow back while processing WM_MOUSEMOVE,
    // after our WM_SETCURSOR. Reuse the handle chosen by the client hit test.
    void afterMove(HWND window,LPARAM position) const {
        if (!owned || GetCursor()==owned) return;
        const POINT point{static_cast<short>(LOWORD(position)),static_cast<short>(HIWORD(position))};
        RECT client{};
        if (GetClientRect(window,&client) && PtInRect(&client,point)) SetCursor(owned);
    }
    void reset(HCURSOR replacement) {
        if (owned) {
            if (GetCursor()==owned) SetCursor(replacement);
            DestroyCursor(owned);
        }
        owned=nullptr;
        next=dpi=0;
    }
    HCURSOR get(HWND window) {
        static const std::wstring path=[] {
            if (const auto *file=_wgetenv(L"REINCOMP_CONTROLLER_CONF")) return std::wstring(file);
            const auto *data=_wgetenv(L"REINCOMP_PLAYER_DATA");
            return data ? std::wstring(data)+L"\\pods\\controller.conf" : std::wstring();
        }();
        const auto now=GetTickCount64();
        const unsigned scale=window_size::dpi(window);
        if (!path.empty() && (now>=next || dpi!=scale)) {
            WIN32_FILE_ATTRIBUTE_DATA info{};
            const bool present=GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&info)!=0;
            bool retry=false;
            if (scale!=dpi || CompareFileTime(&info.ftLastWriteTime,&modified)) {
                HCURSOR fresh=nullptr;
                if (present) {
                    if (auto *file=_wfopen(path.c_str(),L"rb")) {
                        auto image=std::make_unique<DesktopPointer>();
                        if (pointer_read(file,image.get())) fresh=create(*image,scale);
                        fclose(file);
                    } else retry=true;
                }
                if (!retry) {
                    reset(fresh ? fresh : LoadCursor(nullptr,IDC_ARROW));
                    owned=fresh;
                    dpi=scale;
                    modified=info.ftLastWriteTime;
                }
            }
            next=now+500;
        }
        return owned ? owned : LoadCursor(nullptr,IDC_ARROW);
    }
};
}
