package main

// The Linux installation is the web builder's download: Play.sh fetches the
// runtime that holds this program and starts it in the installation folder.
// The options are Play.sh's own.

import (
	"bufio"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"sync/atomic"
	"time"
)

type linuxOptions struct {
	dump, assets                      string
	prepareOnly, launcher, noLauncher bool
	ports                             *string // nil unless --server-ports was given
	server                            *string // nil unless --server was given
	serverNames                       []string
	unity                             []string
}

const linuxUsage = `usage: Play.sh [--dump ARCHIVE | --assets FOLDER] [--prepare-only] [--launcher | --no-launcher]
               [--server-ports [PORT|default]] [--server [ADDRESS][:PORT]] [--server-name NAME]
               [-- UNITY ARGUMENTS]

  --dump ARCHIVE     import a resource dump (.7z or .zip)
  --assets FOLDER    use an existing imported resource directory
  --prepare-only     prepare and verify the local installation, then exit
  --launcher         open the graphical Bunker launcher
  --no-launcher      start the game directly
  --server-ports     show or save the local asset port and exit
  --server           serve the save to other devices on every network (or ADDRESS)
                     at asset port 8080 (or PORT), without the game, until Ctrl+C
  --server-name      with --server: another name this computer is reached by, for
                     Pod Programs opened in a browser (repeatable)`

var errUsage = errors.New(linuxUsage)

func parseLinuxArgs(args []string) (linuxOptions, error) {
	var o linuxOptions
	for i := 0; i < len(args); i++ {
		name, value, inline := strings.Cut(args[i], "=")
		switch name {
		case "--dump", "--assets":
			if !inline {
				if i++; i == len(args) {
					return o, fmt.Errorf("%s needs a path", name)
				}
				value = args[i]
			}
			if name == "--dump" {
				o.dump = value
			} else {
				o.assets = value
			}
		case "--prepare-only":
			o.prepareOnly = true
		case "--launcher":
			o.launcher = true
		case "--no-launcher":
			o.noLauncher = true
		case "--server-ports":
			if !inline && i+1 < len(args) && !strings.HasPrefix(args[i+1], "-") {
				i++
				value = args[i]
			}
			o.ports = &value
		case "--server":
			if !inline && i+1 < len(args) && !strings.HasPrefix(args[i+1], "-") {
				i++
				value = args[i]
			}
			o.server = &value
		case "--server-name":
			if !inline {
				if i++; i == len(args) {
					return o, fmt.Errorf("%s needs a name", name)
				}
				value = args[i]
			}
			o.serverNames = append(o.serverNames, value)
		case "-h", "--help":
			return o, errUsage
		case "--":
			o.unity = args[i+1:]
			i = len(args)
		default:
			if strings.HasPrefix(args[i], "-") {
				return o, fmt.Errorf("unknown option %s\n%s", args[i], linuxUsage)
			}
			// As before, the first plain word starts Unity's arguments.
			o.unity = args[i:]
			i = len(args)
		}
	}
	if o.dump != "" && o.assets != "" {
		return o, errors.New("--dump and --assets cannot be used together")
	}
	if o.launcher && o.noLauncher {
		return o, errors.New("--launcher and --no-launcher cannot be used together")
	}
	return o, nil
}

// Unity's arguments for the player, given after -- on the command line.
var linuxUnityArgs []string

func linuxMain(args []string) error {
	options, err := parseLinuxArgs(args)
	if err == errUsage {
		fmt.Println(linuxUsage)
		return nil
	}
	if err != nil {
		return err
	}
	root, err := os.Getwd()
	if err != nil {
		return err
	}
	exe, err := os.Executable()
	if err == nil {
		exe, err = filepath.EvalSymlinks(exe)
	}
	if err != nil {
		return err
	}
	linuxRuntime = filepath.Dir(exe)
	if err := runLinux(root, options); err != nil {
		return err
	}
	if linuxRestart.Load() {
		return restartLinux(root)
	}
	return nil
}

