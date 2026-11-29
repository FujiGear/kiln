# SPDX-License-Identifier: MIT
"""The player's melee, block, hit, stun and die machines merged into the villager's animation graph, so a villager on the player's
skeleton can play the player's own combat moves (villager combat, docs/re/villager-combat.md §4.2). The reference for the native merge
(native/services/playeranim/villager.cpp), which is compared with this one byte for byte: every step below is written in the order a
port follows.

    merge(villager_raw, player_raw, types) -> (merged villager graph bytes or None, report)

The villager graph 402df515 belongs to the game's villagers alone (39 templates on the player's skeleton 87b29df6). Its machine Main
has room for a few global transitions but not one per combat state, so the combat states go in as one nested machine, the way the
player's graph nests its melee machines:
 1. the villager's root machine (Main, no parent) and the player's states of TRANSPLANT, each with the global transition of its machine
    that enters it (the first one), and the player's overlay machine OVERLAY (the hit flinch of the player's HitReactionBehavior);
    the two graphs on one skeleton.
 2. copies: every node reached from those states, their entry conditions and the overlay machine through REFS (parent links not
    followed), in the player's node order, each keeping its id and every field, but the transplanted states' parentStateMachineId (the
    new machine) and the overlay machine's parentStateMachineStateId (the new wrapper state).
 3. Kiln's nodes, ids FNV-1a-32 of "kiln.villager.<role>": the nested machine (a copy of Main: the transplanted states, entered from
    the first, their global transitions copied as they are), the layer (a copy of the villager's own additive layer over Main: the
    overlay over the nested machine), its PoseResult (a copy of the player's first), the wrapper state in Main (a copy of the player's
    melee state) and its entry list (a copy of the player's first IdParameterEqualsConstantList: every id that enters a transplanted
    state, in TRANSPLANT order, each once).
 4. Main: the wrapper appended to its states, one global transition on the list (a copy of the one that enters the player's melee
    state) appended to its own.
 5. the copies, then Kiln's nodes (machine, layer, pose, wrapper, list) go just before Main.
 6. the graph's inputs: every float, uint, int, bool and id input the player's graph declares and the villager's does not, appended in
    the player's order; usedInputIds is the game's rule over the merged nodes (every IdParameterEqualsConstant value and
    IdParameterEqualsConstantList value, node by node; the game's own graph must follow it); the player's syncNodes between two copies,
    appended in its order.
 7. fails closed: a name not found once, an id of the copies or Kiln's taken in the villager's graph, an entry id the villager's graph
    already compares, a missing field, a graph that does not encode back to its own bytes, a merged graph that fails validate(): no graph.
The villager's own nodes stay byte for byte, but Main's states and global transitions, which only grow."""
import copy
import hashlib
import struct

from kfc.animgraph import MAX_GLOBAL, NODE, STATE_INPUT, ZERO
from kfc.blob import DecodeError, Decoder
from kfc.blobwrite import EncodeError, Encoder
from kfc.util import fnv1a32

from . import playergraph as PG

VILLAGER_GRAPH = "402df515-5965-4b01-a17b-17d482a91af4"  # the villagers' AnimationGraphResource2_0: the resource this merge serves
GRAPH_TYPE = PG.GRAPH_TYPE
VILLAGER_MAIN = "Main"
# The player's states that go in, in this order: (machine, state). The first is the nested machine's entry; the second holds the
# player's melee machine (one state per weapon style).
TRANSPLANT = (("SM_Idle_FullBody", "Idle_Combat_FullBody"), ("SM_Main", "Melee_Attack_FullBody"), ("SM_Main", "Block_FullBody"),
              ("SM_Main", "Hit_FullBody"), ("SM_Main", "Stun_FullBody"), ("SM_Main", "Die_FullBody"), ("SM_Main", "Die_Idle_Fullbody"))
