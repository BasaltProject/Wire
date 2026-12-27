#!/usr/bin/env python3
"""Rebuilds resources/moves.json, the textures that changed folder or name between versions.

usage: extract-texture-moves.py <format>=<client jar or assets folder>...   (oldest first)

Only file names are written. A move is a file that vanished while one with the same bytes, or else the only one
with the same name under the same top folder, appeared. The gui folder is left to the sprite tables.
"""
import collections
import hashlib
import json
import pathlib
import sys
import zipfile

PREFIX = "assets/minecraft/textures/"


# Moved and redrawn at once, so neither the name nor the bytes can tell.
REDRAWN = {
    55: {"entity/pig/pig_saddle": "entity/equipment/pig_saddle/saddle"},
    84: {"entity/sheep/sheep_fur": "entity/sheep/sheep_wool",
         **{f"entity/{a}/{a}": f"entity/{a}/{a}_temperate" for a in ("cow", "pig")},
         **{f"entity/rabbit/{c}": f"entity/rabbit/rabbit_{c}"
            for c in ("black", "brown", "caerbannog", "gold", "salt", "toast", "white", "white_splotched")}},
}


def textures(source):
    path = pathlib.Path(source)
    if path.is_dir():
        root = path / PREFIX if (path / PREFIX).is_dir() else path / "textures"
        files = ((f.relative_to(root).as_posix(), f.read_bytes()) for f in root.rglob("*.png"))
    else:
        archive = zipfile.ZipFile(path)
        files = ((n[len(PREFIX):], archive.read(n)) for n in archive.namelist()
                 if n.startswith(PREFIX) and n.endswith(".png"))
    return {name[:-4]: hashlib.sha256(data).hexdigest() for name, data in files if not name.startswith("gui/")}


def moves(old, new):
    gone = sorted(set(old) - set(new))
    came = set(new) - set(old)
    by_hash = collections.defaultdict(list)
    by_name = collections.defaultdict(list)
    for name in came:
        top = name.split("/")[0]
        by_hash[(top, new[name])].append(name)
        by_name[(top, name.rsplit("/", 1)[-1])].append(name)
    found, taken = {}, set()
    for name in gone:
        top, base = name.split("/")[0], name.rsplit("/", 1)[-1]
        same = [c for c in by_hash[(top, old[name])] if c not in taken]
        named = [c for c in same if c.rsplit("/", 1)[-1] == base] or same
        if len(named) != 1:
            named = [c for c in by_name[(top, base)] if c not in taken]
        if len(named) == 1:
            found[name] = named[0]
            taken.add(named[0])
    return found


versions = [(int(a.split("=", 1)[0]), textures(a.split("=", 1)[1])) for a in sys.argv[1:]]
table = [[format_, moves(old, new)] for (_, old), (format_, new) in zip(versions, versions[1:])]
for format_, row in table:
    for old_name, new_name in REDRAWN.get(format_, {}).items():
        if any(new_name in textures_ for f, textures_ in versions if f == format_):
            row.setdefault(old_name, new_name)
out = pathlib.Path(__file__).resolve().parent.parent / "resources/moves.json"
out.write_text(json.dumps([row for row in table if row[1]], separators=(",", ":")) + "\n", encoding="utf-8")
