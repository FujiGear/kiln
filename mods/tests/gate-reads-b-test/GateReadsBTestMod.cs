// SPDX-License-Identifier: MIT
// Lab test of the readers G3 left (dev.32 round 3 G3b):
//   - NPC compile: creatures on game bodies (the Vukah, the Scavenger) compile with their graph's states read through the
//     registry views (template -> its graph -> usedInputIds). The states the byte reader before G3b gave (a copy of it is
//     below, for this comparison only) are logged; the lab script compares them with the compiled creature's states in
//     the blocks report (kiln/data/blocks/gate-reads-b-test.json).
//   - The world progress index: its spires, shrines, roots, obelisks, bosses and the chests near each spire are written to
//     world-<route>.json in this mod's folder (route: KILN_WORLD_INDEX, "views" by default, "raw" for the labelled byte
//     reader); the lab script boots twice and compares the two files.
// Lines "gate-reads-b-test: PASS/FAIL ..." and "gate-reads-b-test: DONE pass=N fail=M" in kiln.log.
using System.Diagnostics;
using System.Text.Json.Nodes;
using Kiln;

namespace GateReadsBTest;

public sealed class GateReadsBTestMod : Mod
{
    private const string GraphType = "keen::anim_graph::runtime_graph::AnimationGraphResource2_0";
    private static readonly (string Block, BodyBlock Body)[] Bodies_ = [("vukah-mind", Bodies.Vukah), ("scavenger-mind", Bodies.Scavenger)];
    private int _pass, _fail, _phase, _tick;
    private string _route = "views";
    private JsonObject? _world;

    private void Check(bool ok, string what)
    {
        if (ok) _pass++;
        else _fail++;
        Log.Info($"gate-reads-b-test: {(ok ? "PASS" : "FAIL")} {what}");
    }

    public override void OnLoad()
    {
        _route = Environment.GetEnvironmentVariable("KILN_WORLD_INDEX") is "raw" ? "raw" : "views";
        Log.Info($"gate-reads-b-test: boot route {_route}");
        foreach (var (block, body) in Bodies_)
        {
            var old = OldStates(body.Template!);
            Log.Info($"gate-reads-b-test: GRAPH {body.Template} old [{string.Join(",", old.Order(StringComparer.Ordinal))}]");
            var sw = Stopwatch.StartNew();
            try
            {
                Blocks.Define(block, new CreatureBlock { Body = body });
                Log.Info($"gate-reads-b-test: GRAPH {body.Template} compiled in {sw.Elapsed.TotalMilliseconds:0.0} ms");
                Check(true, $"{block} ({body.Template}) compiles on its game body");
            }
            catch (Exception e)
            {
                Check(false, $"{block} ({body.Template}) did not compile: {e.Message}");
            }
        }
        Context.Tick.Pre += (in TickInfo _) =>
        {
            if (_phase >= 9) return;
            _tick++;
            try { Step(); }
            catch (Exception e) { Check(false, $"the test threw: {e}"); Done(); }
        };
        _ = Task.Run(async () =>
        {
            var sw = Stopwatch.StartNew();
            var ready = await WorldProgress.WhenReady(bosses: true, TimeSpan.FromMinutes(5));
            Log.Info($"gate-reads-b-test: world index ready={ready} in {sw.Elapsed.TotalSeconds:0.00} s: {WorldProgress.Status}");
            _world = World();
            _phase = Math.Max(_phase, 1);
        });
    }

    private void Done()
    {
        _phase = 9;
        Log.Info($"gate-reads-b-test: DONE pass={_pass} fail={_fail}");
    }

    private void Step()
    {
        if (_phase != 1 || _world is null) return;
        // the chests near each spire (the on-demand chunk reads), on the tick thread
        var chests = new JsonArray();
        foreach (var s in WorldProgress.Spires)
            foreach (var c in WorldProgress.Chests(s.Position, 256))
                chests.Add(new JsonObject { ["near"] = s.Id, ["lootId"] = c.LootId, ["template"] = c.Template, ["position"] = Pos(c.Position) });
        _world["chests"] = chests;
        var file = Path.Combine(Context.Info.Directory, $"world-{_route}.json");
        File.WriteAllText(file, _world.ToJsonString(new System.Text.Json.JsonSerializerOptions { WriteIndented = true }));
        var counts = $"spires {WorldProgress.Spires.Count}, shrines {WorldProgress.Shrines.Count}, roots {WorldProgress.ShroudRoots.Count}, " +
                     $"obelisks {WorldProgress.Obelisks.Count}, bosses {WorldProgress.Bosses.Count}, chests {chests.Count}";
        Log.Info($"gate-reads-b-test: WORLD {_route} {counts} -> {file}");
        Check(WorldProgress.Spires.Count > 0 && WorldProgress.Bosses.Count > 0, $"the world index has places and bosses ({counts})");
        Done();
    }

