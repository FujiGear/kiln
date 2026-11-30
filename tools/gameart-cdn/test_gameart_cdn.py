# SPDX-License-Identifier: MIT
"""Tests for gameart_cdn.py: the pack (ids, dedupe, variants, missing items, names, determinism), the uploader (dry
run, conflicts refused before any write, blobs before manifests, builds.json merged last) and SigV4.

    python3 -m unittest discover -s tools/gameart-cdn
"""
from __future__ import annotations

import contextlib
import datetime as dt
import io
import json
import re
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gameart_cdn as g  # noqa: E402


def webp(color: tuple[int, int, int, int], size=(96, 96)) -> bytes:
    from PIL import Image

    out = io.BytesIO()
    Image.new("RGBA", size, color).save(out, "WEBP", lossless=True)
    return out.getvalue()


def make_art(root: Path, build="1287369") -> Path:
    art = root / "editor-assets"
    (art / "icons").mkdir(parents=True)
    (art / "names").mkdir()
    red = webp((200, 0, 0, 255))
    (art / "icons" / "Weapon_Sword_T1_icon.webp").write_bytes(red)
    (art / "icons" / "Weapon_Sword_T1_Copy_icon.webp").write_bytes(red)  # the same picture under two ids
    (art / "icons" / "Material_T2_Ore_Copper_icon.webp").write_bytes(webp((0, 120, 200, 255)))
    (art / "icons" / "Tiny_icon.webp").write_bytes(webp((0, 200, 0, 255), (35, 40)))
    (art / "icons" / "GlowDirt_01_icon.webp").write_bytes(webp((9, 9, 9, 255)))  # not an item
    (art / "icons" / "bad name_icon.webp").write_bytes(webp((1, 1, 1, 255)))
    (art / ".source.json").write_text(json.dumps({"format": 1, "kind": "editor", "source": "game", "extracted": "2026-11-23T03:20:21Z",
                                                  "game": {"build": build, "steamBuild": "26430625", "kfcVersion": f"{build}|^/game38/branches/release_1.0|x"}}))
    names = {"format": 1, "languages": {
        "en-us": {"items": {"3087876": "Copper Ore"}, "skills": {"1": "Vigor"}, "knowledge": {}, "creatures": {"Enemy_Boss_Test": "Test Boss"}},
        "de-de": {"items": {"3087876": "Kupfererz"}, "skills": {"1": "Kraft"}, "knowledge": {}},
        "bad": {"items": {}},
    }}
    (art / "names" / "names.json").write_text(json.dumps(names), encoding="utf-8")
    return art


def make_catalog(root: Path, build="1287369") -> Path:
    items = [{"name": n} for n in ("Weapon_Sword_T1", "Weapon_Sword_T1_Copy", "Material_T2_Ore_Copper", "Tiny", "Missing_Item")]
    p = root / "client.json"
    p.write_text(json.dumps({"game": {"kfcVersion": f"{build}|^/game38|x"}, "sections": {"items": items}}))
    return p


def run(argv: list[str], r2=None) -> tuple[int, str, str]:
    out, err = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        try:
            if argv[0] == "upload" and r2 is not None:
                a = g.argparse.Namespace(pack=argv[1], bucket="kiln-gameart", account=None, token_file=None, check="--check" in argv, go="--go" in argv, jobs=4)
                code = g.cmd_upload(a, r2)
            else:
                code = g.main(argv)
        except SystemExit as e:
            code = e.code if isinstance(e.code, int) else 1
            err.write(str(e.code))
    return code, out.getvalue(), err.getvalue()


