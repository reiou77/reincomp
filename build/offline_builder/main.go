// reincomp-builder builds the Windows EXE or the Linux download without the
// web builder's site (issue 24). The folder it ships in holds the site's own
// build code and precompiled runtime; this program checks them against the
// manifest it was built with, serves them on the loopback interface only and
// lets a browser on this computer do the build, as the site does. It makes no
// network request, and the browser it starts for a command-line build cannot
// resolve any host.
package main

import (
	"archive/tar"
	"crypto/rand"
	"crypto/sha256"
	"embed"
	"encoding/binary"
	"encoding/hex"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"io"
	"net"
	"net/http"
	"os"
	"os/exec"
	"path"
	"path/filepath"
	"runtime"
	"strings"
	"sync"
	"time"
)

//go:embed page/index.html page/builder.js
var page embed.FS

// Set when the release is packaged (package.py): the SHA-256 of builder.json.
var manifestSHA256 string

const (
	windowsName = "NierReincarnation.exe"
	windowsData = "NierReincarnation.pak"
	linuxName   = "NieR-Reincarnation-Linux-x86_64.tar"
	linuxFolder = "NieR Reincarnation/"
	maxResult   = 8 << 30
)

type linuxRelease struct {
	ReincompVersion string `json:"reincompVersion"`
	BunkerVersion   string `json:"bunkerVersion"`
	Asset           string `json:"asset"`
	SHA256          string `json:"sha256"`
	Size            int64  `json:"size"`
}

type japaneseRelease struct {
	WindowsRuntime string       `json:"windowsRuntime"`
	LinuxRelease   linuxRelease `json:"linuxRelease"`
}

type manifest struct {
	Format         int               `json:"format"`
	Version        string            `json:"version"`
	BunkerVersion  string            `json:"bunkerVersion"`
	WindowsRuntime string            `json:"windowsRuntime"`
	LinuxRelease   linuxRelease      `json:"linuxRelease"`
	JP             *japaneseRelease  `json:"jp,omitempty"`
	Files          map[string]string `json:"files"`
}

func fileSHA256(name string) (string, error) {
	f, err := os.Open(name)
	if err != nil {
		return "", err
	}
	defer f.Close()
	h := sha256.New()
	if _, err := io.Copy(h, f); err != nil {
		return "", err
	}
	return hex.EncodeToString(h.Sum(nil)), nil
}

// loadManifest reads builder.json in root and checks it, and every file it
// names, against the digest this program was built with.
func loadManifest(root, expected string) (*manifest, error) {
	raw, err := os.ReadFile(filepath.Join(root, "builder.json"))
	if err != nil {
		return nil, fmt.Errorf("builder.json is missing beside this program: extract the whole ZIP first (%w)", err)
	}
	sum := sha256.Sum256(raw)
	if expected != "" && hex.EncodeToString(sum[:]) != expected {
		return nil, errors.New("builder.json is not the one this program was released with")
	}
	var m manifest
	if err := json.Unmarshal(raw, &m); err != nil {
		return nil, fmt.Errorf("builder.json: %w", err)
	}
	if m.Format != 1 || len(m.Files) == 0 {
		return nil, errors.New("builder.json has an unknown format")
	}
	for name, want := range m.Files {
		if !safeName(name) {
			return nil, fmt.Errorf("builder.json names an unexpected file: %q", name)
		}
		got, err := fileSHA256(filepath.Join(root, filepath.FromSlash(name)))
		if err != nil {
			return nil, fmt.Errorf("a file of the builder is missing: %s", name)
		}
		if got != want {
			return nil, fmt.Errorf("a file of the builder is damaged: %s", name)
		}
	}
	if m.LinuxRelease.Asset != "" && m.Files["linux/"+m.LinuxRelease.Asset] != m.LinuxRelease.SHA256 {
		return nil, errors.New("builder.json's Linux runtime does not match its pin")
	}
	if jp := m.JP; jp != nil {
		if jp.WindowsRuntime != "" && m.Files["site/windows-jp/runtime/runtime.json"] != jp.WindowsRuntime {
			return nil, errors.New("builder.json's Japanese Windows runtime does not match its pin")
		}
		if pin := jp.LinuxRelease; pin.Asset != "" && (pin.Asset != "reincomp-linux-jp-x86_64-"+m.Version+".tar.gz" ||
			pin.ReincompVersion != m.Version || pin.BunkerVersion != m.BunkerVersion ||
			pin.SHA256 == "" || m.Files["linux/"+pin.Asset] != pin.SHA256) {
			return nil, errors.New("builder.json's Japanese Linux runtime does not match its pin")
		}
	}
	return &m, nil
}

