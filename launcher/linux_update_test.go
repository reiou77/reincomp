package main

import (
	"archive/tar"
	"archive/zip"
	"bytes"
	"compress/gzip"
	"context"
	"crypto/sha256"
	"encoding/json"
	"fmt"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"testing"
)

const testPlayScript = "#!/usr/bin/env bash\nasset='@ASSET@'\ndigest='@SHA256@'\nversion='@VERSION@'\nexec \"$runtime/launcher\" \"$@\"\n"

// A release as its four publishers serve it: the newest tag, Bunker's site,
// the tag's release.lock.json and the runtime archive.
type fakeRelease struct {
	archive, notices []byte
	digest           string
	lockDigest       string // what the tag's release.lock.json names
	truncate         bool   // the archive download stops early
}

func (f *fakeRelease) serve(t *testing.T) {
	t.Helper()
	if f.lockDigest == "" {
		f.lockDigest = f.digest
	}
	pin := func(digest string) map[string]any {
		return map[string]any{"reincompVersion": "99.0.0", "bunkerVersion": "9.9.9", "asset": linuxPrefix + "99.0.0.tar.gz",
			"sha256": digest, "size": len(f.archive)}
	}
	channel := func(key, digest string) map[string]any {
		data := map[string]any{key: pin(digest)}
		if gameRegion == "jp" {
			return map[string]any{"jp": data}
		}
		return data
	}
	answer := func(w http.ResponseWriter, value any) { json.NewEncoder(w).Encode(value) }
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch r.URL.Path {
		case "/latest":
			answer(w, map[string]any{"tag_name": "v99.0.0"})
		case "/site/version.json":
			answer(w, channel("linuxRelease", f.digest))
		case "/tagged/v99.0.0/release.lock.json":
			answer(w, channel("linuxRuntime", f.lockDigest))
		case "/download/v99.0.0/" + linuxPrefix + "99.0.0.tar.gz":
			body := f.archive
			w.Header().Set("Content-Length", fmt.Sprint(len(body)))
			if f.truncate {
				body = body[:len(body)/2]
			}
			w.Write(body)
		case "/site/bundles/notices.json":
			answer(w, map[string]any{"parts": []string{"notices.zip.001", "notices.zip.002"}, "size": len(f.notices),
				"sha256": fmt.Sprintf("%x", sha256.Sum256(f.notices))})
		case "/site/bundles/notices.zip.001":
			w.Write(f.notices[:3])
		case "/site/bundles/notices.zip.002":
			w.Write(f.notices[3:])
		case "/site/linux-play.sh":
			w.Write([]byte(testPlayScript))
		default:
			http.NotFound(w, r)
		}
	}))
	t.Cleanup(server.Close)
	t.Setenv("REINCOMP_UPDATE_TEST_ORIGIN", server.URL)
}

// A runtime archive whose Python stands in for the master data patch.
func fakeRuntime(t *testing.T, metadata []byte, tables string) ([]byte, string) {
	t.Helper()
	patched := append([]byte(nil), metadata...)
	patched[1] = 'X'
	plan := fmt.Sprintf(`{"region":"%s","metadata":{"path":"assets/metadata","sourceSHA256":"%x","patchedSHA256":"%x","edits":[{"offset":1,"bytes":"58"}]},"masterTablesSHA256":"%s"}`,
		gameRegion, sha256.Sum256(metadata), sha256.Sum256(patched), strings.Repeat("a", 64))
	var packed bytes.Buffer
	zipped := gzip.NewWriter(&packed)
	archive := tar.NewWriter(zipped)
	for _, file := range []struct {
		name, content string
		mode          int64
	}{
		{"launcher", "new launcher", 0755},
		{"tools/update.json", plan, 0644},
		{"python/bin/python3", "#!/bin/sh\nfor last; do :; done\nprintf 'new master' > \"$last\"\necho " + tables + "\n", 0755},
	} {
		archive.WriteHeader(&tar.Header{Name: file.name, Mode: file.mode, Size: int64(len(file.content)), Typeflag: tar.TypeReg})
		archive.Write([]byte(file.content))
	}
	archive.Close()
	zipped.Close()
	return packed.Bytes(), fmt.Sprintf("%x", sha256.Sum256(packed.Bytes()))
}

