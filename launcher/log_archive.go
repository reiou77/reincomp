package main

import (
	"archive/zip"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"net/http"
	"os"
	"path/filepath"
	"regexp"
	"strings"
	"time"
)

var logFilename = regexp.MustCompile(`(?i)\.log(\.[0-9]+)?(\.gz)?$`)

// The folder beside a run's logs that holds the run before it.
const previousRun = "previous"

// runLog reports the files one run of the game writes afresh: its logs and
// the note the player leaves when it stops at a call it cannot make.
func runLog(name string) bool {
	return name == "boundary.txt" || logFilename.MatchString(name) && name != "last-update-error.log"
}

// keepPreviousRun moves the last run's logs into previous/ before a new run
// overwrites them, so an export made after a crash and a restart still holds
// the run that crashed. A folder with no logs yet keeps what it had.
func keepPreviousRun(dirs ...string) {
	for _, dir := range dirs {
		entries, err := os.ReadDir(dir)
		if err != nil {
			continue
		}
		var logs []string
		for _, entry := range entries {
			if entry.Type().IsRegular() && runLog(entry.Name()) {
				logs = append(logs, entry.Name())
			}
		}
		if len(logs) == 0 {
			continue
		}
		kept := filepath.Join(dir, previousRun)
		if os.RemoveAll(kept) != nil || os.Mkdir(kept, 0o755) != nil {
			continue
		}
		for _, name := range logs {
			// A file something still holds open stays where it is.
			os.Rename(filepath.Join(dir, name), filepath.Join(kept, name))
		}
	}
}

// logFolders are where a run's logs are, for keepPreviousRun.
func (l layout) logFolders(root string) []string {
	if l.linux {
		return []string{l.data}
	}
	return []string{l.data, filepath.Join(root, "game")}
}

func diagnosticFile(dir, name string) bool {
	if filepath.Base(dir) == previousRun {
		return runLog(name)
	}
	if logFilename.MatchString(name) {
		return true
	}
	if dir == "data" && (name == "update-error.txt" || name == "upscale-log.txt") {
		return true
	}
	if dir == "game" {
		switch name {
		case "frame-cpu.tsv", "gc-pauses.tsv", "managed-profile.tsv", "render-profile.tsv",
			"field-inflation.tsv", "field-load-queue.tsv", "field-metadata.tsv", "managed-enums.tsv",
			"movie-metadata.tsv", "posted-work-samples.tsv", "slow-callbacks.tsv", "story-work.tsv",
			"transition-samples.tsv", "weapon-query-check.tsv", "frame-release.csv", "render-submit.csv",
			"render-thread.csv", "boundary.txt", "native-root-test.txt", "enum-requests.txt", "field-store-check.txt",
			"liveness-check.txt", "managed-methods.txt":
			return true
		}
	}
	return false
}