func safeName(name string) bool {
	if name == "" || strings.ContainsAny(name, "\\:\x00") || path.Clean(name) != name || path.IsAbs(name) {
		return false
	}
	for _, part := range strings.Split(name, "/") {
		if part == "" || part == "." || part == ".." {
			return false
		}
	}
	return true
}

type builder struct {
	root, out, token string
	m                *manifest
	inputs           map[string]string // "apk" and "master" for a command-line build
	auto             string            // the platform a command-line build makes
	done             chan result
	mu               sync.Mutex
}

type result struct {
	path string
	err  error
}

var contentTypes = map[string]string{
	".html": "text/html; charset=utf-8", ".js": "text/javascript", ".mjs": "text/javascript",
	".json": "application/json", ".wasm": "application/wasm", ".py": "text/plain; charset=utf-8",
	".sh": "text/plain; charset=utf-8", ".txt": "text/plain; charset=utf-8",
}

func (b *builder) finish(r result) {
	select {
	case b.done <- r:
	default:
	}
}

func (b *builder) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	prefix := "/" + b.token + "/"
	if !strings.HasPrefix(r.URL.Path, prefix) {
		http.NotFound(w, r)
		return
	}
	name := strings.TrimPrefix(r.URL.Path, prefix)
	w.Header().Set("Cache-Control", "no-store")
	w.Header().Set("X-Content-Type-Options", "nosniff")
	switch {
	case r.Method == http.MethodGet && (name == "" || name == "builder.js"):
		if name == "" {
			name = "index.html"
		}
		data, _ := page.ReadFile("page/" + name)
		w.Header().Set("Content-Type", contentTypes[path.Ext(name)])
		w.Write(data)
	case r.Method == http.MethodGet && name == "info":
		w.Header().Set("Content-Type", "application/json")
		json.NewEncoder(w).Encode(map[string]any{
			"version": b.m.Version, "bunkerVersion": b.m.BunkerVersion, "windowsRuntime": b.m.WindowsRuntime,
			"linuxRelease": b.m.LinuxRelease, "auto": b.auto, "out": b.out,
			"jp":      b.m.JP,
			"windows": b.m.WindowsRuntime != "" || b.m.JP != nil && b.m.JP.WindowsRuntime != "",
			"linux":   b.m.LinuxRelease.Asset != "" || b.m.JP != nil && b.m.JP.LinuxRelease.Asset != "",
		})
	case r.Method == http.MethodGet && strings.HasPrefix(name, "input/"):
		file, ok := b.inputs[strings.TrimPrefix(name, "input/")]
		if !ok {
			http.NotFound(w, r)
			return
		}
		w.Header().Set("Content-Type", "application/octet-stream")
		http.ServeFile(w, r, file)
	case r.Method == http.MethodGet:
		// Only what the manifest names under site/, each already checked.
		if _, ok := b.m.Files["site/"+name]; !ok || !safeName(name) {
			http.NotFound(w, r)
			return
		}
		kind := contentTypes[path.Ext(name)]
		if kind == "" {
			kind = "application/octet-stream"
		}
		w.Header().Set("Content-Type", kind)
		http.ServeFile(w, r, filepath.Join(b.root, "site", filepath.FromSlash(name)))
	case r.Method == http.MethodPost && (name == "log" || name == "failed"):
		text, err := io.ReadAll(io.LimitReader(r.Body, 64<<10))
		if err != nil {
			http.Error(w, "unreadable", http.StatusBadRequest)
			return
		}
		fmt.Println(strings.TrimSpace(string(text)))
		if name == "failed" && b.auto != "" {
			b.finish(result{err: errors.New("the build failed")})
		}
		w.WriteHeader(http.StatusNoContent)
	case r.Method == http.MethodPost && (name == "result/windows" || name == "result/linux" ||
		name == "result/windows-jp" || name == "result/linux-jp"):
		saved, err := b.save(strings.TrimPrefix(name, "result/"), r.Body)
		if err != nil {
			fmt.Println("Could not save the build:", err)
			http.Error(w, err.Error(), http.StatusInternalServerError)
			if b.auto != "" {
				b.finish(result{err: err})
			}
			return
		}
		fmt.Println("Saved", saved)
		w.Header().Set("Content-Type", "application/json")
		json.NewEncoder(w).Encode(map[string]string{"path": saved})
		if b.auto != "" {
			b.finish(result{path: saved})
		}
	default:
		http.NotFound(w, r)
	}
}

