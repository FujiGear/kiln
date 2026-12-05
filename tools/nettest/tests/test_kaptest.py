#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Offline regressions from the 32.18 KAP log; no socket or game is started."""
import importlib.util
import io
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest import mock

spec = importlib.util.spec_from_file_location("kaptest", Path(__file__).resolve().parents[1] / "kaptest.py")
kaptest = importlib.util.module_from_spec(spec)
spec.loader.exec_module(kaptest)


class Peer:
    def __init__(self, *args):
        self.hello = {"t": "hello", "proto": "kap/1", "nonce": "0" * 64,
                      "auth": ["hmac-sha256"], "server": {"id": "offline"}}
        self.ready = {"t": "ready", "_macok": True, "ops": ["status", "ping", "players"],
                      "topics": ["state", "log", "metrics", "spawners", "raids", "tally"],
                      "limits": {"maxFrame": 16 << 20, "maxClientFrame": 1 << 20, "inflight": 64}}
        self.pending, self.replies, self.sent = [], [], []
        self.active, self.seq, self.now = set(), 0, 0.0

    def handshake(self):
        return self.ready

    def call(self, op, args=None):
        return {"t": "res", "ok": True, "op": op, "data": {"pong": True}}

    def send(self, frame):
        self.sent.append(frame)
        if frame["t"] in ("sub", "unsub"):
            if frame["t"] == "sub":
                self.active.add(frame["topic"])
            else:
                self.active.discard(frame["topic"])
            self.replies.append({"t": "res", "id": frame["id"], "ok": True})
        elif 1000 <= frame["id"] < 1070:
            self.replies.append({"t": "res", "id": frame["id"], "ok": frame["id"] < 1064,
                                 "code": None if frame["id"] < 1064 else "busy"})
        else:  # separately sent requests may finish before the next send: no duplicate is in flight
            self.replies.append({"t": "res", "id": frame["id"], "ok": True})

    def send_many(self, frames):
        self.sent.extend(frames)
        self.replies.append({"t": "res", "id": frames[0]["id"], "ok": True})
        self.replies.extend({"t": "error", "id": f["id"], "code": "bad_frame"} for f in frames[1:])

    def read_until(self, pred, timeout=10):
        for i, frame in enumerate(self.replies):
            if pred(frame):
                return self.replies.pop(i)
        if "state" in self.active:
            frame = {"t": "push", "topic": "state", "seq": self.seq + 1, "data": {"clock": self.now}}
            if pred(frame):
                self.seq += 1
                self.now += 0.42  # 25 steps at the hosted/active world's 60 Hz, as in the lab log
                return frame
        if "log" in self.active:
            frame = {"t": "push", "topic": "log", "data": {"lines": ["command failed: line required"]}}
            if pred(frame):
                return frame
        self.now += timeout
        return None

    def read(self):
        return {"t": "error", "code": "busy"}

    def closed(self):
        return True

    def close(self):
        pass