func updatableInstall(t *testing.T) (root string, metadata []byte) {
	t.Helper()
	root, _ = linuxInstall(t)
	metadata = []byte("metadata of the game")
	var apk bytes.Buffer
	z := zip.NewWriter(&apk)
	member, _ := z.Create("assets/metadata")
	member.Write(metadata)
	z.Close()
	write(t, filepath.Join(root, "game.apk"), apk.String(), 0644)
	for name, content := range map[string]string{"original-master.bin.e": "original master", inputMasterName: "old master",
		"global-metadata.dat": "old metadata", "notices.zip": "old", "Play.sh": "old play"} {
		write(t, filepath.Join(root, name), content, 0644)
	}
	state := at(root).data
	write(t, filepath.Join(state, "save", "game.db"), "save", 0644)
	write(t, filepath.Join(state, "launcher.json"), `{"theme":"dark"}`, 0644)
	write(t, filepath.Join(state, strings.Repeat("0", 64), "launcher"), "old launcher", 0755)
	write(t, filepath.Join(state, "player-"+strings.Repeat("0", 64), "Reincarnation.x86_64"), "old player", 0755)
	return root, metadata
}

func TestLinuxUpdateReplacesTheInstallation(t *testing.T) {
	if runtime.GOOS == "windows" {
		t.Skip("shell stand-ins")
	}
	root, metadata := updatableInstall(t)
	release := &fakeRelease{notices: []byte("new notice pack")}
	release.archive, release.digest = fakeRuntime(t, metadata, strings.Repeat("a", 64))
	release.serve(t)
	found, err := checkLinuxRelease(context.Background(), "0.3.15", http.DefaultClient)
	if err != nil || !found.installable() || found.Runtime != release.digest || found.Bunker != "9.9.9" {
		t.Fatalf("release = %+v, %v", found, err)
	}
	var steps []string
	if err := linuxUpdate(context.Background(), root, found, func(s string) { steps = append(steps, s) }); err != nil {
		t.Fatalf("update failed after %q: %v", steps, err)
	}
	state := at(root).data
	for name, want := range map[string]string{
		"global-metadata.dat": "mXtadata of the game", inputMasterName: "new master", "notices.zip": "new notice pack",
		"Play.sh":               strings.NewReplacer("@ASSET@", found.Asset, "@SHA256@", release.digest, "@VERSION@", "99.0.0").Replace(testPlayScript),
		"original-master.bin.e": "original master",
		filepath.Join(linuxState, release.digest, "launcher"): "new launcher",
		filepath.Join(linuxState, "save", "game.db"):          "save",
		filepath.Join(linuxState, "launcher.json"):            `{"theme":"dark"}`,
	} {
		if got, _ := os.ReadFile(filepath.Join(root, name)); string(got) != want {
			t.Errorf("%s = %q, want %q", name, got, want)
		}
	}
	if info, err := os.Stat(filepath.Join(root, "Play.sh")); err != nil || info.Mode()&0111 == 0 {
		t.Error("Play.sh is not executable")
	}
	for _, gone := range []string{strings.Repeat("0", 64), "player-" + strings.Repeat("0", 64), "update"} {
		if _, err := os.Stat(filepath.Join(state, gone)); !os.IsNotExist(err) {
			t.Errorf("%s was left behind", gone)
		}
	}
	if err := finishLinuxUpdate(root); err != errNoUpdate {
		t.Fatalf("a finished update gave %v", err)
	}
}