// packageStart finds where the launcher ends in a Windows build of the given
// size: the player package behind it ends in a footer giving its lengths.
func packageStart(f *os.File, size int64) (int64, bool) {
	var footer [28]byte
	if size < int64(len(footer)) {
		return 0, false
	}
	if _, err := f.ReadAt(footer[:], size-int64(len(footer))); err != nil || string(footer[:16]) != "BUNKER.WINDOWS.1" {
		return 0, false
	}
	manifest := int64(binary.LittleEndian.Uint32(footer[16:]))
	body := binary.LittleEndian.Uint64(footer[20:])
	rest := size - int64(len(footer)) - manifest
	if rest <= 0 || body >= uint64(rest) {
		return 0, false
	}
	return rest - int64(body), true
}

// save writes a finished build into the output folder. The Windows build is
// saved as two files, the launcher and the player package it reads from beside
// itself. The Linux download gains the release's runtime archive beside
// Play.sh, which Play.sh then installs from instead of downloading it.
func (b *builder) save(platform string, body io.Reader) (string, error) {
	b.mu.Lock()
	defer b.mu.Unlock()
	if err := os.MkdirAll(b.out, 0o755); err != nil {
		return "", err
	}
	name, dataName, folder := windowsName, windowsData, linuxFolder
	asset := b.m.LinuxRelease.Asset
	if strings.HasSuffix(platform, "-jp") {
		platform = strings.TrimSuffix(platform, "-jp")
		if b.m.JP == nil || (platform == "windows" && b.m.JP.WindowsRuntime == "") ||
			(platform == "linux" && b.m.JP.LinuxRelease.Asset == "") {
			return "", errors.New("this builder does not include the requested Japanese runtime")
		}
		name, dataName = "NierReincarnationJP.exe", "NierReincarnationJP.pak"
		folder, asset = "NieR Reincarnation JP/", b.m.JP.LinuxRelease.Asset
		if platform == "linux" {
			name = "NieR-Reincarnation-JP-Linux-x86_64.tar"
		}
	} else if platform == "linux" {
		name = linuxName
	}
	target := filepath.Join(b.out, name)
	partial := target + ".partial"
	f, err := os.Create(partial)
	if err != nil {
		return "", err
	}
	keep := false
	defer func() {
		f.Close()
		if !keep {
			os.Remove(partial)
		}
	}()
	n, err := io.Copy(f, io.LimitReader(body, maxResult+1))
	if err != nil {
		return "", err
	}
	if n < 512 || n > maxResult {
		return "", errors.New("the browser sent an incomplete build")
	}
	if platform == "linux" {
		if err := appendTar(f, n, folder+asset, filepath.Join(b.root, "linux", asset)); err != nil {
			return "", err
		}
	} else {
		head := make([]byte, 2)
		if _, err := f.ReadAt(head, 0); err != nil || string(head) != "MZ" {
			return "", errors.New("the browser did not send a Windows executable")
		}
		if start, ok := packageStart(f, n); ok {
			data := filepath.Join(b.out, dataName)
			if err := writeData(f, start, n-start, data); err != nil {
				return "", err
			}
			if err := f.Truncate(start); err != nil {
				os.Remove(data)
				return "", err
			}
		}
	}
	if err := f.Close(); err != nil {
		return "", err
	}
	if err := os.Rename(partial, target); err != nil {
		return "", fmt.Errorf("%w (is the previous build still open?)", err)
	}
	keep = true
	return target, nil
}

