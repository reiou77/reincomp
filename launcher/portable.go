package main

import (
	"bytes"
	"compress/gzip"
	"crypto/sha256"
	"encoding/binary"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strings"
)

const packageMagic = "BUNKER.WINDOWS.1"
const packageChunk = 4 << 20

type playerFile struct {
	Path        string   `json:"path"`
	Size        int64    `json:"size"`
	Chunks      []string `json:"chunks"`
	Compression string   `json:"compression,omitempty"`
	StoredSize  int64    `json:"storedSize,omitempty"`
}

func (p playerFile) diskSize() int64 {
	if p.Compression == "gzip" {
		return p.StoredSize
	}
	return p.Size
}

var lockPlayerPackage = func(string) (func(), error) {
	return nil, errors.New("the portable player requires Windows")
}

func immutableMember(name string) bool {
	top, rest, ok := strings.Cut(name, "/")
	if !ok || !fs.ValidPath(name) || strings.ContainsAny(name, `\:`) {
		return false
	}
	for _, part := range strings.Split(name, "/") {
		if strings.HasSuffix(part, ".") || strings.HasSuffix(part, " ") {
			return false
		}
	}
	switch top {
	case "game", "pods", "server", "licenses":
		return true
	case "data":
		return strings.HasPrefix(rest, "native/") || strings.HasPrefix(rest, "apk-assets/") || strings.HasPrefix(rest, "storage/files/il2cpp/") ||
			rest == "game-sound.apk" || rest == "original-master.bin.e" || rest == "import-master.bin.e"
	}
	return false
}

type installation struct {
	root  string
	close func()
}

// packageFooter reads the package footer at the end of f. found is false for a
// file that carries no package.
func packageFooter(f *os.File) (footer [28]byte, end int64, found bool, err error) {
	info, err := f.Stat()
	if err != nil || info.Size() < int64(len(footer)) {
		return footer, 0, false, err
	}
	end = info.Size() - int64(len(footer))
	if _, err = f.ReadAt(footer[:], end); err != nil {
		return footer, 0, false, err
	}
	return footer, end, string(footer[:16]) == packageMagic, nil
}

// packageDataFile names the data file of a two-file build: the executable's
// own name with .pak in place of .exe, in the same folder.
func packageDataFile(exe string) string {
	return strings.TrimSuffix(exe, filepath.Ext(exe)) + ".pak"
}

// splitPackage turns a one-file player into a two-file one: the package behind
// the executable (from start to size) becomes the data file beside it, and the
// executable is replaced by its own first start bytes. Windows lets a running
// program be renamed, so the old image moves into an update stage folder, which
// a later start removes (cleanUpdateStages).
func splitPackage(exe string, f *os.File, start, size int64) error {
	write := func(name string, from, length int64) error {
		out, err := os.OpenFile(name, os.O_WRONLY|os.O_CREATE|os.O_TRUNC, 0755)
		if err != nil {
			return err
		}
		_, err = io.Copy(out, io.NewSectionReader(f, from, length))
		if err == nil {
			err = out.Sync()
		}
		return errors.Join(err, out.Close())
	}
	data := packageDataFile(exe)
	if err := write(data+".partial", start, size-start); err != nil {
		os.Remove(data + ".partial")
		return err
	}
	if err := os.Rename(data+".partial", data); err != nil {
		os.Remove(data + ".partial")
		return err
	}
	stage, err := os.MkdirTemp(filepath.Dir(exe), updatePrefix)
	if err != nil {
		return err
	}
	launcher, old := filepath.Join(stage, "player.exe"), filepath.Join(stage, "old.exe")
	if err = write(launcher, 0, start); err == nil {
		// Go opens files without delete sharing, which a rename needs.
		f.Close()
		if err = os.Rename(exe, old); err == nil {
			if err = os.Rename(launcher, exe); err == nil {
				return nil
			}
			// The one-file executable still holds its package and wins over the data file.
			err = errors.Join(err, os.Rename(old, exe))
		}
	}
	os.Remove(launcher)
	os.Remove(stage)
	return err
}

