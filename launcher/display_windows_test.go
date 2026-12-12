package main

import "testing"

func TestHDRMessage(t *testing.T) {
	profile := displaySettings{hdrPeak: 900, hdrPaper: 260, hdrUI: 210, hdrColor: 0,
		hdrHue: -37, hdrWarmth: -18, hdrContrast: 124, hdrMidtones: 86}
	levels, colors := profile.hdrMessage()
	if uint64(levels) != 900|260<<16|210<<32 || uint64(colors) != 143|82<<16|124<<32|86<<48 {
		t.Fatalf("unexpected live settings %#x, %#x", levels, colors)
	}
}
