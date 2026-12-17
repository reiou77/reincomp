// reincomp starts the native game: it prepares the player's own game APK on
// first run, starts Bunker's Lunar Tear server, then the game, and stops the
// server when the game closes.
//
// Folder layout, next to this program:
//
//	game/     bunker-game-bootstrap.exe and its DLLs (angle/, Firebase, gRPC)
//	server/   bunker-server.exe, from Bunker's releases
//	pods/     optional: what serves the Bunker's pages, shown in the game with Ctrl+B
//	*.apk     the player's game APK (any name)
//	data/     made here: the prepared APK, its libraries, saves and game storage
//
// Nothing of the game is part of this program.
package main

import (
	"archive/zip"
	"bufio"
	"context"
	"crypto/rand"
	"crypto/sha256"
	_ "embed"
	"encoding/hex"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"hash/crc32"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"sync"
	"time"
)

//go:embed VERSION
var embeddedVersion string

var version = strings.TrimSpace(embeddedVersion)

// Two settings in the APK's assets/bin/Data/globalgamemanagers change, one byte
// each; no code changes. Swappy (Android frame pacing) has nothing to pace
// against here, and -nosound switches audio off.
const settingsAsset = "assets/bin/Data/globalgamemanagers"

var settings = []struct {
	name     string
	offset   int
	old, new byte
}{
	{"AudioManager.m_DisableAudio", 223600, 0, 1},
	{"PlayerSettings.androidUseSwappy", 219900, 1, 0},
}

var libraries = []string{"libil2cpp.so", "libunity.so"}

// Lunar Tear always imports to this internal path, even when the original
// file is inputMasterName from the Japanese release.
const masterName = "20240404193219.bin.e"

func checkOriginals(apk, master string) error {
	if sum, err := fileSHA256(apk); err != nil || sum != gameAPK {
		return fmt.Errorf("This %s player requires its original 3.7.1 ARM64 APK. Rebuild the download with the matching game files.", gameRegion)
	}
	if sum, err := fileSHA256(master); err != nil || sum != originalMasterHash {
		return fmt.Errorf("This %s player requires the original %s.", gameRegion, inputMasterName)
	}
	return nil
}

func main() {
	if linuxPlayer {
		if e := linuxMain(os.Args[1:]); e != nil {
			fmt.Fprintln(os.Stderr, e.Error())
			os.Exit(1)
		}
		return
	}
	assets := flag.String("assets", "", "folder with the imported game files the server serves (default: data/assets)")
	fps := flag.String("fps", "", "frame rate target: a number or game (default: Bunker Display, otherwise 144 on the Windows player)")
	render := flag.String("render", "", "render size, such as 3840x2160 (default: the window's)")
	silent := flag.Bool("nosound", false, "turn the game's sound off")
	exportLogs := flag.String("export-logs", "", "write the diagnostic logs to a new .zip, then stop")
	exportSave := flag.String("export-save", "", "write a backup of the save to this .zip, then stop")
	importSave := flag.String("import-save", "", "replace the save with this backup (.zip, or a game.db), then stop")
	prepareOnly := flag.Bool("prepare", false, "prepare the game files, then stop")
	fullscreen := flag.Bool("fullscreen", false, "start the native player in borderless fullscreen")
	launcher := flag.Bool("launcher", false, "open Bunker before starting the game")
	var hosting hostFlag
	flag.Var(&hosting, "server", "serve the save to other devices on every network at asset port 8080 (-server=ADDRESS, -server=PORT or -server=ADDRESS:PORT for others), without the game, until closed")
	var names hostNames
	flag.Var(&names, "server-name", "with -server: another name this computer is reached by, for Pod Programs opened in a browser (repeatable)")
	flag.Parse()
	sound = !*silent
	self, e := os.Executable()
	if e == nil {
		var installed installation
		installed, e = playerInstallation(self)
		if e == nil {
			release := sync.OnceFunc(installed.close)
			defer release()
			if *exportLogs != "" {
				e = saveLogArchive(installed.root, *exportLogs)
				if e == nil {
					fmt.Println("Logs exported to", *exportLogs)
				}
			} else if *exportSave != "" || *importSave != "" {
				e = saves(installed.root, *exportSave, *importSave)
			} else if hosting != "" && hosting != "false" {
				*assets, e = windowsAssets(installed.root, filepath.Dir(self), *assets)
				if e == nil {
					// A portable EXE's folder is held no longer, so the same EXE can play on this server.
					release()
					e = hostServer(installed.root, *assets, string(hosting), names)
				}
			} else {
				e = run(installed.root, filepath.Dir(self), *assets, *fps, *render, *prepareOnly, *fullscreen, *launcher)
			}
		}
	}
	if e != nil {
		fmt.Fprintln(os.Stderr, "\n"+e.Error())
		// The portable player has no console, so a failure there needs its own window.
		if !*prepareOnly && showFailure(e.Error()) {
			os.Exit(1)
		}
		if !*prepareOnly && !parentConsole {
			fmt.Fprintln(os.Stderr, "\nPress Enter to close.")
			bufio.NewReader(os.Stdin).ReadString('\n')
		}
		os.Exit(1)
	}
}

// sound: the game's audio plays. Without it the APK is prepared with audio
// switched off and the game is muted.
var sound bool

func renderDimensions(value string) (string, string, error) {
	width, height, ok := strings.Cut(value, "x")
	w, ew := strconv.ParseUint(width, 10, 16)
	h, eh := strconv.ParseUint(height, 10, 16)
	if !ok || ew != nil || eh != nil || w == 0 || h == 0 {
		return "", "", fmt.Errorf("invalid render size %q, expected WIDTHxHEIGHT", value)
	}
	return width, height, nil
}