class FakeR2:
    def __init__(self):
        import threading

        self.objects: dict[str, tuple[bytes, str]] = {}
        self.calls: list[tuple[str, str]] = []
        self.lock = threading.Lock()

    def head(self, key):
        with self.lock:
            self.calls.append(("HEAD", key))
        o = self.objects.get(key)
        return None if o is None else {"x-amz-meta-sha256": o[1]}

    def get(self, key):
        with self.lock:
            self.calls.append(("GET", key))
        o = self.objects.get(key)
        return (None, None) if o is None else (o[0], o[1])

    def put(self, key, data, content_type, *, etag=None):
        with self.lock:
            self.calls.append(("PUT", key))
            stored = self.objects.get(key)
            if etag != (stored[1] if stored else None):
                return False
            self.objects[key] = (data, g.sha256_hex(data))
            return True


class PackTests(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="gameart-cdn-test-"))
        self.art = make_art(self.tmp)
        self.catalog = make_catalog(self.tmp)
        self.out = self.tmp / "pack"

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def pack(self, out=None):
        return run(["pack", "--art", str(self.art), "--catalog", str(self.catalog), "--out", str(out or self.out), "--server-steam-build", "26430253"])

    def test_items_by_debug_name_with_dedupe_variants_and_missing(self):
        code, out, err = self.pack()
        self.assertEqual(code, 0, err)
        root = self.out / "1287369"
        m = json.loads((root / "bucket/v1/items/1287369/manifest.json").read_text())
        self.assertEqual(m["kind"], "items")
        self.assertEqual(m["build"], "1287369")
        self.assertEqual(m["generated"], "2026-11-23T03:20:21Z")
        self.assertEqual(m["game"]["steamBuilds"], {"client": "26430625", "server": "26430253"})
        self.assertEqual(sorted(m["entries"]), ["GlowDirt_01", "Material_T2_Ore_Copper", "Tiny", "Weapon_Sword_T1", "Weapon_Sword_T1_Copy"])
        self.assertEqual(m["missing"], ["Missing_Item"])
        sword, copy = m["entries"]["Weapon_Sword_T1"], m["entries"]["Weapon_Sword_T1_Copy"]
        self.assertEqual(sword["sha256"], copy["sha256"])
        self.assertEqual((sword["w"], sword["h"]), (96, 96))
        self.assertEqual(sword["variants"]["48"]["w"], 48)
        blob = root / "bucket" / f"blobs/{sword['sha256']}.webp"
        self.assertEqual(g.sha256_hex(blob.read_bytes()), sword["sha256"])
        small = root / "bucket" / f"blobs/{sword['variants']['48']['sha256']}.webp"
        self.assertEqual(g.webp_size(small.read_bytes()), (48, 48))
        # a picture smaller than a variant is its own variant (never made larger)
        tiny = m["entries"]["Tiny"]
        self.assertEqual(tiny["variants"]["48"]["sha256"], tiny["sha256"])
        rep = json.loads((root / "report.json").read_text())["kinds"]["items"]
        self.assertEqual(rep["skippedNames"], ["bad name_icon.webp"])
        self.assertEqual((rep["duplicateGroups"], rep["duplicateIds"], rep["unlistedIcons"]), (1, 2, 1))
        # every blob once: 4 distinct full pictures, 3 made variants (Tiny reuses its own)
        self.assertEqual(len(list((root / "bucket/blobs").glob("*.webp"))), 7)

    def test_names_one_file_per_language(self):
        self.assertEqual(self.pack()[0], 0)
        root = self.out / "1287369"
        m = json.loads((root / "bucket/v1/names/1287369/manifest.json").read_text())
        self.assertEqual(sorted(m["entries"]), ["de-de", "en-us"])
        en = json.loads((root / "bucket" / f"blobs/{m['entries']['en-us']['sha256']}.json").read_text(encoding="utf-8"))
        self.assertEqual(en["language"], "en-us")
        self.assertEqual(en["names"]["items"]["3087876"], "Copper Ore")
        self.assertEqual(en["names"]["creatures"]["Enemy_Boss_Test"], "Test Boss")
        pub = json.loads((root / "publish.json").read_text())
        self.assertEqual(sorted(pub["kinds"]), ["items", "names"])
        self.assertEqual(pub["kinds"]["names"]["count"], 2)

    def test_the_same_art_packs_to_the_same_bytes(self):
        self.assertEqual(self.pack()[0], 0)
        self.assertEqual(self.pack(self.tmp / "again")[0], 0)
        a = {p.relative_to(self.out).as_posix(): p.read_bytes() for p in self.out.rglob("*") if p.is_file()}
        b = {p.relative_to(self.tmp / "again").as_posix(): p.read_bytes() for p in (self.tmp / "again").rglob("*") if p.is_file()}
        self.assertEqual(a, b)

    def test_refusals(self):
        self.assertEqual(self.pack()[0], 0)
        code, _, err = self.pack()
        self.assertEqual(code, 2)
        self.assertIn("not empty", err)
        (self.tmp / "x").mkdir()
        wrong = make_catalog(self.tmp / "x", build="1285601")
        code, _, err = run(["pack", "--art", str(self.art), "--catalog", str(wrong), "--out", str(self.tmp / "o2")])
        self.assertEqual(code, 2)
        self.assertIn("same game build", err)

    def test_rules_match_the_worker(self):
        kinds = (HERE.parent.parent / "services/asset-api/src/kinds.ts").read_text()
        game_id = re.search(r"const GAME_ID = /(.+)/;", kinds).group(1)
        self.assertEqual(game_id, g.GAME_ID.pattern)
        self.assertIn(f"id: /{g.LANG_ID.pattern}/", kinds)
        self.assertIn(f"const DATA_BUILD = /{g.DATA_BUILD.pattern}/;", kinds)
        self.assertIn(f"sizes: [{', '.join(map(str, g.ITEM_SIZES))}]", kinds)