class Offline(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.suite = kaptest.Suite.__new__(kaptest.Suite)
        self.suite.lab = Path(self.tmp.name)
        state = self.suite.lab / "shroudforge/exports/emberwatch/state.json"
        state.parent.mkdir(parents=True)
        state.write_text('{"clock": 0}')
        self.suite.token_file = self.suite.lab / "admin-token"
        self.suite.token_file.write_text("00" * 32)
        self.suite.endpoint, self.suite.port = {"server": {"id": "offline"}}, 1234
        self.results = {}
        self.suite.check = lambda name, ok, detail="": self.results.update({name: (ok, detail)})

    def assert_checks_pass(self):
        self.assertTrue(self.results)
        self.assertEqual({name: detail for name, (ok, detail) in self.results.items() if not ok}, {})

    def test_ready_accepts_current_advertised_topics(self):
        with mock.patch.object(kaptest, "Kap", Peer):
            self.suite.t_handshake()
        self.assert_checks_pass()

    def test_ready_rejects_each_missing_required_topic(self):
        for topic in Peer().ready["topics"]:
            with self.subTest(topic=topic):
                peer = Peer()
                peer.ready["topics"].remove(topic)
                with mock.patch.object(kaptest, "Kap", return_value=peer):
                    self.suite.t_handshake()
                self.assertFalse(self.results["handshake.ready"][0], topic)

    def test_ready_accepts_additional_topics(self):
        peer = Peer()
        peer.ready["topics"].append("future-topic")
        with mock.patch.object(kaptest, "Kap", return_value=peer):
            self.suite.t_handshake()
        self.assert_checks_pass()

    def test_ready_rejects_bad_mac_and_wrong_limits(self):
        for field, value in (("_macok", False), ("maxFrame", 8 << 20),
                             ("maxClientFrame", 2 << 20), ("inflight", 65)):
            with self.subTest(field=field):
                peer = Peer()
                target = peer.ready if field == "_macok" else peer.ready["limits"]
                target[field] = value
                with mock.patch.object(kaptest, "Kap", return_value=peer):
                    self.suite.t_handshake()
                self.assertFalse(self.results["handshake.ready"][0], field)

    def test_handshake_detects_broken_wire_mac(self):
        peer = kaptest.Kap.__new__(kaptest.Kap)
        peer.token = b"offline-token"
        peer.send = mock.Mock()
        peer.read = mock.Mock(side_effect=[Peer().hello, {"t": "ready", "mac": "0" * 64}])
        self.assertFalse(peer.handshake()["_macok"])

    def test_state_pushes_follow_steps_not_one_second(self):
        peer = Peer()
        self.suite.kap = lambda: peer
        with mock.patch.object(kaptest.time, "time", lambda: peer.now):
            self.suite.t_push()
        self.assert_checks_pass()

    def test_duplicate_id_uses_batched_read_only_requests_not_a_test_mod(self):
        peers = []
        def connect():
            peers.append(Peer())
            return peers[-1]
        self.suite.kap = connect
        with mock.patch.object(kaptest, "Kap", Peer):
            self.suite.t_limits()
        self.assert_checks_pass()
        duplicate = [f for f in peers[0].sent if f["id"] >= 2000]
        self.assertGreater(len(duplicate), 1)
        self.assertTrue(all(f["op"] == "ping" for f in duplicate))

    def test_duplicate_check_skips_when_no_ids_were_in_flight_together(self):
        def connect():
            peer = Peer()
            peer.send_many = lambda frames: [peer.send(f) for f in frames]
            return peer
        self.suite.kap = connect
        output = io.StringIO()
        with mock.patch.object(kaptest, "Kap", Peer), mock.patch("sys.stdout", output):
            self.suite.t_limits()
        self.assert_checks_pass()
        self.assertIn("SKIP limits.duplicate-id", output.getvalue())

    def test_request_batch_is_one_write_of_complete_kap_frames(self):
        peer = kaptest.Kap.__new__(kaptest.Kap)
        peer.s = mock.Mock()
        frames = [{"t": "req", "id": 2000, "op": "ping", "args": {}}] * 16
        peer.send_many(frames)
        peer.s.sendall.assert_called_once()
        wire = peer.s.sendall.call_args.args[0]
        decoded = []
        while wire:
            size = struct.unpack("<I", wire[:4])[0]
            decoded.append(json.loads(wire[4:4 + size]))
            wire = wire[4 + size:]
        self.assertEqual(decoded, frames)

    def test_comparison_ignores_only_the_ops_live_fields(self):
        samples = [
            ("server_stats", {"uptimeSeconds": 93.2, "kilnVersion": "test"},
             {"uptimeSeconds": 93.3, "kilnVersion": "test"}, "kilnVersion"),
            ("enemies", {"catalog": [{"guid": "wolf", "name": "Wolf", "seen": 1}], "total": 1},
             {"catalog": [{"guid": "wolf", "name": "Wolf", "seen": 2}], "total": 2}, "catalog"),
            ("repl_stats", {"on": True, "started": True, "rows": [{"peer": 1, "channel": "world", "frames": 1}]},
             {"on": True, "started": False, "rows": [{"peer": 1, "channel": "world", "frames": 2}]}, "on"),
        ]
        for op, a, b, stable in samples:
            with self.subTest(op=op):
                norm = lambda data: kaptest.normalize({"ok": True, "op": op, "data": data}, op=op)
                self.assertIsNone(kaptest.first_diff(norm(a), norm(b)))
                b[stable] = "a real transport difference"
                self.assertIsNotNone(kaptest.first_diff(norm(a), norm(b)))
        # These names are not globally volatile: a different op still compares them.
        self.assertNotEqual(kaptest.normalize({"seen": 1}), kaptest.normalize({"seen": 2}))


if __name__ == "__main__":
    unittest.main()
