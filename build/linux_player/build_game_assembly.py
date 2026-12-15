"""Build the Linux Unity IL2CPP adapter from the supported original game image."""
import argparse
import ctypes
import hashlib
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys

from stage import UNITY_SYMBOLS_SHA256
from engine_calls import registrations

ROOT = Path(__file__).resolve().parents[2]
BIAS = 0x80000000
sys.path.insert(0, str(ROOT / "build/native_player"))
sys.path.insert(0, str(ROOT / "build"))
import game_regions
from generate_abi import ArmImage


def relocated_pointers(arm, slots):
    result = {}
    for section in arm.sections:
        if section[1] != 4:  # SHT_RELA
            continue
        start, size = section[4:6]
        for at, kind, value in struct.iter_unpack("<QQq", memoryview(arm.data)[start:start + size]):
            if kind == 1027 and at in slots:  # R_AARCH64_RELATIVE, symbol zero
                result[at] = value
    return result


def managed_modules(arm):
    # Il2CppCodeGenModule registrations in the pinned Global ELF. The original
    # relocation addends identify each managed method before the image is loaded.
    expected = {
        0x7230bb8: ("mscorlib.dll", 11443),
        0x7235a20: ("UnityEngine.CoreModule.dll", 3231),
        0x7235cc0: ("UnityEngine.UI.dll", 1650),
        0x7235ec8: ("Cinemachine.dll", 915),
        0x7235f48: ("UnityEngine.Purchasing.Stores.dll", 848),
        0x7235fb0: ("UniRx.Async.dll", 798),
        0x72360e8: ("Unity.Postprocessing.Runtime.dll", 615),
        0x72361b8: ("UnityEngine.IMGUIModule.dll", 559),
        0x72362f0: ("Unity.RenderPipelines.Lightweight.Runtime.dll", 317),
        0x72363c0: ("UnityEngine.Purchasing.dll", 298),
        0x7236530: ("Unity.Services.Analytics.dll", 259),
        0x72366d0: ("Unity.Services.Core.Internal.dll", 173),
        0x7237580: ("UnityEngine.UIModule.dll", 103),
        0x72376b8: ("ArtCore.dll", 88),
        0x7237c00: ("UnityEngine.SharedInternalsModule.dll", 67),
        0x7237cd0: ("Unity.RenderPipelines.Core.Runtime.dll", 53),
        0x7237e90: ("UnityEngine.TextRenderingModule.dll", 49),
        0x7237f60: ("UnityEngine.InputLegacyModule.dll", 53),
        0x7238490: ("UnityEngine.AssetBundleModule.dll", 22),
        0x72389a8: ("Unity.Services.Core.dll", 15),
    }

    fields = relocated_pointers(arm, {module + offset for module in expected for offset in (0, 16, 32, 40)})
    owners = {}
    invoker_indices, adjustor_slots = set(), set()
    for module, (name, count) in expected.items():
        pos = arm.offset(fields[module])
        if not arm.data.startswith(name.encode() + b"\0", pos) or arm.word(module + 8) != count:
            raise ValueError(f"Unexpected {name} registration in the original IL2CPP image")
        table = fields[module + 16]
        owners.update((table + 8 * index, name) for index in range(count))
        invoker_indices.update(struct.unpack_from(f"<{count}i", arm.data, arm.offset(fields[module + 40])))
        # An adjustor thunk accepts a boxed value type and passes its payload
        # to the original instance method. The pairs are (metadata token, PC).
        for index in range(arm.word(module + 24)):
            adjustor_slots.add(fields[module + 32] + 16 * index + 8)
    groups = {name: set() for name, _ in expected.values()}
    for slot, pc in relocated_pointers(arm, owners).items():
        if pc:
            groups[owners[slot]].add(BIAS + pc)
    code = 0x7237e08
    invoker_count = arm.word(code + 40)
    invokers = relocated_pointers(arm, {code + 48})[code + 48]
    invoker_indices.discard(-1)
    if invoker_count != 12168 or not all(0 <= i < invoker_count for i in invoker_indices):
        raise ValueError("Invalid IL2CPP runtime invoker registration")
    dispatch_slots = adjustor_slots | {invokers + 8 * i for i in invoker_indices}
    dispatch = relocated_pointers(arm, dispatch_slots)
    if dispatch.keys() != dispatch_slots:
        raise ValueError("Missing IL2CPP runtime invoker or value-type adjustor")
    return groups, {BIAS + pc for pc in dispatch.values()}