// Set when an update has replaced Play.sh and the runtime it names.
var linuxRestart atomic.Bool

// restartLinux is replaced where a process can become another program.
var restartLinux = func(string) error { return errors.New("Start Play.sh again to use the update.") }

// An update accepted in the game, on a runtime without the window helper,
// reports its progress in the terminal.
func linuxTerminalUpdate(root string, update *launcherUpdate) error {
	if update.serverDone != nil {
		<-update.serverDone
	}
	err := linuxUpdate(context.Background(), root, update.release, func(s string) { fmt.Println(s) })
	if err != nil {
		return fmt.Errorf("Update failed: %w", err)
	}
	linuxRestart.Store(true)
	return nil
}

func runLinux(root string, options linuxOptions) error {
	l := at(root)
	if options.ports != nil {
		if err := configureLinuxPorts(l.data, *options.ports); err != nil {
			return err
		}
		if _, set := os.LookupEnv("REINCOMP_BUNKER_PORT_OFFSET"); set {
			fmt.Println("REINCOMP_BUNKER_PORT_OFFSET overrides the saved setting while it is set.")
		}
		return nil
	}
	if err := os.MkdirAll(l.data, 0755); err != nil {
		return err
	}
	// An update that was whole when its launcher stopped is finished first.
	if err := finishLinuxUpdate(root); err == nil {
		fmt.Println("Finishing the update…")
		linuxRestart.Store(true)
		return nil
	} else if err != errNoUpdate {
		return fmt.Errorf("Update failed: %w", err)
	}
	for _, f := range []string{l.server, l.python} {
		if !regularFile(f) {
			return fmt.Errorf("%s is missing. Remove %s and start Play.sh again.", f, linuxRuntime)
		}
	}
	fmt.Printf("re[in]comp %s\n", version)
	linuxUnityArgs = options.unity
	// The game starts its converter as python3, and that must be the runtime's.
	os.Setenv("PATH", filepath.Dir(l.python)+string(os.PathListSeparator)+os.Getenv("PATH"))
	os.Setenv("PYTHONNOUSERSITE", "1")
	os.Setenv("PYTHONDONTWRITEBYTECODE", "1")
	os.Unsetenv("PYTHONHOME")
	os.Unsetenv("PYTHONPATH")
	if err := recoverPendingImport(l.assets); err != nil {
		return err
	}
	kind, path := linuxResourceSource(root, options)
	if options.server != nil {
		assets, err := linuxLibrary(root, kind, path)
		if err != nil {
			return err
		}
		return hostServer(root, assets, *options.server, options.serverNames)
	}
	desktop := os.Getenv("DISPLAY") != "" || os.Getenv("WAYLAND_DISPLAY") != ""
	direct := options.noLauncher || options.dump != "" || options.assets != "" || len(options.unity) > 0
	window := !options.prepareOnly && (options.launcher || desktop && !direct)
	if window && !regularFile(l.window) {
		if options.launcher {
			return errors.New("The Bunker window is not part of this Linux runtime. Start with ./Play.sh --no-launcher.")
		}
		window = false
	}
	view := filepath.Join(l.data, "bunker-view.json")
	if window {
		assets, dump := l.assets, ""
		switch kind {
		case "assets":
			// The window opens for another choice when the saved library has gone.
			if library, err := linuxLibraryView(root, path); err == nil {
				assets = library
			}
		case "dump":
			dump = path
		}
		return linuxWindow(root, assets, dump, view)
	}
	// A server on another computer has the game files.
	assets := l.assets
	if readLauncherPreferences(l.data).ServerHost == "" {
		var err error
		if assets, err = linuxLibrary(root, kind, path); err != nil {
			return err
		}
		if err := linkLinuxNotices(root, assets); err != nil {
			return err
		}
	}
	if _, err := prepareLinuxPlayer(root, nil); err != nil {
		return err
	}
	if options.prepareOnly {
		fmt.Println("Linux player and game resources are ready.")
		return nil
	}
	return playSessions(root, l.data, assets, "", l.server, view, "", "", "", "", true, false, nil)
}

