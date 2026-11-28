#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# tools/pets-clearance/profiles.py: the C6 judgement (dossier 19d) of lab runs, from synthetic runs.jsonl records.
#   python3 -I tools/pets-clearance/test_profiles.py
import json
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import profiles as prof  # noqa: E402

FLOOR = 100.0
GAME = 1287369
WOLF = {"walkerRadius": 0, "walkerHeight": 2, "colliderWidth": 0.8, "colliderHeight": 1.4}


def lane(name, kind, gap, head, x0=0.0):
    """A lane 5 m wide (x0..x0+5), start room z 1..8, the passage 8..11 (gap centred, head m high or open), exit 11..20."""
    cx = x0 + 2.5
    passage = [[cx - gap / 2, cx + gap / 2, FLOOR, FLOOR + (head or 5), 8.0, 11.0]]
    return {
        "kind": "fixture", "name": name, "fixtureKind": kind, "gap": gap, "headroom": head, "length": 3,
        "floorY": FLOOR, "wallTop": FLOOR + 5, "start": [cx, FLOOR + 0.05, 3.5], "target": [cx, FLOOR + 0.05, 16.0],
        "passageZ": [8.0, 11.0], "startRoom": [x0, x0 + 5, FLOOR, FLOOR + 5, 1.0, 8.0], "exitRoom": [x0, x0 + 5, FLOOR, FLOOR + 5, 11.0, 20.0],
        "passage": passage, "ceiling": None if head is None else [x0, x0 + 5, FLOOR + head, FLOOR + 5, 8.0, 11.0],
    }


FIXTURES = [
    lane("corridor-w0.5-h3", "corridor", 0.5, 3, 0),
    lane("corridor-w1-h3", "corridor", 1, 3, 6),
    lane("corridor-w1-h1", "corridor", 1, 1, 12),
    lane("control-w5-open", "control", 5, None, 18),
]
BY = {f["name"]: f for f in FIXTURES}


def straight(f, x=None):
    cx = (f["startRoom"][0] + f["startRoom"][1]) / 2 if x is None else x
    return [[cx, FLOOR + 0.05, z, 0] for z in (3.5, 6.0, 8.5, 9.5, 10.5, 13.0, 16.0)]


def query(f, h, v, accepted=True, status="Found", points=None, creature="game:enemy_wildbeast_wolf", scale=1):
    return {"kind": "query", "creature": creature, "scale": scale, "fixture": f["name"], "horizontalSpace": h, "verticalSpace": v,
            "ok": status in ("Found", "Partial"), "status": status, "reaches": accepted, "accepted": accepted,
            "points": straight(f) if points is None else points}


def walk(f, h, v, outcome="Arrived", trace=None, x=None, creature="game:enemy_wildbeast_wolf", scale=1, catch_ups=0, jumps=0):
    cx = (f["startRoom"][0] + f["startRoom"][1]) / 2 if x is None else x
    if trace is None:
        trace = [[i * 0.1, cx, FLOOR + 0.02, 3.5 + i * 0.25] for i in range(int((15.0 - 3.5) / 0.25) + 1)]
    return {"kind": "walk", "creature": creature, "scale": scale, "fixture": f["name"], "horizontalSpace": h, "verticalSpace": v,
            "outcome": outcome, "catchUps": catch_ups, "jumps": jumps, "trace": trace, "end": trace[-1][1:] if trace else None}


def body(creature="game:enemy_wildbeast_wolf", scale=1, kiln=WOLF, walker=True, template_scale=None):
    return {"kind": "body", "creature": creature, "scale": scale, "control": "Ready",
            "kilnBody": None if kiln is None else {**kiln, "walker": walker, **({} if template_scale is None else {"templateScale": template_scale})},
            "colliderWidth": (kiln or WOLF)["colliderWidth"], "colliderHeight": (kiln or WOLF)["colliderHeight"],
            "walkerRadius": (kiln or WOLF)["walkerRadius"], "walkerHeight": (kiln or WOLF)["walkerHeight"],
            "usePathFinding": 1 if walker else 0, "flying": False, "flyingEnemy": False, "templateScale": template_scale,
            "boundsMin": [-0.4, 0, -0.8], "boundsMax": [0.4, 1.2, 0.8], "liveScale": scale}


def session(game=GAME):
    return [{"kind": "session", "game": game}] + FIXTURES


