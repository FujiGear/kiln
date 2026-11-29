// SPDX-License-Identifier: MIT
// Lab test of the Gate's one reader (dev.32 round 3 G3): Kiln's own read APIs answer with the registries' resolved values.
//   - With content/registry.json (the "edits" boot): items wood logs maxStack 777, balance altarsPerFlameLevel[3] 40, the
//     spinning wheel's string recipe duration 7 s, Enemy_Vukah_Melee level 33. Items.Get, WorldProgress.LimitsAt,
//     Gameplay.Recipe and Creatures.Templates must read those; then a live Registry.Change (wood logs 888) shows in Items.Get
//     a few ticks later (the registry's next generation).
//   - Without it (the lab removes the file; the "old" boot, with BigStacks built before the Gate): every value the readers
//     give equals the old path's: Items.Get and kiln.content's live entry, LimitsAt and the balancing table's bytes as the
//     reader before dev.32 parsed them (a copy of that parser is below, for this comparison only), Gameplay.Recipe and the
//     recipe's live entry.
// The old parser is also run on the "edits" boot: it answers the audit's open point (did LimitsAt see registry edits?).
// Lines "gate-reads-test: PASS/FAIL ..." and "gate-reads-test: DONE pass=N fail=M" in kiln.log.
using System.Buffers.Binary;
using Kiln;
using DataRegistry = Kiln.Registry.Registry;

namespace GateReadsTest;

public sealed class GateReadsTestMod : Mod
{
    private const string Wood = "Material_T1_Wood_Logs", Recipe = "Material_T1_Factory_String_SpinningWheel", Vukah = "Enemy_Vukah_Melee";
    private int _pass, _fail, _tick, _phase;
    private bool _edits;
    private Kiln.Registry.RegistryChange? _live;

    private void Check(bool ok, string what)
    {
        if (ok) _pass++;
        else _fail++;
        Log.Info($"gate-reads-test: {(ok ? "PASS" : "FAIL")} {what}");
    }

    public override void OnLoad()
    {
        _edits = File.Exists(Path.Combine(Context.Info.Directory, "content", "registry.json"));
        Log.Info($"gate-reads-test: boot {(_edits ? "edits" : "old")}");
        Content.OnReady(_ => _phase = Math.Max(_phase, 1));
        Context.Tick.Pre += (in TickInfo _) =>
        {
            if (_phase == 0 || _phase >= 9) return;
            _tick++;
            try { Step(); }
            catch (Exception e) { Check(false, $"the test threw: {e}"); Done(); }
        };
    }

    private void Done()
    {
        _phase = 9;
        Log.Info($"gate-reads-test: DONE pass={_pass} fail={_fail}");
    }

    private void Step()
    {
        if (_phase == 1)
        {
            // kiln.items has its catalog once the server world runs (before that Items.All is empty, as before dev.32); the
            // registry's rows are read on a worker at each published generation
            if (_tick < 60 || (Items.All.Count == 0 && _tick < 3000)) return;
            Log.Info($"gate-reads-test: {Items.All.Count} items in the catalog at tick {_tick}");
            if (_edits) Edits();
            else Old();
            if (_phase != 9) _phase = 2;
            _tick = 0;
            return;
        }
        if (_phase == 2 && _edits)
        {
            if (_tick == 1)
            {
                _live = DataRegistry.Change(view => view.Items["game:material_t1_wood_logs"].MaxStack = 888);
                Check(_live.Result.Ok, $"live Registry.Change wood logs 888: {_live.Result.Outcome} {_live.Result.Reason}");
                return;
            }
            var now = Items.Lookup(Wood)?.MaxStack;
            if (now == 888 || _tick > 600)
            {
                Check(now == 888, $"Items.Get after a live change shows the registry's next generation (888) within {_tick} ticks: {now}");
                Done();
            }
            return;
        }
        Done();
    }

