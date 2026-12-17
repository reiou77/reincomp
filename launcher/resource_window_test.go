package main

import (
	"encoding/json"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestPlayerLoginRetriesDeploy(t *testing.T) {
	file, err := os.CreateTemp(t.TempDir(), "commands")
	if err != nil {
		t.Fatal(err)
	}
	defer file.Close()
	w := &resourceWindow{input: file, deploy: make(chan struct{}), services: true, running: true}
	w.launch("")
	w.openPlayerLogin()
	if w.deployed || !w.running || !w.services {
		t.Fatal("pairing interrupted the forwarder")
	}
	select {
	case <-w.deploy:
		t.Fatal("player deployed before pairing")
	default:
	}
	data, err := os.ReadFile(file.Name())
	if err != nil || strings.TrimSpace(string(data)) != "program /" {
		t.Fatalf("login page %q: %v", data, err)
	}
	w.launch("")
	select {
	case <-w.deploy:
	default:
		t.Fatal("could not deploy after pairing")
	}
}

func TestNativeSetupImportsBeforeDeploy(t *testing.T) {
	output := filepath.Join(t.TempDir(), "helper-commands")
	pipe, err := os.Create(output)
	if err != nil {
		t.Fatal(err)
	}
	defer pipe.Close()
	w := &resourceWindow{input: pipe, deploy: make(chan struct{}), startServices: make(chan struct{}, 1)}
	w.nativeSetup("setup-logs")
	w.nativeSetup("setup-choose")
	if !w.busy {
		t.Fatal("export should reserve the picker before installation")
	}
	w.busy = false // cancelled
	w.nativeSetup("setup-state")
	w.nativeSetup("setup-deploy")
	w.nativeSetup("setup-folder")
	w.nativeSetup("setup-choose")
	w.nativeSetup("setup-state")
	if w.deployed || !w.busy {
		t.Fatal("expected just one active file picker before resources are verified")
	}
	w.verified, w.busy = true, false
	w.nativeSetup("setup-state")
	w.nativeSetup("setup-deploy")
	w.nativeSetup("setup-deploy")
	w.nativeSetup("setup-logs")
	w.nativeSetup("setup-state")
	select {
	case <-w.deploy:
	default:
		t.Fatal("verified resources did not deploy")
	}
	if len(w.startServices) != 1 || !w.deployed {
		t.Fatal("expected one service start")
	}
	got, err := os.ReadFile(output)
	if err != nil {
		t.Fatal(err)
	}
	want := "export-logs\nsetup 1\t\nchoose-folder\nsetup 0\t\nsetup 3\tGame files are ready.\nsetup 0\tStarting the game…\n"
	if string(got) != want {
		t.Fatalf("native setup commands = %q, want %q", got, want)
	}
}

func TestSupportArchivesAreNotGameFiles(t *testing.T) {
	root := t.TempDir()
	for _, name := range []string{"reincomp-webview2-x64.zip", "reincomp-logs.zip", "reincomp-logs-20261213-162500.ZIP"} {
		write(t, filepath.Join(root, name), "", 0600)
		if dump, _ := resourceInputs(root, root); dump != "" {
			t.Fatalf("setup tried importing %q", dump)
		}
	}
	resources := filepath.Join(root, "android.zip")
	write(t, resources, "", 0600)
	if dump, _ := resourceInputs(root, root); dump != resources {
		t.Fatalf("got %q, want the Android dump", dump)
	}
}

func TestServerPortPreference(t *testing.T) {
	root := t.TempDir()
	data := filepath.Join(root, "data")
	if err := os.Mkdir(data, 0700); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(data, "launcher.json"), []byte(`{"theme":"dark","updates":false}`), 0600); err != nil {
		t.Fatal(err)
	}
	master := filepath.Join(root, masterName)
	if err := os.WriteFile(master, nil, 0600); err != nil {
		t.Fatal(err)
	}
	menu, err := startLauncher(root, "", root, master, "", true, true, nil)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(menu.close)
	for _, tc := range []struct {
		body          string
		status, saved int
	}{
		{"", 200, 38080},
		{`{"assetPort":11945}`, 200, 11945},
		{`{"assetPort":8079}`, 400, 11945},
		{`{"assetPort":65536}`, 400, 11945},
		{`{"assetPort":8080.5}`, 400, 11945},
		{`{"assetPort":65535}`, 200, 65535},
		{`{"assetPort":8080}`, 200, 8080},
		{`{"assetPort":38080}`, 200, 38080},
	} {
		method := http.MethodPost
		if tc.body == "" {
			method = http.MethodGet
		}
		req, err := http.NewRequest(method, menu.homeURL+"preferences", strings.NewReader(tc.body))
		if err != nil {
			t.Fatal(err)
		}
		req.Header.Set("Origin", "http://"+req.URL.Host)
		resp, err := http.DefaultClient.Do(req)
		if err != nil {
			t.Fatal(err)
		}
		if resp.StatusCode == http.StatusOK {
			var prefs launcherPreferences
			if err := json.NewDecoder(resp.Body).Decode(&prefs); err != nil || prefs.AssetPort != tc.saved {
				t.Errorf("response for %q: port %d, error %v", tc.body, prefs.AssetPort, err)
			}
		}
		resp.Body.Close()
		prefs := readLauncherPreferences(data)
		if resp.StatusCode != tc.status || prefs.AssetPort != tc.saved || prefs.Theme != "dark" || prefs.Updates {
			t.Fatalf("%q: HTTP %d, preferences %+v", tc.body, resp.StatusCode, prefs)
		}
	}
}

