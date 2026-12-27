"""Build the listed shaders before the game starts, so that the game does not have to wait for them.

The renderer does the work in a process of its own, without a window: this file started as a program (see main).
play.py calls prepare(), which starts that process, shows how far it is and remembers what was prepared. It is needed
once, and again after a new renderer, shader list or graphics driver. The game also runs without it, with more stutter,
so a failure is only reported.

usage as a program: prepare_shaders.py PLAY_FOLDER, in the environment of the game
"""
import contextlib
import ctypes
import hashlib
import json
import os
from pathlib import Path
import queue
import subprocess
import sys
import threading
import time

MARK = "@@prepare "
DONE, STOPPED = 0, 1
RESULTS = {DONE: "done", STOPPED: "stopped", 2: "nothing to do", 3: "no suitable graphics card", 4: "failed"}
QUIET_LIMIT = 300  # seconds without any progress: the driver hangs on a shader
SAVE_LIMIT = 60  # seconds for saving what is ready


class Progress(ctypes.Structure):
    _fields_ = [("size", ctypes.c_uint32), ("shaders", ctypes.c_uint32), ("shaders_done", ctypes.c_uint32),
                ("shaders_without_code", ctypes.c_uint32), ("pipelines", ctypes.c_uint32),
                ("pipelines_done", ctypes.c_uint32), ("failed", ctypes.c_uint32), ("video_memory_mib", ctypes.c_uint32),
                ("seconds", ctypes.c_double)]


def main(play):
    """The process that does the work. It tells its starter how far it is in lines that begin with MARK.

    It stops when the starter closes the other end of its input, or is gone."""
    stop = threading.Event()

    def wait_for_stop():
        while os.read(0, 1):
            pass
        stop.set()

    threading.Thread(target=wait_for_stop, daemon=True).start()
    callback_type = ctypes.CFUNCTYPE(ctypes.c_bool, ctypes.POINTER(Progress), ctypes.c_void_p)

    @callback_type
    def tell(progress, _context):
        p = progress.contents
        line = MARK + json.dumps({name: getattr(p, name) for name, _ in Progress._fields_ if name != "size"}) + "\n"
        try:
            os.write(1, line.encode("ascii"))
        except OSError:
            return False  # nobody listens any more
        return not stop.is_set()

    work = ctypes.CDLL(str(play / "libs" / "kyty_gpu.prx")).KytyPrepareShaders
    work.argtypes = [ctypes.c_wchar_p, callback_type, ctypes.c_void_p]
    work.restype = ctypes.c_int
    os.chdir(play)
    status = work(str(play / "app0" / "sce_sys" / "param.json"), tell, None)
    if status == STOPPED:
        # The driver may still work on some shaders, for many seconds. Everything that is ready has been saved.
        ctypes.windll.kernel32.TerminateProcess(ctypes.c_void_p(-1), STOPPED)
    return status


def drivers():
    """The graphics drivers of this PC: a new one has to build all shaders again."""
    import winreg
    found = []
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,
                            r"SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}") as adapters:
            for index in range(64):
                try:
                    with winreg.OpenKey(adapters, f"{index:04}") as adapter:
                        found.append([str(winreg.QueryValueEx(adapter, name)[0]) for name in ("DriverDesc", "DriverVersion")])
                except OSError:
                    continue
    except OSError:
        pass
    return sorted(found)


def inputs(renderer, environment, lists):
    digest = hashlib.sha256(hashlib.sha256(renderer).digest())
    for path in lists:
        digest.update(path.read_bytes() if path.is_file() else b"-")
    settings = sorted((name, value) for name, value in environment.items() if name.upper().startswith("KYTY_"))
    digest.update(json.dumps([settings, drivers()]).encode())
    return digest.hexdigest()


def read_state(path):
    try:
        state = json.loads(path.read_text(encoding="utf-8"))
        return state if isinstance(state, dict) else {}
    except (OSError, ValueError):
        return {}


def text_of(p, rate):
    total = p["shaders"] + p["pipelines"]
    done = p["shaders_done"] + p["pipelines_done"]
    text = f"Preparing shaders: {done:,} of {total:,}"
    if rate and done < total:
        left = (total - done) / rate
        text += f", about {left / 60:.0f} min left" if left >= 90 else f", about {max(left, 1):.0f} s left"
    return text, done / total if total else 1.0


def space_pressed():
    """The player wants to play now."""
    import msvcrt
    pressed = False
    while msvcrt.kbhit():
        pressed = msvcrt.getwch() == " " or pressed
    return pressed


def available(play):
    """True if the renderer of this installation can prepare shaders. An older one cannot."""
    try:
        return b"KytyPrepareShaders" in (Path(play) / "libs" / "kyty_gpu.prx").read_bytes()
    except OSError:
        return False