    private static JsonNode Pos(WorldPosition? p) => p is { } v ? new JsonArray(Math.Round(v.X, 3), Math.Round(v.Y, 3), Math.Round(v.Z, 3)) : null!;

    private static JsonObject Fact(ProgressFact? f) => f is null ? new JsonObject() : new JsonObject
    {
        ["id"] = f.Query.Id, ["type"] = f.Query.Type.ToString(), ["compare"] = f.Query.Compare.ToString(), ["value"] = f.Query.CompareValue,
        ["player"] = f.Query.PlayerOnly, ["scope"] = f.Scope.ToString(),
    };

    private static JsonObject World()
    {
        var w = new JsonObject();
        w["spires"] = new JsonArray(WorldProgress.Spires.Select(s => (JsonNode)new JsonObject
        {
            ["id"] = s.Id, ["template"] = s.Template, ["nameTag"] = s.NameTag, ["position"] = Pos(s.Position), ["unlock"] = Fact(s.Unlock),
        }).ToArray());
        w["shrines"] = new JsonArray(WorldProgress.Shrines.Select(s => (JsonNode)new JsonObject
        {
            ["id"] = s.Id, ["kind"] = s.Kind.ToString(), ["region"] = s.Region, ["template"] = s.Template, ["nameTag"] = s.NameTag,
            ["position"] = Pos(s.Position), ["discovery"] = Fact(s.Discovery),
        }).ToArray());
        w["roots"] = new JsonArray(WorldProgress.ShroudRoots.Select(r => (JsonNode)new JsonObject
        {
            ["id"] = r.Id, ["region"] = r.Region, ["well"] = r.ElixirWell, ["skillPoints"] = r.SkillPoints, ["position"] = Pos(r.Position),
            ["destruction"] = Fact(r.Destruction),
        }).ToArray());
        w["obelisks"] = new JsonArray(WorldProgress.Obelisks.Select(o => (JsonNode)new JsonObject
        {
            ["id"] = o.Id, ["region"] = o.Region, ["position"] = Pos(o.Position), ["reading"] = Fact(o.Reading),
        }).ToArray());
        w["bosses"] = new JsonArray(WorldProgress.Bosses.Select(b => (JsonNode)new JsonObject
        {
            ["id"] = b.Id, ["template"] = b.Template, ["spawner"] = b.Spawner, ["nameTag"] = b.NameTag, ["position"] = Pos(b.Position),
            ["kill"] = Fact(b.Kill),
        }).ToArray());
        return w;
    }

    // ---- the byte reader of NpcCompiler before G3b (for this comparison only): usedInputIds, a BlobArray<u32> at +0x28
    private static readonly (string Name, uint Hash)[] Engine =
    [
        ("Idle", 0x1490BED7), ("Walk", 0x1A8DBBBB), ("Run", 0x28689701), ("Sprint", 0x25369C6D), ("IdleCombat", 0x5D8FED2B),
        ("Fall", 0xDD657BE9), ("IdleSneak", 0x30387ABB), ("Sneak", 0x230EE7D7), ("Dead", 0x5E840C07), ("Stun", 0xE5699BCD),
    ];

    private static List<string> OldStates(string template)
    {
        var states = new List<string>();
        if (Creatures.Template(template) is not { } t || t.AnimationGraph == Guid.Empty) return states;
        if (Assets.ReadResource(new AssetKey(t.AnimationGraph, Assets.TypeHash(GraphType), 0)) is not { Length: >= 0x30 } raw) return states;
        var rel = BitConverter.ToInt32(raw, 0x28);
        var count = BitConverter.ToInt32(raw, 0x2c);
        var at = 0x28 + rel;
        var seen = new HashSet<string>(StringComparer.Ordinal);
        for (var i = 0; i < count && at + 4 * i + 4 <= raw.Length; i++)
        {
            var h = BitConverter.ToUInt32(raw, at + 4 * i);
            var name = Engine.FirstOrDefault(e => e.Hash == h).Name ?? $"0x{h:x8}";
            if (seen.Add(name)) states.Add(name);
        }
        return states;
    }
}
