package main

import (
	"bufio"
	"context"
	"crypto/sha256"
	_ "embed"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"time"
)

//go:embed update_player.py
var updateHelper string

var updateHash = regexp.MustCompile("^[a-f0-9]{64}$")
var updatePageURL = regexp.MustCompile(`^http://127\.0\.0\.1:[0-9]{1,5}/[a-f0-9]{48}/$`)

type windowsRelease struct {
	Version, Bunker, Runtime, Executable string
	SeparateSite                         bool
	// Linux: the runtime archive, whose digest is in both Runtime and Executable.
	Asset string
	Size  int64
}

func (r windowsRelease) installable() bool {
	return releaseTag.MatchString(r.Bunker) && updateHash.MatchString(r.Runtime) && updateHash.MatchString(r.Executable)
}

func newerVersion(next, current string) bool {
	if !releaseTag.MatchString(next) || !releaseTag.MatchString(current) {
		return false
	}
	parts := strings.Split(strings.TrimPrefix(current, "v"), ".")
	for i, n := range strings.Split(strings.TrimPrefix(next, "v"), ".") {
		a, err := strconv.ParseUint(n, 10, 32)
		b, other := strconv.ParseUint(parts[i], 10, 32)
		if err != nil || other != nil {
			return false
		}
		if a != b {
			return a > b
		}
	}
	return false
}

func latestWindowsRelease(ctx context.Context) (windowsRelease, error) {
	return checkWindowsRelease(ctx, version, &http.Client{Timeout: 5 * time.Second})
}

// Auto deploy must not start the old player when there is a new release.
// AutoInstall only controls what the launcher does with a compatible build.
// Offline players can still start, and disabling checks makes no request.
func startupOffer(prefs launcherPreferences, check func(context.Context) (windowsRelease, error)) windowsRelease {
	if !prefs.Updates {
		return windowsRelease{}
	}
	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()
	release, err := check(ctx)
	if err != nil || release.Version == prefs.Skipped || !newerVersion(release.Version, version) {
		return windowsRelease{}
	}
	return release
}

// latestRelease is the newest release this installation could move to.
func latestRelease(ctx context.Context) (windowsRelease, error) {
	if linuxPlayer {
		return checkLinuxRelease(ctx, version, &http.Client{Timeout: 5 * time.Second})
	}
	return latestWindowsRelease(ctx)
}

