"""Check a cold FSR/DLSS launch, field resizing and full-size scene AA in Summons.

Record with REINCOMP_TRACE_FSR=1 and stay at each size until fsr31.log reports
output=direct in the field and nonzero jitter with output=menu in Summons.
Pass fsr31.log and frame-state.log from the same run.
"""

import argparse
from pathlib import Path
import re


def check(fsr, frames, *, resize_menu=False):
    field = re.search(r"\bframe=(\d+) scene=(-?\d+) .*?actor=3D highest=1 loaded=1", frames)
    if not field or "arrived at GachaTopScreenView" not in frames:
        raise ValueError("The capture must reach the loaded 3D field and the Summons screen.")
    scenes = [(int(frame), handle, name) for frame, handle, name in
              re.findall(r"^Frame (\d+) active scene (-?\d+) (\S+)", frames, re.M)]
    field_start = max((frame for frame, handle, _ in scenes
                       if frame <= int(field[1]) and handle == field[2]), default=None)
    menu_start = next((frame for frame, _, name in scenes if frame > int(field[1]) and name == "default"), None)
    if field_start is None or menu_start is None or "with scene AA before UI" not in fsr:
        raise ValueError("Missing menu AA transition.")
    menu_end = next((frame for frame, _, name in scenes if frame > menu_start and name != "default"), float("inf"))

    source = size = None
    startup = False
    field_sizes = []
    menu_sizes = []
    jittered = False
    for line in fsr.splitlines():
        if "FSR disabled" in line or "FSR using copied output:" in line:
            raise ValueError(line)
        ready = re.match(r"(?:AMD FSR|NVIDIA DLSS) [\w.]+(?:, preset \w+)? ready: (\d+x\d+) -> (\d+x\d+)$", line)
        if ready:
            source, size = ready.groups()
        sample = re.match(r"Frame (\d+) camera=.* output=(\w+)$", line)
        if not sample:
            continue
        frame = int(sample[1])
        if menu_start <= frame < menu_end:
            menu = re.search(r" (\d+x\d+) jitter ([-.\d]+) ([-.\d]+) output=menu$", line)
            if not menu or menu[1] != size or source != size:
                raise ValueError(f"Menu requires native-size scene AA before UI. Got {line}")
            jittered |= bool(float(menu[2]) or float(menu[3]))
            if not menu_sizes or menu_sizes[-1] != size:
                menu_sizes.append(size)
        elif sample[2] == "menu" and frame < menu_start:
            raise ValueError(f"Menu pass outside the menu at frame {frame}.")
        elif sample[2] != "direct":
            continue
        elif frame < field_start:
            startup = True
        elif frame < menu_start and size and (not field_sizes or field_sizes[-1] != size):
            field_sizes.append(size)
    if not startup:
        raise ValueError("No direct-output frame during startup.")
    if not field_sizes or field_sizes[0] not in field_sizes[2:]:
        raise ValueError(f"No verified field resize away and back. Observed sizes: {field_sizes}")
    if not jittered:
        raise ValueError("No jittered scene AA sample in the menu.")
    if resize_menu and menu_sizes[0] not in menu_sizes[2:]:
        raise ValueError(f"No verified menu resize away and back. Observed sizes: {menu_sizes}")
    return field_sizes


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fsr_log", type=Path)
    parser.add_argument("frame_log", type=Path)
    parser.add_argument("--resize-menu", action="store_true", help="also require a resize away and back in Summons")
    args = parser.parse_args()
    try:
        sizes = check(args.fsr_log.read_text(errors="replace"), args.frame_log.read_text(errors="replace"),
                      resize_menu=args.resize_menu)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    print("Direct output at startup and through", " -> ".join(sizes), "in the field. Full-size scene AA in Summons.")
