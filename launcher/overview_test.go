package main

import (
	"encoding/json"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestLauncherOverviewFallback(t *testing.T) {
	root := t.TempDir()
	l := at(root)
	put := func(path, value string) {
		t.Helper()
		if err := os.MkdirAll(filepath.Dir(path), 0700); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(path, []byte(value), 0600); err != nil {
			t.Fatal(err)
		}
	}
	master := filepath.Join(root, masterName)
	put(master, "fixture")
	if !readLauncherPreferences(l.data).NewDesign {
		t.Fatal("fresh installs must start on the visual launcher")
	}
	put(filepath.Join(l.data, "launcher.json"), `{"theme":"dark","updates":false}`)
	w, err := startLauncher(root, "", l.assets, master, "", true, true, nil)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(w.close)
	revision := func() string {
		t.Helper()
		resp, err := http.Get(w.homeURL + "state")
		if err != nil {
			t.Fatal(err)
		}
		defer resp.Body.Close()
		var state struct{ Overview string }
		if err := json.NewDecoder(resp.Body).Decode(&state); err != nil {
			t.Fatal(err)
		}
		return state.Overview
	}
	check := func(method string, status int) {
		t.Helper()
		r, err := http.NewRequest(method, w.homeURL+"overview", nil)
		if err != nil {
			t.Fatal(err)
		}
		r.Header.Set("Origin", "http://"+r.URL.Host)
		resp, err := http.DefaultClient.Do(r)
		if err != nil {
			t.Fatal(err)
		}
		defer resp.Body.Close()
		if resp.StatusCode != status || resp.Header.Get("Cache-Control") != "no-store" {
			t.Fatalf("%s overview: %d, cache %q", method, resp.StatusCode, resp.Header.Get("Cache-Control"))
		}
	}
	change := func(body string, status int, enabled bool) {
		t.Helper()
		r, err := http.NewRequest(http.MethodPost, w.homeURL+"preferences", strings.NewReader(body))
		if err != nil {
			t.Fatal(err)
		}
		r.Header.Set("Origin", "http://"+r.URL.Host)
		resp, err := http.DefaultClient.Do(r)
		if err != nil {
			t.Fatal(err)
		}
		defer resp.Body.Close()
		if resp.StatusCode != status {
			t.Fatalf("preferences %s: HTTP %d", body, resp.StatusCode)
		}
		if status == http.StatusOK {
			var result struct{ NewDesign *bool }
			if err := json.NewDecoder(resp.Body).Decode(&result); err != nil || result.NewDesign == nil || *result.NewDesign != enabled {
				t.Fatalf("preferences %s: did not return newDesign=%v", body, enabled)
			}
		}
		p := readLauncherPreferences(l.data)
		if p.NewDesign != enabled || p.Theme != "dark" || p.Updates {
			t.Fatalf("preferences %s: %+v", body, p)
		}
	}
	check(http.MethodPost, http.StatusMethodNotAllowed)
	check(http.MethodGet, http.StatusNoContent)
	if !readLauncherPreferences(l.data).NewDesign || !strings.Contains(revision(), "guest") {
		t.Fatal("preferences from before the design switch should open the guest overview")
	}
	change("{\"newDesign\":false}", http.StatusOK, false)
	db := filepath.Join(l.serverData(), "game.db")
	put(db, "")
	if revision() != "" {
		t.Fatal("empty save has a revision")
	}
	put(db, "fixture")
	if revision() != "" {
		t.Fatal("an existing profile must keep the explicit choice of the classic launcher")
	}
	change(`{"newDesign":"true"}`, http.StatusBadRequest, false)
	change(`{"newDesign":true}`, http.StatusOK, true)
	previous := revision()
	if previous == "" || revision() != previous {
		t.Fatal("unchanged player revision")
	}
	// No archive helper installed. Older packages must keep their setup UI.
	check(http.MethodGet, http.StatusNoContent)
	change(`{"autoInstall":true}`, http.StatusOK, true)
	change(`{"newDesign":false}`, http.StatusOK, false)
	if revision() != "" {
		t.Fatal("turning the design off left the overview active")
	}
	check(http.MethodGet, http.StatusNoContent)
	change(`{"newDesign":true}`, http.StatusOK, true)
	if revision() != previous {
		t.Fatal("switching designs changed the player revision")
	}
	for _, file := range []string{
		db + "-wal", filepath.Join(l.serverData(), "calendar.json"),
		filepath.Join(l.data, "pods", "patcher", "active.json"),
		filepath.Join(l.assets, "translation", "active.json"),
		filepath.Join(l.assets, "assets", "release", masterName),
	} {
		put(file, "changed")
		next := revision()
		if next == "" || next == previous {
			t.Fatalf("no new revision for %s", file)
		}
		previous = next
	}
	w.mu.Lock()
	w.busy = true
	w.mu.Unlock()
	if revision() != "" {
		t.Fatal("busy launcher offers the local save")
	}
	check(http.MethodGet, http.StatusNoContent)
	w.mu.Lock()
	w.busy = false
	w.checkHost = "example.invalid"
	w.mu.Unlock()
	if revision() != "" {
		t.Fatal("remote launcher offers the local save")
	}
	check(http.MethodGet, http.StatusNoContent)
}

func TestOverviewDestinations(t *testing.T) {
	for _, path := range []string{"/", "/bunker/archive", "/users", "/items", "/story", "/patcher", "/missions", "/decks", "/costumes", "/weapons", "/display", "/controller", "/language", "/textures", "/backups"} {
		if !programPath(path) {
			t.Errorf("cannot open %s", path)
		}
	}
	for _, path := range []string{"", "//example.invalid", "/missions?apply=true", "/missions/../apply", "/patcher/apply", "/textures/switch", "/textures/upload", "/deploy"} {
		if programPath(path) {
			t.Errorf("unexpected launcher destination %q", path)
		}
	}
}

// The launcher remains open while Pod Programs runs. Both the launcher's
// helper and the in-game view read the same file on the next visit.
func TestOpenProgramFollowsAppearance(t *testing.T) {
	root := t.TempDir()
	l := at(root)
	if err := os.MkdirAll(l.data, 0700); err != nil {
		t.Fatal(err)
	}
	master := filepath.Join(root, masterName)
	if err := os.WriteFile(master, []byte("fixture"), 0600); err != nil {
		t.Fatal(err)
	}
	w, err := startLauncher(root, "", l.assets, master, "", true, true, nil)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(w.close)
	file := filepath.Join(l.data, "bunker-view.json")
	change := func(mode string, want int) {
		t.Helper()
		r, err := http.NewRequest(http.MethodPost, w.homeURL+"preferences", strings.NewReader(`{"theme":"`+mode+`"}`))
		if err != nil {
			t.Fatal(err)
		}
		r.Header.Set("Origin", "http://"+r.URL.Host)
		resp, err := http.DefaultClient.Do(r)
		if err != nil {
			t.Fatal(err)
		}
		resp.Body.Close()
		if resp.StatusCode != want {
			t.Fatalf("%s: HTTP %d", mode, resp.StatusCode)
		}
	}
	check := func(want string) {
		t.Helper()
		var got map[string]string
		raw, err := os.ReadFile(file)
		if err != nil {
			t.Fatal(err)
		}
		if err := json.Unmarshal(raw, &got); err != nil {
			t.Fatal(err)
		}
		if got["url"] != "http://127.0.0.1:39000" || got["token"] != "fixture" || len(got) != 3 || got["theme"] != want {
			t.Fatalf("expected %s appearance with the original editor endpoint", want)
		}
		resp, err := http.Get(w.homeURL + "state")
		if err != nil {
			t.Fatal(err)
		}
		defer resp.Body.Close()
		var state struct{ Theme string }
		if err := json.NewDecoder(resp.Body).Decode(&state); err != nil {
			t.Fatal(err)
		}
		if state.Theme != want || readLauncherPreferences(l.data).Theme != want {
			t.Fatalf("launcher, saved preference and editor should all use %s", want)
		}
	}
	change("system", http.StatusOK)
	if err := w.publishProgram(l.data, file, "http://127.0.0.1:39000", "fixture"); err != nil {
		t.Fatal(err)
	}
	check("system")
	for _, mode := range []string{"dark", "light", "system", "dark"} {
		change(mode, http.StatusOK)
		check(mode)
	}
	change("invalid", http.StatusBadRequest)
	check("dark")
	w.removeProgram(file)
	change("light", http.StatusOK)
	if _, err := os.Stat(file); !os.IsNotExist(err) {
		t.Fatal("a theme change recreated the editor session")
	}
	if err := os.WriteFile(file, []byte("other session"), 0600); err != nil {
		t.Fatal(err)
	}
	change("dark", http.StatusOK)
	if b, _ := os.ReadFile(file); string(b) != "other session" {
		t.Fatal("changed another session's handoff")
	}
}
