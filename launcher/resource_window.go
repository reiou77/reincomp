package main

import (
	"bufio"
	"context"
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/url"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"sync"
	"sync/atomic"
	"time"
)

var hideHelperWindow = func(*exec.Cmd) {}
var playerParent atomic.Uintptr

const baseAssetPort = 8080
const defaultWindowsAssetPort = 38080

func validAssetPort(port int) bool { return port >= baseAssetPort && port <= 65535 }

type launcherPreferences struct {
	Theme       string `json:"theme"`
	NewDesign   bool   `json:"newDesign"`
	Updates     bool   `json:"updates"`
	AutoInstall bool   `json:"autoInstall"`
	Skipped     string `json:"skipped,omitempty"`
	AssetPort   int    `json:"assetPort"`
	ServerHost  string `json:"serverHost,omitempty"`
}

func readLauncherPreferences(data string) launcherPreferences {
	p := launcherPreferences{Theme: "system", NewDesign: true, Updates: true, AssetPort: defaultAssetPort()}
	b, err := os.ReadFile(filepath.Join(data, "launcher.json"))
	if err == nil {
		// Config editors can write JSON numbers or their decimal strings.
		disk := struct {
			*launcherPreferences
			Port json.Number `json:"assetPort"`
		}{launcherPreferences: &p}
		json.Unmarshal(b, &disk)
		if port, err := strconv.Atoi(disk.Port.String()); err == nil {
			p.AssetPort = port
		}
	}
	if p.Theme != "dark" && p.Theme != "light" {
		p.Theme = "system"
	}
	if linuxPlayer {
		// Play.sh --server-ports keeps the port in its own file.
		p.AssetPort = savedLinuxAssetPort(data)
	}
	if !validAssetPort(p.AssetPort) {
		p.AssetPort = defaultAssetPort()
	}
	p.ServerHost, _ = checkServerHost(p.ServerHost)
	return p
}

func (p launcherPreferences) save(data string) error {
	raw, err := json.Marshal(p)
	if err != nil {
		return err
	}
	path := filepath.Join(data, "launcher.json")
	if err := os.WriteFile(path+".part", raw, 0600); err != nil {
		return err
	}
	if linuxPlayer {
		if err := saveLinuxAssetPort(data, p.AssetPort); err != nil {
			return err
		}
	}
	return os.Rename(path+".part", path)
}

// A long-lived editor may start before the player selects an appearance.
// Publish a fresh handoff for both native views whenever that setting changes.
// Only the window that started this session may replace its handoff file.
type programView struct {
	path  string
	URL   string `json:"url"`
	Token string `json:"token"`
	Theme string `json:"theme"`
}

func (v *programView) save(theme string) error {
	next := *v
	next.Theme = theme
	raw, err := json.Marshal(next)
	if err != nil {
		return err
	}
	tmp := v.path + ".part"
	if err := os.WriteFile(tmp, raw, 0600); err != nil {
		return err
	}
	if err := os.Rename(tmp, v.path); err != nil {
		os.Remove(tmp)
		return err
	}
	v.Theme = theme
	return nil
}

func (w *resourceWindow) publishProgram(data, path, url, token string) error {
	view := &programView{path: path, URL: url, Token: token}
	if w != nil {
		w.mu.Lock()
		defer w.mu.Unlock()
	}
	if err := view.save(readLauncherPreferences(data).Theme); err != nil {
		return err
	}
	if w != nil {
		w.view = view
	}
	return nil
}

func (w *resourceWindow) removeProgram(path string) {
	if w != nil {
		w.mu.Lock()
		defer w.mu.Unlock()
		w.view = nil
	}
	os.Remove(path)
}

type resourceWindow struct {
	view                                        *programView
	handle                                      string
	homeURL                                     string
	input                                       io.WriteCloser
	server                                      *http.Server
	done                                        chan struct{}
	cancel                                      context.CancelFunc
	mu                                          sync.Mutex
	status                                      string
	busy, verified, deployed, services, running bool
	deploy                                      chan struct{}
	restart                                     chan struct{}
	exiting                                     bool
	update                                      *launcherUpdate
	startServices, stopServices                 chan struct{}
	checkURL, checkToken                        string
	checkHost                                   string // a server on another computer, at checkPort
	checkPort                                   int
	assetRoot                                   string
	pendingProgram                              string
	blocked                                     *blockedStart
	attempt                                     int
}

