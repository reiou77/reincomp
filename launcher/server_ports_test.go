package main

import (
	"encoding/json"
	"errors"
	"net"
	"net/http"
	"net/url"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"testing"
	"time"
)

// Keep one of the three local listeners open, with the rest available.
func occupyLocalPort(t *testing.T, difference int) (int, net.Listener) {
	t.Helper()
	// An OS-assigned account port near 65535 would put the asset port
	// out of range. Reserve a complete set, then release the other two.
	// Spread attempts across the range so a busy block cannot exhaust all retries.
	var lastErr error
	for i := range 50 {
		asset := 20000 + (os.Getpid()+i*479)%24000
		ports := make(map[int]net.Listener)
		for _, d := range []int{77, 0, 5080} {
			l, err := net.Listen("tcp4", "127.0.0.1:"+strconv.Itoa(asset-d))
			if err != nil {
				lastErr = err
				break
			}
			ports[d] = l
		}
		for d, l := range ports {
			if len(ports) != 3 || d != difference {
				l.Close()
			}
		}
		if len(ports) == 3 {
			l := ports[difference]
			t.Cleanup(func() { l.Close() })
			return asset, l
		}
	}
	t.Fatalf("could not allocate test ports: %v", lastErr)
	return 0, nil
}

func TestLocalServerPortChecks(t *testing.T) {
	for _, distance := range []int{77, 0, 5080} {
		asset, l := occupyLocalPort(t, distance)
		err := checkLocalPorts(asset)
		var conflict busyServerPort
		if !errors.As(err, &conflict) || int(conflict) != asset-distance {
			t.Fatalf("asset port %d, distance %d: %v", asset, distance, err)
		}
		l.Close()
		if err := checkLocalPorts(asset); err != nil {
			t.Fatalf("still blocked after release: %v", err)
		}
	}
}

func TestServerPortStartupRace(t *testing.T) {
	log := filepath.Join(t.TempDir(), "server.log")
	for _, tc := range []struct {
		message string
		want    busyServerPort
	}{
		{"Start failed: cannot open 127.0.0.1:38003: listen tcp 127.0.0.1:38003: bind: Only one usage of each socket address (protocol/network address/port) is normally permitted.\r\n", 38003},
		{"bunker-server: Port 33000 is already used by another app on this device\n", 33000},
		{"listen tcp4 127.0.0.1:8080: bind: address already in use", 8080},
		{"bunker-server: listen tcp 127.0.0.1:38003: bind: permission denied", 0},
		{"bad master data", 0},
	} {
		write(t, log, tc.message, 0600)
		for _, linux := range []bool{false, true} {
			err := localServerFailure(log, linux)
			var conflict busyServerPort
			if errors.As(err, &conflict) != (tc.want != 0) || conflict != tc.want {
				t.Errorf("log %q: %v", tc.message, err)
			}
			if tc.want == 0 && !strings.Contains(err.Error(), log) {
				t.Error("lost fatal error log path")
			}
		}
	}
}