class Judge(unittest.TestCase):
    def test_a_route_through_the_measured_opening_crosses_it(self):
        f = BY["corridor-w1-h3"]
        self.assertEqual(prof.route_crossing(f, straight(f)), (True, None))

    def test_a_route_over_a_wall_or_beside_the_opening_bypasses_it(self):
        f = BY["corridor-w1-h3"]
        beside = [[f["startRoom"][0] + 0.3, FLOOR + 0.05, z, 0] for z in (3.5, 9.5, 16.0)]
        ok, why = prof.route_crossing(f, beside)
        self.assertFalse(ok)
        self.assertIn("outside the passage", why)
        over = [[p[0], FLOOR + 5.0 if 8 <= p[2] <= 11 else p[1], p[2], 0] for p in straight(f)]
        ok, why = prof.route_crossing(f, over)
        self.assertFalse(ok)
        self.assertIn("above", why)

    def test_a_clean_walk_past_the_exit_by_its_body_length_passes(self):
        f = BY["corridor-w1-h3"]
        v, why = prof.judge_walk(f, walk(f, 1, 2), prof.Body.of(body()))
        self.assertEqual(v, "pass", why)

    def test_a_stall_in_the_passage_fails(self):
        f = BY["corridor-w0.5-h3"]
        stuck = [[i * 0.1, 2.5, FLOOR + 0.02, min(7.6, 3.5 + i * 0.25)] for i in range(40)]
        v, why = prof.judge_walk(f, walk(f, 0.5, 1, outcome="Stuck", trace=stuck), prof.Body.of(body()))
        self.assertEqual(v, "fail")
        self.assertIn("Stuck", why)

    def test_a_body_wider_than_the_gap_that_goes_through_clipped(self):
        f = BY["corridor-w0.5-h3"]
        v, why = prof.judge_walk(f, walk(f, 0.5, 1), prof.Body.of(body()))   # 0.8 m wide through 0.5 m
        self.assertEqual(v, "fail")
        self.assertIn("clip", why)

    def test_a_body_pushed_into_a_wall_fails(self):
        f = BY["control-w5-open"]
        t = walk(f, 1, 2)["trace"]
        t[20] = [t[20][0], f["startRoom"][0] - 0.3, t[20][2], t[20][3]]   # outside the lane
        v, why = prof.judge_walk(f, walk(f, 1, 2, trace=t), prof.Body.of(body()))
        self.assertEqual(v, "fail")
        self.assertIn("wall", why)

    def test_a_body_taller_than_the_headroom_that_goes_under_it_clipped(self):
        f = BY["corridor-w1-h1"]
        v, why = prof.judge_walk(f, walk(f, 1, 1), prof.Body.of(body()))   # 1.4 m tall under 1 m
        self.assertEqual(v, "fail")
        self.assertIn("ceiling", why)

    def test_teleported_crossings_and_short_walks_are_inconclusive_or_failed(self):
        f = BY["control-w5-open"]
        self.assertEqual(prof.judge_walk(f, walk(f, 1, 2, catch_ups=1), prof.Body.of(body()))[0], "inconclusive")
        self.assertEqual(prof.judge_walk(f, walk(f, 1, 2, jumps=1), prof.Body.of(body()))[0], "inconclusive")
        short = [[i * 0.1, 20.5, FLOOR, 3.5 + i * 0.25] for i in range(32)]   # ends at z 11.25: not its length past 11
        v, why = prof.judge_walk(f, walk(f, 1, 2, outcome="Timeout", trace=short), prof.Body.of(body()))
        self.assertEqual(v, "fail")
        self.assertIn("past the exit", why)


def records(*extra, game=GAME):
    return session(game) + [body()] + list(extra)


class Gate(unittest.TestCase):
    def full(self, fail_narrow=False):
        """Pair 0.5/1 accepts every corridor; 1/2 refuses the 0.5 m one and the 1 m headroom; the control is walked."""
        out = []
        for f in FIXTURES:
            narrow = f["name"] == "corridor-w0.5-h3"
            low = f["name"] == "corridor-w1-h1"
            out.append(query(f, 0.5, 1))
            out.append(walk(f, 0.5, 1, outcome="Stuck" if (narrow or low) else "Arrived",
                            trace=[[i * 0.1, f["start"][0], FLOOR, min(7.5, 3.5 + i * 0.25)] for i in range(30)] if (narrow or low) else None))
            ok = not (narrow or low)
            out.append(query(f, 1, 2, accepted=ok, status="Found" if ok else "NoPath"))
            if ok:
                out.append(walk(f, 1, 2))
        return out

    def test_the_gate_picks_the_pair_with_no_untraversable_accepted_route(self):
        result = prof.decide(prof.load_records(records(*self.full())))
        (key, d), = result.items()
        self.assertEqual(key, ("game:enemy_wildbeast_wolf", 1.0, GAME))
        self.assertEqual(d["chosen"], (1, 2))
        self.assertFalse(d["pairs"][(0.5, 1)]["passes"])
        self.assertIn("corridor-w0.5-h3", d["pairs"][(0.5, 1)]["failed"])
        self.assertTrue(d["pairs"][(1, 2)]["passes"])

    def test_without_the_control_walked_no_pair_passes(self):
        recs = [r for r in self.full() if not (r["kind"] == "walk" and r["fixture"] == "control-w5-open")]
        (key, d), = prof.decide(prof.load_records(records(*recs))).items()
        self.assertIsNone(d["chosen"])
        self.assertIn("control", d["pairs"][(1, 2)]["why"])

    def test_an_unknown_query_answer_is_inconclusive_not_a_refusal(self):
        recs = [r for r in self.full() if not (r.get("fixture") == "corridor-w1-h3" and r.get("horizontalSpace") == 1)]
        recs.append(query(BY["corridor-w1-h3"], 1, 2, accepted=False, status="NotLoadedOrUnknown"))
        (key, d), = prof.decide(prof.load_records(records(*recs))).items()
        self.assertFalse(d["pairs"][(1, 2)]["passes"])
        self.assertIn("corridor-w1-h3", d["pairs"][(1, 2)]["inconclusive"])

    def test_a_fail_in_any_session_fails_the_pair(self):
        recs = records(*self.full()) + session() + [body(), query(BY["corridor-w1-h3"], 1, 2),
                                                    walk(BY["corridor-w1-h3"], 1, 2, outcome="Stuck",
                                                         trace=[[i * 0.1, 8.5, FLOOR, min(7.5, 3.5 + i * 0.25)] for i in range(30)])]
        (key, d), = prof.decide(prof.load_records(recs)).items()
        self.assertFalse(d["pairs"][(1, 2)]["passes"])

    def test_ties_go_to_the_larger_requirement_which_refuses_more_of_what_was_not_measured(self):
        out = []
        for f in FIXTURES:
            ok = f["name"] in ("corridor-w1-h3", "control-w5-open")
            for v in (2, 3):
                out.append(query(f, 1, v, accepted=ok, status="Found" if ok else "NoPath"))
                if ok:
                    out.append(walk(f, 1, v))
        (key, d), = prof.decide(prof.load_records(records(*out))).items()
        self.assertTrue(d["pairs"][(1, 2)]["passes"] and d["pairs"][(1, 3)]["passes"])
        self.assertEqual(d["chosen"], (1, 3))

    def test_a_body_the_fixtures_cannot_judge_gets_no_profile(self):
        """Wider than the widest measured gap (1 m here) or taller than the highest headroom (3 m): every pair that passes
        walks the control only, which says nothing about a gap between the two."""
        out = []
        for f in FIXTURES:
            ok = f["fixtureKind"] == "control"
            out.append(query(f, 2, 3, accepted=ok, status="Found" if ok else "NoPath"))
            if ok:
                out.append(walk(f, 2, 3))
        for kiln, word in (({**WOLF, "colliderWidth": 3.5}, "wide"), ({**WOLF, "colliderHeight": 3.5}, "tall")):
            recs = session() + [body(kiln=kiln)] + out
            (key, d), = prof.decide(prof.load_records(recs)).items()
            self.assertTrue(d["pairs"][(2, 3)]["passes"])
            self.assertIsNone(d["chosen"], word)
            self.assertIn("cannot judge", d["why"])
            self.assertIn(word, d["why"])
        (key, d), = prof.decide(prof.load_records(records(*out))).items()   # the wolf, 0.8 x 1.4 m, is judged
        self.assertEqual(d["chosen"], (2, 3))

    def test_no_game_build_no_profile(self):
        (key, d), = prof.decide(prof.load_records(records(*self.full(), game=None))).items()
        self.assertIsNone(d["chosen"])
        self.assertIn("game build", d["why"])