type blockedStart struct {
	Attempt int    `json:"attempt"`
	Port    int    `json:"port"`
	Program string `json:"program,omitempty"`
}

func (w *resourceWindow) send(line string) { fmt.Fprintln(w.input, line) }

// The caller holds mu and has checked that the game files are ready.
func (w *resourceWindow) launch(path string) {
	if !w.services {
		w.blocked = nil
		w.status = ""
		w.services = true
		w.startServices <- struct{}{}
	}
	// Do not let the helper read another session's bunker-view.json
	// while this session is still waiting for its server.
	if !w.running {
		w.pendingProgram = path
	}
	if path != "" {
		if w.running {
			w.send("program " + path)
		} else {
			w.status = "Starting Lunar Tear…"
		}
		return
	}
	w.deployed = true
	w.status = "Starting the game…"
	close(w.deploy)
}

// The forwarder stays running while the player signs in or authorizes
// a handoff. Deploy can be retried without restarting the launcher.
func (w *resourceWindow) openPlayerLogin() {
	w.mu.Lock()
	defer w.mu.Unlock()
	w.deploy = make(chan struct{})
	w.deployed = false
	w.status = "Sign in or switch devices in Pod Programs, then Deploy again."
	w.send("program /")
}

func (w *resourceWindow) servicesStarted() {
	w.mu.Lock()
	defer w.mu.Unlock()
	w.running = true
	if w.pendingProgram != "" {
		w.status = ""
		w.send("program " + w.pendingProgram)
		w.pendingProgram = ""
	}
}

// The session loop has stopped waiting on the old deploy channel. A failed
// Deploy already closed it, so a retry must have a fresh one.
func (w *resourceWindow) resetServices() {
	w.services, w.running, w.busy, w.deployed, w.exiting = false, false, false, false, false
	w.checkURL, w.checkToken, w.checkHost, w.checkPort = "", "", "", 0
	w.pendingProgram, w.blocked = "", nil
	w.deploy = make(chan struct{})
}

func (w *resourceWindow) startBlocked(port busyServerPort) {
	w.mu.Lock()
	defer w.mu.Unlock()
	path := w.pendingProgram
	w.resetServices()
	w.attempt++
	w.blocked = &blockedStart{Attempt: w.attempt, Port: int(port), Program: path}
	w.status = port.Error()
}

func (w *resourceWindow) servicesStopped() {
	w.mu.Lock()
	defer w.mu.Unlock()
	w.resetServices()
	w.send("reset-program")
	w.status = "Lunar Tear is stopped."
}

// A Win32 setup window uses the same pickers, import worker and deploy channel
// when WebView2 cannot initialize (for example, in a fresh Proton prefix).
func (w *resourceWindow) nativeSetup(action string) {
	w.mu.Lock()
	defer w.mu.Unlock()
	canChoose := !w.busy && !w.deployed && !w.services
	canDeploy := !w.busy && !w.deployed && w.verified
	switch action {
	case "setup-choose", "setup-folder", "setup-logs":
		if canChoose {
			w.busy = true
			switch action {
			case "setup-logs":
				w.send("export-logs")
			case "setup-folder":
				w.send("choose-folder")
			default:
				w.send("choose")
			}
		}
	case "setup-deploy":
		if canDeploy {
			w.launch("")
		}
	case "setup-state":
		flags := 0
		if canChoose {
			flags |= 1
		}
		if canDeploy {
			flags |= 2
		}
		message := strings.Join(strings.Fields(w.status), " ")
		if message == "" && canDeploy {
			message = "Game files are ready."
		}
		w.send(fmt.Sprintf("setup %d\t%s", flags, message))
	}
}

func (w *resourceWindow) close() {
	w.cancel()
	w.server.Close()
	if w.input != nil {
		playerParent.Store(0)
		w.input.Close()
		<-w.done
	}
}

// The master data the launcher imports with: the one it was given, else the
// imported one, else the copy packaged with the player. Returning to the
// launcher after a stop passes none, and the imported one is absent until the
// resources are imported, so the packaged copy must still be found then.
func launcherMaster(root, assets, master string, ready bool) string {
	if ready && !regularFile(master) {
		master = filepath.Join(assets, "assets", "release", masterName)
	}
	if !regularFile(master) {
		if packaged := at(root).packagedMaster; regularFile(packaged) {
			return packaged
		}
	}
	return master
}

