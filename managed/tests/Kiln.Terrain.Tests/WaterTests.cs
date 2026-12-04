// SPDX-License-Identifier: MIT
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace TerrainTests;

[Collection(nameof(BuildGuardTests))]
public sealed class WaterTests
{
    private static readonly CellBox Box = new(64, 104, 64, 1, 2, 1);

    private sealed class Fake : IWaterWrites, IWaterWorld
    {
        internal readonly Dictionary<CellPos, ushort> Wet = new();
        internal readonly List<string> Calls = new();
        internal bool Loaded = true;
        internal string Denial = "";
        internal int Waits, Keeps, UnloadedWrites;
        internal bool ReadBackFails;
        internal Action? Waiting;
        internal Task? WaitTask;
        public bool Available => true;
        public VoxelGrid Grid => new(.5, default, 20480, 20480, 256, 0);
        public bool IsLoaded(CellBox box) => Loaded;
        public Voxel[] Read(CellBox box) => Enumerable.Range(0, box.SizeY).Select(i => FakeBuildTable.Get(new(box.X, box.Y + i, box.Z))).ToArray();
        public (ushort[]? Units, string Reason) Sample(CellBox box) => ReadBackFails && Calls.Count > 0
            ? (null, "water could not be sampled after the write") : (Enumerable.Range(0, box.SizeY)
                .Select(i => Wet.GetValueOrDefault(new(box.X, box.Y + i, box.Z))).ToArray(), "");
        public string Check(CellBox box, WaterOptions options) => Denial;
        public void Keep(CellBox box) { Keeps++; }
        public Task NextTick() { Waits++; Loaded = true; Waiting?.Invoke(); return WaitTask ?? Task.CompletedTask; }
        public (WaterStatus Status, int Units) Add(WorldPosition at, int units, double radius, bool sphere)
        {
            Calls.Add("water add");
            if (UnloadedWrites-- > 0) return (WaterStatus.ChunkNotLoaded, 0);
            var p = new CellPos((int)Math.Floor(at.X * 2), (int)Math.Floor(at.Y * 2), (int)Math.Floor(at.Z * 2));
            var left = units;
            while (left > 0)
            {
                var n = Math.Min(256 - Wet.GetValueOrDefault(p), left);
                Wet[p] = (ushort)(Wet.GetValueOrDefault(p) + n); left -= n;
                p = p with { Y = p.Y + 1 };
            }
            return (WaterStatus.Ok, units);
        }
        public (WaterStatus Status, int Units) Remove(WorldPosition at, int units, double radius)
        {
            Calls.Add("water remove");
            var p = new CellPos((int)Math.Floor(at.X * 2), (int)Math.Floor(at.Y * 2), (int)Math.Floor(at.Z * 2));
            var n = Math.Min(Wet.GetValueOrDefault(p), units);
            Wet[p] = (ushort)(Wet.GetValueOrDefault(p) - n);
            return (WaterStatus.Ok, n);
        }
        public (WaterStatus Status, int Units) ClearBox(WorldPosition min, WorldPosition max)
        {
            Calls.Add("water clear");
            var n = 0;
            foreach (var p in Wet.Keys.ToArray())
                if (p.X * .5 >= min.X && p.X * .5 < max.X && p.Y * .5 >= min.Y && p.Y * .5 < max.Y && p.Z * .5 >= min.Z && p.Z * .5 < max.Z)
                { n += Wet[p]; Wet[p] = 0; }
            return (WaterStatus.Ok, n);
        }
    }

    private static KilnHarness Start(out Fake fake)
    {
        FakeBuildTable.Use();
        var kiln = new KilnHarness(); kiln.Step(2); FakeBuildTable.Reset();
        fake = new(); Water.Writes = fake; Water.World = fake;
        return kiln;
    }

    [Fact]
    public async Task Fill_subtracts_existing_water_and_solids_and_keeps_the_region()
    {
        using var kiln = Start(out var f);
        f.Wet[new(Box.X, Box.Y, Box.Z)] = 128;
        var r = await kiln.Run(() => Water.Fill(Box, new() { Actor = new(94001) }));
        Assert.True(r.Ok, r.Reason); Assert.Equal(1.5, r.CellsAdded);
        Assert.Equal(1, r.Columns); Assert.True(r.JournalId > 0); Assert.Equal(1, f.Keeps);
        kiln.Run(() => Build.Write(Box with { SizeY = 1 }, [Voxel.Of(2)], new() { Journal = false }));
        f.Wet.Clear();
        r = await kiln.Run(() => Water.Fill(Box, new() { Journal = false, Flags = BuildFlags.Transient }));
        Assert.Equal(1, r.CellsAdded); Assert.Equal(1, f.Keeps);
    }

    [Fact]
    public async Task Refusals_do_not_write_and_load_wait_has_a_defined_timeout()
    {
        using var kiln = Start(out var f);
        f.Denial = "inside a base (pass InBases)";
        var r = await kiln.Run(() => Water.Fill(Box));
        Assert.False(r.Ok); Assert.Contains("base", r.Reason); Assert.Empty(f.Calls);
        f.Denial = ""; f.Loaded = false;
        r = await kiln.Run(() => Water.Fill(Box, new() { LoadTimeout = TimeSpan.Zero }));
        Assert.False(r.Ok); Assert.Contains("timed out", r.Reason); Assert.Empty(f.Calls);
        r = await kiln.Run(() => Water.Fill(Box));
        Assert.True(r.Ok, r.Reason); Assert.True(f.Waits > 0);
    }