WRAPPER_FROM = 1  # the transplanted state whose state node and entry the wrapper copies (the melee wrapper of SM_Main)
OVERLAY = "SM_Overlay"
MELEE_MACHINE = "SM_Melee_Attack_FullBody"
# VillagerFightStyle, in its order: the style's state in the player's melee machine.
STYLES = (("unarmed", "Attack_Unarmed_FullBody"), ("swordAndShield", "Attack_Sword_Shield_FullBody"), ("greatsword", "Attack_Greatsword_FullBody"),
          ("hammer", "Attack_Hammer_FullBody"), ("dualDaggers", "Attack_Dual_Daggers_FullBody"))
NAME = "kiln.villager.Combat"  # the nested machine's and the wrapper's debugName
ROLES = ("machine", "global", "layer", "pose", "wrapper", "list")
PARAMS = ("floatParameters", "uintParameters", "intParameters", "boolParameters", "idParameters")
# Every field the merge reads or writes beyond playergraph's, by type.
USES = {
    GRAPH_TYPE: ("hierarchy",) + PARAMS,
    NODE + "BoolOrMultipleNodeDefinition": ("id", "type", "entries"),
}


class MergeOff(PG.MergeOff):
    """The merge cannot be proven: nothing is served."""


def node_id(role):
    """Rule 3: FNV-1a-32 of "kiln.villager.<role>"."""
    return fnv1a32(f"kiln.villager.{role}".encode())


_h = PG._h


def _check_uses(types):
    try:
        PG.check_uses(types)
    except PG.MergeOff as e:
        raise MergeOff(str(e)) from None
    for tname, fields in USES.items():
        t = types.get(tname)
        if t is None:
            raise MergeOff(f"the game's reflection has no {tname}")
        have = {f["name"] for f in types.all_fields(t)}
        missing = [f for f in fields if f not in have]
        if missing:
            raise MergeOff(f"the game's {tname} has no field {', '.join(missing)} (renamed?): the merge would lose it")


def used_rule(nodes):
    """The game's usedInputIds: every IdParameterEqualsConstant value and IdParameterEqualsConstantList value, node by node."""
    out = []
    for v in nodes:
        if v["type"] == "IdParameterEqualsConstant":
            out.append(v["value"]["value"])
        elif v["type"] == "IdParameterEqualsConstantList":
            out += [x["value"] for x in v["values"]]
    return out


def _refs(v):
    """The node ids a node holds (REFS), parent links left out, in field order."""
    out = []
    for path in PG.REFS.get(v["type"], ()):
        if (v["type"], path) in PG.PARENT_REFS:
            continue
        out += [r for r in PG._get_path(v, path) if r]
    return out


def _closure(g, roots):
    """Rule 2: the ids reached from `roots` (parent links not followed), as a set; a reference to no node is MergeOff."""
    seen, todo = set(), list(roots)
    while todo:
        nid = todo.pop()
        if nid in seen:
            continue
        v = g.by_id.get(nid)
        if v is None:
            raise MergeOff(f"the player's graph has no node {_h(nid)}")
        seen.add(nid)
        todo += _refs(v)
    return seen


def _entry_ids(g, cond, where):
    """Rule 3: the state-input ids a condition enters on (IdParameterEqualsConstant, IdParameterEqualsConstantList, BoolOrMultiple of
    them), in order."""
    if cond is None:
        raise MergeOff(f"{where}: its entry has no condition")
    t = cond["type"]
    if t in ("IdParameterEqualsConstant", "IdParameterEqualsConstantList"):
        if cond["parameterHash"]["value"] != STATE_INPUT:
            raise MergeOff(f"{where}: its entry compares input {_h(cond['parameterHash']['value'])}, not the state input")
        return [cond["value"]["value"]] if t == "IdParameterEqualsConstant" else [x["value"] for x in cond["values"]]
    if t == "BoolOrMultiple":
        out = []
        for e in cond["entries"]:
            out += _entry_ids(g, g.by_id.get(e["value"]), where)
        return out
    raise MergeOff(f"{where}: its entry is a {t}, not a compare of the state input")


