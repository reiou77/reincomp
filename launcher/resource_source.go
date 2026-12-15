package main

import (
	"bufio"
	"context"
	"crypto/sha256"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strings"
)

var lockResourceFiles = func(string) (io.Closer, error) { return io.NopCloser(strings.NewReader("")), nil }

// Only the revision is shared. A Global library may already have a writable
// master under the same internal filename the server uses for Japanese.
// The normal folder picker already mounts only the revision. Do the same
// for an explicit -assets directory, including when running as a server.
func windowsAssets(root, resourceDir, external string) (string, error) {
	l := at(root)
	if external == "" {
		if err := recoverPendingImport(l.assets); err != nil {
			return "", err
		}
		return locateResources(root, resourceDir), nil
	}
	if gameRegion != "jp" {
		return external, nil
	}
	source, err := filepath.Abs(external)
	if err != nil {
		return "", err
	}
	if local, err := filepath.Abs(l.assets); err == nil && strings.EqualFold(source, local) {
		return l.assets, nil
	}
	if !revisionReady(source) {
		return "", fmt.Errorf("Missing an Android asset catalog in %s. Choose the folder containing assets/revisions.", source)
	}
	// Keep each chosen library's edits across restarts. Changing -assets
	// must never replace a previous import or another user's files.
	key := sha256.Sum256([]byte(strings.ToLower(source)))
	view := filepath.Join(l.data, "libraries", fmt.Sprintf("%x", key[:12]))
	current, _ := revisionPaths(view)
	target, _ := revisionPaths(source)
	if old, err := os.Stat(current); err == nil {
		if expected, e := os.Stat(target); e != nil || !os.SameFile(old, expected) {
			return "", fmt.Errorf("The resource mount in %s points to another library.", view)
		}
	} else if !os.IsNotExist(err) {
		return "", err
	} else {
		if err := os.MkdirAll(filepath.Dir(current), 0755); err != nil {
			return "", err
		}
		if err := mountRevision(current, target); err != nil {
			return "", err
		}
	}
	master := filepath.Join(view, "assets", "release", masterName)
	if !regularFile(master) {
		if err := os.MkdirAll(filepath.Dir(master), 0755); err != nil {
			return "", err
		}
		pending := master + ".partial"
		if err := copyFile(l.packagedMaster, pending); err != nil {
			return "", err
		}
		if err := os.Rename(pending, master); err != nil {
			return "", err
		}
	}
	return view, nil
}

func mountRevision(link, target string) error {
	if runtime.GOOS != "windows" {
		return os.Symlink(target, link)
	}
	// Junctions work across local volumes without elevation. Both paths
	// are data, even for a library containing quotes or spaces.
	cmd := exec.Command("powershell.exe", "-NoProfile", "-NonInteractive", "-Command",
		"$ErrorActionPreference='Stop'; New-Item -ItemType Junction -Path $env:BUNKER_REVISION_LINK -Target $env:BUNKER_REVISION_SOURCE | Out-Null")
	cmd.Env = append(os.Environ(), "BUNKER_REVISION_LINK="+link, "BUNKER_REVISION_SOURCE="+target)
	hideHelperWindow(cmd)
	if out, err := cmd.CombinedOutput(); err != nil {
		return fmt.Errorf("Linking the Android resources: %w (%s)", err, strings.TrimSpace(string(out)))
	}
	return nil
}

func revisionPaths(root string) (string, string) {
	parent := filepath.Join(root, "assets", "revisions")
	return filepath.Join(parent, "0"), filepath.Join(parent, ".previous-0")
}

// Remove only the mount itself when the previous selection was used in place.
func removeRevision(name string) error {
	info, err := os.Lstat(name)
	if errors.Is(err, os.ErrNotExist) {
		return nil
	}
	if err != nil {
		return err
	}
	if !info.IsDir() || info.Mode()&os.ModeSymlink != 0 {
		return os.Remove(name)
	}
	return os.RemoveAll(name)
}

