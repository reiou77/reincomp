package main

import (
	"crypto/sha256"
	"encoding/json"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"regexp"
	"runtime"
	"sort"
	"strings"
)

var modIdentifier = regexp.MustCompile("^[a-z][a-z0-9_-]{0,47}$")

// Only pass explicitly approved, content-addressed libraries to the player.
// Never scan mod directories here. Recheck the bytes on every player start.
func playerMods(data string, log io.Writer) (string, string) {
	if os.Getenv("REINCOMP_NO_NATIVE_MODS") != "" {
		return "", ""
	}
	tools := filepath.Join(data, "pods")
	raw, err := os.ReadFile(filepath.Join(tools, "external-mods.json"))
	if os.IsNotExist(err) {
		return "", ""
	}
	var selection struct {
		Active []struct {
			ID, Native string
			Values     map[string]json.RawMessage
			Bundles    map[string]string
		}
	}
	if err == nil {
		err = json.Unmarshal(raw, &selection)
	}
	if err != nil {
		fmt.Fprintln(log, "External Mods disabled:", err)
		return "", ""
	}
	suffix := ".dll"
	if runtime.GOOS == "linux" {
		suffix = ".so"
	}
	var list, bundles strings.Builder
	digest := func(value string) bool {
		return len(value) == 64 && strings.Trim(value, "0123456789abcdef") == ""
	}
	for _, mod := range selection.Active {
		for source, target := range mod.Bundles {
			if digest(source) && strings.HasSuffix(target, ".bundle") && digest(strings.TrimSuffix(target, ".bundle")) {
				fmt.Fprintf(&bundles, "%s\t%s\n", source, target)
			}
		}
		if mod.Native == "" {
			continue
		}
		if !modIdentifier.MatchString(mod.ID) || !strings.HasSuffix(mod.Native, suffix) ||
			!digest(strings.TrimSuffix(mod.Native, suffix)) {
			fmt.Fprintln(log, "Invalid native mod selection")
			continue
		}
		file, err := os.Open(filepath.Join(tools, "external-files", mod.Native))
		if err != nil {
			fmt.Fprintln(log, mod.ID, err)
			continue
		}
		hash := sha256.New()
		_, err = io.Copy(hash, file)
		file.Close()
		if err != nil || fmt.Sprintf("%x", hash.Sum(nil)) != mod.Native[:64] {
			fmt.Fprintln(log, "Skipping modified native library:", mod.ID)
			continue
		}
		fmt.Fprintf(&list, "@%s %s\n", mod.ID, mod.Native[:64])
		keys := make([]string, 0, len(mod.Values))
		for key := range mod.Values {
			keys = append(keys, key)
		}
		sort.Strings(keys)
		for _, key := range keys {
			value := string(mod.Values[key])
			if strings.HasPrefix(value, "\"") && json.Unmarshal(mod.Values[key], &value) != nil {
				continue
			}
			if modIdentifier.MatchString(key) && !strings.ContainsAny(value, "\x00\r\n") {
				fmt.Fprintf(&list, "%s=%s\n", key, value)
			}
		}
	}
	if list.Len() > 30000 {
		fmt.Fprintln(log, "Native mod settings too large")
		list.Reset()
	}
	index := filepath.Join(tools, "external-bundles.tsv")
	if bundles.Len() == 0 {
		os.Remove(index)
		return list.String(), ""
	}
	if err := os.WriteFile(index, []byte(bundles.String()), 0600); err != nil {
		fmt.Fprintln(log, "External bundle index:", err)
		return list.String(), ""
	}
	return list.String(), index
}
