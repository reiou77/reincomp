package main

import (
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"runtime"
	"strconv"
	"strings"
	"testing"
	"time"
)

func TestMultiplayerHost(t *testing.T) {
	value := "nier.lan~" + strings.Repeat("0a", 32)
	if host, err := checkServerHost(strings.ToUpper(value)); err != nil || host != value {
		t.Fatal(host, err)
	}
	for _, bad := range []string{"~" + strings.Repeat("a", 64), "host~", "host~abc", "host~" + strings.Repeat("z", 64)} {
		if _, err := checkServerHost(bad); err == nil {
			t.Fatalf("bad server key accepted: %s", bad)
		}
	}
}

func TestServerHostPreference(t *testing.T) {
	root := t.TempDir()
	data := filepath.Join(root, "data")
	write(t, filepath.Join(root, masterName), "", 0600)
	write(t, filepath.Join(data, "launcher.json"), `{"theme":"dark"}`, 0600)
	menu, err := startLauncher(root, "", root, filepath.Join(root, masterName), "", false, true, nil)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(menu.close)
	for _, tc := range []struct {
		body, saved string
		status      int
	}{
		{`{"serverHost":" Nier.LAN "}`, "nier.lan", 200},
		{`{"serverHost":"nier.lan:8080"}`, "nier.lan", 400},
		{`{"serverHost":"localhost"}`, "", 200},
	} {
		req, _ := http.NewRequest(http.MethodPost, menu.homeURL+"preferences", strings.NewReader(tc.body))
		req.Header.Set("Origin", "http://"+req.URL.Host)
		resp, err := http.DefaultClient.Do(req)
		if err != nil {
			t.Fatal(err)
		}
		resp.Body.Close()
		// The game files are on the server.
		if got := readLauncherPreferences(data).ServerHost; resp.StatusCode != tc.status || got != tc.saved || menu.verified != (got != "") {
			t.Fatalf("%s: HTTP %d, host %q, ready %v", tc.body, resp.StatusCode, got, menu.verified)
		}
	}
	if saved, _ := os.ReadFile(filepath.Join(data, "launcher.json")); strings.Contains(string(saved), "serverHost") {
		t.Fatalf("launcher.json = %s", saved)
	}
}

// listenRemote listens on 127.0.0.2, a computer other than 127.0.0.1 for the launcher.
func listenRemote(t *testing.T) net.Listener {
	t.Helper()
	l, err := net.Listen("tcp4", "127.0.0.2:0")
	if err != nil {
		t.Skip("no 127.0.0.2 here")
	}
	t.Cleanup(func() { l.Close() })
	return l
}

// remoteServer listens on 127.0.0.2 at an asset port and the game port that goes with it.
func remoteServer(t *testing.T) (asset net.Listener, offset int) {
	t.Helper()
	for range 20 {
		asset := listenRemote(t)
		port := asset.Addr().(*net.TCPAddr).Port
		if game, err := net.Listen("tcp4", "127.0.0.2:"+strconv.Itoa(port-77)); err == nil {
			t.Cleanup(func() { game.Close() })
			return asset, port - baseAssetPort
		}
		asset.Close()
	}
	t.Skip("no free game port")
	return nil, 0
}

