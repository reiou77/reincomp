package main

import (
	"bytes"
	"crypto/sha256"
	"fmt"
	"os"
	"path/filepath"
	"runtime"
	"testing"
)

func TestNativeMods(t *testing.T) {
	data := t.TempDir()
	tools := filepath.Join(data, "pods")
	cache := filepath.Join(tools, "external-files")
	if err := os.MkdirAll(cache, 0700); err != nil {
		t.Fatal(err)
	}
	t.Setenv("REINCOMP_NO_NATIVE_MODS", "")
	var log bytes.Buffer
	if list, index := playerMods(data, &log); list != "" || index != "" || log.Len() != 0 {
		t.Fatal("unmodified players should skip discovery")
	}
	body := []byte("fixture")
	hash := fmt.Sprintf("%x", sha256.Sum256(body))
	name := hash + ".dll"
	if runtime.GOOS == "linux" {
		name = hash + ".so"
	}
	write := func(path string, contents []byte) {
		if err := os.WriteFile(path, contents, 0600); err != nil {
			t.Fatal(err)
		}
	}
	path := filepath.Join(cache, name)
	write(path, body)
	write(filepath.Join(tools, "external-mods.json"), []byte(fmt.Sprintf(
		`{"active":[{"id":"story"},{"id":"bad","native":"../outside.dll"},{"id":"plugin","native":%q,"values":{"slider":20,"name":"桜=x","bad":"\n@a","on":true}}]}`, name)))
	want := "@plugin " + hash + "\nname=桜=x\non=true\nslider=20\n"
	if got, _ := playerMods(data, &log); got != want {
		t.Fatalf("got %q, expected %q", got, want)
	}
	t.Setenv("REINCOMP_NO_NATIVE_MODS", "1")
	if got, _ := playerMods(data, &log); got != "" {
		t.Fatal("safe launch should skip native mods")
	}
	t.Setenv("REINCOMP_NO_NATIVE_MODS", "")
	write(path, []byte("changed"))
	if got, _ := playerMods(data, &log); got != "" {
		t.Fatal("unapproved bytes should not load")
	}
	write(filepath.Join(tools, "external-mods.json"), []byte(fmt.Sprintf(
		`{"active":[{"id":"pack","bundles":{"%s":"%s.bundle","bad":"../../test"}}]}`, hash, hash)))
	_, index := playerMods(data, &log)
	if raw, err := os.ReadFile(index); err != nil || string(raw) != hash+"\t"+hash+".bundle\n" {
		t.Fatalf("invalid bundle index %q: %v", raw, err)
	}
}
