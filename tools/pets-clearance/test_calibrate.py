#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# tools/pets-clearance/calibrate.sh run, without a game: a fake lab folder (KILN_LABS), a start command that starts nothing.
#   python3 -I tools/pets-clearance/test_calibrate.py
import json
import os
import subprocess
import sys
import tempfile
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "calibrate.sh")
LAB = "test-calibrate-fake"


class Run(unittest.TestCase):
    def test_a_lab_server_that_is_not_running_ends_the_wait_at_once(self):
        """A server that ended (crashed, or never came up) must not hold the shared lab lock until the timeout."""
        with tempfile.TemporaryDirectory() as d:
            labs = os.path.join(d, "labs")
            mod = os.path.join(labs, LAB, "kiln", "mods", "pets-clearance-lab")
            os.makedirs(mod)
            open(os.path.join(mod, "PetsClearanceLab.dll"), "wb").close()
            env = {**os.environ, "KILN_LABS": labs, "KILN_LABSTART": "true"}
            t0 = time.monotonic()
            p = subprocess.run(["bash", SCRIPT, "run", "--lab", LAB, "--out", os.path.join(d, "out"), "--timeout", "40"],
                               env=env, capture_output=True, text=True, timeout=120)
            took = time.monotonic() - t0
            self.assertNotEqual(p.returncode, 0, p.stdout + p.stderr)
            self.assertLess(took, 30, p.stderr)
            self.assertIn("lab server stopped", p.stderr)
            self.assertTrue(os.path.isdir(os.path.join(d, "out")))


def plan_run(d, *args):
    """calibrate.sh plan into a fake, stopped lab (a lab folder, no server): the plan.json it wrote, and the process."""
    labs = os.path.join(d, "labs")
    os.makedirs(os.path.join(labs, LAB), exist_ok=True)
    env = {**os.environ, "KILN_LABS": labs}
    p = subprocess.run(["bash", SCRIPT, "plan", "--lab", LAB, *args], env=env, capture_output=True, text=True, timeout=60)
    path = os.path.join(labs, LAB, "kiln", "data", "pets-clearance-lab", "plan.json")
    plan = None
    if os.path.isfile(path):
        with open(path) as fh:
            plan = json.load(fh)
    return p, plan


class Plan(unittest.TestCase):
    """PETS-4 (owner 11-28): low ceilings and narrow gaps. The sweep is a choice of the session (HorizontalSpace 0 for the
    narrow bodies, VerticalSpace 1.5 for the bodies between 1 and 1.5 m), and a plan can be written into a stopped lab
    without rebuilding anything (one plan per session)."""

    def test_the_default_sweep_includes_horizontal_0_and_vertical_1_5(self):
        """HorizontalSpace 0 (the game's own for most bodies) is the only pair that can find a 1 m gap; VerticalSpace 1.5 the
        only one that walks a 1 to 1.5 m tall body under a 1.5 m ceiling."""
        with tempfile.TemporaryDirectory() as d:
            p, plan = plan_run(d, "--creature", "game:a")
            self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
            self.assertEqual(plan["horizontal"], [0, 0.5, 1, 2])
            self.assertEqual(plan["vertical"], [1, 1.5, 2, 3])
            self.assertEqual(plan["creatures"], [{"id": "game:a", "scale": 1.0}])
            self.assertIsNone(plan["fixtures"])

    def test_a_session_chooses_its_pairs_and_fixtures(self):
        with tempfile.TemporaryDirectory() as d:
            p, plan = plan_run(d, "--creature", "game:cat@1", "--creature", "game:dog@1.5", "--horizontal", "0,0.5",
                               "--vertical", "1,1.5,2", "--fixtures", "corridor-w2-h0.5,corridor-w1-h1.5,control-w5-open", "--no-native")
            self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
            self.assertEqual(plan["horizontal"], [0, 0.5])
            self.assertEqual(plan["vertical"], [1, 1.5, 2])
            self.assertEqual(plan["fixtures"], ["corridor-w2-h0.5", "corridor-w1-h1.5", "control-w5-open"])
            self.assertEqual(plan["creatures"], [{"id": "game:cat", "scale": 1.0}, {"id": "game:dog", "scale": 1.5}])
            self.assertFalse(plan["native"])
            self.assertIn("2 creature(s)", p.stdout)

    def test_a_pair_that_is_no_number_of_metres_from_0_to_16_is_refused_and_no_plan_is_written(self):
        """kiln.queries takes 0 to 16 m (half metres, rounded up); a typo must not reach a whole lab session."""
        for bad in (("--horizontal", "0,x"), ("--vertical", "-1"), ("--vertical", "17"), ("--horizontal", ""), ("--vertical", "1,,2")):
            with tempfile.TemporaryDirectory() as d:
                p, plan = plan_run(d, *bad)
                self.assertEqual(p.returncode, 2, (bad, p.stdout, p.stderr))
                self.assertIsNone(plan, bad)
                self.assertIn("metres", p.stderr, bad)

    def test_plan_needs_the_lab(self):
        with tempfile.TemporaryDirectory() as d:
            env = {**os.environ, "KILN_LABS": os.path.join(d, "labs")}
            p = subprocess.run(["bash", SCRIPT, "plan", "--lab", LAB], env=env, capture_output=True, text=True, timeout=60)
            self.assertNotEqual(p.returncode, 0)
            self.assertIn("no lab", p.stderr)


if __name__ == "__main__":
    sys.exit(unittest.main())