func run(root, resourceDir, assets, fps, render string, prepareOnly, fullscreen, showLauncher bool) error {
	var e error
	data := filepath.Join(root, "data")
	fmt.Printf("re[in]comp %s\n", version)
	game := filepath.Join(root, "game", "bunker-game-bootstrap.exe")
	player := filepath.Join(root, "game", "WindowsPlayer.exe")
	_, nativeErr := os.Stat(player)
	desktop := nativeErr == nil
	if desktop {
		game = player
	}
	server := filepath.Join(root, "server", "bunker-server.exe")
	for _, f := range []string{game, server} {
		if _, e := os.Stat(f); e != nil {
			return fmt.Errorf("%s is missing. Unzip the whole release into one folder.", f)
		}
	}
	var apk, native string
	if !desktop {
		apk, native, e = prepare(root, data)
		if e != nil {
			return e
		}
	}
	if prepareOnly {
		fmt.Println("Game files are ready.")
		return nil
	}
	if !desktop && fps == "" {
		fps = "165"
	}
	if assets, e = windowsAssets(root, resourceDir, assets); e != nil {
		return e
	}
	var setup *resourceWindow
	view := filepath.Join(data, "bunker-view.json")
	// A server on another computer has the game files.
	readyFiles := resourcesReady(assets) || desktop && readLauncherPreferences(data).ServerHost != ""
	var offer windowsRelease
	if desktop && readyFiles && !showLauncher && !regularFile(filepath.Join(data, "manual-deploy")) {
		prefs := readLauncherPreferences(data)
		if regularFile(filepath.Join(data, "update-error.txt")) {
			showLauncher = true
		} else if regularFile(filepath.Join(root, "game", "resource-window.exe")) {
			offer = startupOffer(prefs, latestWindowsRelease)
			showLauncher = offer.Version != ""
		}
	}
	if !readyFiles || desktop && (showLauncher || regularFile(filepath.Join(data, "manual-deploy"))) {
		dump, master := resourceInputs(resourceDir, root)
		if desktop && regularFile(filepath.Join(root, "game", "resource-window.exe")) {
			setup, e = startLauncherWithOffer(root, server, assets, master, dump, readyFiles, false, nil, offer)
			if errors.Is(e, context.Canceled) {
				return nil
			}
			if e != nil {
				return e
			}
		} else if e = importArchive(context.Background(), server, assets, master, dump, func(s string) { fmt.Println(s) }); e != nil {
			return e
		}
	}
	return playSessions(root, data, assets, game, server, view, native, apk, fps, render, desktop, fullscreen, setup)
}

// playSessions serves and plays until the game or the launcher window closes.
// Stopping Lunar Tear from the launcher ends one session and waits for the next.
func playSessions(root, data, assets, game, server, view, native, apk, fps, render string, desktop, fullscreen bool, setup *resourceWindow) error {
	var e error
	defer func() {
		if setup != nil {
			setup.close()
		}
	}()
	for {
		if setup != nil {
			select {
			case <-setup.done:
				return nil
			case <-setup.restart:
				return nil
			case <-setup.stopServices:
				// Only Exit can request a stop before Lunar Tear has started.
				return nil
			case <-setup.startServices:
				setup.mu.Lock()
				assets = setup.assetRoot
				setup.mu.Unlock()
			}
		}
		err := serveAndPlay(root, data, assets, game, server, view, native, apk, fps, render, desktop, fullscreen, setup)
		var conflict busyServerPort
		if desktop && errors.As(err, &conflict) {
			// Auto deploy may have skipped the Windows launcher. A direct Linux
			// start can be headless or explicitly requested with --no-launcher.
			if setup == nil {
				if linuxPlayer {
					return fmt.Errorf("%w\nYou can also run ./Play.sh --server-ports.", conflict)
				}
				if !regularFile(at(root).window) {
					return err
				}
				setup, e = startLauncher(root, server, assets, "", "", true, false, nil)
				if e != nil {
					return errors.Join(err, e)
				}
			}
			setup.startBlocked(conflict)
			continue
		}
		// The in-game menu lives inside Unity. Restore a standalone launcher
		// to show update progress or allow file changes after a manual stop.
		if errors.Is(err, errReturnToLauncher) {
			var update *launcherUpdate
			errors.As(err, &update)
			if setup != nil {
				setup.close()
				setup = nil
			}
			if linuxPlayer && !regularFile(at(root).window) {
				// Without the window helper there is no launcher to return to.
				if update != nil {
					return linuxTerminalUpdate(root, update)
				}
				return nil
			}
			ready := resourcesReady(assets) || readLauncherPreferences(data).ServerHost != ""
			setup, e = startLauncher(root, server, assets, "", "", ready, false, update)
			if e != nil {
				return e
			}
			continue
		}
		// A saved server host that cannot be reached can be changed or cleared in the
		// launcher window. Linux plays without it unless it was open.
		if errors.As(err, new(serverHostError)) && (setup != nil || !linuxPlayer) {
			if setup != nil {
				setup.close()
			}
			if setup, e = startLauncher(root, server, assets, "", "", true, false, nil); e != nil {
				return err
			}
			setup.mu.Lock()
			setup.status = err.Error()
			setup.mu.Unlock()
			continue
		}
		if !errors.Is(err, errStoppedFromLauncher) {
			return err
		}
		setup.servicesStopped()
	}
}

var errStoppedFromLauncher = errors.New("Lunar Tear stopped from the launcher")
var errReturnToLauncher = errors.New("return to the launcher after stopping the game")