class Output(unittest.TestCase):
    def test_the_profile_file_is_what_Kiln_Pets_reads(self):
        result = prof.decide(prof.load_records(records(*Gate().full())))
        doc = prof.clearance(result, lab="test")
        self.assertEqual(doc["format"], 1)
        (p,) = doc["profiles"]
        self.assertEqual((p["creature"], p["scale"], p["game"], p["horizontalSpace"], p["verticalSpace"]),
                         ("game:enemy_wildbeast_wolf", 1.0, GAME, 1, 2))
        self.assertEqual(p["body"], {**WOLF, "templateScale": 1})
        self.assertEqual(p["calibration"]["passed"], ["control-w5-open", "corridor-w1-h3"])
        self.assertEqual(p["calibration"]["refused"], ["corridor-w0.5-h3", "corridor-w1-h1"])

    def test_a_creature_that_passes_no_pair_gets_no_profile_and_the_cli_writes_both_files(self):
        recs = [r for r in records(*Gate().full()) if not (r["kind"] == "walk" and r["fixture"] == "control-w5-open")]
        with tempfile.TemporaryDirectory() as d:
            runs = os.path.join(d, "runs.jsonl")
            with open(runs, "w") as fh:
                fh.write("\n".join(json.dumps(r) for r in recs) + "\n")
            rc = prof.main([runs, "--out", os.path.join(d, "c.json"), "--report", os.path.join(d, "r.md")])
            self.assertEqual(rc, 0)
            with open(os.path.join(d, "c.json")) as fh:
                self.assertEqual(json.load(fh)["profiles"], [])
            with open(os.path.join(d, "r.md")) as fh:
                report = fh.read()
            self.assertIn("game:enemy_wildbeast_wolf", report)
            self.assertIn("no pair passes", report)

    def test_existing_profiles_of_other_creatures_or_builds_are_kept_when_merging(self):
        old = {"format": 1, "profiles": [
            {"creature": "game:enemy_vukah_melee", "scale": 1, "game": GAME, "horizontalSpace": 0.5, "verticalSpace": 2, "body": WOLF},
            {"creature": "game:enemy_wildbeast_wolf", "scale": 1, "game": GAME, "horizontalSpace": 2, "verticalSpace": 3, "body": WOLF},
        ]}
        doc = prof.clearance(prof.decide(prof.load_records(records(*Gate().full()))), lab="t", merge=old)
        got = {(p["creature"], p["game"]): (p["horizontalSpace"], p["verticalSpace"]) for p in doc["profiles"]}
        self.assertEqual(got, {("game:enemy_vukah_melee", GAME): (0.5, 2), ("game:enemy_wildbeast_wolf", GAME): (1, 2)})


# ---- the review (dev32 review-pets-clearance) ----

WIDE = [   # gaps 0.5/1/2 m under 3 m, a 1 m and a 2 m ceiling over 2 m, the control
    lane("corridor-w0.5-h3", "corridor", 0.5, 3, 0),
    lane("corridor-w1-h3", "corridor", 1, 3, 6),
    lane("corridor-w2-h3", "corridor", 2, 3, 12),
    lane("corridor-w2-h1", "corridor", 2, 1, 18),
    lane("corridor-w2-h2", "corridor", 2, 2, 24),
    lane("control-w5-open", "control", 5, None, 30),
]


def sweep(fixtures, accepts, creature="game:enemy_wildbeast_wolf", scale=1):
    """Queries for pairs 0.5/2 and 2/3 over the fixtures (accepts(name, pair) says which are found) and a clean walk of
    every accepted one."""
    out = []
    for f in fixtures:
        for pair in ((0.5, 2), (2, 3)):
            ok = accepts(f["name"], pair)
            out.append(query(f, *pair, accepted=ok, status="Found" if ok else "NoPath", creature=creature, scale=scale))
            if ok:
                out.append(walk(f, *pair, creature=creature, scale=scale))
    return out


def half_metre(name, pair):
    """kiln.queries as the lab measured it: 0.5 finds 2 m gaps, not 1.5 m or less; 2 only the 5 m control; VerticalSpace v
    finds headroom of at least v."""
    f = next(x for x in WIDE + EXTRA if x["name"] == name)
    h, v = pair
    gap_ok = f["gap"] >= (2 if h == 0.5 else 5)
    head_ok = f["headroom"] is None or f["headroom"] >= v
    return gap_ok and head_ok


EXTRA = [lane("corridor-w1.5-h3", "corridor", 1.5, 3, 36), lane("corridor-w2-h1.5", "corridor", 2, 1.5, 42)]
BIG = {"walkerRadius": 0, "walkerHeight": 2, "colliderWidth": 2, "colliderHeight": 1}     # 2 m wide, 1 m tall
TALL = {"walkerRadius": 0, "walkerHeight": 2, "colliderWidth": 1, "colliderHeight": 2}    # 1 m wide, 2 m tall