func TestLinuxRemotePlay(t *testing.T) {
	if runtime.GOOS == "windows" {
		t.Skip("shell stand-ins")
	}
	root, runtimeDir := linuxInstall(t)
	l := at(root)
	offset := 30000
	write(t, filepath.Join(l.data, "pods", "display.conf"), "fps=30\n", 0644)
	// The saved port is not the server's: it is found on a well-known one, for this session.
	t.Setenv("REINCOMP_BUNKER_PORT_OFFSET", strconv.Itoa(offset+1))
	wellKnownAssetPorts = []int{baseAssetPort + offset}
	t.Cleanup(func() { wellKnownAssetPorts = nil })
	write(t, filepath.Join(l.data, "launcher.json"), `{"serverHost":"127.0.0.2"}`, 0600)
	write(t, l.packagedMaster, "master", 0644)
	write(t, filepath.Join(l.pods, "app", "desktop_runtime.py"), "", 0644)
	write(t, l.server, forwarder(root, offset), 0755)
	write(t, l.python, "#!/bin/sh\necho '<title>Bunker</title>'\n", 0755)
	write(t, l.window, "#!/bin/sh\nprintf 'window\\t77\\n'\ncat >/dev/null\n", 0755)
	t.Setenv("DISPLAY", ":77")
	write(t, filepath.Join(l.data, "player-"+filepath.Base(runtimeDir), "Reincarnation.x86_64"),
		"#!/bin/sh\necho \"$REINCOMP_BUNKER_PORT_OFFSET\" > \"$REINCOMP_INSTALL_ROOT/player-offset\"\necho \"$REINCOMP_CONTROLLER_CONF\" > \"$REINCOMP_INSTALL_ROOT/player-conf\"\ncp \"$REINCOMP_VIEW_STATE\" \"$REINCOMP_INSTALL_ROOT/view-seen\"\n", 0755)
	t.Chdir(root)
	if err := runLinux(root, linuxOptions{noLauncher: true}); err != nil {
		t.Fatal(err)
	}
	read := func(name string) string {
		b, _ := os.ReadFile(filepath.Join(root, name))
		return strings.TrimSpace(string(b))
	}
	if _, err := os.Stat(filepath.Join(root, "server-started")); err == nil {
		t.Fatal("a server started on this computer")
	}
	if log, _ := os.ReadFile(filepath.Join(l.data, "server.log")); !strings.Contains(string(log), "127.0.0.2") {
		t.Fatalf("server.log = %q", log)
	}
	if _, err := os.Stat(filepath.Join(root, "forwarder-stopped")); err != nil {
		t.Fatal("Bunker's forwarder was left running")
	}
	// Pod Programs are the server's, forwarded from 8090 plus the port offset here.
	var seen map[string]string
	if json.Unmarshal([]byte(read("view-seen")), &seen) != nil || seen["url"] != "http://127.0.0.1:"+strconv.Itoa(8090+offset) || seen["token"] == "" {
		t.Fatalf("bunker-view.json = %s", read("view-seen"))
	}
	if got := read("player-offset"); got != strconv.Itoa(offset) {
		t.Fatalf("the player's port offset = %q", got)
	}
	// The server's Display and Controller are kept apart from this computer's.
	remote := filepath.Join(l.data, "remote", "pods")
	if got := read("player-conf"); got != filepath.Join(remote, "controller.conf") {
		t.Fatalf("the player's Controller = %q", got)
	}
	for path, want := range map[string]string{filepath.Join(remote, "controller.conf"): "swap=on\n", filepath.Join(l.data, "pods", "display.conf"): "fps=30\n"} {
		if got, _ := os.ReadFile(path); string(got) != want {
			t.Fatalf("%s = %q, want %q", path, got, want)
		}
	}
	if state, _ := os.ReadFile(linuxDisplayFile(l.data)); !strings.Contains(string(state), "fps=60\n") {
		t.Fatalf("the player's display = %q", state)
	}
}

