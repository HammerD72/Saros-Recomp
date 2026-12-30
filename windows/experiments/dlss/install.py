"""Put another libScePsml_debug.prx into an extracted kit, or bring the kit's own back.

usage: install.py KIT FILE.prx | original
The kit checks its files against runtime/manifest.json before each start, so the checksum there has to change with the file.
"""
import hashlib
from pathlib import Path
import shutil
import sys

NAME = "libScePsml_debug.prx"
OURS = b"KytyUpscalerReady"  # only the library of this directory has it


def main(kit, source):
    runtime = Path(kit) / "runtime"
    target, kept, manifest = runtime / "libs" / NAME, runtime / "libs" / (NAME + ".original"), runtime / "manifest.json"
    if not target.is_file() or not manifest.is_file():
        raise SystemExit(f"{kit} is not an extracted kit")
    present = target.read_bytes()
    old = hashlib.sha256(present).hexdigest()
    text = manifest.read_bytes().decode("utf-8")
    if text.count(old) != 1:
        raise SystemExit("The manifest does not describe the file that is there. Extract the kit again.")
    if source == "original":
        if OURS not in present:
            raise SystemExit("The kit still has its own file.")
        if not kept.is_file():
            raise SystemExit("The kit's own file was not kept. Extract the kit again.")
        data = kept.read_bytes()
    else:
        data = Path(source).read_bytes()
        if OURS not in data:
            raise SystemExit(f"{source} is not the library of this directory.")
        if OURS not in present:  # also after a newer kit was extracted over this one
            shutil.copyfile(target, kept)
    target.write_bytes(data)
    manifest.write_bytes(text.replace(old, hashlib.sha256(data).hexdigest()).encode("utf-8"))
    print(f"{NAME}: {'the original' if source == 'original' else source}")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    main(*sys.argv[1:])
