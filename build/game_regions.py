"""Content identities shared by the native, desktop kit and release builds."""
import hashlib
import json
from pathlib import Path
import re

GAME = Path(__file__).resolve().parents[1] / "game"
PROFILES = json.loads((GAME / "regions.json").read_bytes())


def digest(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def identify(sha256, kind="apk"):
    for region, profile in PROFILES.items():
        if profile[kind + "SHA256"] == sha256:
            return region
    raise ValueError(f"Expected an original Global or Japanese 3.7.1 ARM64 {kind}")


def check_pair(apk, master=None):
    region = identify(digest(apk))
    profile = PROFILES[region]
    if master is not None and digest(master) != profile["masterSHA256"]:
        raise ValueError(f"{profile['label']} APK detected. Choose the original {profile['masterName']}.")
    return region


def directory(region):
    if region not in PROFILES:
        raise ValueError("Unknown game region")
    return GAME if region == "global" else GAME / region


def guest_addresses(region):
    """The same reviewed addresses used by the C++ hooks, for the linker."""
    if region == "global":
        return {}
    source = (directory(region) / "addresses.h").read_text()
    return dict(re.findall(r"^#define REINCOMP_JP_([0-9a-f]{8}) ([0-9a-f]{8})$", source, re.M))


def regional_link_args(arguments, region):
    """Select the native wrappers and rebuild the entire animation wrap list."""
    if region == "global":
        return arguments
    mapping = guest_addresses(region)
    result = []
    springs = [f"{int(line, 16):08x}" for line in (directory(region) / "spring_group.entries").read_text().split()]
    # Spring entries are sorted independently in each release. The only
    # --defsym entries in this group refer to the grouped animation object.
    grouped = {re.fullmatch(r"--defsym=__wrap_sub_([0-9a-f]+)=sub_\1_spring", a)[1]
               for a in arguments if a.startswith("--defsym=__wrap_sub_") and a.endswith("_spring")}
    if len(grouped) != len(springs):
        raise ValueError("Unexpected spring group in the Windows linker recipe")
    emitted = False
    for arg in arguments:
        if (arg.removeprefix("--wrap=sub_") in grouped or
                arg.startswith("--defsym=__wrap_sub_") and arg.endswith("_spring")):
            if not emitted:
                for pc in springs:
                    result += [f"--wrap=sub_{pc}", f"--defsym=__wrap_sub_{pc}=sub_{pc}_spring"]
                emitted = True
        elif arg.startswith("--wrap=sub_"):
            result.append("--wrap=sub_" + mapping[arg.removeprefix("--wrap=sub_")])
        else:
            result.append(arg)
    return result