func TestUnreachableServerOpensTheLauncher(t *testing.T) {
	if runtime.GOOS == "windows" {
		t.Skip("shell stand-ins")
	}
	root := t.TempDir()
	l := at(root)
	write(t, filepath.Join(l.data, "launcher.json"), `{"serverHost":"127.0.0.2","assetPort":9080}`, 0600)
	write(t, l.server, forwarder(root, -1), 0755)
	write(t, l.packagedMaster, "master", 0644)
	write(t, filepath.Join(l.pods, "app", "desktop_runtime.py"), "", 0644)
	write(t, l.python, "#!/bin/sh\necho '<title>Bunker</title>'\n", 0755)
	// The window names its page, and closes with the launcher or when the player closes it.
	write(t, l.window, `#!/bin/sh
printf 'window\t77\n'
echo "$2" >> '`+root+`/homes'
cat <&0 >/dev/null &
while [ ! -f '`+root+`/closed' ] && kill -0 $! 2>/dev/null; do sleep 0.05; done
kill $! 2>/dev/null
`, 0755)
	done := make(chan error, 1)
	go func() {
		done <- playSessions(root, l.data, l.assets, "", l.server, filepath.Join(l.data, "bunker-view.json"), "", "", "", "", true, false, nil)
	}()
	// The window opens with the error, first for the direct start, then for Deploy in it.
	opened := func(n int) string {
		t.Helper()
		for range 200 {
			select {
			case err := <-done:
				t.Fatalf("the launcher ended: %v", err)
			default:
			}
			b, _ := os.ReadFile(filepath.Join(root, "homes"))
			if homes := strings.Fields(string(b)); len(homes) == n {
				home := homes[n-1]
				resp, err := http.Get(home + "state")
				if err != nil {
					t.Fatal(err)
				}
				var state struct {
					Message                  string
					Ready, Deployed, Running bool
				}
				json.NewDecoder(resp.Body).Decode(&state)
				resp.Body.Close()
				if state.Message != "" {
					if !strings.Contains(state.Message, "does not answer") || !state.Ready || state.Deployed || state.Running {
						t.Fatalf("window %d: %+v", n, state)
					}
					return home
				}
			}
			sleepBriefly()
		}
		t.Fatalf("window %d did not open with the error", n)
		return ""
	}
	home := opened(1)
	req, _ := http.NewRequest(http.MethodPost, home+"deploy", nil)
	req.Header.Set("Origin", "http://"+req.URL.Host)
	resp, err := http.DefaultClient.Do(req)
	if err != nil {
		t.Fatal(err)
	}
	resp.Body.Close()
	if resp.StatusCode != http.StatusNoContent {
		t.Fatalf("Deploy: HTTP %d", resp.StatusCode)
	}
	opened(2)
	write(t, filepath.Join(root, "closed"), "", 0644)
	if err := <-done; err != nil {
		t.Fatalf("closing the window: %v", err)
	}
}

// forwarder is a stand-in for bunker-server: with -forward it answers as
// Bunker's forwarder does for a server at port offset OFFSET (it writes the
// server's Display and Controller in -settings, says so and stays until its
// input closes) and ends with a reason for any other; without, it leaves
// server-started in root.
func forwarder(root string, offset int) string {
	return `#!/bin/sh
printf '%s\n' "$*" >> '` + root + `/server-args'
while [ $# -gt 0 ]; do
	case "$1" in -forward) host=$2;; -port-offset) offset=$2;; -settings) settings=$2;; esac
	shift
done
[ -n "$host" ] || { touch '` + root + `/server-started'; exit; }
[ "$offset" = ` + strconv.Itoa(offset) + ` ] || { echo "bunker-server: the computer's server did not answer: refused" >&2; exit 1; }
mkdir -p "$settings"
printf 'fps=60\n' > "$settings/display.conf"
printf 'swap=on\n' > "$settings/controller.conf"
echo "{\"forward\":\"$host\"}"
cat > /dev/null
touch '` + root + `/forwarder-stopped'
`
}