func linuxWindow(root, assets, dump, view string) error {
	l := at(root)
	ready := resourcesReady(assets) || readLauncherPreferences(l.data).ServerHost != ""
	setup, err := startLauncher(root, l.server, assets, l.packagedMaster, dump, ready, false, nil)
	if errors.Is(err, context.Canceled) {
		return nil
	}
	if err != nil {
		return err
	}
	return playSessions(root, l.data, assets, "", l.server, view, "", "", "", "", true, false, setup)
}

// linuxResourceSource is where the game files come from: the command line, the
// library used last, the player's own import, or the one archive beside Play.sh.
func linuxResourceSource(root string, options linuxOptions) (kind, path string) {
	l := at(root)
	absolute := func(p string) string {
		if abs, err := filepath.Abs(p); err == nil {
			return abs
		}
		return p
	}
	if options.assets != "" {
		return "assets", absolute(options.assets)
	}
	if options.dump != "" {
		return "dump", absolute(options.dump)
	}
	if saved, err := os.ReadFile(filepath.Join(l.data, "asset-library")); err == nil {
		return "assets", string(saved)
	}
	if revisionReady(l.assets) {
		return "local", l.assets
	}
	var found []string
	files, _ := os.ReadDir(root)
	for _, file := range files {
		ext := strings.ToLower(filepath.Ext(file.Name()))
		if file.Type().IsRegular() && strings.HasPrefix(file.Name(), "resource_dump") && (ext == ".7z" || ext == ".zip") {
			found = append(found, file.Name())
		}
	}
	if len(found) == 1 {
		return "dump", filepath.Join(root, found[0])
	}
	return "", ""
}

// linuxLibrary makes the chosen source the folder the server reads.
func linuxLibrary(root, kind, path string) (string, error) {
	l := at(root)
	switch kind {
	case "assets":
		return linuxLibraryView(root, path)
	case "dump":
		master := l.packagedMaster
		if !regularFile(path) {
			return "", fmt.Errorf("%s is not a resource archive.", path)
		}
		if !regularFile(master) {
			return "", fmt.Errorf("Missing %s. Extract the complete browser download before launching.", inputMasterName)
		}
		if err := importArchive(context.Background(), l.server, l.assets, master, path, func(s string) { fmt.Println(s) }); err != nil {
			return "", err
		}
		os.Remove(filepath.Join(l.data, "asset-library"))
	case "local":
	default:
		return "", errors.New("Choose a resource archive in the launcher or run ./Play.sh --dump '/path/to/resources.zip'.")
	}
	if !revisionReady(l.assets) {
		return "", errors.New("The resource dump is missing the Android revision catalog.")
	}
	return l.assets, nil
}

