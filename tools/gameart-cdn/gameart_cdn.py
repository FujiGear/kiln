#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Packs and uploads the game art of Kiln's public asset API (services/asset-api, https://assets.kiln.nexus).

Dev-only: it is never shipped, and the packs it makes are Keen Games' art and text, so they never go into a repository.
They live in the lane's out/ folder and in the kiln-gameart R2 bucket.

    python3 tools/gameart-cdn/gameart_cdn.py pack --art ~/.local/share/kiln/editor-assets \\
        --catalog ~/.local/share/kiln/catalog/client.json --out <dir> [--server-steam-build 26430253]
    python3 tools/gameart-cdn/gameart_cdn.py upload <dir>/<build> [--check | --go]

`pack` reads a launcher's game-art folder (icons/<debug>_icon.webp, names/names.json, .source.json; read only) and
Kiln's catalog of the same build (sections.items: every registered item), and writes <out>/<build>/:

    bucket/blobs/<sha256>.<ext>               every file once, by its content
    bucket/v1/<kind>/<build>/manifest.json    ids -> files (deterministic: a second pack of the same art is the same)
    publish.json                              what builds.json gets per kind
    report.json                               counts, missing items, duplicates, sizes

Kinds: items (by the item's debug name, as item_search answers; 96 px and a 48 px variant) and names (one JSON per
language: items by item number, knowledge, skills, and creatures by template name where names.json has them).