func readReleaseJSON(ctx context.Context, client *http.Client, url string, value any, digest string) error {
	req, err := http.NewRequestWithContext(ctx, http.MethodGet, url, nil)
	if err != nil {
		return err
	}
	resp, err := client.Do(req)
	if err != nil {
		return err
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusOK {
		return fmt.Errorf("Release information returned HTTP %d", resp.StatusCode)
	}
	body, err := io.ReadAll(io.LimitReader(resp.Body, 256<<10))
	if err != nil {
		return err
	}
	if digest != "" && fmt.Sprintf("%x", sha256.Sum256(body)) != digest {
		return errors.New("Windows runtime manifest checksum mismatch")
	}
	return json.Unmarshal(body, value)
}

func checkWindowsRelease(ctx context.Context, current string, client *http.Client) (windowsRelease, error) {
	var github struct {
		Tag               string `json:"tag_name"`
		Draft, Prerelease bool
	}
	if err := readReleaseJSON(ctx, client, "https://api.github.com/repos/veritr1x/reincomp/releases/latest", &github, ""); err != nil {
		return windowsRelease{}, err
	}
	if !strings.HasPrefix(github.Tag, "v") || !releaseTag.MatchString(github.Tag) || github.Draft || github.Prerelease {
		return windowsRelease{}, errors.New("Invalid reincomp release")
	}
	release := windowsRelease{Version: strings.TrimPrefix(github.Tag, "v")}
	if !newerVersion(release.Version, current) {
		return release, nil
	}
	// The Pages publisher and GitHub release can go live at different times.
	// Keep the release notes available while a matching rebuild is unavailable.
	type runtimeFeed struct {
		ReincompVersion, WindowsRuntime string
		Windows                         bool
		SeparateSite                    bool
	}
	var feed struct {
		Version string
		runtimeFeed
		JP runtimeFeed
	}
	if err := readReleaseJSON(ctx, client, "https://veritr1x.github.io/bunker/version.json", &feed, ""); err != nil {
		return release, nil
	}
	if gameRegion == "jp" {
		feed.runtimeFeed = feed.JP
	}
	if !feed.Windows || feed.ReincompVersion != release.Version || !updateHash.MatchString(feed.WindowsRuntime) {
		return release, nil
	}
	type portablePin struct{ BunkerVersion, SHA256 string }
	var lock struct {
		Portable portablePin
		JP       struct{ Portable portablePin }
	}
	if err := readReleaseJSON(ctx, client, "https://raw.githubusercontent.com/veritr1x/reincomp/"+github.Tag+"/release.lock.json", &lock, ""); err != nil {
		return release, nil
	}
	if gameRegion == "jp" {
		lock.Portable = lock.JP.Portable
	}
	if !releaseTag.MatchString(feed.Version) || feed.Version != lock.Portable.BunkerVersion || !updateHash.MatchString(lock.Portable.SHA256) {
		return release, nil
	}
	var manifest struct{ SourceExeSHA256 string }
	project := "bunker"
	if gameRegion == "jp" && feed.SeparateSite {
		project = "reincomp"
		release.SeparateSite = true
	}
	if err := readReleaseJSON(ctx, client, "https://veritr1x.github.io/"+project+"/"+windowsKit+"/runtime/runtime.json", &manifest, feed.WindowsRuntime); err == nil && manifest.SourceExeSHA256 == lock.Portable.SHA256 {
		release.Bunker, release.Runtime, release.Executable = feed.Version, feed.WindowsRuntime, lock.Portable.SHA256
	}
	return release, nil
}

func canUpdatePortable(root, exe string) bool {
	return filepath.Clean(root) == filepath.Join(filepath.Dir(exe), playerDirectory) &&
		regularFile(filepath.Join(root, "data", "game-sound.apk")) && regularFile(filepath.Join(root, "data", "original-master.bin.e"))
}

// Called under the portable package lock. An active apply helper inherits its
// stage's .active handle before the launcher releases that lock. Older failed
// updates have only player.exe. A successful swap can leave a mapped old.exe.
// An interrupted two-file update can leave player.pak.
func cleanUpdateStages(outer string) {
	entries, _ := os.ReadDir(outer)
	for _, entry := range entries {
		id, ok := strings.CutPrefix(entry.Name(), updatePrefix)
		if !ok || !entry.IsDir() || id == "" || strings.Trim(id, "0123456789") != "" {
			continue
		}
		cleanUpdateStage(filepath.Join(outer, entry.Name()))
	}
}

func cleanUpdateStage(stage string) {
	members, err := os.ReadDir(stage)
	if err != nil {
		return
	}
	var image, data string
	for _, member := range members {
		if !member.Type().IsRegular() {
			return
		}
		switch member.Name() {
		case ".active":
		case "player.exe", "old.exe":
			// Both images together may be needed to recover an interrupted swap.
			if image != "" {
				return
			}
			image = filepath.Join(stage, member.Name())
		case "player.pak":
			// A two-file update that stopped before its data file was moved in.
			data = filepath.Join(stage, member.Name())
		default:
			return
		}
	}
	// A pending package beside old.exe can mean that restoring the launcher
	// failed. Keep the executable that matches the data still in use.
	if data != "" && filepath.Base(image) == "old.exe" {
		return
	}
	if err := os.Remove(filepath.Join(stage, ".active")); err != nil && !os.IsNotExist(err) {
		return
	}
	for _, file := range []string{image, data} {
		if file != "" {
			if err := os.Remove(file); err != nil {
				return
			}
		}
	}
	_ = os.Remove(stage)
}

// During gameplay the window that accepted the update belongs to Unity.
// Carry the checked release to the standalone launcher across that window's exit.
type launcherUpdate struct {
	release    windowsRelease
	serverDone chan error
	playerExit error
	page       string
}

func (u *launcherUpdate) Error() string { return "return to the launcher to install the update" }
func (u *launcherUpdate) Unwrap() error { return errReturnToLauncher }

func (w *resourceWindow) stopped(reason, playerExit error) error {
	w.mu.Lock()
	defer w.mu.Unlock()
	if w.update != nil {
		w.update.playerExit = playerExit
		return w.update
	}
	if w.exiting {
		return nil // End the session loop instead of reopening the launcher.
	}
	return reason
}

func (w *resourceWindow) installUpdate(ctx context.Context, root, exe string, update *launcherUpdate) {
	var err error
	if update.serverDone != nil {
		select {
		case err = <-update.serverDone:
		case <-ctx.Done():
			return
		}
		w.mu.Lock()
		w.services, w.running = false, false
		w.mu.Unlock()
		if err != nil {
			err = fmt.Errorf("Lunar Tear exited with an error: %w. See server.log", err)
		}
		// The Linux launcher closes the game with a signal, which is not a failure.
		if update.playerExit != nil && !linuxPlayer {
			err = errors.Join(fmt.Errorf("the game exited with an error: %w. See game.log", update.playerExit), err)
		}
	}
	if err == nil && ctx.Err() == nil {
		w.mu.Lock()
		w.status = "Preparing Windows update…"
		if linuxPlayer {
			w.status = "Preparing the update…"
		}
		w.mu.Unlock()
		if linuxPlayer {
			err = linuxUpdate(ctx, root, update.release, func(s string) { w.mu.Lock(); w.status = s; w.mu.Unlock() })
		} else {
			err = w.startPlayerUpdate(ctx, root, exe, update)
		}
	}
	w.mu.Lock()
	defer w.mu.Unlock()
	if ctx.Err() != nil {
		return
	}
	if err != nil {
		w.status = "Update failed: " + strings.TrimPrefix(err.Error(), "Update failed: ")
		w.busy, w.update = false, nil
		return
	}
	w.status = "Restarting into the updated player…"
	linuxRestart.Store(linuxPlayer)
	close(w.restart)
}

func (w *resourceWindow) startPlayerUpdate(ctx context.Context, root, exe string, update *launcherUpdate) error {
	release := update.release
	if !canUpdatePortable(root, exe) || !newerVersion(release.Version, version) || !release.installable() {
		return errors.New("No newer compatible Windows release is available.")
	}
	stage, err := os.MkdirTemp(filepath.Dir(exe), updatePrefix)
	if err != nil {
		return err
	}
	candidate := filepath.Join(stage, "player.exe")
	started := false
	defer func() {
		if !started {
			os.RemoveAll(stage)
		}
	}()
	// Keep cleanup out of this directory across the build-to-apply handoff.
	guard, err := os.Create(filepath.Join(stage, ".active"))
	if err != nil {
		return err
	}
	defer guard.Close()
	python := filepath.Join(root, "pods", "python", "python.exe")
	args := []string{"-I", "-B", "-u", "-X", "utf8", "-c", updateHelper}
	origin := "http://" + w.server.Addr
	buildArgs := append(args, "build", root, candidate, release.Bunker, release.Runtime, release.Executable, origin)
	if gameRegion == "jp" && release.SeparateSite {
		buildArgs = append(buildArgs, "jp-site")
	}
	cmd := exec.CommandContext(ctx, python, buildArgs...)
	stop, err := cmd.StdinPipe()
	if err != nil {
		return err
	}
	defer stop.Close()
	// Closing the launcher cancels the loopback compiler and its downloads.
	cmd.Cancel = stop.Close
	cmd.WaitDelay = 10 * time.Second
	hideHelperWindow(cmd)
	lines, err := cmd.StdoutPipe()
	if err != nil {
		return err
	}
	var diagnostic strings.Builder
	cmd.Stderr = &diagnostic
	if err = cmd.Start(); err != nil {
		return err
	}
	var digest string
	scanner := bufio.NewScanner(lines)
	for scanner.Scan() {
		line := scanner.Text()
		if hash, ok := strings.CutPrefix(line, "VERIFIED "); ok && updateHash.MatchString(hash) {
			digest = hash
		} else if page, ok := strings.CutPrefix(line, "UPDATE_PAGE "); ok && updatePageURL.MatchString(page) {
			w.mu.Lock()
			update.page = page
			w.mu.Unlock()
		} else {
			w.mu.Lock()
			w.status = line
			w.mu.Unlock()
		}
	}
	if err = cmd.Wait(); err != nil {
		return fmt.Errorf("Update failed: %s (%w)", strings.TrimSpace(diagnostic.String()), err)
	}
	if err = scanner.Err(); err != nil {
		return err
	}
	if digest != release.Executable {
		return errors.New("The update did not pass verification.")
	}
	if err = ctx.Err(); err != nil {
		return err
	}
	// The running EXE is locked on Windows. Wait for this process to exit
	// before replacing it, including when it was launched with a custom name.
	applyArgs := append(args, "apply", root, candidate, exe, digest, strconv.Itoa(os.Getpid()))
	apply := exec.Command(python, append(applyArgs, os.Args[1:]...)...)
	apply.Stdin = guard
	hideHelperWindow(apply)
	if err = apply.Start(); err != nil {
		return err
	}
	started = true
	return apply.Process.Release()
}
