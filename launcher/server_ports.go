package main

import (
	"errors"
	"fmt"
	"net"
	"os"
	"regexp"
	"runtime"
	"strconv"
	"strings"
	"syscall"
)

type busyServerPort int

func (port busyServerPort) Error() string {
	return fmt.Sprintf("Port %d is already in use. Choose another asset port in Modify server or close the other game or server and try again.", port)
}

// Check the three loopback listeners before starting a local Lunar Tear
// session. Never connect to the other process or silently use its save.
func checkLocalPorts(assetPort int) error {
	for _, port := range []int{assetPort - 77, assetPort, assetPort - 5080} {
		listener, err := net.Listen("tcp4", "127.0.0.1:"+strconv.Itoa(port))
		if err == nil {
			listener.Close()
			continue
		}
		// Go's syscall.EADDRINUSE on Windows differs from Winsock's WSAEADDRINUSE.
		if errors.Is(err, syscall.EADDRINUSE) || (runtime.GOOS == "windows" && errors.Is(err, syscall.Errno(10048))) {
			return busyServerPort(port)
		}
		// Let the server report unrelated errors with its own diagnostics.
	}
	return nil
}

// Another process can still take a port between the check and the server
// binding it. Older Windows servers report Winsock's message verbatim.
var serverPortConflict = regexp.MustCompile(`\bPort (\d+) is already used\b|\blisten tcp(?:4)? 127\.0\.0\.1:(\d+): bind: (?:Only one usage of each socket address|address already in use)\b`)

func localServerFailure(log string, linux bool) error {
	detail := ""
	if content, err := os.ReadFile(log); err == nil {
		content = content[max(0, len(content)-2048):]
		lines := strings.Split(strings.TrimSpace(string(content)), "\n")
		detail = lines[len(lines)-1]
		if conflict := serverPortConflict.FindStringSubmatch(string(content)); conflict != nil {
			if port, err := strconv.ParseUint(conflict[1]+conflict[2], 10, 16); err == nil && port != 0 {
				return busyServerPort(port)
			}
		}
	}
	if linux {
		return fmt.Errorf("Lunar Tear could not start.\n%s\nSee %s", detail, log)
	}
	return fmt.Errorf("The server did not start. See %s.", log)
}
