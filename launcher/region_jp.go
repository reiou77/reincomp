//go:build reincomp_jp

package main

// A portable executable is built for one guest ABI. Never reuse the writable
// directories of another region, even when both downloads share a folder.
const (
	gameRegion         = "jp"
	gameAPK            = "25b6326c610290dd1f581fc3b41e60efb1126172aae45804d5345caa0b653609"
	originalMasterHash = "13730fb40bafaeace7a4eedb3dc9029200bac3ccdc334035bb6d2aebc2209b69"
	inputMasterName    = "20240405123139.bin.e"
	playerDirectory    = ".bunker-player-jp"
	updatePrefix       = ".bunker-jp-update-"
	linuxState         = ".reincomp-jp"
	linuxPrefix        = "reincomp-linux-jp-x86_64-"
	windowsKit         = "windows-jp"
)
