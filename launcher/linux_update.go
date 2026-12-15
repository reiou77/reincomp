package main

// Update and restart for a Linux installation. The web builder's download is
// Play.sh, the player's APK, the patched metadata and master data, and the
// notice pack; Play.sh names the runtime. An update makes the same files for
// the new release here: it downloads the runtime the release pins and checks
// its SHA-256, patches the metadata and the master data with what that
// runtime carries (tools/update.json, Bunker's patch_masterdata.py), and
// takes Play.sh and the notices from Bunker's site as the builder does.
// Everything is made in .reincomp/update and moved into place only when all
// of it has passed its checks. The save, game files and settings stay.

import (
	"archive/tar"
	"archive/zip"
	"compress/gzip"
	"context"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"strings"
	"time"
)

// Where a release is published. REINCOMP_UPDATE_TEST_ORIGIN replaces all four
// with one loopback server, for testing an update without publishing one.
type updateSources struct{ latest, site, tagged, downloads string }

var loopbackOrigin = regexp.MustCompile(`^http://127\.0\.0\.1:[0-9]{1,5}$`)

func releaseSources() updateSources {
	if origin := os.Getenv("REINCOMP_UPDATE_TEST_ORIGIN"); loopbackOrigin.MatchString(origin) {
		return updateSources{origin + "/latest", origin + "/site/", origin + "/tagged/", origin + "/download/"}
	}
	return updateSources{"https://api.github.com/repos/veritr1x/reincomp/releases/latest", "https://veritr1x.github.io/bunker/",
		"https://raw.githubusercontent.com/veritr1x/reincomp/", "https://github.com/veritr1x/reincomp/releases/download/"}
}

var linuxAsset = regexp.MustCompile("^" + regexp.QuoteMeta(linuxPrefix) + `[0-9]+\.[0-9]+\.[0-9]+\.tar\.gz$`)

// checkLinuxRelease finds the newest reincomp release and, when Bunker's site
// builds Linux installations of it, the runtime archive it pins. The archive's
// digest must be the one in that release's own release.lock.json.
func checkLinuxRelease(ctx context.Context, current string, client *http.Client) (windowsRelease, error) {
	from := releaseSources()
	var github struct {
		Tag               string `json:"tag_name"`
		Draft, Prerelease bool
	}
	if err := readReleaseJSON(ctx, client, from.latest, &github, ""); err != nil {
		return windowsRelease{}, err
	}
	if !strings.HasPrefix(github.Tag, "v") || !releaseTag.MatchString(github.Tag) || github.Draft || github.Prerelease {
		return windowsRelease{}, errors.New("Invalid reincomp release")
	}
	release := windowsRelease{Version: strings.TrimPrefix(github.Tag, "v")}
	if !newerVersion(release.Version, current) {
		return release, nil
	}
	type pin struct {
		ReincompVersion, BunkerVersion, Asset, SHA256 string
		Size                                          int64
	}
	var feed struct {
		LinuxRelease pin
		JP           struct{ LinuxRelease pin }
	}
	if err := readReleaseJSON(ctx, client, from.site+"version.json", &feed, ""); err != nil {
		return release, nil
	}
	site := feed.LinuxRelease
	if gameRegion == "jp" {
		site = feed.JP.LinuxRelease
	}
	if site.ReincompVersion != release.Version || !releaseTag.MatchString(site.BunkerVersion) || !updateHash.MatchString(site.SHA256) ||
		site.Asset != linuxPrefix+release.Version+".tar.gz" || site.Size <= 0 {
		return release, nil
	}
	var lock struct {
		LinuxRuntime pin
		JP           struct{ LinuxRuntime pin }
	}
	if err := readReleaseJSON(ctx, client, from.tagged+github.Tag+"/release.lock.json", &lock, ""); err != nil {
		return release, nil
	}
	if gameRegion == "jp" {
		lock.LinuxRuntime = lock.JP.LinuxRuntime
	}
	if lock.LinuxRuntime.SHA256 != site.SHA256 || lock.LinuxRuntime.Asset != site.Asset || lock.LinuxRuntime.BunkerVersion != site.BunkerVersion {
		return release, nil
	}
	release.Bunker, release.Runtime, release.Executable, release.Asset, release.Size = site.BunkerVersion, site.SHA256, site.SHA256, site.Asset, site.Size
	return release, nil
}

