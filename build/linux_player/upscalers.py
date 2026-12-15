"""Build the optional native Linux Vulkan upscaler plugin into a player or runtime."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
BUILD = HERE.parent
ROOT = BUILD.parent
sys.path.insert(0, str(BUILD))
from dlss_bridge import fetch  # noqa: E402


def run(*args, **kwargs):
    subprocess.run(args, check=True, **kwargs)


def fidelityfx(pin, work):
    # Only fetch source, headers and the native GLSL compiler driver. The
    # upstream repository also contains binaries and the Windows SDK tools.
    source = work / "source"
    if not (source / ".git").exists():
        run("git", "init", "-q", source)
        run("git", "remote", "add", "origin", "https://github.com/" + pin["repository"] + ".git", cwd=source)
    if not (source / "sdk/CMakeLists.txt").exists():
        run("git", "sparse-checkout", "set", "--no-cone", "/sdk/*", "!/sdk/bin/*", "!/sdk/tools/*",
            "/sdk/tools/binary_store/ffx_sc_native.py", "/LICENSE.txt", cwd=source)
        run("git", "fetch", "--no-tags", "--filter=blob:none", "--depth=1", "origin", pin["commit"], cwd=source)
        run("git", "checkout", "--detach", pin["commit"], cwd=source)
    run("git", "diff", "--quiet", pin["commit"], "--", "sdk", "LICENSE.txt", cwd=source)

    # Build a private copy. The port excludes the Windows swapchain but still
    # references it from its function table, leaving an undefined symbol.
    # Also allow host-visible device memory on unified-memory GPUs when
    # there is no dedicated heap. Prefer device-only memory where available.
    sdk = work / "sdk"
    vk = "src/backends/vk/ffx_vk.cpp"
    shutil.copytree(source / "sdk", sdk, dirs_exist_ok=True, ignore=shutil.ignore_patterns("ffx_vk.cpp"))
    code = (source / "sdk" / vk).read_text()
    for old, new in (
        ("= ffxSetFrameGenerationConfigToSwapchainVK;", "= nullptr;"),
        ("if (requestedProperties == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT && (memProperties",
         "if (bestCandidate != UINT32_MAX && requestedProperties == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT && (memProperties"),
    ):
        if code.count(old) != 1:
            raise ValueError("Review Vulkan backend changes for the pinned FSR SDK")
        code = code.replace(old, new)
    if not (sdk / vk).exists() or (sdk / vk).read_text() != code:
        (sdk / vk).write_text(code)
    build = work / "cmake"
    run("cmake", "-S", sdk, "-B", build, "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_SKIP_RPATH=ON",
        "-DCMAKE_SHARED_LINKER_FLAGS=-Wl,-z,defs", "-DFFX_API_BACKEND=VK_X64", "-DFFX_FSR3UPSCALER=ON",
        "-DFFX_AUTO_COMPILE_SHADERS=ON")
    run("cmake", "--build", build, "--target", "ffx_backend_vk_x64", "--parallel", "3")
    return sdk, build / "src/backends/vk/libffx_backend_vk_x64.so"


def build_upscalers(out, work, test=False, test_dlss=False):
    pins = json.loads((ROOT / "release.lock.json").read_bytes())
    amd, nvidia = pins["linux_fsr_sdk"], pins["dlss_sdk"]
    version = nvidia["release"].removeprefix("v")
    headers = {k: v for k, v in nvidia["files"].items() if k.startswith("include/")}
    ngx = fetch({**nvidia, "files": headers | nvidia["linux_files"]}, work / "ngx")
    lib = ngx / "lib/Linux_x86_64"
    runtime = lib / "rel" / ("libnvidia-ngx-dlss.so." + version)
    sdk, backend = fidelityfx(amd, work / amd["commit"])
    native = BUILD / "native_player"
    sources = [native / name for name in ("fsr31.cpp", "fsr31-interop.cpp", "fsr31-pass.cpp", "fsr31-camera.cpp",
                                           "dlss-bridge.cpp")]
    flags = [os.environ.get("CXX", "c++"), "-std=c++20", "-O2", "-fPIC", "-fvisibility=hidden",
             "-I", sdk / "include", "-I", ngx / "include", f'-DREINCOMP_DLSS_VERSION="{version}"',
             f'-DREINCOMP_FSR_VERSION="{amd["upscaler"]}"', *sources, lib / "libnvsdk_ngx.a",
             backend, "-lvulkan", "-lGL", "-ldl", "-Wl,-z,defs", "-Wl,--exclude-libs,ALL", "-Wl,-rpath,$ORIGIN"]
    plugin = work / "Fsr31.so"
    run(*flags, "-shared", "-o", plugin)
    tools, licenses = out / "tools", out / "licenses"
    tools.mkdir(parents=True, exist_ok=True)
    licenses.mkdir(parents=True, exist_ok=True)
    for path in (plugin, backend, runtime):
        shutil.copyfile(path, tools / path.name)
    shutil.copyfile(sdk / "LICENSE.txt", licenses / "LICENSE.fidelityfx-linux.txt")
    shutil.copyfile(ROOT / "third_party/dlss/LICENSE.txt", licenses / "LICENSE.nvidia-dlss.txt")
    # Resolve every symbol now, including the backend loaded relative to the plugin.
    run(sys.executable, "-Ic", "import ctypes,sys; ctypes.CDLL(sys.argv[1]).BindLinuxUpscaler", tools / plugin.name)
    if test or test_dlss:
        with tempfile.TemporaryDirectory(dir=work) as tmp:
            check = Path(tmp) / "test-upscaler"
            for path in (backend, runtime):
                (check.parent / path.name).symlink_to(tools / path.name)
            run(*flags, HERE / "tests/test_upscaler.cpp", "-lX11", "-o", check)
            env = dict(os.environ, REINCOMP_PLAYER_DATA=tmp)
            for choice, enabled, expected in (("fsr31", test, "AMD FSR"), ("dlss", test_dlss, "NVIDIA DLSS")):
                if enabled:
                    result = subprocess.run([check], env={**env, "REINCOMP_UPSCALER": choice})
                    log = Path(tmp) / "fsr31.log"
                    lines = log.read_text().splitlines() if log.exists() else []
                    print(*lines, sep="\n")
                    result.check_returncode()
                    if sum(line.startswith(expected) and " ready: " in line for line in lines) != 2:
                        raise RuntimeError(f"Expected {expected} at both resolutions")
            if test and not test_dlss:
                # A saved DLSS choice can outlive a change of GPU. On a
                # non-NVIDIA driver even the queued frames must remain visible.
                result = subprocess.run([check, "--expect-fallback"], env={**env, "REINCOMP_UPSCALER": "dlss"})
                if result.returncode != 77:
                    result.check_returncode()
                    print("Verified native rendering after a DLSS request on a non-NVIDIA GPU")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", required=True, type=Path, help="staged Linux player or unpacked runtime")
    parser.add_argument("--work", type=Path, default=ROOT / "build-output/linux-upscalers")
    parser.add_argument("--test", action="store_true", help="exercise FSR through GLX and Vulkan (needs a display)")
    parser.add_argument("--test-dlss", action="store_true", help="require DLSS reconstruction on a Linux RTX system")
    args = parser.parse_args()
    build_upscalers(args.out.resolve(), args.work.resolve(), args.test, args.test_dlss)