func recoverResourceRevision(root string) error {
	current, previous := revisionPaths(root)
	if _, err := os.Lstat(previous); errors.Is(err, os.ErrNotExist) {
		return nil
	} else if err != nil {
		return err
	}
	if _, err := os.Lstat(current); errors.Is(err, os.ErrNotExist) {
		return os.Rename(previous, current)
	} else if err != nil {
		return err
	}
	return removeRevision(previous)
}

func recoverPendingImport(root string) error {
	_, previous := revisionPaths(root)
	if _, err := os.Lstat(previous); errors.Is(err, os.ErrNotExist) {
		return nil
	} else if err != nil {
		return err
	}
	lock, err := lockResourceFiles(root)
	if err != nil {
		return err
	}
	defer lock.Close()
	return recoverResourceRevision(root)
}

func installResourceRevision(root, staged string) error {
	if err := recoverResourceRevision(root); err != nil {
		return err
	}
	current, previous := revisionPaths(root)
	if err := os.MkdirAll(filepath.Dir(current), 0755); err != nil {
		return err
	}
	replacing := true
	if err := os.Rename(current, previous); errors.Is(err, os.ErrNotExist) {
		replacing = false
	} else if err != nil {
		return err
	}
	if err := os.Rename(staged, current); err != nil {
		if replacing {
			if restore := os.Rename(previous, current); restore != nil {
				return errors.Join(err, restore)
			}
		}
		return err
	}
	return removeRevision(previous)
}

func importResourceSource(ctx context.Context, helper, server, root, master, mode, source string, progress func(string)) error {
	if err := os.MkdirAll(root, 0755); err != nil {
		return err
	}
	var stage string
	var err error
	if mode == "stage-link" {
		stage = filepath.Join(root, ".resource-download")
		progress("Downloading game files")
	} else {
		stage, err = os.MkdirTemp(root, ".resource-folder-")
		if err != nil {
			return err
		}
		defer os.RemoveAll(stage)
		progress("Verifying game files")
	}
	input := source
	if mode == "stage-link" {
		input = "-"
	}
	cmd := exec.CommandContext(ctx, helper, mode, input, stage)
	if mode == "stage-link" {
		cmd.Stdin = strings.NewReader(source)
	}
	hideHelperWindow(cmd)
	out, err := cmd.StdoutPipe()
	if err != nil {
		return err
	}
	var problem strings.Builder
	cmd.Stderr = &problem
	if err = cmd.Start(); err != nil {
		return err
	}
	lines := bufio.NewScanner(out)
	for lines.Scan() {
		var state struct{ Done, Total int64 }
		if json.Unmarshal(lines.Bytes(), &state) == nil {
			if state.Total > 0 {
				progress(fmt.Sprintf("Downloading game files · %d%%", state.Done*100/state.Total))
			}
		} else {
			progress(lines.Text())
		}
	}
	if err = cmd.Wait(); err != nil {
		if ctx.Err() != nil {
			return ctx.Err()
		}
		if problem.Len() != 0 {
			return errors.New(strings.TrimSpace(problem.String()))
		}
		return err
	}
	if err = lines.Err(); err != nil {
		return err
	}
	currentMaster := filepath.Join(root, "assets", "release", masterName)
	if !strings.EqualFold(filepath.Clean(master), currentMaster) {
		load := exec.CommandContext(ctx, server, "import", "-assets", root, "-master", master)
		hideHelperWindow(load)
		if out, err := load.CombinedOutput(); err != nil {
			return fmt.Errorf("Importing master data: %w (%s)", err, strings.TrimSpace(string(out)))
		}
	}
	if !regularFile(currentMaster) {
		return errors.New("The verified master data is missing.")
	}
	if err = installResourceRevision(root, filepath.Join(stage, "revisions", "0")); err != nil {
		return err
	}
	if mode == "stage-link" {
		_ = os.RemoveAll(stage)
	}
	return nil
}