// Only the local WebView receives this random URL. The file picker returns
// the original path, so even a 20 GB resource dump stays on disk.
func startLauncher(root, server, assets, master, dump string, ready, inGameOnly bool, resume *launcherUpdate) (*resourceWindow, error) {
	return startLauncherWithOffer(root, server, assets, master, dump, ready, inGameOnly, resume, windowsRelease{})
}

func startLauncherWithOffer(root, server, assets, master, dump string, ready, inGameOnly bool, resume *launcherUpdate, startup windowsRelease) (*resourceWindow, error) {
	l := at(root)
	master = launcherMaster(root, assets, master, ready)
	if !regularFile(master) {
		if l.linux {
			return nil, fmt.Errorf("Missing %s. Extract the complete browser download before launching.", inputMasterName)
		}
		return nil, fmt.Errorf("The Windows player is missing its packaged master data.")
	}
	// A direct game launch needs the template only if the player opens Ctrl+B.
	resourcePage := sync.OnceValues(func() ([]byte, error) {
		// The script reads pods/ under the folder it is given.
		render := l.podsPython(filepath.Join(l.scripts, "resource_setup.py"), filepath.Dir(l.pods), assets, version)
		hideHelperWindow(render)
		return render.Output()
	})
	if !inGameOnly {
		if _, err := resourcePage(); err != nil {
			return nil, fmt.Errorf("could not open Bunker's launcher template: %w", err)
		}
	}
	listener, err := net.Listen("tcp4", "127.0.0.1:0")
	if err != nil {
		return nil, err
	}
	transferred := false
	defer func() {
		if !transferred {
			listener.Close()
		}
	}()
	token := make([]byte, 24)
	if _, err = rand.Read(token); err != nil {
		return nil, err
	}
	prefix := "/" + hex.EncodeToString(token) + "/"
	addr := listener.Addr().String()
	ctx, cancel := context.WithCancel(context.Background())
	w := &resourceWindow{homeURL: "http://" + addr + prefix, done: make(chan struct{}), deploy: make(chan struct{}), cancel: cancel, verified: ready, assetRoot: assets,
		deployed: inGameOnly, services: inGameOnly, running: inGameOnly}
	w.restart = make(chan struct{})
	exe, _ := os.Executable()
	portableUpdate := canUpdatePortable(root, exe)
	if l.linux {
		portableUpdate = canUpdateLinux(root)
	}
	var available windowsRelease
	updateError := filepath.Join(l.data, "update-error.txt")
	if msg, e := os.ReadFile(updateError); e == nil {
		w.status = "Update failed: " + string(msg)
		os.Rename(updateError, filepath.Join(l.data, "last-update-error.log"))
	}
	if resume != nil {
		w.busy, w.services, w.running = true, true, true
		w.update, available = resume, resume.release
		w.status = "Waiting for Lunar Tear to exit before updating…"
	}
	w.startServices = make(chan struct{}, 1)
	w.stopServices = make(chan struct{}, 1)
	manual := filepath.Join(l.data, "manual-deploy")
	save := filepath.Join(l.serverData(), "game.db")
	// State is polled often. Keep classic launches off the overview path
	// without rereading the preferences or inspecting the artwork each tick.
	appearance := readLauncherPreferences(l.data)
	opened := make(chan string, 1)
	managed := l.assets
	lastLink := filepath.Join(l.data, "resource-link.txt")
	importFile := func(mode, path string) {
		w.mu.Lock()
		w.busy = true
		current := w.assetRoot
		w.status = "Checking game files"
		w.mu.Unlock()
		helper := l.archive
		progress := func(s string) { w.mu.Lock(); w.status = s; w.mu.Unlock() }
		useMaster := master
		if live := filepath.Join(current, "assets", "release", masterName); regularFile(live) {
			useMaster = live
		}
		lock, err := lockResourceFiles(managed)
		if err == nil {
			defer lock.Close()
			err = recoverResourceRevision(managed)
		}
		if err == nil && mode == "picked" {
			verify := exec.CommandContext(ctx, helper, "verify-resources", path)
			hideHelperWindow(verify)
			var out []byte
			out, err = verify.CombinedOutput()
			if err != nil && len(out) > 0 {
				err = fmt.Errorf("%s", strings.TrimSpace(string(out)))
			}
			if err == nil {
				err = importArchive(ctx, server, managed, useMaster, path, progress)
			}
		} else if err == nil {
			err = importResourceSource(ctx, helper, server, managed, useMaster, mode, path, progress)
		}
		w.mu.Lock()
		w.busy = false
		if err == nil {
			if l.linux {
				// The player's own files replace a library used from elsewhere.
				os.Remove(filepath.Join(l.data, "asset-library"))
			}
			w.assetRoot = managed
			w.verified = true
			w.status = "Game files are ready."
		} else {
			w.verified = resourcesReady(current)
			w.status = err.Error()
		}
		w.mu.Unlock()
	}
	w.server = &http.Server{Addr: addr, ReadHeaderTimeout: 5 * time.Second, Handler: http.HandlerFunc(func(out http.ResponseWriter, r *http.Request) {
		if r.Host != addr {
			http.NotFound(out, r)
			return
		}
		if r.Method == http.MethodGet && r.URL.Path == "/static/css/automata.css" {
			http.ServeFile(out, r, filepath.Join(l.pods, "app", "web", "static", "css", "automata.css"))
			return
		}
		if r.Method == http.MethodGet && r.URL.Path == "/bunker/state" {
			out.Header().Set("Content-Type", "application/json")
			io.WriteString(out, `{"live":false}`)
			return
		}
		if !strings.HasPrefix(r.URL.Path, prefix) {
			http.NotFound(out, r)
			return
		}
		out.Header().Set("Cache-Control", "no-store")
		out.Header().Set("Referrer-Policy", "no-referrer")
		out.Header().Set("X-Frame-Options", "DENY")
		action := strings.TrimPrefix(r.URL.Path, prefix)
		switch action {
		case "preferences":
			w.mu.Lock()
			defer w.mu.Unlock()
			data := l.data
			p := readLauncherPreferences(data)
			host := p.ServerHost
			if r.Method == http.MethodPost {
				if r.Header.Get("Origin") != "http://"+addr {
					http.Error(out, "Forbidden", 403)
					return
				}
				var change struct {
					Theme       *string
					NewDesign   *bool
					Updates     *bool
					AutoInstall *bool
					Skipped     *string
					AssetPort   *int
					ServerHost  *string
				}
				if json.NewDecoder(http.MaxBytesReader(out, r.Body, 1024)).Decode(&change) != nil {
					http.Error(out, "Invalid preferences", 400)
					return
				}
				if change.Theme != nil {
					switch *change.Theme {
					case "system", "dark", "light":
						p.Theme = *change.Theme
					default:
						http.Error(out, "Invalid theme", 400)
						return
					}
				}
				if change.NewDesign != nil {
					p.NewDesign = *change.NewDesign
				}
				if change.Updates != nil {
					p.Updates = *change.Updates
				}
				if change.AssetPort != nil {
					if !validAssetPort(*change.AssetPort) {
						http.Error(out, "Enter an asset port from 8080 to 65535.", 400)
						return
					}
					p.AssetPort = *change.AssetPort
				}
				if change.ServerHost != nil {
					checked, err := checkServerHost(*change.ServerHost)
					if err != nil {
						http.Error(out, err.Error(), 400)
						return
					}
					p.ServerHost = checked
				}
				if change.AutoInstall != nil {
					p.AutoInstall = *change.AutoInstall
				}
				if change.Skipped != nil {
					if *change.Skipped != "" && !releaseTag.MatchString(*change.Skipped) {
						http.Error(out, "Invalid release version", 400)
						return
					}
					p.Skipped = *change.Skipped
				}
				if err := p.save(data); err != nil {
					http.Error(out, err.Error(), 500)
					return
				}
				if change.Theme != nil && w.view != nil && w.view.Theme != p.Theme {
					if err := w.view.save(p.Theme); err != nil {
						http.Error(out, err.Error(), 500)
						return
					}
				}
				if w.blocked != nil && (change.AssetPort != nil || change.ServerHost != nil) {
					w.blocked = nil
					w.status = ""
				}
				if p.ServerHost != host {
					// A server on another computer has the game files.
					w.verified = p.ServerHost != "" || resourcesReady(w.assetRoot)
				}
			} else if r.Method != http.MethodGet {
				http.Error(out, "Method", 405)
				return
			}
			appearance = p
			out.Header().Set("Content-Type", "application/json")
			json.NewEncoder(out).Encode(p)
		case "check-server":
			// The Server dialog's Check: does a Bunker server answer at this host and asset port? Nothing is saved.
			if r.Method != http.MethodPost || r.Header.Get("Origin") != "http://"+addr {
				http.Error(out, "Forbidden", 403)
				return
			}
			var ask struct {
				AssetPort  int
				ServerHost string
			}
			if json.NewDecoder(http.MaxBytesReader(out, r.Body, 1024)).Decode(&ask) != nil || !validAssetPort(ask.AssetPort) {
				http.Error(out, "Enter an asset port from 8080 to 65535.", 400)
				return
			}
			host, err := checkServerHost(ask.ServerHost)
			if err == nil && host == "" {
				err = fmt.Errorf("Enter the other computer's name or IP address.")
			}
			if err == nil {
				err = serverAnswers(host, ask.AssetPort, 3*time.Second)
			}
			if err != nil {
				http.Error(out, err.Error(), 400)
				return
			}
			out.WriteHeader(http.StatusNoContent)
		case "update":
			if r.Method != http.MethodGet {
				http.Error(out, "Method", 405)
				return
			}
			// Consume the initial check exactly once. A second network call
			// could time out and lose the offer that brought us here.
			w.mu.Lock()
			release := startup
			startup = windowsRelease{}
			w.mu.Unlock()
			var err error
			if release.Version == "" {
				release, err = latestRelease(r.Context())
			}
			if err != nil {
				if l.linux {
					http.Error(out, "Unable to check for Linux updates.", 502)
					return
				}
				http.Error(out, "Unable to check for Windows updates.", 502)
				return
			}
			w.mu.Lock()
			available = release
			w.mu.Unlock()
			out.Header().Set("Content-Type", "application/json")
			json.NewEncoder(out).Encode(map[string]any{"version": release.Version, "current": version, "available": newerVersion(release.Version, version), "portable": portableUpdate && release.installable()})
		case "":
			if r.Method != http.MethodGet {
				http.Error(out, "Method", 405)
				return
			}
			page, err := resourcePage()
			if err != nil {
				http.Error(out, "Could not render the Bunker launcher.", http.StatusInternalServerError)
				return
			}
			out.Header().Set("Content-Type", "text/html; charset=utf-8")
			out.Write(page)
		case "overview":
			w.serveOverview(l, out, r)
		case "state":
			if r.Method != http.MethodGet {
				http.Error(out, "Method", 405)
				return
			}
			w.mu.Lock()
			defer w.mu.Unlock()
			out.Header().Set("Content-Type", "application/json")
			var size int64
			var revision string
			s, _ := os.Stat(save)
			if s != nil {
				size = s.Size()
			}
			if appearance.NewDesign && !w.busy && w.checkHost == "" {
				revision = l.overviewRevision(w.assetRoot, s)
				if !w.verified {
					revision = "setup." + revision
				}
			}
			var updatePage string
			if w.update != nil {
				updatePage = w.update.page
			}
			json.NewEncoder(out).Encode(map[string]any{"message": w.status, "ready": w.verified, "busy": w.busy, "deployed": w.deployed,
				"services": w.services, "running": w.running, "saveBytes": size, "overview": revision, "blocked": w.blocked,
				"archiveBytes": archiveSize(root), "autoDeploy": !regularFile(manual), "theme": appearance.Theme,
				"portableUpdate": portableUpdate, "updating": w.update != nil, "updatePage": updatePage})
		case "logs.zip":
			serveLogArchive(out, r, root)
		case "log":
			if r.Method != http.MethodGet {
				http.Error(out, "Method", 405)
				return
			}
			out.Header().Set("Content-Type", "text/plain; charset=utf-8")
			f, err := os.Open(filepath.Join(l.data, "server.log"))
			if os.IsNotExist(err) {
				io.WriteString(out, "Lunar Tear has not written a log yet.")
				return
			}
			if err != nil {
				http.Error(out, "Unable to read the Lunar Tear log.", 500)
				return
			}
			defer f.Close()
			io.Copy(out, f)
		case "last-resource-link":
			if r.Method != http.MethodGet {
				http.Error(out, "Method not allowed", 405)
				return
			}
			out.Header().Set("Cache-Control", "no-store")
			if previous, e := os.ReadFile(lastLink); e == nil {
				out.Write(previous)
			}
		case "install-update", "choose", "choose-folder", "choose-in-place", "resource-link", "deploy", "program", "auto-deploy", "import-save", "export-save", "import-master", "stop", "exit", "check":
			if r.Method != http.MethodPost || r.Header.Get("Origin") != "http://"+addr {
				http.Error(out, "Forbidden", 403)
				return
			}
			w.mu.Lock()
			defer w.mu.Unlock()
			if w.busy || (w.deployed && action != "stop" && action != "exit" && action != "install-update") {
				http.Error(out, "Busy", 409)
				return
			}
			switch action {
			case "install-update":
				if !portableUpdate || !available.installable() || !newerVersion(available.Version, version) {
					if l.linux {
						http.Error(out, "No newer compatible Linux release is available.", 409)
						return
					}
					http.Error(out, "No newer compatible Windows release is available.", 409)
					return
				}
				mustStop := w.services || w.deployed
				if mustStop && (!w.running || r.URL.Query().Get("stop") != "1") {
					http.Error(out, "Confirm the shutdown before updating a running session.", 409)
					return
				}
				w.busy = true
				w.update = &launcherUpdate{release: available}
				if mustStop {
					w.update.serverDone = make(chan error, 1)
					w.status = "Stopping Lunar Tear for the update…"
					if w.deployed {
						w.status = "Closing the game for the update…"
					}
					w.stopServices <- struct{}{}
				} else {
					go w.installUpdate(ctx, root, exe, w.update)
				}
			case "exit":
				// A confirmation for the server alone cannot close a game
				// that was deployed while the dialog was open.
				scope := ""
				if w.deployed {
					scope = "game"
				} else if w.services {
					scope = "server"
				}
				if (w.services && !w.running) || r.URL.Query().Get("confirm") != scope {
					http.Error(out, "The session changed. Open Options and try Exit again.", 409)
					return
				}
				w.busy, w.exiting = true, true
				w.status = "Closing Bunker…"
				w.stopServices <- struct{}{}
			case "stop":
				if !w.running {
					http.Error(out, "Lunar Tear is not running.", 409)
					return
				}
				w.busy = true
				w.status = "Stopping Lunar Tear…"
				w.stopServices <- struct{}{}
			case "check":
				if w.checkHost != "" {
					if e := checkServerPorts(w.checkHost, w.checkPort); e != nil {
						http.Error(out, e.Error(), 502)
						return
					}
					w.status = "Lunar Tear · the Bunker server at " + w.checkHost + " answers."
					break
				}
				if w.checkURL == "" {
					http.Error(out, "Lunar Tear is not running.", 409)
					return
				}
				req, e := http.NewRequestWithContext(ctx, http.MethodGet, w.checkURL+"/status", nil)
				if e != nil {
					http.Error(out, e.Error(), 500)
					return
				}
				req.Header.Set("X-Bunker-Token", w.checkToken)
				client := http.Client{Timeout: 3 * time.Second}
				resp, e := client.Do(req)
				if e != nil {
					http.Error(out, e.Error(), 502)
					return
				}
				defer resp.Body.Close()
				var result struct{ State string }
				if resp.StatusCode != 200 || json.NewDecoder(resp.Body).Decode(&result) != nil || result.State == "" {
					http.Error(out, "Lunar Tear did not report its state.", 502)
					return
				}
				w.status = "Lunar Tear · " + result.State
			case "auto-deploy":
				var err error
				if regularFile(manual) {
					err = os.Remove(manual)
				} else {
					err = os.WriteFile(manual, nil, 0600)
				}
				if err != nil {
					http.Error(out, err.Error(), 500)
					return
				}
			case "choose", "choose-folder", "choose-in-place", "resource-link", "import-save", "export-save", "import-master":
				if w.services {
					http.Error(out, "Close and reopen the launcher to change files while Lunar Tear is stopped.", 409)
					return
				}
				if action == "import-save" || action == "export-save" {
					p := readLauncherPreferences(l.data)
					host := p.ServerHost
					if host == "" {
						if _, _, ok := hostedHere(l.data); ok {
							host = "127.0.0.1" // a Bunker server for other devices on this computer
						}
					}
					if host != "" {
						http.Error(out, "The save is on the Bunker server at "+host+".", 409)
						return
					}
				}
				if action == "export-save" && !regularFile(save) {
					http.Error(out, "There is no save to export yet.", 409)
					return
				}
				if action == "resource-link" {
					data, e := io.ReadAll(http.MaxBytesReader(out, r.Body, 8192))
					link := strings.TrimSpace(string(data))
					u, parseErr := url.Parse(link)
					if e != nil || parseErr != nil || (u.Scheme != "https" && u.Scheme != "http") || u.Hostname() == "" || u.User != nil {
						http.Error(out, "Enter an HTTP or HTTPS archive link.", 400)
						return
					}
					if e = os.WriteFile(lastLink, []byte(link), 0600); e != nil {
						http.Error(out, e.Error(), 500)
						return
					}
					w.busy = true
					go importFile("stage-link", link)
					break
				}
				w.busy = true
				w.send(action)
			case "deploy", "program":
				if !w.verified {
					http.Error(out, "Choose and verify the resources first.", 409)
					return
				}
				path := r.URL.Query().Get("path")
				if action == "program" && !programPath(path) {
					http.Error(out, "Unknown Pod Programs page.", 400)
					return
				}
				if action == "deploy" {
					path = ""
				}
				w.launch(path)
			}
			out.WriteHeader(http.StatusNoContent)
		default:
			http.NotFound(out, r)
		}
	})}
	// On Linux the helper also shows the pane over the game, so a direct
	// start runs it too, without its launcher window.
	gameOnly := inGameOnly && l.linux && regularFile(l.window) && os.Getenv("DISPLAY") != ""
	if inGameOnly && !gameOnly {
		transferred = true
		go w.server.Serve(listener)
		return w, nil
	}
	cmd := exec.Command(l.window, root, w.homeURL)
	if l.linux {
		os.Remove(linuxViewSocket(l.data)) // left by a launcher that was killed
		cmd.Args = append(cmd.Args, "--data", l.data, "--state", filepath.Join(l.data, "bunker-view.json"), "--socket", linuxViewSocket(l.data))
		if gameOnly {
			cmd.Args = append(cmd.Args, "--game-only")
		}
	}
	cmd.Env = append(os.Environ(), "REINCOMP_LAUNCHER_ASSET_PORT="+strconv.Itoa(readLauncherPreferences(l.data).AssetPort))
	stdout, err := cmd.StdoutPipe()
	if err != nil {
		cancel()
		return nil, err
	}
	w.input, err = cmd.StdinPipe()
	if err != nil {
		cancel()
		return nil, err
	}
	cmd.Stderr = os.Stderr
	if err = cmd.Start(); err != nil {
		cancel()
		w.input.Close()
		return nil, err
	}
	go w.server.Serve(listener)
	go func() {
		lines := bufio.NewScanner(stdout)
		for lines.Scan() {
			action, value, _ := strings.Cut(lines.Text(), "\t")
			switch action {
			case "setup-state", "setup-choose", "setup-folder", "setup-deploy", "setup-logs":
				w.nativeSetup(action)
			case "export-logs":
				err := saveLogArchive(root, value)
				w.mu.Lock()
				w.busy = false
				w.status = "Logs exported to " + value
				if err != nil {
					w.status = "Could not export logs. " + err.Error()
				}
				w.mu.Unlock()
			case "setup-save-port":
				w.mu.Lock()
				port, err := strconv.Atoi(value)
				if err != nil || !validAssetPort(port) {
					w.status = "Enter an asset port from 8080 to 65535."
				} else {
					data := l.data
					p := readLauncherPreferences(data)
					p.AssetPort = port
					if err := p.save(data); err != nil {
						w.status = err.Error()
					} else {
						w.status = fmt.Sprintf("Saved for the next server start. Game %d, assets %d, accounts %d.", port-77, port, port-5080)
					}
				}
				w.mu.Unlock()
			case "window":
				if handle, err := strconv.ParseUint(value, 10, 64); err == nil && handle != 0 {
					opened <- value
				}
			case "picked", "picked-folder", "picked-in-place":
				mode := map[string]string{"picked": "picked", "picked-folder": "stage-folder", "picked-in-place": "stage-in-place"}[action]
				go importFile(mode, value)
			case "import-master":
				w.mu.Lock()
				current := w.assetRoot
				w.mu.Unlock()
				load := exec.CommandContext(ctx, server, "import", "-assets", current, "-master", value)
				hideHelperWindow(load)
				out, err := load.CombinedOutput()
				w.mu.Lock()
				if err == nil {
					w.status = "Master data imported."
					w.verified = resourcesReady(current)
				} else {
					w.status = strings.TrimSpace(string(out))
				}
				w.busy = false
				w.mu.Unlock()
			case "import-save", "export-save":
				var err error
				if action == "import-save" {
					err = saves(root, "", value)
				} else {
					err = saves(root, value, "")
				}
				w.mu.Lock()
				if action == "import-save" {
					w.status = "Save restored. Your previous save is in data/server.before-import."
					if l.linux {
						w.status = "Save restored. Your previous save is in .reincomp/save.before-import."
					}
				} else {
					w.status = "Save backup complete."
				}
				if err != nil {
					w.status = err.Error()
				}
				w.busy = false
				w.mu.Unlock()
			case "cancel":
				w.mu.Lock()
				w.busy = false
				w.mu.Unlock()
			}
		}
		cancel()
		cmd.Wait()
		close(w.done)
	}()
	if gameOnly {
		// The pane lies over the game's own window, so nothing waits for the
		// helper's window. The game plays without the pane if the helper fails.
		transferred = true
		return w, nil
	}
	select {
	case w.handle = <-opened:
	case <-w.done:
		w.close()
		return nil, fmt.Errorf("The Bunker resource window could not open.")
	// Wine can spend over 30 seconds initializing its desktop on the first run.
	case <-time.After(90 * time.Second):
		w.close()
		return nil, fmt.Errorf("The Bunker resource window timed out.")
	}
	if dump != "" && !ready {
		w.mu.Lock()
		w.busy = true
		w.mu.Unlock()
		go importFile("picked", dump)
	}
	transferred = true
	handle, _ := strconv.ParseUint(w.handle, 10, 64)
	playerParent.Store(uintptr(handle))
	if resume != nil {
		go w.installUpdate(ctx, root, exe, resume)
	}
	return w, nil
}