class UploadTests(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="gameart-cdn-up-"))
        art, cat = make_art(self.tmp), make_catalog(self.tmp)
        self.assertEqual(run(["pack", "--art", str(art), "--catalog", str(cat), "--out", str(self.tmp / "pack")])[0], 0)
        self.root = self.tmp / "pack" / "1287369"

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def test_dry_run_asks_nothing(self):
        r2 = FakeR2()
        code, out, _ = run(["upload", str(self.root)], r2)
        self.assertEqual(code, 0)
        self.assertEqual(r2.calls, [])
        self.assertIn("dry run", out)

    def test_upload_blobs_then_manifests_then_builds_and_again_is_a_no_op(self):
        r2 = FakeR2()
        self.assertEqual(run(["upload", str(self.root), "--check"], r2)[0], 0)
        self.assertFalse([c for c in r2.calls if c[0] == "PUT"])
        code, out, err = run(["upload", str(self.root), "--go"], r2)
        self.assertEqual(code, 0, err)
        puts = [k for m, k in r2.calls if m == "PUT"]
        first_manifest = next(i for i, k in enumerate(puts) if k.endswith("manifest.json"))
        self.assertTrue(all(k.startswith("blobs/") for k in puts[:first_manifest]))
        self.assertEqual(puts[-2:], ["v1/items/builds.json", "v1/names/builds.json"])
        b = json.loads(r2.objects["v1/items/builds.json"][0])
        self.assertEqual((b["latest"], [x["build"] for x in b["builds"]]), ("1287369", ["1287369"]))
        r2.calls.clear()
        self.assertEqual(run(["upload", str(self.root), "--go"], r2)[0], 0)
        self.assertEqual([k for m, k in r2.calls if m == "PUT"], ["v1/items/builds.json", "v1/names/builds.json"])

    def test_an_immutable_path_with_other_content_stops_everything(self):
        r2 = FakeR2()
        r2.objects["v1/items/1287369/manifest.json"] = (b"{}", g.sha256_hex(b"{}"))
        code, _, err = run(["upload", str(self.root), "--go"], r2)
        self.assertEqual(code, 3)
        self.assertIn("refused: v1/items/1287369/manifest.json", err)
        self.assertFalse([c for c in r2.calls if c[0] == "PUT"])

    def test_concurrent_manifest_creation_preserves_the_first_writer(self):
        key = "v1/items/1287369/manifest.json"
        class RacingR2(FakeR2):
            def put(self, path, data, content_type, **conditions):
                if path == key:
                    self.objects[path] = (b"other", g.sha256_hex(b"other"))
                return super().put(path, data, content_type, **conditions)
        r2 = RacingR2()
        code, _, _ = run(["upload", str(self.root), "--go"], r2)
        self.assertEqual(code, 3)
        self.assertEqual(r2.objects[key][0], b"other")
        self.assertNotIn("v1/items/builds.json", r2.objects)

    def test_concurrent_index_update_preserves_both_builds(self):
        key = "v1/items/builds.json"
        class RacingR2(FakeR2):
            def put(self, path, data, content_type, **conditions):
                if path == key and key not in self.objects:
                    other = g.canon_json(g.merge_builds(None, "items", {"build": "123"}))
                    self.objects[path] = (other, g.sha256_hex(other))
                return super().put(path, data, content_type, **conditions)
        r2 = RacingR2()
        self.assertEqual(run(["upload", str(self.root), "--go"], r2)[0], 0)
        self.assertEqual([b["build"] for b in json.loads(r2.objects[key][0])["builds"]], ["123", "1287369"])

    def test_publish_record_matches_the_manifest_build(self):
        p = self.root / "publish.json"
        doc = json.loads(p.read_bytes())
        doc["kinds"]["items"]["build"] = "123"
        p.write_bytes(g.canon_json(doc))
        self.refused_before_any_call("publish.json")

    def refused_before_any_call(self, why: str):
        r2 = FakeR2()
        code, _, err = run(["upload", str(self.root), "--go"], r2)
        self.assertEqual(code, 2, err)
        self.assertIn(why, err)
        self.assertEqual(r2.calls, [])
        # the dry run checks the pack too
        self.assertEqual(run(["upload", str(self.root)], FakeR2())[0], 2)

    def test_a_blob_whose_content_is_not_its_name_is_refused(self):
        blob = next((self.root / "bucket/blobs").glob("*.webp"))
        blob.write_bytes(blob.read_bytes() + b"x")
        self.refused_before_any_call(f"blobs/{blob.name} is not its content's sha256")

    def test_a_manifest_naming_a_blob_the_pack_lacks_is_refused(self):
        m = json.loads((self.root / "bucket/v1/items/1287369/manifest.json").read_text())
        sha = m["entries"]["Material_T2_Ore_Copper"]["sha256"]
        (self.root / "bucket" / f"blobs/{sha}.webp").unlink()
        self.refused_before_any_call(f"v1/items/1287369/manifest.json: Material_T2_Ore_Copper names blobs/{sha}.webp")

    def test_a_manifest_of_another_build_is_refused(self):
        p = self.root / "bucket/v1/items/1287369/manifest.json"
        p.write_text(p.read_text().replace('"build":"1287369"', '"build":"1"', 1))
        self.refused_before_any_call("v1/items/1287369/manifest.json is not items build 1287369")

    def test_only_keys_this_tool_writes(self):
        (self.root / "bucket/blobs/not-a-hash.webp").write_bytes(b"x")
        self.refused_before_any_call("blobs/not-a-hash.webp: not a key this tool writes")

    def test_builds_merge_keeps_older_builds_and_latest_is_the_highest(self):
        cur = json.dumps({"format": 1, "kind": "items", "latest": "1290000", "builds": [{"build": "1290000"}, {"build": "1285601"}]}).encode()
        doc = g.merge_builds(cur, "items", {"build": "1287369", "count": 3})
        self.assertEqual([b["build"] for b in doc["builds"]], ["1285601", "1287369", "1290000"])
        self.assertEqual(doc["latest"], "1290000")
        with self.assertRaises(SystemExit):
            g.merge_builds(b'{"format": 2}', "items", {"build": "1"})