    [Fact]
    public async Task Water_joins_transactions_and_undo_redo_preserve_missing_water()
    {
        using var kiln = Start(out var f);
        var tx = kiln.Run(() => Build.BeginTransaction(new() { Actor = new(94003), Label = "basin" }));
        await kiln.Run(() => Water.Fill(Box, new() { Actor = new(94003), Transaction = tx }));
        kiln.Run(() => tx.Commit());
        Assert.Single(Build.History("player:94003"));
        f.Wet[new(Box.X, Box.Y + 1, Box.Z)] = 0; // half of the water flowed away
        var undo = await kiln.Run(() => Build.Undo("player:94003"));
        Assert.False(undo!.Complete); Assert.Equal(1, undo.WaterRestored); Assert.Equal(1, undo.WaterMissing);
        Assert.Contains("flowed or drained", undo.Reason);
        var redo = await kiln.Run(() => Build.Redo("player:94003"));
        Assert.True(redo!.Complete, redo.Reason); Assert.Equal(1, redo.WaterRestored);
        Assert.Equal(256, f.Wet[new(Box.X, Box.Y, Box.Z)]);
        Assert.Equal(0, f.Wet[new(Box.X, Box.Y + 1, Box.Z)]);
    }

    [Fact]
    public async Task Clear_records_before_water_and_GameSave_does_not_keep_a_region()
    {
        using var kiln = Start(out var f);
        f.Wet[new(Box.X, Box.Y, Box.Z)] = 192;
        var r = await kiln.Run(() => Water.Clear(Box, new() { Actor = new(94004), Flags = BuildFlags.GameSave }));
        Assert.True(r.Ok, r.Reason); Assert.Equal(.75, r.CellsRemoved); Assert.Equal(0, f.Keeps);
        var undo = await kiln.Run(() => Build.Undo("player:94004"));
        Assert.True(undo!.Complete, undo.Reason); Assert.Equal(.75, undo.WaterRestored);
        Assert.Equal(192, f.Wet[new(Box.X, Box.Y, Box.Z)]);
    }

    [Fact]
    public void Real_base_checks_fail_closed_and_apply_the_optional_own_base_predicate()
    {
        using var kiln = Start(out _);
        var world = new BuildWaterWorld();
        FakeBuildTable.WaterBases = [new(new(777), new(32, 52, 32), new(2, 2, 2), false)];
        kiln.Run(() =>
        {
            Assert.Contains("base", world.Check(Box, new()));
            Assert.Equal("", world.Check(Box, new() { Flags = BuildFlags.InBases }));
            Assert.Contains("may not", world.Check(Box, new() { Flags = BuildFlags.InBases, BasePermission = _ => false }));
            Assert.Equal("", world.Check(Box, new() { Flags = BuildFlags.InBases, BasePermission = b => b.Altar.Value == 777 }));
            FakeBuildTable.BaseReadsAvailable = false;
            Assert.Contains("unavailable", world.Check(Box, new()));
            Assert.Contains("unavailable", world.Check(Box, new() { Flags = BuildFlags.InBases, BasePermission = _ => true }));
        });
    }

    [Fact]
    public async Task A_chunk_retry_rechecks_rules_before_writing()
    {
        using var kiln = Start(out var f);
        f.UnloadedWrites = 1;
        f.Waiting = () => f.Denial = "a protected zone";
        var r = await kiln.Run(() => Water.Fill(Box, new() { Actor = new(94005) }));
        Assert.False(r.Ok); Assert.Contains("protected zone", r.Reason); Assert.Empty(f.Wet);
        Assert.Empty(Build.History("player:94005"));
    }

    [Fact]
    public async Task A_failed_after_sample_retains_explicit_missing_volume_instead_of_guessing_an_undo()
    {
        using var kiln = Start(out var f);
        f.ReadBackFails = true;
        var r = await kiln.Run(() => Water.Fill(Box, new() { Actor = new(94006) }));
        Assert.False(r.Ok); Assert.True(r.JournalId > 0);
        f.ReadBackFails = false;
        var undo = await kiln.Run(() => Build.Undo("player:94006"));
        Assert.False(undo!.Complete); Assert.Equal(2, undo.WaterMissing); Assert.Equal(0, undo.WaterRestored);
        Assert.Equal(512, f.Wet.Values.Sum(x => (int)x));
    }

    [Fact]
    public async Task A_transaction_cannot_commit_while_a_water_edit_is_waiting()
    {
        using var kiln = Start(out var f);
        var due = new TaskCompletionSource();
        f.Loaded = false; f.WaitTask = due.Task;
        var tx = kiln.Run(() => Build.BeginTransaction(new() { Actor = new(94007) }));
        var pending = kiln.Run(() => Water.Fill(Box, new() { Actor = new(94007), Transaction = tx }));
        kiln.Run(() => Assert.Throws<InvalidOperationException>(() => tx.Commit()));
        kiln.Run(() => due.SetResult());
        var result = await pending; Assert.True(result.Ok, result.Reason);
        kiln.Run(() => tx.Commit());
        Assert.Single(Build.History("player:94007"));
    }

    [Fact]
    public async Task Column_budget_slices_fills_and_bad_arguments_never_reach_the_game()
    {
        using var kiln = Start(out var f);
        var r = await kiln.Run(() => Water.Fill(Box with { SizeX = 3 }, new() { ColumnsPerStep = 1, Journal = false }));
        Assert.True(r.Ok, r.Reason); Assert.Equal(3, r.Columns); Assert.Equal(2, f.Waits);
        await Assert.ThrowsAsync<ArgumentException>(() => kiln.Run(() => Water.Pour(new(32, 52, 32), double.NaN)));
        await Assert.ThrowsAsync<ArgumentException>(() => kiln.Run(() => Water.Draw(new(32, 52, 32), 1, 100)));
        Assert.NotNull(r.DisplayName); Assert.NotNull(r.Reason); Assert.NotNull(new WaterOptions().DisplayName);
    }
}