class Review(unittest.TestCase):
    def decide(self, fixtures, kiln):
        recs = [{"kind": "session", "game": GAME}] + fixtures + [body(kiln=kiln)] + sweep(fixtures, half_metre)
        (key, d), = prof.decide(prof.load_records(recs)).items()
        return d

    def test_a_body_whose_numbers_Kiln_Pets_did_not_read_gets_no_profile(self):
        """No kilnBody: Kiln.Pets could not read the walker and collider, so its check could never apply the profile, and
        the judge would take a 0 m collider (no clipping is ever seen)."""
        unread = body(kiln=None)
        unread["colliderWidth"] = unread["colliderHeight"] = None
        for b in (unread, body(kiln=None)):
            recs = session() + [b] + Gate().full()
            (key, d), = prof.decide(prof.load_records(recs)).items()
            self.assertIsNone(d["chosen"])
            self.assertIn("did not read", d["why"])
            self.assertEqual(prof.clearance({key: d}, lab="t")["profiles"], [])

    def test_a_pair_that_leaves_a_gap_one_cell_narrower_than_the_body_unmeasured_is_not_chosen(self):
        """2 m wide: 0.5/2 refused 1 m and walked 2 m, but a 1.5 m gap was never measured (it might take it): the profile is
        the pair that refuses every gap narrower than the body (2/3, the control only)."""
        d = self.decide(WIDE, BIG)
        self.assertTrue(d["pairs"][(0.5, 2)]["passes"])
        self.assertIn("1.5 m gap unmeasured", d["pairs"][(0.5, 2)]["unmeasured"])
        self.assertEqual(d["chosen"], (2, 3))
        # the 1.5 m gap measured and refused: 0.5/2 vouches for it
        d = self.decide(WIDE + EXTRA, BIG)
        self.assertIsNone(d["pairs"][(0.5, 2)]["unmeasured"])
        self.assertEqual(d["chosen"], (0.5, 2))

    def test_the_same_for_a_headroom_one_cell_lower_than_the_body(self):
        d = self.decide(WIDE, TALL)        # 2 m tall: 0.5/2 refused 1 m, walked 2 m; 1.5 m never measured
        self.assertIn("1.5 m headroom unmeasured", d["pairs"][(0.5, 2)]["unmeasured"])
        self.assertNotEqual(d["chosen"], (0.5, 2))
        d = self.decide(WIDE + EXTRA, TALL)
        self.assertEqual(d["chosen"], (0.5, 2))
        # 1 m wide and 1 m tall: nothing narrower or lower than the body lies between what 0.5/2 refused and walked
        d = self.decide(WIDE, {**TALL, "colliderHeight": 1})
        self.assertEqual(d["chosen"], (0.5, 2))

    def body_records(self, creatures, kiln=WOLF, odd=False, walker=True, template_scale=None, scale=1):
        """Each creature: Gate.full() (its profile 1/2); odd: the last one stalls in the 1 m corridor at 1/2 and walks the
        control at 2/3, so its profile is 2/3."""
        recs = session()
        for c in creatures:
            recs += [body(c, scale, kiln, walker, template_scale)]
            full = Gate().full()
            if odd and c == creatures[-1]:
                full = [r for r in full if not (r["kind"] == "walk" and r["horizontalSpace"] == 1 and r["fixture"] == "corridor-w1-h3")]
                full.append(walk(BY["corridor-w1-h3"], 1, 2, outcome="Stuck",
                                 trace=[[i * 0.1, 8.5, FLOOR, min(7.5, 3.5 + i * 0.25)] for i in range(30)]))
                for f in FIXTURES:
                    ok = f["fixtureKind"] == "control"
                    full.append(query(f, 2, 3, accepted=ok, status="Found" if ok else "NoPath"))
                    if ok:
                        full.append(walk(f, 2, 3))
            for r in full:
                r["creature"], r["scale"] = c, scale
            recs += full
        return recs

    def test_three_creatures_of_one_body_with_the_same_pair_give_a_body_profile(self):
        recs = self.body_records(["game:a", "game:b", "game:c"])
        result = prof.decide(prof.load_records(recs))
        doc = prof.clearance(result, lab="t")
        bodies = [p for p in doc["profiles"] if p.get("match") == "body"]
        self.assertEqual(len(bodies), 1)
        b = bodies[0]
        self.assertNotIn("creature", b)
        self.assertEqual((b["scale"], b["game"], b["horizontalSpace"], b["verticalSpace"]), (1.0, GAME, 1, 2))
        self.assertEqual(b["body"], {**WOLF, "templateScale": 1})
        self.assertEqual(b["calibration"]["creatures"], ["game:a", "game:b", "game:c"])
        self.assertEqual(len([p for p in doc["profiles"] if p.get("creature")]), 3)   # and each creature's own
        self.assertIn("## Body profiles", prof.report(result))

    def test_no_body_profile_from_two_creatures_a_disagreement_a_non_walker_or_another_template_scale(self):
        def bodies(recs):
            return [p for p in prof.clearance(prof.decide(prof.load_records(recs)), lab="t")["profiles"] if p.get("match") == "body"]
        self.assertEqual(bodies(self.body_records(["game:a", "game:b"])), [])
        odd = prof.decide(prof.load_records(self.body_records(["game:a", "game:b", "game:c"], odd=True)))
        self.assertEqual(odd[("game:c", 1.0, GAME)]["chosen"], (2, 3))
        self.assertEqual(bodies(self.body_records(["game:a", "game:b", "game:c"], odd=True)), [])
        (g,) = prof.body_profiles(odd).values()
        self.assertIn("no pair passes and vouches for every", g["why"])
        self.assertEqual(bodies(self.body_records(["game:a", "game:b", "game:c"], walker=False)), [])
        mixed = self.body_records(["game:a", "game:b"]) + self.body_records(["game:c"], template_scale=1.3)[1 + len(FIXTURES):]
        groups = prof.body_profiles(prof.decide(prof.load_records(mixed)))
        self.assertEqual(sorted(len(g["creatures"]) for g in groups.values()), [1, 2])   # template scale 1.3: another body
        self.assertEqual(bodies(mixed), [])
        result = prof.decide(prof.load_records(self.body_records(["game:a", "game:b"])))
        (g,) = prof.body_profiles(result).values()
        self.assertIn("needs 3", g["why"])

    def test_merging_keeps_body_profiles_of_other_bodies_and_replaces_the_same_one(self):
        other = {"match": "body", "scale": 1, "game": GAME, "horizontalSpace": 0.5, "verticalSpace": 2,
                 "body": {**WOLF, "colliderWidth": 2, "templateScale": 1}}
        same = {"match": "body", "scale": 1, "game": GAME, "horizontalSpace": 2, "verticalSpace": 3, "body": {**WOLF, "templateScale": 1}}
        doc = prof.clearance(prof.decide(prof.load_records(self.body_records(["game:a", "game:b", "game:c"]))), lab="t",
                             merge={"format": 1, "profiles": [other, same]})
        bodies = sorted((p["body"]["colliderWidth"], p["horizontalSpace"]) for p in doc["profiles"] if p.get("match") == "body")
        self.assertEqual(bodies, [(0.8, 1), (2, 0.5)])