def generic_variant_groups(arm, groups):
    # The game can select a different List<T> or Dictionary<K,V> body for the
    # same managed method depending on which assets Unity deserializes.
    code, metadata = 0x7237e08, 0x7239230
    fields = relocated_pointers(arm, {code + 0x18, metadata + 0x28, metadata + 0x48})
    count = arm.word(code + 0x10)
    function_count, spec_count = arm.word(metadata + 0x20), arm.word(metadata + 0x40)
    if (count, function_count, spec_count) != (82112, 116310, 121746):
        raise ValueError("Unexpected IL2CPP generic method registration")
    table = fields[code + 0x18]
    targets = relocated_pointers(arm, range(table, table + 8 * count, 8))
    functions = arm.offset(fields[metadata + 0x28])
    specs = arm.offset(fields[metadata + 0x48])
    variants = {}
    for index in range(function_count):
        spec_index, pointer_index = struct.unpack_from("<ii", arm.data, functions + 16 * index)
        if not 0 <= spec_index < spec_count or not -1 <= pointer_index < count:
            raise ValueError("Invalid generic method index in the supported game")
        entry = targets.get(table + 8 * pointer_index)
        if entry:
            definition, = struct.unpack_from("<i", arm.data, specs + 12 * spec_index)
            variants.setdefault(definition, set()).add(BIAS + entry)
    return [{pc for family in variants.values() if not family.isdisjoint(roots) for pc in family}
            for roots in groups]


def first_scene_scripts(arm):
    # Zero-based MethodDef ranges for the Assembly-CSharp components in level0
    # (dark_gameplay). Four of its components load serialized Paradigm graphs,
    # which instantiate other node types and their nested delegates by token.
    # UI, post-processing and Cinemachine are already included as whole modules.
    components = {
        "RenderManager": (46283, 30), "TransitionPlayIn": (90104, 8),
        "CameraManager": (101054, 12), "PPVOverrider": (101067, 10),
        "Adam.Framework.Gameplay.Paradigm": (102601, 2592),
        "Adjust": (110940, 37), "AdjustPurchase": (111120, 6),
    }
    module = 0x6fd4938
    fields = relocated_pointers(arm, {module, module + 16})
    if arm.word(module + 8) != 111740 or not arm.data.startswith(b"Assembly-CSharp.dll\0", arm.offset(fields[module])):
        raise ValueError("Unexpected first-scene game assembly registration")
    table = fields[module + 16]
    slots = {table + 8 * index for start, count in components.values() for index in range(start, start + count)}
    return {BIAS + pc for pc in relocated_pointers(arm, slots).values() if pc}


BUNKER_MODULES = ("text_buffer", "remain_days", "gimmick_capacity", "camera_edge")


def patch_bunker_library(image, bunker, work, region="global"):
    """Bunker's checked word patches to the game code, the same set the Windows
    build applies before its lift (native_release.py patch_runtime_library):
    build/native_player/bunker-library-patches.c with the pinned Bunker modules,
    compiled for this host. Fails on any original word that differs."""
    mobile = Path(bunker) / "android/app/src/main/cpp"
    helper = work / "bunker-library-patches.so"
    subprocess.run(["gcc", "-std=c11", "-O2", "-shared", "-fPIC", "-I" + str(mobile),
                    *(["-DREINCOMP_JP"] if region == "jp" else []),
                    ROOT / "build/native_player/bunker-library-patches.c",
                    *(mobile / (name + ".c") for name in BUNKER_MODULES), "-o", helper], check=True)
    library = ctypes.CDLL(str(helper))
    apply = library.apply_bunker_library_patches
    apply.argtypes = [ctypes.POINTER(ctypes.c_ubyte)]
    apply.restype = ctypes.c_char_p
    # In each verified ELF the executable segment is addressed at its file offset.
    patched = bytearray(image)
    failure = apply((ctypes.c_ubyte * len(patched)).from_buffer(patched))
    if failure:
        raise ValueError(f"Bunker code patch did not match: {failure.decode()}")
    return bytes(patched)


