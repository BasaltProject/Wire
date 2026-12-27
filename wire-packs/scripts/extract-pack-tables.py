#!/usr/bin/env python3
"""Rebuilds wire-packs/resources from checkouts of the two MIT converters (see wire-packs/NOTICE.md).

usage: extract-pack-tables.py <ResourcePackConverter> <PackConverter>
"""
import json
import pathlib
import sys

rpc = pathlib.Path(sys.argv[1]) / "conversions/Forwards/src/main/resources/forwards"
geyser = pathlib.Path(sys.argv[2]) / "converter/src/main/resources/mappings"
out = pathlib.Path(__file__).resolve().parent.parent / "resources"


def load(path):
    return json.loads(path.read_text(encoding="utf-8"))


def dump(value):
    return json.dumps(value, separators=(",", ":"), ensure_ascii=False)


def save(name, value):
    (out / name).write_text(dump(value) + "\n", encoding="utf-8")


def save_split(stem, value, parts=2):
    """A string literal is only guaranteed 64 KiB, so the long tables come in parts that are merged back."""
    leaves = [(path, leaf) for path, leaf in walk(value, ())]
    size = sum(len(dump(path[-1])) + len(dump(leaf)) + 2 for path, leaf in leaves) // parts + 1
    index, used, part = 1, 0, {}
    for path, leaf in leaves:
        if used >= size and index < parts:
            save(f"{stem}_{index}.json", part)
            index, used, part = index + 1, 0, {}
        node = part
        for key in path[:-1]:
            node = node.setdefault(key, {})
        node[path[-1]] = leaf
        used += len(dump(path[-1])) + len(dump(leaf)) + 2
    save(f"{stem}_{index}.json", part)


def walk(value, path):
    for key, member in value.items():
        if isinstance(member, dict):
            yield from walk(member, path + (key,))
        else:
            yield path + (key,), member


blocks, items, lang = load(rpc / "blocks.json"), load(rpc / "items.json"), load(rpc / "lang.json")
save("renames.json", {"block": blocks, "item": items, "entity": load(rpc / "entities.json")["*"]})
save_split("lang", lang)

slices = {}
gui = []
for atlas in load(rpc / "gui.json"):
    regions = [
        [t["path"], t["box"]["x"], t["box"]["y"], t["box"]["width"], t["box"]["height"], t.get("metadata", ""),
         t.get("remove", False)]
        for t in atlas["textures"]
    ]
    if regions:
        gui.append({"path": atlas["path"], "width": atlas["width"], "height": atlas["height"],
                    "delete": atlas.get("delete", True), "output": atlas.get("name", ""), "regions": regions})
slices["gui"] = gui
for name, file in (("particles", "particles"), ("paintings", "paintings_kristoffer_zetterstrand"),
                   ("mob_effect", "mob_effect"), ("map_icons", "map_icons"), ("moon_phases", "moon_phases")):
    atlas = load(rpc / f"{file}.json")
    slices[name] = {
        "path": atlas["path"], "width": atlas["width"], "height": atlas["height"],
        "delete": atlas.get("delete", True), "output": "",
        "regions": [[t["path"], t["box"]["x"], t["box"]["y"], t["box"]["width"], t["box"]["height"], "", False]
                    for t in atlas["textures"]],
    }
save("slices.json", slices)
save_split("bedrock_textures", load(geyser / "textures.json"))
save("bedrock_sounds.json", load(geyser / "sounds.json"))