class NeverStood(unittest.TestCase):
    """PETS-3's lab session 5: Enemy_Wildlife_Bunny_SM never stood at a fixture's start (it fell through the floor and never
    grounded: PlaceFailed at all 16), so the lab measured nothing of it. Judged as "no pair passes", it was a creature of the
    1 x 2 body "without a profile" and took the body profile from 300 walking templates. A body the lab never stood up is
    not calibrated: it gets no profile and neither makes nor blocks a body profile (as a body Kiln.Pets did not read)."""

    @staticmethod
    def sunk(c):
        return [body(c)] + [{"kind": "query", "creature": c, "scale": 1, "fixture": f["name"], "error": "PlaceFailed"} for f in FIXTURES]

    def test_a_body_that_never_stood_at_a_fixture_start_is_not_calibrated_and_leaves_the_body_profile_alone(self):
        recs = Review().body_records(["game:a", "game:b", "game:c"]) + self.sunk("game:sunk")
        result = prof.decide(prof.load_records(recs))
        d = result[("game:sunk", 1.0, GAME)]
        self.assertIsNone(d["chosen"])
        self.assertIn("not calibrated", d["why"])
        self.assertIn("never stood", d["why"])
        doc = prof.clearance(result, lab="t")
        self.assertNotIn("game:sunk", [p.get("creature") for p in doc["profiles"]])
        bodies = [p for p in doc["profiles"] if p.get("match") == "body"]
        self.assertEqual(len(bodies), 1)
        self.assertEqual((bodies[0]["horizontalSpace"], bodies[0]["verticalSpace"]), (1, 2))
        self.assertEqual(bodies[0]["calibration"]["creatures"], ["game:a", "game:b", "game:c"])
        self.assertEqual(bodies[0]["calibration"]["notCalibrated"], ["game:sunk"])
        self.assertIn("never stood", prof.report(result))

    def test_it_does_not_count_toward_the_three_creatures_a_body_profile_needs(self):
        recs = Review().body_records(["game:a", "game:b"]) + self.sunk("game:sunk")
        result = prof.decide(prof.load_records(recs))
        (g,) = prof.body_profiles(result).values()
        self.assertIsNone(g["chosen"])
        self.assertIn("needs 3", g["why"])

    def test_one_that_stood_at_some_starts_and_not_at_others_still_blocks_the_body_profile(self):
        part = [r for r in Review().body_records(["game:part"])[1 + len(FIXTURES):] if r.get("fixture") != FIXTURES[0]["name"]]
        part.append({"kind": "query", "creature": "game:part", "scale": 1, "fixture": FIXTURES[0]["name"], "error": "PlaceFailed"})
        recs = Review().body_records(["game:a", "game:b", "game:c"]) + part
        result = prof.decide(prof.load_records(recs))
        d = result[("game:part", 1.0, GAME)]
        self.assertNotIn("not calibrated", d["why"] or "")
        # the fixture it did not stand at is not measured: every pair stays inconclusive there, so no profile
        self.assertIsNone(d["chosen"])
        for pair, r in d["pairs"].items():
            v, why = r["row"][FIXTURES[0]["name"]]
            self.assertEqual(v, "inconclusive", pair)
            self.assertIn("did not stand", why)
        (g,) = prof.body_profiles(result).values()
        self.assertIsNone(g["chosen"])
        self.assertIn("game:part", g["why"])


class NothingAsked(unittest.TestCase):
    """The review (dev32 review-pets-3): the lab writes a creature's body line before it asks for any route, and returns
    without one when the body's PetFollow lease never got ready (control Pending or Failed); a session that ends after a
    body line leaves the same. Nothing of that body was measured either (no route asked, no fixture start tried), yet it
    counted as a calibrated creature "without a profile" and took its body's profile away (for the 1 x 2 body: from 300
    walking templates), and in a --merge run it dropped the merged body profile too."""

    @staticmethod
    def idle(c, control="Pending"):
        b = body(c)
        b["control"] = control
        return [b]

    def test_a_body_no_route_was_asked_for_is_not_calibrated_and_leaves_the_body_profile_alone(self):
        recs = Review().body_records(["game:a", "game:b", "game:c"]) + self.idle("game:idle") + self.idle("game:failed", "Failed")
        result = prof.decide(prof.load_records(recs))
        for c in ("game:idle", "game:failed"):
            d = result[(c, 1.0, GAME)]
            self.assertIsNone(d["chosen"])
            self.assertIn("not calibrated", d["why"])
            self.assertIn("no route", d["why"])
        doc = prof.clearance(result, lab="t")
        bodies = [p for p in doc["profiles"] if p.get("match") == "body"]
        self.assertEqual(len(bodies), 1)
        self.assertEqual((bodies[0]["horizontalSpace"], bodies[0]["verticalSpace"]), (1, 2))
        self.assertEqual(bodies[0]["calibration"]["creatures"], ["game:a", "game:b", "game:c"])
        self.assertEqual(bodies[0]["calibration"]["notCalibrated"], ["game:failed", "game:idle"])

    def test_merging_a_run_that_measured_nothing_of_a_creature_keeps_its_profiles(self):
        shipped = {"match": "body", "scale": 1, "game": GAME, "horizontalSpace": 0.5, "verticalSpace": 2, "body": {**WOLF, "templateScale": 1}}
        own = {"creature": "game:idle", "scale": 1, "game": GAME, "horizontalSpace": 1, "verticalSpace": 2, "body": {**WOLF, "templateScale": 1}}
        for recs in (self.idle("game:idle"), NeverStood.sunk("game:idle")):
            doc = prof.clearance(prof.decide(prof.load_records(session() + recs)), lab="t", merge={"format": 1, "profiles": [shipped, own]})
            self.assertEqual(doc["profiles"], [own, shipped])