func TestSavedAssetPortFormats(t *testing.T) {
	data := t.TempDir()
	for raw, want := range map[string]int{`"11945"`: 11945, "12080": 12080, `"bad"`: 38080, "65536": 38080} {
		if err := os.WriteFile(filepath.Join(data, "launcher.json"), []byte(`{"theme":"dark","assetPort":`+raw+`}`), 0600); err != nil {
			t.Fatal(err)
		}
		prefs := readLauncherPreferences(data)
		if prefs.AssetPort != want || prefs.Theme != "dark" {
			t.Errorf("stored port %s: got %+v, want port %d and dark theme", raw, prefs, want)
		}
	}
}

func directTestLauncher(t *testing.T) *resourceWindow {
	t.Helper()
	root := t.TempDir()
	master := filepath.Join(root, masterName)
	if err := os.WriteFile(master, nil, 0600); err != nil {
		t.Fatal(err)
	}
	menu, err := startLauncher(root, "", root, master, "", true, true, nil)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(menu.close)
	return menu
}

func TestDirectGameHasRunningLauncher(t *testing.T) {
	menu := directTestLauncher(t)
	resp, err := http.Get(menu.homeURL + "state")
	if err != nil {
		t.Fatal(err)
	}
	defer resp.Body.Close()
	var state struct{ Ready, Running, Deployed bool }
	if err := json.NewDecoder(resp.Body).Decode(&state); err != nil {
		t.Fatal(err)
	}
	if resp.StatusCode != http.StatusOK || !state.Ready || !state.Running || !state.Deployed {
		t.Fatalf("direct launch state = %+v (HTTP %d)", state, resp.StatusCode)
	}
	req, err := http.NewRequest(http.MethodPost, menu.homeURL+"deploy", nil)
	if err != nil {
		t.Fatal(err)
	}
	req.Header.Set("Origin", "http://"+req.URL.Host)
	resp, err = http.DefaultClient.Do(req)
	if err != nil {
		t.Fatal(err)
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusConflict {
		t.Fatalf("second Deploy returned HTTP %d", resp.StatusCode)
	}
	for _, test := range []struct {
		action string
		want   int
	}{{"stop", http.StatusNoContent}, {"import-save", http.StatusConflict}, {"stop", http.StatusConflict}} {
		req, err := http.NewRequest(http.MethodPost, menu.homeURL+test.action, nil)
		if err != nil {
			t.Fatal(err)
		}
		req.Header.Set("Origin", "http://"+req.URL.Host)
		resp, err := http.DefaultClient.Do(req)
		if err != nil {
			t.Fatal(err)
		}
		resp.Body.Close()
		if resp.StatusCode != test.want || len(menu.stopServices) != 1 {
			t.Fatalf("%s after Deploy returned HTTP %d, queued stops %d", test.action, resp.StatusCode, len(menu.stopServices))
		}
	}
}

func TestLauncherExitRespectsSessionAndConfirmation(t *testing.T) {
	for _, tc := range []struct {
		name                              string
		services, running, deployed, busy bool
		confirm                           string
		status                            int
	}{
		{"idle", false, false, false, false, "", 204},
		{"importing", false, false, false, true, "", 409},
		{"starting", true, false, false, false, "server", 409},
		{"server without confirmation", true, true, false, false, "", 409},
		{"server", true, true, false, false, "server", 204},
		{"game without confirmation", true, true, true, false, "", 409},
		{"game started during confirmation", true, true, true, false, "server", 409},
		{"game", true, true, true, false, "game", 204},
	} {
		t.Run(tc.name, func(t *testing.T) {
			menu := directTestLauncher(t)
			menu.mu.Lock()
			menu.services, menu.running, menu.deployed, menu.busy = tc.services, tc.running, tc.deployed, tc.busy
			menu.mu.Unlock()
			exit := func(method string, sameOrigin bool, want int) {
				t.Helper()
				req, err := http.NewRequest(method, menu.homeURL+"exit?confirm="+tc.confirm, nil)
				if err != nil {
					t.Fatal(err)
				}
				if sameOrigin {
					req.Header.Set("Origin", "http://"+req.URL.Host)
				}
				resp, err := http.DefaultClient.Do(req)
				if err != nil {
					t.Fatal(err)
				}
				resp.Body.Close()
				if resp.StatusCode != want {
					t.Fatalf("Exit returned HTTP %d, want %d", resp.StatusCode, want)
				}
			}
			exit(http.MethodGet, true, http.StatusForbidden)
			exit(http.MethodPost, false, http.StatusForbidden)
			exit(http.MethodPost, true, tc.status)
			if tc.status == http.StatusNoContent {
				exit(http.MethodPost, true, http.StatusConflict)
				if len(menu.stopServices) != 1 || menu.stopped(errReturnToLauncher, nil) != nil {
					t.Fatal("Exit must shut down exactly once without returning to the launcher")
				}
			} else if len(menu.stopServices) != 0 || menu.stopped(errReturnToLauncher, nil) != errReturnToLauncher {
				t.Fatal("rejected Exit changed the session")
			}
		})
	}
}
