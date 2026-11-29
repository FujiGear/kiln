#!/usr/bin/env python3
# The teams-test lab (lane b4-teams): Kiln.Admin's teams, /team commands, PvP groups following teams, friendly fire, safe
# and arena zones, protected bases and locked objects, on a dedicated lab server with two lab bots (tools/labbot, dev.32).
# Admin ops go through Kiln.Admin's file bridge (<lab>/shroudforge/exports/emberwatch), as an outside tool would; the
# bots type the chat commands; hits come from protect-test's /pt mash (a sword swing written as the bot's input), counted
# by protect-test's EntityHurtEvent tally with the target in god mode (nobody dies).
#   drive.py <phase>   phases: first (teams, PvP, zones, bases, a lock), after-restart (the lock found again)
# Not shown by a lab: a lock found again after a restart. Props spawned by a mod are not in the game's save (kiln.spawn:
# "0 of N tracked records live" after it), so after-restart checks the lock stays unbound rather than binding something
# else; a player-built chest needs building input, which bots do not have.
# Env: LAB (the lab folder), LAB_PORT (its labPort), LABBOT (tools/labbot of a dev.32 tree).
import json, os, re, sys, time, uuid

sys.path.insert(0, os.environ.get("LABBOT", "/mnt/Dongus/kiln-wave/dev31/wt/b4-lab/tools/labbot"))
import labbot  # noqa: E402

LAB = os.environ["LAB"]
PORT = int(os.environ["LAB_PORT"])
KLOG = LAB + "/kiln/logs/kiln.log"
BRIDGE = LAB + "/shroudforge/exports/emberwatch"
STATE = os.environ.get("STATE", LAB + "/teams-test-state.json")
SWORD = "Weapon_T1_1H_Sword_01"
CHEST = "Prop_Decoration_T1_Storage_24"
t0 = time.time()
passed = failed = 0


def log(*a):
    print(f"{time.time() - t0:7.2f}s", *a, flush=True)


def check(ok, what):
    global passed, failed
    if ok:
        passed += 1
    else:
        failed += 1
    log(("PASS " if ok else "FAIL ") + what)


def kmark():
    return os.path.getsize(KLOG)


def ksince(mark, pat=None):
    with open(KLOG, "rb") as f:
        f.seek(mark)
        data = f.read().decode("utf-8", "replace").replace("\r", "")
    return [ln for ln in data.splitlines() if pat is None or re.search(pat, ln)]


def op(_op, **args):
    rid = "tt-" + uuid.uuid4().hex[:10]
    name = _op
    req = dict(args, op=name)
    tmp = f"{BRIDGE}/requests/{rid}.tmp"
    with open(tmp, "w") as f:
        json.dump(req, f)
    os.replace(tmp, f"{BRIDGE}/requests/{rid}.json")
    res = f"{BRIDGE}/results/{rid}.json"
    for _ in range(200):
        if os.path.exists(res):
            time.sleep(0.05)
            with open(res) as f:
                r = json.load(f)
            os.remove(res)
            log(f"op {name} {json.dumps(args)[:160]} -> ok={r.get('ok')} {('' if r.get('ok') else r.get('error'))}")
            return r
        time.sleep(0.1)
    raise RuntimeError(f"no answer to {name}")


def data(_op, **args):
    r = op(_op, **args)
    if not r.get("ok"):
        raise RuntimeError(f"{_op}: {r.get('error')}")
    return r.get("data")


def cmd(b, line, wait=0.6):
    r = b.command(line)
    time.sleep(wait)
    out = " / ".join((r.get("output") or []) + ([r["error"]] if r.get("error") else []))
    log(f"{b.name}: /{line} -> done={r.get('done')}: {out[:220]}")
    return ("done" if r.get("done") else "refused"), out


def last_told(b):
    return max([ln["n"] for ln in b.told()] or [0])


def told(b, since, text, seconds=5.0):
    try:
        b.wait_told(text, since=since, timeout=seconds)
        return True
    except labbot.LabBotError:
        return False