// Bunker's forwarder is started for the server's asset port, the saved one or
// a well-known one, and its reason is shown when the server does not answer.
func TestPlayOn(t *testing.T) {
	if runtime.GOOS == "windows" {
		t.Skip("shell stand-ins")
	}
	root := t.TempDir()
	l := at(root)
	write(t, l.server, forwarder(root, 30000), 0755)
	wellKnownAssetPorts = []int{baseAssetPort, baseAssetPort + 30000}
	t.Cleanup(func() { wellKnownAssetPorts = nil })
	var log strings.Builder
	port, stop, err := playOn(l, l.server, "studio", baseAssetPort+7, &log)
	if err != nil || port != baseAssetPort+30000 {
		t.Fatalf("port %d: %v", port, err)
	}
	args, _ := os.ReadFile(filepath.Join(root, "server-args"))
	want := "-forward studio -port-offset 30000 -data " + l.serverData() + " -settings " + filepath.Join(l.data, "remote", "pods") + " -stdin\n"
	if tried := strings.SplitAfter(string(args), "\n"); len(tried) != 4 || tried[2] != want {
		t.Fatalf("started with %q, want %q last", args, want)
	}
	stop()
	if _, err := os.Stat(filepath.Join(root, "forwarder-stopped")); err != nil {
		t.Fatal("the forwarder was left running")
	}
	// No server at any of the ports: the last reason, and what to do.
	wellKnownAssetPorts = nil
	if _, _, err := playOn(l, l.server, "studio", baseAssetPort, &log); err == nil ||
		!strings.Contains(err.Error(), "studio does not answer at asset port 8080") || !strings.Contains(err.Error(), "did not answer: refused") {
		t.Fatalf("no server: %v", err)
	}
	if !strings.Contains(log.String(), "did not answer: refused") {
		t.Fatalf("log: %q", log.String())
	}
	// A server on this computer is asked at its own port only.
	wellKnownAssetPorts = []int{baseAssetPort + 30000}
	if _, _, err := playOn(l, l.server, "127.0.0.1", baseAssetPort, &log); err == nil {
		t.Fatal("another port was tried for this computer's server")
	}
	// It needs no forwarder: Bunker's has fetched the settings and is gone when playOn returns.
	os.Remove(filepath.Join(root, "forwarder-stopped"))
	if _, _, err := playOn(l, l.server, "127.0.0.1", baseAssetPort+30000, &log); err != nil {
		t.Fatal(err)
	}
	if _, err := os.Stat(filepath.Join(root, "forwarder-stopped")); err != nil {
		t.Fatal("the forwarder was kept for this computer's server")
	}
	// A Bunker without -forward, and one that says nothing.
	write(t, l.server, "#!/bin/sh\necho 'flag provided but not defined: -forward' >&2\nexit 2\n", 0755)
	if _, _, err := playOn(l, l.server, "studio", baseAssetPort, &log); !errors.Is(err, errNoForwarder) {
		t.Fatalf("old Bunker: %v", err)
	}
	forwarderWait = 100 * time.Millisecond
	t.Cleanup(func() { forwarderWait = 15 * time.Second })
	write(t, l.server, "#!/bin/sh\nexec sleep 30\n", 0755)
	began := time.Now()
	if _, _, err := playOn(l, l.server, "studio", baseAssetPort, &log); err == nil || !strings.Contains(err.Error(), "no answer in time") || time.Since(began) > 10*time.Second {
		t.Fatalf("silent forwarder: %v after %v", err, time.Since(began))
	}
}