def _one(found, what):
    if len(found) != 1:
        raise MergeOff(f"{what}: {'not found' if not found else f'{len(found)} of them'} in the game's graph")
    return found[0]


def _find(gv, gp, types):
    """Rule 1. -> (Main, [(state, machine, entry)], overlay machine, villager layer over Main, melee machine)."""
    if gv.value["hierarchy"] != gp.value["hierarchy"]:
        raise MergeOff(f"the villager's graph is on skeleton {gv.value['hierarchy']}, the player's on {gp.value['hierarchy']}")
    main = _one([m for m in gv.machines if m["debugName"] == VILLAGER_MAIN and m["parentStateMachineStateId"]["value"] == 0],
                f"the villager's root machine {VILLAGER_MAIN}")
    picked = []
    for mname, sname in TRANSPLANT:
        state, machine = _one(gp.states_named(sname, mname), f"the player's state {mname}/{sname}")
        sid = state["id"]["value"]
        gts = [e for e in machine["globalTransitions"][:machine["numGlobalTransitions"]] if e["toState"]["value"] == sid]
        if not gts:
            raise MergeOff(f"the player's state {mname}/{sname} has no global transition")
        picked.append((state, machine, gts[0]))
    overlay = _one([m for m in gp.machines if m["debugName"] == OVERLAY], f"the player's machine {OVERLAY}")
    layers = [v for v in gv.nodes if v["type"] == "LayerBlend" and v["base"]["value"] == main["id"]["value"]]
    layer = _one(layers, f"the villager's layer over {VILLAGER_MAIN}")
    if layer["blendOptions"]["blendMode"] != "Additive":
        raise MergeOff(f"the villager's layer over {VILLAGER_MAIN} is {layer['blendOptions']['blendMode']}, not Additive")
    melee = _one([m for m in gp.machines if m["debugName"] == MELEE_MACHINE], f"the player's machine {MELEE_MACHINE}")
    for _, sname in STYLES:
        names = [gp.by_id[s["value"]]["debugName"] for s in melee["states"] if s["value"] in gp.by_id]
        if sname not in names:
            raise MergeOff(f"the player's machine {MELEE_MACHINE} has no state {sname}")
    if "IdParameterEqualsConstantList" not in gp.first or "PoseResult" not in gp.first:
        raise MergeOff("the player's graph has no IdParameterEqualsConstantList or PoseResult to copy")
    return main, picked, overlay, layer


def _check_villager_used(gv):
    if [x["value"] for x in gv.value["usedInputIds"]["parameterIds"]] != used_rule(gv.nodes):
        raise MergeOff("the villager's usedInputIds do not follow the game's rule (every id compare, node by node)")


def validate(types, pristine, player, merged, copies, kiln, main_id, changed_parents):
    """The checks of the merged graph. `copies`: the copied ids; `kiln`: Kiln's ids; `changed_parents`: {id: field} of the copies whose
    parent link was set. Raises MergeOff with the first failure."""
    try:
        _validate(types, pristine, player, merged, copies, kiln, main_id, changed_parents)
    except PG.MergeOff as e:
        raise MergeOff(str(e)) from None