func writeLogArchive(out io.Writer, root string) error {
	install, err := os.OpenRoot(root)
	if err != nil {
		return err
	}
	defer install.Close()
	z := zip.NewWriter(out)
	dirs := []string{".", "logs", "data", "data/" + previousRun, "data/logs", "data/server", "data/pods", "data/pods/patcher",
		"game", "game/" + previousRun, "game/logs", "game/Crashes"}
	if linuxPlayer {
		dirs = []string{linuxState, linuxState + "/" + previousRun, linuxState + "/logs", linuxState + "/save", linuxState + "/pods", linuxState + "/pods/patcher"}
	}
	for _, dir := range dirs {
		stat, err := install.Lstat(dir)
		if os.IsNotExist(err) {
			continue
		}
		if err != nil {
			return err
		}
		if !stat.IsDir() {
			continue
		}
		nested := dir == "logs" || dir == "data/logs" || dir == "game/logs" || dir == "game/Crashes" || dir == linuxState+"/logs"
		err = fs.WalkDir(install.FS(), dir, func(name string, entry fs.DirEntry, err error) error {
			if os.IsNotExist(err) {
				return nil
			}
			if err != nil {
				return err
			}
			if name == dir {
				return nil
			}
			if entry.IsDir() && !nested {
				return fs.SkipDir
			}
			if !entry.Type().IsRegular() || !diagnosticFile(dir, entry.Name()) {
				return nil
			}
			file, err := install.Open(name)
			if os.IsNotExist(err) { // A log can rotate while the game is running.
				return nil
			}
			if err != nil {
				return err
			}
			defer file.Close()
			return addLogFile(z, name, file)
		})
		if err != nil {
			return err
		}
	}
	info, err := z.CreateHeader(&zip.FileHeader{Name: "info.txt", Method: zip.Deflate, Modified: time.Now()})
	if err != nil {
		return err
	}
	bunker, _ := fs.ReadFile(install.FS(), "pods/VERSION")
	if linuxPlayer {
		bunker, _ = os.ReadFile(filepath.Join(at(root).pods, "VERSION"))
	}
	bunkerVersion, _, _ := strings.Cut(string(bunker), "\n")
	if linuxPlayer {
		if _, err = fmt.Fprintf(info, "reincomp %s (Linux)\n%s\nExported %s\n\n"+
			"The previous folder holds the logs of the run before this one.\n", version, strings.TrimSpace(bunkerVersion), time.Now().Format(time.RFC3339)); err != nil {
			return err
		}
		return z.Close()
	}
	if _, err = fmt.Fprintf(info, "reincomp %s\n%s\nExported %s\n\n"+
		"The previous folders (data/previous, game/previous) hold the logs of the run before this one.\n"+
		"game/frame-state.log records frame timings and memory at five-second intervals during gameplay.\n"+
		"Match memory and gpuMemory rows to timings by frame number. Memory is in MiB. -1 means unavailable.\n"+
		"Compare GPU usage with its budget for the same adapter and segment. Local memory can be system RAM on integrated GPUs.\n",
		version, strings.TrimSpace(bunkerVersion), time.Now().Format(time.RFC3339)); err != nil {
		return err
	}
	return z.Close()
}

func addLogFile(z *zip.Writer, name string, file *os.File) error {
	stat, err := file.Stat()
	if err != nil {
		return err
	}
	if !stat.Mode().IsRegular() {
		return nil
	}
	entry, err := z.CreateHeader(&zip.FileHeader{Name: name, Method: zip.Deflate, Modified: stat.ModTime()})
	if err == nil {
		// Read the bytes present at export time even if the writer keeps appending.
		_, err = io.Copy(entry, io.LimitReader(file, stat.Size()))
	}
	return err
}

// The native setup window and -export-logs work even when WebView2 cannot
// start. Never truncate an existing file, including a log being collected.
func saveLogArchive(root, name string) error {
	if !strings.EqualFold(filepath.Ext(name), ".zip") {
		return errors.New("Choose a .zip file for the logs.")
	}
	f, err := os.OpenFile(name, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0600)
	if os.IsExist(err) {
		return errors.New("That file already exists. Choose a new name for the logs.")
	}
	if err != nil {
		return err
	}
	if err := errors.Join(writeLogArchive(f, root), f.Close()); err != nil {
		os.Remove(name)
		return err
	}
	return nil
}

func serveLogArchive(out http.ResponseWriter, r *http.Request, root string) {
	if r.Method != http.MethodGet {
		http.Error(out, "Method not allowed", http.StatusMethodNotAllowed)
		return
	}
	f, err := os.CreateTemp("", "reincomp-logs-*.zip")
	if err == nil {
		defer os.Remove(f.Name())
		defer f.Close()
		err = writeLogArchive(f, root)
	}
	if err != nil {
		http.Error(out, "Could not export logs: "+err.Error(), http.StatusInternalServerError)
		return
	}
	name := "reincomp-logs-" + time.Now().Format("20060102-150405") + ".zip"
	out.Header().Set("Content-Type", "application/zip")
	out.Header().Set("Content-Disposition", `attachment; filename="`+name+`"`)
	http.ServeContent(out, r, name, time.Time{}, f)
}