class MergeFew(unittest.TestCase):
    """The review (dev32 review-pets-3): --merge with the shipped file and a run that calibrated one or two creatures of a
    body Kiln already ships a body profile for. Too few for a body profile of their own, they made a group without a
    pair, and that group replaced the merged body profile: one new 1 x 2 creature calibrated and merged took the 1 x 2
    body profile from 300 templates. Creatures that agree with the merged body profile keep it; one that chose another
    pair (or none) contradicts it, and it goes."""

    SHIPPED = {"match": "body", "scale": 1, "game": GAME, "horizontalSpace": 1, "verticalSpace": 2, "body": {**WOLF, "templateScale": 1}}

    def merged(self, recs):
        doc = prof.clearance(prof.decide(prof.load_records(recs)), lab="t", merge={"format": 1, "profiles": [self.SHIPPED]})
        return [p for p in doc["profiles"] if p.get("match") == "body"]

    def test_one_or_two_creatures_that_agree_with_a_merged_body_profile_keep_it(self):
        self.assertEqual(self.merged(Review().body_records(["game:new"])), [self.SHIPPED])
        self.assertEqual(self.merged(Review().body_records(["game:new", "game:newer"])), [self.SHIPPED])

    def test_one_that_chose_another_pair_or_none_drops_it(self):
        self.assertEqual(self.merged(Review().body_records(["game:odd"], odd=True)), [])      # 2/3, not 1/2
        none = [r for r in Review().body_records(["game:none"]) if not (r["kind"] == "walk" and r["fixture"] == "control-w5-open")]
        self.assertEqual(self.merged(none), [])                                               # no pair passes
        self.assertEqual(self.merged(Review().body_records(["game:a", "game:b"], walker=False)), [])   # not walkers

    def test_three_that_agree_still_write_their_own(self):
        (b,) = self.merged(Review().body_records(["game:a", "game:b", "game:c"]))
        self.assertEqual(b["calibration"]["creatures"], ["game:a", "game:b", "game:c"])



# ---- PETS-4: low ceilings and narrow gaps (owner 11-28) ----

LOW = [   # the PETS-4 course: gaps 0.5/1/2 m with 0.5/1/1.5/2/3 m of headroom, the 1.5 m gap under 3 m, the control
    lane(f"corridor-w{g:g}-h{h:g}", "corridor", g, h, 6.0 * i)
    for i, (g, h) in enumerate([(g, h) for g in (0.5, 1, 2) for h in (0.5, 1, 1.5, 2, 3)] + [(1.5, 3)])
] + [lane("control-w5-open", "control", 5, None, 6.0 * 16)]
CAT = {"walkerRadius": 0, "walkerHeight": 2, "colliderWidth": 0.35, "colliderHeight": 0.8}
DOG = {"walkerRadius": 0, "walkerHeight": 2, "colliderWidth": 0.4, "colliderHeight": 1.2}
BEAST = {"walkerRadius": 0, "walkerHeight": 2, "colliderWidth": 1, "colliderHeight": 1}
LOW_PAIRS = [(h, v) for h in (0, 0.5) for v in (1, 1.5, 2)]


def finds(f, pair):
    """kiln.queries as the lab measured it: HorizontalSpace 0 finds gaps of 1 m or more (never 0.5 m: PETS-4's session 1),
    0.5 gaps of 1.5 m or more, 1 and 2 only the 5 m control; VerticalSpace v finds headroom of at least v."""
    h, v = pair
    need = {0: 1, 0.5: 1.5}.get(h, 5)
    return f["gap"] >= need and (f["headroom"] is None or f["headroom"] >= v)


def low_sweep(creature, kiln, fixtures=LOW, pairs=LOW_PAIRS, flake=None, scale=1):
    """A session over the low course: the body, a query for every pair at every fixture and a walk of every accepted one
    (straight through the passage's centre: the judge sees a body too wide or too tall clip). flake(name, pair): that
    walk was teleported (inconclusive)."""
    out = [body(creature, scale, kiln)]
    for f in fixtures:
        for pair in pairs:
            ok = finds(f, pair)
            out.append(query(f, *pair, accepted=ok, status="Found" if ok else "NoPath", creature=creature, scale=scale))
            if ok:
                out.append(walk(f, *pair, creature=creature, scale=scale, catch_ups=1 if flake and flake(f["name"], pair) else 0))
    return out


def low_records(*sweeps):
    recs = [{"kind": "session", "game": GAME}] + LOW
    for s in sweeps:
        recs += s
    return recs


