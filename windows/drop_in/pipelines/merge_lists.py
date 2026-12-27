"""Add the pipelines that a playthrough recorded to the kit's list.

usage: merge_lists.py KIT_LIST RECORDED_LIST [RECORDED_LIST ...]

The renderer records every pipeline it creates in `play/_PipelineCache/PPSA07631_01.000.000.kpm`.
A list holds shader hashes and draw settings, no shader code."""
import sys
from pathlib import Path

HEADER = "# kyty pipeline manifest v1"


def read(path):
    lines = Path(path).read_text(encoding="ascii").splitlines()
    if not lines or lines[0] != HEADER:
        raise SystemExit(f"{path} is not a pipeline list this script knows.")
    return [line for line in lines[1:] if line]


def merge(base, recorded):
    """The records of base, then the new ones of recorded. Modules come first, because pipelines refer to them."""
    records = list(base)
    known = set(records)
    modules = {line.split()[1]: line for line in records if line.startswith("M ")}
    for lines in recorded:
        for line in lines:
            if line in known:
                continue
            if line.startswith("M ") and modules.setdefault(line.split()[1], line) != line:
                raise SystemExit(f"Two different modules have the ID {line.split()[1]}.")
            known.add(line)
            records.append(line)
    return sorted(records, key=lambda line: not line.startswith("M "))


if __name__ == "__main__":
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    target = Path(sys.argv[1])
    base = read(target)
    merged = merge(base, [read(path) for path in sys.argv[2:]])
    target.write_bytes("\r\n".join([HEADER, *merged, ""]).encode("ascii"))
    print(f"{target.name}: {len(merged) - len(base)} records added, {len(merged)} in all")