func serveAndPlay(root, data, assets, game, server, view, native, apk, fps, render string, desktop, fullscreen bool, setup *resourceWindow) (result error) {
	// The Bunker's pages (Pod Programs) are served when the pods folder is there.
	l := at(root)
	host := ""
	if desktop { // as the asset port, for the desktop players
		host = readLauncherPreferences(data).ServerHost
	}
	assetPort := defaultWindowsAssetPort
	if desktop {
		assetPort = readLauncherPreferences(data).AssetPort
	}
	if override, ok := os.LookupEnv("REINCOMP_BUNKER_PORT_OFFSET"); ok && l.linux {
		offset, err := strconv.Atoi(override)
		if err != nil || !validAssetPort(baseAssetPort+offset) {
			return errors.New("Invalid Bunker port offset")
		}
		assetPort = baseAssetPort + offset
	}
	// Without a host, a Bunker server for other devices running from this installation is played on.
	hosted := false
	if desktop && host == "" {
		if at, port, ok := hostedHere(data); ok {
			host, assetPort, hosted = at, port, true
		}
	}
	// Leave a live session's logs and Pod Programs endpoint alone when
	// another copy of the launcher tries to start on the same ports.
	if desktop && host == "" {
		if err := checkLocalPorts(assetPort); err != nil {
			return err
		}
	}
	keepPreviousRun(l.logFolders(root)...)
	os.Remove(view)
	if host == "" {
		if err := installBundledNotices(root, assets); err != nil {
			return err
		}
	}
	pods := l.pods
	if _, e := os.Stat(filepath.Join(pods, "app", "desktop_runtime.py")); e != nil {
		if desktop {
			return errors.New("The packaged Bunker pages are missing.")
		}
		pods = ""
	}
	if pods != "" && host == "" {
		if err := l.migrateStoryEnemies(assets); err != nil {
			return err
		}
	}

	fmt.Println("Starting the server...")
	portOffset := strconv.Itoa(assetPort - baseAssetPort)
	log, e := os.Create(filepath.Join(data, "server.log"))
	if e != nil {
		return e
	}
	defer log.Close()
	token := ""
	if pods != "" {
		secret := make([]byte, 24)
		if _, e := rand.Read(secret); e != nil {
			return e
		}
		token = hex.EncodeToString(secret)
	}
	control := make(chan string, 1)
	if host != "" {
		// The players reach it on this computer's ports, as they would this computer's server:
		// Bunker's forwarder takes them, for this session at the asset port the server answers on.
		port, stop, err := playOn(l, server, host, assetPort, log)
		if err != nil {
			fmt.Fprintln(log, err)
			if hosted { // something else answers at -server's note: the next start is this computer's own
				os.Remove(hostedFile(data))
				return err
			}
			return serverHostError{err} // the saved server host
		}
		defer stop()
		assetPort, portOffset = port, strconv.Itoa(port-baseAssetPort)
		fmt.Fprintf(log, "Playing on the Bunker server at %s (port offset %s).\n", host, portOffset)
		if setup != nil {
			setup.mu.Lock()
			setup.checkHost, setup.checkPort = host, assetPort
			setup.mu.Unlock()
		}
		defer func() {
			if update, ok := result.(*launcherUpdate); ok {
				// This computer has no server for the update to wait for.
				go func() { update.serverDone <- nil }()
			}
		}()
	} else {
		serve := exec.Command(server, "-data", filepath.Join(data, l.serverLeaf), "-assets", assets, "-port-offset", portOffset, "-stdin")
		hideHelperWindow(serve)
		if pods != "" {
			serve.Args = append(serve.Args, "-control", "127.0.0.1:0")
			serve.Env = append(os.Environ(), "BUNKER_CONTROL_TOKEN="+token)
		}
		hold, e := serve.StdinPipe() // closing it stops the server, also when this program dies
		if e != nil {
			return e
		}
		out, e := serve.StdoutPipe()
		if e != nil {
			return e
		}
		serve.Stderr = log
		if e := serve.Start(); e != nil {
			return fmt.Errorf("The server did not start: %v", e)
		}
		defer func() {
			hold.Close()
			if update, ok := result.(*launcherUpdate); ok {
				// Reopen the launcher immediately so it can show which service
				// is still stopping. The updater waits for the actual process exit.
				go func() { update.serverDone <- serve.Wait() }()
			} else {
				serve.Wait()
			}
		}()
		ready := make(chan string, 1)
		go func() {
			lines := bufio.NewReader(out)
			line, _ := lines.ReadString('\n')
			ready <- line
			if pods != "" { // the second line names the control endpoint
				var answer struct{ Control string }
				line, _ = lines.ReadString('\n')
				json.Unmarshal([]byte(line), &answer)
				control <- answer.Control
			}
			io.Copy(io.Discard, out)
		}()
		select {
		case line := <-ready:
			if !strings.Contains(line, "\"game\"") {
				return localServerFailure(log.Name(), l.linux)
			}
		case <-time.After(3 * time.Minute):
			return fmt.Errorf("The server took too long to start. See %s.", log.Name())
		}
	}

	var session *playerSession
	if desktop && pods != "" {
		session, e = openPlayerSession(token)
		if e != nil {
			return e
		}
		defer session.close()
		// The Linux player starts its own converter (tools/bundle_worker.py).
		if !l.linux {
			// Unity needs the converter even if the optional Pod Programs fail to start.
			stopConverter, err := startBundleConverter(root, data)
			if err != nil {
				return fmt.Errorf("start Windows asset converter: %w", err)
			}
			defer stopConverter()
		}
	}
	if pods != "" && host == "" {
		var address string
		select {
		case address = <-control:
		case <-time.After(30 * time.Second):
		}
		stop := servePods(root, pods, data, assets, token, address, view, session, setup)
		defer stop()
		if setup != nil {
			setup.mu.Lock()
			setup.checkURL, setup.checkToken = address, token
			setup.mu.Unlock()
		}
	} else if pods != "" {
		// Pod Programs run beside the server, on 8090 plus the port offset, forwarded from here. The game
		// wants a token in the file; the server's pages ask for none.
		address := "http://127.0.0.1:" + strconv.Itoa(assetPort-baseAssetPort+8090)
		if err := setup.publishProgram(data, view, address, token); err != nil {
			return err
		}
		defer setup.removeProgram(view)
	}
	if setup != nil {
		// Pre-game editor requests may pause/resume Lunar Tear or change display
		// settings. The player starts only through the launcher's Deploy action.
		setup.servicesStarted()
		for waiting := true; waiting; {
			select {
			case <-setup.done:
				return nil
			case <-setup.stopServices:
				return setup.stopped(errStoppedFromLauncher, nil)
			case <-setup.deploy:
				if strings.Contains(host, "~") && !regularFile(filepath.Join(l.serverData(), "remote-player.ready")) {
					setup.openPlayerLogin()
					continue
				}
				waiting = false
			case request := <-session.requests:
				request.result <- nil
			}
		}
	}

	// The Display and Controller of a server on another computer are kept apart from this computer's.
	settings := data
	if host != "" {
		settings = remoteData(data) // written by Bunker's forwarder (playOn)
		if setup != nil {
			// Once more, for what was changed in the server's Pod Programs before Deploy: through the forwarder.
			if again, err := startForwarder(l, server, "127.0.0.1", assetPort, log); err == nil {
				again()
			} else {
				fmt.Fprintf(log, "Display and Controller from the Bunker server: %v. The last ones are used.\n", err)
			}
		}
	}

	var octoLibrary string
	if desktop && host == "" {
		helper := filepath.Join(root, "game", "octo_cache.py")
		if regularFile(helper) {
			// Keep another launcher for this install from replacing a cache entry
			// between the player's private-write check and opening its descriptor.
			cacheLock, err := lockResourceFiles(data)
			if err != nil {
				return fmt.Errorf("Could not lock this player's game cache: %w", err)
			}
			defer cacheLock.Close()
			var closed, stop <-chan struct{}
			if setup != nil {
				closed, stop = setup.done, setup.stopServices
				setup.mu.Lock()
				setup.status = "Checking game files for cache sharing…"
				setup.mu.Unlock()
			}
			// A direct start has no launcher window. Show the check there if it takes a while.
			notice := newProgressNotice(2*time.Second, openProgressWindow)
			if setup != nil {
				notice.finish()
			}
			defer notice.finish()
			notice.update("Checking game files for cache sharing…")
			cacheArgs := []string{"-I", "-B", "-X", "utf8", helper, data, assets}
			if !l.linux {
				cacheArgs = append(cacheArgs, "--on-demand")
			}
			cache := exec.Command(filepath.Join(root, "pods", "python", "python.exe"), cacheArgs...)
			hideHelperWindow(cache)
			cache.Stderr = log
			started := time.Now()
			lines, err := cache.StdoutPipe()
			if err == nil {
				err = cache.Start()
			}
			if err != nil {
				fmt.Fprintln(log, "Octo cache preparation:", err)
			} else {
				ready := make(chan bool, 1)
				finished := make(chan struct{})
				go func() {
					// Wait closes the pipe, so read every line first.
					output := bufio.NewScanner(lines)
					indexing := false
					for output.Scan() {
						if output.Text() == "Octo library indexing" {
							if !indexing {
								indexing = true
								ready <- true
							}
							continue
						}
						status, ok := cacheProgress(output.Text())
						if !ok {
							fmt.Fprintln(log, output.Text())
						} else if setup != nil {
							setup.mu.Lock()
							setup.status = status
							setup.mu.Unlock()
						} else {
							notice.update(status)
						}
					}
					if err := cache.Wait(); err != nil {
						fmt.Fprintln(log, "Octo cache preparation:", err)
					}
					if !indexing {
						ready <- false
					}
					close(finished)
				}()
				defer func() {
					select {
					case <-finished:
					default:
						_ = cache.Process.Kill()
						<-finished
					}
				}()
				// Indexing only reads the import and publishes launcher-owned files.
				// Older helpers modify the live cache and must finish before play.
				select {
				case share := <-ready:
					if share {
						octoLibrary, _ = filepath.Abs(assets)
					}
				case <-closed:
					return nil
				case <-stop:
					return setup.stopped(errStoppedFromLauncher, nil)
				}
				fmt.Fprintf(log, "Octo cache sharing preparation took %s before player startup\n", time.Since(started).Round(time.Millisecond))
			}
			// The game window comes next. The deferred call covers the early returns above.
			notice.finish()
			if setup != nil && !l.linux {
				setup.mu.Lock()
				setup.status = "Starting the game…"
				setup.mu.Unlock()
			}
		}
	}
	if l.linux {
		// The first start makes the Unity player's data from the APK.
		var report func(string)
		if setup != nil {
			report = func(s string) { setup.mu.Lock(); setup.status = s; setup.mu.Unlock() }
		}
		if game, e = prepareLinuxPlayer(root, report); e != nil {
			return e
		}
	}
	menu := setup
	if desktop && menu == nil {
		menu, e = startLauncher(root, server, assets, "", "", true, true, nil)
		if e != nil {
			return e
		}
		defer menu.close()
	}
	fmt.Println("Starting the game...")
	dir := filepath.Dir(game)
	args := []string{native, apk, filepath.Join(data, "storage"),
		"--frame-gate", "1280", "720", filepath.Join(dir, "angle"),
		"--mute-audio", "--collector-delivery", "--first-frame",
		"--firebase-app-dll", filepath.Join(dir, "FirebaseCppApp-9_6_0.dll"),
		"--run-until-close", "--quiet-trace",
		"--target-fps", fps, "--server-profile",
		"--grpc-native", filepath.Join(dir, "grpc_csharp_ext.x64.dll")}
	if sound {
		args = append(args, "--sound")
	}
	if render != "" {
		args = append(args, "--render-size", render)
	}
	if pods != "" {
		args = append(args, "--bunker-view", filepath.Join(pods, "WebView2Loader.dll"), view, filepath.Join(data, "webview"))
	}
	gameLog, e := os.Create(filepath.Join(data, "game.log"))
	if e != nil {
		return e
	}
	defer gameLog.Close()
	// The renderer of the latest start, for the crash fallback below.
	var started displaySettings
	makePlayer := func() (*exec.Cmd, error) {
		cmd := exec.Command(game, args...)
		if l.linux {
			display, err := savedDisplay(settings, fps, render)
			if err != nil {
				return nil, err
			}
			started = display
			logRenderer(gameLog, display)
			if err := writeLinuxDisplay(data, display); err != nil {
				return nil, err
			}
			cmd = linuxCommand(game, root, data, view, menu.homeURL, menu.input != nil, display)
			if gameRegion == "jp" {
				base, err := os.UserConfigDir()
				if err != nil {
					return nil, err
				}
				cfg, err := japaneseUnityConfig(base)
				if err != nil {
					return nil, fmt.Errorf("preparing Japanese game preferences: %w", err)
				}
				cmd.Env = append(cmd.Env, "XDG_CONFIG_HOME="+cfg)
			}
			if setup != nil {
				if display.windowMode == "borderless" {
					setup.send("borderless")
				} else {
					setup.send("windowed")
				}
			}
		} else if desktop {
			display, err := savedDisplay(settings, fps, render)
			if err != nil {
				return nil, err
			}
			maximized := false
			if fullscreen {
				display.windowMode = "borderless"
			}
			windowSize := display.size
			// The resolution of a server on another computer is not this window's last size.
			if setup == nil && render == "" && host == "" {
				if size, max := previousWindowSize(data); size != "" {
					windowSize, maximized = size, max
				}
			}
			cmd, err = desktopCommand(game, root, data, display, windowSize)
			if err != nil {
				return nil, err
			}
			if err = placeSoftwareRenderer(dir, display.software); err != nil {
				return nil, err
			}
			started = display
			logRenderer(gameLog, display)
			cmd.Env = append(cmd.Env, "REINCOMP_LAUNCHER_URL="+menu.homeURL)
			if !sound {
				cmd.Args = append(cmd.Args, "-nosound")
				cmd.Env = append(cmd.Env, "REINCOMP_MUTE_AUDIO=1")
			}
			if setup != nil {
				if display.windowMode == "borderless" {
					setup.send("borderless")
				} else {
					setup.send("windowed")
				}
				cmd.Args = append(cmd.Args, "-parentHWND", setup.handle, "delayed")
				cmd.Env = append(cmd.Env, "REINCOMP_WINDOW_PARENT="+setup.handle)
			} else if maximized {
				cmd.Env = append(cmd.Env, "REINCOMP_WINDOW_MAXIMIZED=1")
			}
		}
		cmd.Env = append(cmd.Environ(), "REINCOMP_BUNKER_PORT_OFFSET="+portOffset)
		var plugins, bundles string
		if desktop && host == "" {
			plugins, bundles = playerMods(data, gameLog)
			cmd.Env = append(cmd.Env, "REINCOMP_LOCAL_STORIES=1")
		}
		cmd.Env = append(cmd.Env, "REINCOMP_NATIVE_MODS="+plugins, "REINCOMP_MOD_BUNDLES="+bundles)
		if host != "" {
			cmd.Env = append(cmd.Env, "REINCOMP_CONTROLLER_CONF="+filepath.Join(settings, "pods", "controller.conf"))
			if strings.Contains(host, "~") {
				cmd.Env = append(cmd.Env, "REINCOMP_PLAY_REMOTE=1")
			}
		}
		if desktop && !l.linux {
			cmd.Env = append(cmd.Env, "REINCOMP_OCTO_LIBRARY="+octoLibrary)
		}
		cmd.Stdout, cmd.Stderr = gameLog, gameLog
		if !l.linux { // the Linux player runs in its prepared folder
			cmd.Dir = dir
		}
		return cmd, nil
	}
	if session != nil {
		if setup != nil {
			session.started = func(pid int) { setup.send("player " + strconv.Itoa(pid)) }
			session.windowClosed = setup.done
		} else if l.linux && menu.input != nil {
			// The helper shows the pane over this game.
			session.started = func(pid int) { menu.send("player " + strconv.Itoa(pid)) }
		}
		session.applyDisplay = func(pid int, resize bool) error {
			display, err := savedDisplay(settings, fps, render)
			if err != nil {
				return err
			}
			if l.linux {
				// The game library reads the file again when it changes.
				return writeLinuxDisplay(data, display)
			}
			return applyPlayerDisplay(pid, display, resize)
		}
		e = session.play(makePlayer, menu)
		if errors.Is(e, errReturnToLauncher) {
			return e
		}
	} else {
		cmd, err := makePlayer()
		if err != nil {
			return err
		}
		e = cmd.Run()
	}
	if desktop && !l.linux {
		if err := removeSoftwareRenderer(dir); err != nil {
			fmt.Fprintf(io.MultiWriter(gameLog, os.Stdout), "reincomp: %v\n", err)
		}
	}
	if e != nil {
		// The Windows player sends its own output to runtime.log beside it,
		// so game.log holds only the launcher's lines.
		stoppedLog := gameLog.Name()
		if runtimeLog := filepath.Join(dir, "runtime.log"); desktop && !l.linux && regularFile(runtimeLog) {
			stoppedLog = runtimeLog
		}
		stopped := gameStopped(e, processExitCode, stoppedLog)
		// The renderer on a Bunker server host is the server's to change.
		if (desktop || l.linux) && host == "" && !errors.Is(e, errReturnToLauncher) {
			if note, ok := softwareAfterStartCrash(data, started, e, gameLog); ok {
				return fmt.Errorf("%w\n\n%s", stopped, note)
			}
		}
		return stopped
	}
	return nil
}

