#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Kiln's server windows without a client: fake Kiln peers on kiln.net's lab transport (tools/nettest).

Speaks kiln:server-ui v1 (docs/kiln/services/server-ui.md; Kiln.Blocks ServerUi/ServerUiWire.cs) against the
server-ui-test mod (ServerUiTestMod.cs), with its own HPKE (RFC 9180 mode_base, DHKEM(X25519, HKDF-SHA256) / HKDF-SHA256 /
ChaCha20-Poly1305) over Python's cryptography (OpenSSL): an independent implementation of the seal Kiln opens. A lab peer
has no player: over "server-ui-test:ctl" it asks the mod to stand a synthetic entity and Steam id in for it.
Needs "labPort" in kiln/config/network.json.

    uisrvnet.py --port P

Peers: A (entity 900, the window's viewer), B (entity 901: Visible refuses it), N (never bound: no player, no hello).
"""
import argparse
import base64
import hashlib
import hmac
import json
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools", "nettest"))
import nettest as nt  # noqa: E402
from cryptography.hazmat.primitives import serialization  # noqa: E402
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey  # noqa: E402
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305  # noqa: E402

UI, CTL = "kiln:server-ui", "server-ui-test:ctl"
HELLO, HELLOACK, LIST, OPEN, CLOSE, PAGE, SUBMIT, REPLY, HINT = range(9)   # registration order (ServerUiWire)
CTLREQ, CTLREPLY = range(2)
WINDOW = "server-ui-test/lab"
SECRET = "lab-secret-correct-horse"      # sealed to the server; only its SHA-256 goes over the control channel
STEAM_A, STEAM_B = 76561190000000900, 76561190000000901

# ---- HPKE base mode, the one suite -------------------------------------------------------------------------------------


def _ext(salt, ikm):
    return hmac.new(salt or b"\0" * 32, ikm, hashlib.sha256).digest()


def _exp(prk, info, n):
    out, t, i = b"", b"", 1
    while len(out) < n:
        t = hmac.new(prk, t + info + bytes([i]), hashlib.sha256).digest()
        out += t
        i += 1
    return out[:n]


KEM = b"KEM\x00\x20"
SUITE = b"HPKE\x00\x20\x00\x01\x00\x03"


def _lext(sid, salt, label, ikm):
    return _ext(salt, b"HPKE-v1" + sid + label + ikm)


def _lexp(sid, prk, label, info, n):
    return _exp(prk, struct.pack(">H", n) + b"HPKE-v1" + sid + label + info, n)


def raw(pub):
    return pub.public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)


def seal(pkr, info, aad, pt):
    ske = X25519PrivateKey.generate()
    enc = raw(ske.public_key())
    dh = ske.exchange(X25519PublicKey.from_public_bytes(pkr))
    ss = _lexp(KEM, _lext(KEM, b"", b"eae_prk", dh), b"shared_secret", enc + pkr, 32)
    ctx = b"\x00" + _lext(SUITE, b"", b"psk_id_hash", b"") + _lext(SUITE, b"", b"info_hash", info)
    secret = _lext(SUITE, ss, b"secret", b"")
    key, nonce = _lexp(SUITE, secret, b"key", ctx, 32), _lexp(SUITE, secret, b"base_nonce", ctx, 12)
    return enc + ChaCha20Poly1305(key).encrypt(nonce, pt, aad)


def open_(skr, info, aad, sealed):
    enc, ct = sealed[:32], sealed[32:]
    dh = skr.exchange(X25519PublicKey.from_public_bytes(enc))
    ss = _lexp(KEM, _lext(KEM, b"", b"eae_prk", dh), b"shared_secret", enc + raw(skr.public_key()), 32)
    ctx = b"\x00" + _lext(SUITE, b"", b"psk_id_hash", b"") + _lext(SUITE, b"", b"info_hash", info)
    secret = _lext(SUITE, ss, b"secret", b"")
    key, nonce = _lexp(SUITE, secret, b"key", ctx, 32), _lexp(SUITE, secret, b"base_nonce", ctx, 12)
    return ChaCha20Poly1305(key).decrypt(nonce, ct, aad)


def pad(b):
    n = (len(b) // 64 + 1) * 64
    return b + b"\x80" + b"\0" * (n - len(b) - 1)


def unpad(b):
    i = len(b) - 1
    while i >= 0 and b[i] == 0:
        i -= 1
    return b[:i] if i >= 0 and b[i] == 0x80 else None


def info_of(kind, mod, window, row):
    return f"kiln server-ui {kind} v1".encode() + b"\0" + mod.encode() + b"\0" + window.encode() + b"\0" + row.encode()


# ---- the peer ---------------------------------------------------------------------------------------------------------


class Peer(nt.Client):
    want = (UI, CTL)

    def __init__(self, port, name):
        super().__init__(port, name)
        self.ui, self.ctl_id = [], 0
        self.hellos, self.lists, self.pages, self.replies = [], [], [], []
        self.sk = X25519PrivateKey.generate()

    def set_table(self, table):
        self.table = table
        self.channels = {n: i for i, n, v, _ in table if n in self.want and v == "1"}

    def pump(self, seconds):
        super().pump(seconds)
        keep = []
        for m in self.messages:
            if m[0] == self.channels.get(UI):
                body = json.loads(m[2].rstrip(b"\0"))
                {HELLO: self.hellos, LIST: self.lists, PAGE: self.pages, REPLY: self.replies}.get(m[1], self.ui).append(body)
            else:
                keep.append(m)
        self.messages = keep

    def js(self, ch, msg, obj):
        self.data(ch, msg, json.dumps(obj).encode())

    def ctl(self, op, entity=0, steam=0, tag=""):
        self.ctl_id += 1
        self.js(CTL, CTLREQ, {"Id": self.ctl_id, "Op": op, "Entity": entity, "Steam": steam, "Tag": tag})
        for _ in range(200):
            b = self.take(CTL, CTLREPLY, 0.05)
            if b is not None:
                r = json.loads(b.rstrip(b"\0"))
                if r["Id"] == self.ctl_id:
                    return r
        return None

    @property
    def hello(self):
        return self.hellos[-1] if self.hellos else None

    def ack(self, off=False):
        self.js(UI, HELLOACK, {"nonce": self.hello["nonce"], "clientKey": raw(self.sk.public_key()).hex(), "off": off})

    def last_page(self):
        return self.pages[-1] if self.pages else None

    def submit(self, sid, revision, button, values, secrets):
        self.js(UI, SUBMIT, {"nonce": self.hello["nonce"], "id": str(sid), "window": WINDOW, "revision": str(revision),
                             "button": button, "values": values, "secrets": secrets})

    def reply(self, sid, seconds=8.0):
        def find():
            return next((r for r in self.replies if r["id"] == str(sid)), None)
        self.wait(lambda: find() is not None, seconds)
        return find()

    def sealed_password(self, sid, revision, steam, value=SECRET):
        h = self.hello
        key = bytes.fromhex(h["serverKey"])
        aad = bytes.fromhex(h["nonce"]) + struct.pack(">QQ", sid, revision) + bytes.fromhex(h["keyId"]) + struct.pack(">Q", steam)
        return base64.b64encode(seal(key, info_of("secret", "server-ui-test", "lab", "password"), aad, pad(value.encode()))).decode()


class Suite:
    def __init__(self):
        self.passed = self.failed = 0
        self.ctl = None

    def check(self, name, ok, detail=""):
        print(f"{'PASS' if ok else 'FAIL'} server-ui: {name}{'  ' + str(detail)[:300] if detail != '' else ''}", flush=True)
        self.passed += ok
        self.failed += not ok
        if self.ctl is not None:
            self.ctl.ctl("check", 1 if ok else 0, tag=f"server-ui (fake client): {name}")


def peer(port, name):
    p = Peer(port, name)
    nt.Client.hello(p, [], [(c, "1", False) for c in Peer.want])  # nettest's handshake (Peer.hello is the server's Hello)
    return p


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, required=True)
    a = ap.parse_args()
    A, B, N = peer(a.port, "sui-A"), peer(a.port, "sui-B"), peer(a.port, "sui-N")
    t = Suite()
    for p in (A, B, N):
        t.check(f"handshake {p.name}", p.wait(lambda p=p: p.welcome is not None, 30))
    if t.failed:
        sys.exit(1)
    t.ctl = A
    t.check("the server has kiln:server-ui (optional)", UI in A.channels and any(n == UI and not req for _, n, _, req in A.table), A.table)
    A.ctl("bind", 900, STEAM_A)
    B.ctl("bind", 901, STEAM_B)
    A.ctl("expect", tag=hashlib.sha256(SECRET.encode()).hexdigest())
    t.check("A gets a hello with a server key and its key id", A.wait(lambda: A.hello is not None, 10) and
            hashlib.sha256(bytes.fromhex(A.hello["serverKey"])).hexdigest()[:16] == A.hello["keyId"], A.hello)
    t.check("B gets a hello of its own (another nonce)", B.wait(lambda: B.hello is not None, 10) and B.hello["nonce"] != A.hello["nonce"])
    N.pump(3)
    t.check("N (no player) gets no hello", N.hello is None)
    A.ack()
    B.ack()
    t.check("A's list has the window", A.wait(lambda: A.lists, 6) and [w["id"] for w in A.lists[-1]["windows"]] == ["lab"], A.lists)
    t.check("B's list is empty (Visible refuses it)", B.wait(lambda: B.lists, 6) and B.lists[-1]["windows"] == [], B.lists)
    B.js(UI, OPEN, {"nonce": B.hello["nonce"], "window": WINDOW})
    t.check("B's open gets a closed page and no rows", B.wait(lambda: B.pages, 6) and B.pages[-1]["closed"] and B.pages[-1]["page"] is None, B.pages)

    A.js(UI, OPEN, {"nonce": A.hello["nonce"], "window": WINDOW})
    t.check("A gets the page", A.wait(lambda: A.pages, 6) and not A.last_page()["closed"])
    page = A.last_page()
    rev = int(page["revision"])
    rows = {r["id"]: r for r in page["page"]["rows"]}
    t.check("the page's rows, the secret field without a value", list(rows) == ["hello", "name", "password", "role", "link", "save", "claim"] and
            "value" not in rows["password"] and rows["password"]["kind"] == "secret", list(rows))
    t.check("the viewer's name came from the server's records", rows["hello"]["text"] == "Hello Lab900", rows["hello"])
    claim = rows["claim"]
    url = None
    try:
        aad = bytes.fromhex(A.hello["nonce"]) + struct.pack(">Q", rev) + hashlib.sha256(raw(A.sk.public_key())).digest()[:8]
        url = unpad(open_(A.sk, info_of("link", "server-ui-test", "lab", "claim"), aad, base64.b64decode(claim["sealed"]))).decode()
    except Exception as e:  # noqa: BLE001
        url = f"did not open: {e}"
    t.check("the sensitive link is sealed to A's key and opens there", "url" not in claim and url == "https://lab.kiln.nexus/claim?t=lab-sensitive-token", url)

    values = {"name": "Ada", "role": "admin", "link": True}
    A.submit(1, rev, "save", values, {"password": A.sealed_password(1, rev, STEAM_A)})
    r = A.reply(1)
    t.check("a submit with a sealed secret is handed to the mod", r is not None and r["ok"] and r["message"] == "saved", r)
    res = A.ctl("result")
    t.check("the mod saw the values and the opened secret matched", res and res["Text"] == f"name=Ada role=admin link=True secretMatches=True viewer={STEAM_A}", res)
    submits = res["Submits"] if res else -1

    rev = int(A.last_page()["revision"])
    A.submit(1, rev, "save", values, {"password": A.sealed_password(1, rev, STEAM_A)})
    A.wait(lambda: len([x for x in A.replies if x["id"] == "1"]) >= 2, 8)  # the first reply for id 1 is there already
    replies1 = [x for x in A.replies if x["id"] == "1"]
    t.check("the same id again is refused and never runs", len(replies1) >= 2 and not replies1[-1]["ok"] and A.ctl("result")["Submits"] == submits, replies1)
    A.submit(2, rev - 1, "save", values, {"password": A.sealed_password(2, rev - 1, STEAM_A)})
    r = A.reply(2)
    t.check("a stale revision is refused: the page changed", r is not None and not r["ok"] and "page changed" in r["message"], r)
    rev = int(A.last_page()["revision"])
    A.pump(1.1)  # past the 2-a-second limit: each refusal below is for its own reason
    A.submit(3, rev, "nope", values, {})
    r = A.reply(3)
    t.check("a wrong button is refused", r is not None and not r["ok"] and "does not match" in r["message"], r)
    A.pump(1.1)
    A.submit(4, rev, "save", dict(values, name="x" * 41), {"password": A.sealed_password(4, rev, STEAM_A)})
    r = A.reply(4)
    t.check("an oversize value is refused", r is not None and not r["ok"] and "does not match" in r["message"], r)
    A.pump(1.1)
    A.submit(7, rev, "save", dict(values, role="owner"), {"password": A.sealed_password(7, rev, STEAM_A)})
    r = A.reply(7)
    t.check("a choice outside its options is refused", r is not None and not r["ok"] and "does not match" in r["message"], r)
    A.pump(1.1)
    A.submit(8, rev, "save", values, {"password": A.sealed_password(4, rev, STEAM_A)})   # sealed for id 4
    r = A.reply(8)
    t.check("a seal moved to another id does not open", r is not None and not r["ok"] and "secret" in r["message"].lower(), r)
    A.pump(1.1)
    A.submit(9, rev, "save", values, {"password": A.sealed_password(9, rev, STEAM_B)})   # bound to another Steam id
    r = A.reply(9)
    t.check("a seal bound to another Steam id does not open", r is not None and not r["ok"], r)
    B.submit(1, rev, "save", values, {"password": B.sealed_password(1, rev, STEAM_B)})
    r = B.reply(1)
    t.check("B's submit is refused without reaching the mod", r is not None and not r["ok"] and A.ctl("result")["Submits"] == submits, r)
    A.pump(1.0)
    burst = []
    for sid in (10, 11, 12):
        A.submit(sid, int(A.last_page()["revision"]), "save", values, {"password": A.sealed_password(sid, int(A.last_page()["revision"]), STEAM_A)})
    for sid in (10, 11, 12):
        burst.append(A.reply(sid))
    t.check("three submits in a second: the third is refused (2 a second)", burst[2] is not None and not burst[2]["ok"] and "Too many" in burst[2]["message"], burst)
    A.js(UI, CLOSE, {"nonce": A.hello["nonce"], "window": WINDOW})
    A.ack(off=True)
    A.pump(1.0)
    A.submit(20, int(A.last_page()["revision"]), "save", values, {})
    r = A.reply(20)
    t.check("after the player turned windows off nothing is handed on", r is not None and not r["ok"], r)
    A.ctl("done")
    print(f"server-ui: {t.passed} passed, {t.failed} failed", flush=True)
    sys.exit(1 if t.failed else 0)


if __name__ == "__main__":
    main()
