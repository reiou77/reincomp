package main

import (
	"fmt"
	"os/exec"
	"strconv"
	"syscall"
	"time"
	"unsafe"
)

// The 64-bit player unpacks four unsigned 16-bit fields per word. Bias
// the two signed values so even a zero-saturation preset is unambiguous.
func (display displaySettings) hdrMessage() (uintptr, uintptr) {
	pack := func(a, b, c, d int) uintptr {
		return uintptr(uint64(a) | uint64(b)<<16 | uint64(c)<<32 | uint64(d)<<48)
	}
	return pack(display.hdrPeak, display.hdrPaper, display.hdrUI, display.hdrColor),
		pack(display.hdrHue+180, display.hdrWarmth+100, display.hdrContrast, display.hdrMidtones)
}

func init() {
	hideHelperWindow = func(cmd *exec.Cmd) { cmd.SysProcAttr = &syscall.SysProcAttr{HideWindow: true} }
	closePlayerWindow = closeUnityWindow
	applyPlayerDisplay = func(pid int, display displaySettings, resize bool) error {
		width, height, err := renderDimensions(display.size)
		if err != nil {
			return err
		}
		w, _ := strconv.Atoi(width)
		h, _ := strconv.Atoi(height)
		var flags uintptr
		switch display.windowMode {
		case "borderless":
			flags |= 1
		case "exclusive":
			flags |= 4
			if display.nativeResolution {
				w, h = 0, 0
			}
		}
		if resize {
			flags |= 2
		}
		send := syscall.NewLazyDLL("user32.dll").NewProc("SendMessageTimeoutW")
		// Bunker can accept a Save while Unity's splash HWND is visible but
		// before the player has installed its display message handler.
		for deadline := time.Now().Add(8 * time.Second); time.Now().Before(deadline); time.Sleep(100 * time.Millisecond) {
			if window := unityWindow(pid); window != 0 {
				var accepted uintptr
				result, _, _ := send.Call(window, 0x8000+0x371, flags, uintptr(uint32(w)<<16|uint32(h)),
					2, 400, uintptr(unsafe.Pointer(&accepted)))
				if result != 0 && accepted == 1 {
					// The player consumes 3D lighting settings on its main thread in
					// both SDR and HDR. Older players ignore this message.
					send.Call(window, 0x8000+0x375, uintptr(display.shadowMap),
						uintptr(display.shadowStrength|display.shadowDetail<<16), 2, 400, uintptr(unsafe.Pointer(&accepted)))
					// The same message carries SDR scene color on displays without HDR.
					levels, colors := display.hdrMessage()
					send.Call(window, 0x8000+0x374, levels, colors,
						2, 400, uintptr(unsafe.Pointer(&accepted)))
					return nil
				}
				if result != 0 && accepted == ^uintptr(0) {
					return fmt.Errorf("Windows could not apply the requested monitor mode")
				}
			}
		}
		return fmt.Errorf("display settings saved for next launch; the running player did not acknowledge the change")
	}
	displayMode = func() (int, int, int) {
		user := syscall.NewLazyDLL("user32.dll")
		caps := syscall.NewLazyDLL("gdi32.dll").NewProc("GetDeviceCaps")
		dc, _, _ := user.NewProc("GetDC").Call(0)
		if dc == 0 {
			return 0, 0, 0
		}
		defer user.NewProc("ReleaseDC").Call(0, dc)
		// DESKTOPHORZRES and DESKTOPVERTRES give physical pixels at any DPI.
		width, _, _ := caps.Call(dc, 118)
		height, _, _ := caps.Call(dc, 117)
		refresh, _, _ := caps.Call(dc, 116)
		return int(width), int(height), int(refresh)
	}
}

func closeUnityWindow(pid int) bool {
	window := unityWindow(pid)
	if window == 0 {
		return false
	}
	ok, _, _ := syscall.NewLazyDLL("user32.dll").NewProc("PostMessageW").Call(window, 0x0010, 0, 0)
	return ok != 0
}

func unityWindow(pid int) uintptr {
	user := syscall.NewLazyDLL("user32.dll")
	class, _ := syscall.UTF16PtrFromString("UnityWndClass")
	find := user.NewProc("FindWindowExW")
	for _, container := range []uintptr{playerParent.Load(), 0} {
		var after uintptr
		for {
			window, _, _ := find.Call(container, after, uintptr(unsafe.Pointer(class)), 0)
			if window == 0 {
				break
			}
			var owner uint32
			user.NewProc("GetWindowThreadProcessId").Call(window, uintptr(unsafe.Pointer(&owner)))
			if int(owner) == pid {
				parent, _, _ := user.NewProc("GetWindow").Call(window, 4) // GW_OWNER
				if container == 0 && parent != 0 {
					after = window
					continue
				}
				return window
			}
			after = window
		}
	}
	return 0
}
