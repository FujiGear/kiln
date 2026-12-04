#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check rules signatures and failure cases against explicit, read-only game executable copies.

    python native/services/rules/rules_sigdb_test.py --server <server.exe> --client <client.exe>

Requires Capstone. No executable is launched or modified; failure cases change an in-memory image only.
"""
import argparse
import copy
import hashlib
import json
from pathlib import Path
import sys

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools" / "sigport"))

from capstone import Cs, CS_ARCH_X86, CS_MODE_64  # noqa: E402
from defs import Tree  # noqa: E402
from peimg import Image  # noqa: E402
from sigdb_check import Resolver, WIDTH, parse  # noqa: E402


def check(ok, message):
    if not ok:
        raise AssertionError(message)
    print("PASS " + message, flush=True)


def matches(image, symbols, spec):
    lo, hi = image.text_va, image.text_va + len(image.text)
    if "scope" in spec:
        scope = symbols[spec["scope"]["symbol"]]
        check(scope["ok"], "mutation scope resolves: " + spec["scope"]["symbol"])
        lo = scope["rva"]
        hi = min(hi, lo + spec["scope"]["size"])
    rx, holes, _ = parse(spec["pattern"])
    hits = Resolver(image, {}).scan(rx, lo, hi)
    check(len(hits) == 1, "pattern has one match in its scope")
    return hits[0], holes


def changed(image, edits):
    raw = bytearray(image.img)
    for offset, data in edits:
        raw[offset:offset + len(data)] = data
    out = copy.copy(image)
    out.img = bytes(raw)
    return out


def guard_document(doc):
    # Guard patterns have no dependencies on the other services. Keep failure checks focused and fast.
    return {
        "symbols": {k: v for k, v in doc["symbols"].items() if k.startswith(("rules/client.", "@rules/client."))},
        "constants": {k: v for k, v in doc["constants"].items() if k.startswith("rules/client.")},
        "features": {k: v for k, v in doc["features"].items() if k in ("rules.healthbar_guard", "rules.camera_check")},
    }


def check_boundaries(side, image, doc, symbols):
    decoder = Cs(CS_ARCH_X86, CS_MODE_64)
    names = ["rules/FlyGate", "rules/ZoneFlag", "rules/CursorFlagsStored", "rules/CursorFlagsOccupied", "rules/CursorReported",
             "rules/ShroudDrain", "rules/GlideGravity", "rules/GlideStamina", "rules/LocoStateWrite", "rules/FlightGravity"]
    if side == "client":
        names += ["rules/client.HealthbarRay", "rules/client.CameraInput"]
    for name in names:
        site = symbols[name]["rva"]
        found = None
        for spec in doc["symbols"][name]["find"]:
            start, _ = matches(image, symbols, spec)
            if start + spec.get("offset", 0) != site:
                continue
            found = next((i for i in decoder.disasm(image.img[start:site + 16], start) if i.address == site), None)
            break
        check(found is not None, f"{side} {name}: mid hook is on an instruction boundary ({site:#x})")
        print(f"     {found.mnemonic} {found.op_str}")
        if name == "rules/ShroudDrain":
            check(found.mnemonic == "movzx" and found.op_str == "ecx, bl", f"{side} Shroud hook precedes the fog dispatch")
        if name == "rules/client.HealthbarRay":
            check(found.mnemonic == "call", "health-bar ray hook precedes the line-of-sight call")


def check_guard_failures(image, doc, symbols, constants):
    guards = guard_document(doc)
    for field, feature, unaffected in [
        ("rules/client.hb.player_z", "rules.healthbar_guard", "rules.camera_check"),
        ("rules/client.cam.pivot", "rules.camera_check", "rules.healthbar_guard"),
    ]:
        edits = []
        for definition in guards["symbols"].values():
            for spec in definition["find"]:
                if not any(h[0] == field for h in parse(spec["pattern"])[1]):
                    continue
                at, holes = matches(image, symbols, spec)
                for name, kind, offset in holes:
                    if name == field:
                        edits.append((at + offset, (constants[field]["value"] + 4).to_bytes(WIDTH[kind], "little")))
        check(bool(edits), field + " has captured layout fields to mutate")
        syms, consts, features = Resolver(changed(image, edits), guards).run()
        check(all(syms[n]["ok"] for n in guards["features"][feature]["symbols"]), field + " mismatch preserves pattern matches")
        check(not consts[field]["ok"] and not features[feature], field + " fingerprint mismatch disables only its guard")
        check(features[unaffected], unaffected + " still resolves after the other guard's layout changed")

    for name, feature, unaffected in [
        ("rules/client.HealthbarRay", "rules.healthbar_guard", "rules.camera_check"),
        ("@rules/client.LineOfSight.check", "rules.healthbar_guard", "rules.camera_check"),
        ("rules/client.CameraInput", "rules.camera_check", "rules.healthbar_guard"),
    ]:
        spec = guards["symbols"][name]["find"][0]
        at, _ = matches(image, symbols, spec)
        syms, _, features = Resolver(changed(image, [(at, b"\x90")]), guards).run()
        check(not syms[name]["ok"] and not features[feature], name + " missing pattern disables its guard")
        check(features[unaffected], unaffected + " remains available with the other guard's pattern missing")


def check_glide_stick(side, image, doc, symbols, constants, baseline):
    # The boosted glider's pitch stick: PlayerInput.fromClient.movementStick. rules/InputStickRead (the player control
    # program, one strategy per build shape) pins its x and y loads literally; @rules/Loco.input (locomotion) and
    # @rules/Input.stick (the x load at that site) capture its offset, and the two captures must agree.
    check(constants["rules/input.stick"]["ok"] and constants["rules/input.stick"]["value"] == 0x2C0,
          side + " movement stick resolves to PlayerInput+0x2c0 from both captures")
    check(symbols["@rules/Input.stick"]["ok"], side + " the control program's stick capture resolves (any build shape)")
    spec = doc["symbols"]["@rules/Input.stick"]["find"][0]
    at, holes = matches(image, symbols, spec)
    loco_spec = doc["symbols"]["@rules/Loco.input"]["find"][0]
    loco_at, loco_holes = matches(image, symbols, loco_spec)
    for site, captures in [(at, holes), (loco_at, loco_holes)]:
        offset = next(offset for name, kind, offset in captures if name == "rules/input.stick" and kind == "d32")
        check(int.from_bytes(image.img[site + offset:site + offset + 4], "little") == 0x2C0,
              side + " each independent movement-stick capture is PlayerInput+0x2c0")

    # Do not trust a wildcarded second movss: reading another field into local +z would no longer prove stick.y
    # is forward. A changed forward field must disable this optional feature while preserving every other feature.
    decoder = Cs(CS_ARCH_X86, CS_MODE_64)
    site = symbols["rules/InputStickRead"]["rva"]
    loads = [i for i in decoder.disasm(image.img[site:site + 48], site) if i.mnemonic == "movss" and "ptr [" in i.op_str]
    check(len(loads) >= 2 and loads[0].address + loads[0].size - 4 == at + next(o for n, k, o in holes if n == "rules/input.stick"),
          side + " the stick capture is the control program's x load")
    forward = loads[1]
    forward_offset = forward.address + forward.size - 4
    check(int.from_bytes(image.img[forward_offset:forward_offset + 4], "little") == 0x2C4,
          side + " local forward input comes from movementStick.y at +0x2c4")
    _, _, features = Resolver(changed(image, [(forward_offset, (0x2C8).to_bytes(4, "little"))]), doc).run()
    check(not features["rules.glide_stick"] and all(features[n] == ok for n, ok in baseline.items() if n != "rules.glide_stick"),
          side + " a changed forward-axis load disables only rules.glide_stick")
    edits = []
    for site_at, captures in [(at, holes), (loco_at, loco_holes)]:
        offset = next(offset for name, kind, offset in captures if name == "rules/input.stick")
        edits.append((site_at + offset, (0x2C8).to_bytes(4, "little")))
    _, consts, features = Resolver(changed(image, edits), doc).run()
    check(consts["rules/input.stick"]["ok"] and not features["rules.glide_stick"] and
          all(features[n] == ok for n, ok in baseline.items() if n != "rules.glide_stick"),
          side + " agreeing base captures cannot drift away from the pinned forward-axis field")
    syms, consts, features = Resolver(changed(image, [(site, b"\x90")]), doc).run()
    check(not features["rules.glide_stick"] and features["rules.glide"] and features["rules.glide_view"],
          side + " without the stick pattern only rules.glide_stick is off (the camera pitch stands)")
    hole = next((offset, kind) for name, kind, offset in loco_holes if name == "rules/input.stick")
    syms, consts, features = Resolver(changed(image, [(loco_at + hole[0], (0x2C8).to_bytes(WIDTH[hole[1]], "little"))]), doc).run()
    check(not consts["rules/input.stick"]["ok"] and not features["rules.glide_stick"] and features["rules.glide"] and
          features["rules.glide_view"],
          side + " a locomotion stick offset that disagrees with the control program's turns only rules.glide_stick off")


def check_glide_steer(side, image, doc, symbols, constants, baseline):
    # The glider's real pitch (actor_rotation's glider branch): a mid hook on the roll-rate load changes xmm6, this
    # step's bounded pitch change. The patterns' literal bytes pin the register roles; a changed one must turn the
    # optional rules.glide_steer off and leave every other feature as it was.
    feature = "rules.glide_steer"
    check(baseline.get(feature) is True, side + " " + feature + " resolves")
    decoder = Cs(CS_ARCH_X86, CS_MODE_64)
    site = symbols["rules/GlideSteer"]["rva"]
    spec = doc["symbols"]["rules/GlideSteer"]["find"][0]
    at, _ = matches(image, symbols, spec)
    code = list(decoder.disasm(image.img[at:site + 16], at))
    hooked = next((i for i in code if i.address == site), None)
    check(hooked is not None and hooked.mnemonic == "movss" and hooked.op_str.startswith("xmm2, dword ptr [rdi + "),
          f"{side} glider pitch hook is on the roll-rate load, an instruction boundary ({site:#x})")
    text = [(i.mnemonic, i.op_str) for i in code if i.address < site]
    check(("subss", "xmm6, xmm14") in text and ("comiss", "xmm0, xmm2") in text and ("mulss", "xmm6, xmm2") in text,
          side + " before the hook xmm6 = target - pitch (xmm14), bounded by xmm2 (the game's max step)")
    # after the hook the program adds the step to the pitch it measured, with neither register written in between
    after = decoder.disasm(image.img[site:site + 0x200], site)
    use = None
    for i in after:
        if i.mnemonic == "addss" and i.op_str == "xmm6, xmm14":
            use = i
            break
        dst = i.op_str.split(",")[0]
        check(dst not in ("xmm6", "xmm14") or i.mnemonic in ("comiss", "ucomiss"),
              f"{side} nothing writes xmm6 or xmm14 between the hook and their use ({i.address:#x} {i.mnemonic} {i.op_str})")
    check(use is not None, side + " the rebuilt orientation takes pitch + xmm6 (addss xmm6, xmm14)")

    expected = {"rules/glider.yaw_speed": 0x4D0, "rules/glider.pitch_speed": 0x4D4, "rules/glider.roll_speed": 0x4D8,
                "rules/rot.actor_input": 0xD8, "rules/rot.player_input": 0x10, "rules/rot.move_z": 0x194,
                "rules/input.stick_mode": 0x2C8, "rules/rot.ctx": 0x1670}
    for name, value in expected.items():
        check(constants[name]["ok"] and constants[name]["value"] == value, f"{side} {name} = {value:#x}")
    check(constants["rules/input.stick_mode"]["value"] == constants["rules/input.stick"]["value"] + 8,
          side + " the stick's input mode follows movementStick (PlayerInput.fromClient)")
    check(symbols["rules/GlideSteerEntityId"]["ok"] and
          symbols["rules/GlideSteerEntityId"]["rva"] == symbols["rules/CurrentEntityId"]["rva"],
          side + " the rotation program passes its context slot to CurrentEntityId")

    def only_steer_off(edits, why):
        _, _, features = Resolver(changed(image, edits), doc).run()
        check(not features[feature] and all(features[n] == ok for n, ok in baseline.items() if n != feature),
              side + " " + why + " turns only " + feature + " off")

    # a register byte of the site pattern: subss xmm6, xmm14 -> subss xmm6, xmm13
    sub = next(i for i in code if i.mnemonic == "subss" and i.op_str == "xmm6, xmm14")
    only_steer_off([(sub.address + len(sub.bytes) - 1, bytes([sub.bytes[-1] - 1]))], "a changed pitch register at the site")
    # a register byte of the mode-0 target: addss xmm8, xmm14 -> addss xmm8, xmm13
    target = doc["symbols"]["rules/GlideSteerInput"]["find"][0]
    tat, _ = matches(image, symbols, target)
    tcode = list(decoder.disasm(image.img[tat:tat + parse(target["pattern"])[2]], tat))
    add = next(i for i in tcode if i.mnemonic == "addss" and i.op_str == "xmm8, xmm14")
    only_steer_off([(add.address + len(add.bytes) - 1, bytes([add.bytes[-1] - 1]))], "a changed pitch register in the target")
    # the pitch rate read by the target and the step disagree
    mov = next(i for i in code if i.mnemonic == "movss" and i.op_str.startswith("xmm2, dword ptr [rdi + 0x4d4]"))
    only_steer_off([(mov.address + 4, (0x4D0).to_bytes(4, "little"))], "a disagreeing pitch-rate offset")
    # the context slot's call goes elsewhere: the resolver cannot compare two symbols, kiln.rules' install does
    # (steer.cpp: rules/GlideSteerEntityId must be rules/CurrentEntityId, or the hook stays off)
    ctx = doc["symbols"]["@rules/GlideSteer.ctx"]["find"][0]
    cat, choles = matches(image, symbols, ctx)
    rel = next(offset for name, kind, offset in choles if kind == "rel32")
    old = int.from_bytes(image.img[cat + rel:cat + rel + 4], "little", signed=True)
    syms, _, features = Resolver(changed(image, [(cat + rel, (old + 16).to_bytes(4, "little", signed=True))]), doc).run()
    usable = features[feature] and syms["rules/GlideSteerEntityId"]["rva"] == syms["rules/CurrentEntityId"]["rva"]
    check(not usable and all(features[n] == ok for n, ok in baseline.items() if n != feature),
          side + " a context slot passed to another function is refused by the install check only")
    for name in ["rules/GlideSteerInput", "rules/GlideSteer", "@rules/GlideSteer.ctx"]:
        s = doc["symbols"][name]["find"][0]
        sat, _ = matches(image, symbols, s)
        only_steer_off([(sat, b"\x90")], "a missing " + name)
        if "scope" not in s:
            size = parse(s["pattern"])[2]
            only_steer_off([(image.text_va + len(image.text) - size, image.img[sat:sat + size])], "an ambiguous " + name)


def disp(v):
    return str(v) if v < 10 else hex(v)  # capstone's text of a displacement


def check_falls(side, image, doc, symbols, constants, baseline):
    # NoGlider and FallSpeed (falls.cpp; docs/re/rules.md 7.2 and 7.3): two mid hooks at join points of
    # player_can_trigger_glider and gravity_apply_velocity_actor. Each feature is optional: a changed pattern turns only it
    # off, and every other feature stays as it was.
    decoder = Cs(CS_ARCH_X86, CS_MODE_64)
    for feature in ("rules.no_glider", "rules.fall_speed"):
        check(baseline.get(feature) is True, side + " " + feature + " resolves")

    site = symbols["rules/GliderAllowed"]["rva"]
    code = list(decoder.disasm(image.img[site - 2:site + 0x18], site - 2))
    check(code[0].mnemonic == "xor" and code[0].op_str == "cl, cl" and code[1].address == site,
          f"{side} the glider check's 'no' path (xor cl, cl) runs into the hook site ({site:#x})")
    text = [(i.mnemonic, i.op_str) for i in code[1:]]
    check(("shr", "eax, 6") in text and ("and", "al, 1") in text and ("cmp", "al, cl") in text,
          side + " at the site cl (the answer) is compared with PlayerState's CanTriggerGlider bit, so cl is read after the hook")
    joins = [a for a in range(site - 0x100, site - 1)
             if (image.img[a] == 0xEB or 0x70 <= image.img[a] <= 0x7F) and a + 2 + int.from_bytes(image.img[a + 1:a + 2], "little", signed=True) == site
             or image.img[a] == 0xE9 and a + 5 + int.from_bytes(image.img[a + 1:a + 5], "little", signed=True) == site]
    check(bool(joins), side + " the site is a join: a branch from the 'yes' path lands on it")

    gravity, limit = symbols["rules/GlideGravity"]["rva"], symbols["rules/FallLimit"]["rva"]
    check(0 < limit - gravity < 0x200, f"{side} the top-speed site follows the gravity site in the same program ({gravity:#x}, {limit:#x})")
    between = list(decoder.disasm(image.img[gravity:limit + 0x10], gravity))
    check(any(i.address == limit for i in between), side + " the top-speed site is an instruction boundary from the gravity site")
    check(all(not i.op_str.startswith("rbp") for i in between if i.address < limit),
          side + " nothing writes rbp between the two sites: the Actor and Velocity slots are the same frame's")
    velocity = constants["rules/grav.velocity"]["value"]
    actor = constants["rules/grav.actor"]["value"]
    check(constants["rules/grav.velocity"]["ok"] and constants["rules/velocity.y"]["ok"] and velocity >= 0x80 and actor >= 0x80,
          side + " the frame slots are below rbp (int8 displacements)")
    at = next(i for i in between if i.address == limit)
    rest = [i for i in between if i.address >= limit]
    check(at.mnemonic == "mov" and at.op_str == f"rax, qword ptr [rbp - {disp(0x100 - velocity)}]",
          f"{side} at the site rax takes the Velocity from rbp - {0x100 - velocity:#x}")
    check(("xorps", "xmm6, xmm9") in [(i.mnemonic, i.op_str) for i in rest] and
          ("maxss", f"xmm6, dword ptr [rax + {disp(constants['rules/velocity.y']['value'])}]") in [(i.mnemonic, i.op_str) for i in rest],
          side + " after the site xmm6 (the top falling speed, positive) is negated and holds the velocity's y")
    feed = [i for i in between if i.address < limit and i.op_str.startswith("xmm6")]
    check(feed and feed[-1].mnemonic == "movaps", side + " the last write of xmm6 before the site is the top speed the game read")
    check(any(i.op_str == f"rcx, qword ptr [rbp - {disp(0x100 - actor)}]" for i in between if i.address < limit),
          side + " the top speed is read for the Actor at the grav.actor slot")

    def only_off(feature, edits, why):
        _, _, features = Resolver(changed(image, edits), doc).run()
        check(not features[feature] and all(features[n] == ok for n, ok in baseline.items() if n != feature),
              side + " " + why + " turns only " + feature + " off")

    for name, feature in (("rules/GliderAllowed", "rules.no_glider"), ("rules/FallLimit", "rules.fall_speed")):
        spec = doc["symbols"][name]["find"][0]
        sat, _ = matches(image, symbols, spec)
        only_off(feature, [(sat, b"\x90")], "a missing " + name)
        size = parse(spec["pattern"])[2]
        only_off(feature, [(image.text_va + len(image.text) - size, image.img[sat:sat + size])], "an ambiguous " + name)


def check_tuning(side, image, doc, symbols, constants, baseline):
    # Tool tuning (tuning.cpp; docs/re/rules.md 4.1, since 0.2.0-dev.32.16): rules.tool_radius links on gameplay/TerraformImpact
    # and reads the Terraforming native's argument places (static constants); rules.mine_any rides rules.dig's TerrainDamage
    # hook. Neither has a capture of its own: each turns off with exactly what it reads, and nothing else follows it.
    check(baseline.get("rules.mine_any") is True, side + " rules.mine_any resolves")
    # the reach check reads the base list kiln.tools' build area reads: the radius resolves wherever that list does
    check(baseline.get("rules.tool_radius") is (baseline.get("tools.build_area") is True),
          side + " rules.tool_radius resolves exactly where the base list (tools.build_area's names) does")
    radius = doc["features"]["rules.tool_radius"]
    names = ("root", "type", "damage", "range", "range_flatten", "transform")
    check(set(radius["symbols"]) == {"gameplay/TerraformImpact", "@gameplay/TerraformImpact.args"} and
          set(radius["constants"]) == {"gameplay/impact.arg_offset", "gameplay/impact.arg_base", "gameplay/impact.arg_stride"} |
          {"rules/terraform.arg_" + n for n in names} |
          {"tools/area.access_zones", "tools/area.bases", "tools/area.count", "tools/area.shape", "build/zone.stride"},
          side + " rules.tool_radius reads the impact's argument table, the six argument places and the base list (reach check) only")
    places = {n: constants["rules/terraform.arg_" + n]["value"] for n in names}
    check(places == {"root": 0, "type": 2, "damage": 3, "range": 5, "range_flatten": 7, "transform": 1},
          side + " the argument places are the Terraforming native's (root 0, transform 1, type 2, damage 3, range 5, rangeFlatten 7)")
    check(doc["features"]["rules.mine_any"].get("requires") == ["rules.dig"] and
          doc["features"]["rules.mine_any"]["symbols"] == ["rules/TerrainDamage"],
          side + " rules.mine_any needs rules.dig and its terrain damage site only")
    readers = sorted(n for n, f in doc["features"].items() if "rules/TerrainDamage" in f.get("symbols", ()))
    check(readers == ["rules.dig", "rules.mine_any"], side + " only rules.dig and rules.mine_any read rules/TerrainDamage")

    spec = doc["symbols"]["rules/TerrainDamage"]["find"][0]
    sat, _ = matches(image, symbols, spec)
    size = parse(spec["pattern"])[2]
    for edits, why in (([(sat, b"\x90")], "a missing"), ([(image.text_va + len(image.text) - size, image.img[sat:sat + size])], "an ambiguous")):
        _, _, features = Resolver(changed(image, edits), doc).run()
        check(not features["rules.dig"] and not features["rules.mine_any"] and features["rules.tool_radius"] == baseline["rules.tool_radius"] and
              all(features[n] == ok for n, ok in baseline.items() if n not in ("rules.dig", "rules.mine_any")),
              side + " " + why + " rules/TerrainDamage turns off rules.dig and rules.mine_any only (rules.tool_radius stays)")


def check_storage(side, image, doc, symbols, constants):
    # Storage's dependencies are isolated so a failed optional hook cannot suppress building/crafting elsewhere.
    name = "rules/UpgradeStoragePaid"
    subset = {
        "symbols": {k: doc["symbols"][k] for k in (name, "rules/ApplyMaterials")},
        "constants": {"items/tx.operator": {"value": constants["items/tx.operator"]["value"]}},
        "features": {"rules.storage": doc["features"]["rules.storage"],
                     "rules.costs": {"symbols": ["rules/ApplyMaterials"]}},
    }
    spec = doc["symbols"][name]["find"][0]
    at, _ = matches(image, symbols, spec)
    ret = symbols[name]["rva"]
    call = next(Cs(CS_ARCH_X86, CS_MODE_64).disasm(image.img[ret - 5:ret], ret - 5))
    check(call.mnemonic == "call" and int(call.op_str, 16) == symbols["rules/InventoryPay"]["rva"],
          side + " storage return address follows the resolved inventory payment call")
    _, _, base = Resolver(image, subset).run()
    check(base["rules.storage"] and base["rules.costs"], side + " isolated storage baseline resolves")
    _, _, missing = Resolver(changed(image, [(at, b"\x90")]), subset).run()
    check(not missing["rules.storage"] and missing["rules.costs"], side + " missing storage pattern disables only storage")
    size = parse(spec["pattern"])[2]
    duplicate = image.text_va + len(image.text) - size
    _, _, ambiguous = Resolver(changed(image, [(duplicate, image.img[at:at + size])]), subset).run()
    check(not ambiguous["rules.storage"] and ambiguous["rules.costs"], side + " ambiguous storage pattern disables only storage")
    no_operator = copy.deepcopy(subset)
    no_operator["constants"]["items/tx.operator"] = {"min_votes": 1}
    _, _, absent = Resolver(image, no_operator).run()
    check(not absent["rules.storage"] and absent["rules.costs"], side + " missing transaction operator disables only storage")


def check_time_scale(side, image, doc, symbols):
    time = {
        "symbols": {k: v for k, v in doc["symbols"].items() if k.startswith(("time/", "@time."))},
        "constants": {k: v for k, v in doc["constants"].items() if k.startswith("time/")},
        "features": {k: v for k, v in doc["features"].items() if k.startswith("time.")},
    }
    name = "time/SetTimeScale"
    spec = time["symbols"][name]["find"][0]
    at, _ = matches(image, symbols, spec)
    _, _, base = Resolver(image, time).run()
    check(base["time.scale"] and base["time.read"] and base["time.set"], side + " clock read/set/scale baseline resolves")
    size = parse(spec["pattern"])[2]
    for edits, reason in [([(at, b"\x90")], "missing"),
                          ([(image.text_va + len(image.text) - size, image.img[at:at + size])], "ambiguous")]:
        _, _, features = Resolver(changed(image, edits), time).run()
        check(not features["time.scale"] and features["time.read"] and features["time.set"],
              side + " " + reason + " scale hook preserves the existing time API")


def check_creative(side, image, doc, symbols):
    names = ["rules.storage", "rules.craft", "rules.consume", "rules.consume_buff", "items.pide_options"]
    if side == "client":
        names += ["rules.map_reveal", "rules.craft_ui"]
    selected = set()
    for name in names:
        selected.update(doc["features"][name].get("symbols", []))
    # Follow scoped definitions; captured-only targets (InventoryPay, RecipePayAlt, level indices) have no definition.
    pending = list(selected)
    while pending:
        for spec in doc["symbols"].get(pending.pop(), {}).get("find", []):
            dep = spec.get("scope", {}).get("symbol")
            if dep and dep not in selected:
                selected.add(dep)
                pending.append(dep)
    subset = {"symbols": {n: doc["symbols"][n] for n in selected if n in doc["symbols"]},
              "constants": {n: doc["constants"][n] for name in names
                            for n in doc["features"][name].get("constants", [])},
              "features": {n: doc["features"][n] for n in names}}
    _, _, baseline = Resolver(image, subset).run()
    check(all(baseline.values()), side + " creative hooks and gear options resolve independently")

    calls = [("rules/RecipePaid", "rules/InventoryPay", 0),
             ("rules/RecipePaid", "rules/RecipePayAlt", 7),
             ("rules/AmmoConsumed", "items/InventoryRemoveItems", 0),
             ("rules/CostConsumed", "items/InventoryRemoveItems", 0),
             ("rules/BuffConsumed", "items/InventoryRemoveItems", 0)]
    decoder = Cs(CS_ARCH_X86, CS_MODE_64)
    for name, target, delta in calls:
        ret = symbols[name]["rva"] + delta
        instruction = next(decoder.disasm(image.img[ret - 5:ret], ret - 5))
        check(instruction.mnemonic == "call" and int(instruction.op_str, 16) == symbols[target]["rva"],
              side + " " + name + f"+{delta}: direct call returns from the expected target")
    spawn = symbols["items/PideSpawn"]["rva"]
    start = symbols["items/CreatePide"]["rva"]
    check(any(i.address == spawn for i in decoder.disasm(image.img[start:spawn + 16], start)),
          side + " gear options mid hook is on an instruction boundary inside createPide")
    current = int.from_bytes(image.img[symbols["items/PideLevelIndex"]["rva"]:][:4], "little")
    maximum = int.from_bytes(image.img[symbols["items/PideLevelMaxIndex"]["rva"]:][:4], "little")
    check({current, maximum} == {0, 1}, side + " the Level override has distinct in-bounds current and max indices")

    cases = [("rules/UpgradeStoragePaid", "rules.storage"), ("rules/RecipePaid", "rules.craft"),
             ("rules/AmmoConsumed", "rules.consume"), ("rules/CostConsumed", "rules.consume"),
             ("rules/BuffConsumed", "rules.consume_buff"),
             ("items/PideSpawn", "items.pide_options"), ("@items/CreatePide.fields", "items.pide_options")]
    if side == "client":
        cases += [("@rules/client.FogDiscover.body", "rules.map_reveal"),
                  ("@rules/client.FogDiscover.caller", "rules.map_reveal"),
                  ("rules/client.CraftableAmount", "rules.craft_ui")]
    for name, feature in cases:
        spec = subset["symbols"][name]["find"][0]
        at, _ = matches(image, symbols, spec)
        size = parse(spec["pattern"])[2]
        duplicate = image.text_va + len(image.text) - size
        if "scope" in spec:
            duplicate = symbols[spec["scope"]["symbol"]]["rva"] + spec["scope"]["size"] - size
        check(duplicate >= at + size or duplicate + size <= at, name + " mutation does not overlap its original pattern")
        for edits, reason in [([(at, b"\x90")], "missing"),
                              ([(duplicate, image.img[at:at + size])], "ambiguous")]:
            _, _, features = Resolver(changed(image, edits), subset).run()
            check(not features[feature] and all(ok for n, ok in features.items() if n != feature),
                  side + " " + reason + " " + name + " disables only " + feature)


def check_character_flight(side, image, doc, symbols):
    names = ["rules.flight", "rules.consume_buff", "rules.costs"]
    selected = {s for n in names for s in doc["features"][n].get("symbols", [])}
    selected.add("@rules/FlyGate.entity")  # supplies the shared CurrentEntityId capture
    pending = list(selected)
    while pending:
        for spec in doc["symbols"].get(pending.pop(), {}).get("find", []):
            dep = spec.get("scope", {}).get("symbol")
            if dep and dep not in selected:
                selected.add(dep)
                pending.append(dep)
    subset = {"symbols": {n: doc["symbols"][n] for n in selected if n in doc["symbols"]},
              "constants": {n: doc["constants"][n] for name in names for n in doc["features"][name].get("constants", [])},
              "features": {n: doc["features"][n] for n in names}}
    # Building's unrelated program-table constants are resolved outside this focused pattern-mutation test.
    subset["features"]["rules.costs"] = {"symbols": ["rules/ApplyMaterials"]}
    _, _, baseline = Resolver(image, subset).run()
    check(all(baseline.values()), side + " isolated flight, consume and building patterns resolve")
    for name in ["rules/LocoStateWrite", "rules/FlightGravity", "rules/FlightMover", "@rules/FlightGravity.actor",
                 "@rules/FlightMover.dynloco", "@rules/FlightMover.actor", "@rules/FlightMover.locomotion",
                 "@rules/FlightMover.rows"]:
        spec = subset["symbols"][name]["find"][0]
        at, _ = matches(image, symbols, spec)
        size = parse(spec["pattern"])[2]
        duplicate = image.text_va + len(image.text) - size
        if "scope" in spec:
            duplicate = symbols[spec["scope"]["symbol"]]["rva"] + spec["scope"]["size"] - size
        for edits, reason in [([(at, b"\x90")], "missing"),
                              ([(duplicate, image.img[at:at + size])], "ambiguous")]:
            _, _, features = Resolver(changed(image, edits), subset).run()
            check(not features["rules.flight"] and features["rules.consume_buff"] and features["rules.costs"],
                  side + " " + reason + " " + name + " disables flight while keeping consumption and building")


def check_flight_rows(side, image, symbols, constants):
    """flight.cpp hands the BuildingFlying mover a private copy of the Locomotion rows for the length of the call: the
    mover must read the iterator's Locomotion slot once, use it for the spring-acceleration row only, and pick the row
    as slot + spring_rows + 16 x (InSneakMode + 2 x Strafing)."""
    check(constants["rules/flight.locomotion"]["value"] == 0x10 and constants["rules/flight.spring_rows"]["value"] == 4,
          side + " the mover's Locomotion slot is +0x10 and its rows start at +4 (velocityDefault)")
    mover = symbols["rules/FlightMover"]["rva"]
    decoder = Cs(CS_ARCH_X86, CS_MODE_64)
    decoder.detail = True
    body = []
    for ins in decoder.disasm(image.img[mover:mover + 0x400], mover):
        body.append(ins)
        if ins.mnemonic == "ret":
            break
    check(body and body[-1].mnemonic == "ret", side + " the mover's body ends in one ret")
    slot = constants["rules/flight.locomotion"]["value"]
    reads = [i for i in body if i.op_str.endswith("[rsi + %#x]" % slot)]
    check(len(reads) == 1 and reads[0].mnemonic == "mov" and reads[0].op_str.startswith("rbp,"),
          side + " the mover reads the Locomotion slot once, into rbp")
    uses = [i for i in body if "rbp" in i.op_str and i.address > reads[0].address]
    restores = [i for i in uses if i.op_str.startswith("rbp, qword ptr [r11")]
    check([i.mnemonic + " " + i.op_str for i in uses if i not in restores] == ["add r8, rbp"] and len(restores) == 1,
          side + " rbp (the Locomotion slot) is used for the row only, then restored")
    text = [i.mnemonic + " " + i.op_str for i in body]
    rows = text.index("add r8, rbp")
    before = text[rows - 6:rows]
    check(all(x in before for x in ("lea r8, [rcx + rbx*2]", "shl r8, 4", "add r8, %s" % (lambda v: str(v) if v < 10 else hex(v))(constants["rules/flight.spring_rows"]["value"]))),
          side + " the row is Locomotion + 4 + 16 x (InSneakMode + 2 x Strafing)")
    hands = [i for i in body if i.mnemonic in ("mov", "lea") and
             i.op_str.split(",")[0] in ("rcx", "rdx", "r8", "r9") and i.op_str.split(",", 1)[1].strip() in ("rsi", "[rsi]")]
    check(not hands, side + " the mover hands the iterator itself to no callee")


def check_noclip(side, image, doc, symbols, constants):
    names = ["rules.noclip", "rules.flight"]
    selected = {s for n in names for s in doc["features"][n].get("symbols", [])}
    selected.add("@rules/FlyGate.entity")  # supplies the shared CurrentEntityId capture
    pending = list(selected)
    while pending:
        for spec in doc["symbols"].get(pending.pop(), {}).get("find", []):
            dep = spec.get("scope", {}).get("symbol")
            if dep and dep not in selected:
                selected.add(dep)
                pending.append(dep)
    subset = {"symbols": {n: doc["symbols"][n] for n in selected if n in doc["symbols"]},
              "constants": {n: doc["constants"][n] for name in names for n in doc["features"][name].get("constants", [])},
              "features": {n: doc["features"][n] for n in names}}
    _, _, baseline = Resolver(image, subset).run()
    check(all(baseline.values()), side + " isolated NoClip and flight patterns resolve")
    step = symbols["rules/ResolveActorCollider"]["rva"]
    off = symbols["rules/ResolveActorColliderOff"]["rva"]
    check(constants["rules/resolve.collider"]["value"] == 0xC0 and constants["rules/resolve.dynloco"]["value"] == 0x90 and
          constants["rules/collider.enabled"]["value"] == 5 and constants["rules/collider.results_set"]["value"] == 0x50,
          side + " collision step: the MovementCollider record at +0xc0, DynamicLocomotion's at +0x90, isEnabled at +5, results.m_isSet at +0x50")
    # The step's own code, as the hook relies on it: rsi is the 6th argument, r15 the MovementCollider, and a 0 in
    # isEnabled branches to the exit that only clears the results.
    md = Cs(CS_ARCH_X86, CS_MODE_64)
    head = list(md.disasm(image.img[step:step + 0x90], step))
    text = [f"{i.mnemonic} {i.op_str}" for i in head]
    check("lea rbp, [rsp - 0x5c8]" in text and "mov rsi, qword ptr [rbp + 0x638]" in text,
          side + " collision step: rsi is loaded from the 6th argument's stack slot (0x5c8 + 8 pushes + 0x30)")
    at = text.index("cmp byte ptr [r15 + 5], 0")
    check("mov r15, qword ptr [rdi]" in text[:at] and "lea rdi, [rsi + 0xc0]" in text[:at],
          side + " collision step: the tested byte is in the MovementCollider record's data")
    branch = next(i for i in head[at + 1:at + 4] if i.mnemonic == "je")
    # the compare's flags reach the branch: only moves in between
    check(all(i.mnemonic == "mov" for i in head[at + 1:head.index(branch)]) and int(branch.op_str, 16) == off and off > step,
          side + " collision step: isEnabled 0 branches to the captured exit, before anything is traced")
    # the exit itself: unset the results (marking the component written when a tracker is there), then the epilogue
    tail = list(md.disasm(image.img[off:off + 59], off))
    exit_text = [f"{i.mnemonic} {i.op_str}" for i in tail]
    check(exit_text[0] == "cmp byte ptr [r15 + 0x50], 0" and exit_text[-2] == "mov byte ptr [rax + 0x50], 0" and
          exit_text[-3] == "mov rax, qword ptr [rdi]" and sum(t.startswith("call ") for t in exit_text) == 1 and
          not any(t.startswith(("movups", "movaps", "movsd", "movss")) for t in exit_text),
          side + " the exit only unsets the collision results (one call: mark written); it writes no position")
    epilogue = int(tail[1].op_str, 16)
    check(tail[1].mnemonic == "je" and tail[-1].mnemonic == "jmp" and int(tail[-1].op_str, 16) == epilogue and epilogue < off,
          side + " both of the exit's ways out go to one place")
    end = [f"{i.mnemonic} {i.op_str}" for i in md.disasm(image.img[epilogue:off], epilogue)]
    check(end[0] == "add rsp, 0x6c8" and end[-1].strip() == "ret" and all(t.startswith("pop ") for t in end[1:-1]) and len(end) == 10,
          side + " and that place is the function's epilogue: the frame released, eight pops, ret")
    for name in ["rules/ResolveActorCollider", "@rules/ResolveActorCollider.dynloco"]:
        spec = subset["symbols"][name]["find"][0]
        at, _ = matches(image, symbols, spec)
        size = parse(spec["pattern"])[2]
        duplicate = image.text_va + len(image.text) - size
        if "scope" in spec:
            duplicate = symbols[spec["scope"]["symbol"]]["rva"] + spec["scope"]["size"] - size
        for edits, reason in [([(at, b"\x90")], "missing"),
                              ([(duplicate, image.img[at:at + size])], "ambiguous")]:
            _, _, features = Resolver(changed(image, edits), subset).run()
            check(not features["rules.noclip"] and features["rules.flight"],
                  side + " " + reason + " " + name + " disables NoClip while keeping character flight")

    def only_noclip_off(edits, why):
        _, _, features = Resolver(changed(image, edits), subset).run()
        check(not features["rules.noclip"] and features["rules.flight"], side + " " + why + " disables NoClip alone")

    # A changed frame (another argument order or stack size) must not resolve: the 6th argument is part of the pattern.
    frame = step + bytes(image.img[step:step + 0x60]).index(bytes.fromhex("488bb538060000")) + 3
    only_noclip_off([(frame, b"\x40")], "a collision step that loads rsi from another argument slot")
    # The branch must lead to the results-clearing exit: one that goes elsewhere keeps the prefix but not the feature.
    rel = branch.address + 2
    only_noclip_off([(rel, (0).to_bytes(4, "little"))], "an isEnabled branch that falls through to the next instruction")
    elsewhere = (epilogue - (branch.address + 6)) & 0xFFFFFFFF
    only_noclip_off([(rel, elsewhere.to_bytes(4, "little"))], "an isEnabled branch straight to the epilogue (results left set)")
    # ... and the exit must be the one fingerprinted: its write and both of its jumps
    clear = off + bytes(image.img[off:off + 59]).index(bytes.fromhex("c6405000"))
    only_noclip_off([(clear + 3, b"\x01")], "an exit that sets the results instead of unsetting them")
    only_noclip_off([(clear + 2, b"\x51")], "an exit that writes another byte of the component")
    only_noclip_off([(off + 5, b"\x75")], "an exit whose first test is inverted")
    only_noclip_off([(off + 57, b"\xeb\x00")], "an exit that falls out of the function instead of returning")


def check_landing(side, path, image, doc, symbols, constants, baseline):
    # ProtectedTeleport's readiness read (landing.cpp, since 0.2.0-dev.32.17): the byte the collision step tests second,
    # MovementCollider.isWorldColliderReady. Not 0 runs the sweep; 0 copies the last position back over the current one,
    # so a player whose voxels are not loaded stays where it was. kiln.rules only reads it.
    check(baseline.get("rules.landing") is True, side + " rules.landing resolves")
    check(constants["rules/collider.ready"]["ok"] and constants["rules/collider.ready"]["value"] == 4,
          side + " collision step: isWorldColliderReady at MovementCollider +4")
    step = symbols["rules/ResolveActorCollider"]["rva"]
    spec = doc["symbols"]["@rules/ResolveActorCollider.ready"]["find"][0]
    at, _ = matches(image, symbols, spec)
    md = Cs(CS_ARCH_X86, CS_MODE_64)
    code = list(md.disasm(image.img[step:at + 0x60], step))
    text = [f"{i.mnemonic} {i.op_str}" for i in code]
    test = text.index("cmp byte ptr [r15 + 4], 0")
    load = text.index("mov r15, qword ptr [rdi]")
    check(load < text.index("cmp byte ptr [r15 + 5], 0") < test and
          not any(i.op_str.startswith(("r15,", "r15d,")) for i in code[load + 1:test]),
          side + " the ready byte is read from the same MovementCollider data as isEnabled (r15 not written in between)")
    branch = next(i for i in code[test + 1:test + 4] if i.mnemonic == "jne")
    check(all(i.mnemonic == "movaps" for i in code[test + 1:code.index(branch)]) and int(branch.op_str, 16) > branch.address,
          side + " the ready test's flags reach a forward jne (only register saves in between)")
    held = code[code.index(branch) + 1:code.index(branch) + 4]
    check(f"{held[0].mnemonic} {held[0].op_str}" == "mov rdx, qword ptr [rsi + 0x30]" and
          f"{held[1].mnemonic} {held[1].op_str}" == "lea rcx, [rsi + 0x60]",
          side + " not ready: the step copies the iterator's last position (+0x30) towards the current one (+0x60)")

    def only_landing_off(edits, why):
        _, _, features = Resolver(changed(image, edits), doc).run()
        check(not features["rules.landing"] and all(features[n] == ok for n, ok in baseline.items() if n != "rules.landing"),
              side + " " + why + " turns only rules.landing off")

    size = parse(spec["pattern"])[2]
    duplicate = step + spec["scope"]["size"] - size
    only_landing_off([(at, b"\x90")], "a missing @rules/ResolveActorCollider.ready")
    only_landing_off([(duplicate, image.img[at:at + size])], "an ambiguous @rules/ResolveActorCollider.ready")

    # The teleport count a game reads is the client world's (landing.cpp "Worlds"): the game's usage rule, pinned by
    # rules/ComponentUsage and its two probes, gives a type the registry's replication bit when a server program writes
    # it (usage 0x10) and a client-world program reads it (usage 1); a tracked write of such a type queues the entity for
    # the client channel. This build's program record (sigdb/programs, read from the same exe) says which programs do.
    for name in ("rules/ComponentUsage", "@rules/ComponentUsage.bits", "@rules/ComponentUsage.replicated"):
        check(symbols[name]["ok"], side + " " + name + " resolves")
    check(constants["rules/usage.byte"]["ok"] and constants["rules/usage.byte"]["value"] == 0xB0,
          side + " the usage byte is the descriptor's +0xb0 (kiln.repl's kDescUsage) in all four places")
    mask = constants.get("world/registry.replicated", {})
    check(constants["rules/usage.replicated"]["ok"] and mask.get("ok") and
          constants["rules/usage.replicated"]["value"] == mask["value"],
          side + " the bit the rule sets is the registry's replication mask (world/registry.replicated)")
    sha = hashlib.sha256(Path(path).read_bytes()).hexdigest()
    record = json.loads((ROOT / "sigdb" / "programs" / side / (sha + ".json")).read_text())
    reads = ("read", "read_opt", "with", "other_read")
    writes = ("write", "write_opt", "other_write", "other_write_unser")
    usage, who = 0, []
    for program in record["programs"]:
        lists, client = program.get("lists", {}), program.get("flags", 0) & 1
        named = lambda keys: any(t.split("::")[-1] == "TeleportCount" for k in keys for t in lists.get(k, []))  # noqa: E731
        bits = (1 if client else 8) * named(reads) | (2 if client else 0x10) * named(writes)
        if bits:
            usage |= bits
            who.append(f"{program['name']} 0x{bits:x}")
    check(usage & 1 and usage & 0x10, side + f" TeleportCount on {sha[:8]}: usage 0x{usage:x} ({', '.join(who)}): "
          "the replication bit, so the client world's copy follows the server's")

    rule = doc["symbols"]["@rules/ComponentUsage.replicated"]["find"][0]
    at, _ = matches(image, symbols, rule)
    test = image.img.index(b"\xa8\x10", at)
    check(test - at == 0xF, side + " the replication rule tests usage 0x10 first")
    only_landing_off([(test + 1, b"\x20")], "a replication rule that no longer asks for a server program's write")
    bits = doc["symbols"]["@rules/ComponentUsage.bits"]["find"][0]
    at, _ = matches(image, symbols, bits)
    read = image.img.index(b"\xb8\x08\x00\x00\x00", at)
    only_landing_off([(read + 1, b"\x01")], "a usage pass that no longer tells a server program's read")


# Building Tools 0.34.0 (github.com/AleksanderWojtal-CC/Enshrouded-BuildingTools, src/main.cpp SIG_CURSOR_FLAGS and
# SIG_MISSING_CALL) finds rules/CursorFlags by its first 42 bytes, once, 4 s after it loads, then redirects the game's
# calls to it (four on the client, two on the server); its MissingCall signature is the material check's call and the store after it (entry + 0xe2 ..
# + 0xfa). Kiln's cursor waivers hook below both (cursor.cpp), so the two work in either load order.
BT_ENTRY = 42
BT_MISSING = (0xE2, 0xFA)
MATERIAL_CHECK = {"server": 0x99750, "client": 0x28AB60}


def kiln_patch(image, site):
    """What kiln.hooks writes at `site`: a 5-byte jump, the rest of the instructions it moves filled with nop."""
    decoder = Cs(CS_ARCH_X86, CS_MODE_64)
    moved = 0
    for i in decoder.disasm(image.img[site:site + 32], site):
        moved += i.size
        if moved >= 5:
            break
    return changed(image, [(site, b"\xe9\x11\x11\x11\x11" + b"\x90" * (moved - 5))]), moved


def calls_to(image, target):
    raw, lo, hi = image.img, image.text_va, image.text_va + len(image.text)
    n, i = 0, raw.find(b"\xe8", lo, hi)
    while i != -1:
        if i + 5 <= hi and i + 5 + int.from_bytes(raw[i + 1:i + 5], "little", signed=True) == target:
            n += 1
        i = raw.find(b"\xe8", i + 1, hi)
    return n


def check_cursor(side, image, doc, symbols):
    entry, site = symbols["rules/CursorFlags"]["rva"], symbols["rules/CursorFlagsStored"]["rva"]
    check(site == entry + 0xFA, f"{side} the cursor waivers' site is rules/CursorFlags + 0xfa ({site:#x})")
    decoder = Cs(CS_ARCH_X86, CS_MODE_64)
    body = list(decoder.disasm(image.img[entry:entry + 0x2A0], entry))
    ret = next(i for i in body if i.mnemonic == "ret")
    before = [i for i in body if i.address < site]
    after = [i for i in body if site <= i.address <= ret.address]
    text = lambda i: f"{i.mnemonic} {i.op_str}"
    check(text(before[-1]) == "mov dword ptr [rbx], edx", f"{side} the site follows the store of the final flags")
    check(text(after[0]) == "cmp byte ptr [rdi + 0x54], r15b" and after[1].mnemonic == "jne",
          f"{side} the site's instructions: cmp (4 bytes) and jne rel32 (moved by safetyhook)")
    regs = ("rbx", "ebx", "bx", "bl", "rsi", "esi", "si", "sil")
    writes = [text(i) for i in before if i.op_str.split(",")[0] in regs and i.mnemonic not in ("cmp", "test", "push", "bt")]
    check(writes == ["mov rsi, rdx", "mov rbx, rcx"], f"{side} rbx (the flags) and rsi (the cursor context) are set once at the entry")
    call = next(i for i in reversed(before) if i.mnemonic == "call")
    check(int(call.op_str, 16) == MATERIAL_CHECK[side] and text(before[before.index(call) - 1]) == "mov rcx, rsi",
          f"{side} the material check takes rsi as the cursor context, right before the store")
    over = [text(i) for i in before if i.mnemonic.startswith("j") and i.op_str.startswith("0x") and int(i.op_str, 16) > site]
    check(not over, f"{side} no branch before the site jumps over it: every path passes it")
    stores = [text(i) for i in after if i.op_str.startswith("dword ptr [rbx]") and i.mnemonic not in ("cmp", "test", "bt")]
    check(stores == ["or dword ptr [rbx], 0x100"], f"{side} after the site the game only sets bit 8 (AreaOccupied, the collider query)")
    check(not any(i.mnemonic == "ret" for i in before), f"{side} the function does not return before the site")

    # EMBER #12 (0.2.0-dev.32.2): that bit 8 is waived right after its OR, at rules/CursorFlagsOccupied (entry + 0x252),
    # where the OR and the path without it meet; rbx and rsi are still the flags and the cursor context there.
    occ = symbols["rules/CursorFlagsOccupied"]["rva"]
    check(occ == entry + 0x252, f"{side} the AreaOccupied waiver's site is rules/CursorFlags + 0x252 ({occ:#x})")
    upto = [i for i in body if i.address < occ]
    check(text(upto[-1]) == "or dword ptr [rbx], 0x100" and upto[-2].mnemonic == "je" and int(upto[-2].op_str, 16) == occ,
          f"{side} the occupied site follows the collider's `or [rbx], 0x100`, and the je that skips the OR lands on it too")
    moved = [i for i in body if occ <= i.address < occ + 7]
    check([text(i) for i in moved] == ["xor r8d, r8d", "lea rcx, [rbp - 0x60]"],
          f"{side} the occupied site's 7 moved bytes are xor r8d, r8d and lea rcx, [rbp - 0x60] (no rip-relative operand)")
    targets = [int(i.op_str, 16) for i in body if i.mnemonic.startswith("j") and i.op_str.startswith("0x")]
    check(not any(occ < t < occ + 7 for t in targets), f"{side} no branch lands inside the occupied site's moved bytes")
    check(not [text(i) for i in upto if i.op_str.split(",")[0] in regs and i.mnemonic not in ("cmp", "test", "push", "bt")][2:],
          f"{side} rbx and rsi are not written between the entry and the occupied site")
    late = [text(i) for i in body if occ <= i.address <= ret.address and i.op_str.startswith("dword ptr [rbx]")]
    check(not late, f"{side} after the occupied site the game writes no flag")
    collider_or = upto[-1].address
    skip = [i for i in upto if i.mnemonic.startswith("j") and i.op_str.startswith("0x") and int(i.op_str, 16) > occ]
    check(bool(skip) and all(site <= i.address < collider_or for i in skip),
          f"{side} the paths that skip the occupied site leave after the +0xfa waiver and before the collider's OR")
    patched, moved_n = kiln_patch(image, occ)
    check(moved_n == 7, f"{side} Kiln's patch covers 7 bytes at the occupied site")
    bt_sig, bt_missing = bytes(image.img[entry:entry + BT_ENTRY]), bytes(image.img[entry + BT_MISSING[0]:entry + BT_MISSING[1]])
    lo, hi = image.text_va, image.text_va + len(image.text)
    check(patched.img.find(bt_sig, lo, hi) == entry and bytes(patched.img[entry + BT_MISSING[0]:entry + BT_MISSING[1]]) == bt_missing,
          f"{side} with the occupied hook in, Building Tools still finds CursorFlags and its MissingCall bytes")
    signature = bytes(image.img[entry:entry + BT_ENTRY])
    missing = bytes(image.img[entry + BT_MISSING[0]:entry + BT_MISSING[1]])
    raw, lo, hi = image.img, image.text_va, image.text_va + len(image.text)
    check(raw.find(signature, lo, hi) == entry and raw.find(signature, entry + 1, hi) == -1,
          f"{side} Building Tools' 42-byte entry signature has one match, at the entry")
    calls = calls_to(image, entry)
    want = {"server": 2, "client": 4}[side]  # the server cursor's primary and secondary; the client's cursor too
    check(calls == want, f"{side} the game calls rules/CursorFlags from {want} places (what Building Tools redirects)")
    patched, moved = kiln_patch(image, site)
    check(moved == 10, f"{side} Kiln's patch covers 10 bytes at the site")
    raw = patched.img
    check(raw.find(signature, lo, hi) == entry and raw.find(signature, entry + 1, hi) == -1 and
          bytes(raw[entry + BT_MISSING[0]:entry + BT_MISSING[1]]) == missing and calls_to(patched, entry) == calls,
          f"{side} with Kiln's hook in, Building Tools still finds CursorFlags, the calls to it and its MissingCall bytes")
    # Until 0.2.0-dev.31.13 the hook was at the entry: the signature then misses, as XHL saw (overlap objects off).
    old, _ = kiln_patch(image, entry)
    check(old.img.find(signature, lo, hi) == -1, f"{side} (an entry hook, as before 0.2.0-dev.31.13, hides that signature)")


def check_cursor_reported(side, image, doc, symbols, constants):
    # EMBER #12 (0.2.0-dev.32.2): the server world's cursor program ORs bits 0, 10 (InvalidSurfaceNormal), 15 and 8
    # (AreaOccupied) of the player's game's ClientCursorInput into ServerCursor's flags after rules/CursorFlags; the
    # reported-flags waiver is on the instruction after the last OR, rax the ServerCursor, rbp + cctx the cursor context.
    entry, site = symbols["rules/CursorFlags"]["rva"], symbols["rules/CursorReported"]["rva"]
    for name, value in {"rules/cursor.cctx": 0x520, "rules/cursor.primary": 0xC, "rules/cursor.secondary": 0x10}.items():
        check(constants[name]["ok"] and constants[name]["value"] == value, f"{side} {name} = {value:#x}")
    spec = doc["symbols"]["rules/CursorReported"]["find"][0]
    at, _ = matches(image, symbols, spec)
    decoder = Cs(CS_ARCH_X86, CS_MODE_64)
    code = list(decoder.disasm(image.img[at:site + 7], at))
    text = lambda i: f"{i.mnemonic} {i.op_str}"
    check(code[-1].address == site and code[-1].size == 7 and code[-1].op_str.startswith("rcx, qword ptr [rbp + "),
          f"{side} the reported site is one 7-byte mov rcx, [rbp + ...] (moved whole by safetyhook)")
    calls = [i for i in code if i.mnemonic == "call"]
    check(int(calls[0].op_str, 16) == entry and text(code[0]) == f"lea rdx, [rbp + {constants['rules/cursor.cctx']['value']:#x}]",
          f"{side} the pattern starts at the second rules/CursorFlags call, its cursor context rbp + cctx")
    ors = [text(i) for i in code if i.mnemonic == "or"]
    want = [f"or dword ptr [rax + {o:#x}], {b}" for o in (0xC, 0x10) for b in ("1", "0x400", "0x8000", "0x100")]
    check(ors == want, f"{side} between that call and the site the game ORs the reported bits 0, 10, 15, 8 into both flags")
    loads = [text(i) for i in code if i.op_str.startswith("rax,")]
    check(len(loads) == 2 and all(l.startswith("mov rax, qword ptr [rbp + ") for l in loads) and loads[0] == loads[1],
          f"{side} rax is the ServerCursor (one frame slot) at each OR group, and nothing else writes it")
    jumps = [int(i.op_str, 16) for i in code if i.mnemonic.startswith("j") and i.op_str.startswith("0x")]
    check(site in jumps and not any(site < t < site + 7 for t in jumps), f"{side} the last OR's jae lands on the site, none inside it")
    after = list(decoder.disasm(image.img[site:site + 0x200], site))
    end = next((k for k, i in enumerate(after) if i.mnemonic == "ret"), len(after))
    later = [text(i) for i in after[:end] if i.mnemonic == "or" and i.op_str.startswith(("dword ptr [rax + 0xc]", "dword ptr [rax + 0x10]"))]
    check(not later, f"{side} after the site the program sets no more refusal bits in ServerCursor's flags (only clears)")
    _, moved = kiln_patch(image, site)
    check(moved == 7, f"{side} Kiln's patch covers 7 bytes at the reported site")



def check_cursor_failures(side, image, doc, symbols, baseline):
    # Review #12: a changed/ambiguous late site must switch off only its own feature, not the original waiver or its peer.
    for name, feature in [("rules/CursorFlagsOccupied", "rules.cursor_occupied"),
                          ("rules/CursorReported", "rules.cursor_reported")]:
        spec = doc["symbols"][name]["find"][0]
        at, _ = matches(image, symbols, spec)
        size = parse(spec["pattern"])[2]
        duplicate = image.text_va + len(image.text) - size
        if "scope" in spec:
            duplicate = symbols[spec["scope"]["symbol"]]["rva"] + spec["scope"]["size"] - size
        check(duplicate >= at + size or duplicate + size <= at, name + " mutation does not overlap its pattern")
        for edits, reason in [([(at, b"\x90")], "missing"),
                              ([(duplicate, image.img[at:at + size])], "ambiguous")]:
            _, _, features = Resolver(changed(image, edits), doc).run()
            check(not features[feature] and all(features[n] == ok for n, ok in baseline.items() if n != feature),
                  side + " " + reason + " " + name + " disables only " + feature)


VIEW_SITES = [
    ("rules/client.PlayerCompassDistance", "rules.player_compass", 0xBE3915, 0xBE34C0, "xor", "ebx, ebx"),
    ("rules/client.PlayerNameplateDistance", "rules.player_nameplate", 0xB6D763, 0xB6D5B0, "mulss", "xmm6, xmm6"),
    ("rules/client.PlayerNearDistance", "rules.player_near", 0x2BB577, 0x2B8430, "comiss", "xmm0, xmm6"),
    ("rules/client.PlayerNearDistanceExtra", "rules.player_near_extra", 0x2BB7BE, 0x2B8430, "comiss", "xmm0, xmm6"),
]


def view_document(doc):
    features = {f: doc["features"][f] for _, f, *_ in VIEW_SITES}
    selected = {s for f in features.values() for s in f.get("symbols", [])}
    pending = list(selected)
    while pending:
        for spec in doc["symbols"].get(pending.pop(), {}).get("find", []):
            dep = spec.get("scope", {}).get("symbol")
            if dep and dep not in selected:
                selected.add(dep)
                pending.append(dep)
    return {"symbols": {s: doc["symbols"][s] for s in selected if s in doc["symbols"]},
            "constants": {c: doc["constants"][c] for f in features.values() for c in f.get("constants", [])},
            "features": features}


def check_view_ranges(side, path, image):
    # Apply the client definitions to BOTH exes. Scan all executable sections, not only the pinned function's scope.
    import struct
    client = Tree(ROOT / "sigdb" / "symbols" / "client.json").doc
    subset = view_document(client)
    syms, _, baseline = Resolver(image, subset).run()
    check(all(baseline.values()) if side == "client" else not any(baseline.values()),
          side + " client-only view-distance features all resolve / all stay off")
    raw = path.read_bytes()
    pe = struct.unpack_from("<I", raw, 0x3C)[0]
    count = struct.unpack_from("<H", raw, pe + 6)[0]
    header = pe + 24 + struct.unpack_from("<H", raw, pe + 20)[0]
    executable = []
    for n in range(count):
        at = header + n * 40
        if struct.unpack_from("<I", raw, at + 36)[0] & 0x20000000:
            size, rva = struct.unpack_from("<II", raw, at + 8)
            executable.append((rva, rva + size))
    decoder = Cs(CS_ARCH_X86, CS_MODE_64)
    patched = image
    for name, feature, expected, entry, mnemonic, operands in VIEW_SITES:
        spec = client["symbols"][name]["find"][0]
        rx, _, size = parse(spec["pattern"])
        hits = [hit for lo, hi in executable for hit in Resolver(image, {}).scan(rx, lo, hi)]
        check(len(hits) == (1 if side == "client" else 0), side + " " + name + ": one client / zero server executable-section matches")
        if side != "client":
            continue
        site = syms[name]["rva"]
        check(site == expected and syms[spec["scope"]["symbol"]]["rva"] == entry,
              f"client {name}: pinned entry {entry:#x}, hook {site:#x}")
        ins = next(decoder.disasm(image.img[site:site + 16], site))
        check(ins.mnemonic == mnemonic and ins.op_str == operands, name + ": intended instruction and register")
        at = hits[0]
        check(any(i.address == site for i in decoder.disasm(image.img[at:site + 16], at)), name + ": instruction boundary")
        duplicate = entry + spec["scope"]["size"] - size
        outside = image.text_va + len(image.text) - size
        for edits, why in [([(at, b"\x90")], "missing"),
                           ([(duplicate, image.img[at:at + size])], "ambiguous in its function"),
                           ([(at, b"\x90"), (outside, image.img[at:at + size])], "only outside its function")]:
            _, _, features = Resolver(changed(image, edits), subset).run()
            check(not features[feature] and all(ok for f, ok in features.items() if f != feature),
                  name + ": " + why + " refuses only this hook")
        # The RIP literal or direct-call target must still be the pinned one, not merely any matching wildcard.
        field = at + (4 if "Compass" in name else 1)
        old = int.from_bytes(image.img[field:field + 4], "little", signed=True)
        _, _, features = Resolver(changed(image, [(field, (old + 16).to_bytes(4, "little", signed=True))]), subset).run()
        check(not features[feature] and all(ok for f, ok in features.items() if f != feature),
              name + ": changed helper/literal target refuses only this hook")
        patched, _ = kiln_patch(patched, site)
    if side != "client":
        return
    for name, expected, value in [("CompassLiteral", 0x13D6B98, 40000.0), ("NameplateBaseLiteral", 0x15181EC, 50.0),
                                  ("NameplateExtraLiteral", 0x1527F98, 20.0), ("NearLiteral", 0x13D528C, 2500.0),
                                  ("NearExtraLiteral", 0x13D528C, 2500.0)]:
        at = syms["rules/client." + name]["rva"]
        check(at == expected and struct.unpack_from("<f", image.img, at)[0] == value,
              f"{name}: target {at:#x} contains {value} (also checked at hook install)")
        check(patched.img[at:at + 4] == image.img[at:at + 4], name + ": four mid-hook patches leave the literal untouched")
    for helper, affected in [(0xE96C40, {"rules.player_nameplate"}),
                             (0xE96C50, {"rules.player_near", "rules.player_near_extra"})]:
        check(patched.img[helper:helper + 9] == image.img[helper:helper + 9],
              f"shared getter {helper:#x} untouched (inventory transfer and fade preserved)")
        for edits in [[(helper, b"\x90")], [(helper + 4, b"\x00\x00\x00\x00")]]:
            _, _, features = Resolver(changed(image, edits), subset).run()
            check(all(ok == (f not in affected) for f, ok in features.items()),
                  f"getter {helper:#x}: changed fingerprint / literal target refuses exactly its consumers")
    # The nameplate site's pattern begins 62 bytes before its square: pin the entire intervening sequence too.
    _, _, features = Resolver(changed(image, [(0xB6D766, b"\xf5")]), subset).run()
    check(not features["rules.player_nameplate"] and all(ok for f, ok in features.items() if f != "rules.player_nameplate"),
          "changed nameplate square register refuses only the nameplate hook")


def run(side, path):
    tree = Tree(ROOT / "sigdb" / "symbols" / (side + ".json"))
    check(not tree.problems, side + " definition tree has no duplicate entries")
    image = Image(path)
    symbols, constants, features = Resolver(image, tree.doc).run()
    rules = {name: ok for name, ok in features.items() if name.startswith("rules.")}
    required = {"rules." + name for name in ("fly", "zone", "cursor", "cursor_occupied", "cursor_reported", "shroud", "glide",
                                             "glide_view", "glide_stick", "glide_steer", "costs", "dig", "flight", "noclip",
                                             "no_glider", "fall_speed", "tool_radius", "mine_any", "landing")}
    if side == "client":
        required |= {"rules.healthbar_guard", "rules.camera_check", "rules.player_compass", "rules.player_nameplate",
                     "rules.player_near", "rules.player_near_extra"}
    check(required.issubset(rules), side + " defines every expected rules feature")
    for name, ok in rules.items():
        check(ok, side + " " + name + " resolves")
    check(symbols["@rules/ShroudDrain.delta"]["ok"] and symbols["rules/StepDelta"]["ok"],
          side + " Shroud duration capture agrees with the glider's StepDelta")
    check_storage(side, image, tree.doc, symbols, constants)
    check_time_scale(side, image, tree.doc, symbols)
    check_creative(side, image, tree.doc, symbols)
    check_character_flight(side, image, tree.doc, symbols)
    check_flight_rows(side, image, symbols, constants)
    check_noclip(side, image, tree.doc, symbols, constants)
    check_landing(side, path, image, tree.doc, symbols, constants, features)
    check_boundaries(side, image, tree.doc, symbols)
    check_cursor(side, image, tree.doc, symbols)
    check_cursor_reported(side, image, tree.doc, symbols, constants)
    check_cursor_failures(side, image, tree.doc, symbols, features)
    check_glide_stick(side, image, tree.doc, symbols, constants, features)
    check_glide_steer(side, image, tree.doc, symbols, constants, features)
    check_falls(side, image, tree.doc, symbols, constants, features)
    check_tuning(side, image, tree.doc, symbols, constants, features)
    check_view_ranges(side, path, image)
    if side == "client":
        check_guard_failures(image, tree.doc, symbols, constants)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--server", type=Path, required=True)
    parser.add_argument("--client", type=Path, required=True)
    args = parser.parse_args()
    run("server", args.server)
    run("client", args.client)
    print("rules signatures: all checks passed")


if __name__ == "__main__":
    main()