def bots(lab):
    have = {x["name"]: lab.bot(x["id"]) for x in lab.bots() if x.get("phase") == "InGame"}
    out = []
    for name in ("Team Alder", "Team Birch"):
        out.append(have.get(name) or lab.spawn(name, timeout=120))
    for b in out:
        b.ready()
    return out


def hurt(a):
    _, out = cmd(a, "pt hurt", 0.3)
    m = re.search(r"pvp (\d+)", out)
    return int(m.group(1)) if m else -1


def swing(a, b, steps=90):
    before = hurt(a)
    q = b.position()
    a.look(at=(q[0], q[1] + 1.0, q[2]))
    cmd(a, f"pt mash {steps} 2 {b.entity}", steps / 24.5 + 2.5)
    return hurt(a) - before


def pvp_players():
    return {p["name"]: p for p in data("pvp_get")["players"]}


def first(lab):
    a, b = bots(lab)
    time.sleep(19)  # the first-time spawn intro that readiness starts
    roster = {p.get("name"): p for p in (op("players").get("data") or [])}
    steam = {n: str(p.get("steamId")) for n, p in roster.items()}
    log("bots", a.entity, b.entity, steam)

    # ---- teams and the /team commands
    data("pvp_set", mode="off", playersMayCreateTeams=False)
    for t in data("teams_list"):
        data("teams_remove", id=t["id"])
    res, out = cmd(a, "team")
    check(res == "done" and "You are in no team." in out, "/team with no team answers privately")
    res, out = cmd(a, "team create Red")
    check(res != "done" and "Only the server's admins make teams here." in out, "/team create is refused while players may not make teams")
    data("pvp_set", playersMayCreateTeams=True)
    res, out = cmd(a, "team create Red")
    check(res == "done" and "You made team Red and lead it." in out, "/team create makes a team its maker leads")
    mark = last_told(b)
    res, out = cmd(a, "team invite Team Birch")
    check(res == "done" and "You invited Team Birch to Red." in out, "/team invite by a leader")
    # labbot's told inbox keeps one line per step and the leader's reply comes in the same step: Kiln.Admin's log says
    # whether the invite reached the invited player
    check(any("invited Team Birch" in ln and "(told)" in ln for ln in ksince(0, r"kiln-admin: .* invited")), "the invited bot is told privately")
    res, out = cmd(b, "team invite Team Alder")
    check(res != "done" and "You are in no team." in out, "a player with no team cannot invite")
    res, out = cmd(b, "team join Red")
    check(res == "done" and out.startswith("You joined Red."), "/team join with the invite")
    res, out = cmd(b, "team invite Team Alder")
    check(res != "done" and "Only a leader of Red can do that." in out, "a member who does not lead cannot invite")
    res, out = cmd(a, "team list")
    check("Red (2 members, 2 online)" in out, "/team list counts members and who is online")
    res, out = cmd(a, "team lead Team Birch")
    check(res == "done" and "Team Birch leads Red with you now." in out, "/team lead makes another leader")
    red = [t for t in data("teams_list") if t["name"] == "Red"][0]
    check(sorted(red["leaders"]) == sorted(red["members"]) and len(red["members"]) == 2, "teams_list shows both members and leaders")
    check(os.path.exists(LAB + "/kiln/data/kiln-admin/teams.json"), "teams.json written")

    # ---- PvP: groups follow teams
    a.give(SWORD, 1)
    time.sleep(1)
    sword = [s for s in a.inventory() if s["name"] == SWORD][0]
    cmd(a, f"pt sel {int(sword['slot'], 16) >> 32}", 1.5)
    p = a.position()
    b.move_to(p[0] + 1.4, p[1], p[2])
    time.sleep(0.6)
    cmd(a, f"pt god {b.entity} on")
    data("pvp_set", mode="everywhere")
    time.sleep(1.0)
    pp = pvp_players()
    check(pp["Team Alder"]["group"] == pp["Team Birch"]["group"] != 0, "PvP everywhere: one team is one hostility group")
    check(data("pvp_get")["hostilePairs"] == 0, "no hostile pair inside one team without friendly fire")
    n = swing(a, b)
    check(n == 0, f"same team, friendly fire off: no hit ({n})")
    data("teams_set", id=red["id"], name="Red", friendlyFire=True)
    time.sleep(1.0)
    n = swing(a, b)
    check(n > 0, f"friendly fire on: the teammate's hits land ({n})")
    data("teams_set", id=red["id"], name="Red", friendlyFire=False)
    res, out = cmd(b, "team leave")
    check(res == "done" and out.startswith("You left Red."), "/team leave")
    time.sleep(1.0)
    pp = pvp_players()
    check(pp["Team Birch"]["team"] is None and pp["Team Birch"]["group"] not in (0, pp["Team Alder"]["group"]), "a player with no team gets a group of their own")
    n = swing(a, b)
    check(n > 0, f"different teams: hits land ({n})")

    # ---- safe and arena zones
    q = b.position()
    data("zones_add", name="TT Town", x=q[0], y=q[1], z=q[2], radius=8, deny=[], pvp="safe")
    time.sleep(1.0)
    pp = pvp_players()
    check(pp["Team Birch"]["where"] == "safe" and pp["Team Birch"]["group"] == 0, "inside a safe zone: no group")
    n = swing(a, b)
    check(n == 0, f"a safe zone wins: no hit ({n})")
    data("zones_remove", name="TT Town")
    data("pvp_set", mode="arenas")
    data("zones_add", name="TT Pit", x=q[0], y=q[1], z=q[2], radius=10, deny=["build"], pvp="arena")
    time.sleep(1.0)
    pp = pvp_players()
    check(pp["Team Birch"]["where"] == "arena" and pp["Team Birch"]["group"] != 0, "arena mode: inside the arena, a group")
    n = swing(a, b)
    check(n > 0, f"arena mode: hits land inside the arena ({n})")
    b.move_to(q[0] + 40, q[1], q[2])
    time.sleep(1.0)
    pp = pvp_players()
    check(pp["Team Birch"]["group"] == 0, "arena mode: outside every arena, no group")
    data("zones_remove", name="TT Pit")
    data("pvp_set", mode="off")
    time.sleep(1.0)
    check(data("pvp_get")["hostilePairs"] == 0 and all(x["group"] == 0 for x in data("pvp_get")["players"]), "PvP off: every group and pair withdrawn")
    b.move_to(p[0] + 1.4, p[1], p[2])
    cmd(a, f"pt god {b.entity} off")

    # ---- bases: a Flame Altar spawned next to the bot (if the game makes a base of it)
    cmd(a, "tt templates altar", 0.5)
    altars = [ln for ln in ksince(0, r"teams-test: INFO templates 'altar'")]
    names = re.findall(r"(\S*[Aa]ltar\S*)=", altars[-1]) if altars else []
    log("altar templates", names[:10])
    base = None
    for tmpl in [n for n in names if "Flame" in n or "Base" in n][:3]:
        m = kmark()
        cmd(a, f"tt spawn {tmpl} 6 6", 3.0)
        for _ in range(10):
            bl = [x for x in data("bases_list") if x["present"]]
            if bl:
                base = bl[0]
                break
            time.sleep(1.0)
        if base:
            log("base from", tmpl, json.dumps(base)[:300])
            break
        log("no base from", tmpl, ksince(m, r"teams-test: INFO spawned")[-1:] )
    if base:
        r = op("bases_set", altar=base["key"], team=red["id"], protect={"on": True})
        check(r.get("ok") and any(x["key"] == base["key"] and x["protect"]["on"] for x in r["data"]), "bases_set turns a base's protection on for a team")
        check(any("protected base" in ln and "zone on" in ln for ln in ksince(0, r"kiln-admin: protected base")), "the base's zone is made on its box")
        z = op("zones_add", name="TT Home", base=base["key"], deny=["spawn"])
        check(z.get("ok") and [x for x in z["data"] if x["name"] == "TT Home"][0]["shape"] == "box", "zones_add with base: a box zone on the base")
        data("zones_remove", name="TT Home")
        data("bases_set", altar=base["key"], protect={"on": False})
    else:
        log("INFO no base: a spawned altar made no base in this lab (bases_list empty); the base checks did not run")

    # ---- a lock that must survive a restart
    m = kmark()
    cmd(a, f"tt spawn {CHEST} 3 0 20", 4.0)
    sp = ksince(m, rf"teams-test: INFO spawned {CHEST} (\d+)")
    chest = int(re.search(rf"spawned {CHEST} (\d+)", sp[-1]).group(1)) if sp else None
    check(chest is not None, "a kept chest spawned")
    if chest:
        # lab bots have no SteamID64, so no bot can be a lock's owner: a lock for nobody, admins refused, then allowed
        r = op("objects_protect", entity=chest, label="TT chest", allowAdmins=False)
        check(r.get("ok") and r["data"][0]["entity"] == chest, "objects_protect locks the chest (nobody allowed, admins refused)")
        m2 = kmark()
        cmd(b, f"pt take {chest} 2 0 stayed", 2.5)
        lk = r["data"][0]
        r = op("objects_protect", id=lk["id"], entity=chest, label="TT chest", allowAdmins=True)
        check(r.get("ok") and len(r["data"]) == 1, "objects_protect with the lock's id replaces it (admins allowed)")
        cmd(a, f"pt take {chest} 1 0 moved", 2.5)
        with open(STATE, "w") as f:
            json.dump({"chest": chest, "lock": lk["id"], "pos": lk["pos"]}, f)
        lines = ksince(m2, r"protect-test: (PASS|FAIL) take")
        check(any("PASS take" in ln and "stayed" in ln for ln in lines), "a refused player's move out of the locked chest is refused")
        check(any("PASS take" in ln and "moved" in ln for ln in lines), "an allowed player's move out of it goes through")
    op("save_now")
    time.sleep(3)


