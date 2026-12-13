package main

import (
	"archive/zip"
	"bytes"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestOfflineLogExport(t *testing.T) {
	root := t.TempDir()
	data := filepath.Join(root, "data")
	if err := os.Mkdir(data, 0700); err != nil {
		t.Fatal(err)
	}
	for _, name := range []string{"webview.log", "bunker-view.json", "game.db"} {
		if err := os.WriteFile(filepath.Join(data, name), []byte(name), 0600); err != nil {
			t.Fatal(err)
		}
	}
	archive := filepath.Join(root, "Журнал.zip")
	if err := saveLogArchive(root, archive); err != nil {
		t.Fatal(err)
	}
	if saveLogArchive(root, archive) == nil || saveLogArchive(root, archive+".log") == nil {
		t.Fatal("export must use a new ZIP file")
	}
	z, err := zip.OpenReader(archive)
	if err != nil {
		t.Fatal(err)
	}
	defer z.Close()
	if _, err := z.Open("data/webview.log"); err != nil || len(z.File) != 2 {
		t.Fatalf("expected only webview.log and info.txt, got %v (%v)", z.File, err)
	}
	partial := filepath.Join(root, "partial.zip")
	if saveLogArchive(filepath.Join(root, "missing"), partial) == nil {
		t.Fatal("expected an export failure")
	}
	if _, err := os.Stat(partial); !os.IsNotExist(err) {
		t.Fatal("failed export left a partial archive")
	}
}

func TestInGameLogDownload(t *testing.T) {
	root := t.TempDir()
	logs := []string{"game/frame-state.log", "game/runtime.log", "game/managed-profile.tsv", "data/player.log", "data/server.log.1",
		"data/fsr31.log", "data/bundle-converter.log", "data/pods/patcher/last-patch.log", "game/Crashes/run-1/error.log"}
	files := append([]string{masterName, "data/update-error.txt", "data/server/game.db", "data/server/auth.key", "data/assets/unrelated.log", "data/resource-link.txt"}, logs...)
	for _, name := range files {
		file := filepath.Join(root, name)
		if err := os.MkdirAll(filepath.Dir(file), 0700); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(file, []byte(name), 0600); err != nil {
			t.Fatal(err)
		}
	}
	menu, err := startLauncher(root, "", root, filepath.Join(root, masterName), "", true, true, nil)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(menu.close)
	resp, err := http.Get(menu.homeURL + "logs.zip")
	if err != nil {
		t.Fatal(err)
	}
	defer resp.Body.Close()
	if resp.StatusCode != 200 || resp.Header.Get("Content-Type") != "application/zip" || !strings.Contains(resp.Header.Get("Content-Disposition"), ".zip") {
		t.Fatalf("download: %s %v", resp.Status, resp.Header)
	}
	raw, err := io.ReadAll(resp.Body)
	if err != nil {
		t.Fatal(err)
	}
	z, err := zip.NewReader(bytes.NewReader(raw), int64(len(raw)))
	if err != nil {
		t.Fatal(err)
	}
	for _, name := range logs {
		f, err := z.Open(name)
		if err != nil {
			t.Fatal(err)
		}
		b, err := io.ReadAll(f)
		f.Close()
		if err != nil || string(b) != name {
			t.Fatalf("bad data for %s: %v", name, err)
		}
	}
	if _, err := z.Open("info.txt"); err != nil {
		t.Fatal(err)
	}
	if _, err := z.Open("data/last-update-error.log"); err != nil {
		t.Fatal(err)
	}
	if len(z.File) != len(logs)+2 {
		t.Fatalf("unexpected ZIP entry count: %d", len(z.File))
	}
}

func TestPreviousRunLogs(t *testing.T) {
	root := t.TempDir()
	write := func(name, text string) {
		t.Helper()
		file := filepath.Join(root, name)
		if err := os.MkdirAll(filepath.Dir(file), 0700); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(file, []byte(text), 0600); err != nil {
			t.Fatal(err)
		}
	}
	read := func(name string) string {
		b, _ := os.ReadFile(filepath.Join(root, name))
		return string(b)
	}
	data, game := filepath.Join(root, "data"), filepath.Join(root, "game")
	// The run that crashed, then two starts after it.
	for name, text := range map[string]string{"data/server.log": "crashed", "data/player.log": "crashed", "data/last-update-error.log": "kept",
		"data/update-error.txt": "kept", "data/launcher.json": "{}", "game/runtime.log": "crashed", "game/boundary.txt": "il2cpp_raise_exception",
		"game/managed-profile.tsv": "kept"} {
		write(name, text)
	}
	keepPreviousRun(data, game, filepath.Join(root, "missing"))
	for _, name := range []string{"data/previous/server.log", "data/previous/player.log", "game/previous/runtime.log"} {
		if read(name) != "crashed" {
			t.Errorf("%s was not kept", name)
		}
	}
	if read("game/previous/boundary.txt") != "il2cpp_raise_exception" || read("game/boundary.txt") != "" {
		t.Error("the player's stop note did not move with its run")
	}
	for _, name := range []string{"data/last-update-error.log", "data/update-error.txt", "data/launcher.json", "game/managed-profile.tsv"} {
		if read(name) == "" {
			t.Errorf("%s moved", name)
		}
	}
	if read("data/server.log") != "" {
		t.Error("the old server log stayed in place")
	}
	// A folder with nothing new keeps the run it has.
	keepPreviousRun(data, game)
	if read("data/previous/server.log") != "crashed" {
		t.Error("an empty start dropped the previous run")
	}
	write("data/server.log", "next")
	keepPreviousRun(data, game)
	if read("data/previous/server.log") != "next" || read("data/previous/player.log") != "" || read("game/previous/runtime.log") != "crashed" {
		t.Error("previous does not hold exactly the last run of each folder")
	}
	var out bytes.Buffer
	if err := writeLogArchive(&out, root); err != nil {
		t.Fatal(err)
	}
	archive, err := zip.NewReader(bytes.NewReader(out.Bytes()), int64(out.Len()))
	if err != nil {
		t.Fatal(err)
	}
	names := map[string]bool{}
	for _, file := range archive.File {
		names[file.Name] = true
	}
	for _, name := range []string{"data/previous/server.log", "game/previous/runtime.log", "game/previous/boundary.txt"} {
		if !names[name] {
			t.Errorf("the export lacks %s: %v", name, names)
		}
	}
}