func installBundledNotices(root, assets string) error {
	if linuxPlayer {
		return linkLinuxNotices(root, assets)
	}
	source := filepath.Join(root, "game", "notices.zip")
	dest := filepath.Join(assets, "notices", "notices.zip")
	if !regularFile(source) || regularFile(dest) {
		return nil
	}
	if err := os.MkdirAll(filepath.Dir(dest), 0755); err != nil {
		return err
	}
	in, err := os.Open(source)
	if err != nil {
		return err
	}
	defer in.Close()
	temp, err := os.CreateTemp(filepath.Dir(dest), ".notices-")
	if err != nil {
		return err
	}
	defer os.Remove(temp.Name())
	_, err = io.Copy(temp, in)
	if err = errors.Join(err, temp.Close()); err != nil {
		return err
	}
	return os.Rename(temp.Name(), dest)
}

func startBundleConverter(root, data string) (func(), error) {
	cmd := exec.Command(filepath.Join(root, "pods", "python", "python.exe"), "-I", "-B", "-X", "utf8",
		filepath.Join(root, "game", "desktop_bundles.py"), data)
	hideHelperWindow(cmd)
	log, err := os.Create(filepath.Join(data, "bundle-converter.log"))
	if err != nil {
		return nil, err
	}
	cmd.Stderr = log
	input, err := cmd.StdinPipe()
	if err != nil {
		log.Close()
		return nil, err
	}
	if err := cmd.Start(); err != nil {
		input.Close()
		log.Close()
		return nil, err
	}
	done := make(chan struct{})
	go func() {
		if err := cmd.Wait(); err != nil {
			fmt.Fprintln(log, err)
		}
		log.Close()
		close(done)
	}()
	return func() {
		input.Close()
		select {
		case <-done:
		case <-time.After(5 * time.Second):
			cmd.Process.Kill()
			<-done
		}
	}, nil
}

