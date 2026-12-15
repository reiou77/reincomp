package main

import (
	"os"
	"path/filepath"
	"testing"
)

func TestExplicitLibraryKeepsTheRightMaster(t *testing.T) {
	root := t.TempDir()
	external := filepath.Join(t.TempDir(), "Global user's assets 日本")
	library(t, external)
	master := func(folder string) string { return filepath.Join(folder, "assets", "release", masterName) }
	write(t, master(external), "global", 0644)
	write(t, at(root).packagedMaster, "jp", 0644)
	get := func() string {
		p, err := windowsAssets(root, root, external)
		if err != nil {
			t.Fatal(err)
		}
		return p
	}
	view := get()
	if gameRegion == "global" {
		if view != external {
			t.Fatal("Global -assets no longer uses the selected folder")
		}
		return
	}
	if view == external || !resourcesReady(view) {
		t.Fatal("Expected a private master and the shared resource catalog")
	}
	read := func(file, want string) {
		if b, err := os.ReadFile(file); err != nil || string(b) != want {
			t.Fatalf("%s: got %q (%v), want %q", file, b, err, want)
		}
	}
	read(master(view), "jp")
	write(t, master(view), "custom JP", 0644)
	read(master(get()), "custom JP")
	read(master(external), "global")
	read(at(root).packagedMaster, "jp")
	if _, err := windowsAssets(root, root, t.TempDir()); err == nil {
		t.Fatal("Missing external catalog accepted")
	}
	if local, err := windowsAssets(root, root, at(root).assets); err != nil || local != at(root).assets {
		t.Fatal("The player's own assets should stay local", err)
	}
}

func TestFailedResourceReplacementKeepsPlayableRevision(t *testing.T) {
	root := t.TempDir()
	current, previous := revisionPaths(root)
	if err := os.MkdirAll(current, 0755); err != nil {
		t.Fatal(err)
	}
	marker := filepath.Join(current, "list.bin")
	if err := os.WriteFile(marker, []byte("installed catalog"), 0644); err != nil {
		t.Fatal(err)
	}
	if err := installResourceRevision(root, filepath.Join(root, "missing")); err == nil {
		t.Fatal("missing import succeeded")
	}
	if buf, err := os.ReadFile(marker); err != nil || string(buf) != "installed catalog" {
		t.Fatalf("original catalog: %q, %v", buf, err)
	}
	if err := os.Rename(current, previous); err != nil {
		t.Fatal(err)
	}
	if err := recoverPendingImport(root); err != nil {
		t.Fatal(err)
	}
	if _, err := os.Stat(marker); err != nil {
		t.Fatal(err)
	}
}

func TestReplacingMountedRevisionPreservesSource(t *testing.T) {
	root := t.TempDir()
	source := t.TempDir()
	if err := os.WriteFile(filepath.Join(source, "original"), []byte("source"), 0644); err != nil {
		t.Fatal(err)
	}
	current, _ := revisionPaths(root)
	if err := os.MkdirAll(filepath.Dir(current), 0755); err != nil {
		t.Fatal(err)
	}
	if err := mountRevision(current, source); err != nil {
		t.Fatal(err)
	}
	newRevision := filepath.Join(root, "candidate")
	if err := os.Mkdir(newRevision, 0755); err != nil {
		t.Fatal(err)
	}
	if err := installResourceRevision(root, newRevision); err != nil {
		t.Fatal(err)
	}
	if _, err := os.Stat(filepath.Join(source, "original")); err != nil {
		t.Fatal(err)
	}
}
