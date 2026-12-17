"""Desktop choices for Pod Programs' authenticated Display page."""
import os
from pathlib import Path
import sys
from tempfile import NamedTemporaryFile
from urllib.error import HTTPError
from urllib.request import Request as ControlRequest, urlopen

from fastapi import APIRouter, Form, Request

WINDOW_MODES = {"windowed": "Windowed", "borderless": "Borderless fullscreen", "exclusive": "Exclusive fullscreen"}
SHADOW_MAPS = {"0": "Game default", "2048": "High (2048)", "4096": "Ultra (4096)"}
SHADOW_LEVELS = (("shadow_strength", "Cast strength", 100, 0, 150),
                 ("shadow_detail", "Dark detail", 0, 0, 100))
# Software draws with Mesa's llvmpipe on the CPU, for a GPU driver that crashes the game or leaves it
# black. The launcher reads renderer= from display.conf (launcher/renderer.go).
RENDERERS = {"gpu": "GPU", "software": "Software (slow, for troubleshooting)"}
# The scene drawn larger than the window and shrunk to it (the plugin's REINCOMP_SUPERSAMPLE on Windows, the display
# file's supersample on Linux; launcher/display.go, launcher/linux.go):
# the game has no anti-aliasing, and this smooths its edges for that many more pixels every frame.
SUPERSAMPLE = {"off": "Off", "150": "1.5× the window", "200": "2× the window"}
HDR_LEVELS = (("hdr_peak", "Peak brightness", 400, 400, 4000),
              ("hdr_paper", "Paper white", 160, 80, 400),
              ("hdr_ui", "UI brightness", 140, 80, 400))
# Keep the original hdr_color key so existing saturation settings survive upgrades.
HDR_COLORS = (("hdr_color", "Saturation", 100, 0, 200),
              ("hdr_hue", "Hue", 0, -180, 180),
              ("hdr_warmth", "Warmth", 0, -100, 100),
              ("hdr_contrast", "Contrast", 100, 50, 150),
              ("hdr_midtones", "Midtones", 100, 50, 150))
# Mesa's DLLs, which the Windows launcher places beside the player for a Software start.
SOFTWARE_DLLS = ("opengl32.dll", "libgallium_wgl.dll")
# Windows' class of display adapters: one subkey per adapter with a driver.
DISPLAY_CLASS = r"SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}"


def gpu_ids(registry=None):
    """Display adapter PCI IDs, or None if unreadable."""
    if registry is None and sys.platform == "linux":
        try:
            return ["VEN_" + path.read_text().strip().removeprefix("0x")
                    for path in Path("/sys/class/drm").glob("card[0-9]*/device/vendor")]
        except OSError:
            return None
    if registry is None:
        try:
            import winreg as registry
        except ImportError:
            return None
    ids = []
    try:
        with registry.OpenKey(registry.HKEY_LOCAL_MACHINE, DISPLAY_CLASS) as root:
            index = 0
            while True:
                try:
                    name = registry.EnumKey(root, index)
                except OSError:
                    break
                index += 1
                try:
                    with registry.OpenKey(root, name) as adapter:
                        ids.append(str(registry.QueryValueEx(adapter, "MatchingDeviceId")[0]))
                except OSError:
                    pass
    except OSError:
        return None
    return ids


def offer_dlss(ids):
    """DLSS is offered where an NVIDIA GPU is installed. When the GPUs cannot be read it stays offered: the
    game itself turns DLSS off on another vendor's GPU."""
    return not ids or any("VEN_10DE" in i.upper() for i in ids)


def offer_software(folder, linux):
    """Linux has Mesa's llvmpipe in the system's OpenGL; Windows needs the copy in game/software."""
    return linux or all((folder/"software"/name).is_file() for name in SOFTWARE_DLLS)