func TestLinuxUpdateFailuresKeepTheInstallation(t *testing.T) {
	if runtime.GOOS == "windows" {
		t.Skip("shell stand-ins")
	}
	for name, spoil := range map[string]func(*fakeRelease, *windowsRelease){
		"a runtime that differs from its digest": func(f *fakeRelease, r *windowsRelease) { f.archive[len(f.archive)-9] ^= 1 },
		"an interrupted download":                func(f *fakeRelease, r *windowsRelease) { f.truncate = true },
		"master data that differs":               nil,
	} {
		t.Run(name, func(t *testing.T) {
			root, metadata := updatableInstall(t)
			tables := strings.Repeat("a", 64)
			if spoil == nil {
				tables = strings.Repeat("b", 64)
			}
			release := &fakeRelease{notices: []byte("new notice pack")}
			release.archive, release.digest = fakeRuntime(t, metadata, tables)
			found := windowsRelease{Version: "99.0.0", Bunker: "9.9.9", Runtime: release.digest, Executable: release.digest,
				Asset: linuxPrefix + "99.0.0.tar.gz", Size: int64(len(release.archive))}
			if spoil != nil {
				spoil(release, &found)
			}
			release.serve(t)
			err := linuxUpdate(context.Background(), root, found, func(string) {})
			if err == nil {
				t.Fatal("the update was installed")
			}
			t.Log(err)
			state := at(root).data
			for name, want := range map[string]string{"Play.sh": "old play", inputMasterName: "old master", "global-metadata.dat": "old metadata",
				"notices.zip": "old", filepath.Join(linuxState, strings.Repeat("0", 64), "launcher"): "old launcher"} {
				if got, _ := os.ReadFile(filepath.Join(root, name)); string(got) != want {
					t.Errorf("%s = %q after a failed update", name, got)
				}
			}
			if _, err := os.Stat(filepath.Join(state, "update")); !os.IsNotExist(err) {
				t.Error("the failed update left its files")
			}
		})
	}
}

func TestLinuxReleaseMustMatchItsTag(t *testing.T) {
	release := &fakeRelease{archive: []byte("archive"), digest: strings.Repeat("1", 64), lockDigest: strings.Repeat("2", 64)}
	release.serve(t)
	found, err := checkLinuxRelease(context.Background(), "0.3.15", http.DefaultClient)
	if err != nil || found.Version != "99.0.0" || found.installable() {
		t.Fatalf("a runtime the tag does not name gave %+v, %v", found, err)
	}
	if found, _ = checkLinuxRelease(context.Background(), "99.0.0", http.DefaultClient); found.installable() {
		t.Fatal("the running version was offered as an update")
	}
}

// An update whose launcher stopped while moving it into place is finished by the next start.
func TestLinuxUpdateIsFinishedAfterAnInterruption(t *testing.T) {
	root, _ := updatableInstall(t)
	stage := linuxUpdateDir(root)
	digest := strings.Repeat("c", 64)
	write(t, filepath.Join(stage, "runtime", "launcher"), "new launcher", 0755)
	write(t, filepath.Join(stage, "files", "Play.sh"), "new play", 0755)
	// The metadata had been moved already.
	write(t, filepath.Join(root, "global-metadata.dat"), "new metadata", 0644)
	write(t, filepath.Join(stage, "files", inputMasterName), "new master", 0644)
	write(t, filepath.Join(stage, "ready.json"), `{"runtime":"`+digest+`","version":"99.0.0"}`, 0644)
	if err := finishLinuxUpdate(root); err != nil {
		t.Fatal(err)
	}
	for name, want := range map[string]string{"Play.sh": "new play", inputMasterName: "new master", "global-metadata.dat": "new metadata",
		"notices.zip": "old", filepath.Join(linuxState, digest, "launcher"): "new launcher"} {
		if got, _ := os.ReadFile(filepath.Join(root, name)); string(got) != want {
			t.Errorf("%s = %q", name, got)
		}
	}
	// Without the mark of a whole update, what is there is only removed.
	write(t, filepath.Join(stage, "files", "Play.sh"), "half an update", 0755)
	if err := finishLinuxUpdate(root); err != errNoUpdate {
		t.Fatalf("a partial update gave %v", err)
	}
	if got, _ := os.ReadFile(filepath.Join(root, "Play.sh")); string(got) != "new play" {
		t.Fatalf("a partial update changed Play.sh to %q", got)
	}
}