// An installation can update itself when it kept what the web builder was
// given: the APK and the original master data.
func canUpdateLinux(root string) bool {
	return regularFile(filepath.Join(root, "game.apk")) && regularFile(filepath.Join(root, "original-master.bin.e")) &&
		regularFile(filepath.Join(root, "Play.sh"))
}

// What a runtime carries for an update: the metadata patch of its game
// library and the fingerprint of the master data its Bunker release patches to.
type runtimeUpdate struct {
	Region   string
	Metadata struct {
		Path, SourceSHA256, PatchedSHA256 string
		Edits                             []struct {
			Offset int
			Bytes  string
		}
	}
	MasterTablesSHA256 string
}

// The files an update replaces beside Play.sh, in the order they are moved in.
// Play.sh is last: it is what makes the new runtime the one in use.
var linuxUpdateFiles = []string{"global-metadata.dat", inputMasterName, "notices.zip", "Play.sh"}

func linuxUpdateDir(root string) string { return filepath.Join(at(root).data, "update") }

func linuxUpdate(ctx context.Context, root string, release windowsRelease, progress func(string)) error {
	if !canUpdateLinux(root) || !release.installable() || !linuxAsset.MatchString(release.Asset) || !newerVersion(release.Version, version) {
		return errors.New("No newer compatible Linux release is available.")
	}
	from := releaseSources()
	stage := linuxUpdateDir(root)
	if err := os.RemoveAll(stage); err != nil {
		return err
	}
	files := filepath.Join(stage, "files")
	if err := os.MkdirAll(files, 0755); err != nil {
		return err
	}
	done := false
	defer func() {
		if !done {
			os.RemoveAll(stage)
		}
	}()
	client := &http.Client{}

	archive := filepath.Join(root, release.Asset) // an archive placed beside Play.sh, as for a first start
	if sum, err := fileSHA256(archive); err != nil || sum != release.Runtime {
		archive = filepath.Join(stage, release.Asset)
		report := func(done int64) {
			progress(fmt.Sprintf("Downloading re[in]comp %s · %d%%", release.Version, done*100/release.Size))
		}
		sum, err := download(ctx, client, from.downloads+"v"+release.Version+"/"+release.Asset, archive, release.Size, report)
		if err != nil {
			return fmt.Errorf("The Linux runtime was not downloaded: %w", err)
		}
		if sum != release.Runtime {
			return errors.New("The Linux runtime failed its SHA-256 check.")
		}
	}
	progress("Unpacking the Linux runtime…")
	runtimeDir := filepath.Join(stage, "runtime")
	if err := unpackRuntime(ctx, archive, runtimeDir); err != nil {
		return fmt.Errorf("The Linux runtime could not be unpacked: %w", err)
	}
	if archive == filepath.Join(stage, release.Asset) {
		os.Remove(archive)
	}
	var plan runtimeUpdate
	raw, err := os.ReadFile(filepath.Join(runtimeDir, "tools", "update.json"))
	if err != nil || json.Unmarshal(raw, &plan) != nil || !updateHash.MatchString(plan.Metadata.PatchedSHA256) || !updateHash.MatchString(plan.MasterTablesSHA256) ||
		(plan.Region != gameRegion && !(plan.Region == "" && gameRegion == "global")) {
		return errors.New("This release cannot update an installation in place. Build it in the web builder.")
	}

	progress("Preparing the game data…")
	if sum, _ := fileSHA256(filepath.Join(root, "global-metadata.dat")); sum != plan.Metadata.PatchedSHA256 {
		if err := patchMetadata(filepath.Join(root, "game.apk"), filepath.Join(files, "global-metadata.dat"), plan); err != nil {
			return err
		}
	}
	progress("Applying Bunker’s master data patch…")
	patch := exec.CommandContext(ctx, filepath.Join(runtimeDir, "python", "bin", "python3"), "-I", "-X", "utf8", "-B",
		filepath.Join(runtimeDir, "tools", "run_pods.py"), filepath.Join(runtimeDir, "tools", "patch_master.py"),
		filepath.Join(root, "original-master.bin.e"), filepath.Join(files, inputMasterName))
	out, err := patch.Output()
	if err != nil {
		var exit *exec.ExitError
		if errors.As(err, &exit) && len(exit.Stderr) > 0 {
			lines := strings.Split(strings.TrimSpace(string(exit.Stderr)), "\n")
			return fmt.Errorf("The master data was not patched: %s", lines[len(lines)-1])
		}
		return fmt.Errorf("The master data was not patched: %w", err)
	}
	if strings.TrimSpace(string(out)) != plan.MasterTablesSHA256 {
		return errors.New("The patched master data differs from the release.")
	}

	progress("Reading Bunker’s notices…")
	var notices struct {
		Parts  []string
		Size   int64
		SHA256 string
	}
	if err := readReleaseJSON(ctx, client, from.site+"bundles/notices.json", &notices, ""); err != nil || notices.Size <= 0 || len(notices.Parts) == 0 {
		return errors.New("Bunker’s notices could not be read.")
	}
	current := filepath.Join(root, "notices.zip")
	same := false
	if info, err := os.Stat(current); err == nil && info.Size() == notices.Size {
		sum, _ := fileSHA256(current)
		same = notices.SHA256 == "" || sum == notices.SHA256
	}
	if !same {
		if err := downloadNotices(ctx, client, from.site+"bundles/", notices.Parts, notices.Size, notices.SHA256, filepath.Join(files, "notices.zip"), progress); err != nil {
			return err
		}
	}
	script, err := playScript(ctx, client, from.site+"linux-play.sh", release)
	if err != nil {
		return err
	}
	if err := os.WriteFile(filepath.Join(files, "Play.sh"), script, 0755); err != nil {
		return err
	}
	if err := ctx.Err(); err != nil {
		return err
	}
	// From here the update is whole: a launcher that finds this file finishes it.
	ready, _ := json.Marshal(map[string]string{"runtime": release.Runtime, "version": release.Version})
	if err := os.WriteFile(filepath.Join(stage, "ready.json.part"), ready, 0644); err != nil {
		return err
	}
	if err := os.Rename(filepath.Join(stage, "ready.json.part"), filepath.Join(stage, "ready.json")); err != nil {
		return err
	}
	done = true
	progress("Installing the update…")
	return finishLinuxUpdate(root)
}