def prepare(play, environment, title, log_path, show=None, skip=None):
    """Build the shaders of the lists if that has not been done yet. True if everything is ready.

    show(text, share) tells the player how far it is. When skip() is true the game starts at once: what is ready by then
    is kept, and the next start goes on from there."""
    play = Path(play)
    cache = play / "_PipelineCache"
    lists = [play / "assets" / "pipelines" / (title + ".kpm"), cache / (title + ".shared.kpm")]
    if environment.get("KYTY_PIPELINE_MANIFEST") != "1" or not any(path.is_file() for path in lists):
        return False
    if not available(play):
        return False
    renderer = (play / "libs" / "kyty_gpu.prx").read_bytes()
    state_path = cache / (title + ".prepared")
    key = inputs(renderer, environment, lists)
    state = read_state(state_path)
    if state.get("key") != key:
        state = {"key": key, "tries": 0, "done": False}
    if state["done"] and (cache / (title.split("_")[0] + ".bin")).is_file():
        return True
    if state["tries"] >= 2:
        return False  # it failed twice with the same files: the game builds its shaders itself, as before
    cache.mkdir(parents=True, exist_ok=True)
    state["tries"] += 1
    state_path.write_text(json.dumps(state), encoding="utf-8")
    show = show or (lambda text, share: print(text, flush=True))
    if skip:
        skip()  # a key pressed before this does not count
    show("Preparing shaders. This is needed once, and again after a new graphics driver or a new version."
         + (" Press Space to play now; the rest is then built while you play." if skip else ""), 0.0)
    begin = shown = heard = time.monotonic()
    first = last = None
    share = 0.0
    skipped = False
    with Path(log_path).open("w", encoding="utf-8", errors="replace") as log:
        process = subprocess.Popen([sys.executable, "-I", "-B", __file__, str(play)], cwd=play, env=environment,
                                   stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding="utf-8",
                                   errors="replace", creationflags=getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0))
        lines = queue.Queue()

        def listen():
            for line in process.stdout:
                lines.put(line)
            lines.put(None)

        listener = threading.Thread(target=listen, daemon=True)  # so that Space works while the driver says nothing
        listener.start()
        try:
            while True:
                now = time.monotonic()
                if skip and skip():
                    skipped = True
                    show("Saving the shaders that are ready.", share)
                    break
                if now - heard > QUIET_LIMIT:
                    print("The graphics driver does not finish one of the shaders.", flush=True)
                    break
                try:
                    line = lines.get(timeout=0.2)
                except queue.Empty:
                    continue
                if line is None:
                    break
                own, mark, rest = line.partition(MARK)  # the renderer's own output can end in the middle of a line
                log.write(own)
                log.flush()
                if not mark:
                    continue
                try:
                    p = json.loads(rest)
                except ValueError:
                    continue
                done = p["shaders_done"] + p["pipelines_done"]
                if last is None or done != last["shaders_done"] + last["pipelines_done"]:
                    heard = now
                last = p
                if first is None and done:
                    first = (now, done)
                text, share = text_of(p, (done - first[1]) / (now - first[0]) if first and now - first[0] >= 5 else 0)
                if now - shown >= 5 and done:
                    shown = now
                    show(text, share)
        finally:
            with contextlib.suppress(OSError):
                process.stdin.close()  # this stops it, if it has not ended by itself
            try:
                process.wait(SAVE_LIMIT)
            except subprocess.TimeoutExpired:
                process.kill()
            status = process.wait()
            listener.join(1)
            if not listener.is_alive():
                process.stdout.close()
            with contextlib.suppress(queue.Empty):
                while (line := lines.get_nowait()) is not None:
                    log.write(line.partition(MARK)[0])
            log.write(f"ended with {status} after {time.monotonic() - begin:.1f} s, {json.dumps(last)}\n")
    state["done"] = status == DONE
    if status == DONE or skipped:
        state["tries"] = 0
    state["result"] = {"status": status, "seconds": round(time.monotonic() - begin, 1), "last": last}
    state_path.write_text(json.dumps(state), encoding="utf-8")
    if status == DONE:
        show(f"All shaders are ready ({time.monotonic() - begin:.0f} s).", 1.0)
    elif skipped:
        print("The game starts now. The next start prepares the rest.", flush=True)
    else:
        what = RESULTS.get(status, f"code 0x{status & 0xffffffff:08x}")
        print(f"The shaders could not all be prepared ({what}). The game builds the rest while it runs. See {log_path}", flush=True)
    return status == DONE


if __name__ == "__main__":
    raise SystemExit(main(Path(sys.argv[1]).resolve()))
