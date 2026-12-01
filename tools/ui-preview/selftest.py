#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""compare.py's self-test (README.md "Plates"): synthetic plates and renders made here (nothing read from the game or the
mock), each pair with the verdict the gate must give: the honest renders pass (same, shifted 3 px, softer, a little
darker), the broken ones fail (a flat or covered region, text gone with the frames kept, a mostly empty region missing
its one badge, half a list gone, a scaled render, a render of the wrong size), and the run's bookkeeping fails loudly (a
scene that failed, did not render, left no status, an earlier run's picture, a missing plate, a required region not
implemented, plates.json with an unsafe id or a rectangle outside the plate), and a region plates.json accepts (a decided
difference) is reported ACCEPTED, never a pass or a failure.

  python3 -I tools/ui-preview/selftest.py        exit 0 when every case gives its verdict
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import compare  # noqa: E402

W, H = 640, 360
BG, PANEL, GOLD, TEXT, DIM = (27, 32, 45), (40, 44, 60), (159, 138, 105), (226, 220, 205), (150, 150, 160)
REGIONS = [
    {"name": "panel", "rect": [40, 30, 330, 330], "owner": "T1"},
    {"name": "list", "rect": [360, 30, 610, 230], "owner": "T2"},
    {"name": "sparse", "rect": [360, 250, 610, 330], "owner": "T2"},  # mostly background: one badge
]
RUN = "selftest-run"


def draw(text=True, badge=True, frames=True, list_rows=8):
    im = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(im)
    f, small = compare.font(18), compare.font(13)
    d.rectangle((40, 30, 330, 330), fill=PANEL, outline=GOLD if frames else PANEL, width=2)
    if text:
        d.text((60, 44), "FLAME ALTARS", fill=TEXT, font=f)
        for i, line in enumerate(["Keep a ledger of your altars.", "See the reach of each base,", "track offerings and pin",
                                  "an altar to your compass.", "Runs on client and server", "Load order: position 1"]):
            d.text((60, 90 + 26 * i), line, fill=DIM if i > 3 else TEXT, font=small)
    d.rectangle((60, 270, 200, 306), fill=(70, 62, 48), outline=GOLD if frames else (70, 62, 48), width=2)
    if text:
        d.text((78, 279), "Open ledger", fill=TEXT, font=small)
    for i in range(list_rows):
        y = 40 + 24 * i
        d.line((370, y + 21, 600, y + 21), fill=(60, 64, 80) if frames else BG)
        if text:
            d.text((376, y + 2), ["Cinderwatch", "Wickerbank", "Sunspire", "Hearth & Home", "Dye Ledger", "Lorekeepers",
                                  "Wellwater", "Echo Stones"][i], fill=TEXT, font=small)
            d.text((560, y + 2), f"{1 + i}.{i}", fill=DIM, font=small)
    if badge:
        d.rounded_rectangle((520, 280, 596, 302), radius=6, fill=(46, 92, 60), outline=(120, 200, 140), width=1)
        if text:
            d.text((532, 283), "Ready", fill=TEXT, font=small)
    return im


def over_regions(im, names, fn):
    im = im.copy()
    for r in REGIONS:
        if r["name"] in names:
            x0, y0, x1, y1 = r["rect"]
            im.paste(fn(im.crop((x0, y0, x1, y1))), (x0, y0))
    return im


def flat(crop):
    a = np.asarray(crop).reshape(-1, 3)
    return Image.new("RGB", crop.size, tuple(int(v) for v in np.median(a, axis=0)))


def backdrop(crop):
    h, w = crop.size[1], crop.size[0]
    v = np.linspace(0, 1, h)[:, None, None]
    return Image.fromarray(np.broadcast_to(np.array([34, 40, 42]) + v * np.array([14, 10, 4]), (h, w, 3)).astype(np.uint8))


def shift(im, dx):
    return Image.fromarray(np.roll(np.asarray(im), dx, axis=1))


