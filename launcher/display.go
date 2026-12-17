package main

import (
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
)

// A normal launch in a fresh installation starts in a 1600x900 window.
// Explicit command-line choices override the corresponding saved choice.
type displaySettings struct {
	fps, size, textureSkip                  string
	effectsOff                              int
	idle                                    bool
	windowMode                              string
	nativeResolution                        bool
	nativeSizeUnknown                       bool
	upscaler                                string // "", "fsr31", "fsr4" or "dlss"
	fsrQuality, sharpness                   int
	supersample                             int // percent of the window's size the scene is drawn at (150 or 200), 0 for off
	hdr                                     bool
	hdrPeak, hdrPaper, hdrUI                int
	hdrColor, hdrHue, hdrWarmth             int
	hdrContrast, hdrMidtones                int
	shadowMap, shadowStrength, shadowDetail int
	software                                bool // Mesa's llvmpipe on the CPU (renderer.go)
}

func desktopDisplay(conf, fps, size string, mode func() (int, int, int)) displaySettings {
	settings := make(map[string]string)
	deck := os.Getenv("REINCOMP_DECK")
	if deck == "" {
		deck = os.Getenv("SteamDeck")
	}
	// The display file and explicit command-line overrides still win.
	if deck == "1" {
		settings["fps"], settings["resolution"] = "max", "720"
	}
	for _, line := range strings.Split(conf, "\n") {
		if k, v, ok := strings.Cut(line, "="); ok {
			settings[strings.TrimSpace(k)] = strings.TrimSpace(v)
		}
	}
	windowMode := settings["window_mode"]
	if windowMode != "borderless" && windowMode != "exclusive" {
		windowMode = "windowed"
	}
	nativeResolution := size == "" && settings["resolution"] == "native"
	var width, height, hz int
	if (fps == "" && settings["fps"] == "max") || (size == "" && settings["resolution"] != "" && settings["resolution"] != "default") {
		width, height, hz = mode()
	}
	if fps == "" {
		switch value := settings["fps"]; value {
		case "30", "60", "90", "120", "144", "165":
			fps = value
		case "max":
			if hz > 1 {
				fps = strconv.Itoa(min(hz, 240))
			}
		}
		if fps == "" {
			fps = "144"
			if deck == "1" {
				fps = "60"
			}
		}
	}
	if size == "" {
		size = "1600x900"
		if deck == "1" && settings["resolution"] == "720" {
			size = "1280x720"
		}
		if width > 0 && height > 0 {
			switch value := settings["resolution"]; value {
			case "native":
				size = fmt.Sprintf("%dx%d", width, height)
			case "540", "640", "720", "900", "1080", "1440", "2160":
				edge, _ := strconv.Atoi(value)
				short := min(width, height)
				edge = min(short, edge)
				size = fmt.Sprintf("%dx%d", (width*edge+short/2)/short, (height*edge+short/2)/short)
			}
		}
	}
	var effectsOff int
	for bit, name := range []string{"shadows", "reflections", "bloom"} {
		if settings[name] == "off" {
			effectsOff |= 1 << bit
		}
	}
	integer := func(key string, fallback, minimum, maximum int) int {
		value, err := strconv.Atoi(settings[key])
		if err != nil || value < minimum || value > maximum {
			return fallback
		}
		return value
	}
	// The upscalers run on the GPU through Vulkan, which software rendering avoids.
	software := settings["renderer"] == "software"
	upscaler := map[string]string{"fsr31": "fsr31", "fsr4": "fsr4", "dlss": "dlss"}[settings["upscale"]]
	if software {
		upscaler = ""
	}
	// Supersampling draws the scene larger than the window and shrinks it. An upscaler draws it
	// smaller, and software rendering has no time to spare: either leaves it out.
	supersample := map[string]int{"150": 150, "200": 200}[settings["supersample"]]
	if software || upscaler != "" {
		supersample = 0
	}
	shadowMap := map[string]int{"2048": 2048, "4096": 4096}[settings["shadow_map"]]
	shadowStrength := integer("shadow_strength", 100, 0, 150)
	if effectsOff&1 != 0 {
		// Keep dark detail independent of the switch for cast shadows.
		shadowMap, shadowStrength = 0, 0
	}
	return displaySettings{fps: fps, size: size, textureSkip: map[string]string{"half": "1", "quarter": "2"}[settings["textures"]],
		effectsOff: effectsOff, idle: settings["idle"] == "on", windowMode: windowMode, nativeResolution: nativeResolution,
		nativeSizeUnknown: nativeResolution && (width == 0 || height == 0), upscaler: upscaler,
		fsrQuality: integer("fsr_quality", 1, 0, 4), sharpness: integer("fsr_sharpness", 20, 0, 100), supersample: supersample, software: software,
		shadowMap: shadowMap, shadowStrength: shadowStrength, shadowDetail: integer("shadow_detail", 0, 0, 100),
		hdr: !software && settings["hdr"] == "on", hdrPeak: integer("hdr_peak", 400, 400, 4000),
		hdrPaper: integer("hdr_paper", 160, 80, 400), hdrUI: integer("hdr_ui", 140, 80, 400),
		hdrColor: integer("hdr_color", 100, 0, 200), hdrHue: integer("hdr_hue", 0, -180, 180),
		hdrWarmth: integer("hdr_warmth", 0, -100, 100), hdrContrast: integer("hdr_contrast", 100, 50, 150),
		hdrMidtones: integer("hdr_midtones", 100, 50, 150)}
}