// servePods starts the Bunker's pages (Pod Programs) beside the server and
// writes where they are to STATE, which the game reads when Ctrl+B is pressed:
// {"url","token","theme"}, or {"error"} when they did not start. The game does not
// wait for it. The returned function stops the pages.
func servePods(root, pods, data, assets, token, url, state string, session *playerSession, setup *resourceWindow) func() {
	fail := func(text string) {
		b, _ := json.Marshal(map[string]string{"error": text + " See pods.log in the data folder."})
		if os.WriteFile(state+".part", b, 0o600) == nil {
			os.Rename(state+".part", state)
		}
	}
	l := at(root)
	master := originalMaster(root, data, assets)
	if url == "" {
		fail("The Bunker did not start: the server has no control endpoint.")
		return func() {}
	}
	services := filepath.Join(l.scripts, "desktop_services.py")
	if _, e := os.Stat(services); e != nil {
		services = filepath.Join(pods, "app", "desktop_runtime.py")
	}
	args := []string{"--data", filepath.Join(data, l.serverLeaf), "--assets", assets, "--tools", filepath.Join(data, "pods"),
		"--control", url, "--original-master", master}
	if l.linux {
		// The Linux player has the controller's direct buttons and keys: Pod Programs shows
		// its Controller page for Linux. (On Windows desktop_services.py says so itself.)
		args = append(args, "--controller", "linux")
	}
	run := l.podsPython(services, args...)
	hideHelperWindow(run)
	run.Dir = filepath.Join(pods, "app")
	run.Env = append(os.Environ(), "BUNKER_CONTROL_TOKEN="+token)
	if session != nil {
		run.Env = append(run.Env, "REINCOMP_PLAYER_CONTROL="+session.url)
	}
	hold, e1 := run.StdinPipe() // closing it stops the pages, also when this program dies
	out, e2 := run.StdoutPipe()
	log, e3 := os.Create(filepath.Join(data, "pods.log"))
	if e := errors.Join(e1, e2, e3); e != nil {
		fail("The Bunker did not start: " + e.Error() + ".")
		return func() {}
	}
	run.Stderr = log
	if e := run.Start(); e != nil {
		log.Close()
		fail("The Bunker did not start: " + e.Error() + ".")
		return func() {}
	}
	go func() {
		var answer struct{ URL, Token string }
		if session != nil {
			defer close(session.editorGone)
		}
		line, _ := bufio.NewReader(out).ReadString('\n')
		if json.Unmarshal([]byte(line), &answer) != nil || answer.URL == "" {
			fail("The Bunker did not start.")
		} else if err := setup.publishProgram(data, state, answer.URL, answer.Token); err != nil {
			fail("The Bunker could not write the editor settings.")
		}
		io.Copy(io.Discard, out)
	}()
	return func() {
		hold.Close()
		done := make(chan struct{})
		go func() { run.Wait(); close(done) }()
		select {
		case <-done:
		case <-time.After(5 * time.Second):
			run.Process.Kill()
			<-done
		}
		log.Close()
		setup.removeProgram(state)
	}
}

