#pragma once
#include <windows.h>
#include <dinput.h>
#include <xinput.h>
#include <algorithm>
#include <atomic>
#include "dualsense-touchpad.h"
#include "desktop-pad.h"

namespace desktop_gamepad {
// Sony's Windows HID mapping uses X/Y and Z/Rz for the two sticks.
// Cross and Circle are HID buttons 2 and 3. The hat is in hundredths of a degree.
inline XINPUT_GAMEPAD playStationState(const DIJOYSTATE &input){
    auto axis=[](LONG value,bool invert){
        value=std::clamp<LONG>(value,0,65535);
        return static_cast<SHORT>(invert?32767-value:value-32768);
    };
    XINPUT_GAMEPAD state{};
    state.sThumbLX=axis(input.lX,false);state.sThumbLY=axis(input.lY,true);
    state.sThumbRX=axis(input.lZ,false);state.sThumbRY=axis(input.lRz,true);
    if(input.rgbButtons[0]&0x80)state.wButtons|=XINPUT_GAMEPAD_X; // Square
    if(input.rgbButtons[1]&0x80)state.wButtons|=XINPUT_GAMEPAD_A;
    if(input.rgbButtons[2]&0x80)state.wButtons|=XINPUT_GAMEPAD_B;
    if(input.rgbButtons[3]&0x80)state.wButtons|=XINPUT_GAMEPAD_Y; // Triangle
    if(input.rgbButtons[9]&0x80)state.wButtons|=XINPUT_GAMEPAD_BACK; // Options opens Bunker like Xbox View
    if(input.rgbButtons[10]&0x80)state.wButtons|=XINPUT_GAMEPAD_LEFT_THUMB;
    if(input.rgbButtons[4]&0x80)state.wButtons|=XINPUT_GAMEPAD_LEFT_SHOULDER;
    if(input.rgbButtons[5]&0x80)state.wButtons|=XINPUT_GAMEPAD_RIGHT_SHOULDER;
    if(input.rgbButtons[6]&0x80)state.bLeftTrigger=255;
    if(input.rgbButtons[7]&0x80)state.bRightTrigger=255;
    if(input.rgbButtons[8]&0x80)state.wButtons|=XINPUT_GAMEPAD_START; // Create or Share is the menu button; Options is the Bunker's
    if(input.rgbButtons[11]&0x80)state.wButtons|=XINPUT_GAMEPAD_RIGHT_THUMB;
    if(input.rgdwPOV[0]<36000)state.wButtons|=hatDirection(((input.rgdwPOV[0]+2250)/4500)%8);
    return state;
}

static IDirectInput8W *api;
static bool padInUse(const XINPUT_GAMEPAD &pad){
    const auto away=[](SHORT x,SHORT y,int zone){return std::abs(int(x))>zone || std::abs(int(y))>zone;};
    return pad.wButtons || pad.bLeftTrigger>XINPUT_GAMEPAD_TRIGGER_THRESHOLD || pad.bRightTrigger>XINPUT_GAMEPAD_TRIGGER_THRESHOLD ||
           away(pad.sThumbLX,pad.sThumbLY,XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) || away(pad.sThumbRX,pad.sThumbRY,XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
}
struct Sample {
    XINPUT_GAMEPAD pad{};
    POINT swipe{};
    bool click=false, connected=false;
};

// Track activity separately for each source. Switch on a new gesture,
// never combine the buttons of one controller with another's axes.
template<int Count> struct Selector {
    int active=-1;
    Sample previous[Count]{};
    int choose(const Sample (&samples)[Count]){
        int best=-1,score=-1;
        for(int i=0;i<Count;++i){
            const auto &s=samples[i];
            const auto &last=previous[i];
            if(s.connected){
                bool moved=s.swipe.x || s.swipe.y;
                bool used=padInUse(s.pad) || s.click || moved;
                bool pressed=(s.pad.wButtons & ~last.pad.wButtons) || (s.click && !last.click);
                bool fresh=pressed || moved || (used && !padInUse(last.pad) && !last.click);
                int rank=(fresh?4:used?2:0)+(i==active);
                if(rank>score){score=rank;best=i;}
            }
            previous[i]=s;
        }
        return active=best;
    }
};

// Stable addresses for each outstanding overlapped HID read.
struct PlayStation {
    IDirectInputDevice8W *device=nullptr;
    DualSenseTouchpad touchpad;
    void close(){
        touchpad.close();
        if(device){device->Unacquire();device->Release();device=nullptr;}
    }
};
static PlayStation controllers[XUSER_MAX_COUNT];
static int count=0;
static Selector<XUSER_MAX_COUNT> sonySelector;
static std::atomic<bool> devicesChanged{true};
static HWND deviceWindow;
static bool background=false;

// The embedded Unity HWND is a child and its top-level launcher belongs
// to another process. DirectInput needs a top-level HWND of its own process.
// This hidden window also receives hotplug broadcasts while Unity is embedded.
static LRESULT CALLBACK deviceEvents(HWND window,UINT message,WPARAM wp,LPARAM lp){
    if(message==WM_DEVICECHANGE)devicesChanged.store(true);
    return DefWindowProcW(window,message,wp,lp);
}
static HWND cooperativeWindow(HWND game){
    if(!(GetWindowLongPtrW(game,GWL_STYLE)&WS_CHILD))return game;
    if(!deviceWindow){
        HINSTANCE instance=GetModuleHandleW(nullptr);
        WNDCLASSW cls{};
        cls.hInstance=instance;
        cls.lpfnWndProc=deviceEvents;
        cls.lpszClassName=L"ReincompGamepadWindow";
        if(!RegisterClassW(&cls) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return nullptr;
        deviceWindow=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,cls.lpszClassName,
            L"",WS_POPUP,0,0,0,0,nullptr,nullptr,instance,nullptr);
    }
    return deviceWindow;
}

static void closeDevices(){
    while(count)controllers[--count].close();
    sonySelector={};
}
static void pauseTouchpads(){
    for(int i=0;i<count;++i)controllers[i].touchpad.lastPoll=0;
}
static void setBackground(bool enabled){
    if(background==enabled)return;
    background=enabled;
    // Cooperative level is selected at acquisition. Reopen on a live settings change.
    closeDevices();
    devicesChanged.store(true);
}
static void shutdown(){
    closeDevices();
    if(api){api->Release();api=nullptr;}
    if(deviceWindow){DestroyWindow(deviceWindow);deviceWindow=nullptr;}
    devicesChanged.store(true);
}
static BOOL CALLBACK openController(const DIDEVICEINSTANCEW *info,void *context){
    if(LOWORD(info->guidProduct.Data1)!=0x054c)return DIENUM_CONTINUE;
    switch(HIWORD(info->guidProduct.Data1)){
        case 0x05c4:case 0x09cc:case 0x0ba0: // DualShock 4
        case 0x0ce6:case 0x0df2:             // DualSense and DualSense Edge
            break;
        default:return DIENUM_CONTINUE;
    }
    if(count==XUSER_MAX_COUNT)return DIENUM_STOP;
    auto &slot=controllers[count];
    auto &device=slot.device;
    if(FAILED(api->CreateDevice(info->guidInstance,&device,nullptr)))return DIENUM_CONTINUE;
    // The embedded player's hidden owner cannot acquire a foreground device.
    // The input sampler still gates reads for both kinds of window.
    const DWORD mode=background || context==deviceWindow ? DISCL_BACKGROUND : DISCL_FOREGROUND;
    if(FAILED(device->SetDataFormat(&c_dfDIJoystick)) ||
       FAILED(device->SetCooperativeLevel(static_cast<HWND>(context),mode|DISCL_NONEXCLUSIVE))){
        slot.close();return DIENUM_CONTINUE;
    }
    for(DWORD offset:{DIJOFS_X,DIJOFS_Y,DIJOFS_Z,DIJOFS_RZ}){
        DIPROPRANGE range{{sizeof(DIPROPRANGE),sizeof(DIPROPHEADER),offset,DIPH_BYOFFSET},0,65535};
        if(FAILED(device->SetProperty(DIPROP_RANGE,&range.diph))){slot.close();return DIENUM_CONTINUE;}
    }
    const auto product=HIWORD(info->guidProduct.Data1);
    if(product==0x0ce6 || product==0x0df2)slot.touchpad.open(device);
    return ++count<XUSER_MAX_COUNT?DIENUM_CONTINUE:DIENUM_STOP;
}
static bool pollController(PlayStation &slot,XINPUT_GAMEPAD &state,POINT &swipe,bool &touchpadClick){
    auto device=slot.device;
    if(!device)return false;
    if(slot.touchpad.poll(swipe,state,touchpadClick))return true;
    DIJOYSTATE input{};
    device->Poll();
    auto result=device->GetDeviceState(sizeof(input),&input);
    if(result==DIERR_INPUTLOST || result==DIERR_NOTACQUIRED){
        result=device->Acquire();
        if(result==DIERR_OTHERAPPHASPRIO)return false;
        if(SUCCEEDED(result)){
            device->Poll();
            result=device->GetDeviceState(sizeof(input),&input);
        }
    }
    if(result==DIERR_OTHERAPPHASPRIO)return false;
    if(FAILED(result)){slot.close();devicesChanged.store(true);return false;}
    state=playStationState(input);
    touchpadClick=(input.rgbButtons[13]&0x80)!=0;
    return true;
}
static bool readPlayStation(HWND window,XINPUT_GAMEPAD &state,POINT &swipe,bool &touchpadClick){
    // Enumerate at first use and on hardware changes. Device discovery can
    // take longer than a frame and does not belong in the per-frame poll.
    if(devicesChanged.exchange(false)){
        closeDevices();
        if(!api && FAILED(DirectInput8Create(GetModuleHandleW(nullptr),DIRECTINPUT_VERSION,
            IID_IDirectInput8W,reinterpret_cast<void **>(&api),nullptr)))return false;
        if(auto owner=cooperativeWindow(window))
            api->EnumDevices(DI8DEVCLASS_GAMECTRL,openController,owner,DIEDFL_ATTACHEDONLY);
    }
    Sample samples[XUSER_MAX_COUNT]{};
    for(int i=0;i<count;++i){
        auto &s=samples[i];
        s.connected=pollController(controllers[i],s.pad,s.swipe,s.click);
    }
    int chosen=sonySelector.choose(samples);
    if(chosen<0)return false;
    state=samples[chosen].pad;
    swipe=samples[chosen].swipe;
    touchpadClick=samples[chosen].click;
    return true;
}
}