def _validate(types, pristine, player, merged, copies, kiln, main_id, changed_parents):
    nodes = [n["value"] for n in merged["nodeDefinitions"]]
    pos = {}
    for i, v in enumerate(nodes):
        nid = v["id"]["value"]
        if nid in pos:
            raise MergeOff(f"node id {_h(nid)} twice")
        pos[nid] = i
    gtn = set()
    for v in nodes:
        if v["type"] == "StateMachine":
            x = v["globalTransitionNodeId"]["value"]
            if x in pos or x in gtn:
                raise MergeOff(f"machine {v['debugName']}: globalTransitionNodeId {_h(x)} is not unique")
            gtn.add(x)
    for i, v in enumerate(nodes):
        for path in PG.REFS.get(v["type"], ()):
            for r in PG._get_path(v, path):
                if r == 0:
                    continue
                if r not in pos:
                    raise MergeOff(f"{v['type']} {_h(v['id']['value'])}: {path} = {_h(r)} is no node")
                if pos[r] >= i and (v["type"], path) not in PG.PARENT_REFS:
                    raise MergeOff(f"{v['type']} {_h(v['id']['value'])}: {path} points forward")
    for f in PG.HEADER_REFS:
        r = merged[f]["value"]
        if r and r not in pos:
            raise MergeOff(f"{f} = {_h(r)} is no node")
    for s in merged["syncNodes"]:
        for f in ("node1", "node2"):
            if s[f]["value"] and s[f]["value"] not in pos:
                raise MergeOff(f"syncNodes: {f} = {_h(s[f]['value'])} is no node")
    gtt = types.get(PG.GT_TYPE)
    blank = Decoder(types).decode(gtt, b"\0" * gtt["size"])
    for v in nodes:
        if v["type"] != "StateMachine":
            continue
        n = v["numGlobalTransitions"]
        if n > MAX_GLOBAL or len(v["globalTransitions"]) != MAX_GLOBAL:
            raise MergeOff(f"machine {v['debugName']}: {n} global transitions, the game holds {MAX_GLOBAL}")
        if any(e["toState"]["value"] == 0 for e in v["globalTransitions"][:n]) or any(e != blank for e in v["globalTransitions"][n:]):
            raise MergeOff(f"machine {v['debugName']}: numGlobalTransitions {n} does not match its entries")
    # the villager's nodes: all there, in order, equal but Main, whose states and global transitions only grow
    before = pristine["nodeDefinitions"]
    added = copies | kiln
    by_pos = [n for n in merged["nodeDefinitions"] if n["value"]["id"]["value"] not in added]
    if len(by_pos) != len(before):
        raise MergeOff(f"{len(before)} nodes in the villager's graph, {len(by_pos)} of them after the merge")
    for a, b in zip(before, by_pos):
        va, vb = a["value"], b["value"]
        nid = va["id"]["value"]
        if a["$type"] != b["$type"] or nid != vb["id"]["value"]:
            raise MergeOff(f"node {_h(nid)} moved or changed its type")
        if va == vb:
            continue
        if nid != main_id:
            raise MergeOff(f"the villager's {va['type']} {_h(nid)} changed")
        for f in va:
            if f not in ("states", "globalTransitions", "numGlobalTransitions") and va[f] != vb[f]:
                raise MergeOff(f"the villager's {VILLAGER_MAIN}: {f} changed")
        n = va["numGlobalTransitions"]
        if vb["states"][:len(va["states"])] != va["states"] or vb["globalTransitions"][:n] != va["globalTransitions"][:n] or vb["numGlobalTransitions"] < n:
            raise MergeOff(f"the villager's {VILLAGER_MAIN}: its own states or global transitions changed")
    # the copies: the player's nodes, equal but the parent links set
    theirs = {n["value"]["id"]["value"]: n for n in player["nodeDefinitions"]}
    for n in merged["nodeDefinitions"]:
        nid = n["value"]["id"]["value"]
        if nid not in copies:
            continue
        p = theirs.get(nid)
        if p is None or p["$type"] != n["$type"]:
            raise MergeOff(f"copy {_h(nid)} is no node of the player's graph")
        field = changed_parents.get(nid)
        for f in p["value"]:
            if f != field and p["value"][f] != n["value"][f]:
                raise MergeOff(f"copy {p['value']['type']} {_h(nid)}: {f} differs from the player's")
        if set(p["value"]) != set(n["value"]):
            raise MergeOff(f"copy {p['value']['type']} {_h(nid)}: its fields differ from the player's")
    for f in pristine:
        if f in ("nodeDefinitions", "usedInputIds", "syncNodes") + PARAMS:
            continue
        if pristine[f] != merged[f]:
            raise MergeOff(f"the graph's {f} changed")
    for f in ("usedInputIds", "syncNodes") + PARAMS:
        a, b = (pristine[f], merged[f]) if f == "syncNodes" else (pristine[f]["parameterIds"], merged[f]["parameterIds"])
        if b[:len(a)] != a:
            raise MergeOff(f"{f} lost or reordered entries")
    if [x["value"] for x in merged["usedInputIds"]["parameterIds"]] != used_rule(nodes):
        raise MergeOff("usedInputIds do not follow the game's rule after the merge")
    for n in merged["nodeDefinitions"]:
        nid = n["value"]["id"]["value"]
        if nid in kiln or nid == main_id:
            PG.check_shape(types, types.get(n["$type"]), n["value"], f"{n['value']['type']} {_h(nid)}")
    for f in ("usedInputIds",) + PARAMS:
        PG.check_shape(types, types.get(NODE + "ParameterList"), merged[f], f)