// originalMaster is the master data as the player supplied it, which Pod Programs keeps to start changes from.
func originalMaster(root, data, assets string) string {
	master := filepath.Join(data, "original-master.bin.e")
	if linuxPlayer {
		// The master data beside Play.sh is the patched one. Without the
		// original, the Patcher asks for it.
		if master = filepath.Join(root, "original-master.bin.e"); !regularFile(master) {
			master = ""
		}
	} else {
		if _, e := os.Stat(master); e != nil {
			master = filepath.Join(root, inputMasterName)
		}
		if _, e := os.Stat(master); e != nil {
			master = filepath.Join(assets, "assets", "release", masterName)
		}
	}
	return master
}

// saves keeps or restores the player's save with the server's own commands
// (bunker-server saves). The backup is the phone app's format, so a save
// moves between a phone and this computer either way.
func saves(root, exportTo, importFrom string) error {
	l := at(root)
	server, data := l.server, l.serverData()
	arguments := []string{"saves", "export", "-data", data, "-out", exportTo}
	if importFrom != "" {
		arguments = []string{"saves", "import", "-data", data, "-from", importFrom}
	}
	out, e := exec.Command(server, arguments...).CombinedOutput()
	if e != nil {
		return fmt.Errorf("%s", strings.TrimSpace(strings.TrimPrefix(strings.TrimSpace(string(out)), "bunker-server: ")))
	}
	if importFrom != "" {
		if l.linux {
			fmt.Println("The save was restored. The one it replaced is kept in " + data + ".before-import.")
		} else {
			fmt.Println("The save was restored. The one it replaced is kept in data\\server.before-import.")
		}
	} else {
		fmt.Println("The save was written to " + exportTo)
	}
	return nil
}

