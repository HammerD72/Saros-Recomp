"""Translate player choices into settings consumed by the guest, VideoOut and renderer."""
import configparser
import ctypes
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from drop_in import prompt_icons

FILE = "settings.ini"
PAK = "pakchunk0-ps5_7_P.pak"
ENTRY = "Guest/Config/PS5/PS5DeviceProfiles.ini"
SECTION = "[SarosNativeFXAA DeviceProfile]"
ON_OFF = {"default": "Game setting", "off": "Off"}
CARDS = r"SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}"


class Option:
    def __init__(self, section, key, label, choices, apply, default="default"):
        self.section, self.key, self.label, self.choices, self.apply, self.default = section, key, label, choices, apply, default


def cvar(*lines):
    return {"cvar": list(lines)}


# DLSS in place of the game's own upscaler: how much of the screen's width and height the game draws. It stays the same all the
# time, so the picture never gets softer in a heavy scene. The names and sizes are NVIDIA's.
DLSS = {"dlss-quality": 67, "dlss-balanced": 58, "dlss-performance": 50, "dlaa": 100}

OPTIONS = [
    Option("display", "vsync", "Vertical sync", {"off": "Off", "on": "On"},
           {"off": {"env": {"KYTY_PRESENT_MODE": "immediate"}, "video": {"bUseVSync": "False"}},
            "on": {"env": {"KYTY_PRESENT_MODE": "fifo"}, "video": {"bUseVSync": "True"}}}, default="off"),
    Option("display", "frame_limit", "Frame-rate limit",
           {"default": "Preset", **{n: n + " FPS" for n in ("30", "60", "90", "120", "144", "165", "240")}, "0": "Uncapped"},
           {limit: {**cvar("t.MaxFPS=" + limit), "video": {"FrameRateLimit": limit + ".000000"}} for limit in ("30", "60", "90", "120", "144", "165", "240", "0")}),
    Option("display", "refresh_rate", "Exclusive refresh rate",
           {"default": "Display default", **{hz: hz + " Hz" for hz in ("60", "75", "100", "120", "144", "165", "240", "360")}},
           {hz: {"env": {"SAROS_DISPLAY_HZ": hz}} for hz in ("60", "75", "100", "120", "144", "165", "240", "360")}),
    Option("display", "language", "Language",
           {"default": "System default (English)", "auto": "Match Windows locale",
            "1": "English (US)", "18": "English (UK)",
            "2": "French (Français)", "22": "French (Canada)",
            "4": "German (Deutsch)", "5": "Italian (Italiano)",
            "3": "Spanish (Spain)", "20": "Spanish (LatAm)",
            "7": "Portuguese (Portugal)", "17": "Portuguese (Brazil)",
            "16": "Polish (Polski)", "8": "Russian", "0": "Japanese",
            "21": "Arabic", "9": "Korean", "11": "Simplified Chinese",
            "10": "Traditional Chinese", "6": "Dutch", "12": "Finnish",
            "13": "Swedish", "14": "Danish", "15": "Norwegian", "27": "Thai"},
           {code: {"env": {"ANYPS5_LANGUAGE": code}} for code in (
               "auto", "1", "18", "2", "22", "4", "5", "3", "20", "7", "17",
               "16", "8", "0", "21", "9", "11", "10", "6", "12", "13", "14", "15", "27")}),
    Option("graphics", "fov", "Gameplay field of view",
           {"default": "Game camera", **{str(n): str(n) + "°" for n in range(60, 121)}},
           {str(n): {"env": {"SAROS_CAMERA_FOV": str(n)}} for n in range(60, 121)}),
    Option("graphics", "screen_shake", "Camera shake", ON_OFF,
           {"off": {"env": {"SAROS_DISABLE_CAMERA_SHAKE": "1"}}}),
    Option("graphics", "texture_filter", "Texture filtering",
           {"default": "Original", "nearest": "Nearest", "bilinear": "Bilinear", "trilinear": "Trilinear"},
           {n: {"filter": n} for n in ("nearest", "bilinear", "trilinear")}),
    # The performance profiles start four of the game's quality groups at 0 and draw every pixel. The PS5 runs the groups at
    # 3, draws fewer pixels and scales them up with the game's own smoothing (see resolution). The options below come later
    # in this list, so a choice there wins.
    Option("graphics", "detail", "Scene detail", {"ps5": "Like the PS5", "fast": "Fast (no fog or shadows)"},
           {"ps5": {"env": {"KYTY_SMART_TARGET_REFRESH": "4"},  # without it a fifth of the frame rate goes into needless copies
                    "group": {f"sg.{group}Quality": "3" for group in ("Shadow", "GlobalIllumination", "Reflection", "Effects")},
                    # The engine keeps the shadows of a lamp that covers few pixels and leaves out what moves. With fewer lines than
                    # on a PS5 that hits lamps close by: the character's head then casts no shadow, and the hair shines white.
                    **cvar("r.VolumetricFog.GridPixelSize=10", "Hmq.VolFog.DownsampleShift=1", "r.Shadow.Virtual.DistantLightMode=0",
                           "Hmq.Reflections.Trace.Ssr.SampleCount=16", "r.AntiAliasingMethod=4", "r.Nanite.MaxPixelsPerEdge=1")}}, default="ps5"),
    Option("graphics", "anti_aliasing", "Anti-aliasing",
           {"default": "Automatic", "fxaa": "FXAA", "taa": "Temporal (TAA)", "tsr": "Temporal super resolution (TSR)", "off": "Off"},
           {"fxaa": cvar("r.AntiAliasingMethod=1"), "taa": cvar("r.AntiAliasingMethod=2"), "tsr": cvar("r.AntiAliasingMethod=4"),
            "off": cvar("r.AntiAliasingMethod=0")}),
    # The game's upscaler plugin for the PS5 Pro only works together with its temporal smoothing, so this comes after that choice.
    Option("graphics", "upscaling", "Upscaling",
           {"default": "Game's own", "dlss-quality": "NVIDIA DLSS Quality", "dlss-balanced": "NVIDIA DLSS Balanced",
            "dlss-performance": "NVIDIA DLSS Performance", "dlaa": "NVIDIA DLAA (every pixel)"},
           {mode: {"env": {"KYTY_TRINITY": "1", "KYTY_PSSR_UPSCALER": "DLSS"}, **cvar("r.AntiAliasingMethod=4")} for mode in DLSS}),
    Option("graphics", "shadows", "Shadow quality",
           {"default": "Profile default", "0": "Low", "1": "Medium", "2": "High", "3": "Highest"},
           {level: {"group": {"sg.ShadowQuality": level}} for level in "0123"}),
    Option("graphics", "ambient_occlusion", "Ambient occlusion", ON_OFF,
           {"off": cvar("r.AmbientOcclusionLevels=0", "r.Lumen.ScreenProbeGather.ShortRangeAO=0")}),
    Option("graphics", "anisotropic", "Anisotropic filtering",
           {"default": "Game default", "1": "Off", "2": "2x", "4": "4x", "8": "8x", "16": "16x"},
           {level: cvar("r.MaxAnisotropy=" + level) for level in ("1", "2", "4", "8", "16")}),
    Option("graphics", "motion_blur", "Motion blur", ON_OFF, {"off": cvar("r.MotionBlurQuality=0")}),
    Option("graphics", "bloom", "Bloom", ON_OFF, {"off": cvar("r.BloomQuality=0")}),
    Option("graphics", "depth_of_field", "Depth of field", ON_OFF, {"off": cvar("r.DepthOfFieldQuality=0")}),
    Option("graphics", "film_grain", "Film grain", ON_OFF, {"off": cvar("r.FilmGrain=0")}),
    Option("graphics", "chromatic_aberration", "Chromatic aberration", ON_OFF, {"off": cvar("r.SceneColorFringeQuality=0")}),
    Option("graphics", "vignette", "Vignette", ON_OFF, {"off": cvar("r.Tonemapper.Quality=1")}),
    Option("graphics", "lens_flare", "Lens flare", ON_OFF, {"off": cvar("r.LensFlareQuality=0")}),
    Option("input", "mouse_look", "Mouse aiming",
           {"default": "Direct camera input", "stick": "Virtual right stick"}, {"stick": {"aim": "stick"}}),
    Option("input", "prompts", "Button prompts",
           {"default": "Automatic", "keyboard": "Keyboard and mouse", "controller": "Controller"},
           {n: {"prompts": n} for n in ("keyboard", "controller")}),
    Option("input", "mouse_sensitivity", "Mouse sensitivity",
           {"default": "Use input file", "0.5": "0.5x", "0.75": "0.75x", "1": "1x", "1.25": "1.25x", "1.5": "1.5x", "2": "2x", "3": "3x"},
           {value: {"input": {"MouseSensitivity": value}} for value in ("0.5", "0.75", "1", "1.25", "1.5", "2", "3")}),
]


