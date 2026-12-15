package main

import (
	"bytes"
	"compress/gzip"
	"crypto/sha256"
	"encoding/binary"
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"testing"
)

func makePortable(t *testing.T, exe, version, extra string, corrupt bool) {
	t.Helper()
	var payload []byte
	var members []playerFile
	names := []string{"game/WindowsPlayer.exe", "server/bunker-server.exe", "data/import-master.bin.e"}
	if extra != "" {
		names = append(names, extra)
	}
	format := 1
	for _, name := range names {
		b := []byte(version + name)
		hash := fmt.Sprintf("%x", sha256.Sum256(b))
		member := playerFile{Path: name, Size: int64(len(b)), Chunks: []string{hash}}
		if name == "game/GuestRuntime.dll" {
			var buf bytes.Buffer
			w := gzip.NewWriter(&buf)
			if _, err := w.Write(b); err != nil {
				t.Fatal(err)
			}
			if err := w.Close(); err != nil {
				t.Fatal(err)
			}
			b = buf.Bytes()
			format = 2
			member.Compression = "gzip"
			member.StoredSize = int64(len(b))
		}
		if corrupt && name == names[len(names)-1] {
			b[len(b)-1] ^= 1
		}
		payload = append(payload, b...)
		members = append(members, member)
	}
	manifest, err := json.Marshal(map[string]any{"format": format, "files": members})
	if err != nil {
		t.Fatal(err)
	}
	footer := []byte(packageMagic)
	footer = binary.LittleEndian.AppendUint32(footer, uint32(len(manifest)))
	footer = binary.LittleEndian.AppendUint64(footer, uint64(len(payload)))
	all := append([]byte("MZ"), payload...)
	all = append(all, manifest...)
	if err = os.WriteFile(exe, append(all, footer...), 0600); err != nil {
		t.Fatal(err)
	}
}

func TestPortableStartupCleansUpdateStages(t *testing.T) {
	if runtime.GOOS != "windows" {
		t.Skip("requires Windows sharing and portable startup")
	}
	outer := t.TempDir()
	exe := filepath.Join(outer, "player.exe")
	makePortable(t, exe, "v1", "", false)
	start := func() {
		t.Helper()
		inst, err := playerInstallation(exe)
		if err != nil {
			t.Fatal(err)
		}
		inst.close()
	}
	stage := func(files ...string) string {
		t.Helper()
		dir, err := os.MkdirTemp(outer, updatePrefix)
		if err != nil {
			t.Fatal(err)
		}
		for _, file := range files {
			if err := os.WriteFile(filepath.Join(dir, file), []byte(file), 0600); err != nil {
				t.Fatal(err)
			}
		}
		return dir
	}
	absent := func(dir string) {
		t.Helper()
		if _, err := os.Lstat(dir); !os.IsNotExist(err) {
			t.Fatalf("expected %s to be gone, stat: %v", dir, err)
		}
	}
	start()
	legacy := stage("player.exe")
	retired := stage("old.exe")
	active := stage("player.exe", ".active")
	locked := stage("old.exe")
	unrelated := stage("notes.txt")
	recovery := stage("player.exe", "old.exe")
	splitRecovery := stage("old.exe", "player.pak")
	discarded := stage("player.exe", "player.pak")
	handle, err := os.Open(filepath.Join(active, ".active"))
	if err != nil {
		t.Fatal(err)
	}
	defer handle.Close()
	held, err := os.Open(filepath.Join(locked, "old.exe"))
	if err != nil {
		t.Fatal(err)
	}
	defer held.Close()
	start()
	absent(legacy)
	absent(retired)
	absent(discarded)
	for _, file := range []string{filepath.Join(active, "player.exe"), filepath.Join(locked, "old.exe"),
		filepath.Join(unrelated, "notes.txt"), filepath.Join(recovery, "old.exe"),
		filepath.Join(splitRecovery, "old.exe"), filepath.Join(splitRecovery, "player.pak")} {
		if !regularFile(file) {
			t.Fatalf("startup removed %s", file)
		}
	}
	held.Close()
	handle.Close()
	start()
	absent(active)
	absent(locked)
}