def after_restart(lab):
    st = json.load(open(STATE))
    time.sleep(5)
    locks = data("objects_list")
    lk = [x for x in locks if x["id"] == st["lock"]]
    check(bool(lk), "the lock is kept in objects.json")
    if lk:
        log("lock after restart", json.dumps(lk[0]))
        gone = any("0 of" in ln and "tracked records live" in ln for ln in ksince(0, r"kiln.spawn: world is running"))
        if gone:
            check(lk[0]["entity"] is None, "the spawned chest is not in the save: the lock stays unbound (nothing else taken)")
        else:
            check(lk[0]["entity"] is not None, f"the chest is found again after the restart (entity {lk[0]['entity']}, was {st['chest']})")
    teams = data("teams_list")
    check(any(t["name"] == "Red" for t in teams), "teams survive the restart")
    a, b = bots(lab)
    time.sleep(19)
    if lk and lk[0]["entity"]:
        data("objects_protect", id=st["lock"], entity=lk[0]["entity"], label="TT chest", allowAdmins=False)
        m = kmark()
        cmd(b, f"pt take {lk[0]['entity']} 2 0 stayed", 2.5)
        lines = ksince(m, r"protect-test: (PASS|FAIL) take")
        check(any("PASS take" in ln for ln in lines), "after the restart a stranger's move is still refused")
    data("objects_remove", id=st["lock"])


def main():
    phase = sys.argv[1] if len(sys.argv) > 1 else "first"
    lab = labbot.Lab(PORT)
    log("status", json.dumps(lab.status())[:300])
    try:
        if phase == "first":
            first(lab)
        elif phase == "after-restart":
            after_restart(lab)
    except Exception as e:  # noqa: BLE001
        check(False, f"driver error: {type(e).__name__}: {e}")
    log(f"teams-test: DONE {passed} passed, {failed} failed")
    sys.exit(0 if failed == 0 else 1)


if __name__ == "__main__":
    main()