# Where the game's program keeps the cvars that can be changed while it runs: the address of the variable object
# (the pointer at +16 leads to the two stored values, game thread and render thread) or, for "ref", of the bound
# global itself; the type; and the value the performance profile runs with, which "default" writes back.
# These addresses apply to the verified late-frame-pointer conversion of PPSA07631 01.000.000.
GAME_SHA256 = "4db1bb5e39eb6695037ee14a73347ac35ae8a09e3775d028fcaa891b7bff38ce"
LIVE = {
    "r.MotionBlurQuality": (0x920e600, "auto", "i", 4),
    "r.BloomQuality": (0x920e588, "auto", "i", 5),
    "r.DepthOfFieldQuality": (0x920e678, "auto", "i", 2),
    "r.FilmGrain": (0x9393250, "auto", "i", 1),
    "r.SceneColorFringeQuality": (0x920e5a0, "auto", "i", 1),
    "r.Tonemapper.Quality": (0x941efd8, "auto", "i", 5),
    "r.LensFlareQuality": (0x93794c0, "auto", "i", 2),
    "r.AntiAliasingMethod": (0x941ef30, "auto", "i", 1),
    "r.AmbientOcclusionLevels": (0x9305e50, "auto", "i", -1),
    "r.Lumen.ScreenProbeGather.ShortRangeAO": (0x91d6438, "ref", "i", 1),
    "t.MaxFPS": (0x9427cb8, "auto", "f", 120),
}