// finishLinuxUpdate moves a complete update into place. It can be run again
// after an interruption: each step is a rename that is skipped once done.
// It reports no update when there is none.
func finishLinuxUpdate(root string) error {
	stage := linuxUpdateDir(root)
	var ready struct{ Runtime, Version string }
	raw, err := os.ReadFile(filepath.Join(stage, "ready.json"))
	if err != nil {
		// What an interrupted update left before it was whole.
		os.RemoveAll(stage)
		return errNoUpdate
	}
	if json.Unmarshal(raw, &ready) != nil || !updateHash.MatchString(ready.Runtime) {
		os.RemoveAll(stage)
		return errNoUpdate
	}
	state := at(root).data
	target := filepath.Join(state, ready.Runtime)
	if staged := filepath.Join(stage, "runtime"); regularFile(filepath.Join(staged, "launcher")) {
		if err := os.RemoveAll(target); err != nil {
			return err
		}
		if err := os.Rename(staged, target); err != nil {
			return err
		}
	}
	for _, name := range linuxUpdateFiles {
		staged := filepath.Join(stage, "files", name)
		if _, err := os.Lstat(staged); err != nil {
			continue
		}
		if err := os.Rename(staged, filepath.Join(root, name)); err != nil {
			return err
		}
	}
	if err := os.RemoveAll(stage); err != nil {
		return err
	}
	// The runtimes and prepared players of earlier releases are of no use now.
	entries, _ := os.ReadDir(state)
	for _, entry := range entries {
		name := strings.TrimPrefix(entry.Name(), "player-")
		if updateHash.MatchString(name) && name != ready.Runtime {
			os.RemoveAll(filepath.Join(state, entry.Name()))
		}
	}
	return nil
}

