package main

// A Bunker server on another computer: serverHost in launcher.json. Without
// one the launcher starts its own server, as before.

import (
	"bufio"
	"bytes"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"time"
)

// checkServerHost returns the server's host: a host name or IP address in
// lower case. "" is this computer, as are 127.0.0.1 and localhost.
func checkServerHost(value string) (string, error) {
	host := strings.ToLower(strings.TrimSpace(value))
	if strings.ContainsAny(host, "/:@?#[]\\ \t") {
		return "", fmt.Errorf("Enter the server's host name or IPv4 address only, without http://, a port or a path.")
	}
	if address, pin, ok := strings.Cut(host, "~"); ok {
		key, err := hex.DecodeString(pin)
		if address == "" || err != nil || len(key) != 32 {
			return "", fmt.Errorf("Use the host~public-key address from the multiplayer server.")
		}
	}
	if host == "127.0.0.1" || host == "localhost" {
		return "", nil
	}
	return host, nil
}

// serverHostError is a failure to reach the saved server host. The launcher
// window opens with it, so the host can be changed or cleared.
type serverHostError struct{ error }

func (e serverHostError) Unwrap() error { return e.error }

// checkServerPorts makes sure the server takes connections on its game and asset ports.
func checkServerPorts(host string, assetPort int) error {
	return serverAnswers(host, assetPort, 5*time.Second)
}

// serverAnswers is checkServerPorts with the time to wait for each port: the Server dialog's Check waits less.
func serverAnswers(host string, assetPort int, wait time.Duration) error {
	host, _, _ = strings.Cut(host, "~")
	for _, port := range []int{assetPort - baseAssetPort + 8003, assetPort} {
		connection, err := net.DialTimeout("tcp", net.JoinHostPort(host, strconv.Itoa(port)), wait)
		if err != nil {
			return fmt.Errorf("The Bunker server at %s does not answer on port %d (%v).\nStart bunker-server there with port offset %d, or choose This computer under ⋮ → Modify server to play on this computer.",
				host, port, err, assetPort-baseAssetPort)
		}
		connection.Close()
	}
	return nil
}

// remoteData stands in for the data folder in what the players read of a server's settings.
func remoteData(data string) string { return filepath.Join(data, "remote") }

// The asset ports a Bunker server for other devices is looked for on besides the
// saved one: the phones' (8080) and the Windows launcher's (38080).
var wellKnownAssetPorts = []int{baseAssetPort, defaultWindowsAssetPort}

// forwarderWait is how long Bunker's forwarder may take to say the server answered.
var forwarderWait = 15 * time.Second

// playOn plays on the Bunker server at host through Bunker's own forwarder
// (bunker-server -forward), as the phone launchers do: it takes the server's
// ports on this computer and passes each connection on, writes the server's
// Display and Controller for this platform in data/remote/pods, starts the
// day again as that server counts, and sends the player back to its title
// screen after a change in the server's Pod Programs. A server on this
// computer (127.0.0.1) is only read from, and the forwarder ends at once.
// The server's asset port is the saved one or a well-known one, and is
// returned; stop ends the forwarder.
func playOn(l layout, server, host string, saved int, log io.Writer) (assetPort int, stop func(), err error) {
	ports := []int{saved}
	for _, port := range wellKnownAssetPorts {
		if port != saved && host != "127.0.0.1" {
			ports = append(ports, port)
		}
	}
	for _, port := range ports {
		if stop, err = startForwarder(l, server, host, port, log); err == nil {
			if host == "127.0.0.1" { // nothing to pass on: it has fetched the settings, and is not kept
				stop()
				stop = func() {}
			}
			return port, stop, nil
		}
		if errors.Is(err, errNoForwarder) {
			break
		}
	}
	return 0, nil, err
}

var errNoForwarder = errors.New("This build's Bunker is too old to play on another computer's server (bunker-server has no -forward).")

func startForwarder(l layout, server, host string, assetPort int, log io.Writer) (func(), error) {
	var said bytes.Buffer
	forward := exec.Command(server, "-forward", host, "-port-offset", strconv.Itoa(assetPort-baseAssetPort),
		"-data", l.serverData(), "-settings", filepath.Join(remoteData(l.data), "pods"), "-stdin")
	forward.Stderr = io.MultiWriter(log, &said)
	out, _, stop, err := startHeld(forward)
	if err != nil {
		return nil, fmt.Errorf("Bunker's server program did not start: %v", err)
	}
	ready := make(chan string, 1)
	go func() {
		line, _ := bufio.NewReader(out).ReadString('\n')
		ready <- line
		io.Copy(io.Discard, out)
	}()
	select {
	case line := <-ready:
		if strings.Contains(line, "\"forward\"") {
			return stop, nil
		}
	case <-time.After(forwarderWait):
		forward.Process.Kill()
	}
	stop()
	if strings.Contains(said.String(), "flag provided but not defined") {
		return nil, errNoForwarder
	}
	reason := "no answer in time"
	for _, line := range strings.Split(said.String(), "\n") {
		if text, ok := strings.CutPrefix(line, "bunker-server: "); ok {
			reason = strings.TrimSpace(text)
		}
	}
	return nil, fmt.Errorf("The Bunker server at %s does not answer at asset port %d (port offset %d).\nStart it there for other devices, or choose This computer under ⋮ → Modify server to play on this computer.\n%s",
		host, assetPort, assetPort-baseAssetPort, reason)
}

// hostedFile is where -server notes its asset port while it runs, in data.
func hostedFile(data string) string { return filepath.Join(data, "host", "server.json") }

// hostedHere is where a Bunker server for other devices that this installation
// runs now (-server) answers: 127.0.0.1, or the one address it was opened on,
// and its asset port. Nothing is asked of the network unless it left its
// note; a note it could not remove is removed.
func hostedHere(data string) (host string, assetPort int, ok bool) {
	var note struct {
		Address   string
		AssetPort int
	}
	b, err := os.ReadFile(hostedFile(data))
	if err != nil || json.Unmarshal(b, &note) != nil || !validAssetPort(note.AssetPort) {
		return "", 0, false
	}
	if note.Address == "" || note.Address == "0.0.0.0" {
		note.Address = "127.0.0.1"
	}
	connection, err := net.DialTimeout("tcp", net.JoinHostPort(note.Address, strconv.Itoa(note.AssetPort)), time.Second)
	if err != nil {
		os.Remove(hostedFile(data))
		return "", 0, false
	}
	connection.Close()
	return note.Address, note.AssetPort, true
}
