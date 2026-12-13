// Linked only when the prepared Bunker server supplies the shared launcher.
// Keep all save interpretation, artwork and rendering in Bunker's own module.
package main

import "lunar-tear/server/mobile"

func init() { launcherHome = mobile.LauncherHome }
