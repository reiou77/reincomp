package main

import (
	"os/exec"
	"path/filepath"
	"runtime"
)

// linuxPlayer selects the Linux installation: the folder with Play.sh, its
// state in .reincomp and the downloaded runtime that holds this program.
var linuxPlayer = runtime.GOOS == "linux"

// The runtime folder of a Linux installation: .reincomp/<digest>.
var linuxRuntime string

// Where an installation keeps its parts. Windows has them in game/, server/,
// pods/ and data/ beside the launcher. Linux has the read-only ones in the
// runtime and everything it writes in .reincomp.
type layout struct {
	linux          bool
	data           string // preferences, logs, bunker-view.json, Pod Programs' files
	serverLeaf     string // the save folder inside data
	assets         string // the game files this player imported
	server         string
	pods           string // app/ and VERSION
	python         string
	scripts        string // desktop_services.py, resource_setup.py
	window         string // the helper that shows the Bunker page
	archive        string // the Archive and import helper
	packagedMaster string // the patched master data that came with the player
}

func at(root string) layout {
	if linuxPlayer {
		data, tools := filepath.Join(root, linuxState), filepath.Join(linuxRuntime, "tools")
		return layout{linux: true, data: data, serverLeaf: "save", assets: filepath.Join(data, "resources"),
			server: filepath.Join(linuxRuntime, "bunker-server"), pods: filepath.Join(linuxRuntime, "pods"),
			python: filepath.Join(linuxRuntime, "python", "bin", "python3"), scripts: tools,
			window: filepath.Join(linuxRuntime, "bunker-window"), archive: filepath.Join(tools, "archive-media"),
			packagedMaster: filepath.Join(root, inputMasterName)}
	}
	data, game := filepath.Join(root, "data"), filepath.Join(root, "game")
	return layout{data: data, serverLeaf: "server", assets: filepath.Join(data, "assets"),
		server: filepath.Join(root, "server", "bunker-server.exe"), pods: filepath.Join(root, "pods"),
		python: filepath.Join(root, "pods", "python", "python.exe"), scripts: game,
		window: filepath.Join(game, "resource-window.exe"), archive: filepath.Join(game, "archive-media.exe"),
		packagedMaster: filepath.Join(data, "import-master.bin.e")}
}

func (l layout) serverData() string { return filepath.Join(l.data, l.serverLeaf) }

// podsPython runs a packaged script that needs Pod Programs or its packages.
// The Windows runtime names them in its ._pth file. The Linux runtime is a
// whole CPython that the converter shares, so run_pods.py adds them.
func (l layout) podsPython(script string, args ...string) *exec.Cmd {
	argv := []string{"-I", "-X", "utf8"}
	if l.linux {
		argv = append(argv, "-B", filepath.Join(l.scripts, "run_pods.py"))
	}
	return exec.Command(l.python, append(append(argv, script), args...)...)
}

func defaultAssetPort() int {
	if linuxPlayer {
		return baseAssetPort
	}
	return defaultWindowsAssetPort
}
