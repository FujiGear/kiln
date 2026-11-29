// SPDX-License-Identifier: MIT
// B5 lab test, player-free. Prints "powers-test: PASS ..." / "FAIL ..." / "INFO ..." lines to kiln.log, then "powers-test:
// done N passed, M failed". A 1_Player entity (no client) spawned 40 m from the flame altar, treated as a player by
// Kiln.Rules (Rules.Simulate), asks the game to unlock nodes of its own tree through its own input (kiln.skills' lab op
// 0, as the player's client would). Such an entity has no skill points: the game's cost check refuses every node with
// a price, so a node unlocked here was unlocked because PlayerRules.SkillCost made it cheaper.
using System.Diagnostics;
using Kiln;

namespace PowersTest;

public sealed class PowersTestMod : Mod
{
    private int _pass, _fail;
    // two game nodes: the first next to a root, the second linked from it, 2 points each (docs/re/progression.md 3)
    private const uint First = 0xc01ee111, Second = 0xbc1ca1a4;

    public override void OnLoad()
    {
        Directory.CreateDirectory(Path.GetFullPath(Path.Combine(Context.DataDirectory, "..", "skills")));
        File.WriteAllText(Path.GetFullPath(Path.Combine(Context.DataDirectory, "..", "skills", "lab-ops")), "");
        if (!Client.IsDedicatedServer)
        {
            Info("client: the suite runs on a dedicated (lab) server");
            return;
        }
        _ = Run();
    }

    private void Check(bool ok, string what)
    {
        if (ok) _pass++;
        else _fail++;
        Log.Info($"powers-test: {(ok ? "PASS" : "FAIL")} {what}");
    }

    private void Info(string s) => Log.Info($"powers-test: INFO {s}");

    private async Task Steps(int n)
    {
        for (var i = 0; i < n; i++) await Context.Scheduler.NextTick();
    }

    private async Task Run()
    {
        try
        {
            var sw = Stopwatch.StartNew();
            while (!Spawn.WorldRunning && sw.Elapsed.TotalSeconds < 240) await Context.Scheduler.NextTick();
            await Steps(40);
            Check(Capabilities.Is("rules.skill_cost"), $"capability rules.skill_cost is available ({Capabilities.Get("rules.skill_cost")})");
            var p = await MakePlayer();
            if (!p.IsNone)
            {
                Rules.Simulate(p);
                await SkillCost(p);
                await Powers(p);
                Rules.Simulate(p, false);
            }
        }
        catch (Exception e)
        {
            Check(false, $"the suite threw: {e}");
        }
        Log.Info($"powers-test: done {_pass} passed, {_fail} failed");
    }

    private async Task<EntityId> MakePlayer()
    {
        WorldPosition? anchor = null;
        foreach (var f in new[] { "FlameAltar", "Altar", "Townsfolk", "NPC_" })
        {
            var id = Spawn.FindByName(f, max: 1).FirstOrDefault();
            if (!id.IsNone && Spawn.Inspect(id) is { } inf)
            {
                anchor = inf.Position;
                break;
            }
        }
        if (anchor is not { } a)
        {
            Check(false, "no anchor entity in the world");
            return default;
        }
        var p = await Spawn.Entity("1_Player", new WorldPosition(a.X + 40, a.Y + 0.5, a.Z + 40), 0,
            new SpawnOptions { Tag = "powers-test", Flags = SpawnFlags.Transient });
        await Steps(30);  // kiln.skills maps a PlayerState entity without a player record within a few steps
        Check(World.ComponentSize(p, "UnlockedSkillNodes") == 2316, $"a player-template entity {p} with UnlockedSkillNodes");
        return p;
    }

    private bool Unlocked(EntityId p, uint node) => GameTree.Query(p, node)?.Unlocked == true;

    private async Task Ask(EntityId p, int op, uint node = 0)
    {
        GameTree.GameRequest(p, op, node);
        await Steps(4);
    }