// The launcher and its save commands can also be built on a non-Windows host.
var displayMode = func() (int, int, int) { return 0, 0, 0 }

func previousWindowSize(data string) (string, bool) {
	contents, err := os.ReadFile(filepath.Join(data, "window-size"))
	if err != nil {
		return "", false
	}
	var width, height, maximized int
	if n, err := fmt.Sscan(string(contents), &width, &height, &maximized); err != nil || n != 3 ||
		width < 1 || height < 1 || width > 32767 || height > 32767 || (maximized != 0 && maximized != 1) {
		return "", false
	}
	screenW, screenH, _ := displayMode()
	if screenW > 0 && screenH > 0 {
		width, height = min(width, screenW), min(height, screenH)
	}
	return fmt.Sprintf("%dx%d", width, height), maximized == 1
}

func savedDisplay(data, fps, render string) (displaySettings, error) {
	conf, err := os.ReadFile(filepath.Join(data, "pods", "display.conf"))
	if err != nil && !errors.Is(err, os.ErrNotExist) {
		return displaySettings{}, fmt.Errorf("read Bunker Display: %w", err)
	}
	return desktopDisplay(string(conf), fps, render, displayMode), nil
}

func (display displaySettings) colorProfile() string {
	return fmt.Sprintf("%d,%d,%d,%d,%d,%d,%d,%d", display.hdrPeak, display.hdrPaper, display.hdrUI,
		display.hdrColor, display.hdrHue, display.hdrWarmth, display.hdrContrast, display.hdrMidtones)
}

func (display displaySettings) colorEnvironment() string {
	if display.hdr && !display.software {
		return "REINCOMP_HDR=" + display.colorProfile()
	}
	return "REINCOMP_SCENE_COLOR=" + display.colorProfile()
}

func desktopCommand(game, root, data string, display displaySettings, windowSize string) (*exec.Cmd, error) {
	width, height, err := renderDimensions(windowSize)
	if err != nil {
		return nil, err
	}
	cmd := exec.Command(game, "-force-glcore45", "-screen-width", width, "-screen-height", height, "-screen-fullscreen", "0",
		"-logFile", filepath.Join(data, "player.log"))
	cmd.Env = append(os.Environ(), "REINCOMP_NATIVE_CHECKPOINT=1", "REINCOMP_DESKTOP_BUNDLES=1",
		"REINCOMP_INTERACTIVE_WINDOW=1", "REINCOMP_WINDOW_WIDTH="+width, "REINCOMP_WINDOW_HEIGHT="+height,
		"REINCOMP_INSTALL_ROOT="+root, "REINCOMP_PLAYER_DATA="+data, "REINCOMP_TARGET_FPS="+display.fps)
	if os.Getenv("REINCOMP_BENCHMARK_HIGHEST") != "1" {
		cmd.Env = append(cmd.Env, fmt.Sprintf("REINCOMP_SCENE_SHADOWS=%d,%d,%d",
			display.shadowMap, display.shadowStrength, display.shadowDetail))
		if display.textureSkip != "" {
			cmd.Args = append(cmd.Args, "-texture-mipmap-skip-level", display.textureSkip)
		}
		if display.effectsOff != 0 {
			cmd.Env = append(cmd.Env, "REINCOMP_BUNKER_EFFECTS_OFF="+strconv.Itoa(display.effectsOff))
		}
		if display.idle {
			cmd.Env = append(cmd.Env, "REINCOMP_BUNKER_IDLE=1")
		}
	}
	if display.fps != "game" {
		limit, err := strconv.Atoi(display.fps)
		if err != nil || limit < 1 || limit > 1000 {
			return nil, fmt.Errorf("invalid frame rate %q (use game or 1 to 1000)", display.fps)
		}
		if limit > 120 && limit <= 165 {
			cmd.Env = append(cmd.Env, "REINCOMP_NATIVE_PRESENT_RATE="+display.fps)
		}
	}
	if display.windowMode == "borderless" {
		cmd.Env = append(cmd.Env, "REINCOMP_NATIVE_FULLSCREEN=1")
	}
	if display.windowMode == "exclusive" {
		size := display.size
		if display.nativeResolution {
			size = "native"
		}
		cmd.Env = append(cmd.Env, "REINCOMP_EXCLUSIVE_SIZE="+size)
	}
	if display.software {
		cmd.Env = append(cmd.Env, softwareEnvironment(false)...)
	}
	cmd.Env = append(cmd.Env, display.colorEnvironment())
	if display.upscaler != "" {
		// REINCOMP_FSR31 loads the upscaler plugin; REINCOMP_UPSCALER picks FSR 3.1, FSR 4 or DLSS in it.
		cmd.Env = append(cmd.Env, "REINCOMP_FSR31=1", "REINCOMP_UPSCALER="+display.upscaler, "REINCOMP_FSR_QUALITY="+strconv.Itoa(display.fsrQuality),
			"REINCOMP_FSR_SHARPNESS="+strconv.Itoa(display.sharpness))
	}
	if display.supersample != 0 {
		// The same plugin, with no upscaler: it sets the pipeline's render scale and the final pass's viewport.
		cmd.Env = append(cmd.Env, "REINCOMP_FSR31=1", "REINCOMP_SUPERSAMPLE="+strconv.Itoa(display.supersample))
	}
	return cmd, nil
}