`upload` is a dry run unless --go: it lists what would be written. --check also asks the bucket (HEAD) what is there.
First, even in a dry run, it checks the pack itself: every blob is the sha256 its name says, every manifest is its
kind's and the pack's build and names only blobs the pack has (a damaged pack never reaches an immutable path). It
never overwrites a different file at an immutable path (blobs, manifests): a conflict stops it before it writes
anything. builds.json (the published builds, per kind) is merged and written last, which is what publishes a build.
Credentials (never printed): R2_ACCOUNT_ID plus R2_ACCESS_KEY_ID and R2_SECRET_ACCESS_KEY, or --token-file with
CF_R2_TOKEN_ID and CF_R2_TOKEN (an API token for the bucket: the access key is its id, the secret its value's SHA-256);
a token file other users can read is refused.

Tests: python3 -m unittest discover -s tools/gameart-cdn
"""
from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import hmac
import io
import json
import os
import re
import sys
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

TOOL = "tools/gameart-cdn 1"
# the Worker's rules (services/asset-api/src/kinds.ts): kept equal by test_rules_match_the_worker
GAME_ID = re.compile(r"^(?!.*\.\.)[A-Za-z0-9_][A-Za-z0-9_.-]{0,159}$")
LANG_ID = re.compile(r"^[a-z]{2}-[a-z]{2}$")
DATA_BUILD = re.compile(r"^[0-9]{1,12}$")
ITEM_SIZES = [96, 48]
CONTENT_TYPES = {"webp": "image/webp", "json": "application/json; charset=utf-8"}
IMMUTABLE = re.compile(r"^(blobs/[0-9a-f]{64}\.[a-z]+|v1/[a-z]+/[0-9]{1,12}/manifest\.json)$")


def sha256_hex(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


def canon_json(o) -> bytes:
    return (json.dumps(o, ensure_ascii=False, sort_keys=True, separators=(",", ":")) + "\n").encode("utf-8")


# ------------------------------------------------------------------------------------------------------------ pack


class Pack:
    """A staging folder being filled: blobs by content, a manifest per kind."""

    def __init__(self, root: Path, build: str):
        self.root, self.build = root, build
        self.bucket = root / "bucket"
        self.blob_bytes: dict[str, int] = {}

    def blob(self, data: bytes, ext: str) -> str:
        h = sha256_hex(data)
        key = f"blobs/{h}.{ext}"
        if key not in self.blob_bytes:
            p = self.bucket / key
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(data)
            self.blob_bytes[key] = len(data)
        return h

    def manifest(self, kind: str, doc: dict) -> bytes:
        data = canon_json(doc)
        p = self.bucket / "v1" / kind / self.build / "manifest.json"
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data)
        return data


def webp_variant(data: bytes, size: int) -> tuple[bytes, int, int]:
    """A smaller copy of a WebP picture (lossless, deterministic for one Pillow and libwebp)."""
    from PIL import Image

    im = Image.open(io.BytesIO(data))
    im.load()
    w, h = im.size
    scale = size / max(w, h)
    nw, nh = max(1, round(w * scale)), max(1, round(h * scale))
    small = im.convert("RGBA").resize((nw, nh), Image.Resampling.LANCZOS)
    out = io.BytesIO()
    small.save(out, "WEBP", lossless=True, quality=100, method=6, exact=False)
    return out.getvalue(), nw, nh


def webp_size(data: bytes) -> tuple[int, int] | None:
    """A WebP's width and height from its header (VP8, VP8L or VP8X), without decoding it."""
    if len(data) < 30 or data[:4] != b"RIFF" or data[8:12] != b"WEBP":
        return None
    c = data[12:16]
    if c == b"VP8X":
        return 1 + int.from_bytes(data[24:27], "little"), 1 + int.from_bytes(data[27:30], "little")
    if c == b"VP8L":
        b = int.from_bytes(data[21:25], "little")
        return (b & 0x3FFF) + 1, ((b >> 14) & 0x3FFF) + 1
    if c == b"VP8 ":
        return int.from_bytes(data[26:28], "little") & 0x3FFF, int.from_bytes(data[28:30], "little") & 0x3FFF
    return None


def read_json(p: Path):
    with open(p, encoding="utf-8") as f:
        return json.load(f)


def game_of(source: dict, server_steam: str | None) -> dict:
    g = source.get("game") or {}
    steam = {k: v for k, v in (("client", g.get("steamBuild")), ("server", server_steam)) if v}
    return {"kfcVersion": g.get("kfcVersion"), "steamBuilds": steam}


def pack_items(pack: Pack, art: Path, catalog: dict | None, generated: str, game: dict, variants: bool) -> dict:
    icons_dir = art / "icons"
    files = sorted(p for p in icons_dir.iterdir() if p.is_file() and p.name.endswith("_icon.webp"))
    by_id: dict[str, Path] = {}
    skipped = []
    for p in files:
        debug = p.name[: -len("_icon.webp")]
        (by_id.__setitem__(debug, p) if GAME_ID.match(debug) else skipped.append(p.name))
    listed = [i["name"] for i in (catalog or {}).get("sections", {}).get("items", []) if isinstance(i, dict) and i.get("name")]
    listed_set = set(listed)
    missing = sorted(n for n in listed_set if n not in by_id)
    unlisted = sorted(n for n in by_id if catalog is not None and n not in listed_set)
    entries, shared, sizes = {}, {}, {}
    full_bytes = small_bytes = 0
    for debug, p in sorted(by_id.items()):
        data = p.read_bytes()
        h = pack.blob(data, "webp")
        shared.setdefault(h, []).append(debug)
        w, hh = webp_size(data) or (None, None)
        sizes[(w, hh)] = sizes.get((w, hh), 0) + 1
        e = {"file": f"{debug}.webp", "sha256": h, "size": len(data), "type": "image/webp"}
        if w:
            e["w"], e["h"] = w, hh
        full_bytes += len(data)
        if variants:
            vs = {}
            for s in ITEM_SIZES[1:]:
                if w and max(w, hh) <= s:
                    # never made larger: a small icon is its own variant (the same file)
                    vs[str(s)] = {"file": f"{debug}@{s}.webp", "sha256": h, "size": len(data), "type": "image/webp", "w": w, "h": hh}
                    continue
                small, sw, sh = webp_variant(data, s)
                vh = pack.blob(small, "webp")
                vs[str(s)] = {"file": f"{debug}@{s}.webp", "sha256": vh, "size": len(small), "type": "image/webp", "w": sw, "h": sh}
                small_bytes += len(small)
            if vs:
                e["variants"] = vs
        entries[debug] = e
    pack.manifest("items", {
        "format": 1, "kind": "items", "build": pack.build, "generated": generated, "tool": TOOL, "game": game,
        "sizes": ITEM_SIZES if variants else ITEM_SIZES[:1], "count": len(entries), "entries": entries, "missing": missing,
    })
    dupes = {h: ids for h, ids in shared.items() if len(ids) > 1}
    return {
        "icons": len(entries), "catalogItems": len(listed_set), "missing": missing, "unlistedIcons": len(unlisted),
        "unlistedExamples": unlisted[:12], "skippedNames": skipped, "uniqueFull": len(shared),
        "duplicateGroups": len(dupes), "duplicateIds": sum(len(v) for v in dupes.values()),
        "duplicateExamples": sorted(dupes.values(), key=lambda v: -len(v))[:5],
        "bytesFull": full_bytes, "bytesVariants": small_bytes,
        "dimensions": {f"{w}x{h}": n for (w, h), n in sorted(sizes.items(), key=lambda x: -x[1])},
    }


def pack_names(pack: Pack, names: dict, generated: str, game: dict) -> dict:
    langs = names.get("languages") or {}
    entries, counts = {}, {}
    for lang in sorted(langs):
        if not LANG_ID.match(lang):
            continue
        sections = {k: {str(i): str(t) for i, t in v.items()} for k, v in sorted(langs[lang].items()) if isinstance(v, dict)}
        data = canon_json({"format": 1, "kind": "names", "build": pack.build, "language": lang, "names": sections})
        h = pack.blob(data, "json")
        entries[lang] = {"file": f"{lang}.json", "sha256": h, "size": len(data), "type": CONTENT_TYPES["json"]}
        counts[lang] = {k: len(v) for k, v in sections.items()}
    pack.manifest("names", {
        "format": 1, "kind": "names", "build": pack.build, "generated": generated, "tool": TOOL, "game": game,
        "count": len(entries), "entries": entries, "missing": [],
    })
    return {"languages": len(entries), "sections": counts.get("en-us") or next(iter(counts.values()), {}),
            "bytes": sum(e["size"] for e in entries.values())}


def cmd_pack(a) -> int:
    art = Path(a.art).expanduser()
    source = read_json(art / ".source.json")
    build = str((source.get("game") or {}).get("build") or "")
    if not DATA_BUILD.match(build):
        print(f"{art}/.source.json names no data build (game.build): only art extracted from a game can be packed", file=sys.stderr)
        return 2
    catalog = read_json(Path(a.catalog).expanduser()) if a.catalog else None
    if catalog is not None:
        cb = str(((catalog.get("game") or {}).get("kfcVersion") or "").split("|")[0])
        if cb != build:
            print(f"the catalog is of build {cb or '?'}, the art of {build}: use the catalog of the same game build", file=sys.stderr)
            return 2
    root = Path(a.out).expanduser() / build
    if root.exists() and any(root.iterdir()):
        print(f"{root} is not empty: remove it first (a pack is made in one go)", file=sys.stderr)
        return 2
    pack = Pack(root, build)
    generated = source.get("extracted") or dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    game = game_of(source, a.server_steam_build)
    report = {"format": 1, "build": build, "generated": generated, "game": game, "kinds": {}}
    kinds = set(a.kinds.split(","))
    if "items" in kinds:
        report["kinds"]["items"] = pack_items(pack, art, catalog, generated, game, variants=not a.no_variants)
    names_file = art / "names" / "names.json"
    if "names" in kinds and (a.names or names_file.is_file()):
        report["kinds"]["names"] = pack_names(pack, read_json(Path(a.names).expanduser() if a.names else names_file), generated, game)
    report["blobs"] = len(pack.blob_bytes)
    report["bytes"] = sum(pack.blob_bytes.values()) + sum(p.stat().st_size for p in (pack.bucket / "v1").rglob("manifest.json"))
    publish = {"format": 1, "build": build, "kinds": {}}
    for kind, r in report["kinds"].items():
        m = pack.bucket / "v1" / kind / build / "manifest.json"
        doc = read_json(m)
        publish["kinds"][kind] = {"build": build, "generated": generated, "count": doc["count"], "game": game,
                                  "bytes": sum(e["size"] + sum(v["size"] for v in e.get("variants", {}).values()) for e in doc["entries"].values())}
    (root / "publish.json").write_bytes(canon_json(publish))
    (root / "report.json").write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    it = report["kinds"].get("items")
    if it:
        print(f"items: {it['icons']} icons ({it['catalogItems']} catalog items, {len(it['missing'])} missing, "
              f"{it['unlistedIcons']} icons without a catalog item), {it['uniqueFull']} unique, {it['duplicateIds']} ids share "
              f"{it['duplicateGroups']} pictures; {it['bytesFull'] / 1048576:.1f} MiB + {it['bytesVariants'] / 1048576:.1f} MiB variants")
    nm = report["kinds"].get("names")
    if nm:
        print(f"names: {nm['languages']} languages, {nm['sections']}, {nm['bytes'] / 1048576:.1f} MiB")
    print(f"pack {root}: {report['blobs']} blobs, {report['bytes'] / 1048576:.1f} MiB")
    return 0


# ------------------------------------------------------------------------------------------------------------ R2 (S3)


def _q(s: str, safe: str = "-_.~") -> str:
    return urllib.parse.quote(s, safe=safe)


def sigv4_headers(method: str, url: str, headers: dict[str, str], payload_sha: str, access: str, secret: str,
                  region: str, service: str, now: dt.datetime, content_sha_header: bool = True) -> dict[str, str]:
    """AWS Signature Version 4 (header form): the request's headers plus x-amz-date, x-amz-content-sha256 (S3 wants
    it; content_sha_header=False for other services) and Authorization."""
    u = urllib.parse.urlsplit(url)
    amz = now.strftime("%Y%m%dT%H%M%SZ")
    day = amz[:8]
    h = {k.lower(): " ".join(str(v).strip().split()) for k, v in headers.items()}
    h["host"] = u.netloc
    h["x-amz-date"] = amz
    if content_sha_header:
        h.setdefault("x-amz-content-sha256", payload_sha)
    path = "/".join(_q(urllib.parse.unquote(seg)) for seg in (u.path or "/").split("/"))
    pairs = sorted(urllib.parse.parse_qsl(u.query, keep_blank_values=True))
    query = "&".join(f"{_q(k)}={_q(v)}" for k, v in pairs)
    names = sorted(h)
    canonical = "\n".join([method, path, query, "".join(f"{n}:{h[n]}\n" for n in names), ";".join(names), payload_sha])
    scope = f"{day}/{region}/{service}/aws4_request"
    to_sign = "\n".join(["AWS4-HMAC-SHA256", amz, scope, sha256_hex(canonical.encode())])
    k = hmac.new(("AWS4" + secret).encode(), day.encode(), hashlib.sha256).digest()
    for part in (region, service, "aws4_request"):
        k = hmac.new(k, part.encode(), hashlib.sha256).digest()
    sig = hmac.new(k, to_sign.encode(), hashlib.sha256).hexdigest()
    out = {**headers, "x-amz-date": amz}
    if content_sha_header:
        out["x-amz-content-sha256"] = h["x-amz-content-sha256"]
    out["Authorization"] = f"AWS4-HMAC-SHA256 Credential={access}/{scope}, SignedHeaders={';'.join(names)}, Signature={sig}"
    return out


class R2:
    """The few S3 calls the uploader needs, against an R2 bucket (path style, region auto)."""

    def __init__(self, endpoint: str, bucket: str, access: str, secret: str, opener=None):
        self.endpoint, self.bucket, self._access, self._secret = endpoint.rstrip("/"), bucket, access, secret
        self.open = opener or urllib.request.urlopen

    def __repr__(self) -> str:  # never the secret
        return f"R2({self.endpoint}, {self.bucket})"

    def _req(self, method: str, key: str, body: bytes = b"", headers: dict[str, str] | None = None):
        url = f"{self.endpoint}/{self.bucket}/{_q(key, safe='-_.~/')}"
        signed = sigv4_headers(method, url, headers or {}, sha256_hex(body), self._access, self._secret, "auto", "s3",
                               dt.datetime.now(dt.timezone.utc))
        req = urllib.request.Request(url, data=body if method == "PUT" else None, method=method, headers=signed)
        try:
            with self.open(req, timeout=60) as r:
                return r.status, {k.lower(): v for k, v in r.headers.items()}, r.read()
        except urllib.error.HTTPError as e:
            return e.code, {k.lower(): v for k, v in (e.headers or {}).items()}, e.read() if e.fp else b""

    def head(self, key: str) -> dict[str, str] | None:
        st, h, _ = self._req("HEAD", key)
        if st == 404:
            return None
        if st != 200:
            raise RuntimeError(f"HEAD {key}: HTTP {st}")
        return h

    def get(self, key: str) -> tuple[bytes | None, str | None]:
        st, h, b = self._req("GET", key)
        if st == 404:
            return None, None
        if st != 200 or not h.get("etag"):
            raise RuntimeError(f"GET {key}: HTTP {st}")
        return b, h["etag"]

    def put(self, key: str, data: bytes, content_type: str, *, etag: str | None = None) -> bool:
        condition = {"If-Match": etag} if etag is not None else {"If-None-Match": "*"}
        st, _, b = self._req("PUT", key, data, {"Content-Type": content_type, "x-amz-meta-sha256": sha256_hex(data), **condition})
        if st in (409, 412):
            return False
        if st != 200:
            raise RuntimeError(f"PUT {key}: HTTP {st} {b[:200]!r}")
        return True


def credentials(a) -> tuple[str, str, str]:
    """(account id, access key id, secret access key) from the environment or a token file; never printed."""
    env = dict(os.environ)
    if a.token_file:
        tf = Path(a.token_file).expanduser()
        if os.name == "posix" and tf.stat().st_mode & 0o077:
            raise SystemExit(f"{tf} can be read by other users (mode {tf.stat().st_mode & 0o777:o}): chmod 600 it first")
        for line in tf.read_text(encoding="utf-8").splitlines():
            if "=" in line and not line.lstrip().startswith("#"):
                k, v = line.split("=", 1)
                env.setdefault(k.strip(), v.strip().strip('"'))
    account = a.account or env.get("R2_ACCOUNT_ID") or env.get("CF_ACCOUNT_ID") or ""
    if env.get("R2_ACCESS_KEY_ID") and env.get("R2_SECRET_ACCESS_KEY"):
        access, secret = env["R2_ACCESS_KEY_ID"], env["R2_SECRET_ACCESS_KEY"]
    elif env.get("CF_R2_TOKEN_ID") and env.get("CF_R2_TOKEN"):
        access, secret = env["CF_R2_TOKEN_ID"], sha256_hex(env["CF_R2_TOKEN"].encode())
    else:
        raise SystemExit("no R2 credentials: R2_ACCESS_KEY_ID + R2_SECRET_ACCESS_KEY, or --token-file with CF_R2_TOKEN_ID + CF_R2_TOKEN")
    if not re.fullmatch(r"[0-9a-f]{32}", account):
        raise SystemExit("no account id: --account, R2_ACCOUNT_ID or CF_ACCOUNT_ID")
    return account, access, secret


def plan_upload(root: Path) -> list[tuple[str, Path]]:
    """The pack's files as bucket keys: blobs first, then manifests (a manifest never names a blob not yet there)."""
    bucket = root / "bucket"
    keys = [(p.relative_to(bucket).as_posix(), p) for p in sorted(bucket.rglob("*")) if p.is_file()]
    return sorted(keys, key=lambda kp: (not kp[0].startswith("blobs/"), kp[0]))


SHA256 = re.compile(r"^[0-9a-f]{64}$")


def verify_pack(build: str, files: list[tuple[str, Path]], publish: dict) -> list[str]:
    """What is wrong with a pack before anything of it goes up (empty: nothing). Every key is one this tool writes,
    every blob is the sha256 its name says (an immutable path holds its content forever), every manifest is its kind's
    and this build's and names only blobs the pack has, and every kind publish.json publishes has its manifest."""
    problems: list[str] = []
    keys = {k for k, _ in files}
    manifests: dict[str, Path] = {}
    for k, p in files:
        if not IMMUTABLE.match(k):
            problems.append(f"{k}: not a key this tool writes")
        elif k.startswith("blobs/"):
            if sha256_hex(p.read_bytes()) != k[len("blobs/"):].split(".", 1)[0]:
                problems.append(f"{k} is not its content's sha256 (a damaged or edited pack: make it again)")
        else:
            manifests[k] = p
    for k, p in sorted(manifests.items()):
        _, kind, mbuild, _ = k.split("/")
        try:
            doc = json.loads(p.read_bytes())
        except ValueError:
            problems.append(f"{k} is not JSON")
            continue
        if mbuild != build or doc.get("kind") != kind or doc.get("build") != build or not isinstance(doc.get("entries"), dict):
            problems.append(f"{k} is not {kind} build {build}")
            continue
        for id_, e in sorted(doc["entries"].items()):
            for f in [e, *(e.get("variants") or {}).values()] if isinstance(e, dict) else [{}]:
                ext = str(f.get("file", "")).rsplit(".", 1)[-1]
                blob = f"blobs/{f.get('sha256')}.{ext}"
                if not SHA256.match(str(f.get("sha256", ""))) or ext not in CONTENT_TYPES or blob not in keys:
                    problems.append(f"{k}: {id_} names {blob}, which this pack does not have")
    for kind, info in publish.get("kinds", {}).items():
        if not isinstance(info, dict) or info.get("build") != build:
            problems.append(f"publish.json: {kind} must name build {build}")
        if f"v1/{kind}/{build}/manifest.json" not in manifests:
            problems.append(f"publish.json publishes {kind}, but the pack has no v1/{kind}/{build}/manifest.json")
    return problems


def merge_builds(current: bytes | None, kind: str, info: dict) -> dict:
    """builds.json with this build added (or its entry refreshed); latest is the highest build number published."""
    doc = json.loads(current) if current else {"format": 1, "kind": kind, "latest": None, "builds": []}
    if doc.get("format") != 1 or doc.get("kind") != kind or not isinstance(doc.get("builds"), list):
        raise SystemExit(f"v1/{kind}/builds.json in the bucket is not one this tool wrote: fix it by hand first")
    builds = [b for b in doc["builds"] if b.get("build") != info["build"]] + [info]
    builds.sort(key=lambda b: int(b["build"]))
    return {"format": 1, "kind": kind, "latest": builds[-1]["build"], "builds": builds}


def cmd_upload(a, r2: R2 | None = None) -> int:
    root = Path(a.pack).expanduser()
    publish = read_json(root / "publish.json")
    files = plan_upload(root)
    total = sum(p.stat().st_size for _, p in files)
    print(f"pack {root.name}: {len(files)} files, {total / 1048576:.1f} MiB; kinds {', '.join(publish['kinds'])}")
    problems = verify_pack(str(publish.get("build", "")), files, publish)
    if problems:
        for p in problems[:20]:
            print(f"  refused: {p}", file=sys.stderr)
        print(f"the pack is not one to upload ({len(problems)} problems): nothing was asked of the bucket", file=sys.stderr)
        return 2
    if not (a.check or a.go):
        print("dry run: nothing was asked of the bucket. --check compares with the bucket, --go uploads.")
        return 0
    if r2 is None:
        account, access, secret = credentials(a)
        r2 = R2(f"https://{account}.r2.cloudflarestorage.com", a.bucket, access, secret)
    from concurrent.futures import ThreadPoolExecutor

    def state(kp):
        key, p = kp
        h = r2.head(key)
        return "new" if h is None else "same" if h.get("x-amz-meta-sha256") == sha256_hex(p.read_bytes()) else "conflict"

    with ThreadPoolExecutor(max_workers=a.jobs) as pool:
        states = list(pool.map(state, files))
    new = [kp for kp, st in zip(files, states) if st == "new"]
    same = states.count("same")
    conflicts = [kp[0] for kp, st in zip(files, states) if st == "conflict"]
    print(f"bucket {a.bucket}: {len(new)} new, {same} already there, {len(conflicts)} different")
    if conflicts:
        for k in conflicts[:20]:
            print(f"  refused: {k} is already in the bucket with other content (an immutable path)", file=sys.stderr)
        return 3
    if not a.go:
        print("check only: nothing was written. --go uploads.")
        return 0
    def put(kp):
        key, p = kp
        data = p.read_bytes()
        if r2.put(key, data, CONTENT_TYPES.get(key.rsplit(".", 1)[-1], "application/octet-stream")):
            return None
        h = r2.head(key)
        return None if h and h.get("x-amz-meta-sha256") == sha256_hex(data) else key

    # every blob is in before the first manifest that names it, every manifest before builds.json publishes it
    for phase in ([kp for kp in new if kp[0].startswith("blobs/")], [kp for kp in new if not kp[0].startswith("blobs/")]):
        with ThreadPoolExecutor(max_workers=a.jobs) as pool:
            for i, conflict in enumerate(pool.map(put, phase), 1):
                if conflict:
                    print(f"  refused: {conflict} changed during upload", file=sys.stderr)
                    return 3
                if i % 1000 == 0:
                    print(f"  {i}/{len(phase)}")
    for kind, info in sorted(publish["kinds"].items()):
        key = f"v1/{kind}/builds.json"
        for _ in range(5):
            current, etag = r2.get(key)
            doc = merge_builds(current, kind, info)
            if r2.put(key, canon_json(doc), CONTENT_TYPES["json"], etag=etag):
                break
        else:
            print(f"  refused: {key} kept changing during upload", file=sys.stderr)
            return 3
        print(f"published {kind} build {info['build']} (latest {doc['latest']})")
    return 0


# ------------------------------------------------------------------------------------------------------------ main


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(prog="gameart_cdn.py", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("pack", help="make a pack from a game-art folder")
    p.add_argument("--art", required=True, help="the launcher's editor-assets folder (read only)")
    p.add_argument("--catalog", help="Kiln's catalog of the same build (client.json or server.json): which items exist")
    p.add_argument("--names", help="a names.json other than <art>/names/names.json (one with creatures, say)")
    p.add_argument("--out", required=True, help="the packs' folder: the pack goes into <out>/<build>/")
    p.add_argument("--kinds", default="items,names")
    p.add_argument("--server-steam-build", help="the dedicated server's Steam build of the same data build (recorded only)")
    p.add_argument("--no-variants", action="store_true", help="no 48 px item icons")
    u = sub.add_parser("upload", help="upload a pack to R2 (a dry run unless --go)")
    u.add_argument("pack", help="<out>/<build>")
    u.add_argument("--bucket", default="kiln-gameart")
    u.add_argument("--account", help="the Cloudflare account id (else R2_ACCOUNT_ID or CF_ACCOUNT_ID)")
    u.add_argument("--token-file", help="an env file with CF_R2_TOKEN_ID and CF_R2_TOKEN (or R2_ACCESS_KEY_ID/R2_SECRET_ACCESS_KEY)")
    u.add_argument("--check", action="store_true", help="ask the bucket what is there (HEAD), write nothing")
    u.add_argument("--go", action="store_true", help="upload")
    u.add_argument("--jobs", type=int, default=16, help="requests at a time (default 16)")
    a = ap.parse_args(argv)
    return cmd_pack(a) if a.cmd == "pack" else cmd_upload(a)


if __name__ == "__main__":
    sys.exit(main())
