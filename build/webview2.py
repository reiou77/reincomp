"""Ship the small WebView2 installer by default and package the offline runtime separately."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
from zipfile import ZIP_DEFLATED, ZipFile

from portable_inputs import digest, download

# Pin Microsoft's signed Evergreen Bootstrapper, not its moving fwlink.
INSTALLER = "MicrosoftEdgeWebview2Setup.exe"
INSTALLER_SHA256 = "aa0d34bc63ae42c4f6164c2ee6ecfdf573004a2d073234ef23394a8d8ada2577"
INSTALLER_SOURCE = ("https://msedge.sf.dl.delivery.mp.microsoft.com/filestreamingservice/files/"
                    "6bc1cc9e-830a-4e02-b84e-12837808139d/")


def bootstrapper(pods, cache=None, offline=False):
    dest = pods / INSTALLER
    if dest.is_file() and digest(dest) == INSTALLER_SHA256:
        return
    if offline:
        if dest.exists():
            raise ValueError(f"Unexpected WebView2 installer in {pods}")
        return  # Custom offline inputs can omit the online installer.
    cache = cache or pods
    cache.mkdir(parents=True, exist_ok=True)
    source = download(cache, (INSTALLER, INSTALLER_SHA256), INSTALLER_SOURCE)
    if source != dest:
        shutil.copyfile(source, dest)

VERSION = "159.0.4402.55"
CAB = f"Microsoft.WebView2.FixedVersionRuntime.{VERSION}.x64.cab"
SHA256 = "959cd7b6a485455e48c4434c8a91d41d35d2f46412ab4c9a75def82320be3fe4"
SOURCE = ("https://msedge.sf.dl.delivery.mp.microsoft.com/filestreamingservice/files/"
          "23187849-6448-4ddb-a795-f73e2e5381e5/")


def bundle(folder, cache):
    cache.mkdir(parents=True, exist_ok=True)
    cab = download(cache, (CAB, SHA256), SOURCE)
    folder.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=folder) as tmp:
        if os.name == "nt":
            subprocess.run(["expand.exe", cab, "-F:*", tmp], stdout=subprocess.DEVNULL, check=True)
        else:
            subprocess.run(["cabextract", "-q", "-d", tmp, cab], check=True)
        runtime = Path(tmp) / Path(CAB).stem
        for leaf in ("msedgewebview2.exe", "msedge.dll", "msedge_renderer.dll", "icudtl.dat"):
            if not (runtime / leaf).is_file():
                raise ValueError(f"Incomplete WebView2 runtime, missing {leaf}")
        runtime.rename(folder / "WebView2")
    for name in ("Open Bunker.cmd", "WebView2.txt"):
        text = (Path(__file__).parent / "webview2" / name).read_text(encoding="utf-8")
        (folder / name).write_text(text, encoding="utf-8", newline="\r\n")


def package(out, cache):
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        folder = Path(tmp) / "player"
        bundle(folder, cache)
        target = Path(tmp) / "reincomp-webview2-x64.zip"
        with ZipFile(target, "w", compression=ZIP_DEFLATED, compresslevel=4) as archive:
            for file in sorted(folder.rglob("*")):
                if file.is_file():
                    archive.write(file, file.relative_to(folder))
        target.replace(out / target.name)
        print(out / target.name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cache", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    package(args.out, args.cache)