class LowCourse(unittest.TestCase):
    """The judgement over the low course needs no new rule: VerticalSpace 1 vouches for a body under 1 m once the course
    measured a 0.5 m headroom it refused, and HorizontalSpace 0 for a body narrower than 0.5 m (no whole-cell gap is
    narrower than it). Characterisation of the existing rules on the PETS-4 course."""

    def test_a_cat_gets_horizontal_0_and_vertical_1_on_the_low_course(self):
        (key, d), = prof.decide(prof.load_records(low_records(low_sweep("game:cat", CAT)))).items()
        self.assertEqual(d["chosen"], (0, 1))
        self.assertIn("corridor-w1-h1", d["pairs"][(0, 1)]["passed"])
        self.assertIn("corridor-w0.5-h3", d["pairs"][(0, 1)]["refused"])
        self.assertIn("corridor-w2-h0.5", d["pairs"][(0, 1)]["refused"])

    def test_without_the_half_metre_ceiling_vertical_1_does_not_vouch(self):
        course = [f for f in LOW if f["headroom"] != 0.5]
        (key, d), = prof.decide(prof.load_records([{"kind": "session", "game": GAME}] + course +
                                                  low_sweep("game:cat", CAT, course))).items()
        self.assertIn("0.5 m headroom unmeasured", d["pairs"][(0, 1)]["unmeasured"])
        self.assertEqual(d["chosen"], (0, 1.5))

    def test_a_dog_gets_vertical_1_5(self):
        (key, d), = prof.decide(prof.load_records(low_records(low_sweep("game:dog", DOG)))).items()
        self.assertEqual(d["chosen"], (0, 1.5))
        self.assertFalse(d["pairs"][(0, 1)]["passes"])   # 1.2 m tall under 1 m

    def test_a_one_metre_body_vouches_for_horizontal_0_and_its_walk_through_the_one_metre_gap_decides(self):
        """HorizontalSpace 0 refuses the 0.5 m gap, the only whole-cell gap narrower than a 1 m body, so 0 vouches for it;
        the 1 m corridor then passes only when the body went through it without its collider meeting a wall."""
        (key, d), = prof.decide(prof.load_records(low_records(low_sweep("game:beast", BEAST)))).items()
        self.assertIsNone(d["pairs"][(0, 2)]["unmeasured"])
        self.assertEqual(d["chosen"][0], 0)
        drift = low_sweep("game:beast", BEAST)
        for r in drift:   # 0.2 m off the 1 m corridor's centre line: 0.3 m from a wall with a 0.5 m radius
            if r["kind"] == "walk" and r["fixture"].startswith("corridor-w1-"):
                r["trace"] = [[t, x + 0.2, y, z] for t, x, y, z in r["trace"]]
        (key, d), = prof.decide(prof.load_records(low_records(drift))).items()
        self.assertIn("corridor-w1-h3", d["pairs"][(0, 2)]["failed"])
        self.assertEqual(d["chosen"][0], 0.5)


class BestCommonPair(unittest.TestCase):
    """PETS-4: a body profile was written only when every calibrated creature of the body chose the same pair. Re-measured
    over more pairs, one creature whose best pair stayed inconclusive (one teleported walk) chose the next one down, and
    the body lost its profile altogether: the 3 cat placement helpers would catch up only. The body profile is now the
    best pair that passes and vouches for every calibrated creature of the body (when they agree, the pair they chose)."""

    def test_one_creature_short_of_the_best_pair_gives_the_body_the_best_pair_they_all_pass(self):
        flaky = low_sweep("game:c3", CAT, flake=lambda name, pair: name == "corridor-w1-h1" and pair == (0, 1))
        result = prof.decide(prof.load_records(low_records(low_sweep("game:c1", CAT), low_sweep("game:c2", CAT), flaky)))
        self.assertEqual(result[("game:c1", 1.0, GAME)]["chosen"], (0, 1))
        self.assertEqual(result[("game:c3", 1.0, GAME)]["chosen"], (0, 1.5))   # the most fixtures walked without 0/1
        (g,) = prof.body_profiles(result).values()
        self.assertEqual(g["chosen"], (0, 1.5), g["why"])
        (b,) = [p for p in prof.clearance(result, lab="t")["profiles"] if p.get("match") == "body"]
        self.assertEqual((b["horizontalSpace"], b["verticalSpace"]), (0, 1.5))
        self.assertEqual(b["calibration"]["creatures"], ["game:c1", "game:c2", "game:c3"])

    def test_the_evidence_says_how_a_body_pair_was_chosen_when_its_creatures_disagreed(self):
        """Review of PETS-4: the body profile's calibration rule said every creature "chose this pair" when they had chosen
        three (the shipped 1 x 1 body at scale 1.5: 0.5/2, 0.5/3 and 2/3 for 2/3). It names the rule and each one's own
        pair then; creatures that agreed keep the old sentence. Report and file say the same."""
        flaky = low_sweep("game:c3", CAT, flake=lambda name, pair: name == "corridor-w1-h1" and pair == (0, 1))
        result = prof.decide(prof.load_records(low_records(low_sweep("game:c1", CAT), low_sweep("game:c2", CAT), flaky)))
        (b,) = [p for p in prof.clearance(result, lab="t")["profiles"] if p.get("match") == "body"]
        rule = b["calibration"]["rule"]
        self.assertNotIn("chose this pair", rule)
        self.assertIn("best pair", rule)
        for own in ("game:c1 0/1", "game:c2 0/1", "game:c3 0/1.5"):
            self.assertIn(own, rule)
        self.assertNotIn("every one with the same pair", prof.report(result))
        agree = prof.decide(prof.load_records(low_records(*(low_sweep(c, CAT) for c in ("game:c1", "game:c2", "game:c3")))))
        (a,) = [p for p in prof.clearance(agree, lab="t")["profiles"] if p.get("match") == "body"]
        self.assertEqual(a["calibration"]["rule"],
                         "every one of the 3 walking creatures of this body calibrated at this scale on this build chose this pair")

    def test_agreeing_creatures_keep_the_pair_they_chose(self):
        result = prof.decide(prof.load_records(low_records(*(low_sweep(c, CAT) for c in ("game:c1", "game:c2", "game:c3")))))
        (g,) = prof.body_profiles(result).values()
        self.assertEqual(g["chosen"], (0, 1))

    def test_no_pair_every_one_passes_or_one_without_a_profile_gives_none(self):
        odd = prof.decide(prof.load_records(Review().body_records(["game:a", "game:b", "game:c"], odd=True)))
        (g,) = prof.body_profiles(odd).values()
        self.assertIsNone(g["chosen"])
        self.assertIn("game:c 2/3", g["why"])

    def test_merging_two_creatures_that_pass_the_merged_body_pair_keeps_it_even_when_they_chose_a_better_one(self):
        shipped = {"match": "body", "scale": 1, "game": GAME, "horizontalSpace": 0.5, "verticalSpace": 2, "body": {**CAT, "templateScale": 1}}
        result = prof.decide(prof.load_records(low_records(low_sweep("game:c1", CAT), low_sweep("game:c2", CAT))))
        self.assertEqual(result[("game:c1", 1.0, GAME)]["chosen"], (0, 1))
        doc = prof.clearance(result, lab="t", merge={"format": 1, "profiles": [shipped]})
        self.assertEqual([p for p in doc["profiles"] if p.get("match") == "body"], [shipped])