func regularFile(path string) bool {
	info, err := os.Stat(path)
	return err == nil && info.Mode().IsRegular()
}

func resourcesReady(assets string) bool {
	return regularFile(filepath.Join(assets, "assets", "release", masterName)) && revisionReady(assets)
}

// revisionReady reports the Android revision catalog and its two file trees.
func revisionReady(assets string) bool {
	base := filepath.Join(assets, "assets", "revisions", "0")
	for _, leaf := range []string{"", "android"} {
		revision := filepath.Join(base, leaf)
		bundles, e1 := os.Stat(filepath.Join(revision, "assetbundle"))
		resources, e2 := os.Stat(filepath.Join(revision, "resources"))
		if e1 == nil && e2 == nil && bundles.IsDir() && resources.IsDir() && regularFile(filepath.Join(revision, "list.bin")) &&
			(regularFile(filepath.Join(revision, "info.json")) || regularFile(filepath.Join(base, "info.json"))) {
			return true
		}
	}
	return false
}

func locateResources(root, resourceDir string) string {
	local := filepath.Join(root, "data", "assets")
	// Never pick up another edition's writable master beside a JP download.
	// Shared revision folders can still be selected in the resource picker.
	if gameRegion == "jp" {
		return local
	}
	for _, dir := range []string{local, filepath.Join(resourceDir, "data", "assets"), filepath.Join(resourceDir, "assets"), resourceDir} {
		if resourcesReady(dir) {
			return dir
		}
	}
	return local
}

func resourceInputs(resourceDir, root string) (string, string) {
	first := func(patterns ...string) string {
		for _, pattern := range patterns {
			if found, _ := filepath.Glob(filepath.Join(resourceDir, pattern)); len(found) > 0 {
				return found[0]
			}
		}
		return ""
	}
	dump, master := first("resource_dump*.7z", "resource_dump*.zip"), first(inputMasterName)
	if dump == "" {
		// An unambiguously named archive can also sit beside the downloaded EXE.
		var found []string
		files, _ := os.ReadDir(resourceDir)
		for _, file := range files {
			name := strings.ToLower(file.Name())
			// A support ZIP beside the player is never an Android resource dump.
			if name == "reincomp-webview2-x64.zip" || name == "reincomp-logs.zip" || strings.HasPrefix(name, "reincomp-logs-") {
				continue
			}
			ext := filepath.Ext(name)
			if !file.IsDir() && (ext == ".7z" || ext == ".zip") {
				found = append(found, file.Name())
			}
		}
		if len(found) == 1 {
			dump = filepath.Join(resourceDir, found[0])
		}
	}
	if packaged := filepath.Join(root, "data", "import-master.bin.e"); regularFile(packaged) {
		master = packaged
	}
	return dump, master
}

func importArchive(ctx context.Context, server, assets, master, dump string, progress func(string)) error {
	if !regularFile(dump) || !regularFile(master) {
		return fmt.Errorf("Put these two files next to this program, then start it again:\n  %s (the master data)\n  resource_dump_android.7z (the resource dump)\nOr pass a folder that already holds the imported game files with -assets.", inputMasterName)
	}
	progress("Importing " + filepath.Base(dump))
	args := []string{"import", "-assets", assets, "-dump", dump}
	if filepath.Clean(master) != filepath.Join(assets, "assets", "release", masterName) {
		args = append(args, "-master", master)
	}
	run := exec.CommandContext(ctx, server, args...)
	hideHelperWindow(run)
	out, e := run.StdoutPipe()
	if e != nil {
		return e
	}
	var problem strings.Builder
	run.Stderr = &problem
	if e := run.Start(); e != nil {
		return e
	}
	lines := bufio.NewScanner(out)
	for lines.Scan() {
		var state struct {
			Step        string
			Done, Total int64
		}
		if json.Unmarshal(lines.Bytes(), &state) == nil && state.Total > 0 {
			progress(fmt.Sprintf("Importing %s · %d%%", filepath.Base(dump), state.Done*100/state.Total))
		}
	}
	if e := run.Wait(); e != nil {
		if ctx.Err() != nil {
			return ctx.Err()
		}
		return fmt.Errorf("The game files were not imported: %s", strings.TrimSpace(problem.String()))
	}
	if !resourcesReady(assets) {
		return errors.New("The imported resources are missing the Android revision catalog or master data.")
	}
	return nil
}