// linuxLibraryView serves a library kept elsewhere, which may be read-only or
// shared, through the player's own folder: its files by link, and the master
// data and what Bunker adds (notices, translations) as the player's own.
func linuxLibraryView(root, external string) (string, error) {
	l := at(root)
	if !revisionReady(external) {
		return "", fmt.Errorf("Missing an Android asset catalog in %s. Choose the folder containing assets/revisions.", external)
	}
	view := filepath.Join(l.data, "library")
	inner := filepath.Join(view, "assets")
	release := filepath.Join(inner, "release")
	if err := os.MkdirAll(release, 0755); err != nil {
		return "", err
	}
	old, err := os.ReadDir(inner)
	if err != nil {
		return "", err
	}
	for _, entry := range old {
		if entry.Type()&os.ModeSymlink != 0 {
			os.Remove(filepath.Join(inner, entry.Name()))
		}
	}
	entries, err := os.ReadDir(filepath.Join(external, "assets"))
	if err != nil {
		return "", err
	}
	for _, entry := range entries {
		if entry.Name() == "release" {
			continue
		}
		if err := os.Symlink(filepath.Join(external, "assets", entry.Name()), filepath.Join(inner, entry.Name())); err != nil {
			return "", err
		}
	}
	// The master data is the web builder's patched copy until Pod Programs changes it.
	if master := filepath.Join(release, masterName); !regularFile(master) {
		content, err := os.ReadFile(l.packagedMaster)
		if err != nil {
			return "", fmt.Errorf("Missing %s. Extract the complete browser download before launching.", inputMasterName)
		}
		if err := os.WriteFile(master, content, 0644); err != nil {
			return "", err
		}
	}
	if err := os.WriteFile(filepath.Join(l.data, "asset-library"), []byte(external), 0644); err != nil {
		return "", err
	}
	return view, nil
}

// The notice pack stays beside Play.sh. The server reads it from the game files.
func linkLinuxNotices(root, assets string) error {
	pack := filepath.Join(root, "notices.zip")
	if !regularFile(pack) {
		return errors.New("Missing notices.zip. Extract the complete browser download before launching.")
	}
	folder := filepath.Join(assets, "notices")
	if err := os.MkdirAll(folder, 0755); err != nil {
		return err
	}
	link := filepath.Join(folder, "notices.zip")
	if _, err := os.Lstat(link); err == nil {
		return nil
	}
	target, err := filepath.Rel(folder, pack)
	if err != nil {
		target = pack
	}
	return os.Symlink(target, link)
}

// prepareLinuxPlayer makes the Unity player's folder from the APK, once for a
// runtime, and returns the program in it. The staging is Python's.
func prepareLinuxPlayer(root string, report func(string)) (string, error) {
	l := at(root)
	player := filepath.Join(l.data, "player-"+filepath.Base(linuxRuntime))
	game := filepath.Join(player, "Reincarnation.x86_64")
	if info, err := os.Stat(player); err == nil && info.IsDir() {
		return game, nil
	}
	if report != nil {
		report("Preparing game files…")
	}
	if gameRegion == "jp" || regularFile(filepath.Join(root, "original-master.bin.e")) {
		if err := checkOriginals(filepath.Join(root, "game.apk"), filepath.Join(root, "original-master.bin.e")); err != nil {
			return "", err
		}
	}
	var problem strings.Builder
	prepare := exec.Command(l.python, "-I", "-B", filepath.Join(l.scripts, "web_launch.py"), "prepare-player", root, linuxState)
	prepare.Stdout, prepare.Stderr = os.Stdout, &problem
	if err := prepare.Run(); err != nil {
		lines := strings.Split(strings.TrimSpace(problem.String()), "\n")
		return "", fmt.Errorf("The game files were not prepared: %s", lines[len(lines)-1])
	}
	return game, nil
}

// The socket the window helper listens on and the game's in-game view talks to.
func linuxViewSocket(data string) string { return filepath.Join(data, "view.sock") }

// A D3D12 Gallium driver can be selected explicitly or by Mesa on WSL.
// Do not change the default on other Linux graphics stacks.
func linuxMesaD3D12() bool {
	for _, key := range []string{"GALLIUM_DRIVER", "MESA_LOADER_DRIVER_OVERRIDE"} {
		if driver := os.Getenv(key); driver != "" {
			return driver == "d3d12"
		}
	}
	_, err := os.Stat("/dev/dxg")
	return err == nil
}