    private async Task SkillCost(EntityId p)
    {
        await Ask(p, 3);  // the join check waits for skill-point knowledge, which this entity never gets
        var q = GameTree.Query(p, First);
        Check(q is { Unlocked: false, Reachable: true }, $"0x{First:x8} is reachable and locked ({q})");
        var spent0 = GameTree.PointsSpent(p);
        Info($"PointsSpent before: {spent0}");

        // the game's price: refused (no points)
        await Ask(p, 0, First);
        Check(!Unlocked(p, First), "at the game's price the game refuses the unlock (the entity has no skill points)");

        // free
        Check(spent0 == 0, $"PointsSpent of a fresh tree is 0 ({spent0})");
        var free = Rules.Apply(p, new PlayerRules { SkillCost = 0 }, label: "powers-test:free");
        await Steps(3);
        Check(Rules.Of(p).SkillCost == 0, $"the effective skill cost is 0 ({Rules.Of(p)})");
        // Kiln's own Reachable (Query) is no unlock: its discount never reaches a later sum (seen: -1 in the lab's 2nd run)
        _ = GameTree.Query(p, First);
        Check(GameTree.PointsSpent(p) == 0, $"a query, then PointsSpent, under a factor: still 0 ({GameTree.PointsSpent(p)})");
        await Ask(p, 0, First);
        Check(Unlocked(p, First), "free: the game's own unlock handler takes the node with 0 points");
        Check(GameTree.PointsSpent(p) == spent0, $"free: PointsSpent counts what was paid ({GameTree.PointsSpent(p)}, was {spent0})");

        // the unlearn: the game charges the node's price in respec items, has none, and undoes it: the record stays
        await Ask(p, 1, First);
        Check(Unlocked(p, First) && GameTree.PointsSpent(p) == spent0,
            $"an unlearn the game undid (no respec items) keeps the level and its discount (PointsSpent {GameTree.PointsSpent(p)})");

        // the rule ends: what was paid is kept, and the next node costs the game's price again
        free.Dispose();
        await Steps(3);
        Check(Rules.Of(p).SkillCost == 1, "the rule ended: the game's price");
        Check(GameTree.PointsSpent(p) == spent0, $"after the rule: the node still counts as free ({GameTree.PointsSpent(p)})");
        await Ask(p, 0, Second);
        Check(!Unlocked(p, Second), "after the rule: the next node at the game's price is refused");

        // half: 1 of 2 points, and the entity has 0
        var half = Rules.Apply(p, new PlayerRules { SkillCost = 0.5 }, label: "powers-test:half");
        await Steps(3);
        await Ask(p, 0, Second);
        Check(!Unlocked(p, Second), "half: a 2-point node costs 1, and 0 points are not enough");
        half.Dispose();

        // the respec costs what was paid (0 here): free, and the record goes with the tree
        await Ask(p, 2);
        Check(!Unlocked(p, First), "the respec (paid 0) reset the tree");
        Check(GameTree.PointsSpent(p) == 0, $"after the respec PointsSpent is 0 ({GameTree.PointsSpent(p)})");
        var again = Rules.Apply(p, new PlayerRules { SkillCost = 0 }, label: "powers-test:again");
        await Steps(3);
        await Ask(p, 0, First);
        await Ask(p, 0, Second);
        Check(Unlocked(p, First) && Unlocked(p, Second) && GameTree.PointsSpent(p) == 0,
            $"free again: two nodes, PointsSpent {GameTree.PointsSpent(p)}");
        again.Dispose();
        await Ask(p, 2);
    }

    // The powers' rule set, as Kiln.Admin's powers_set gives it (Kiln.Admin's ops need a joined player).
    private async Task Powers(EntityId p)
    {
        var set = Rules.Apply(p, new PlayerRules { Invulnerable = true, MinStamina = 1, MinMana = 1, NoFallDamage = true }, label: "kiln-admin:powers");
        await Steps(6);
        Check(Combat.IsInvulnerable(p), "the powers' rule set: invulnerable");
        var h = Combat.GetHealth(p);
        var hit = await Combat.Damage(p, 25, EntityId.None, new DamageOptions { NoCredit = true });
        Check(hit.State == HitState.Dropped && Combat.GetHealth(p)?.Current == h?.Current, $"a hit is dropped ({hit.State}, health {Combat.GetHealth(p)})");
        set.Dispose();
        await Steps(6);
        Check(!Combat.IsInvulnerable(p), "the rule set ended: no god mode left on the entity");
    }
}
