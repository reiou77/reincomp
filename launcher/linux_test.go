package main

import (
	"archive/zip"
	"bytes"
	"encoding/json"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"reflect"
	"runtime"
	"strings"
	"testing"
	"time"
)

// The other tests describe the Windows folder on any host.
func TestMain(m *testing.M) {
	linuxPlayer = false
	wellKnownAssetPorts = nil // a Bunker server running here is not the tests'
	os.Exit(m.Run())
}

func TestLinuxUpscaler(t *testing.T) {
	t.Setenv("REINCOMP_UPSCALER", "dlss")
	for _, tc := range []struct{ saved, want string }{
		{"dlss", "dlss"}, {"fsr31", "fsr31"}, {"off", ""}, {"fsr4", ""}, {"dlss\nrenderer=software", ""},
	} {
		display := desktopDisplay("upscale="+tc.saved+"\nfsr_quality=0\nfsr_sharpness=78\nsupersample=200", "", "", displayMode)
		cmd := linuxCommand("/player/game", "root", "data", "", "", false, display)
		env := make(map[string]string)
		for _, entry := range cmd.Environ() {
			key, value, _ := strings.Cut(entry, "=")
			env[key] = value
		}
		if env["REINCOMP_UPSCALER"] != tc.want {
			t.Errorf("%q selected %q", tc.saved, env["REINCOMP_UPSCALER"])
		}
		if tc.want != "" && (env["REINCOMP_FSR_QUALITY"] != "0" || env["REINCOMP_FSR_SHARPNESS"] != "78" || display.supersample != 0) {
			t.Errorf("%q lost the quality or sharpening settings or enabled supersampling", tc.saved)
		}
	}
}

func TestLinuxGalliumThread(t *testing.T) {
	t.Setenv("GALLIUM_THREAD", "")
	if err := os.Unsetenv("GALLIUM_THREAD"); err != nil {
		t.Fatal(err)
	}
	for _, tc := range []struct {
		driver, override string
		software         bool
		want             string
	}{
		{"d3d12", "", false, "0"},
		{"", "d3d12", false, "0"},
		{"radeonsi", "", false, ""},
		{"", "iris", false, ""},
		{"zink", "d3d12", false, ""},
		{"d3d12", "", true, ""},
	} {
		t.Setenv("GALLIUM_DRIVER", tc.driver)
		t.Setenv("MESA_LOADER_DRIVER_OVERRIDE", tc.override)
		cmd := linuxCommand("/player/game", "root", "data", "", "", false, displaySettings{software: tc.software})
		var got string
		for _, entry := range cmd.Env {
			if value, ok := strings.CutPrefix(entry, "GALLIUM_THREAD="); ok {
				got += value
			}
		}
		if got != tc.want {
			t.Errorf("%+v: GALLIUM_THREAD = %q", tc, got)
		}
	}
	if _, changed := os.LookupEnv("GALLIUM_THREAD"); changed {
		t.Fatal("the player setting leaked into the launcher")
	}
	t.Setenv("GALLIUM_DRIVER", "d3d12")
	t.Setenv("GALLIUM_THREAD", "1")
	cmd := linuxCommand("/player/game", "root", "data", "", "", true, displaySettings{})
	env := strings.Join(cmd.Env, "\n") + "\n"
	if !strings.Contains(env, "GALLIUM_THREAD=1\n") || strings.Contains(env, "GALLIUM_THREAD=0\n") {
		t.Fatal("the player ignored the user's Gallium setting")
	}
}

// linuxInstall is an installation folder as Play.sh leaves it, with an empty runtime.
func linuxInstall(t *testing.T) (root, runtimeDir string) {
	t.Helper()
	root = t.TempDir()
	if resolved, err := filepath.EvalSymlinks(root); err == nil {
		root = resolved
	}
	runtimeDir = filepath.Join(root, linuxState, "digest")
	if err := os.MkdirAll(filepath.Join(runtimeDir, "tools"), 0755); err != nil {
		t.Fatal(err)
	}
	linuxPlayer, linuxRuntime = true, runtimeDir
	t.Cleanup(func() { linuxPlayer, linuxRuntime, linuxUnityArgs = false, "", nil })
	return root, runtimeDir
}