class GameIdCase(unittest.TestCase):
    """Review of PETS-4: Kiln.Pets matches a game creature's id whatever its case (PetClearance.SameCreature), the lab writes
    the id as the plan typed it, and a template name copied from the game is mixed case (Animal_Wildlife_Cat_01_black_AG2).
    profiles.py keyed creatures case-sensitively, so one creature under two spellings was two creatures."""

    SHIPPED = {"creature": "game:cat", "scale": 1, "game": GAME, "horizontalSpace": 0, "verticalSpace": 1,
               "body": {**CAT, "templateScale": 1}}

    def test_a_worse_profile_under_another_spelling_replaces_the_merged_one_and_against_names_it(self):
        """--merge kept the shipped game:cat beside the run's game:Cat, and Kiln applied the first of the two in the file
        (game:Cat sorts first): a worse pair --against compared with the kept copy and called the same."""
        run = low_sweep("game:Cat", CAT, pairs=[(0.5, 1), (0.5, 1.5), (0.5, 2)])
        result = prof.decide(prof.load_records(low_records(run)))
        shipped = {"format": 1, "profiles": [self.SHIPPED]}
        doc = prof.clearance(result, lab="t", merge=shipped)
        cats = [p for p in doc["profiles"] if (p.get("creature") or "").lower() == "game:cat"]
        self.assertEqual(len(cats), 1, cats)
        self.assertEqual((cats[0]["horizontalSpace"], cats[0]["verticalSpace"]), (0.5, 1))
        c = prof.against(shipped, doc)
        self.assertEqual([k for k, _, _ in c["worse"]], [("game:cat", 1.0, GAME)])
        # the same pair under another spelling is the same profile, not one gone and one new
        same = {"format": 1, "profiles": [{**self.SHIPPED, "creature": "game:CAT"}]}
        self.assertEqual(prof.against(shipped, same), {"better": [], "worse": [], "gone": [], "same": 1})

    def test_one_creature_under_three_spellings_is_one_creature_toward_a_body_profile(self):
        """Three sweeps of game:cat, game:Cat and game:CAT made a body profile for every template of the body from one
        creature's evidence (a body profile needs three creatures)."""
        result = prof.decide(prof.load_records(low_records(*(low_sweep(c, CAT) for c in ("game:cat", "game:Cat", "game:CAT")))))
        self.assertEqual(list(result), [("game:cat", 1.0, GAME)])
        self.assertEqual(result[("game:cat", 1.0, GAME)]["chosen"], (0, 1))
        self.assertEqual([p for p in prof.clearance(result, lab="t")["profiles"] if p.get("match") == "body"], [])
        # a mod's creature block id matches exactly in Kiln.Pets: two spellings stay two creatures
        mods = prof.decide(prof.load_records(low_records(low_sweep("mod-a:cat", CAT), low_sweep("mod-a:Cat", CAT))))
        self.assertEqual(sorted(k[0] for k in mods), ["mod-a:Cat", "mod-a:cat"])


class Against(unittest.TestCase):
    """PETS-4 (owner): existing profiles never get worse. --against <the shipped file> names every profile of it the new file
    drops (gone) or gives a larger HorizontalSpace or VerticalSpace (worse: it refuses a route the old one walked), and
    the CLI fails then, after writing its files."""

    OLD = {"format": 1, "profiles": [
        {"creature": "game:cat", "scale": 1, "game": GAME, "horizontalSpace": 0.5, "verticalSpace": 2, "body": {**CAT, "templateScale": 1}},
        {"creature": "game:dog", "scale": 1, "game": GAME, "horizontalSpace": 0.5, "verticalSpace": 2, "body": {**DOG, "templateScale": 1}},
        {"match": "body", "scale": 1, "game": GAME, "horizontalSpace": 0.5, "verticalSpace": 2, "body": {**CAT, "templateScale": 1}},
    ]}

    def test_better_same_worse_and_gone(self):
        new = {"format": 1, "profiles": [
            {**self.OLD["profiles"][0], "horizontalSpace": 0, "verticalSpace": 1},
            {**self.OLD["profiles"][1], "horizontalSpace": 0, "verticalSpace": 3},
        ]}
        c = prof.against(self.OLD, new)
        self.assertEqual([k for k, _, _ in c["better"]], [("game:cat", 1.0, GAME)])
        self.assertEqual([k for k, _, _ in c["worse"]], [("game:dog", 1.0, GAME)])
        self.assertEqual(len(c["gone"]), 1)
        self.assertEqual(c["gone"][0][0][0], "body")
        self.assertEqual(prof.against(self.OLD, self.OLD), {"better": [], "worse": [], "gone": [], "same": 3})

    def test_the_cli_fails_on_a_worse_or_gone_profile_and_passes_otherwise(self):
        with tempfile.TemporaryDirectory() as d:
            runs = os.path.join(d, "runs.jsonl")
            with open(runs, "w") as fh:
                fh.write("\n".join(json.dumps(r) for r in low_records(low_sweep("game:cat", CAT))) + "\n")
            old = os.path.join(d, "old.json")
            with open(old, "w") as fh:
                json.dump({"format": 1, "profiles": [self.OLD["profiles"][0]]}, fh)
            self.assertEqual(prof.main([runs, "--out", os.path.join(d, "c.json"), "--against", old]), 0)
            with open(old, "w") as fh:
                json.dump(self.OLD, fh)
            self.assertEqual(prof.main([runs, "--out", os.path.join(d, "c.json"), "--against", old]), 1)
            self.assertTrue(os.path.isfile(os.path.join(d, "c.json")))


if __name__ == "__main__":
    unittest.main()