class CredentialTests(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="gameart-cdn-cred-"))
        self.file = self.tmp / "kiln-gameart-r2.env"
        self.file.write_text("CF_R2_TOKEN_ID=abc123\nCF_R2_TOKEN=the-token-value\nR2_ACCOUNT_ID=" + "0" * 32 + "\n")

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def args(self):
        return g.argparse.Namespace(token_file=str(self.file), account=None)

    @unittest.skipUnless(g.os.name == "posix", "file modes")
    def test_a_token_file_others_can_read_is_refused_without_showing_it(self):
        self.file.chmod(0o644)
        with self.assertRaises(SystemExit) as e:
            g.credentials(self.args())
        self.assertIn("chmod 600", str(e.exception.code))
        self.assertNotIn("the-token-value", str(e.exception.code))

    def test_the_token_files_id_and_the_sha256_of_its_value(self):
        self.file.chmod(0o600)
        account, access, secret = g.credentials(self.args())
        self.assertEqual((account, access, secret), ("0" * 32, "abc123", g.sha256_hex(b"the-token-value")))


class SigV4Tests(unittest.TestCase):
    def test_aws_documentation_example_iam(self):
        # docs.aws.amazon.com, "Examples of the complete Signature Version 4 signing process" (IAM ListUsers)
        h = g.sigv4_headers("GET", "https://iam.amazonaws.com/?Action=ListUsers&Version=2010-05-08",
                            {"Content-Type": "application/x-www-form-urlencoded; charset=utf-8"}, g.sha256_hex(b""),
                            "AKIDEXAMPLE", "wJalrXUtnFEMI/K7MDENG+bPxRfiCYEXAMPLEKEY", "us-east-1", "iam",
                            dt.datetime(2015, 8, 30, 12, 36, 0, tzinfo=dt.timezone.utc), content_sha_header=False)
        self.assertEqual(h["Authorization"], "AWS4-HMAC-SHA256 Credential=AKIDEXAMPLE/20150830/us-east-1/iam/aws4_request, "
                         "SignedHeaders=content-type;host;x-amz-date, Signature=5d672d79c15b13162d9279b0855cfba6789a8edb4c82c400e06b5924a6f2b5d7")

    def test_aws_documentation_example_s3_get_object(self):
        # the S3 API reference, "Signature Calculations for the Authorization Header", Example: GET Object.
        # AWS's published example access key id, split so release.py's secret scan does not take it for a real key.
        h = g.sigv4_headers("GET", "https://examplebucket.s3.amazonaws.com/test.txt", {"Range": "bytes=0-9"}, g.sha256_hex(b""),
                            "AKIA" + "IOSFODNN7EXAMPLE", "wJalrXUtnFEMI/K7MDENG/bPxRfiCYEXAMPLEKEY", "us-east-1", "s3",
                            dt.datetime(2013, 5, 24, 0, 0, 0, tzinfo=dt.timezone.utc))
        self.assertTrue(h["Authorization"].endswith("SignedHeaders=host;range;x-amz-content-sha256;x-amz-date, "
                                                    "Signature=f0e8bdb87c964420e857bd35b5d6ed310bd44f0170aba48dd91039c6036bdb41"), h["Authorization"])

    def test_keys_are_encoded_and_the_secret_is_never_shown(self):
        seen = {}

        def opener(req, timeout):
            seen["url"], seen["auth"] = req.full_url, req.headers.get("Authorization")
            raise g.urllib.error.HTTPError(req.full_url, 404, "nf", {}, None)

        r2 = g.R2("https://acc.r2.cloudflarestorage.com", "kiln-gameart", "AKID", "SECRET-VALUE", opener)
        self.assertIsNone(r2.head("v1/items/1/Item@48.webp"))
        self.assertEqual(seen["url"], "https://acc.r2.cloudflarestorage.com/kiln-gameart/v1/items/1/Item%4048.webp")
        self.assertIn("Credential=AKID/", seen["auth"])
        self.assertNotIn("SECRET", repr(r2) + seen["auth"])


if __name__ == "__main__":
    unittest.main()