    private void Edits()
    {
        var wood = Items.Lookup(Wood);
        Check(wood?.MaxStack == 777, $"Items.Get(wood logs).MaxStack is the registry's 777: {wood?.MaxStack}");
        Check(Content.Items.Get(Wood)?.GetNumber("maxStackSize") == 777, $"kiln.content's live wood logs maxStackSize 777: {Content.Items.Get(Wood)?.GetNumber("maxStackSize")}");
        var l3 = WorldProgress.LimitsAt(3);
        Check(l3?.Altars == 40, $"WorldProgress.LimitsAt(3).Altars is the registry's 40: {l3?.Altars}");
        var old = OldLimits();
        Log.Info($"gate-reads-test: the reader before dev.32 (the balancing table's bytes kiln.assets serves) gives altars[3] = {(old is null ? "unreadable" : old.Value.Altars[3])}");
        var r = Content.Recipes.Get(Recipe);
        var g = r is null ? null : Gameplay.Recipe(r.Id);
        Check(g is not null && Math.Abs(g.Duration.TotalSeconds - 7) < 1e-6, $"Gameplay.Recipe({Recipe}).Duration is the registry's 7 s: {g?.Duration.TotalSeconds}");
        var v = Creatures.Template(Vukah);
        Check(v?.Level == 33, $"Creatures.Template({Vukah}).Level is the registry's 33: {v?.Level}");
        Check(Creatures.Templates.FirstOrDefault(t => t.Name == Vukah)?.Level == 33, "Creatures.Templates holds the same 33");
    }

    private void Old()
    {
        // an old mod's numbers: every reader gives what the path before the Gate's one reader gave
        var wood = Items.Lookup(Wood);
        var live = Content.Items.Get(Wood)?.GetNumber("maxStackSize");
        Check(wood is not null && wood.MaxStack == live, $"Items.Get(wood logs).MaxStack equals kiln.content's live value (BigStacks' code): {wood?.MaxStack} / {live}");
        var old = OldLimits();
        if (old is not { } t)
        {
            Check(false, "the balancing table's bytes parse as before");
            return;
        }
        var same = 0;
        for (var level = 0; level <= t.Max; level++)
        {
            var l = WorldProgress.LimitsAt(level);
            if (l is not null && l.Altars == t.Altars[level] && l.WaterSources == t.Water[level] && l.FogResistance == t.FogBase + t.FogPer * level) same++;
            else Log.Info($"gate-reads-test: level {level}: LimitsAt {l} vs the old reader's altars {t.Altars[level]}, water {t.Water[level]}, fog {t.FogBase + t.FogPer * level}");
        }
        Check(same == t.Max + 1, $"LimitsAt of every flame level 0..{t.Max} equals the reader before dev.32: {same} of {t.Max + 1}");
        Check(WorldProgress.LimitsAt(t.Max + 1) is null, "LimitsAt above the maximum is null, as before");
        var r = Content.Recipes.Get(Recipe);
        var g = r is null ? null : Gameplay.Recipe(r.Id);
        var d = r?.GetNumber("craftingDuration");
        Check(g is not null && d is not null && Math.Abs(g.Duration.TotalSeconds - d.Value) < 1e-6, $"Gameplay.Recipe duration equals the recipe's live entry: {g?.Duration.TotalSeconds} / {d}");
    }

    // The reader of WorldProgress.LimitsAt before dev.32 (Kiln.Quests/WorldProgressFlame.cs at 4867ad8b), for comparison only:
    // the bytes kiln.assets serves, at the layout of game data 1287369.
    private readonly record struct Table(int Max, int FogBase, int FogPer, byte[] Altars, byte[] Water);

    private static Table? OldLimits()
    {
        var keys = Assets.ListResources(Assets.TypeHash("keen::BalancingTable"));
        if (keys.Length != 1 || Assets.ReadResource(keys[0]) is not { } b || b.Length < 0x1c8) return null;
        uint U32(int at) => BinaryPrimitives.ReadUInt32LittleEndian(b.AsSpan(at));
        (int At, int Count) Arr(int at) => (at + BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(at)), (int)U32(at + 4));
        var max = (int)U32(4);
        var (aAt, aCount) = Arr(0x1b8);
        var (wAt, wCount) = Arr(0x1c0);
        if (max is < 1 or > 255 || aCount != max + 1 || wCount != max + 1 || aAt + aCount > b.Length || wAt + wCount > b.Length) return null;
        return new Table(max, (int)U32(0x64), (int)U32(0x68), b.AsSpan(aAt, aCount).ToArray(), b.AsSpan(wAt, wCount).ToArray());
    }
}