var errNoUpdate = errors.New("no update is waiting")

// download writes URL to PATH and returns its SHA-256. SIZE is the length the
// release pins: a longer or shorter body is refused.
func download(ctx context.Context, client *http.Client, url, path string, size int64, report func(int64)) (string, error) {
	req, err := http.NewRequestWithContext(ctx, http.MethodGet, url, nil)
	if err != nil {
		return "", err
	}
	resp, err := client.Do(req)
	if err != nil {
		return "", err
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusOK {
		return "", fmt.Errorf("HTTP %d", resp.StatusCode)
	}
	out, err := os.Create(path)
	if err != nil {
		return "", err
	}
	defer out.Close()
	sum := sha256.New()
	buffer := make([]byte, 1<<20)
	var done int64
	last := time.Now()
	for {
		n, err := resp.Body.Read(buffer)
		if done += int64(n); done > size {
			return "", errors.New("the download is longer than the release")
		}
		sum.Write(buffer[:n])
		if _, e := out.Write(buffer[:n]); e != nil {
			return "", e
		}
		if report != nil && time.Since(last) > 500*time.Millisecond {
			report(done)
			last = time.Now()
		}
		if err == io.EOF {
			break
		}
		if err != nil {
			return "", err
		}
	}
	if done != size {
		return "", errors.New("the download is incomplete")
	}
	return hex.EncodeToString(sum.Sum(nil)), out.Close()
}

// unpackRuntime extracts the runtime archive, which holds regular files only.
func unpackRuntime(ctx context.Context, archive, dest string) error {
	in, err := os.Open(archive)
	if err != nil {
		return err
	}
	defer in.Close()
	packed, err := gzip.NewReader(in)
	if err != nil {
		return err
	}
	members := tar.NewReader(packed)
	for {
		header, err := members.Next()
		if err == io.EOF {
			return nil
		}
		if err != nil {
			return err
		}
		if err := ctx.Err(); err != nil {
			return err
		}
		name, err := filepath.Localize(strings.TrimSuffix(header.Name, "/"))
		if err != nil {
			return fmt.Errorf("invalid member %q", header.Name)
		}
		path := filepath.Join(dest, name)
		switch header.Typeflag {
		case tar.TypeDir:
			if err := os.MkdirAll(path, 0755); err != nil {
				return err
			}
		case tar.TypeReg:
			if err := os.MkdirAll(filepath.Dir(path), 0755); err != nil {
				return err
			}
			mode := os.FileMode(0644)
			if header.Mode&0111 != 0 {
				mode = 0755
			}
			out, err := os.OpenFile(path, os.O_WRONLY|os.O_CREATE|os.O_EXCL, mode)
			if err != nil {
				return err
			}
			_, err = io.Copy(out, members)
			if err = errors.Join(err, out.Close()); err != nil {
				return err
			}
		default:
			return fmt.Errorf("unexpected member %q", header.Name)
		}
	}
}

// patchMetadata makes the game's metadata from the APK's with the edits of
// the game library it belongs to. Both ends are checked against the plan.
func patchMetadata(apk, dest string, plan runtimeUpdate) error {
	archive, err := zip.OpenReader(apk)
	if err != nil {
		return fmt.Errorf("The APK could not be read: %w", err)
	}
	defer archive.Close()
	var content []byte
	for _, entry := range archive.File {
		if entry.Name == plan.Metadata.Path {
			if content, err = readEntry(entry); err != nil {
				return err
			}
		}
	}
	if fmt.Sprintf("%x", sha256.Sum256(content)) != plan.Metadata.SourceSHA256 {
		return errors.New("The APK is not the one this release was made from.")
	}
	for _, edit := range plan.Metadata.Edits {
		replacement, err := hex.DecodeString(edit.Bytes)
		if err != nil || edit.Offset < 0 || edit.Offset+len(replacement) > len(content) {
			return errors.New("Invalid metadata patch in the release.")
		}
		copy(content[edit.Offset:], replacement)
	}
	if fmt.Sprintf("%x", sha256.Sum256(content)) != plan.Metadata.PatchedSHA256 {
		return errors.New("The patched metadata differs from the release.")
	}
	return os.WriteFile(dest, content, 0644)
}

var noticePart = regexp.MustCompile(`^notices\.zip(\.[0-9]+)?$`)

func downloadNotices(ctx context.Context, client *http.Client, base string, parts []string, size int64, digest, dest string, progress func(string)) error {
	out, err := os.Create(dest)
	if err != nil {
		return err
	}
	defer out.Close()
	sum := sha256.New()
	var done int64
	for _, part := range parts {
		if !noticePart.MatchString(part) {
			return errors.New("Invalid Bunker notice package")
		}
		req, err := http.NewRequestWithContext(ctx, http.MethodGet, base+part, nil)
		if err != nil {
			return err
		}
		resp, err := client.Do(req)
		if err != nil {
			return fmt.Errorf("Bunker’s notices were not downloaded: %w", err)
		}
		if resp.StatusCode != http.StatusOK {
			resp.Body.Close()
			return fmt.Errorf("Bunker’s notices were not downloaded: HTTP %d", resp.StatusCode)
		}
		n, err := io.Copy(io.MultiWriter(out, sum), io.LimitReader(resp.Body, size-done+1))
		resp.Body.Close()
		if err != nil {
			return fmt.Errorf("Bunker’s notices were not downloaded: %w", err)
		}
		done += n
		progress(fmt.Sprintf("Downloading Bunker’s notices · %d%%", min(done, size)*100/size))
	}
	if done != size || digest != "" && hex.EncodeToString(sum.Sum(nil)) != digest {
		return errors.New("Incomplete Bunker notices")
	}
	return out.Close()
}

// playScript is the web builder's Play.sh for a release.
func playScript(ctx context.Context, client *http.Client, url string, release windowsRelease) ([]byte, error) {
	req, err := http.NewRequestWithContext(ctx, http.MethodGet, url, nil)
	if err != nil {
		return nil, err
	}
	resp, err := client.Do(req)
	if err != nil {
		return nil, fmt.Errorf("Play.sh was not downloaded: %w", err)
	}
	defer resp.Body.Close()
	body, err := io.ReadAll(io.LimitReader(resp.Body, 64<<10))
	if err != nil || resp.StatusCode != http.StatusOK {
		return nil, errors.New("Play.sh was not downloaded.")
	}
	script := strings.ReplaceAll(string(body), "\r\n", "\n")
	for _, mark := range []string{"@ASSET@", "@VERSION@", "@SHA256@"} {
		if strings.Count(script, mark) != 1 {
			return nil, errors.New("Bunker’s Play.sh is not the one this launcher knows.")
		}
	}
	if !strings.HasPrefix(script, "#!/usr/bin/env bash\n") || !strings.Contains(script, `"$runtime/launcher"`) {
		return nil, errors.New("Bunker’s Play.sh is not the one this launcher knows.")
	}
	script = strings.Replace(script, "@ASSET@", release.Asset, 1)
	script = strings.Replace(script, "@VERSION@", release.Version, 1)
	script = strings.Replace(script, "@SHA256@", release.Runtime, 1)
	return []byte(script), nil
}