// prepare makes data/game.apk and data/native from the player's APK, once.
func prepare(root, data string) (apk, native string, e error) {
	apk, native = filepath.Join(data, "game.apk"), filepath.Join(data, "native")
	done := filepath.Join(data, "prepared")
	if sound {
		apk, done = filepath.Join(data, "game-sound.apk"), filepath.Join(data, "prepared-sound")
	}
	if _, e := os.Stat(done); e == nil {
		return apk, native, nil
	}
	found, _ := filepath.Glob(filepath.Join(root, "*.apk"))
	var source string
	for _, f := range found {
		fmt.Printf("Checking %s...\n", filepath.Base(f))
		if sum, e := fileSHA256(f); e == nil && sum == gameAPK {
			source = f
			break
		}
	}
	if source == "" {
		return "", "", fmt.Errorf("Put your game APK next to this program.\nIt must be the version this port was made from (SHA-256 %s).", gameAPK)
	}
	fmt.Println("Preparing the game files (once)...")
	if e := os.MkdirAll(native, 0o755); e != nil {
		return "", "", e
	}
	in, e := zip.OpenReader(source)
	if e != nil {
		return "", "", e
	}
	defer in.Close()
	temp := apk + ".part"
	file, e := os.Create(temp)
	if e != nil {
		return "", "", e
	}
	out := zip.NewWriter(file)
	fail := func(e error) (string, string, error) { file.Close(); os.Remove(temp); return "", "", e }
	patched, extracted := false, 0
	for _, entry := range in.File {
		if entry.Name == settingsAsset {
			content, e := readEntry(entry)
			if e != nil {
				return fail(e)
			}
			for _, s := range settings {
				if sound && s.name == "AudioManager.m_DisableAudio" {
					continue
				}
				if s.offset >= len(content) || content[s.offset] != s.old {
					return fail(fmt.Errorf("%s is not where it is in the supported game version", s.name))
				}
				content[s.offset] = s.new
			}
			// Stored, not compressed: the prepared APK is then the same bytes whatever
			// wrote it, and the game checks its hash.
			header := entry.FileHeader
			header.Method = zip.Store
			header.Flags &^= 0x8
			header.CRC32 = crc32.ChecksumIEEE(content)
			header.CompressedSize64, header.UncompressedSize64 = uint64(len(content)), uint64(len(content))
			w, e := out.CreateRaw(&header)
			if e == nil {
				_, e = w.Write(content)
			}
			if e != nil {
				return fail(e)
			}
			patched = true
			continue
		}
		for _, name := range libraries {
			if entry.Name == "lib/arm64-v8a/"+name {
				content, e := readEntry(entry)
				if e == nil {
					e = os.WriteFile(filepath.Join(native, name), content, 0o644)
				}
				if e != nil {
					return fail(e)
				}
				extracted++
			}
		}
		// Every other entry is copied as it is stored, without recompressing.
		raw, e := entry.OpenRaw()
		if e != nil {
			return fail(e)
		}
		w, e := out.CreateRaw(&entry.FileHeader)
		if e == nil {
			_, e = io.Copy(w, raw)
		}
		if e != nil {
			return fail(e)
		}
	}
	if !patched || extracted != len(libraries) {
		return fail(errors.New("The APK lacks the game's settings or libraries."))
	}
	if e := out.Close(); e != nil {
		return fail(e)
	}
	if e := file.Close(); e != nil {
		return fail(e)
	}
	if e := os.Rename(temp, apk); e != nil {
		return "", "", e
	}
	return apk, native, os.WriteFile(done, []byte(gameAPK+"\n"), 0o644)
}

func readEntry(entry *zip.File) ([]byte, error) {
	r, e := entry.Open()
	if e != nil {
		return nil, e
	}
	defer r.Close()
	return io.ReadAll(r)
}

func fileSHA256(path string) (string, error) {
	f, e := os.Open(path)
	if e != nil {
		return "", e
	}
	defer f.Close()
	h := sha256.New()
	if _, e := io.Copy(h, f); e != nil {
		return "", e
	}
	return hex.EncodeToString(h.Sum(nil)), nil
}

// cacheProgress turns a "progress <percent>" line from octo_cache.py into the
// launcher's status text. Other output belongs in the log.
func cacheProgress(line string) (string, bool) {
	number, found := strings.CutPrefix(line, "progress ")
	percent, err := strconv.Atoi(number)
	if !found || err != nil || percent < 0 || percent > 100 {
		return "", false
	}
	return fmt.Sprintf("Checking game files for cache sharing · %d%%", percent), true
}

// showFailure reports a startup failure in a window when the launcher has no
// console to print it in. It returns false when the console already shows it.
var showFailure = func(string) bool { return false }

// parentConsole: the windowed launcher was started from a terminal and writes
// there (console_windows.go). That terminal reads its own input, so a failure
// does not wait for Enter.
var parentConsole bool