def scaled(im, k):
    s = im.resize((int(W * k), int(H * k)), Image.LANCZOS)
    x, y = (s.size[0] - W) // 2, (s.size[1] - H) // 2
    return s.crop((x, y, x + W, y + H))


def offset(im, dv):
    return Image.fromarray(np.clip(np.asarray(im).astype(np.int16) + np.array([dv, dv, -dv]), 0, 255).astype(np.uint8))


class Case:
    def __init__(self, root, name, render, source="game", state="implemented", ni=(), status=True, run=RUN,
                 plates_extra=None, cfg_extra=None, regions_status=None):
        self.dir = os.path.join(root, name)
        os.makedirs(self.dir)
        cfg = {"plates_dir": os.path.join(root, "plates"), "limit": 6.0, "structure_limit": 0.55, "coverage_min": 0.6,
               "placeholder_factor": 1.5, "placeholder_structure": 0.1, "placeholder_coverage": 0.1, "blur": 2.0,
               "structure_blur": 3.0,
               "plates": [{"id": "01-test", "file": "01-test.png", "scene": "test", "size": [W, H], "ui_scale": 1.0,
                           "regions": [dict(r) for r in REGIONS]}]}
        cfg.update(cfg_extra or {})
        for k, v in (plates_extra or {}).items():
            cfg["plates"][0][k] = v
        self.plates = os.path.join(self.dir, "plates.json")
        with open(self.plates, "w") as f:
            json.dump(cfg, f)
        if render is not None:
            render.save(os.path.join(self.dir, "01-test.png"))
        if status:
            regs = {r["name"]: ({"implemented": False, "why": "not yet"} if r["name"] in ni else {"implemented": True, "why": ""})
                    for r in REGIONS}
            with open(os.path.join(self.dir, "01-test.status.json"), "w") as f:
                json.dump({"id": "01-test", "state": state, "run": run, "theme": {"source": source, "widgets": True},
                           "regions": regions_status if regions_status is not None else regs, "notes": [],
                           "failure": "boom" if state == "failed" else None}, f)

    def run(self, *extra):
        p = subprocess.run([sys.executable, "-I", os.path.join(HERE, "compare.py"), "--plates", self.plates, "--renders", self.dir,
                            "--run-id", RUN, *extra], capture_output=True, text=True)
        rep = {}
        if os.path.exists(os.path.join(self.dir, "report.json")):
            with open(os.path.join(self.dir, "report.json")) as f:
                rep = json.load(f)
        verdicts = {x["name"]: x["verdict"] for pl in rep.get("plates", []) for x in pl["regions"]}
        md = open(os.path.join(self.dir, "report.md")).read() if os.path.exists(os.path.join(self.dir, "report.md")) else ""
        return p.returncode, verdicts, rep, md, p.stdout + p.stderr