var releaseTag = regexp.MustCompile(`^v?[0-9]+\.[0-9]+\.[0-9]+$`)

// The launcher is a private, read-only client of Bunker's shared renderer.
// Older helpers can decline a request and keep the original page.
func (w *resourceWindow) serveOverview(l layout, out http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodGet {
		http.Error(out, "Method", http.StatusMethodNotAllowed)
		return
	}
	w.mu.Lock()
	ready := !w.busy && w.checkHost == ""
	assets := w.assetRoot
	w.mu.Unlock()
	prefs := readLauncherPreferences(l.data)
	if !ready || !prefs.NewDesign || prefs.ServerHost != "" {
		out.WriteHeader(http.StatusNoContent)
		return
	}
	// Do not hold the window lock while opening SQLite or decoding game art.
	ctx, cancel := context.WithTimeout(r.Context(), 10*time.Second)
	defer cancel()
	cmd := exec.CommandContext(ctx, l.archive, "launcher-home", l.serverData(), assets, filepath.Join(l.data, "pods"))
	hideHelperWindow(cmd)
	page, err := cmd.Output()
	if err != nil || len(page) == 0 {
		out.WriteHeader(http.StatusNoContent)
		return
	}
	out.Header().Set("Content-Type", "text/html; charset=utf-8")
	out.Write(page)
}

