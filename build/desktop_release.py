"""Resolve the desktop kits used by the offline builder and RecompLauncher."""
import json
from pathlib import Path
import re

from game_regions import PROFILES
from portable_inputs import KIT, KIT_RELEASE, PORTABLE, RELEASE, ROOT

VERSION = (ROOT / "launcher/VERSION").read_text().strip()
PAGES = "https://veritr1x.github.io/bunker/"
WEB = ("windows-worker.js", "linux-worker.js", "desktop-inputs.js", "linux-play.sh")


def desktop_release(region, jp_lock=None):
    published = json.loads((ROOT / "release.lock.json").read_bytes())
    if region == "global":
        portable, linux = PORTABLE, published["linuxRuntime"]
        kit, base, suffix = KIT, KIT_RELEASE, ""
        pages = PAGES
    elif region == "jp":
        lock = (json.loads(jp_lock.read_bytes()) if jp_lock else published).get("jp")
        if not lock:
            raise ValueError("The JP kit has no release pin yet. Supply its candidate with --jp-lock.")
        portable, linux = lock["portable"], lock["linuxRuntime"]
        item = lock["browserKit"]
        kit, base, suffix = (item["file"], item["sha256"]), RELEASE, "-jp"
        pages = "https://veritr1x.github.io/reincomp/" if lock.get("separateSite", True) else PAGES
        if kit[0] != f'bunker-windows-jp-browser-{portable["bunkerVersion"]}-reincomp-{VERSION}.zip':
            raise ValueError("Unexpected JP browser kit name")
    else:
        raise ValueError("Unknown desktop region")
    if (linux["asset"] != f"reincomp-linux{suffix}-x86_64-{VERSION}.tar.gz"
            or linux.get("reincompVersion", VERSION) != VERSION
            or linux["bunkerVersion"] != portable["bunkerVersion"] or portable["bunkerVersion"] != PORTABLE["bunkerVersion"]
            or not all(re.fullmatch("[a-f0-9]{64}", x) for x in
                       [kit[1], portable["runtimeManifestSHA256"], portable["sha256"], linux["sha256"]])):
        raise ValueError("The desktop kit, native runtimes and Bunker version must match the release")
    return {"kit": kit, "kitBase": base, "portable": portable, "linux": {"reincompVersion": VERSION, **linux},
            "folder": "windows" + suffix, "pages": pages + "windows" + suffix + "/runtime/"}


def local_runtime(site, release):
    """Accept both a combined site and Bunker's sibling /bunker/ + /reincomp/ layout."""
    if not site:
        return None
    path = site / release["folder"] / "runtime"
    if release["folder"] == "windows-jp" and not path.is_dir():
        sibling = site.parent / "reincomp" / release["folder"] / "runtime"
        if sibling.is_dir():
            return sibling
    return path


def check_region(kit, region):
    info = json.loads(kit.read("kit.json"))
    plan = json.loads(kit.read("game-plan.json"))
    recipe = json.loads(kit.read("link/runtime-link.json"))
    profile = PROFILES[region]
    if (info.get("reincompVersion") != VERSION or info.get("bunkerVersion") != PORTABLE["bunkerVersion"]
            or any(item.get("region", "global") != region for item in (info, plan, recipe))
            or plan["apkSHA256"] != profile["apkSHA256"]
            or plan["metadata"]["sourceSHA256"] != profile["metadataSHA256"]
            or {lib["name"]: lib["sourceSHA256"] for lib in plan["libraries"]} !=
               {name: profile[name + "SHA256"] for name in ("unity", "il2cpp")}
            or (region == "jp" and (plan.get("masterSHA256") != profile["masterSHA256"]
                                   or plan.get("masterName") != profile["masterName"]))):
        raise ValueError(f"Expected the {region} desktop kit for this release")
    return info, plan
