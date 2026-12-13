"""Linux Archive playback for the bundled WebKit's VP8/Vorbis decoder."""
import logging
import os
from pathlib import Path
import subprocess
import tempfile
import threading

# Limit expensive transcodes even if the user quickly changes movies.
_encoder = threading.Lock()


def webm(source: Path, cache: Path) -> Path | None:
    """Cache a playable copy of the already validated local movie, keeping the MP4 intact."""
    target = cache / (source.name + ".webm")
    try:
        with _encoder:
            if target.is_file() and target.stat().st_size and target.stat().st_mtime_ns >= source.stat().st_mtime_ns:
                return target
            cache.mkdir(parents=True, exist_ok=True)
            with tempfile.TemporaryDirectory(dir=cache) as work:
                output = Path(work) / "movie.webm"
                # Use the same codecs and quality as Unity's story player.
                subprocess.run([
                    "ffmpeg", "-nostdin", "-loglevel", "error", "-protocol_whitelist", "file",
                    "-f", "mov", "-i", str(source), "-map", "0:v:0", "-map", "0:a:0?",
                    "-c:v", "libvpx", "-deadline", "realtime", "-cpu-used", "8",
                    "-threads", "4", "-b:v", "4M", "-pix_fmt", "yuv420p",
                    "-c:a", "libvorbis", "-q:a", "4", "-f", "webm", str(output),
                ], check=True, timeout=600)
                if not output.stat().st_size:
                    raise OSError("empty converted movie")
                os.replace(output, target)
            return target
    except (OSError, subprocess.SubprocessError) as exc:
        logging.getLogger(__name__).warning("Cannot convert %s for the Archive: %s", source.name, exc)
        return None