// writeData saves length bytes of f from start as the build's data file.
func writeData(f *os.File, start, length int64, target string) error {
	partial := target + ".partial"
	out, err := os.Create(partial)
	if err != nil {
		return err
	}
	_, err = io.Copy(out, io.NewSectionReader(f, start, length))
	if e := out.Close(); err == nil {
		err = e
	}
	if err == nil {
		if err = os.Rename(partial, target); err != nil {
			err = fmt.Errorf("%w (is the previous build still open?)", err)
		}
	}
	if err != nil {
		os.Remove(partial)
	}
	return err
}

// appendTar adds one file to the end of a tar archive of the given size.
func appendTar(f *os.File, size int64, name, source string) error {
	end := make([]byte, 1024)
	if size%512 != 0 || size < 2048 {
		return errors.New("the browser did not send a tar archive")
	}
	if _, err := f.ReadAt(end, size-1024); err != nil {
		return err
	}
	for _, c := range end {
		if c != 0 {
			return errors.New("the browser sent a tar archive without its end")
		}
	}
	if err := f.Truncate(size - 1024); err != nil {
		return err
	}
	if _, err := f.Seek(size-1024, io.SeekStart); err != nil {
		return err
	}
	src, err := os.Open(source)
	if err != nil {
		return err
	}
	defer src.Close()
	info, err := src.Stat()
	if err != nil {
		return err
	}
	tw := tar.NewWriter(f)
	header := &tar.Header{Name: name, Mode: 0o644, Size: info.Size(), ModTime: time.Unix(0, 0), Typeflag: tar.TypeReg, Format: tar.FormatUSTAR}
	if err := tw.WriteHeader(header); err != nil {
		return err
	}
	if _, err := io.Copy(tw, src); err != nil {
		return err
	}
	return tw.Close()
}

func findBrowser() string {
	var candidates []string
	if runtime.GOOS == "windows" {
		for _, base := range []string{os.Getenv("ProgramFiles(x86)"), os.Getenv("ProgramFiles"), os.Getenv("LocalAppData")} {
			if base != "" {
				candidates = append(candidates, filepath.Join(base, "Microsoft", "Edge", "Application", "msedge.exe"),
					filepath.Join(base, "Google", "Chrome", "Application", "chrome.exe"))
			}
		}
	}
	for _, name := range []string{"microsoft-edge", "microsoft-edge-stable", "google-chrome", "google-chrome-stable", "chromium", "chromium-browser", "brave-browser"} {
		if found, err := exec.LookPath(name); err == nil {
			candidates = append(candidates, found)
		}
	}
	for _, c := range candidates {
		if info, err := os.Stat(c); err == nil && !info.IsDir() {
			return c
		}
	}
	return ""
}

func openPage(url string) {
	var cmd *exec.Cmd
	if runtime.GOOS == "windows" {
		cmd = exec.Command("rundll32", "url.dll,FileProtocolHandler", url)
	} else {
		cmd = exec.Command("xdg-open", url)
	}
	if err := cmd.Start(); err == nil {
		go cmd.Wait()
	}
}

