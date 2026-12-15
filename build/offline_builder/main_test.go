package main

import (
	"archive/tar"
	"bytes"
	"crypto/sha256"
	"encoding/binary"
	"encoding/hex"
	"encoding/json"
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func sum(data []byte) string {
	s := sha256.Sum256(data)
	return hex.EncodeToString(s[:])
}

// stage writes a builder folder and returns it with the digest of its manifest.
func stage(t *testing.T) (string, string) {
	t.Helper()
	root := t.TempDir()
	files := map[string][]byte{
		"site/windows-worker.js":                   []byte("// worker"),
		"site/windows/compiler.mjs":                []byte("export {}"),
		"site/windows/lift.wasm":                   []byte("\x00asm"),
		"linux/reincomp-linux-x86_64-9.9.9.tar.gz": bytes.Repeat([]byte("runtime"), 300),
	}
	m := manifest{Format: 1, Version: "9.9.9", BunkerVersion: "1.0.0", WindowsRuntime: strings.Repeat("a", 64), Files: map[string]string{}}
	for name, data := range files {
		path := filepath.Join(root, filepath.FromSlash(name))
		os.MkdirAll(filepath.Dir(path), 0o755)
		if err := os.WriteFile(path, data, 0o644); err != nil {
			t.Fatal(err)
		}
		m.Files[name] = sum(data)
	}
	asset := "reincomp-linux-x86_64-9.9.9.tar.gz"
	m.LinuxRelease = linuxRelease{ReincompVersion: "9.9.9", BunkerVersion: "1.0.0", Asset: asset, SHA256: m.Files["linux/"+asset], Size: 2100}
	raw, _ := json.Marshal(m)
	os.WriteFile(filepath.Join(root, "builder.json"), raw, 0o644)
	// Beside the site but not in the manifest: never served.
	os.WriteFile(filepath.Join(root, "site", "stray.js"), []byte("stray"), 0o644)
	return root, sum(raw)
}

func TestManifestIsChecked(t *testing.T) {
	root, digest := stage(t)
	if _, err := loadManifest(root, digest); err != nil {
		t.Fatal(err)
	}
	if _, err := loadManifest(root, strings.Repeat("0", 64)); err == nil {
		t.Error("a builder.json other than the released one was accepted")
	}
	os.WriteFile(filepath.Join(root, "site", "windows", "compiler.mjs"), []byte("export {evil}"), 0o644)
	if _, err := loadManifest(root, digest); err == nil || !strings.Contains(err.Error(), "site/windows/compiler.mjs") {
		t.Errorf("a changed build file was accepted: %v", err)
	}
	os.Remove(filepath.Join(root, "site", "windows", "lift.wasm"))
	os.WriteFile(filepath.Join(root, "site", "windows", "compiler.mjs"), []byte("export {}"), 0o644)
	if _, err := loadManifest(root, digest); err == nil {
		t.Error("a missing build file was accepted")
	}
}

func TestManifestNamesStayInside(t *testing.T) {
	for _, name := range []string{"../x", "/x", "a/../b", "a//b", `a\b`, "c:/x", "", "a/./b"} {
		if safeName(name) {
			t.Errorf("%q accepted", name)
		}
	}
	if !safeName("site/windows/link/runtime-link.json") {
		t.Error("an ordinary name refused")
	}
}

func served(t *testing.T) (*builder, *httptest.Server) {
	t.Helper()
	root, digest := stage(t)
	m, err := loadManifest(root, digest)
	if err != nil {
		t.Fatal(err)
	}
	b := &builder{root: root, out: filepath.Join(t.TempDir(), "output"), token: "secret", m: m, done: make(chan result, 1)}
	server := httptest.NewServer(b)
	t.Cleanup(server.Close)
	return b, server
}

func get(t *testing.T, url string) (int, string, string) {
	t.Helper()
	res, err := http.Get(url)
	if err != nil {
		t.Fatal(err)
	}
	defer res.Body.Close()
	body, _ := io.ReadAll(res.Body)
	return res.StatusCode, res.Header.Get("Content-Type"), string(body)
}

func TestServesOnlyTheCheckedSite(t *testing.T) {
	_, server := served(t)
	for path, kind := range map[string]string{
		"/secret/":                     "text/html; charset=utf-8",
		"/secret/builder.js":           "text/javascript",
		"/secret/windows-worker.js":    "text/javascript",
		"/secret/windows/compiler.mjs": "text/javascript",
		"/secret/windows/lift.wasm":    "application/wasm",
		"/secret/info":                 "application/json",
	} {
		if code, got, _ := get(t, server.URL+path); code != 200 || got != kind {
			t.Errorf("%s: %d %s", path, code, got)
		}
	}
	for _, path := range []string{"/", "/other/windows-worker.js", "/secret/stray.js", "/secret/../builder.json",
		"/secret/%2e%2e/builder.json", "/secret/input/apk", "/secret/builder.json", "/secret/windows/"} {
		if code, _, _ := get(t, server.URL+path); code != 404 {
			t.Errorf("%s: %d, want 404", path, code)
		}
	}
	_, _, info := get(t, server.URL+"/secret/info")
	if !strings.Contains(info, `"version":"9.9.9"`) || !strings.Contains(info, `"auto":""`) {
		t.Errorf("info: %s", info)
	}
}

func TestSavesTheWindowsBuild(t *testing.T) {
	b, server := served(t)
	exe := append([]byte("MZ"), bytes.Repeat([]byte{7}, 4096)...)
	res, err := http.Post(server.URL+"/secret/result/windows", "application/octet-stream", bytes.NewReader(exe))
	if err != nil || res.StatusCode != 200 {
		t.Fatal(err, res.StatusCode)
	}
	saved, err := os.ReadFile(filepath.Join(b.out, windowsName))
	if err != nil || !bytes.Equal(saved, exe) {
		t.Fatal("the EXE was not saved as sent", err)
	}
	res, _ = http.Post(server.URL+"/secret/result/windows", "application/octet-stream", bytes.NewReader(bytes.Repeat([]byte{1}, 4096)))
	if res.StatusCode == 200 {
		t.Error("something that is no executable was saved")
	}
	if now, _ := os.ReadFile(filepath.Join(b.out, windowsName)); !bytes.Equal(now, exe) {
		t.Error("a refused build replaced the saved one")
	}
	if _, err := os.Stat(filepath.Join(b.out, windowsName+".partial")); err == nil {
		t.Error("a refused build was left behind")
	}
}

// A build that carries a player package is saved as the launcher and its data file.
func TestWindowsBuildIsSavedAsTwoFiles(t *testing.T) {
	b, server := served(t)
	launcher := append([]byte("MZ"), bytes.Repeat([]byte{7}, 1024)...)
	pack := append(bytes.Repeat([]byte{3}, 2000), []byte(`{"format":1}`)...)
	pack = append(pack, "BUNKER.WINDOWS.1"...)
	pack = binary.LittleEndian.AppendUint32(pack, 12)
	pack = binary.LittleEndian.AppendUint64(pack, 2000)
	res, err := http.Post(server.URL+"/secret/result/windows", "application/octet-stream", bytes.NewReader(append(append([]byte{}, launcher...), pack...)))
	if err != nil || res.StatusCode != 200 {
		t.Fatal(err, res.StatusCode)
	}
	if saved, err := os.ReadFile(filepath.Join(b.out, windowsName)); err != nil || !bytes.Equal(saved, launcher) {
		t.Error("the launcher was not saved by itself", err)
	}
	if saved, err := os.ReadFile(filepath.Join(b.out, windowsData)); err != nil || !bytes.Equal(saved, pack) {
		t.Error("the data file is not the player package", err)
	}
	if _, err := os.Stat(filepath.Join(b.out, windowsData+".partial")); err == nil {
		t.Error("a partial data file was left behind")
	}
}

func TestJPOutputIsIsolated(t *testing.T) {
	b, _ := served(t)
	launcher := append([]byte("MZ"), bytes.Repeat([]byte{7}, 1024)...)
	pack := append(bytes.Repeat([]byte{3}, 2000), []byte(`{"format":1}`)...)
	pack = append(pack, "BUNKER.WINDOWS.1"...)
	pack = binary.LittleEndian.AppendUint32(pack, 12)
	pack = binary.LittleEndian.AppendUint64(pack, 2000)
	exe := append(append([]byte{}, launcher...), pack...)
	if _, err := b.save("windows-jp", bytes.NewReader(exe)); err == nil {
		t.Fatal("a Global-only builder accepted a JP result")
	}
	asset := "reincomp-linux-jp-x86_64-9.9.9.tar.gz"
	b.m.JP = &japaneseRelease{WindowsRuntime: strings.Repeat("b", 64), LinuxRelease: linuxRelease{Asset: asset}}
	if _, err := b.save("windows-jp", bytes.NewReader(exe)); err != nil {
		t.Fatal(err)
	}
	for name, want := range map[string][]byte{"NierReincarnationJP.exe": launcher, "NierReincarnationJP.pak": pack} {
		got, err := os.ReadFile(filepath.Join(b.out, name))
		if err != nil || !bytes.Equal(got, want) {
			t.Fatal(name, err)
		}
	}
	if err := os.WriteFile(filepath.Join(b.root, "linux", asset), []byte("JP runtime"), 0644); err != nil {
		t.Fatal(err)
	}
	var download bytes.Buffer
	tw := tar.NewWriter(&download)
	const folder = "NieR Reincarnation JP/"
	tw.WriteHeader(&tar.Header{Name: folder + "Play.sh", Mode: 0755, Size: 4})
	tw.Write([]byte("play"))
	tw.Close()
	result, err := b.save("linux-jp", &download)
	if err != nil || filepath.Base(result) != "NieR-Reincarnation-JP-Linux-x86_64.tar" {
		t.Fatal(result, err)
	}
	f, err := os.Open(result)
	if err != nil {
		t.Fatal(err)
	}
	defer f.Close()
	tr := tar.NewReader(f)
	for _, name := range []string{"Play.sh", asset} {
		h, err := tr.Next()
		if err != nil || h.Name != folder+name {
			t.Fatal(name, err)
		}
	}
	if got, err := io.ReadAll(tr); err != nil || string(got) != "JP runtime" {
		t.Fatal("wrong Linux runtime", err)
	}
	for _, name := range []string{windowsName, windowsData, linuxName} {
		if _, err := os.Stat(filepath.Join(b.out, name)); !os.IsNotExist(err) {
			t.Fatal("JP wrote to the Global output", name)
		}
	}
}

// The Linux download gains the runtime archive beside Play.sh, so Play.sh downloads nothing.
func TestLinuxBuildCarriesTheRuntime(t *testing.T) {
	b, server := served(t)
	var download bytes.Buffer
	tw := tar.NewWriter(&download)
	play := []byte("#!/usr/bin/env bash\n")
	tw.WriteHeader(&tar.Header{Name: linuxFolder + "Play.sh", Mode: 0o755, Size: int64(len(play)), Format: tar.FormatUSTAR})
	tw.Write(play)
	tw.Close()
	res, err := http.Post(server.URL+"/secret/result/linux", "application/x-tar", bytes.NewReader(download.Bytes()))
	if err != nil || res.StatusCode != 200 {
		t.Fatal(err, res.StatusCode)
	}
	f, err := os.Open(filepath.Join(b.out, linuxName))
	if err != nil {
		t.Fatal(err)
	}
	defer f.Close()
	members := map[string][]byte{}
	modes := map[string]int64{}
	tr := tar.NewReader(f)
	for {
		h, err := tr.Next()
		if err == io.EOF {
			break
		}
		if err != nil {
			t.Fatal(err)
		}
		members[h.Name], _ = io.ReadAll(tr)
		modes[h.Name] = h.Mode
	}
	asset := b.m.LinuxRelease.Asset
	if len(members) != 2 || !bytes.Equal(members[linuxFolder+"Play.sh"], play) || modes[linuxFolder+"Play.sh"] != 0o755 {
		t.Errorf("the download's own members changed: %v", modes)
	}
	if sum(members[linuxFolder+asset]) != b.m.LinuxRelease.SHA256 {
		t.Error("the runtime beside Play.sh is not the pinned one")
	}
	if info, _ := f.Stat(); info.Size()%512 != 0 {
		t.Error("the archive is not made of whole blocks")
	}
	res, _ = http.Post(server.URL+"/secret/result/linux", "application/x-tar", bytes.NewReader(bytes.Repeat([]byte{1}, 4096)))
	if res.StatusCode == 200 {
		t.Error("something that is no tar archive was saved")
	}
}

func TestCommandLineBuildReadsTheGivenFiles(t *testing.T) {
	b, server := served(t)
	apk := filepath.Join(t.TempDir(), "game.apk")
	os.WriteFile(apk, []byte("apk bytes"), 0o644)
	b.inputs = map[string]string{"apk": apk}
	b.auto = "windows"
	if code, _, body := get(t, server.URL+"/secret/input/apk"); code != 200 || body != "apk bytes" {
		t.Errorf("input/apk: %d %q", code, body)
	}
	if code, _, _ := get(t, server.URL+"/secret/input/other"); code != 404 {
		t.Error("an input that was not given was served")
	}
	http.Post(server.URL+"/secret/failed", "text/plain", strings.NewReader("Build failed: test"))
	select {
	case r := <-b.done:
		if r.err == nil {
			t.Error("a failed build ended without an error")
		}
	default:
		t.Error("a failed build did not end the command")
	}
}