def live_defaults(game, launch_values):
    """What "default" means for each live cvar in this run: the value the game holds for an option that was at its
    default when the game started, else the value measured with the performance profile."""
    defaults = {name: row[3] for name, row in LIVE.items()}
    for option in OPTIONS:
        if is_live(option) and launch_values.get((option.section, option.key), option.default) == option.default:
            for name in {line.split("=")[0] for part in option.apply.values() for line in part.get("cvar", [])}:
                defaults[name] = game.read(name)[0]
    return defaults


def is_live(option):
    """True when every choice of the option is made of cvars that can be written into the running game, or of lines
    of the input file, which the running game watches."""
    for part in option.apply.values():
        if not part or set(part) - {"cvar", "video", "input"} or any(line.split("=")[0] not in LIVE for line in part.get("cvar", [])):
            return False
    return bool(option.apply)


class Game:
    """The memory of a running game, for reading and writing its cvars."""

    def __init__(self, pid):
        self.kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        self.kernel.OpenProcess.restype = ctypes.c_void_p
        self.handle = ctypes.c_void_p(self.kernel.OpenProcess(0x0038 | 0x1000, False, pid))
        if not self.handle.value:
            raise ctypes.WinError(ctypes.get_last_error())

    def close(self):
        self.kernel.CloseHandle(self.handle)

    def _move(self, function, address, value):
        done = ctypes.c_size_t()
        moved = function(self.handle, ctypes.c_void_p(address), ctypes.byref(value), ctypes.sizeof(value), ctypes.byref(done))
        if not moved or done.value != ctypes.sizeof(value):
            raise ctypes.WinError(ctypes.get_last_error())
        return value

    def _values(self, name):
        address, kind, scalar, _ = LIVE[name]
        ctype = ctypes.c_float if scalar == "f" else ctypes.c_int32
        if kind == "auto":
            address = self._move(self.kernel.ReadProcessMemory, address + 16, ctypes.c_uint64()).value
            if not 0x10000 <= address < 0x7fffffff0000:
                raise ValueError(name + " is not where it is expected in this game")
        return address, (ctype * (2 if kind == "auto" else 1))()

    def read(self, name):
        address, values = self._values(name)
        return list(self._move(self.kernel.ReadProcessMemory, address, values))

    def write(self, name, value):
        address, values = self._values(name)
        before = list(self._move(self.kernel.ReadProcessMemory, address, values))
        if len(set(before)) != 1 or not -16 <= before[0] <= 100000:
            raise ValueError(name + " does not hold a plausible value in this game")
        for i in range(len(values)):
            values[i] = float(value) if isinstance(values[i], float) else int(float(value))
        self._move(self.kernel.WriteProcessMemory, address, values)
        return before[0]