// Normal builds use the launcher directory. A browser-built player installs
// its immutable members beside itself, from the package behind the executable
// (one-file builds) or from the data file beside it (two-file builds: the same
// bytes, cut where the executable ends). Saves and settings never appear in
// the package manifest.
func playerInstallation(exe string) (installation, error) {
	outer := filepath.Dir(exe)
	f, err := os.Open(exe)
	if err != nil {
		return installation{}, err
	}
	defer f.Close()
	footer, end, found, err := packageFooter(f)
	if err != nil {
		return installation{}, err
	}
	// A one-file player that is this running program becomes two files once its
	// package is installed: an update from a release that built one file ends here.
	split := func() {}
	if self, e := os.Executable(); found && e == nil && runtime.GOOS == "windows" && strings.EqualFold(filepath.Clean(self), filepath.Clean(exe)) {
		whole := end + int64(len(footer))
		split = func() {
			start := whole - int64(len(footer)) - int64(binary.LittleEndian.Uint32(footer[16:])) - int64(binary.LittleEndian.Uint64(footer[20:]))
			if err := splitPackage(exe, f, start, whole); err != nil {
				fmt.Fprintln(os.Stderr, "The player stays one file:", err)
			}
		}
	}
	if !found {
		name := packageDataFile(exe)
		data, openErr := os.Open(name)
		if errors.Is(openErr, fs.ErrNotExist) {
			if _, e := os.Stat(filepath.Join(outer, "game")); e == nil || runtime.GOOS != "windows" {
				return installation{outer, func() {}}, nil
			}
			return installation{}, fmt.Errorf("%s is missing.\n\nThis build is two files. Put %s in the same folder as %s:\n%s",
				filepath.Base(name), filepath.Base(name), filepath.Base(exe), outer)
		}
		if openErr != nil {
			return installation{}, openErr
		}
		defer data.Close()
		if footer, end, found, err = packageFooter(data); err != nil {
			return installation{}, err
		}
		if !found {
			return installation{}, fmt.Errorf("%s is incomplete or is not this player's data file. Download it again.", filepath.Base(name))
		}
		f = data
	}
	n := int64(binary.LittleEndian.Uint32(footer[16:]))
	body := binary.LittleEndian.Uint64(footer[20:])
	if n <= 0 || n > 32<<20 || n > end || body > uint64(end-n) {
		return installation{}, errors.New("invalid Windows player package footer")
	}
	raw := make([]byte, n)
	if _, err = f.ReadAt(raw, end-n); err != nil {
		return installation{}, err
	}
	var manifest struct {
		Format int
		Files  []playerFile
	}
	if err = json.Unmarshal(raw, &manifest); err != nil {
		return installation{}, err
	}
	if manifest.Format != 1 && manifest.Format != 2 {
		return installation{}, errors.New("unsupported Windows player package version")
	}
	var total uint64
	seen := make(map[string]bool)
	for _, part := range manifest.Files {
		key := strings.ToLower(part.Path)
		_, pathErr := filepath.Localize(part.Path)
		validEncoding := part.Compression == "" && part.StoredSize == 0 || manifest.Format == 2 && part.Compression == "gzip" && part.StoredSize > 0
		if pathErr != nil || !immutableMember(part.Path) || seen[key] || !validEncoding || part.Size < 0 || uint64(part.diskSize()) > body-total ||
			uint64(len(part.Chunks)) != (uint64(part.Size)+packageChunk-1)/packageChunk {
			return installation{}, fmt.Errorf("invalid player package member %q", part.Path)
		}
		seen[key] = true
		total += uint64(part.diskSize())
	}
	if total != body || !seen["game/windowsplayer.exe"] || !seen["server/bunker-server.exe"] || !seen["data/import-master.bin.e"] {
		return installation{}, errors.New("incomplete Windows player package")
	}
	fingerprint := fmt.Sprintf("%x", sha256.Sum256(raw))
	install := filepath.Join(outer, playerDirectory)
	if err = os.MkdirAll(install, 0755); err != nil {
		return installation{}, err
	}
	dir, err := os.Lstat(install)
	if err != nil || !dir.IsDir() || dir.Mode()&os.ModeSymlink != 0 {
		return installation{}, fmt.Errorf("the player cache must be a directory beside the executable")
	}
	root, err := os.OpenRoot(install)
	if err != nil {
		return installation{}, err
	}
	defer root.Close()
	// Serialize installers and keep this generation selected until the game
	// exits. Windows releases the lock even if the launcher is terminated.
	release, err := lockPlayerPackage(install)
	if err != nil {
		return installation{}, err
	}
	keep := false
	defer func() {
		if !keep {
			release()
		}
	}()
	const owner = "Bunker portable player 1"
	if marker, readErr := root.ReadFile(".owner"); readErr != nil || string(marker) != owner {
		items, listErr := os.ReadDir(install)
		if listErr != nil {
			return installation{}, listErr
		}
		for _, item := range items {
			if item.Name() != ".package-lock" {
				return installation{}, fmt.Errorf("the folder %s is already in use", install)
			}
		}
		if err = root.WriteFile(".owner", []byte(owner), 0600); err != nil {
			return installation{}, err
		}
	}
	cleanUpdateStages(outer)
	if existing, err := root.ReadFile(".package"); err == nil && string(existing) == fingerprint {
		keep = true
		split()
		return installation{install, release}, nil
	}
	// A launcher that was closed mid-install leaves its staging folder. This
	// launcher holds the lock, so every staging folder here is abandoned.
	if items, listErr := os.ReadDir(install); listErr == nil {
		for _, item := range items {
			if item.IsDir() && strings.HasPrefix(item.Name(), ".install-") {
				os.RemoveAll(filepath.Join(install, item.Name()))
			}
		}
	}
	// Verify the full download before replacing any file in a working install.
	incoming, err := os.MkdirTemp(install, ".install-")
	if err != nil {
		return installation{}, err
	}
	defer os.RemoveAll(incoming)
	stage, err := os.OpenRoot(incoming)
	if err != nil {
		return installation{}, err
	}
	defer stage.Close()
	source := io.NewSectionReader(f, end-n-int64(body), int64(body))
	buffer := make([]byte, packageChunk)
	for _, part := range manifest.Files {
		name, _ := filepath.Localize(part.Path)
		if err = stage.MkdirAll(filepath.Dir(name), 0755); err != nil {
			return installation{}, err
		}
		out, err := stage.OpenFile(name, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0600)
		if err != nil {
			return installation{}, err
		}
		stored := &io.LimitedReader{R: source, N: part.diskSize()}
		var decoded io.Reader = stored
		var compressed *gzip.Reader
		if part.Compression == "gzip" {
			compressed, err = gzip.NewReader(stored)
			if err != nil {
				out.Close()
				return installation{}, fmt.Errorf("opening compressed %s: %w", name, err)
			}
			decoded = compressed
		}
		left := part.Size
		for _, expected := range part.Chunks {
			chunk := buffer[:min(int64(len(buffer)), left)]
			if _, err = io.ReadFull(decoded, chunk); err != nil {
				break
			}
			want, decodeErr := hex.DecodeString(expected)
			digest := sha256.Sum256(chunk)
			if decodeErr != nil || !bytes.Equal(want, digest[:]) {
				err = fmt.Errorf("invalid player data for %s", name)
				break
			}
			if _, err = out.Write(chunk); err != nil {
				break
			}
			left -= int64(len(chunk))
		}
		if compressed != nil {
			if err == nil {
				var extra [1]byte
				if n, end := compressed.Read(extra[:]); n != 0 || end != io.EOF || stored.N != 0 {
					err = fmt.Errorf("invalid compressed length or checksum for %s", name)
				}
			}
			err = errors.Join(err, compressed.Close())
		}
		err = errors.Join(err, out.Close())
		if err != nil {
			return installation{}, err
		}
	}
	if seen["game/package_assets.py"] {
		if err := checkOriginals(filepath.Join(incoming, "data", "game-sound.apk"), filepath.Join(incoming, "data", "original-master.bin.e")); err != nil {
			return installation{}, err
		}
		// Browser builds carry the player's original assets once. Convert them
		// in the verified staging directory before publishing this generation.
		convert := exec.Command(filepath.Join(incoming, "pods", "python", "python.exe"), "-I", "-B", "-X", "utf8",
			filepath.Join(incoming, "game", "package_assets.py"), filepath.Join(incoming, "data", "game-sound.apk"), incoming,
			filepath.Join(incoming, "data", "storage", "files", "il2cpp", "Metadata", "global-metadata.dat"))
		if gameRegion == "jp" {
			convert.Args = append(convert.Args, "--jp")
		}
		hideHelperWindow(convert)
		if out, e := convert.CombinedOutput(); e != nil {
			return installation{}, fmt.Errorf("preparing the APK assets: %w\n%s", e, out)
		}
		for _, dir := range []string{"game/WindowsPlayer_Data", "data/apk-assets", "data/native", "data/storage/files/il2cpp"} {
			err = fs.WalkDir(os.DirFS(incoming), dir, func(name string, entry fs.DirEntry, e error) error {
				if e != nil {
					return e
				}
				if entry.IsDir() {
					return nil
				}
				if !entry.Type().IsRegular() || !immutableMember(name) {
					return fmt.Errorf("invalid generated player asset %s", name)
				}
				key := strings.ToLower(name)
				if !seen[key] {
					manifest.Files = append(manifest.Files, playerFile{Path: name})
					seen[key] = true
				}
				return nil
			})
			if err != nil {
				return installation{}, err
			}
		}
	}
	if err = root.Remove(".package"); err != nil && !errors.Is(err, fs.ErrNotExist) {
		return installation{}, err
	}
	for _, part := range manifest.Files {
		name, _ := filepath.Localize(part.Path)
		if err = root.MkdirAll(filepath.Dir(name), 0755); err != nil {
			return installation{}, err
		}
		if err = root.Rename(filepath.Join(filepath.Base(incoming), name), name); err != nil {
			return installation{}, err
		}
	}
	if err = root.WriteFile(".package-part", []byte(fingerprint), 0600); err != nil {
		return installation{}, err
	}
	if err = root.Rename(".package-part", ".package"); err != nil {
		return installation{}, err
	}
	keep = true
	split()
	return installation{install, release}, nil
}