func linuxCommand(game, root, data, view, home string, window bool, display displaySettings) *exec.Cmd {
	args := []string{"-force-glcore"}
	named, sized, moded := false, false, false
	for _, arg := range linuxUnityArgs {
		named = named || strings.EqualFold(arg, "-logFile")
		sized = sized || strings.EqualFold(arg, "-screen-width") || strings.EqualFold(arg, "-screen-height")
		moded = moded || strings.EqualFold(arg, "-screen-fullscreen")
	}
	if !named {
		// Unity's own log goes with the others, where Export logs finds it.
		args = append(args, "-logFile", filepath.Join(data, "player.log"))
	}
	// Bunker Display, as on Windows. Unity's own arguments after -- replace it.
	if width, height := displayPixels(display); width != 0 && !sized {
		args = append(args, "-screen-width", strconv.Itoa(width), "-screen-height", strconv.Itoa(height))
	}
	if !moded {
		fullscreen := "0"
		if display.windowMode != "windowed" {
			fullscreen = "1"
		}
		args = append(args, "-screen-fullscreen", fullscreen)
	}
	cmd := exec.Command(game, append(args, linuxUnityArgs...)...)
	cmd.Dir = filepath.Dir(game)
	cmd.Env = append(os.Environ(), "REINCOMP_INSTALL_ROOT="+root, "REINCOMP_PLAYER_DATA="+data,
		"REINCOMP_LAUNCHER_URL="+home, "REINCOMP_VIEW_STATE="+view, "REINCOMP_DISPLAY_FILE="+linuxDisplayFile(data), display.colorEnvironment())
	// The camera hooks are selected once, when Unity registers its calls.
	// Override any inherited choice, especially after switching to Software.
	choice := display.upscaler
	if display.software || (choice != "fsr31" && choice != "dlss") {
		choice = ""
	}
	cmd.Env = append(cmd.Env, "REINCOMP_UPSCALER="+choice)
	if choice != "" {
		cmd.Env = append(cmd.Env, "REINCOMP_FSR_QUALITY="+strconv.Itoa(display.fsrQuality),
			"REINCOMP_FSR_SHARPNESS="+strconv.Itoa(display.sharpness))
	}
	if window {
		cmd.Env = append(cmd.Env, "REINCOMP_VIEW_SOCKET="+linuxViewSocket(data))
	}
	if display.hdr && !display.software && os.Getenv("SDL_OPENGL_LIBRARY") == "" {
		// GameAssembly exports SDL's GLX swap entry point. Its libGL
		// dependency supplies the normal graphics driver for this process.
		cmd.Env = append(cmd.Env, "SDL_OPENGL_LIBRARY="+filepath.Join(cmd.Dir, "GameAssembly.so"))
	}
	if display.software {
		cmd.Env = append(cmd.Env, softwareEnvironment(true)...)
	} else if _, set := os.LookupEnv("GALLIUM_THREAD"); !set && linuxMesaD3D12() {
		// Mesa's threaded context on D3D12 can flash black or overbright
		// frames in Unity. Keep the GPU, but submit on the calling thread.
		cmd.Env = append(cmd.Env, "GALLIUM_THREAD=0")
	}
	return cmd
}

// The Display settings the game library reads at its start and again whenever
// the file changes, which is how a save in the Display page reaches a running game.
func linuxDisplayFile(data string) string { return filepath.Join(data, "display-state") }

// displayPixels is the window size, or zeros for the desktop's own resolution
// when that could not be read here.
func displayPixels(display displaySettings) (int, int) {
	if display.nativeSizeUnknown {
		return 0, 0
	}
	width, height, err := renderDimensions(display.size)
	if err != nil {
		return 0, 0
	}
	w, _ := strconv.Atoi(width)
	h, _ := strconv.Atoi(height)
	return w, h
}