def main():
    root = tempfile.mkdtemp(prefix="ui-preview-selftest-")
    failures, n = [], 0
    try:
        os.makedirs(os.path.join(root, "plates"))
        plate = draw()
        plate.save(os.path.join(root, "plates", "01-test.png"))

        def expect(name, render, code, verdicts=None, extra=(), contains=(), **kw):
            nonlocal n
            n += 1
            rc, got, rep, md, out = Case(root, name, render, **kw).run(*extra)
            bad = []
            if rc != code:
                bad.append(f"exit {rc}, wanted {code}")
            for k, v in (verdicts or {}).items():
                if got.get(k) != v:
                    sc = next((x for pl in rep.get("plates", []) for x in pl["regions"] if x["name"] == k), {})
                    bad.append(f"{k}: {got.get(k)!r}, wanted {v!r} (colour {sc.get('score')} structure {sc.get('structure')} "
                               f"coverage {sc.get('coverage')})")
            for c in contains:
                if c not in md and c not in out:
                    bad.append(f"the report does not say {c!r}")
            print(f"{'ok  ' if not bad else 'FAIL'} {name}" + ("" if not bad else ": " + "; ".join(bad)))
            if bad:
                failures.append(name)

        ok3 = {"panel": "ok", "list": "ok", "sparse": "ok"}
        # honest renders pass
        expect("same", plate, 0, ok3, contains=("pass (3 of 3 regions judged",))
        expect("shifted 3 px", shift(plate, 3), 0, ok3)
        expect("softer anti-aliasing", plate.filter(ImageFilter.GaussianBlur(0.8)), 0, ok3)
        expect("a little darker", Image.fromarray((np.asarray(plate) * 0.93).astype(np.uint8)), 0, ok3)
        # broken renders fail
        expect("flat regions", over_regions(plate, {"panel", "list", "sparse"}, flat), 1,
               {"panel": "FAIL", "list": "FAIL", "sparse": "FAIL"})
        expect("covered by the backdrop", over_regions(plate, {"panel", "list"}, backdrop), 1, {"panel": "FAIL", "list": "FAIL"})
        expect("text gone, frames kept", draw(text=False), 1, {"panel": "FAIL", "list": "FAIL"})
        expect("text gone (placeholders)", draw(text=False), 1, {"panel": "FAIL", "list": "FAIL"}, source="placeholders")
        expect("mostly empty region without its badge", draw(badge=False), 1, {"sparse": "FAIL", "panel": "ok", "list": "ok"})
        expect("half the list gone", draw(list_rows=4), 1, {"list": "FAIL", "panel": "ok"})
        expect("scaled 1.1", scaled(plate, 1.1), 1, {"panel": "FAIL", "list": "FAIL"})
        expect("shifted 8 px down", Image.fromarray(np.roll(np.asarray(plate), 8, axis=0)), 1, {"panel": "FAIL", "list": "FAIL"})
        expect("wrong size (the plate itself, smaller)", plate.resize((W // 2, H // 2), Image.LANCZOS), 1, contains=("wrong size",))
        # the limits: placeholders loosen colour x1.5 (and structure, coverage by 0.1); a region may set its own
        dv = next(v for v in range(1, 60) if 6.6 < Case(root, f"probe{v}", offset(plate, v)).run()[2]["plates"][0]["regions"][0]["score"] < 8.4)
        expect("colour 6.6-8.4 with the game's data", offset(plate, dv), 1, {"panel": "FAIL"})
        expect("colour 6.6-8.4 with placeholders", offset(plate, dv), 0, {"panel": "ok"}, source="placeholders")
        expect("colour 6.6-8.4 under the regions' own limit", offset(plate, dv), 0, {"panel": "ok"},
               plates_extra={"regions": [dict(r, limit=9.0) for r in REGIONS]})
        expect("--report-only", draw(text=False), 0, {"panel": "FAIL"}, extra=("--report-only",))
        # not implemented: never fails, but the report says nothing was gated; --require makes it fail
        allni = {"panel": "not implemented", "list": "not implemented", "sparse": "not implemented"}
        expect("all not implemented", over_regions(plate, {"panel", "list", "sparse"}, flat), 0, allni,
               ni=("panel", "list", "sparse"), state="not implemented", contains=("NOTHING GATED", "NOT GATED"))
        expect("not implemented, --require its owner", over_regions(plate, {"panel"}, flat), 1, {"panel": "not implemented"},
               ni=("panel",), state="partial", extra=("--require", "T1"), contains=("NOT GATED",))
        # a second plate, not run here (--only), with the only region of owner T9
        other = {"id": "02-other", "file": "02-other.png", "scene": "other", "size": [W, H], "ui_scale": 1.0,
                 "regions": [{"name": "other", "rect": [40, 30, 330, 330], "owner": "T9"}]}

        def two_plates():
            return {"plates": [{"id": "01-test", "file": "01-test.png", "scene": "test", "size": [W, H], "ui_scale": 1.0,
                                "regions": [dict(r) for r in REGIONS]}, other]}

        expect("--require an owner only plates not run here have requires nothing", plate, 0, ok3,
               extra=("--only", "01-test", "--require", "T9"), cfg_extra=two_plates(),
               contains=("no region of these plates has this owner",))
        expect("--require several owners, one of them on no plate run here", over_regions(plate, {"panel"}, flat), 1,
               {"panel": "not implemented"}, ni=("panel",), state="partial", extra=("--only", "01-test", "--require", "T1,T9"),
               cfg_extra=two_plates())
        expect("--require an owner no region of plates.json has (a typo, a renamed owner)", plate, 1, ok3,
               extra=("--require", "T7"), contains=("no region of plates.json has this owner",))
        expect("--require an owner in lower case where plates.json has it in capitals", plate, 1, ok3, extra=("--require", "t1"),
               contains=("no region of plates.json has this owner",))
        expect("--require an owner, all implemented", plate, 0, ok3, extra=("--require", "T1,T2"))
        # "accept": a decided difference is ACCEPTED (scored, the reason shown, counted apart), never a pass or a failure
        why = "the sheet pads its sample box"
        acc2 = [dict(r, accept=why) if r["name"] in ("panel", "list") else dict(r) for r in REGIONS]
        expect("accepted regions over their limits do not fail", draw(text=False), 0,
               {"panel": "ACCEPTED", "list": "ACCEPTED"}, plates_extra={"regions": acc2},
               contains=("2 of 3 regions ACCEPTED", "01-test:panel (T1): " + why, "2 ACCEPTED: known differences"))
        expect("an accepted region is listed in the report head, never as a pass", plate, 0,
               {"panel": "ACCEPTED", "list": "ok", "sparse": "ok"},
               plates_extra={"regions": [dict(REGIONS[0], accept=why), dict(REGIONS[1]), dict(REGIONS[2])]},
               contains=("1 of 3 regions ACCEPTED", "pass (2 of 3 regions judged"))
        expect("an accepted region satisfies --require", plate, 0, {"panel": "ACCEPTED"}, extra=("--require", "T1"),
               plates_extra={"regions": [dict(REGIONS[0], accept=why), dict(REGIONS[1]), dict(REGIONS[2])]})
        expect("another region's failure still fails beside an accepted one", draw(text=False), 1, {"panel": "ACCEPTED", "list": "FAIL"},
               plates_extra={"regions": [dict(REGIONS[0], accept=why), dict(REGIONS[1]), dict(REGIONS[2])]})
        acc_ph = [dict(REGIONS[0], accept_placeholders=why), dict(REGIONS[1]), dict(REGIONS[2])]
        expect("accept_placeholders accepts with the placeholders", draw(text=False), 1, {"panel": "ACCEPTED", "list": "FAIL"},
               plates_extra={"regions": acc_ph}, source="placeholders", contains=("(placeholders only)",))
        expect("accept_placeholders judges with the game's data", draw(text=False), 1, {"panel": "FAIL"},
               plates_extra={"regions": acc_ph})
        expect("accept without a reason", plate, 2,
               plates_extra={"regions": [dict(REGIONS[0], accept=" "), dict(REGIONS[1]), dict(REGIONS[2])]})
        # the run's bookkeeping
        expect("scene failed", plate, 1, state="failed", contains=("scene failed",))
        expect("not rendered", None, 1, contains=("not rendered",))
        expect("no status.json", plate, 1, status=False, contains=("no status",))
        expect("an earlier run's picture", plate, 1, run="an-earlier-run", contains=("stale",))
        expect("unknown state", plate, 1, state="drawing")
        expect("a region without status", plate, 1, {"sparse": "FAIL"},
               regions_status={"panel": {"implemented": True}, "list": {"implemented": True}})
        expect("no plate", plate, 1, cfg_extra={"plates_dir": os.path.join(root, "nowhere")}, contains=("no plate",))
        expect("unsafe plate id", plate, 2, plates_extra={"id": "../../escape"})
        expect("rectangle outside the plate", plate, 2,
               plates_extra={"regions": [dict(REGIONS[0], rect=[600, 300, 700, 400])]})
    finally:
        shutil.rmtree(root, ignore_errors=True)
    print(f"compare.py self-test: {n - len(failures)} of {n} cases" + (f"; FAILED: {', '.join(failures)}" if failures else " pass"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