def apply_live(game, before, after, defaults):
    """Write what changed from the values `before` to `after` into the running game.

    defaults: cvar name -> the value read from the game before anything was written, used when a choice goes back to
    "default". Returns (labels applied, labels that wait for the next start).
    """
    applied_now, later = [], []
    for option in OPTIONS:
        key = option.section, option.key
        if before.get(key, option.default) == after.get(key, option.default):
            continue
        if not is_live(option):
            later.append(option.label)
            continue
        wanted = dict(defaults)
        names = {line.split("=")[0] for part in option.apply.values() for line in part.get("cvar", [])}
        for line in option.apply.get(after[key], {}).get("cvar", []):
            name, _, value = line.partition("=")
            wanted[name] = value
        for name in names:
            if name in wanted:
                game.write(name, wanted[name])
        applied_now.append(option.label)
    return applied_now, later


def load(kit):
    """The chosen value of every option; a missing or unknown value reads as the option's default."""
    config = configparser.ConfigParser(interpolation=None)
    config.read(os.environ.get("SAROS_SETTINGS_FILE") or Path(kit) / FILE, encoding="utf-8-sig")
    values = {}
    for option in OPTIONS:
        value = config.get(option.section, option.key, fallback=option.default).strip().lower()
        values[option.section, option.key] = value if value in option.choices else option.default
    return values


def save(kit, values):
    target = Path(os.environ.get("SAROS_SETTINGS_FILE") or Path(kit) / FILE)
    config = configparser.ConfigParser(interpolation=None)
    config.read(target, encoding="utf-8-sig")
    for option in OPTIONS:
        if not config.has_section(option.section):
            config.add_section(option.section)
        config[option.section][option.key] = values.get((option.section, option.key), option.default)
    with tempfile.NamedTemporaryFile(dir=target.parent, mode="w", encoding="utf-8", newline="\n", delete=False) as stream:
        temporary = Path(stream.name)
        config.write(stream)
    try:
        os.replace(temporary, target)
    finally:
        temporary.unlink(missing_ok=True)


def applied(values, kind):
    """Everything the chosen values apply of one kind: a list of cvar lines, else a dict."""
    out = [] if kind == "cvar" else {}
    for option in OPTIONS:
        part = option.apply.get(values.get((option.section, option.key), option.default), {}).get(kind)
        if part:
            out.extend(part) if kind == "cvar" else out.update(part)
    return out


def profile_with(data, lines, texture_groups):
    newline = b"\r\n" if b"\r\n" in data else b"\n"
    start = data.index(SECTION.encode())
    end = data.find(b"\n[", start)
    end = len(data) if end == -1 else end
    # "+" adds a line only if the same one is not there yet, so a choice that repeats an earlier line would be lost. "." always adds it.
    additions = [b".CVars=" + line.encode("ascii") for line in lines]
    return data[:end].rstrip(b"\r\n") + newline + newline.join(additions + texture_groups) + newline + data[end:]


def filter_groups(config, mode):
    filters = {"nearest": (b"point", b"point"), "bilinear": (b"linear", b"point"),
               "trilinear": (b"linear", b"linear")}
    spatial, mip = filters[mode]
    rows = []
    for line in config.splitlines():
        if not re.match(rb"^\+?TextureLODGroups=\(Group=TEXTUREGROUP_(World|Character|Weapon|Vehicle|Terrain|Foliage|Props)", line):
            continue
        row = re.sub(rb"MinMagFilter=\w+", b"MinMagFilter=" + spatial, line)
        row = re.sub(rb"MipFilter=\w+", b"MipFilter=" + mip, row)
        rows.append(b"+" + row.lstrip(b"+"))
    if not rows:
        raise ValueError("No world texture groups in the game's device profile")
    return rows


def high_vblank(limit, size):
    """A faster guest flip clock is needed only when the cap exceeds the preset."""
    if limit == "0":
        return "360"
    preset_hz = 60 if size == (1280, 720) else 120
    return limit if limit != "default" and int(limit) > preset_hz else None


def draws_every_pixel(values):
    if values["graphics", "upscaling"] in DLSS:
        return False
    return values["graphics", "detail"] != "ps5"


