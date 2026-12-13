package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestPreviousWindowSize(t *testing.T) {
	original := displayMode
	displayMode = func() (int, int, int) { return 1920, 1080, 60 }
	t.Cleanup(func() { displayMode = original })
	data := t.TempDir()
	if size, max := previousWindowSize(data); size != "" || max {
		t.Fatalf("fresh install returned %q, maximized %v", size, max)
	}
	for _, tc := range []struct {
		file, want string
		maximized  bool
	}{
		{"1438 778 0", "1438x778", false},
		{"1190 702 1", "1190x702", true},
		{"3840 2160 0", "1920x1080", false},
		{"1400 0 0", "", false},
		{"1400 800 2", "", false},
		{"1400", "", false},
	} {
		if err := os.WriteFile(filepath.Join(data, "window-size"), []byte(tc.file), 0600); err != nil {
			t.Fatal(err)
		}
		if size, max := previousWindowSize(data); size != tc.want || max != tc.maximized {
			t.Errorf("read %q as %q, maximized %v", tc.file, size, max)
		}
	}
}

func TestBunkerDisplay(t *testing.T) {
	mode := func() (int, int, int) { return 3840, 2160, 120 }
	for _, tc := range []struct{ conf, fps, size, wantFPS, wantSize, skip string }{
		{"", "", "", "144", "1600x900", ""},
		{"", "165", "", "165", "1600x900", ""},
		{"fps=max\r\nresolution=native\r\ntextures=half", "", "", "120", "3840x2160", "1"},
		{"fps=60\nresolution=540\ntextures=quarter", "", "", "60", "960x540", "2"},
		{"fps=60\nresolution=540", "game", "2560x1440", "game", "2560x1440", ""},
		{"resolution=720", "", "", "144", "1280x720", ""},
		{"resolution=900", "", "", "144", "1600x900", ""},
		{"fps=165\nresolution=2160", "", "", "165", "3840x2160", ""},
		{"fps=bad\nresolution=bad\ntextures=bad", "", "", "144", "1600x900", ""},
	} {
		d := desktopDisplay(tc.conf+"\nshadows=off\nbloom=off\nidle=on", tc.fps, tc.size, mode)
		if d.fps != tc.wantFPS || d.size != tc.wantSize || d.textureSkip != tc.skip || d.effectsOff != 5 || !d.idle {
			t.Errorf("settings %q, flags %q %q: got %+v", tc.conf, tc.fps, tc.size, d)
		}
	}
}

func TestDesktopWindowModes(t *testing.T) {
	t.Setenv("REINCOMP_NATIVE_FULLSCREEN", "")
	t.Setenv("REINCOMP_EXCLUSIVE_SIZE", "")
	for _, value := range []string{"", "windowed", "borderless", "exclusive", "invalid"} {
		display := desktopDisplay("resolution=native\nwindow_mode="+value, "", "", func() (int, int, int) { return 1920, 1080, 60 })
		want := value
		if value == "" || value == "invalid" {
			want = "windowed"
		}
		if display.windowMode != want {
			t.Fatalf("window mode %q parsed as %q", value, display.windowMode)
		}
		cmd, err := desktopCommand("player.exe", ".", ".", display, "1200x700")
		if err != nil {
			t.Fatal(err)
		}
		args := strings.Join(cmd.Args, " ")
		env := strings.Join(cmd.Env, "\n")
		if !strings.Contains(args, "-screen-fullscreen 0") || !strings.Contains(args, "-screen-width 1200") ||
			strings.Contains(env, "REINCOMP_EXCLUSIVE_SIZE=native") != (value == "exclusive") ||
			strings.Contains(env, "REINCOMP_NATIVE_FULLSCREEN=1") != (value == "borderless") {
			t.Errorf("window mode %q produced %s", value, args)
		}
	}
}

func TestDesktopUpscalers(t *testing.T) {
	t.Setenv("REINCOMP_FSR31", "")
	t.Setenv("REINCOMP_UPSCALER", "")
	mode := func() (int, int, int) { return 1920, 1080, 60 }
	for _, tc := range []struct{ value, want string }{
		{"off", ""}, {"", ""}, {"fsr31", "fsr31"}, {"fsr4", "fsr4"}, {"dlss", "dlss"}, {"xess", ""},
	} {
		display := desktopDisplay("upscale="+tc.value+"\nfsr_quality=3", "", "", mode)
		cmd, err := desktopCommand("player.exe", ".", ".", display, "1200x700")
		if err != nil {
			t.Fatal(err)
		}
		env := strings.Join(cmd.Env, "\n")
		loaded := strings.Contains(env, "REINCOMP_FSR31=1")
		if loaded != (tc.want != "") || (tc.want != "" && !strings.Contains(env, "REINCOMP_UPSCALER="+tc.want+"\n")) ||
			(tc.want != "" && !strings.Contains(env, "REINCOMP_FSR_QUALITY=3")) {
			t.Errorf("upscale=%q gave plugin %v and environment %q", tc.value, loaded, env)
		}
	}
}

// Supersampling draws the scene larger than the window and shrinks it: the
// plugin is loaded for it without an upscaler. An upscaler chosen or software
// rendering leaves it out (they draw smaller, or on the CPU).
func TestDesktopSupersampling(t *testing.T) {
	t.Setenv("REINCOMP_FSR31", "")
	t.Setenv("REINCOMP_SUPERSAMPLE", "")
	mode := func() (int, int, int) { return 1920, 1080, 60 }
	for _, tc := range []struct {
		conf string
		want string // REINCOMP_SUPERSAMPLE, "" when it is off
	}{
		{"supersample=150", "150"}, {"supersample=200", "200"}, {"supersample=off", ""}, {"", ""}, {"supersample=300", ""},
		{"supersample=200\nupscale=dlss", ""}, {"supersample=200\nrenderer=software", ""},
	} {
		display := desktopDisplay(tc.conf, "", "", mode)
		cmd, err := desktopCommand("player.exe", ".", ".", display, "1200x700")
		if err != nil {
			t.Fatal(err)
		}
		env := "\n" + strings.Join(cmd.Env, "\n") + "\n"
		if got := strings.Contains(env, "\nREINCOMP_SUPERSAMPLE="+tc.want+"\n"); tc.want != "" && !got {
			t.Errorf("%q: no REINCOMP_SUPERSAMPLE=%s in %q", tc.conf, tc.want, env)
		}
		if tc.want == "" && strings.Contains(env, "\nREINCOMP_SUPERSAMPLE=1") || tc.want == "" && strings.Contains(env, "\nREINCOMP_SUPERSAMPLE=2") {
			t.Errorf("%q: supersampling set in %q", tc.conf, env)
		}
		if tc.want != "" && (!strings.Contains(env, "\nREINCOMP_FSR31=1\n") || strings.Contains(env, "\nREINCOMP_UPSCALER=")) {
			t.Errorf("%q: the plugin must load with no upscaler named: %q", tc.conf, env)
		}
	}
}