def build(image_path, unity, tools, out, heads, jobs, scratch=None, bunker=None, trace=False, shards=None):
    if jobs < 1:
        raise ValueError("--jobs must be positive")
    image = image_path.read_bytes()
    region = game_regions.identify(hashlib.sha256(image).hexdigest(), "il2cpp")
    game = game_regions.directory(region)
    if region == "jp":
        # The small bootstrap below uses Global-only type indices. Always
        # compile the complete client for a Japanese input.
        if heads and heads.resolve() != (game / "heads-il2cpp.txt").resolve():
            raise ValueError("Use game/jp/heads-il2cpp.txt with a Japanese game library")
        heads = game / "heads-il2cpp.txt"
    elif heads and heads.resolve() == (game / "jp/heads-il2cpp.txt").resolve():
        raise ValueError("Japanese traces do not match a Global library")
    arm = ArmImage(image)
    with (unity / "UnityPlayer_s.debug").open("rb") as src:
        if hashlib.file_digest(src, "sha256").hexdigest() != UNITY_SYMBOLS_SHA256:
            raise ValueError("Expected Unity 2019.4.29f1 Linux IL2CPP symbols")
    symbols = subprocess.check_output(["nm", "--defined-only", unity / "UnityPlayer_s.debug"], text=True)
    names = sorted(re.findall(r"^[0-9a-f]+ b (il2cpp_\w+)$", symbols, re.M))
    exports = arm.exports()
    if len(names) != 222 or set(names) - exports.keys():
        raise ValueError("Linux Unity and the original IL2CPP export table do not match")
    init, = [section for section in arm.sections if section[1] == 14]  # SHT_INIT_ARRAY
    out.mkdir(parents=True, exist_ok=True)
    partial = not heads
    if partial:
        # VM, PLT, static constructors and bundled C++ library in the pinned binary.
        pcs = {int(pc, 16) for pc in (ROOT / "game/heads-il2cpp.txt").read_text().split()}
        heads = out / "heads.txt"
        bootstrap = {pc for pc in pcs if 0x820ca440 <= pc < 0x820cdb00 or 0x8254d000 <= pc < 0x82631000}
        def write_heads(path, entries):
            path.write_text("".join(f"{pc:#x}\n" for pc in sorted(entries)))

        write_heads(heads, bootstrap)

    # The code patches of every player (game/patches.json) and the Linux player's
    # own (linux-patches.json: the Windows player's separately compiled
    # navigation, snap-scroll and liveness methods, here patched in the image the
    # whole game is lifted from). Each Linux patch names the bytes it replaces.
    out.mkdir(parents=True, exist_ok=True)
    # Bunker's game-code fixes, as the Windows build applies them before its lift
    # (the text builder's capacity, remaining days, world map gimmick capacity,
    # the widescreen story camera, the Hidden Stories season row). The lift reads
    # this patched library; the patches below go on top of it.
    bunkered = patch_bunker_library(image, bunker, out, region)
    bunker_ranges = [at for page in range(0, len(image), 4096) if image[page:page + 4096] != bunkered[page:page + 4096]
                     for at in range(page, min(page + 4096, len(image)), 4) if image[at:at + 4] != bunkered[at:at + 4]]
    patched_library = out / "libil2cpp.bunker.so"
    if not patched_library.exists() or patched_library.read_bytes() != bunkered:
        patched_library.write_bytes(bunkered)
    patches = json.loads((game / "patches.json").read_text())
    linux_patches = (game / "linux-patches.json" if region == "jp"
                     else Path(__file__).with_name("linux-patches.json"))
    for patch in json.loads(linux_patches.read_text()):
        at = int(patch["address"], 16) - BIAS
        if image[at:at + len(bytes.fromhex(patch["original"]))].hex() != patch["original"]:
            raise ValueError(f"The original code at {patch['address']} changed")
        patches.append({k: patch[k] for k in ("address", "bytes", "why")})
    for patch in patches:
        at = int(patch["address"], 16) - BIAS
        end = at + len(bytes.fromhex(patch["bytes"]))
        if "original" in patch and image[at:end].hex() != patch["original"]:
            raise ValueError(f"Unexpected {region} instruction at {patch['address']}")
        if any(at <= word < end for word in bunker_ranges):
            raise ValueError(f"{patch['address']} is patched both by Bunker and by reincomp")
    merged = out / "patches.json"
    if not merged.exists() or json.loads(merged.read_text()) != patches:
        merged.write_text(json.dumps(patches, indent=1) + "\n")

    def compile_heads(source, traces, options):
        subprocess.run([sys.executable, ROOT / "recompiler/lift_all.py", "--lib", patched_library,
                        "--bias", hex(BIAS), "--heads", source, "--toolchain", tools,
                        "--poll", tools / "poll-instrument", "--jobs", str(jobs), "--shard-size", "64",
                        "--target", "x86_64-linux-gnu", "--out", traces, "--image-cache", (scratch or out) / "images",
                        "--patches", merged,
                        *(["--scratch",scratch] if scratch else []),
                        *(["--shards", shards / "lifted"] if shards else []),
                        *options], check=True)
        manifest = json.loads((traces / "result.json").read_bytes())
        return [traces / name for name in manifest["objects"]], set(manifest.get("unlinked", []))

    boundaries = ["--trace-boundaries", game / "heads-il2cpp.txt"]
    options = [*boundaries, "--entry-only"] if partial else []
    objects, unresolved = compile_heads(heads, out / "traces", options)
    if partial:
        modules, managed_dispatch = managed_modules(arm)
        covered = set(bootstrap)
        def compile_group(group, roots):
            roots = roots - covered
            if not roots:
                return set()
            if not roots <= pcs:
                raise ValueError(f"{group} contains an unknown ARM method entry")
            source = out / (group + "-heads.txt")
            write_heads(source, roots)
            extra, references = compile_heads(source, out / group, options)
            objects.extend(extra)
            unresolved.update(references)
            covered.update(roots)
            return references

        compile_group("core-library", modules.pop("mscorlib.dll"))
        asset_bundles = modules.pop("UnityEngine.AssetBundleModule.dll")
        ui_modules = ("UI", "IMGUIModule", "UIModule", "TextRenderingModule", "InputLegacyModule")
        user_interface = set().union(*(modules.pop(f"UnityEngine.{name}.dll") for name in ui_modules))
        compile_group("unity-managed", set.union(*modules.values()))
        # RuntimeInitializeOnLoadMethodAttribute entries from Global 3.7.1
        # metadata. Unity invokes these by metadata token, across assemblies.
        initializers = Path(__file__).with_name("scene-initializers.txt").read_text().splitlines()
        compile_group("scene-initializers", {int(row.split()[0], 16) for row in initializers})
        # Generic collection bodies and cross-module helpers called directly by
        # these modules are link dependencies even before Unity selects a scene.
        dependencies = (unresolved & pcs) - covered
        callbacks = {int(pc, 16) for pc in Path(__file__).with_name("bootstrap-callbacks.txt").read_text().split()}
        framework_generics, extra_generics = generic_variant_groups(arm, (dependencies, callbacks))
        compile_group("module-dependencies", dependencies)
        compile_group("module-generics", framework_generics)
        compile_group("generic-methods", extra_generics)
        compile_group("callbacks", callbacks)
        compile_group("unity-ui", user_interface)
        compile_group("asset-bundles", asset_bundles)
        compile_group("managed-dispatch", managed_dispatch)
        scene_references = compile_group("first-scene", first_scene_scripts(arm))
        compile_group("first-scene-dependencies", scene_references & pcs)
        scene_generics, = generic_variant_groups(arm, (scene_references,))
        compile_group("first-scene-generics", scene_generics)
    entries = sorted(pc for obj in objects for pc in json.loads(obj.with_suffix(".done").read_bytes())["defs"])
    spring = None
    springs = game / "spring_group.entries" if region == "jp" else ROOT / "build/native_player/abi-2019.4.29f1/spring_group.entries"
    if not partial and springs.exists():
        # The character spring animation's managed call group, compiled together
        # at -O2 with its leaves inlined, as on Windows (build_spring_group.py);
        # the link wraps the group's entries (spring.rsp).
        # The image lift_all.py lifted: the library with the merged patches,
        # named by its SHA-256 in the image cache.
        from lift_new_traces import load_image
        flat, start, _ = load_image(patched_library)
        flat = bytearray(flat)
        for patch in patches:
            at = int(patch["address"], 16) - BIAS - start
            flat[at:at + len(bytes.fromhex(patch["bytes"]))] = bytes.fromhex(patch["bytes"])
        lifted_image = (scratch or out) / "images" / (hashlib.sha256(flat).hexdigest() + ".bin")
        builder = ROOT / "recompiler/tools/build_spring_group.py"
        version = hashlib.sha256(builder.read_bytes() + springs.read_bytes() + lifted_image.stem.encode() +
                                 (tools / "poll-instrument").read_bytes()).hexdigest()[:16]
        spring = (shards or out) / ("spring-" + version)
        if not (spring / "spring.rsp").exists():
            subprocess.run([sys.executable, builder, "--image", lifted_image, "--image-sha256", lifted_image.stem,
                            "--heads", heads, "--lifter", tools / "remill-lift", "--semantics", tools,
                            "--instrumenter", tools / "poll-instrument", "--clang", "/usr/lib/llvm-18/bin/clang",
                            "--output", spring, "--entries", springs, "--target", "x86_64-linux-gnu",
                            "--poll-flags", "--speed --inline-poll=state --direct-calls=state --inline-stores"], check=True)
    def generate(name, contents):
        path = out / name
        if not path.exists() or path.read_text() != contents:
            path.write_text(contents)

    generate("game-traces.inc", "".join(f"TRACE({pc:x})\n" for pc in entries))
    generate("unlinked.inc", "".join(f"UNLINKED({pc:x})\n" for pc in sorted(unresolved.difference(entries))))
    generate("engine-names.inc", "".join(json.dumps(name) + ",\n" for name in sorted(registrations(unity))))
    generate("api.inc", "".join(f"API({name}, {BIAS + exports[name]:#x})\n" for name in names))
    generate("init.inc", f"constexpr uintptr_t initOffset = {init[3]:#x}, initCount = {init[5] // 8};\n")
    generate("game-region.txt", region + "\n")
    generate("objects.txt", "".join(str(obj) + "\n" for obj in objects))
    generate("spring.rsp", (spring / "spring.rsp").read_text() if spring else "")
    generate("exports.map", "{ global: " + "; ".join(names) + "; local: *; };\n")
    build_dir = out / "cmake"
    subprocess.run(["cmake", "-S", Path(__file__).resolve().parent, "-B", build_dir,
                    "-DGENERATED=" + str(out), "-DBUNKER=" + str(Path(bunker).resolve()),
                    "-DBUNKER_PAD_TRACE=" + ("ON" if trace else "OFF")], check=True)
    subprocess.run(["cmake", "--build", build_dir, "--parallel", str(jobs)], check=True)
    target = out / "GameAssembly.so"
    pending = out / "GameAssembly.so.tmp"
    shutil.copyfile(build_dir / target.name, pending)
    pending.replace(target)
    print(f"Built {target} with {len(names)} native Unity exports and {len(entries)} translated traces")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("lib", "unity", "toolchain", "out"):
        parser.add_argument("--" + arg, type=Path, required=True)
    parser.add_argument("--heads", type=Path, help="original guest entry addresses to compile (default: VM bootstrap)")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--scratch", type=Path, help="store temporary LLVM IR and the shared input image on a fast local filesystem")
    parser.add_argument("--shards", type=Path, help="keep the compiled game code here for every build on this machine; "
                        "a build in a new --out folder then compiles only what changed")
    parser.add_argument("--bunker", type=Path, required=True, help="the pinned Bunker checkout, for its controller code")
    parser.add_argument("--pad-trace", action="store_true", help="a verification build: the controller code logs to bunker-pad.log")
    args = parser.parse_args()
    import fcntl
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    with (out / ".assembly.lock").open("a+b") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            parser.exit(1, f"Another Linux assembly build is using {out}\n")
        build(args.lib, args.unity, args.toolchain.resolve(), out, args.heads, args.jobs, args.scratch, args.bunker, args.pad_trace,
              args.shards.resolve() if args.shards else None)