def dlss_problem(kit):
    """What keeps DLSS from running here, or None. The game's resolution is fixed with DLSS, so it should not be tried in vain."""
    try:
        library = (Path(kit) / "runtime/libs/libScePsml_debug.prx").read_bytes()
    except OSError:
        library = b""
    if b"KytyUpscalerReady" not in library:
        return "this kit does not have the library for it"
    if not any("RTX" in name for name, _ in cards()):
        return "it needs a GeForce RTX card"
    return None


def dlss_folder(kit, workspace):
    """The folder with NVIDIA's nvngx_dlss.dll, or None. A file that the player has put into the kit's folder "dlss" comes first.
    Otherwise the newest one that the graphics driver keeps for programs that bring none of their own; its name there is not
    the one that programs ask for, so it is copied once. Nothing is downloaded."""
    name = "nvngx_dlss.dll"
    own = Path(kit) / "dlss"
    if (own / name).is_file():
        return own
    target = Path(workspace) / "dlss" / name
    root = Path(os.environ.get("ProgramData", r"C:\ProgramData")) / "NVIDIA/NGX/models/dlss/versions"
    try:
        kept = [(int(model.parent.parent.name), model) for model in root.glob("*/files/*_E658700.bin") if model.parent.parent.name.isdigit()]
        if kept:
            model = max(kept)[1]
            new, old = model.stat(), target.stat() if target.is_file() else None
            if old is None or old.st_size != new.st_size or abs(old.st_mtime - new.st_mtime) > 2:
                target.parent.mkdir(parents=True, exist_ok=True)
                with tempfile.NamedTemporaryFile(dir=target.parent, delete=False) as stream:
                    temporary = Path(stream.name)
                try:
                    shutil.copy2(model, temporary)
                    os.replace(temporary, target)
                finally:
                    temporary.unlink(missing_ok=True)
    except OSError as error:  # a full disk, or the driver is just writing a newer one: the copy of the last time still does
        print(f"NVIDIA's DLSS file could not be copied: {error}", flush=True)
    return target.parent if target.is_file() else None


def with_defaults(values):
    """The preset runs at up to 120 FPS. The PS5 look costs more, so its preset is a steady 60."""
    if values["graphics", "detail"] == "ps5" and values["display", "frame_limit"] == "default":
        values["display", "frame_limit"] = "60"
    return values


def cards():
    """The name of every graphics card that Windows lists, and its memory in bytes (0 where Windows does not tell)."""
    found = []
    try:
        import winreg
        root = winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, CARDS)
    except (ImportError, OSError):
        return found
    with root:
        for index in range(winreg.QueryInfoKey(root)[0]):
            try:
                with winreg.OpenKey(root, winreg.EnumKey(root, index)) as card:
                    name = str(winreg.QueryValueEx(card, "DriverDesc")[0])
                    try:
                        size = winreg.QueryValueEx(card, "HardwareInformation.qwMemorySize")[0]
                    except OSError:
                        size = 0
            except OSError:
                continue
            found.append((name, size if isinstance(size, int) else int.from_bytes(size, "little")))
    return found


def card_memory():
    """Bytes of memory on the largest graphics card, or 0 where Windows does not tell."""
    return max((size for _, size in cards()), default=0)


def most_percent(size, memory):
    """The game makes all its pictures as large as the highest resolution it may choose, also when it draws less. When they do
    not fit, the frame rate falls to a tenth and stays low for a while. Measured: with 12 GB there is room for 75 percent of
    3440 x 1440. About 4 GB go to other things."""
    if not memory:
        return 100
    room = 2.8e6 * max(memory / 2 ** 30 - 4, 1) / 8
    return max(50, min(100, round(100 * (room / (size[0] * size[1])) ** 0.5)))