def _new_report():
    return {"format": 1, "graph": "off", "reason": None, "graphHash": "0" * 16, "machine": None, "states": [], "styles": [],
            "entryIds": 0, "nodesAdded": 0, "copies": 0, "inputs": {f: 0 for f in PARAMS}, "usedInputIds": 0,
            "syncNodes": {"added": 0, "dropped": 0}, "genderAlternatives": 0, "bytes": {"before": None, "after": None}}


def _finish(report, graph, reason=None, raw=None, out=None):
    report["graph"], report["reason"] = graph, reason
    if graph != "merged":
        fresh = _new_report()
        for k in ("machine", "states", "styles", "entryIds", "nodesAdded", "copies", "inputs", "usedInputIds", "syncNodes", "genderAlternatives"):
            report[k] = fresh[k]
    report["graphHash"] = PG.graph_hash(out if graph == "merged" else None)
    report["bytes"] = {"before": len(raw) if isinstance(raw, (bytes, bytearray)) else None, "after": len(out) if graph == "merged" else None}
    return (out if graph == "merged" else None), report


def merge(villager_raw, player_raw, types):
    """`villager_raw`, `player_raw`: the game's two graphs as bytes (None: not there). -> (merged villager graph or None, report)."""
    report = _new_report()
    if villager_raw is None:
        return _finish(report, "off", "the villager's graph is not there")
    if player_raw is None:
        return _finish(report, "off", "the player's graph is not there", raw=villager_raw)
    dec, enc = Decoder(types, max_array=PG.MAX_ARRAY), Encoder(types)
    try:
        if types.get(GRAPH_TYPE) is None:
            raise MergeOff(f"the reflection has no {GRAPH_TYPE}")
        _check_uses(types)
        value = dec.decode(GRAPH_TYPE, villager_raw)
        if enc.encode(GRAPH_TYPE, value) != villager_raw:
            raise MergeOff("the villager's graph does not encode back to its own bytes with this reflection")
        player = dec.decode(GRAPH_TYPE, player_raw)
        if enc.encode(GRAPH_TYPE, player) != player_raw:
            raise MergeOff("the player's graph does not encode back to its own bytes with this reflection")
        pristine = dec.decode(GRAPH_TYPE, villager_raw)
        try:
            gv, gp = PG.Graph(value), PG.Graph(player)
        except PG.MergeOff as e:
            raise MergeOff(str(e)) from None
        _check_villager_used(gv)
        main, picked, overlay, layer = _find(gv, gp, types)
        out = _build(gv, gp, types, main, picked, overlay, layer, report)
        copies, kiln, changed = out
        validate(types, pristine, player, value, copies, kiln, main["id"]["value"], changed)
        merged = enc.encode(GRAPH_TYPE, value)
        back = dec.decode(GRAPH_TYPE, merged)
        if back != value or enc.encode(GRAPH_TYPE, back) != merged:
            raise MergeOff("the merged graph does not decode to itself")
    except PG.MergeOff as e:
        return _finish(report, "off", str(e), raw=villager_raw)
    except (DecodeError, EncodeError, KeyError, TypeError, ValueError, IndexError, struct.error) as e:
        return _finish(report, "off", f"{type(e).__name__}: {e}", raw=villager_raw)
    return _finish(report, "merged", raw=villager_raw, out=merged)


