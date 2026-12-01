#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The visual gate's score (tools/ui-preview/README.md "Plates"): compares the preview's plate renders with the approved
design's plates, region by region (plates.json), and writes a report with an image diff next to each render.

Two scores per region (plates.json says which rectangles, and the limits):
- colour: the mean colour difference, CIE76 delta E in CIE Lab, after a small Gaussian blur of both pictures (text
  anti-aliasing and a pixel or two of placement do not count; a missing panel, wrong colours, missing text or art do).
  Rough reading: < 3 the same to the eye, 3-6 close (the plate shifted 3 px scores 2, 15 % darker scores 4), 6-10 clearly
  different (another page of the same design scores 10), > 10 a different picture (today's menu scores 10-16);
- structure: how far the edges differ (text, rules, frames, art: the gradient of the lightness after a wider blur),
  0 the same, 1 unrelated (the plate shifted 3 px scores 0.25-0.4, another selection in the same layout 0.3, today's
  menu 0.8-0.95);
- coverage: the share of the plate's edges (same gradient) the render has in the same place, 0..1. Structure is
  symmetric and forgives a region that lost much of its drawing (half the text gone scores 0.1-0.45); coverage does not
  (the plate shifted 3 px keeps 0.8-0.9, softer anti-aliasing 0.93, the text gone with the frames kept 0.25-0.65).
A region is judged against its limits only when its scene drew it with existing code; a region the scene marked "not
implemented" is reported with its scores as a baseline and never fails, but the report says how many regions were not
gated, and --require OWNER makes a region of that owner that is not implemented a failure (on the plates being run; a
plate without a region of that owner requires nothing of it; an owner no region of plates.json has fails). A region plates.json marks
"accept": "<reason>" (a known, decided difference from the plate) is reported as ACCEPTED with its scores and the reason:
never a pass, never a failure, counted on its own in the result line; --require counts it as implemented.
"accept_placeholders": "<reason>" does the same only in a run with the placeholders (no game data): a difference the
stand-in font or art makes, judged normally with the game's data.

  compare.py --plates plates.json --renders DIR [--only ID] [--report-only] [--plates-dir DIR] [--run-id ID]
             [--require OWNER ...]
  compare.py --plates plates.json --sizes [--only ID]     the plate sizes to render (preview.sh)

Writes DIR/report.md, DIR/report.json, and per plate DIR/<id>.diff.png (the difference as a heat map over the render, the
regions outlined with their scores) and DIR/<id>.side.png (plate | render | difference). Exit 1 when an implemented
region is over its limits, a plate's scene failed or did not render (no picture, no status, a picture of another size,
or with --run-id one another run left), its plate is missing, or a required region is not implemented (unless
--report-only); exit 2 when plates.json is not valid. Needs numpy and Pillow.
"""
import argparse
import json
import math
import os
import re
import sys

try:
    import numpy as np
    from PIL import Image, ImageDraw, ImageFilter, ImageFont
except ImportError as e:  # pragma: no cover
    sys.exit(f"compare.py needs numpy and Pillow ({e}); e.g. pip install --user numpy pillow")


SAFE_NAME = re.compile(r"[A-Za-z0-9][A-Za-z0-9._-]*\Z")
# the states a scene's status.json may have; anything else (no picture, no status, another run's, wrong size) fails
DRAWN = ("implemented", "partial", "not implemented")


def selected(plate, only):
    return not only or plate["id"] == only or plate["id"].startswith(only + "-") or plate["scene"] == only


def validate(cfg):
    """plates.json's errors: ids and files are plain names (they name files and the scene's work folder, which the
    preview deletes and rewrites), sizes and rectangles inside the plate, region names unique, limits numbers."""
    errors, ids = [], set()
    for key in ("limit", "structure_limit", "coverage_min", "placeholder_factor", "placeholder_structure",
                "placeholder_coverage", "blur", "structure_blur"):
        if key in cfg and not (isinstance(cfg[key], (int, float)) and math.isfinite(cfg[key]) and cfg[key] >= 0):
            errors.append(f"{key}: {cfg[key]!r} is not a number >= 0")
    for p in cfg.get("plates", []):
        pid = p.get("id")
        if not isinstance(pid, str) or not SAFE_NAME.match(pid) or ".." in pid:
            errors.append(f"plate id {pid!r}: letters, digits, '.', '_' and '-' only")
            continue
        if pid in ids:
            errors.append(f"{pid}: two plates with this id")
        ids.add(pid)
        f = p.get("file")
        if not isinstance(f, str) or not SAFE_NAME.match(f) or ".." in f:
            errors.append(f"{pid}: file {f!r} is not a plain file name")
        if p.get("input", "keyboard") not in ("keyboard", "xbox", "playstation", "switch"):
            errors.append(f"{pid}: input {p.get('input')!r} is none of keyboard, xbox, playstation, switch")
        size = p.get("size")
        if not (isinstance(size, list) and len(size) == 2 and all(isinstance(v, int) and v > 0 for v in size)):
            errors.append(f"{pid}: size {size!r} is not [width, height]")
            continue
        names = set()
        for reg in p.get("regions", []):
            name, rect = reg.get("name"), reg.get("rect")
            if not isinstance(name, str) or not name or name in names:
                errors.append(f"{pid}: region name {name!r} missing or used twice")
            names.add(name)
            if not (isinstance(rect, list) and len(rect) == 4 and all(isinstance(v, (int, float)) for v in rect)
                    and 0 <= rect[0] < rect[2] <= size[0] and 0 <= rect[1] < rect[3] <= size[1]):
                errors.append(f"{pid}:{name}: rect {rect!r} is not [x0, y0, x1, y1] inside the plate's {size[0]}x{size[1]}")
            for key in ("limit", "structure_limit", "coverage_min"):
                if key in reg and not (isinstance(reg[key], (int, float)) and math.isfinite(reg[key]) and reg[key] >= 0):
                    errors.append(f"{pid}:{name}: {key} {reg[key]!r} is not a number >= 0")
            for key in ("accept", "accept_placeholders"):
                if key in reg and not (isinstance(reg[key], str) and reg[key].strip()):
                    errors.append(f"{pid}:{name}: {key} {reg[key]!r} is not a reason (a non-empty text)")
        if not names:
            errors.append(f"{pid}: no regions")
    if not ids:
        errors.append("no plates")
    return errors


def srgb_to_lab(rgb):
    """rgb: float array (..., 3) in 0..1, sRGB. Returns Lab (D65)."""
    c = np.where(rgb <= 0.04045, rgb / 12.92, ((rgb + 0.055) / 1.055) ** 2.4)
    m = np.array([[0.4124564, 0.3575761, 0.1804375], [0.2126729, 0.7151522, 0.0721750], [0.0193339, 0.1191920, 0.9503041]])
    xyz = c @ m.T / np.array([0.95047, 1.0, 1.08883])
    f = np.where(xyz > 216 / 24389, np.cbrt(xyz), (24389 / 27 * xyz + 16) / 116)
    return np.stack([116 * f[..., 1] - 16, 500 * (f[..., 0] - f[..., 1]), 200 * (f[..., 1] - f[..., 2])], axis=-1)


def image_size(path):
    with Image.open(path) as im:
        return im.size


def load(path, size, blur, structure_blur):
    """The picture (0..1 RGB), its Lab after `blur`, and its lightness gradient magnitude after `structure_blur`. The
    picture must be `size` (the regions are in its pixels; a picture of another size is never resized to fit)."""
    im = Image.open(path).convert("RGB")
    if im.size != tuple(size):
        raise ValueError(f"{path} is {im.size[0]}x{im.size[1]}, not {size[0]}x{size[1]}")
    raw = np.asarray(im, dtype=np.float32) / 255.0
    lab = srgb_to_lab(np.asarray(im.filter(ImageFilter.GaussianBlur(blur)), dtype=np.float32) / 255.0)
    light = srgb_to_lab(np.asarray(im.filter(ImageFilter.GaussianBlur(structure_blur)), dtype=np.float32) / 255.0)[..., 0]
    gy, gx = np.gradient(light)
    return raw, lab, np.hypot(gx, gy)


def detail(lum):
    """Mean gradient magnitude of a luminance patch: how much edge (text, art, rules) there is."""
    if lum.shape[0] < 2 or lum.shape[1] < 2:
        return 0.0
    return float(np.abs(np.diff(lum, axis=0)).mean() + np.abs(np.diff(lum, axis=1)).mean())


def describe(d_l, d_a, d_b, detail_ratio):
    """A short reading of how the render differs from the plate in a region."""
    words = []
    if abs(d_l) >= 3:
        words.append(f"{'lighter' if d_l > 0 else 'darker'} by {abs(d_l):.0f} L")
    if abs(d_b) >= 3:
        words.append("yellower" if d_b > 0 else "bluer")
    if abs(d_a) >= 3:
        words.append("redder" if d_a > 0 else "greener")
    if detail_ratio < 0.6:
        words.append(f"much less detail ({detail_ratio:.1f}x the plate's: missing text, art or rules?)")
    elif detail_ratio > 1.6:
        words.append(f"much more detail ({detail_ratio:.1f}x the plate's: extra or busier drawing)")
    return ", ".join(words) if words else "close in colour and detail"


def heat(de):
    """delta E -> RGB heat (0 black, 16 red, 30 yellow, 40+ white)."""
    t = np.clip(de / 40.0, 0, 1)[..., None]
    r = np.clip(t * 2.5, 0, 1)
    g = np.clip(t * 2.5 - 1.1, 0, 1)
    b = np.clip(t * 3 - 2.4, 0, 1)
    return np.concatenate([r, g, b], axis=-1)


def font(size):
    for p in ("/usr/share/fonts/TTF/DejaVuSans.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
              "/usr/share/fonts/noto/NotoSans-Regular.ttf"):
        if os.path.exists(p):
            return ImageFont.truetype(p, size)
    return ImageFont.load_default()


def compare_plate(cfg, plate, renders, plates_dir, out, run_id=None):
    pid = plate["id"]
    size = plate["size"]
    ppu = min(size[0] / 1920, size[1] / 1080) if plate.get("ui_scale") is None else plate["ui_scale"]
    blur = cfg.get("blur", 2.0) * ppu
    sblur = cfg.get("structure_blur", 3.0) * ppu
    status_path = os.path.join(renders, pid + ".status.json")
    render_path = os.path.join(renders, pid + ".png")
    plate_path = os.path.join(plates_dir, plate["file"])
    res = {"id": pid, "what": plate.get("what", ""), "regions": [], "state": "not rendered", "source": "none"}
    if not os.path.exists(plate_path):
        res["state"] = "no plate"
        res["error"] = f"the plate {plate_path} is not here (set KILN_UI_PLATES or --plates-dir)"
        return res
    if image_size(plate_path) != tuple(size):
        res["state"] = "no plate"
        res["error"] = f"the plate {plate_path} is {'x'.join(map(str, image_size(plate_path)))}, plates.json says {size[0]}x{size[1]}"
        return res
    if not os.path.exists(render_path):
        res["error"] = f"{render_path} was not rendered"
        return res
    try:
        with open(status_path) as f:
            status = json.load(f)
    except (OSError, ValueError) as e:
        res["state"] = "no status"
        res["error"] = f"{status_path} is missing or unreadable ({e}): the scene did not finish"
        return res
    if not isinstance(status, dict):
        status = {}
    res["state"] = str(status.get("state", "unknown"))
    theme = status.get("theme") if isinstance(status.get("theme"), dict) else {}
    res["source"] = str(theme.get("source", "none"))
    res["widgets"] = theme.get("widgets")
    res["notes"] = [str(n) for n in status.get("notes") or []]
    res["drawn_by"] = str(status.get("drawn_by", ""))
    res["input"] = str(status.get("input", ""))
    if run_id is not None and status.get("run") != run_id:
        res["error"] = f"{pid}.png is from another run ({status.get('run')!r}, this run is {run_id!r}): the scene did not render this time"
        res["state"] = "stale"
        return res
    if status.get("failure"):
        res["error"] = str(status["failure"]).splitlines()[0]
    elif res["state"] not in DRAWN and res["state"] != "failed":
        res["error"] = f"the scene's state {res['state']!r} is none of {', '.join(DRAWN)}"
    if image_size(render_path) != tuple(size):
        res["error"] = f"{pid}.png is {'x'.join(map(str, image_size(render_path)))}, the plate is {size[0]}x{size[1]}"
        res["state"] = "wrong size"
        return res
    game = res["source"] == "game"
    factor = 1.0 if game else cfg.get("placeholder_factor", 1.5)
    s_extra = 0.0 if game else cfg.get("placeholder_structure", 0.1)
    c_less = 0.0 if game else cfg.get("placeholder_coverage", 0.1)
    plate_raw, plate_lab, plate_g = load(plate_path, size, blur, sblur)
    render_raw, render_lab, render_g = load(render_path, size, blur, sblur)
    de = np.sqrt(((plate_lab - render_lab) ** 2).sum(-1))
    plate_l = plate_lab[..., 0]
    render_l = render_lab[..., 0]
    plate_sharp = srgb_to_lab(plate_raw)[..., 0]
    render_sharp = srgb_to_lab(render_raw)[..., 0]
    regions_status = status.get("regions") if isinstance(status.get("regions"), dict) else {}
    total_w = total = 0.0
    for reg in plate["regions"]:
        x0, y0, x1, y1 = [int(round(v)) for v in reg["rect"]]
        x0, y0 = max(0, x0), max(0, y0)
        x1, y1 = min(size[0], x1), min(size[1], y1)
        st = regions_status.get(reg["name"])
        limit = reg.get("limit", cfg.get("limit", 6.0)) * factor
        s_limit = reg.get("structure_limit", cfg.get("structure_limit", 0.55)) + s_extra
        c_min = max(0.0, reg.get("coverage_min", cfg.get("coverage_min", 0.6)) - c_less)
        score = float(de[y0:y1, x0:x1].mean())
        pg, rg = plate_g[y0:y1, x0:x1], render_g[y0:y1, x0:x1]
        structure = float(np.abs(pg - rg).mean() / (pg.mean() + rg.mean() + 1e-6))
        # the plate's edges the render has at the same place (1 when the plate's region has no edges at all)
        coverage = float(np.minimum(pg, rg).sum() / pg.sum()) if pg.sum() > 1e-6 * pg.size else 1.0
        dl = float((render_l[y0:y1, x0:x1] - plate_l[y0:y1, x0:x1]).mean())
        da = float((render_lab[y0:y1, x0:x1, 1] - plate_lab[y0:y1, x0:x1, 1]).mean())
        db = float((render_lab[y0:y1, x0:x1, 2] - plate_lab[y0:y1, x0:x1, 2]).mean())
        pd = detail(plate_sharp[y0:y1, x0:x1])
        ratio = detail(render_sharp[y0:y1, x0:x1]) / pd if pd > 1e-6 else 1.0
        if not isinstance(st, dict):
            # every region of plates.json gets a status from the run that drew it: none = another plates.json's run
            implemented, why, verdict = True, "no status for this region (rendered with another plates.json?)", "FAIL"
        else:
            implemented, why = st.get("implemented") is True, str(st.get("why", ""))
            within = score <= limit and structure <= s_limit and coverage >= c_min
            verdict = ("ok" if within else "FAIL") if implemented else "not implemented"
            reason = reg.get("accept") or (None if game else reg.get("accept_placeholders"))
            if implemented and reason:
                # a decided difference: scored and shown with its reason, never a pass and never a failure
                verdict = "ACCEPTED"
                why = f"accepted: {reason.strip()}" + ("" if game or reg.get("accept") else " (placeholders only)") + \
                    ("" if within else " (over its limits)")
        res["regions"].append({
            "name": reg["name"], "owner": reg.get("owner", ""), "rect": [x0, y0, x1, y1], "score": round(score, 2),
            "limit": round(limit, 2), "structure": round(structure, 2), "structure_limit": round(s_limit, 2),
            "coverage": round(coverage, 2), "coverage_min": round(c_min, 2), "verdict": verdict, "why": why,
            "detail_ratio": round(ratio, 2), "reading": describe(dl, da, db, ratio),
        })
        area = (x1 - x0) * (y1 - y0)
        if implemented:
            total += score * area
            total_w += area
    res["score"] = round(total / total_w, 2) if total_w else None
    all_area = sum((r["rect"][2] - r["rect"][0]) * (r["rect"][3] - r["rect"][1]) for r in res["regions"])
    res["baseline"] = round(sum(r["score"] * (r["rect"][2] - r["rect"][0]) * (r["rect"][3] - r["rect"][1])
                                for r in res["regions"]) / all_area, 2) if all_area else None
    write_images(plate, res, plate_raw, render_raw, de, out)
    return res


def write_images(plate, res, plate_raw, render_raw, de, out):
    pid = plate["id"]
    size = plate["size"]
    grey = render_raw.mean(-1, keepdims=True) * 0.35
    h = heat(de)
    mix = np.clip(grey + h * 0.85, 0, 1)
    diff = Image.fromarray((mix * 255).astype(np.uint8))
    d = ImageDraw.Draw(diff)
    k = max(1, int(round(min(size[0] / 1920, size[1] / 1080))))
    f = font(15 * k)
    colours = {"ok": (90, 220, 120), "FAIL": (255, 70, 70), "not implemented": (150, 150, 165), "ACCEPTED": (235, 190, 80)}
    for r in res["regions"]:
        c = colours[r["verdict"]]
        d.rectangle(r["rect"], outline=c, width=2 * k)
        label = f"{r['name']} {r['score']:.1f} / {r['structure']:.2f} / {r['coverage']:.2f}" + \
            {"not implemented": " (n/i)", "ACCEPTED": " (accepted)"}.get(r["verdict"], "")
        tx, ty = r["rect"][0] + 4 * k, r["rect"][1] + 3 * k
        box = d.textbbox((tx, ty), label, font=f)
        d.rectangle((box[0] - 2, box[1] - 2, box[2] + 2, box[3] + 2), fill=(0, 0, 0))
        d.text((tx, ty), label, fill=c, font=f)
    diff.save(os.path.join(out, pid + ".diff.png"))
    tw = 800
    th = int(round(size[1] * tw / size[0]))
    pics = [Image.fromarray((plate_raw * 255).astype(np.uint8)), Image.fromarray((render_raw * 255).astype(np.uint8)), diff]
    side = Image.new("RGB", (tw * 3 + 20, th + 28), (20, 22, 28))
    sd = ImageDraw.Draw(side)
    for i, (p, name) in enumerate(zip(pics, ["plate", "preview", "difference"])):
        side.paste(p.resize((tw, th), Image.LANCZOS), (i * (tw + 10), 28))
        sd.text((i * (tw + 10) + 6, 5), f"{pid}  {name}", fill=(230, 230, 230), font=font(16))
    side.save(os.path.join(out, pid + ".side.png"))


def counts(results):
    """(regions judged, regions not implemented, all regions, regions accepted) over the plates that rendered."""
    regs = [x for r in results for x in r["regions"]]
    accepted = sum(1 for x in regs if x["verdict"] == "ACCEPTED")
    ni = sum(1 for x in regs if x["verdict"] == "not implemented")
    return len(regs) - ni - accepted, ni, len(regs), accepted


def summary(results, failing):
    """The one-line result: a pass says how much it judged, and a run that judged nothing never reads as a pass."""
    gated, ni, total, accepted = counts(results)
    acc = f"; {accepted} ACCEPTED: known differences, see the report" if accepted else ""
    if failing:
        return f"FAIL ({', '.join(failing)})" + (f" ({accepted} ACCEPTED)" if accepted else "")
    if gated == 0:
        return (f"NOTHING GATED: none of the {total} regions is judged (n/i, scored as a baseline only" +
                (f", or ACCEPTED: {accepted}" if accepted else "") + "); this run checked no drawing")
    return f"pass ({gated} of {total} regions judged, each within its limits" + acc + \
        (f"; {ni} NOT GATED: not implemented)" if ni else ")")


def report(results, out, failing):
    gated, ni, total, accepted = counts(results)
    no_widgets = [r["id"] for r in results if r.get("widgets") is False]
    lines = ["# Visual gate: the preview against the design's plates", "",
             f"**Result: {summary(results, failing)}**", ""]
    if accepted:
        lines += [f"**{accepted} of {total} regions ACCEPTED** (plates.json \"accept\": a decided difference from the plate; "
                  "scored, never a pass, never a failure):", ""]
        lines += [f"- {r['id']}:{x['name']} ({x['owner']}): {x['why'][len('accepted: '):]} "
                  f"(colour {x['score']:.1f}, structure {x['structure']:.2f}, coverage {x['coverage']:.2f})"
                  for r in results for x in r["regions"] if x["verdict"] == "ACCEPTED"]
        lines += [""]
    if ni:
        lines += [f"**{ni} of {total} regions NOT GATED** (n/i: the scene marked them not implemented; their scores are a "
                  "baseline and cannot fail; `--require OWNER` makes them fail).", ""]
    if no_widgets:
        lines += [f"**kiln.ui.widgets: NOT LINKED** (status `widgets: false`) on {', '.join(no_widgets)}: no widgets*.cpp in "
                  "this tree defines `kui::widgets_table()`, so every widget region there is not implemented.", ""]
    lines += ["Colour = mean colour difference (CIE76 delta E after a small blur): < 3 the same to the eye, 3-6 close, "
              "6-10 clearly different, > 10 a different picture. Structure = how far the edges (text, rules, frames, art) "
              "differ, 0 the same .. 1 unrelated (a 3 px shift scores about 0.3). Coverage = the share of the plate's edges "
              "the preview has in the same place, 1 all .. 0 none (a 3 px shift keeps 0.8-0.9; below its minimum the region "
              "lost part of its drawing). `n/i` = the scene could not draw it with code that exists yet (scored as a "
              "baseline, never failed). Images: `<id>.diff.png` (colour difference as a heat map, regions outlined with "
              "colour / structure / coverage), `<id>.side.png` (plate | preview | difference).", "",
              "| Plate | State | Data | Colour (implemented) | Colour (all regions) | Verdict |", "|---|---|---|---|---|---|"]
    for r in results:
        fails = [x["name"] for x in r["regions"] if x["verdict"] == "FAIL"]
        accepted_here = sum(1 for x in r["regions"] if x["verdict"] == "ACCEPTED")
        judged = sum(1 for x in r["regions"] if x["verdict"] not in ("not implemented", "ACCEPTED"))
        if fails:
            verdict = "FAIL: " + ", ".join(fails)
        elif r["state"] not in DRAWN:
            verdict = f"FAILED ({r['state']}): " + r.get("error", "")
        elif judged == 0:
            verdict = f"NOT GATED (0 of {len(r['regions'])} regions judged)"
        elif judged < len(r["regions"]):
            verdict = f"ok ({judged} of {len(r['regions'])} regions judged)"
        else:
            verdict = "ok"
        if accepted_here and r["state"] in DRAWN:
            verdict += f"; {accepted_here} ACCEPTED"
        score = "-" if r.get("score") is None else f"{r['score']:.1f}"
        base = "-" if r.get("baseline") is None else f"{r['baseline']:.1f}"
        lines.append(f"| {r['id']} | {r['state']} | {r['source']} | {score} | {base} | {verdict} |")
    for r in results:
        lines += ["", f"## {r['id']}: {r.get('what', '')}", "", f"State: **{r['state']}** (theme data: {r['source']}"
                  + (f"; scene: {r['drawn_by']}" if r.get("drawn_by") else "") + (f"; input: {r['input']}" if r.get("input") else "") + ")."]
        if r.get("error"):
            lines.append(f"Error: {r['error']}")
        for n in r.get("notes", []):
            lines.append(f"Note: {n}")
        if r["regions"]:
            lines += ["", "| Region | Owner | Colour | Limit | Structure | Limit | Coverage | Min | Verdict | Reading |",
                      "|---|---|---|---|---|---|---|---|---|---|"]
            for x in r["regions"]:
                why = f" ({x['why']})" if x["why"] and x["verdict"] != "ok" else ""
                verdict = "NOT GATED (n/i)" if x["verdict"] == "not implemented" else x["verdict"]
                lines.append(f"| {x['name']} | {x['owner']} | {x['score']:.1f} | {x['limit']:.1f} | {x['structure']:.2f} | "
                             f"{x['structure_limit']:.2f} | {x['coverage']:.2f} | {x['coverage_min']:.2f} | {verdict}{why} | "
                             f"{x['reading']} |")
    lines += ["", "Result: " + summary(results, failing)]
    with open(os.path.join(out, "report.md"), "w") as f:
        f.write("\n".join(lines) + "\n")
    with open(os.path.join(out, "report.json"), "w") as f:
        json.dump({"plates": results, "failing": failing, "judged": gated, "not_implemented": ni, "accepted": accepted}, f, indent=1)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--plates", required=True, help="plates.json")
    ap.add_argument("--renders", help="the folder with <id>.png and <id>.status.json (preview.sh --plates)")
    ap.add_argument("--plates-dir", help="the design's renders (default: plates.json plates_dir, or $KILN_UI_PLATES)")
    ap.add_argument("--only", help="one plate (id, its number, or its scene)")
    ap.add_argument("--sizes", action="store_true", help="print the plate sizes to render, one WxH per line")
    ap.add_argument("--report-only", action="store_true", help="exit 0 even when a region is over its limit")
    ap.add_argument("--run-id", help="the run that rendered DIR (preview.sh): a picture another run left there fails")
    ap.add_argument("--require", action="append", default=[], metavar="OWNER",
                    help="a region of this owner (plates.json, e.g. C2) that is not implemented fails; repeat or comma-separate")
    a = ap.parse_args()
    with open(a.plates) as f:
        cfg = json.load(f)
    errors = validate(cfg)
    if errors:
        print("compare.py: plates.json is not valid:\n  " + "\n  ".join(errors), file=sys.stderr)
        return 2
    plates = [p for p in cfg["plates"] if selected(p, a.only)]
    if a.sizes:
        for s in dict.fromkeys(f"{p['size'][0]}x{p['size'][1]}" for p in plates):
            print(s)
        return 0
    if not a.renders:
        ap.error("--renders is needed")
    if not plates:
        print(f"compare.py: no plate {a.only} in plates.json", file=sys.stderr)
        return 2
    plates_dir = a.plates_dir or os.environ.get("KILN_UI_PLATES") or cfg["plates_dir"]
    results = [compare_plate(cfg, p, a.renders, plates_dir, a.renders, a.run_id) for p in plates]
    failing = [f"{r['id']}:{x['name']}" for r in results for x in r["regions"] if x["verdict"] == "FAIL"]
    failing += [f"{r['id']}:{'scene failed' if r['state'] == 'failed' else r['state']}" for r in results if r["state"] not in DRAWN]
    # --require OWNER: every region OF that owner on the plates being run is implemented (judged) or accepted; plates without
    # one of its regions have nothing to require (one run over all plates passes every lane's owner). An owner no region of
    # plates.json has at all (a typo, "c1" for "C1", or an owner renamed or removed there) fails: it would require nothing
    # anywhere, and the run would read as that lane's pass
    required = {o.strip() for o in ",".join(a.require).split(",") if o.strip()}
    unowned = []
    for owner in sorted(required):
        mine = [(r["id"], x) for r in results for x in r["regions"] if x["owner"] == owner]
        if not any(reg.get("owner") == owner for p in cfg["plates"] for reg in p["regions"]):
            failing.append(f"--require {owner}: no region of plates.json has this owner")
        elif not any(reg.get("owner") == owner for p in plates for reg in p["regions"]):
            unowned.append(owner)
        failing += [f"{pid}:{x['name']} not implemented (--require {owner})" for pid, x in mine if x["verdict"] == "not implemented"]
    report(results, a.renders, failing)
    for r in results:
        regs = " ".join(f"{x['name']}={x['score']:.1f}/{x['structure']:.2f}/{x['coverage']:.2f}"
                        f"{ {'ok': '', 'FAIL': '!', 'ACCEPTED': '(acc)'}.get(x['verdict'], '(n/i)') }" for x in r["regions"])
        score = "-" if r.get("score") is None else f"{r['score']:.1f}"
        print(f"{r['id']:<20} {r['state']:<16} score {score:>5}  {regs}" + (f"  [{r['error']}]" if r.get("error") else ""))
    no_widgets = [r["id"] for r in results if r.get("widgets") is False]
    if no_widgets:
        print(f"kiln.ui.widgets NOT LINKED (widgets: false) on {', '.join(no_widgets)}: its regions are n/i")
    if unowned:
        print(f"--require {', '.join(unowned)}: no region of these plates has this owner (nothing required of it here)")
    print(f"report: {os.path.join(a.renders, 'report.md')}")
    print("visual gate: " + summary(results, failing))
    return 1 if failing and not a.report_only else 0


if __name__ == "__main__":
    sys.exit(main())
