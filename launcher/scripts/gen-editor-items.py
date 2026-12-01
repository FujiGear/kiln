#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Regenerates the save editor's item table (launcher/src/editor/data/items.json) from a game client's own data, and adds
the game's items and recipes to its knowledge map (data/conhecimento.json).

    python3 -I launcher/scripts/gen-editor-items.py <client folder> \\
        --base launcher/src/editor/data/items.json > items.json.new && mv items.json.new launcher/src/editor/data/items.json
    python3 -I launcher/scripts/gen-editor-items.py <client folder> \\
        --knowledge launcher/src/editor/data/conhecimento.json > k.json.new && mv k.json.new launcher/src/editor/data/conhecimento.json

<client folder>: an Enshrouded client's folder, read only (enshrouded.kfc, enshrouded.kfc_resources, its enshrouded_NNN.dat
content files for the texts, enshrouded.exe read as data through tools/kfc). The vendored Enshrouded Save Editor (MIT,
launcher/src/editor/UPSTREAM.md) made the table from the same data; this writes it in its format: one entry per
keen::ItemInfo by item number, {"debug", "pt" (Brazilian Portuguese), "en" (English; null without a text), "category",
"slot" (the equipment slot), "rarity", "maxStack", "minLevel", "maxLevel", "class", "blueprint" (ItemFlag IsBlueprint)}.
--base: the table's entries keep their order, an item this build no longer has keeps its entry (an older build's save may
hold it), new items follow by item number. The editor opens a save holding an item it has no entry for read-only, so the
table must know every item of the game build players run (since 0.2.0-dev.32.7: Enshrouded Patch #2).
--knowledge: the knowledge map (the Knowledge tab's names, by knowledge id) gets an entry for each item ({"t": "i", "i": item,
"c": its category}) and recipe ({"t": "r", "i": its first output item, "c": that item's category}; {"t": "r", "n": its debug
name} without an output) it lacks, the rules its upstream entries follow; its other entries (named world and player
knowledge) stay as they are. Ordered by knowledge id.
"""
import argparse
import json
import re
import struct
import sys
from pathlib import Path

NULL_GUID = "00000000-0000-0000-0000-000000000000"
TAG_RX = re.compile(r"<[^<>]*>")


def clean(text):
    return " ".join(TAG_RX.sub("", text or "").split())


def scalar(v):
    for _ in range(4):
        if isinstance(v, int) and not isinstance(v, bool):
            return v
        if isinstance(v, dict) and len(v) == 1:
            v = next(iter(v.values()))
            continue
        return None
    return None


def game_items(game):
    sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "kfc"))
    from kfc.archive import ContentHash, Kfc
    from kfc.blob import Decoder
    from kfc.refl import TypeDb
    from kfc.util import fnv1a32, guid_bytes
    game = Path(game)
    if not (game / "enshrouded.exe").exists():
        raise SystemExit(f"gen-editor-items: no enshrouded.exe in {game} (a client folder: the texts are client data)")
    types, kfc = TypeDb.from_exe(game / "enshrouded.exe"), Kfc(game)
    dec = Decoder(types, max_array=1 << 24)
    coll = dec.decode("keen::LocaTagCollectionResource", kfc.read(kfc.resources_of_type(fnv1a32(b"keen::LocaTagCollectionResource"))[0]))
    tables = {}
    for lang in coll["languages"]:
        if lang["language"] not in ("En_Us", "Pt_Br"):
            continue
        h = lang["data"]["hash"]
        blob = kfc.read_content(ContentHash(h["size"], h["hash0"], h["hash1"], h["hash2"]))
        base, count = struct.unpack_from("<iI", blob, 0)
        t = {}
        for i in range(count):
            o = base + 24 * i
            rel, n = struct.unpack_from("<iI", blob, o + 4)
            t[struct.unpack_from("<I", blob, o)[0]] = blob[o + 4 + rel:o + 4 + rel + n].decode("utf-8", "replace") if n else ""
        tables[lang["language"]] = t
    if set(tables) != {"En_Us", "Pt_Br"}:
        raise SystemExit("gen-editor-items: the game data lacks the En_Us or Pt_Br texts")

    def text(lang, tag):
        if not isinstance(tag, str) or tag == NULL_GUID:
            return None
        return clean(tables[lang].get(fnv1a32(guid_bytes(tag)), "")) or None

    th = fnv1a32(b"keen::ItemInfo")
    out = {}
    for key in kfc.resources_of_type(th):
        if key[2] != 0:
            continue
        v = dec.decode(th, kfc.read(key))
        levels = v.get("itemLevelRange") or {}
        out[str(scalar(v.get("itemId")))] = {
            "debug": v.get("debugName") or "", "pt": text("Pt_Br", v.get("name")), "en": text("En_Us", v.get("name")),
            "category": v.get("category"), "slot": (v.get("equipment") or {}).get("slot"), "rarity": v.get("rarity"),
            "maxStack": v.get("maxStackSize"), "minLevel": levels.get("minLevel"), "maxLevel": levels.get("maxLevel"),
            "class": v.get("itemClassAlignment"), "blueprint": "IsBlueprint" in (v.get("flags") or []),
        }
    recipes = []
    for r in dec.decode("keen::RecipeRegistryResource", kfc.read(kfc.resources_of_type(fnv1a32(b"keen::RecipeRegistryResource"))[0]))["recipes"]:
        outputs = [scalar(o.get("item")) for o in r.get("output") or []]
        recipes.append((scalar(r.get("recipeId")), r.get("debugName") or "", outputs[0] if outputs else None))
    return out, recipes, kfc.summary().get("version", "").split("|")[0]


def knowledge(game, recipes, base):
    """The knowledge map with the game's items and recipes it lacks added (see the module doc)."""
    added = 0
    for item, e in game.items():
        if item not in base:
            base[item] = {"t": "i", "i": int(item), "c": e["category"]}
            added += 1
    for rid, debug, output in recipes:
        key = str(rid)
        if key in base:
            continue
        base[key] = {"t": "r", "i": output, "c": game[str(output)]["category"]} if output is not None and str(output) in game \
            else {"t": "r", "n": debug}
        added += 1
    return {k: base[k] for k in sorted(base, key=int)}, added


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("game")
    ap.add_argument("--base", help="the table to update (its order and the entries of items this build lacks are kept)")
    ap.add_argument("--knowledge", help="instead: the knowledge map to add the game's items and recipes to")
    a = ap.parse_args()
    game, recipes, build = game_items(a.game)
    if a.knowledge:
        table, added = knowledge(game, recipes, json.loads(Path(a.knowledge).read_text(encoding="utf-8")))
        sys.stdout.write(json.dumps(table, ensure_ascii=False, separators=(",", ":")))
        print(f"gen-editor-items: knowledge map {len(table)} entries ({added} added), game data {build}", file=sys.stderr)
        return
    table = json.loads(Path(a.base).read_text(encoding="utf-8")) if a.base else {}
    kept = sum(1 for k in table if k not in game)
    for k in list(table):
        if k in game:
            table[k] = game[k]
    added = sorted((k for k in game if k not in table), key=int)
    for k in added:
        table[k] = game[k]
    sys.stdout.write(json.dumps(table, ensure_ascii=False))
    print(f"gen-editor-items: {len(table)} items ({len(added)} new, {kept} kept from --base), game data {build}", file=sys.stderr)


if __name__ == "__main__":
    main()