func TestPortableInstallAndRetry(t *testing.T) {
	if runtime.GOOS != "windows" {
		t.Skip("uses Windows player instance locking")
	}
	outer := t.TempDir()
	exe := filepath.Join(outer, "Nier Reincarnation.exe")
	makePortable(t, exe, "v1", "", false)
	first, err := playerInstallation(exe)
	if err != nil {
		t.Fatal(err)
	}
	if _, err := playerInstallation(exe); err == nil {
		first.close()
		t.Fatal("two concurrent installations")
	}
	first.close()
	save := filepath.Join(first.root, "data", "save")
	if err := os.WriteFile(save, []byte("keep"), 0600); err != nil {
		t.Fatal(err)
	}
	for _, tc := range []struct {
		path    string
		corrupt bool
	}{{"../outside", false}, {"data/save", false}, {"", true}, {"game/windowsplayer.exe", false}, {"game/GuestRuntime.dll", true}} {
		makePortable(t, exe, "v2", tc.path, tc.corrupt)
		if inst, err := playerInstallation(exe); err == nil {
			inst.close()
			t.Fatalf("accepted invalid package %+v", tc)
		}
		b, err := os.ReadFile(filepath.Join(first.root, "game", "WindowsPlayer.exe"))
		if err != nil || string(b) != "v1game/WindowsPlayer.exe" {
			t.Fatal("damaged previous installation", err)
		}
	}
	makePortable(t, exe, "v2", "game/GuestRuntime.dll", false)
	second, err := playerInstallation(exe)
	if err != nil {
		t.Fatal(err)
	}
	defer second.close()
	for name, want := range map[string]string{save: "keep", filepath.Join(second.root, "game", "WindowsPlayer.exe"): "v2game/WindowsPlayer.exe", filepath.Join(second.root, "game", "GuestRuntime.dll"): "v2game/GuestRuntime.dll"} {
		b, err := os.ReadFile(name)
		if err != nil || string(b) != want {
			t.Fatalf("%s: %q, %v", name, b, err)
		}
	}
}

func TestPortableInstallClearsAbandonedStaging(t *testing.T) {
	previous := lockPlayerPackage
	lockPlayerPackage = func(string) (func(), error) { return func() {}, nil }
	defer func() { lockPlayerPackage = previous }()
	outer := t.TempDir()
	exe := filepath.Join(outer, "Nier Reincarnation.exe")
	makePortable(t, exe, "v1", "", false)
	// A launcher that was closed mid-install leaves its staging folder behind.
	install := filepath.Join(outer, playerDirectory)
	abandoned := filepath.Join(install, ".install-3287437195", "game")
	if err := os.MkdirAll(abandoned, 0755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(install, ".owner"), []byte("Bunker portable player 1"), 0600); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(abandoned, "WindowsPlayer.exe"), []byte("partial"), 0600); err != nil {
		t.Fatal(err)
	}
	inst, err := playerInstallation(exe)
	if err != nil {
		t.Fatal(err)
	}
	defer inst.close()
	items, err := os.ReadDir(install)
	if err != nil {
		t.Fatal(err)
	}
	for _, item := range items {
		if strings.HasPrefix(item.Name(), ".install-") {
			t.Fatalf("staging folder %s was left behind", item.Name())
		}
	}
	if b, err := os.ReadFile(filepath.Join(install, "game", "WindowsPlayer.exe")); err != nil || string(b) != "v1game/WindowsPlayer.exe" {
		t.Fatalf("installed player: %q, %v", b, err)
	}
}