func TestLauncherBusyPortRecovery(t *testing.T) {
	root := t.TempDir()
	l := at(root)
	asset, listener := occupyLocalPort(t, 77)
	write(t, l.packagedMaster, "master", 0600)
	view := filepath.Join(l.data, "bunker-view.json")
	log := filepath.Join(l.data, "server.log")
	for _, f := range []string{view, log} {
		write(t, f, "other session", 0600)
	}
	p := launcherPreferences{AssetPort: asset, Theme: "dark", NewDesign: true}
	if err := p.save(l.data); err != nil {
		t.Fatal(err)
	}
	// Start the real HTTP controller without a graphical window.
	menu, err := startLauncher(root, "", l.assets, l.packagedMaster, "", true, true, nil)
	if err != nil {
		t.Fatal(err)
	}
	menu.mu.Lock()
	menu.resetServices()
	menu.mu.Unlock()
	done := make(chan error, 1)
	go func() {
		done <- playSessions(root, l.data, l.assets, "", l.server, view, "", "", "", "", true, false, menu)
	}()
	defer func() {
		close(menu.done)
		select {
		case err := <-done:
			if err != nil {
				t.Errorf("session loop ended: %v", err)
			}
		case <-time.After(3 * time.Second):
			t.Error("launcher did not close")
		}
	}()
	post := func(action, body string) {
		t.Helper()
		r, err := http.NewRequest("POST", menu.homeURL+action, strings.NewReader(body))
		if err != nil {
			t.Fatal(err)
		}
		r.Header.Set("Origin", "http://"+r.URL.Host)
		resp, err := http.DefaultClient.Do(r)
		if err != nil {
			t.Fatal(err)
		}
		defer resp.Body.Close()
		if resp.StatusCode >= 300 {
			t.Fatalf("action %s: %d", action, resp.StatusCode)
		}
	}
	for i, path := range []string{"", "", "/bunker/archive", "/decks", "/", ""} {
		if path == "" {
			post("deploy", "")
		} else {
			post("program?path="+url.QueryEscape(path), "")
		}
		for deadline := time.Now().Add(3 * time.Second); ; {
			r, err := http.Get(menu.homeURL + "state")
			if err != nil {
				t.Fatal(err)
			}
			var s struct {
				Blocked                                  *blockedStart
				Ready, Busy, Running, Deployed, Services bool
				Message                                  string
			}
			err = json.NewDecoder(r.Body).Decode(&s)
			r.Body.Close()
			if err != nil {
				t.Fatal(err)
			}
			if s.Blocked != nil && s.Blocked.Attempt == i+1 {
				if *s.Blocked != (blockedStart{i + 1, asset - 77, path}) || !s.Ready || s.Running || s.Deployed || s.Services || s.Busy || s.Message == "" {
					t.Fatalf("failed %q: %+v, %+v", path, s, s.Blocked)
				}
				break
			}
			if time.Now().After(deadline) {
				t.Fatalf("no recovery after %q: %+v", path, s)
			}
			time.Sleep(10 * time.Millisecond)
		}
		// A failed Deploy must not launch the game on the next Pod request.
		menu.mu.Lock()
		next := menu.deploy
		menu.mu.Unlock()
		select {
		case <-next:
			t.Fatal("next deploy channel already closed")
		default:
		}
	}
	if readLauncherPreferences(l.data) != p {
		t.Fatal("port recovery changed preferences")
	}
	for _, f := range []string{view, log} {
		if got, err := os.ReadFile(f); err != nil || string(got) != "other session" {
			t.Fatalf("modified live file: %s", f)
		}
	}
	listener.Close()
	post("preferences", `{"assetPort":38082}`)
	menu.mu.Lock()
	defer menu.mu.Unlock()
	if menu.blocked != nil || menu.status != "" {
		t.Fatal("stale port error after saving a new port")
	}
}

func TestProgramStartsOnlyAfterServer(t *testing.T) {
	path := filepath.Join(t.TempDir(), "commands")
	pipe, err := os.Create(path)
	if err != nil {
		t.Fatal(err)
	}
	defer pipe.Close()
	w := &resourceWindow{input: pipe, deploy: make(chan struct{}), startServices: make(chan struct{}, 1)}
	w.launch("/bunker/archive")
	<-w.startServices
	if s, _ := pipe.Stat(); s.Size() != 0 {
		t.Fatal("opened a stale view before startup")
	}
	w.startBlocked(38003)
	w.launch("/bunker/archive")
	<-w.startServices
	w.servicesStarted()
	w.launch("/decks")
	w.servicesStopped()
	w.launch("")
	w.servicesStarted()
	if !w.deployed || !w.running || w.blocked != nil {
		t.Fatal("deploy not restored")
	}
	commands, err := os.ReadFile(path)
	if err != nil || string(commands) != "program /bunker/archive\nprogram /decks\nreset-program\n" {
		t.Fatalf("commands = %q (%v)", commands, err)
	}
}
