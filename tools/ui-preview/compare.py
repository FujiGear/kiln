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
  menu 0.8-0.95).
A region is judged against its limits only when its scene drew it with existing code; a region the scene marked "not
implemented" is reported with its scores as a baseline and never fails.

  compare.py --plates plates.json --renders DIR [--only ID] [--report-only] [--plates-dir DIR]
  compare.py --plates plates.json --sizes [--only ID]     the plate sizes to render (preview.sh)

Writes DIR/report.md, DIR/report.json, and per plate DIR/<id>.diff.png (the difference as a heat map over the render, the
regions outlined with their scores) and DIR/<id>.side.png (plate | render | difference). Exit 1 when an implemented
region is over its limit or a plate's scene failed (unless --report-only). Needs numpy and Pillow.
"""
import argparse
import json
import os
import sys

try:
    import numpy as np
    from PIL import Image, ImageDraw, ImageFilter, ImageFont
except ImportError as e:  # pragma: no cover
    sys.exit(f"compare.py needs numpy and Pillow ({e}); e.g. pip install --user numpy pillow")


def selected(plate, only):
    return not only or plate["id"] == only or plate["id"].startswith(only + "-") or plate["scene"] == only


def srgb_to_lab(rgb):
    """rgb: float array (..., 3) in 0..1, sRGB. Returns Lab (D65)."""
    c = np.where(rgb <= 0.04045, rgb / 12.92, ((rgb + 0.055) / 1.055) ** 2.4)
    m = np.array([[0.4124564, 0.3575761, 0.1804375], [0.2126729, 0.7151522, 0.0721750], [0.0193339, 0.1191920, 0.9503041]])
    xyz = c @ m.T / np.array([0.95047, 1.0, 1.08883])
    f = np.where(xyz > 216 / 24389, np.cbrt(xyz), (24389 / 27 * xyz + 16) / 116)
    return np.stack([116 * f[..., 1] - 16, 500 * (f[..., 0] - f[..., 1]), 200 * (f[..., 1] - f[..., 2])], axis=-1)


def load(path, size, blur, structure_blur):
    """The picture (0..1 RGB), its Lab after `blur`, and its lightness gradient magnitude after `structure_blur`."""
    im = Image.open(path).convert("RGB")
    if im.size != tuple(size):
        im = im.resize(tuple(size), Image.LANCZOS)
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


def compare_plate(cfg, plate, renders, plates_dir, out):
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
    if not os.path.exists(render_path):
        res["error"] = f"{render_path} was not rendered"
        return res
    status = json.load(open(status_path)) if os.path.exists(status_path) else {}
    res["state"] = status.get("state", "unknown")
    res["source"] = status.get("theme", {}).get("source", "none")
    res["notes"] = status.get("notes", [])
    if status.get("failure"):
        res["error"] = status["failure"].splitlines()[0]
    game = res["source"] == "game"
    factor = 1.0 if game else cfg.get("placeholder_factor", 1.5)
    s_extra = 0.0 if game else cfg.get("placeholder_structure", 0.1)
    plate_raw, plate_lab, plate_g = load(plate_path, size, blur, sblur)
    render_raw, render_lab, render_g = load(render_path, size, blur, sblur)
    de = np.sqrt(((plate_lab - render_lab) ** 2).sum(-1))
    plate_l = plate_lab[..., 0]
    render_l = render_lab[..., 0]
    plate_sharp = srgb_to_lab(plate_raw)[..., 0]
    render_sharp = srgb_to_lab(render_raw)[..., 0]
    regions_status = status.get("regions", {})
    total_w = total = 0.0
    for reg in plate["regions"]:
        x0, y0, x1, y1 = [int(round(v)) for v in reg["rect"]]
        x0, y0 = max(0, x0), max(0, y0)
        x1, y1 = min(size[0], x1), min(size[1], y1)
        st = regions_status.get(reg["name"], {"implemented": False, "why": "no status for this region"})
        limit = reg.get("limit", cfg.get("limit", 6.0)) * factor
        s_limit = reg.get("structure_limit", cfg.get("structure_limit", 0.55)) + s_extra
        score = float(de[y0:y1, x0:x1].mean())
        pg, rg = plate_g[y0:y1, x0:x1], render_g[y0:y1, x0:x1]
        structure = float(np.abs(pg - rg).mean() / (pg.mean() + rg.mean() + 1e-6))
        dl = float((render_l[y0:y1, x0:x1] - plate_l[y0:y1, x0:x1]).mean())
        da = float((render_lab[y0:y1, x0:x1, 1] - plate_lab[y0:y1, x0:x1, 1]).mean())
        db = float((render_lab[y0:y1, x0:x1, 2] - plate_lab[y0:y1, x0:x1, 2]).mean())
        pd = detail(plate_sharp[y0:y1, x0:x1])
        ratio = detail(render_sharp[y0:y1, x0:x1]) / pd if pd > 1e-6 else 1.0
        implemented = bool(st.get("implemented"))
        verdict = ("ok" if score <= limit and structure <= s_limit else "FAIL") if implemented else "not implemented"
        res["regions"].append({
            "name": reg["name"], "owner": reg.get("owner", ""), "rect": [x0, y0, x1, y1], "score": round(score, 2),
            "limit": round(limit, 2), "structure": round(structure, 2), "structure_limit": round(s_limit, 2), "verdict": verdict, "why": st.get("why", ""), "detail_ratio": round(ratio, 2),
            "reading": describe(dl, da, db, ratio),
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
    colours = {"ok": (90, 220, 120), "FAIL": (255, 70, 70), "not implemented": (150, 150, 165)}
    for r in res["regions"]:
        c = colours[r["verdict"]]
        d.rectangle(r["rect"], outline=c, width=2 * k)
        label = f"{r['name']} {r['score']:.1f} / {r['structure']:.2f}" + ("" if r["verdict"] != "not implemented" else " (n/i)")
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


def report(results, out, failing):
    lines = ["# Visual gate: the preview against the design's plates", "",
             "Colour = mean colour difference (CIE76 delta E after a small blur): < 3 the same to the eye, 3-6 close, "
             "6-10 clearly different, > 10 a different picture. Structure = how far the edges (text, rules, frames, art) "
             "differ, 0 the same .. 1 unrelated (a 3 px shift scores about 0.3). `n/i` = the scene could not draw it with "
             "code that exists yet (scored as a baseline, never failed). Images: `<id>.diff.png` (colour difference as a "
             "heat map, regions outlined with colour / structure), `<id>.side.png` (plate | preview | difference).", "",
             "| Plate | State | Data | Colour (implemented) | Colour (all regions) | Verdict |", "|---|---|---|---|---|---|"]
    for r in results:
        fails = [x["name"] for x in r["regions"] if x["verdict"] == "FAIL"]
        verdict = "FAIL: " + ", ".join(fails) if fails else ("FAILED: " + r.get("error", "")) if r["state"] in ("failed",) \
            else r.get("error", "ok") if r["state"] in ("not rendered", "no plate") else "ok"
        score = "-" if r.get("score") is None else f"{r['score']:.1f}"
        base = "-" if r.get("baseline") is None else f"{r['baseline']:.1f}"
        lines.append(f"| {r['id']} | {r['state']} | {r['source']} | {score} | {base} | {verdict} |")
    for r in results:
        lines += ["", f"## {r['id']}: {r.get('what', '')}", "", f"State: **{r['state']}** (theme data: {r['source']})."]
        if r.get("error"):
            lines.append(f"Error: {r['error']}")
        for n in r.get("notes", []):
            lines.append(f"Note: {n}")
        if r["regions"]:
            lines += ["", "| Region | Owner | Colour | Limit | Structure | Limit | Verdict | Reading |", "|---|---|---|---|---|---|---|---|"]
            for x in r["regions"]:
                why = f" ({x['why']})" if x["verdict"] == "not implemented" and x["why"] else ""
                lines.append(f"| {x['name']} | {x['owner']} | {x['score']:.1f} | {x['limit']:.1f} | {x['structure']:.2f} | "
                             f"{x['structure_limit']:.2f} | {x['verdict']}{why} | {x['reading']} |")
    lines += ["", "Result: " + ("FAIL (" + ", ".join(failing) + ")" if failing else "pass (every implemented region within its limit)")]
    with open(os.path.join(out, "report.md"), "w") as f:
        f.write("\n".join(lines) + "\n")
    with open(os.path.join(out, "report.json"), "w") as f:
        json.dump({"plates": results, "failing": failing}, f, indent=1)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--plates", required=True, help="plates.json")
    ap.add_argument("--renders", help="the folder with <id>.png and <id>.status.json (preview.sh --plates)")
    ap.add_argument("--plates-dir", help="the design's renders (default: plates.json plates_dir, or $KILN_UI_PLATES)")
    ap.add_argument("--only", help="one plate (id, its number, or its scene)")
    ap.add_argument("--sizes", action="store_true", help="print the plate sizes to render, one WxH per line")
    ap.add_argument("--report-only", action="store_true", help="exit 0 even when a region is over its limit")
    a = ap.parse_args()
    cfg = json.load(open(a.plates))
    plates = [p for p in cfg["plates"] if selected(p, a.only)]
    if a.sizes:
        for s in dict.fromkeys(f"{p['size'][0]}x{p['size'][1]}" for p in plates):
            print(s)
        return 0
    if not a.renders:
        ap.error("--renders is needed")
    plates_dir = a.plates_dir or os.environ.get("KILN_UI_PLATES") or cfg["plates_dir"]
    results = [compare_plate(cfg, p, a.renders, plates_dir, a.renders) for p in plates]
    failing = [f"{r['id']}:{x['name']}" for r in results for x in r["regions"] if x["verdict"] == "FAIL"]
    failing += [f"{r['id']}:scene failed" for r in results if r["state"] == "failed"]
    failing += [f"{r['id']}:not rendered" for r in results if r["state"] == "not rendered"]
    report(results, a.renders, failing)
    for r in results:
        regs = " ".join(f"{x['name']}={x['score']:.1f}/{x['structure']:.2f}{'' if x['verdict'] == 'ok' else '!' if x['verdict'] == 'FAIL' else '(n/i)'}"
                        for x in r["regions"])
        score = "-" if r.get("score") is None else f"{r['score']:.1f}"
        print(f"{r['id']:<20} {r['state']:<16} score {score:>5}  {regs}" + (f"  [{r['error']}]" if r.get("error") else ""))
    print(f"report: {os.path.join(a.renders, 'report.md')}")
    print("visual gate: " + ("FAIL " + ", ".join(failing) if failing else "pass"))
    return 1 if failing and not a.report_only else 0


if __name__ == "__main__":
    sys.exit(main())