// A revision lets a returning launcher pick up edits without decoding assets
// on every poll. SQLite writes to the WAL while Lunar Tear is running.
func (l layout) overviewRevision(assets string, db os.FileInfo) string {
	rev := "guest"
	if db != nil && db.Size() > 0 {
		rev = strconv.FormatInt(db.ModTime().UnixNano(), 36)
	}
	for _, file := range []string{
		filepath.Join(l.serverData(), "game.db-wal"),
		filepath.Join(l.serverData(), "calendar.json"),
		filepath.Join(l.data, "pods", "patcher", "active.json"),
		filepath.Join(assets, "assets", "release", masterName),
		filepath.Join(assets, "translation", "active.json"),
	} {
		rev += "."
		if st, err := os.Stat(file); err == nil {
			rev += strconv.FormatInt(st.ModTime().UnixNano(), 36)
		}
	}
	return rev
}

func archiveSize(root string) int64 {
	if stat, err := os.Stat(filepath.Join(at(root).data, "archive", "archive.db")); err == nil {
		return stat.Size()
	}
	return 0
}

func programPath(path string) bool {
	switch path {
	case "/", "/bunker/archive", "/patcher", "/users", "/backups", "/display", "/controller", "/language", "/textures", "/gacha", "/mods", "/external-mods", "/gift", "/decks", "/items", "/costumes", "/weapons", "/upgrades", "/memoirs", "/story", "/missions":
		return true
	}
	return false
}