// A two-file build is the one-file build cut where the executable ends.
func TestPortableDataFileBesideTheExecutable(t *testing.T) {
	previous := lockPlayerPackage
	lockPlayerPackage = func(string) (func(), error) { return func() {}, nil }
	defer func() { lockPlayerPackage = previous }()
	outer := t.TempDir()
	exe := filepath.Join(outer, "Nier Reincarnation.exe")
	makePortable(t, exe, "v1", "game/GuestRuntime.dll", false)
	whole, err := os.ReadFile(exe)
	if err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(exe, whole[:2], 0600); err != nil {
		t.Fatal(err)
	}
	if runtime.GOOS == "windows" {
		_, err := playerInstallation(exe)
		if err == nil || !strings.Contains(err.Error(), "Nier Reincarnation.pak is missing") || !strings.Contains(err.Error(), outer) {
			t.Fatalf("a missing data file: %v", err)
		}
	}
	pak := filepath.Join(outer, "Nier Reincarnation.pak")
	if err := os.WriteFile(pak, whole[2:len(whole)-1], 0600); err != nil {
		t.Fatal(err)
	}
	if inst, err := playerInstallation(exe); err == nil {
		inst.close()
		t.Fatal("accepted a truncated data file")
	}
	if err := os.WriteFile(pak, whole[2:], 0600); err != nil {
		t.Fatal(err)
	}
	inst, err := playerInstallation(exe)
	if err != nil {
		t.Fatal(err)
	}
	defer inst.close()
	if inst.root != filepath.Join(outer, playerDirectory) {
		t.Fatalf("installed into %s", inst.root)
	}
	for _, name := range []string{"game/WindowsPlayer.exe", "game/GuestRuntime.dll"} {
		if b, err := os.ReadFile(filepath.Join(inst.root, filepath.FromSlash(name))); err != nil || string(b) != "v1"+name {
			t.Fatalf("%s: %q, %v", name, b, err)
		}
	}
	// The package inside a one-file executable wins over a data file left beside it.
	makePortable(t, exe, "v2", "", false)
	inst.close()
	second, err := playerInstallation(exe)
	if err != nil {
		t.Fatal(err)
	}
	defer second.close()
	if b, err := os.ReadFile(filepath.Join(second.root, "game", "WindowsPlayer.exe")); err != nil || string(b) != "v2game/WindowsPlayer.exe" {
		t.Fatalf("one-file build beside a data file: %q, %v", b, err)
	}
	// A normal build (a game folder beside the launcher) has no package at all.
	plain := t.TempDir()
	if err := os.Mkdir(filepath.Join(plain, "game"), 0755); err != nil {
		t.Fatal(err)
	}
	launcher := filepath.Join(plain, "reincomp.exe")
	if err := os.WriteFile(launcher, []byte("MZ"), 0600); err != nil {
		t.Fatal(err)
	}
	if inst, err := playerInstallation(launcher); err != nil || inst.root != plain {
		t.Fatalf("normal build: %+v, %v", inst, err)
	}
}

// An update from a one-file release leaves a one-file player, which the new launcher cuts in two.
func TestSplitPackage(t *testing.T) {
	previous := lockPlayerPackage
	lockPlayerPackage = func(string) (func(), error) { return func() {}, nil }
	defer func() { lockPlayerPackage = previous }()
	outer := t.TempDir()
	exe := filepath.Join(outer, "NierReincarnation.exe")
	makePortable(t, exe, "v1", "", false)
	whole, err := os.ReadFile(exe)
	if err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(outer, "NierReincarnation.pak"), []byte("stale"), 0600); err != nil {
		t.Fatal(err)
	}
	f, err := os.Open(exe)
	if err != nil {
		t.Fatal(err)
	}
	err = splitPackage(exe, f, 2, int64(len(whole)))
	if err != nil {
		t.Fatal(err)
	}
	if b, err := os.ReadFile(exe); err != nil || string(b) != "MZ" {
		t.Fatalf("the executable: %q, %v", b, err)
	}
	if b, err := os.ReadFile(filepath.Join(outer, "NierReincarnation.pak")); err != nil || !bytes.Equal(b, whole[2:]) {
		t.Fatal("the data file is not the package", err)
	}
	if _, err := os.Stat(filepath.Join(outer, "NierReincarnation.pak.partial")); err == nil {
		t.Fatal("a partial data file was left behind")
	}
	// The old image waits in a stage folder that the next start removes.
	inst, err := playerInstallation(exe)
	if err != nil {
		t.Fatal(err)
	}
	inst.close()
	items, _ := os.ReadDir(outer)
	for _, item := range items {
		if strings.HasPrefix(item.Name(), updatePrefix) {
			t.Fatalf("%s was left behind", item.Name())
		}
	}
	if b, err := os.ReadFile(filepath.Join(inst.root, "game", "WindowsPlayer.exe")); err != nil || string(b) != "v1game/WindowsPlayer.exe" {
		t.Fatalf("installed player: %q, %v", b, err)
	}
}