func writeLinuxDisplay(data string, display displaySettings) error {
	width, height := displayPixels(display)
	skip := display.textureSkip
	if skip == "" {
		skip = "0"
	}
	idle := 0
	if display.idle {
		idle = 1
	}
	// supersample is the percent of the window the scene is drawn at (150 or 200), 0 for off (supersample.cpp).
	state := fmt.Sprintf("width=%d\nheight=%d\nmode=%s\nfps=%s\ntexture_skip=%s\neffects_off=%d\nidle=%d\nsupersample=%d\n",
		width, height, display.windowMode, display.fps, skip, display.effectsOff, idle, display.supersample)
	state += fmt.Sprintf("shadow_map=%d\nshadow_strength=%d\nshadow_detail=%d\n",
		display.shadowMap, display.shadowStrength, display.shadowDetail)
	state += "profile=" + display.colorProfile() + "\n"
	path := linuxDisplayFile(data)
	if err := os.WriteFile(path+".part", []byte(state), 0644); err != nil {
		return err
	}
	return os.Rename(path+".part", path)
}

var xrandrMode = regexp.MustCompile(`(?m)^\s+(\d+)x(\d+)\s.*?(\d+(?:\.\d+)?)\*`)

// parseXrandr finds the desktop's current mode in xrandr's listing, where the
// mode in use carries a star: "   1920x1080     60.00*+  59.94".
func parseXrandr(listing string) (int, int, int) {
	m := xrandrMode.FindStringSubmatch(listing)
	if m == nil {
		return 0, 0, 0
	}
	w, _ := strconv.Atoi(m[1])
	h, _ := strconv.Atoi(m[2])
	// Fractional modes such as 59.94 and 119.88 use nominal 60 and 120.
	// Truncation otherwise causes a slow periodic missed refresh.
	hz, _ := strconv.ParseFloat(m[3], 64)
	return w, h, int(hz + 0.5)
}

func linuxDisplayMode() (int, int, int) {
	if os.Getenv("DISPLAY") != "" {
		ctx, cancel := context.WithTimeout(context.Background(), time.Second)
		defer cancel()
		if out, err := exec.CommandContext(ctx, "xrandr", "--current").Output(); err == nil {
			if w, h, hz := parseXrandr(string(out)); w != 0 {
				return w, h, hz
			}
		}
	}
	// Without xrandr the kernel still lists each connected screen's modes,
	// its preferred one first, though not the refresh rate in use.
	screens, _ := filepath.Glob("/sys/class/drm/card*-*")
	for _, screen := range screens {
		if status, _ := os.ReadFile(filepath.Join(screen, "status")); strings.TrimSpace(string(status)) != "connected" {
			continue
		}
		modes, _ := os.ReadFile(filepath.Join(screen, "modes"))
		var w, h int
		if n, _ := fmt.Sscanf(string(modes), "%dx%d", &w, &h); n == 2 && w > 0 && h > 0 {
			return w, h, 0
		}
	}
	return 0, 0, 0
}

func readLinuxAssetPort(data string) (int, error) {
	path := filepath.Join(data, "server-ports.json")
	raw, err := os.ReadFile(path)
	if errors.Is(err, os.ErrNotExist) {
		return baseAssetPort, nil
	}
	if err != nil {
		return 0, err
	}
	var saved struct {
		AssetPort *json.Number `json:"assetPort"`
	}
	if json.Unmarshal(raw, &saved) != nil {
		return 0, fmt.Errorf("Invalid server port settings in %s", path)
	}
	if saved.AssetPort == nil {
		return baseAssetPort, nil
	}
	port, err := strconv.Atoi(saved.AssetPort.String())
	if err != nil || !validAssetPort(port) {
		return 0, errors.New("Enter a whole asset port from 8080 to 65535.")
	}
	return port, nil
}

// An unreadable setting counts as none, so the page can save a new one.
func savedLinuxAssetPort(data string) int {
	port, _ := readLinuxAssetPort(data)
	return port
}

func saveLinuxAssetPort(data string, port int) error {
	if !validAssetPort(port) {
		return errors.New("Enter a whole asset port from 8080 to 65535.")
	}
	if err := os.MkdirAll(data, 0755); err != nil {
		return err
	}
	path := filepath.Join(data, "server-ports.json")
	if err := os.WriteFile(path+".part", []byte(fmt.Sprintf(`{"assetPort": %d}`, port)), 0644); err != nil {
		return err
	}
	return os.Rename(path+".part", path)
}