def _build(gv, gp, types, main, picked, overlay, layer, report):
    """Rules 2 to 6 on gv.value. -> (copied ids, Kiln's ids, {copy id: the parent field set})."""
    ids = {r: node_id(r) for r in ROLES}
    kiln = set(ids.values())
    if len(kiln) != len(ROLES):
        raise MergeOff("Kiln's node ids collide")
    # rule 2
    roots = []
    for state, _, entry in picked:
        roots += [state["id"]["value"], entry["conditionNode"]["value"]]
    roots.append(overlay["id"]["value"])
    reached = _closure(gp, roots)
    order = [v for v in gp.nodes if v["id"]["value"] in reached]
    copies = {v["id"]["value"] for v in order}
    taken = gv.ids
    for v in order:
        if v["id"]["value"] in taken or v["id"]["value"] in kiln:
            raise MergeOff(f"the player's {v['type']} {_h(v['id']['value'])} has an id the villager's graph or Kiln's nodes use")
        if v["type"] == "StateMachine":
            x = v["globalTransitionNodeId"]["value"]
            if x in taken or x in kiln or x in copies:
                raise MergeOff(f"the player's machine {v['debugName']}: its globalTransitionNodeId {_h(x)} is taken")
    for r, x in ids.items():
        if x in taken:
            raise MergeOff(f"Kiln's node kiln.villager.{r} {_h(x)}: the id is taken in the villager's graph")
    entry_ids = []
    for state, machine, entry in picked:
        for x in _entry_ids(gp, gp.by_id.get(entry["conditionNode"]["value"]), f"the player's state {machine['debugName']}/{state['debugName']}"):
            if x not in entry_ids:
                entry_ids.append(x)
    for x in entry_ids:
        if x in gv.compared:
            raise MergeOff(f"the villager's graph already enters a state on {_h(x)}")
    wrapped = {w["value"]["id"]["value"]: w for w in gp.wrapped}
    block = [copy.deepcopy(wrapped[v["id"]["value"]]) for v in order]
    mine = {w["value"]["id"]["value"]: w["value"] for w in block}
    changed = {}
    for state, _, _ in picked:
        mine[state["id"]["value"]]["parentStateMachineId"] = {"value": ids["machine"]}
        changed[state["id"]["value"]] = "parentStateMachineId"
    mine[overlay["id"]["value"]]["parentStateMachineStateId"] = {"value": ids["wrapper"]}
    changed[overlay["id"]["value"]] = "parentStateMachineStateId"
    # rule 3
    gtt = types.get(PG.GT_TYPE)
    blank = Decoder(types).decode(gtt, b"\0" * gtt["size"])
    sids = [s["id"]["value"] for s, _, _ in picked]
    gts = [copy.deepcopy(e) for _, _, e in picked]
    ref = copy.deepcopy(main["transitionRefInfo"])
    ref.update(fromState=[], toState=[], duration=[])
    machine = PG._copy_of("StateMachine", main, id={"value": ids["machine"]}, states=[{"value": x} for x in [sids[0]] + sids], transitions=[],
                          transitionRefInfo=ref, entryState={"value": sids[0]}, parentStateMachineStateId={"value": ids["wrapper"]},
                          globalTransitions=gts + [copy.deepcopy(blank) for _ in range(MAX_GLOBAL - len(gts))], numGlobalTransitions=len(gts),
                          globalTransitionNodeId={"value": ids["global"]}, debugName=NAME)
    lb = PG._copy_of("LayerBlend", layer, id={"value": ids["layer"]}, base={"value": ids["machine"]}, layer={"value": overlay["id"]["value"]})
    pose = PG._copy_of("PoseResult", gp.first["PoseResult"]["value"], id={"value": ids["pose"]}, input={"value": ids["layer"]})
    wstate, _, wentry = picked[WRAPPER_FROM]
    wgt = copy.deepcopy(wentry)
    wgt["toState"], wgt["conditionNode"] = {"value": ids["wrapper"]}, {"value": ids["list"]}
    wrapper = PG._copy_of("StateMachineState", wstate, id={"value": ids["wrapper"]}, debugName=NAME, poseResult={"value": ids["pose"]},
                          parentStateMachineId={"value": main["id"]["value"]}, retriggerBlendDuration=wgt["duration"], restartOnRetrigger=False)
    lst = PG.ENTRIES["state"].new_list(gp.first["IdParameterEqualsConstantList"], ids["list"], entry_ids)
    block += [machine, lb, pose, wrapper, lst]
    # rule 4
    num = main["numGlobalTransitions"]
    if num + 1 > MAX_GLOBAL:
        raise MergeOff(f"the villager's {VILLAGER_MAIN} has no room for a global transition ({num} of {MAX_GLOBAL})")
    main["states"].append({"value": ids["wrapper"]})
    main["globalTransitions"][num] = wgt
    main["numGlobalTransitions"] = num + 1
    # rule 5
    merged = []
    for n in gv.wrapped:
        if n["value"]["id"]["value"] == main["id"]["value"]:
            merged += block
        merged.append(n)
    gv.value["nodeDefinitions"] = merged
    # rule 6
    for f in PARAMS:
        have = {x["value"] for x in gv.value[f]["parameterIds"]}
        add = [copy.deepcopy(x) for x in gp.value[f]["parameterIds"] if x["value"] not in have]
        gv.value[f]["parameterIds"] += add
        report["inputs"][f] = len(add)
    used = gv.value["usedInputIds"]["parameterIds"]
    before = len(used)
    gv.value["usedInputIds"]["parameterIds"] = [{"value": x} for x in used_rule([n["value"] for n in merged])]
    added = dropped = 0
    for s in gp.value["syncNodes"]:
        a, b = s["node1"]["value"], s["node2"]["value"]
        if a in copies and b in copies:
            gv.value["syncNodes"].append(copy.deepcopy(s))
            added += 1
        elif a in copies or b in copies:
            dropped += 1
    gender = 0
    for v in order:
        if v["type"] == "SampleAnimationClip" and v["animationGenderAlternative"] != ZERO:
            gender += 1
        elif v["type"] == "BlendSpace_1D":
            gender += sum(1 for it in v["items"] if it["animationGenderAlternative"] != ZERO)
    report["machine"] = VILLAGER_MAIN
    report["states"] = [f"{m['debugName']}/{s['debugName']}" for s, m, _ in picked]
    report["styles"] = [k for k, _ in STYLES]
    report["entryIds"] = len(entry_ids)
    report["nodesAdded"] = len(block)
    report["copies"] = len(order)
    report["usedInputIds"] = len(gv.value["usedInputIds"]["parameterIds"]) - before
    report["syncNodes"] = {"added": added, "dropped": dropped}
    report["genderAlternatives"] = gender
    return copies, kiln, changed


def entry_ids(villager_merged_raw, types):
    """The state-input ids the merged villager graph enters a state on (the lookup's set), from its bytes."""
    v = Decoder(types, max_array=PG.MAX_ARRAY).decode(GRAPH_TYPE, villager_merged_raw)
    return sorted({x["value"] for x in v["usedInputIds"]["parameterIds"]})
