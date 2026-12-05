#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Offline client status checks; all Steam paths belong to temporary fixtures."""
import ctypes
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

SCRIPT = Path(__file__).resolve().parents[1] / "client.sh"


class Status(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.home = Path(self.tmp.name)
        self.client = self.home / "lab/client"
        self.client.mkdir(parents=True)
        (self.client / "enshrouded.exe").write_bytes(b"offline fixture, never executed")
        self.owner = self.home / ".local/share/Steam"
        self.config(self.owner, "OWNER_OPTIONS_MUST_NOT_BE_READ")
        self.lab = self.home / "lab/steam"
        self.config(self.lab, "LAB_OPTIONS")

    def config(self, root, options):
        target = root / "userdata/123/config/localconfig.vdf"
        target.parent.mkdir(parents=True)
        target.write_text('"1203620" { "LaunchOptions" "' + options + '" }')

    def status(self, steam=None):
        env = dict(os.environ, HOME=str(self.home))
        env.pop("STEAM_ROOT", None)
        env.pop("KILN_CLIENT_BACKUPS", None)
        if steam is not None:
            env["STEAM_ROOT"] = str(steam)
        r = subprocess.run(["bash", str(SCRIPT), "status", "--dir", str(self.client)],
                           env=env, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        return r.stdout

    def test_no_lab_steam_root_skips_launch_options(self):
        text = self.status()
        self.assertNotIn("OWNER_OPTIONS", text)
        self.assertIn("skipped", text)

    def test_explicit_owner_steam_root_is_not_read(self):
        text = self.status(self.owner)
        self.assertNotIn("OWNER_OPTIONS", text)
        self.assertIn("skipped", text)

    def test_only_explicit_lab_config_is_read(self):
        text = self.status(self.lab)
        self.assertIn("LAB_OPTIONS", text)
        self.assertNotIn("OWNER_OPTIONS", text)

    def test_steam_root_alias_to_owner_is_not_read(self):
        alias = self.home / "steam-alias"
        alias.symlink_to(self.owner, target_is_directory=True)
        self.assertNotIn("OWNER_OPTIONS", self.status(alias))

    def test_lab_userdata_alias_to_owner_is_not_read(self):
        alias = self.home / "lab/alias"
        alias.mkdir()
        (alias / "userdata").symlink_to(self.owner / "userdata", target_is_directory=True)
        # Reject this alias before globbing account directories, not just before opening localconfig.vdf.
        libc = ctypes.CDLL(None, use_errno=True)
        fd = libc.inotify_init1(os.O_NONBLOCK | os.O_CLOEXEC)
        self.assertGreaterEqual(fd, 0)
        self.addCleanup(os.close, fd)
        self.assertGreaterEqual(libc.inotify_add_watch(fd, os.fsencode(self.owner / "userdata"), 0x20), 0)  # IN_OPEN
        self.assertNotIn("OWNER_OPTIONS", self.status(alias))
        try:
            opened = os.read(fd, 4096)
        except BlockingIOError:
            opened = b""
        self.assertEqual(opened, b"", "status opened the owner's userdata directory through a lab alias")


if __name__ == "__main__":
    unittest.main()