func configureLinuxPorts(data, value string) error {
	show := func(port int) {
		offset := port - baseAssetPort
		fmt.Printf("Assets %d · Game %d · Accounts %d\n", port, 8003+offset, 3000+offset)
	}
	if value == "" {
		port, err := readLinuxAssetPort(data)
		if err != nil {
			return err
		}
		show(port)
		if info, err := os.Stdin.Stat(); err != nil || info.Mode()&os.ModeCharDevice == 0 {
			return nil
		}
		fmt.Print("Asset port (8080–65535), 'default' to reset, or Enter to keep: ")
		line, _ := bufio.NewReader(os.Stdin).ReadString('\n')
		if value = strings.TrimSpace(line); value == "" {
			return nil
		}
	}
	port := baseAssetPort
	if value == "default" {
		if err := os.Remove(filepath.Join(data, "server-ports.json")); err != nil && !errors.Is(err, os.ErrNotExist) {
			return err
		}
	} else {
		var err error
		if port, err = strconv.Atoi(value); err != nil {
			return errors.New("Enter a whole asset port from 8080 to 65535.")
		}
		if err = saveLinuxAssetPort(data, port); err != nil {
			return err
		}
	}
	fmt.Println("Saved for the next server start.")
	show(port)
	return nil
}

// Unity 2019 reads unity3d/unknown/unknown/prefs before it knows the
// product name on Linux. With a Global language the JP player can get
// stuck in Mama's News. Scope the override to the JP game process.
func japaneseUnityConfig(base string) (string, error) {
	const company = "SQUARE ENIX Co_,Ltd_ (JP)"
	cfg := filepath.Join(base, "reincomp-jp")
	unity := filepath.Join(cfg, "unity3d")
	old := filepath.Join(base, "unity3d")
	oldCompany := filepath.Join(old, company)
	if err := os.MkdirAll(unity, 0700); err != nil {
		return "", err
	}
	// A new installation must never inherit a Global account. Existing JP
	// players keep their local registration, progress and downloaded assets.
	if _, err := os.Stat(filepath.Join(oldCompany, "Nier Reincarnation", "Unity")); os.IsNotExist(err) {
		return cfg, nil
	} else if err != nil {
		return "", err
	}
	if err := os.Symlink(oldCompany, filepath.Join(unity, company)); err != nil && !os.IsExist(err) {
		return "", err
	}
	prefs := filepath.Join("unknown", "unknown", "prefs")
	dst := filepath.Join(unity, prefs)
	if _, err := os.Lstat(dst); err == nil {
		return cfg, nil
	} else if !os.IsNotExist(err) {
		return "", err
	}
	original, err := os.ReadFile(filepath.Join(old, prefs))
	if os.IsNotExist(err) {
		return cfg, nil
	}
	if err != nil {
		return "", err
	}
	// Unity serializes these two preferences as single-line strings.
	lang := regexp.MustCompile(`(?m)^[\t ]*<pref name="Current(System|Voice)Language" type="string">[^<]*</pref>\r?\n?`)
	if err := os.MkdirAll(filepath.Dir(dst), 0700); err != nil {
		return "", err
	}
	tmp, err := os.CreateTemp(filepath.Dir(dst), "prefs-*")
	if err != nil {
		return "", err
	}
	defer os.Remove(tmp.Name())
	_, err = tmp.Write(lang.ReplaceAll(original, nil))
	if err = errors.Join(err, tmp.Close()); err != nil {
		return "", err
	}
	// Publish atomically without replacing an already initialized profile.
	if err = os.Link(tmp.Name(), dst); err != nil && !os.IsExist(err) {
		return "", err
	}
	return cfg, nil
}
