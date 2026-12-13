"""Run shared runtime and player tests without an APK, Unity or Bunker."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    root = Path(__file__).resolve().parents[2]
    compiler = sys.argv[1] if len(sys.argv) > 1 else "g++"
    flags = [compiler, "-std=c++17", "-O2", "-DADDRESS_SIZE_BITS=64", "-Ithird_party/remill-include"]
    flags += ["-static"] if os.name == "nt" else ["-pthread"]
    with tempfile.TemporaryDirectory() as directory:
        obj = Path(directory) / "runtime.o"
        poll = Path(directory) / "poll.o"
        binary = Path(directory) / ("test.exe" if os.name == "nt" else "test")
        if os.name == "nt" or sys.platform.startswith("linux"):
            print("recompiler/tests/elf-file.c", flush=True)
            subprocess.run([compiler, "-std=c11", "-O2", "-x", "c", "runtime/elfload.c",
                            "-x", "c", "recompiler/tests/elf-file.c", "-o", binary], cwd=root, check=True)
            subprocess.run([binary], cwd=directory, check=True)
        subprocess.run([*flags, "-c", "runtime/runtime.cpp", "-o", obj], cwd=root, check=True)
        subprocess.run([*flags, "-c", "runtime/cooperative_poll.cpp", "-o", poll], cwd=root, check=True)
        tests = [
            ("recompiler/tests/runtime-dispatch.cpp", obj),
            ("recompiler/tests/reflection-lookup.cpp", obj, poll),
            ("recompiler/tests/startup-block.cpp", obj, poll),
            ("build/native_player/tests/master-table-queries.cpp",),
            ("build/native_player/tests/desktop-bundle.cpp",),
            ("recompiler/tests/guest-reference.cpp", obj),
            ("recompiler/tests/video-decoder.cpp", *(["-luuid", "-lwinmm"] if os.name == "nt" else [])),
            ("recompiler/tests/import-tail-call.cpp", obj),
            ("build/linux_player/tests/test_metadata_leaves.cpp",),
            ("build/linux_player/tests/test_write_barrier.cpp",),
        ]
        if os.name == "nt":
            tests.append(("recompiler/tests/windows-pthread-callbacks.cpp", "host/pthread_host.cpp", obj))
        elif sys.platform.startswith("linux"):
            tests.append(("recompiler/tests/linux-pthreads.cpp", "-Iruntime", "-Ihost", "host/signal_host.cpp", obj))
            tests.append(("build/linux_player/tests/test_asset_bundles.cpp", "-Iruntime", "-Ihost",
                          "build/linux_player/asset_bundles.cpp", "-lcrypto"))
        for source, *dependencies in tests:
            print(source, flush=True)
            subprocess.run([*flags, source, *dependencies, "-latomic", "-o", binary], cwd=root, check=True)
            subprocess.run([binary], cwd=directory, check=True)


if __name__ == "__main__":
    main()