// -server leaves a note of its asset port, which the launcher reads instead of asking the network.
func TestHostedHere(t *testing.T) {
	data := t.TempDir()
	if _, _, ok := hostedHere(data); ok {
		t.Fatal("a server without a note")
	}
	l, err := net.Listen("tcp4", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	port := l.Addr().(*net.TCPAddr).Port
	if !validAssetPort(port) {
		t.Skip("no asset port")
	}
	write(t, hostedFile(data), `{"assetPort":`+strconv.Itoa(port)+`}`, 0644)
	if at, got, ok := hostedHere(data); !ok || got != port || at != "127.0.0.1" {
		t.Fatalf("%s port %d, %v", at, got, ok)
	}
	// Opened on one address only (-server=ADDRESS): it is played on there.
	write(t, hostedFile(data), `{"address":"127.0.0.1","assetPort":`+strconv.Itoa(port)+`}`, 0644)
	if at, _, ok := hostedHere(data); !ok || at != "127.0.0.1" {
		t.Fatalf("%s, %v", at, ok)
	}
	// A note left by a server that could not remove it.
	l.Close()
	if _, _, ok := hostedHere(data); ok {
		t.Fatal("a server that is gone")
	}
	if _, err := os.Stat(hostedFile(data)); err == nil {
		t.Fatal("its note was kept")
	}
}

func TestServerPortsCheck(t *testing.T) {
	asset, offset := remoteServer(t)
	if err := checkServerPorts("127.0.0.2", baseAssetPort+offset); err != nil {
		t.Fatal(err)
	}
	asset.Close()
	if err := checkServerPorts("127.0.0.2", baseAssetPort+offset); err == nil || !strings.Contains(err.Error(), "does not answer on port "+strconv.Itoa(baseAssetPort+offset)) {
		t.Fatalf("closed asset port: %v", err)
	}
}

func TestServerCheck(t *testing.T) {
	root := t.TempDir()
	write(t, filepath.Join(root, masterName), "", 0600)
	menu, err := startLauncher(root, "", root, filepath.Join(root, masterName), "", true, true, nil)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(menu.close)
	asset, offset := remoteServer(t)
	// Forwarding to the server, before Deploy.
	menu.mu.Lock()
	menu.deployed = false
	menu.checkHost, menu.checkPort = "127.0.0.2", baseAssetPort+offset
	menu.mu.Unlock()
	check := func() (int, string) {
		req, _ := http.NewRequest(http.MethodPost, menu.homeURL+"check", nil)
		req.Header.Set("Origin", "http://"+req.URL.Host)
		resp, err := http.DefaultClient.Do(req)
		if err != nil {
			t.Fatal(err)
		}
		body, _ := io.ReadAll(resp.Body)
		resp.Body.Close()
		return resp.StatusCode, string(body)
	}
	// Check asks the server on the other computer, as Lunar Tear here is only its forwarder.
	if status, _ := check(); status != http.StatusNoContent || !strings.Contains(menu.status, "127.0.0.2 answers") {
		t.Fatalf("check: HTTP %d, %q", status, menu.status)
	}
	asset.Close()
	if status, body := check(); status != http.StatusBadGateway || !strings.Contains(body, "does not answer") {
		t.Fatalf("check, server gone: HTTP %d, %q", status, body)
	}
}

func TestLinuxServerOnThisComputer(t *testing.T) {
	if runtime.GOOS == "windows" {
		t.Skip("shell stand-ins")
	}
	root, runtimeDir := linuxInstall(t)
	l := at(root)
	// A Bunker server for other devices, already running here at an asset port and its game port.
	var asset net.Listener
	for range 20 {
		a, err := net.Listen("tcp4", "127.0.0.1:0")
		if err != nil {
			t.Fatal(err)
		}
		if game, err := net.Listen("tcp4", "127.0.0.1:"+strconv.Itoa(a.Addr().(*net.TCPAddr).Port-77)); err == nil {
			t.Cleanup(func() { game.Close() })
			asset = a
			break
		}
		a.Close()
	}
	if asset == nil {
		t.Skip("no free game port")
	}
	t.Cleanup(func() { asset.Close() })
	offset := asset.Addr().(*net.TCPAddr).Port - baseAssetPort
	write(t, hostedFile(l.data), `{"assetPort":`+strconv.Itoa(asset.Addr().(*net.TCPAddr).Port)+`}`, 0644) // -server's note
	library(t, l.assets)
	write(t, filepath.Join(l.assets, "assets", "release", masterName), "master", 0644)
	write(t, filepath.Join(root, masterName), "master", 0644)
	write(t, filepath.Join(root, "notices.zip"), "notice pack", 0644)
	write(t, filepath.Join(l.pods, "app", "desktop_runtime.py"), "", 0644)
	write(t, l.server, forwarder(root, offset), 0755)
	write(t, l.python, "#!/bin/sh\ntouch '"+root+"/pods-started'\n", 0755)
	write(t, l.window, "#!/bin/sh\nprintf 'window\\t77\\n'\ncat >/dev/null\n", 0755)
	t.Setenv("DISPLAY", ":77")
	write(t, filepath.Join(l.data, "player-"+filepath.Base(runtimeDir), "Reincarnation.x86_64"),
		"#!/bin/sh\ncp \"$REINCOMP_VIEW_STATE\" \"$REINCOMP_INSTALL_ROOT/view-seen\"\n", 0755)
	t.Chdir(root)
	if err := runLinux(root, linuxOptions{noLauncher: true}); err != nil {
		t.Fatal(err)
	}
	for _, name := range []string{"server-started", "pods-started"} {
		if _, err := os.Stat(filepath.Join(root, name)); err == nil {
			t.Fatalf("%s on this computer", name)
		}
	}
	if log, _ := os.ReadFile(filepath.Join(l.data, "server.log")); !strings.Contains(string(log), "server at 127.0.0.1") {
		t.Fatalf("server.log = %q", log)
	}
	var seen map[string]string
	if b, _ := os.ReadFile(filepath.Join(root, "view-seen")); json.Unmarshal(b, &seen) != nil || seen["url"] != "http://127.0.0.1:"+strconv.Itoa(8090+offset) {
		t.Fatalf("bunker-view.json = %s", b)
	}
	// Its save is not this launcher's to import or export.
	write(t, filepath.Join(l.data, "launcher.json"), `{"theme":"dark"}`, 0600)
	menu, err := startLauncher(root, "", root, filepath.Join(root, masterName), "", true, true, nil)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(menu.close)
	menu.mu.Lock()
	menu.deployed, menu.services = false, false
	menu.mu.Unlock()
	req, _ := http.NewRequest(http.MethodPost, menu.homeURL+"export-save", nil)
	req.Header.Set("Origin", "http://"+req.URL.Host)
	resp, err := http.DefaultClient.Do(req)
	if err != nil {
		t.Fatal(err)
	}
	body, _ := io.ReadAll(resp.Body)
	resp.Body.Close()
	if resp.StatusCode != http.StatusConflict || !strings.Contains(string(body), "127.0.0.1") {
		t.Fatalf("export-save: HTTP %d %q", resp.StatusCode, body)
	}
}

// The Server dialog's Check: an answer for a server that listens on both ports, and nothing saved.
func TestCheckServer(t *testing.T) {
	root := t.TempDir()
	data := filepath.Join(root, "data")
	write(t, filepath.Join(root, masterName), "", 0600)
	menu, err := startLauncher(root, "", root, filepath.Join(root, masterName), "", false, true, nil)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(menu.close)
	// A server's asset port and its game port, 77 below.
	var asset, game net.Listener
	for try := 0; try < 50 && game == nil; try++ {
		if asset, err = net.Listen("tcp", "127.0.0.2:0"); err != nil {
			t.Skip("no second loopback address: ", err)
		}
		port := asset.Addr().(*net.TCPAddr).Port
		if game, err = net.Listen("tcp", net.JoinHostPort("127.0.0.2", strconv.Itoa(port-77))); err != nil || !validAssetPort(port) {
			asset.Close()
			game = nil
		}
	}
	if game == nil {
		t.Fatal("no free pair of ports")
	}
	defer asset.Close()
	port := asset.Addr().(*net.TCPAddr).Port
	ask := func(body, origin string) int {
		req, _ := http.NewRequest(http.MethodPost, menu.homeURL+"check-server", strings.NewReader(body))
		if origin != "" {
			req.Header.Set("Origin", origin)
		}
		resp, err := http.DefaultClient.Do(req)
		if err != nil {
			t.Fatal(err)
		}
		resp.Body.Close()
		return resp.StatusCode
	}
	origin := "http://" + strings.SplitN(menu.homeURL, "/", 4)[2]
	body := fmt.Sprintf(`{"assetPort":%d,"serverHost":"127.0.0.2"}`, port)
	if got := ask(body, origin); got != 204 {
		t.Fatalf("a listening server: HTTP %d", got)
	}
	if got := ask(body, ""); got != 403 {
		t.Fatalf("another page: HTTP %d", got)
	}
	if got := ask(fmt.Sprintf(`{"assetPort":%d,"serverHost":""}`, port), origin); got != 400 {
		t.Fatalf("this computer: HTTP %d", got)
	}
	if got := ask(`{"assetPort":80,"serverHost":"127.0.0.2"}`, origin); got != 400 {
		t.Fatalf("a port out of range: HTTP %d", got)
	}
	game.Close()
	if got := ask(body, origin); got != 400 {
		t.Fatalf("no game port: HTTP %d", got)
	}
	if got := readLauncherPreferences(data).ServerHost; got != "" {
		t.Fatalf("Check saved the host %q", got)
	}
}