def resolution(values, size=(1920, 1080), memory=0):
    """How much of the screen's resolution the game draws. With the PS5 look the game decides that itself, between half (its own
    lower limit) and what the card has memory for, to hold the chosen frame rate. It aims for a tenth less time than a frame may take, because
    a cap and a target at the same rate leave nothing for the frames that take a little longer. Every change makes one frame
    longer, so it may raise the resolution once a second at most, and only by 5 percent or more. It still goes down at once."""
    fixed = DLSS.get(values["graphics", "upscaling"])
    if fixed:
        return ["r.DynamicRes.OperationMode=0", f"r.DynamicRes.MinScreenPercentage={fixed}",
                f"r.DynamicRes.MaxScreenPercentage={fixed}", f"r.ScreenPercentage={fixed}"]
    if draws_every_pixel(values):
        return ["r.DynamicRes.MinScreenPercentage=100", "r.DynamicRes.MaxScreenPercentage=100", "r.ScreenPercentage=100"]
    limit = values["display", "frame_limit"]
    rate = int(limit) if limit.isdigit() and int(limit) else 60
    most = most_percent(size, memory)
    return ["r.DynamicRes.OperationMode=2", "r.DynamicRes.MinScreenPercentage=50",
            f"r.DynamicRes.MaxScreenPercentage={most}",
            f"r.ScreenPercentage={min(75, most)}", f"r.DynamicRes.FrameTimeBudget={900 / rate:.2f}",
            "r.DynamicRes.MinResolutionChangePeriod=60", "r.DynamicRes.ChangePercentageThreshold=5"]


def build_pak(repak, original, profile_pak, destination, values, controls, keyboard, size):
    """Pack only locally derived overrides; keep the original game archive read-only."""
    def get(pak, entry):
        return subprocess.check_output([repak, "get", pak, entry])
    mode = values["graphics", "texture_filter"]
    groups = filter_groups(get(original, "Guest/Config/DefaultDeviceProfiles.ini"), mode) if mode != "default" else []
    lines = applied(values, "cvar")
    lines += ["r.SetRes=%dx%df" % size, *resolution(values, size, card_memory()), "r.FidelityFX.FI.Enabled=0"]
    if high_vblank(values["display", "frame_limit"], size):
        lines += ["rhi.EnableConsole120Fps=1", "rhi.SyncInterval=0"]
    entries = {ENTRY: profile_with(get(profile_pak, ENTRY), lines, groups)}
    prompts = values["input", "prompts"]
    if prompts == "keyboard":
        bindings = controls.read_text(encoding="utf-8-sig")
        entries[prompt_icons.ENTRY] = prompt_icons.remap(get(original, prompt_icons.ENTRY), prompt_icons.bindings(bindings))
        label = prompt_icons.move_keys(bindings)
        listing = subprocess.check_output([repak, "list", original], text=True).splitlines()
        for entry in listing:
            if entry.startswith("Guest/Content/Localization/Game/") and entry.endswith("/Game.locres"):
                data = get(original, entry)
                updated = prompt_icons.movement_tutorial(data, label)
                if updated != data:
                    entries[entry] = updated
    if destination.exists():
        try:
            listing = subprocess.check_output([repak, "list", destination], text=True).splitlines()
            if set(listing) == entries.keys() and all(get(destination, key) == data for key, data in entries.items()):
                return
        except subprocess.CalledProcessError:
            pass  # Replace a damaged generated archive with a freshly packed copy.
    with tempfile.TemporaryDirectory(dir=destination.parent) as folder:
        root = Path(folder) / "src"
        for key, data in entries.items():
            path = root / key
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        pak = Path(folder) / "settings.pak"
        subprocess.run([repak, "pack", "--version", "V11", "--mount-point", "../../../", "--path-hash-seed", "0",
                        root, pak], check=True, stdout=subprocess.DEVNULL)
        os.replace(pak, destination)


def write_input(path, values):
    """Set the lines of the input file that settings own, keeping everything else the player wrote there."""
    wanted = applied(values, "input")
    path = Path(path)
    if not wanted or not path.is_file():
        return
    raw = path.read_bytes()
    text = raw.decode("utf-8-sig")
    newline = "\r\n" if "\r\n" in text else "\n"
    for key, value in wanted.items():
        line = f"{key} = {value}"
        text, count = re.subn(rf"(?im)^[ \t]*{re.escape(key)}[ \t]*=[^\r\n]*", line, text)
        if not count:
            text = text.rstrip("\r\n") + newline + line + newline
    content = text.encode("utf-8-sig" if raw.startswith(b"\xef\xbb\xbf") else "utf-8")
    if content != raw:
        atomic_input(path, content)


def atomic_input(path, content):
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as stream:
        temporary = Path(stream.name)
        stream.write(content)
    try:
        os.replace(temporary, path)
    finally:
        temporary.unlink(missing_ok=True)