func run() error {
	self, err := os.Executable()
	if err != nil {
		return err
	}
	if resolved, err := filepath.EvalSymlinks(self); err == nil {
		self = resolved
	}
	root := filepath.Dir(self)
	platform := "windows"
	if runtime.GOOS != "windows" {
		platform = "linux"
	}
	apk := flag.String("apk", "", "the original 3.7.1 ARM64 APK, Global or Japanese when included")
	master := flag.String("master", "", "matching original master data (Global 20240404193219.bin.e or JP 20240405123139.bin.e)")
	flag.StringVar(&platform, "platform", platform, "what to build: windows or linux")
	out := flag.String("out", filepath.Join(root, "output"), "the folder the build is saved in")
	browser := flag.String("browser", "", "the Chromium-based browser a command-line build runs in (default: Edge, Chrome or Chromium)")
	files := flag.String("files", root, "the folder with builder.json, site and linux")
	noOpen := flag.Bool("no-open", false, "do not open the page; print its address only")
	showVersion := flag.Bool("version", false, "print the release this builds and stop")
	flag.Parse()
	if flag.NArg() != 0 || (*apk == "") != (*master == "") {
		return errors.New("give both --apk and --master, or neither to choose the files in the page")
	}
	if platform != "windows" && platform != "linux" {
		return errors.New("--platform is windows or linux")
	}
	if manifestSHA256 == "" {
		fmt.Println("Development build: builder.json is not checked against a release.")
	}
	fmt.Println("Checking the builder's files…")
	m, err := loadManifest(*files, manifestSHA256)
	if err != nil {
		return err
	}
	if *showVersion {
		fmt.Printf("reincomp %s on Bunker %s\n", m.Version, m.BunkerVersion)
		return nil
	}
	outDir, err := filepath.Abs(*out)
	if err != nil {
		return err
	}
	secret := make([]byte, 16)
	if _, err := rand.Read(secret); err != nil {
		return err
	}
	b := &builder{root: *files, out: outDir, token: hex.EncodeToString(secret), m: m, done: make(chan result, 1)}
	if *apk != "" {
		b.inputs = map[string]string{}
		for name, file := range map[string]string{"apk": *apk, "master": *master} {
			info, err := os.Stat(file)
			if err != nil || info.IsDir() {
				return fmt.Errorf("cannot read %s", file)
			}
			b.inputs[name], _ = filepath.Abs(file)
		}
		b.auto = platform
	}
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		return err
	}
	server := &http.Server{Handler: b}
	go server.Serve(listener)
	defer server.Close()
	url := fmt.Sprintf("http://%s/%s/", listener.Addr(), b.token)
	if b.auto == "" {
		fmt.Printf("reincomp %s builder. Builds are saved in %s\n", m.Version, outDir)
		fmt.Println("Choose the files in the page that opens in your browser. If none opens, visit:")
		fmt.Println(" ", url)
		fmt.Println("Close this window when you are done.")
		if !*noOpen {
			openPage(url)
		}
		select {}
	}
	program := *browser
	if program == "" {
		if program = findBrowser(); program == "" {
			return errors.New("no Edge, Chrome or Chromium found: name one with --browser, or run without --apk and --master to use your own browser")
		}
	}
	profile, err := os.MkdirTemp("", "reincomp-builder-")
	if err != nil {
		return err
	}
	defer os.RemoveAll(profile)
	cmd := exec.Command(program, "--headless=new", "--no-first-run", "--disable-sync", "--disable-extensions",
		"--disable-background-networking", "--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE 127.0.0.1",
		"--user-data-dir="+profile, url)
	if err := cmd.Start(); err != nil {
		return fmt.Errorf("cannot start %s: %w", program, err)
	}
	exited := make(chan error, 1)
	go func() { exited <- cmd.Wait() }()
	var res result
	select {
	case res = <-b.done:
	case err := <-exited:
		// A browser already running may hand the page to itself and leave at once.
		select {
		case res = <-b.done:
		case <-time.After(2 * time.Second):
			return fmt.Errorf("the browser closed before the build completed (%v)", err)
		}
	}
	if cmd.Process != nil {
		cmd.Process.Kill()
		select {
		case <-exited:
		case <-time.After(5 * time.Second):
		}
	}
	if res.err != nil {
		return res.err
	}
	if platform == "linux" {
		fmt.Println("Extract the tar on Linux and run ./Play.sh: the runtime is inside, so the first start downloads nothing.")
	}
	return nil
}

func main() {
	if err := run(); err != nil {
		fmt.Fprintln(os.Stderr, "reincomp-builder:", err)
		if runtime.GOOS == "windows" && len(os.Args) == 1 {
			// Started by a double click: keep the message on screen.
			fmt.Fprintln(os.Stderr, "Press Enter to close.")
			fmt.Scanln()
		}
		os.Exit(1)
	}
}