func write(t *testing.T, path, content string, mode os.FileMode) {
	t.Helper()
	if err := os.MkdirAll(filepath.Dir(path), 0755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(path, []byte(content), mode); err != nil {
		t.Fatal(err)
	}
}

func library(t *testing.T, folder string) {
	t.Helper()
	revision := filepath.Join(folder, "assets", "revisions", "0")
	for _, dir := range []string{"assetbundle", "resources"} {
		if err := os.MkdirAll(filepath.Join(revision, dir), 0755); err != nil {
			t.Fatal(err)
		}
	}
	write(t, filepath.Join(revision, "list.bin"), "", 0644)
	write(t, filepath.Join(revision, "info.json"), "", 0644)
}

func TestLayouts(t *testing.T) {
	windows := at("install")
	if windows.linux || windows.serverData() != filepath.Join("install", "data", "server") ||
		windows.window != filepath.Join("install", "game", "resource-window.exe") ||
		windows.packagedMaster != filepath.Join("install", "data", "import-master.bin.e") || defaultAssetPort() != 38080 {
		t.Fatalf("Windows layout = %+v", windows)
	}
	root, runtimeDir := linuxInstall(t)
	linux := at(root)
	state := filepath.Join(root, linuxState)
	want := layout{linux: true, data: state, serverLeaf: "save", assets: filepath.Join(state, "resources"),
		server: filepath.Join(runtimeDir, "bunker-server"), pods: filepath.Join(runtimeDir, "pods"),
		python: filepath.Join(runtimeDir, "python", "bin", "python3"), scripts: filepath.Join(runtimeDir, "tools"),
		window: filepath.Join(runtimeDir, "bunker-window"), archive: filepath.Join(runtimeDir, "tools", "archive-media"),
		packagedMaster: filepath.Join(root, inputMasterName)}
	if linux != want || linux.serverData() != filepath.Join(state, "save") || defaultAssetPort() != 8080 {
		t.Fatalf("Linux layout = %+v", linux)
	}
	run := linux.podsPython("script.py", "a")
	if got := run.Args[1:]; !reflect.DeepEqual(got, []string{"-I", "-X", "utf8", "-B", filepath.Join(runtimeDir, "tools", "run_pods.py"), "script.py", "a"}) {
		t.Fatalf("Linux Pod Programs command = %q", got)
	}
}

func TestPlayOptions(t *testing.T) {
	port := func(s string) *string { return &s }
	for _, test := range []struct {
		args []string
		want linuxOptions
	}{
		{nil, linuxOptions{}},
		{[]string{"--no-launcher", "--", "-screen-width", "1280"}, linuxOptions{noLauncher: true, unity: []string{"-screen-width", "1280"}}},
		{[]string{"--dump", "a.7z", "--prepare-only"}, linuxOptions{dump: "a.7z", prepareOnly: true}},
		{[]string{"--assets=/lib", "--launcher"}, linuxOptions{assets: "/lib", launcher: true}},
		{[]string{"--server-ports"}, linuxOptions{ports: port("")}},
		{[]string{"--server-ports", "11945"}, linuxOptions{ports: port("11945")}},
		{[]string{"--server-ports", "default"}, linuxOptions{ports: port("default")}},
		{[]string{"--server-ports", "--no-launcher"}, linuxOptions{ports: port(""), noLauncher: true}},
		{[]string{"--server"}, linuxOptions{server: port("")}},
		{[]string{"--server", "38080"}, linuxOptions{server: port("38080")}},
	} {
		got, err := parseLinuxArgs(test.args)
		if err != nil || !reflect.DeepEqual(got, test.want) {
			t.Errorf("%q = %+v, %v", test.args, got, err)
		}
	}
	for _, args := range [][]string{{"--dump"}, {"--dump", "a", "--assets", "b"}, {"--launcher", "--no-launcher"}, {"--fullscreen"}} {
		if _, err := parseLinuxArgs(args); err == nil {
			t.Errorf("%q was accepted", args)
		}
	}
}

func TestLinuxServerPorts(t *testing.T) {
	root, _ := linuxInstall(t)
	data := at(root).data
	if port := readLauncherPreferences(data).AssetPort; port != 8080 {
		t.Fatalf("default asset port = %d", port)
	}
	if err := configureLinuxPorts(data, "11945"); err != nil {
		t.Fatal(err)
	}
	if port := readLauncherPreferences(data).AssetPort; port != 11945 {
		t.Fatalf("saved asset port = %d", port)
	}
	if err := configureLinuxPorts(data, "65536"); err == nil {
		t.Fatal("port 65536 was saved")
	}
	// The page saves the port where Play.sh --server-ports reads it.
	prefs := readLauncherPreferences(data)
	prefs.Theme, prefs.AssetPort = "dark", 12000
	if err := prefs.save(data); err != nil {
		t.Fatal(err)
	}
	if port, err := readLinuxAssetPort(data); err != nil || port != 12000 {
		t.Fatalf("server-ports.json holds %d, %v", port, err)
	}
	if prefs = readLauncherPreferences(data); prefs.Theme != "dark" || prefs.AssetPort != 12000 {
		t.Fatalf("preferences = %+v", prefs)
	}
	if err := configureLinuxPorts(data, "default"); err != nil {
		t.Fatal(err)
	}
	if _, err := os.Stat(filepath.Join(data, "server-ports.json")); !os.IsNotExist(err) {
		t.Fatal("the default port left a settings file")
	}
	// RecompLauncher's settings write the number as text.
	write(t, filepath.Join(data, "server-ports.json"), `{"assetPort": "11945"}`, 0644)
	if port, err := readLinuxAssetPort(data); err != nil || port != 11945 {
		t.Fatalf("a port saved as text gave %d, %v", port, err)
	}
	write(t, filepath.Join(data, "server-ports.json"), `{"assetPort": 80}`, 0644)
	if _, err := readLinuxAssetPort(data); err == nil {
		t.Fatal("port 80 was read as valid")
	}
	if port := readLauncherPreferences(data).AssetPort; port != 8080 {
		t.Fatalf("an invalid saved port gave %d", port)
	}
}

func TestLinuxResourceSources(t *testing.T) {
	if runtime.GOOS == "windows" {
		t.Skip("symbolic links")
	}
	root, _ := linuxInstall(t)
	l := at(root)
	if kind, _ := linuxResourceSource(root, linuxOptions{}); kind != "" {
		t.Fatalf("an empty installation has source %q", kind)
	}
	write(t, filepath.Join(root, "resource_dump_android.7z"), "", 0644)
	if kind, path := linuxResourceSource(root, linuxOptions{}); kind != "dump" || path != filepath.Join(root, "resource_dump_android.7z") {
		t.Fatalf("the archive beside Play.sh gave %q %q", kind, path)
	}
	library(t, l.assets)
	if kind, path := linuxResourceSource(root, linuxOptions{}); kind != "local" || path != l.assets {
		t.Fatalf("the imported files gave %q %q", kind, path)
	}

	shared := filepath.Join(root, "shared")
	library(t, shared)
	write(t, filepath.Join(shared, "assets", "release", masterName), "theirs", 0644)
	if _, err := linuxLibrary(root, "assets", shared); err == nil {
		t.Fatal("a library was served without the master data beside Play.sh")
	}
	write(t, filepath.Join(root, inputMasterName), "patched master", 0644)
	write(t, filepath.Join(root, "notices.zip"), "notice pack", 0644)
	assets, err := linuxLibrary(root, "assets", shared)
	if err != nil {
		t.Fatal(err)
	}
	if err := linkLinuxNotices(root, assets); err != nil {
		t.Fatal(err)
	}
	if !resourcesReady(assets) {
		t.Fatal("the shared library is not ready through the player's view")
	}
	master, _ := os.ReadFile(filepath.Join(assets, "assets", "release", masterName))
	notices, _ := os.ReadFile(filepath.Join(assets, "notices", "notices.zip"))
	if string(master) != "patched master" || string(notices) != "notice pack" {
		t.Fatalf("the view serves master %q and notices %q", master, notices)
	}
	if _, err := os.Stat(filepath.Join(shared, "notices")); !os.IsNotExist(err) {
		t.Fatal("the shared library was written to")
	}
	if kind, path := linuxResourceSource(root, linuxOptions{}); kind != "assets" || path != shared {
		t.Fatalf("the next start uses %q %q", kind, path)
	}
	// Pod Programs' changes to the master data last across starts.
	write(t, filepath.Join(assets, "assets", "release", masterName), "edited", 0644)
	if _, err := linuxLibrary(root, "assets", shared); err != nil {
		t.Fatal(err)
	}
	if master, _ = os.ReadFile(filepath.Join(assets, "assets", "release", masterName)); string(master) != "edited" {
		t.Fatalf("the edited master became %q", master)
	}
	if _, err := linuxLibrary(root, "assets", filepath.Join(root, "missing")); err == nil || !strings.Contains(err.Error(), "assets/revisions") {
		t.Fatalf("a missing library gave %v", err)
	}
}

// One direct start with stand-ins for the server, Python and the player: the
// server gets the Linux folders and the control endpoint, the game gets the
// launcher's address and the state file, and the Bunker page answers meanwhile.
func TestLinuxDirectPlay(t *testing.T) {
	if runtime.GOOS == "windows" {
		t.Skip("shell stand-ins")
	}
	root, runtimeDir := linuxInstall(t)
	l := at(root)
	library(t, l.assets)
	write(t, filepath.Join(l.assets, "assets", "release", masterName), "master", 0644)
	write(t, filepath.Join(root, inputMasterName), "master", 0644)
	write(t, filepath.Join(root, "notices.zip"), "notice pack", 0644)
	write(t, filepath.Join(l.pods, "app", "desktop_runtime.py"), "", 0644)
	write(t, filepath.Join(l.pods, "VERSION"), "Bunker 9.9.9\n", 0644)
	write(t, l.server, `#!/bin/sh
printf '%s\n' "$*" > "$PWD/server-args"
echo "started" >&2
echo '{"game":"127.0.0.1:1"}'
echo '{"control":"http://127.0.0.1:1"}'
cat > /dev/null
echo stopped > "$PWD/server-stopped"
`, 0755)
	// Python renders the page and serves Pod Programs.
	write(t, l.python, `#!/bin/sh
for arg; do case "$arg" in */resource_setup.py) echo '<title>Bunker</title>'; exit 0;; esac; done
printf '%s\n' "$*" > '`+root+`/pods-args'
echo '{"url":"http://127.0.0.1:2","token":"pods"}'
cat > /dev/null
`, 0755)
	// The window helper runs without its launcher window and is told the game's process.
	write(t, l.window, `#!/bin/sh
printf '%s\n' "$*" > '`+root+`/window-args'
printf 'window\t77\n'
cat > '`+root+`/window-lines'
`, 0755)
	t.Setenv("DISPLAY", ":77")
	write(t, filepath.Join(l.data, "view.sock"), "stale", 0644)
	player := filepath.Join(l.data, "player-"+filepath.Base(runtimeDir), "Reincarnation.x86_64")
	write(t, player, `#!/bin/sh
out="$REINCOMP_INSTALL_ROOT"
echo "$REINCOMP_VIEW_SOCKET" > "$out/view-socket"
printf '%s\n' "$*" > "$out/player-args"
pwd > "$out/player-dir"
echo "$REINCOMP_BUNKER_PORT_OFFSET" > "$out/player-offset"
for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do [ -f "$REINCOMP_VIEW_STATE" ] && break; sleep 0.25; done
cp "$REINCOMP_VIEW_STATE" "$out/view-seen"
echo "$REINCOMP_LAUNCHER_URL" > "$out/home"
i=0; while [ ! -f "$out/release-player" ] && [ $i -lt 40 ]; do sleep 0.25; i=$((i+1)); done
`, 0755)
	t.Chdir(root)
	t.Setenv("REINCOMP_BUNKER_PORT_OFFSET", "4000")
	done := make(chan error, 1)
	go func() {
		done <- runLinux(root, linuxOptions{noLauncher: true, unity: []string{"-screen-width", "1280"}})
	}()
	read := func(name string) string {
		t.Helper()
		var content []byte
		var err error
		for range 200 {
			if content, err = os.ReadFile(filepath.Join(root, name)); err == nil && len(content) > 0 {
				return strings.TrimSpace(string(content))
			}
			select {
			case err := <-done:
				t.Fatalf("the launcher ended before %s was written: %v", name, err)
			default:
			}
			sleepBriefly()
		}
		t.Fatalf("%s was not written", name)
		return ""
	}
	home := read("home")
	var view struct{ URL, Token, Theme string }
	if json.Unmarshal([]byte(read("view-seen")), &view) != nil || view.URL != "http://127.0.0.1:2" || view.Token != "pods" || view.Theme != "system" {
		t.Fatalf("the game read %+v from bunker-view.json", view)
	}
	resp, err := http.Get(home)
	if err != nil {
		t.Fatal(err)
	}
	var page bytes.Buffer
	page.ReadFrom(resp.Body)
	resp.Body.Close()
	if resp.StatusCode != 200 || !strings.Contains(page.String(), "<title>Bunker</title>") {
		t.Fatalf("the Bunker page returned HTTP %d %q", resp.StatusCode, page.String())
	}
	resp, err = http.Get(home + "log")
	if err != nil {
		t.Fatal(err)
	}
	page.Reset()
	page.ReadFrom(resp.Body)
	resp.Body.Close()
	if !strings.Contains(page.String(), "started") {
		t.Fatalf("the page shows the server log %q", page.String())
	}
	write(t, filepath.Join(root, "release-player"), "", 0644)
	if err := <-done; err != nil {
		t.Fatal(err)
	}
	if got, want := read("server-args"), "-data "+l.serverData()+" -assets "+l.assets+" -port-offset 4000 -stdin -control 127.0.0.1:0"; got != want {
		t.Fatalf("server arguments = %q, want %q", got, want)
	}
	if got, want := read("player-args"), "-force-glcore -logFile "+filepath.Join(l.data, "player.log")+" -screen-fullscreen 0 -screen-width 1280"; got != want {
		t.Fatalf("player arguments = %q, want %q", got, want)
	}
	if got := read("player-dir"); got != filepath.Dir(player) {
		t.Fatalf("the player ran in %q", got)
	}
	if got := read("player-offset"); got != "4000" {
		t.Fatalf("the player's port offset = %q", got)
	}
	pods := read("pods-args")
	for _, want := range []string{filepath.Join(runtimeDir, "tools", "run_pods.py") + " " + filepath.Join(l.pods, "app", "desktop_runtime.py"),
		"--data " + l.serverData(), "--assets " + l.assets, "--tools " + filepath.Join(l.data, "pods"), "--control http://127.0.0.1:1",
		"--controller linux"} {
		if !strings.Contains(pods, want) {
			t.Fatalf("Pod Programs arguments %q lack %q", pods, want)
		}
	}
	read("server-stopped")
	if got := read("view-socket"); got != filepath.Join(l.data, "view.sock") {
		t.Fatalf("the game's view socket = %q", got)
	}
	if got, want := read("window-args"), root+" "+home+" --data "+l.data+" --state "+filepath.Join(l.data, "bunker-view.json")+
		" --socket "+filepath.Join(l.data, "view.sock")+" --game-only"; got != want {
		t.Fatalf("window helper arguments = %q, want %q", got, want)
	}
	if _, err := os.Stat(filepath.Join(l.data, "view.sock")); !os.IsNotExist(err) {
		t.Fatal("a stale view socket was left for the window helper")
	}
	if got := read("window-lines"); !strings.HasPrefix(got, "player ") {
		t.Fatalf("the window helper was sent %q", got)
	}
	if _, err := os.Stat(filepath.Join(l.data, "bunker-view.json")); !os.IsNotExist(err) {
		t.Fatal("bunker-view.json outlived Pod Programs")
	}
	if link, err := os.Readlink(filepath.Join(l.assets, "notices", "notices.zip")); err != nil || link != filepath.Join("..", "..", "..", "notices.zip") {
		t.Fatalf("notices link = %q, %v", link, err)
	}
	var archive bytes.Buffer
	if err := writeLogArchive(&archive, root); err != nil {
		t.Fatal(err)
	}
	names, info := zipNames(t, archive.Bytes())
	if !strings.Contains(names, linuxState+"/server.log") || !strings.Contains(names, linuxState+"/game.log") || !strings.Contains(info, "Bunker 9.9.9") {
		t.Fatalf("exported logs hold %s and %q", names, info)
	}
}

func TestLinuxWindowNeedsItsHelper(t *testing.T) {
	root, runtimeDir := linuxInstall(t)
	write(t, filepath.Join(runtimeDir, "bunker-server"), "", 0755)
	write(t, filepath.Join(runtimeDir, "python", "bin", "python3"), "", 0755)
	err := runLinux(root, linuxOptions{launcher: true})
	if err == nil || !strings.Contains(err.Error(), "Bunker window") {
		t.Fatalf("--launcher without the helper gave %v", err)
	}
}

func TestLinuxPortConflictMessage(t *testing.T) {
	log := filepath.Join(t.TempDir(), "server.log")
	write(t, log, "starting\nbunker-server: Port 8080 is already used by another program\n", 0644)
	if err := localServerFailure(log, true); !strings.Contains(err.Error(), "Port 8080 is already in use. Choose another asset port") {
		t.Fatalf("message = %v", err)
	}
}

func sleepBriefly() { time.Sleep(50 * time.Millisecond) }

func zipNames(t *testing.T, archive []byte) (names, info string) {
	t.Helper()
	z, err := zip.NewReader(bytes.NewReader(archive), int64(len(archive)))
	if err != nil {
		t.Fatal(err)
	}
	for _, file := range z.File {
		names += file.Name + " "
		if file.Name == "info.txt" {
			r, _ := file.Open()
			text, _ := io.ReadAll(r)
			r.Close()
			info = string(text)
		}
	}
	return names, info
}

func TestDeckDisplay(t *testing.T) {
	for text, want := range map[string]int{"59.94": 60, "89.91": 90, "119.88": 120, "120": 120, "40.01": 40} {
		if _, _, hz := parseXrandr("   1280x800    144.00  " + text + "*+ 60.00"); hz != want {
			t.Errorf("%s Hz resolved as %d", text, hz)
		}
	}
	t.Setenv("SteamDeck", "1")
	t.Setenv("REINCOMP_DECK", "")
	for _, tc := range []struct {
		hz              int
		conf, fps, size string
	}{
		{60, "", "60", "1152x720"},
		{90, "", "90", "1152x720"},
		{120, "", "120", "1152x720"},
		{0, "", "60", "1152x720"},
		{60, "fps=120\nresolution=640", "120", "1024x640"},
		{90, "fps=30\nresolution=default", "30", "1600x900"},
	} {
		d := desktopDisplay(tc.conf, "", "", func() (int, int, int) { return 1280, 800, tc.hz })
		if d.fps != tc.fps || d.size != tc.size {
			t.Errorf("%+v gave %s at %s", tc, d.size, d.fps)
		}
	}
	t.Setenv("REINCOMP_DECK", "0")
	d := desktopDisplay("", "", "", func() (int, int, int) { return 1280, 800, 60 })
	if d.fps != "144" || d.size != "1600x900" {
		t.Fatal("desktop defaults changed")
	}
}

func TestLinuxDisplay(t *testing.T) {
	t.Setenv("SDL_OPENGL_LIBRARY", "")
	root, _ := linuxInstall(t)
	data := at(root).data
	listing := "Screen 0: minimum 320 x 200\nDP-1 connected primary 2560x1440+0+0\n   2560x1440    143.97*+ 120.00\n   1920x1080     60.00\n"
	if w, h, hz := parseXrandr(listing); w != 2560 || h != 1440 || hz != 144 {
		t.Fatalf("xrandr mode = %dx%d at %d", w, h, hz)
	}
	if w, h, hz := parseXrandr("no display"); w != 0 || h != 0 || hz != 0 {
		t.Fatal("a missing listing gave a mode")
	}
	oldMode := displayMode
	displayMode = func() (int, int, int) { return 2560, 1440, 143 }
	defer func() { displayMode = oldMode }()
	write(t, filepath.Join(data, "pods", "display.conf"),
		"fps=max\nresolution=1080\ntextures=half\nshadows=off\nbloom=off\nidle=on\nwindow_mode=borderless\n", 0644)
	display, err := savedDisplay(data, "", "")
	if err != nil {
		t.Fatal(err)
	}
	displayMode = func() (int, int, int) {
		t.Fatal("writing resolved settings or starting the player queried the display again")
		return 0, 0, 0
	}
	if err := writeLinuxDisplay(data, display); err != nil {
		t.Fatal(err)
	}
	state, _ := os.ReadFile(linuxDisplayFile(data))
	if want := "width=1920\nheight=1080\nmode=borderless\nfps=143\ntexture_skip=1\neffects_off=5\nidle=1\nsupersample=0\nshadow_map=0\nshadow_strength=0\nshadow_detail=0\nprofile=400,160,140,100,0,0,100,100\n"; string(state) != want {
		t.Fatalf("display state = %q, want %q", state, want)
	}
	cmd := linuxCommand("/player/game", root, data, "view", "home", true, display)
	if got, want := strings.Join(cmd.Args[1:], " "), "-force-glcore -logFile "+filepath.Join(data, "player.log")+
		" -screen-width 1920 -screen-height 1080 -screen-fullscreen 1"; got != want {
		t.Fatalf("player arguments = %q, want %q", got, want)
	}
	if env := strings.Join(cmd.Env, "\n"); !strings.Contains(env, "REINCOMP_DISPLAY_FILE="+linuxDisplayFile(data)) {
		t.Fatal("the game was not told where the display settings are")
	}
	// The desktop's own resolution, when it cannot be read here, is left to the game.
	displayMode = func() (int, int, int) { return 0, 0, 0 }
	write(t, filepath.Join(data, "pods", "display.conf"), "fps=60\nresolution=native\nwindow_mode=exclusive\nshadow_map=4096\nshadow_strength=120\nshadow_detail=35\nhdr=on\nhdr_peak=900\nhdr_hue=-27\nhdr_color=112\n", 0644)
	display, _ = savedDisplay(data, "", "")
	writeLinuxDisplay(data, display)
	state, _ = os.ReadFile(linuxDisplayFile(data))
	if want := "width=0\nheight=0\nmode=exclusive\nfps=60\ntexture_skip=0\neffects_off=0\nidle=0\nsupersample=0\nshadow_map=4096\nshadow_strength=120\nshadow_detail=35\nprofile=900,160,140,112,-27,0,100,100\n"; string(state) != want {
		t.Fatalf("native display state = %q", state)
	}
	hdrCommand := linuxCommand("/player/game", root, data, "view", "home", false, display)
	env := strings.Join(hdrCommand.Env, "\n")
	if !strings.Contains(env, "REINCOMP_HDR=900,160,140,112,-27,0,100,100") || !strings.Contains(env, "SDL_OPENGL_LIBRARY="+filepath.Join("/player", "GameAssembly.so")) {
		t.Fatal("Linux HDR settings missing")
	}
	if got := strings.Join(hdrCommand.Args[4:], " "); got != "-screen-fullscreen 1" {
		t.Fatalf("native player arguments = %q", got)
	}
	// Unity's own size arguments replace Bunker Display.
	linuxUnityArgs = []string{"-screen-width", "1280"}
	if got := strings.Join(linuxCommand("/player/game", root, data, "view", "home", false, display).Args[4:], " "); got != "-screen-fullscreen 1 -screen-width 1280" {
		t.Fatalf("explicit player arguments = %q", got)
	}
	// Supersampling reaches the game through the same file; Software rendering leaves it out.
	for conf, want := range map[string]string{"supersample=200\n": "supersample=200\n", "supersample=150\n": "supersample=150\n",
		"supersample=300\n": "supersample=0\n", "supersample=200\nrenderer=software\n": "supersample=0\n"} {
		write(t, filepath.Join(data, "pods", "display.conf"), "fps=60\nresolution=native\nwindow_mode=exclusive\n"+conf, 0644)
		display, _ = savedDisplay(data, "", "")
		writeLinuxDisplay(data, display)
		if state, _ = os.ReadFile(linuxDisplayFile(data)); !strings.Contains(string(state), "\nidle=0\n"+want) {
			t.Fatalf("%q: display state = %q", conf, state)
		}
	}
	// RecompLauncher's window mode setting replaces only the mode.
	displayMode = func() (int, int, int) { return 2560, 1440, 60 }
	write(t, filepath.Join(data, "pods", "display.conf"), "resolution=1080\nwindow_mode=borderless\n", 0644)
	display, _ = savedDisplay(data, "", "")
	linuxUnityArgs = []string{"-screen-fullscreen", "0"}
	if got := strings.Join(linuxCommand("/player/game", root, data, "view", "home", false, display).Args[4:], " "); got != "-screen-width 1920 -screen-height 1080 -screen-fullscreen 0" {
		t.Fatalf("player arguments with a chosen window mode = %q", got)
	}
}

func TestJapaneseUnityConfig(t *testing.T) {
	if runtime.GOOS != "linux" {
		t.Skip("Linux Unity preferences")
	}
	base := t.TempDir()
	const prefs = "unity3d/unknown/unknown/prefs"
	const old = "<unity_prefs>\n" +
		"\t<pref name=\"CurrentVoiceLanguage\" type=\"string\">english</pref>\n" +
		"\t<pref name=\"PlayerRegistrations\" type=\"string\">registered</pref>\n" +
		"\t<pref name=\"CurrentSystemLanguage\" type=\"string\">english</pref>\n</unity_prefs>\n"
	write(t, filepath.Join(base, prefs), old, 0600)
	cfg, err := japaneseUnityConfig(base)
	if err != nil || cfg == base {
		t.Fatalf("fresh JP %q %v", cfg, err)
	}
	dst := filepath.Join(cfg, prefs)
	if _, err := os.Stat(dst); !os.IsNotExist(err) {
		t.Fatal("fresh JP inherited Global login")
	}
	const cache = "unity3d/SQUARE ENIX Co_,Ltd_ (JP)/Nier Reincarnation/Unity/marker"
	write(t, filepath.Join(base, cache), "retained", 0600)
	if _, err := japaneseUnityConfig(base); err != nil {
		t.Fatal(err)
	}
	current, err := os.ReadFile(dst)
	if err != nil || strings.Contains(string(current), "Language") || !bytes.Contains(current, []byte("registered")) {
		t.Fatal("failed to migrate JP registration and reset inherited language")
	}
	if data, err := os.ReadFile(filepath.Join(cfg, cache)); err != nil || string(data) != "retained" {
		t.Fatal("JP cache not reused")
	}
	write(t, dst, "JP replacement", 0600)
	if _, err := japaneseUnityConfig(base); err != nil {
		t.Fatal(err)
	}
	if data, err := os.ReadFile(dst); err != nil || string(data) != "JP replacement" {
		t.Fatal("overwrote JP settings")
	}
	if data, err := os.ReadFile(filepath.Join(base, prefs)); err != nil || string(data) != old {
		t.Fatal("modified Global settings")
	}
}