def install(control, token):
    # desktop_runtime configures the Pod data directory before importing page modules.
    import android_display as display
    import bunker_text

    display.DEFAULTS.update(fps="144", idle="off", heat="off")
    if (os.getenv("REINCOMP_DECK") or os.getenv("SteamDeck")) == "1":
        display.DEFAULTS.update(fps="max", resolution="720")
    display.FPS = [(str(rate), f"{rate} FPS") for rate in (30, 60, 90, 120, 144, 165)] + [
        ("max", "pods.display.option.fps_max")]
    display.RESOLUTIONS = [
        ("default", "1600 × 900"), *[(str(edge), f"{edge}p") for edge in (540, 640, 720, 900, 1080, 1440, 2160)],
        ("native", "pods.display.option.res_native")]
    def present(*names):
        return all(Path(__file__).with_name(name).is_file() for name in names)
    linux = sys.platform == "linux"
    display.UPSCALE = [("off", "pods.display.option.upscale_off")]
    if linux:
        fsr = present("Fsr31.so", "libffx_backend_vk_x64.so")
        dlss = any(path.is_file() for path in Path(__file__).parent.glob("libnvidia-ngx-dlss.so.*"))
    else:
        fsr = present("Fsr31.dll", "amd_fidelityfx_loader_vk.dll", "amd_fidelityfx_upscaler_vk.dll")
        dlss = present("DlssBridge.dll", "nvngx_dlss.dll")
    if fsr:
        display.UPSCALE.append(("fsr31", "AMD FSR 3.1"))
        if not linux:
            display.UPSCALE.append(("fsr4", "AMD FSR 4"))
        if dlss and offer_dlss(gpu_ids()):
            display.UPSCALE.append(("dlss", "NVIDIA DLSS"))
    # On Windows the plugin sets the render scale; the Linux player does it itself (linux_player/supersample.cpp).
    supersampling = linux or present("Fsr31.dll")
    renderers = RENDERERS if offer_software(Path(__file__).parent, linux) else {"gpu": RENDERERS["gpu"]}
    router = APIRouter()

    def settings():
        try:
            lines = display.conf_path().read_text().splitlines()
        except OSError:
            lines = []
        result = display.parse_settings(lines)
        stored = {}
        for line in lines:
            key, separator, value = line.partition("=")
            if separator:
                stored[key.strip()] = value.strip()
        mode = stored.get("window_mode")
        result["window_mode"] = mode if mode in WINDOW_MODES else "windowed"
        renderer = stored.get("renderer")
        result["renderer"] = renderer if renderer in renderers else "gpu"
        supersample = stored.get("supersample")
        result["supersample"] = supersample if supersample in SUPERSAMPLE else "off"
        # The launcher chose Software after the game crashed while starting; the page's next save drops the reason.
        result["renderer_reason"] = stored.get("renderer_reason", "") if result["renderer"] == "software" else ""
        result["hdr"] = "on" if stored.get("hdr") == "on" else "off"
        size = stored.get("shadow_map")
        result["shadow_map"] = size if size in SHADOW_MAPS else "0"
        for key, _, default, minimum, maximum in (("fsr_quality", "", 1, 0, 4), ("fsr_sharpness", "", 20, 0, 100),
                                                  *HDR_LEVELS, *HDR_COLORS, *SHADOW_LEVELS):
            try:
                value = int(stored.get(key, default))
            except ValueError:
                value = default
            result[key] = value if minimum <= value <= maximum else default
        return result

    @router.get("/display")
    def view(request: Request, message: str = "", error: str = ""):
        return display.templates.TemplateResponse(request, "desktop-display.html", {
            "active": "display", "settings": settings(), "fps": display.FPS, "upscalers": display.UPSCALE,
            "window_modes": WINDOW_MODES.items(), "resolutions": display.RESOLUTIONS, "textures": display.TEXTURES, "idle": display.IDLE,
            "effects": display.EFFECT, "message": message, "error": error, "linux": linux, "renderers": renderers.items(),
            "supersampling": SUPERSAMPLE.items() if supersampling else (),
            "hdr_levels": HDR_LEVELS, "hdr_colors": HDR_COLORS,
            "shadow_maps": SHADOW_MAPS.items(), "shadow_levels": SHADOW_LEVELS})

    @router.post("/display")
    def save(fps: str = Form(...), resolution: str = Form(...), textures: str = Form("full"),
             idle: str = Form("off"), shadows: str = Form("on"), reflections: str = Form("on"), bloom: str = Form("on"),
             upscale: str = Form("off"), fsr_quality: int | None = Form(None, ge=0, le=4),
             fsr_sharpness: int | None = Form(None, ge=0, le=100),
             shadow_map: str | None = Form(None), shadow_strength: int | None = Form(None, ge=0, le=150),
             shadow_detail: int | None = Form(None, ge=0, le=100),
             hdr: str | None = Form(None), hdr_peak: int | None = Form(None, ge=400, le=4000),
             hdr_paper: int | None = Form(None, ge=80, le=400), hdr_ui: int | None = Form(None, ge=80, le=400),
             hdr_color: int | None = Form(None, ge=0, le=200), hdr_hue: int | None = Form(None, ge=-180, le=180),
             hdr_warmth: int | None = Form(None, ge=-100, le=100),
             hdr_contrast: int | None = Form(None, ge=50, le=150),
             hdr_midtones: int | None = Form(None, ge=50, le=150),
             window_mode: str = Form(None), renderer: str = Form(None), supersample: str = Form(None)):
        previous = settings()
        if shadow_map is None:
            shadow_map = previous["shadow_map"]
        if shadow_map not in SHADOW_MAPS:
            return display.redirect(error="Choose a valid shadow resolution.")
        if hdr is None:
            hdr = previous["hdr"]
        if hdr not in ("on", "off"):
            return display.redirect(error="Choose a valid HDR mode.")
        if fsr_quality is None:
            fsr_quality = previous["fsr_quality"]
        if fsr_sharpness is None:
            fsr_sharpness = previous["fsr_sharpness"]
        if window_mode is None:
            window_mode = previous["window_mode"]
        if renderer is None:
            renderer = previous["renderer"]
        if supersample is None:
            supersample = previous["supersample"]
        if supersample not in SUPERSAMPLE:
            return display.redirect(error="Choose a valid supersampling.")
        if window_mode not in WINDOW_MODES:
            return display.redirect(error="Choose a valid window mode.")
        if renderer not in renderers:
            return display.redirect(error="Choose a valid renderer.")
        path = display.conf_path()
        stage = None
        try:
            with NamedTemporaryFile(dir=path.parent, delete=False) as temp:
                stage = Path(temp.name)
            display.write_settings(fps, resolution, "full", path=stage, textures=textures, idle=idle, heat="off",
                                   shadows=shadows, reflections=reflections, bloom=bloom, upscale=upscale)
            with stage.open("a") as target:
                target.write(f"fsr_quality={fsr_quality}\nfsr_sharpness={fsr_sharpness}\n")
                target.write(f"window_mode={window_mode}\nrenderer={renderer}\n")
                if supersample != "off":
                    target.write(f"supersample={supersample}\n")
                target.write(f"shadow_map={shadow_map}\n")
                for key, level in (("shadow_strength", shadow_strength), ("shadow_detail", shadow_detail)):
                    target.write(f"{key}={level if level is not None else previous[key]}\n")
                target.write(f"hdr={hdr}\n")
                for key, level in (("hdr_peak", hdr_peak), ("hdr_paper", hdr_paper), ("hdr_ui", hdr_ui),
                                   ("hdr_color", hdr_color), ("hdr_hue", hdr_hue), ("hdr_warmth", hdr_warmth),
                                   ("hdr_contrast", hdr_contrast), ("hdr_midtones", hdr_midtones)):
                    target.write(f"{key}={level if level is not None else previous[key]}\n")
            os.replace(stage, path)
        except (ValueError, OSError) as exc:
            return display.redirect(error=str(exc))
        finally:
            if stage is not None:
                stage.unlink(missing_ok=True)
                stage.with_name(stage.name+".tmp").unlink(missing_ok=True)
        if control:
            resize = int(previous["resolution"] != resolution)
            request = ControlRequest(f"{control}/display?resize={resize}", data=b"", headers={"X-Bunker-Token": token})
            try:
                with urlopen(request, timeout=10):
                    pass
            except HTTPError as exc:
                return display.redirect(error=exc.read(512).decode(errors="replace").strip())
            except OSError:
                return display.redirect(error="Display settings saved for the next launch. The player did not respond.")
        if renderer != previous["renderer"]:
            # The renderer is chosen as the player starts; a running game keeps its own.
            return display.redirect(message="Saved. The renderer changes the next time the game starts.")
        if linux and (upscale != previous["upscale"] or (upscale != "off" and
                      (fsr_quality != previous["fsr_quality"] or fsr_sharpness != previous["fsr_sharpness"]))):
            return display.redirect(message="Saved. Restart the game to apply the upscaling settings.")
        return display.redirect(message=bunker_text.t("pods.runtime.saved", next=bunker_text.t("pods.runtime.deploy")))

    display.router = router
