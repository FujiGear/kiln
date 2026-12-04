// SPDX-License-Identifier: MIT
namespace Kiln;

/// <summary>Simulated water, not voxel materials. Water flows after every edit. Server tick only, between updates.
/// Since 0.2.0-dev.32.18.</summary>
[ServerOnly]
public static class Water
{
    /// <summary>Internal water units in one full voxel cell. API amounts use full cells.</summary>
    public const int UnitsPerCell = 256;
    /// <summary>Safety bound for the game's cubic temporary queue, in metres.</summary>
    public const double MaxRadius = 8;
    // A whole column must fit the native water probe budget even when re-read after a write.
    internal const int MaxColumnHeight = 128;
    internal static IWaterWrites Writes = new NativeWaterWrites();
    internal static IWaterWorld World = new BuildWaterWorld();
    internal static bool RawAvailable => Build.Available && Capabilities.Is("build.read") && Queries.WaterAvailable && Writes.Available;

    /// <summary>Whether the Build water API and its voxel/water readers and native writes are present.</summary>
    [AnyThread, CapabilityGuard("build.water")]
    public static bool Available { get { Build.Rows.Ensure(); return RawAvailable; } }

    private static void Ensure()
    {
        Services.RequireTickThread("Water");
        // A replaced seam is only used by host tests; production always checks every dependency.
        if (Writes is NativeWaterWrites && !Available)
            throw ServiceCaps.Unavailable("build.water", "water is off on this server");
    }
    internal static WorldPosition Corner(CellPos cell)
    {
        var g = World.Grid;
        return new(g.Origin.X + cell.X * g.CellSize, g.Origin.Y + cell.Y * g.CellSize, g.Origin.Z + cell.Z * g.CellSize);
    }
    internal static WorldPosition Center(CellPos cell)
    {
        var p = Corner(cell); var h = World.Grid.CellSize / 2;
        return new(p.X + h, p.Y + h, p.Z + h);
    }
    private static CellPos Cell(WorldPosition p)
    {
        var g = World.Grid;
        return new(checked((int)Math.Floor((p.X - g.Origin.X) / g.CellSize)),
            checked((int)Math.Floor((p.Y - g.Origin.Y) / g.CellSize)), checked((int)Math.Floor((p.Z - g.Origin.Z) / g.CellSize)));
    }
    internal static void CheckBox(CellBox box)
    {
        Build.CheckBox(box);
        if ((long)box.X + box.SizeX > int.MaxValue || (long)box.Y + box.SizeY > int.MaxValue || (long)box.Z + box.SizeZ > int.MaxValue)
            throw new ArgumentException("water box coordinates overflow", nameof(box));
        if (box.SizeY > MaxColumnHeight)
            throw new ArgumentException($"water columns are at most {MaxColumnHeight} cells tall per edit (sampling safety budget)", nameof(box));
    }
    private static WaterOptions Options(WaterOptions? options)
    {
        var o = options ?? new();
        const BuildFlags allowed = BuildFlags.InBases | BuildFlags.RespectZones | BuildFlags.Transient | BuildFlags.GameSave | BuildFlags.DryRun;
        if ((o.Flags & ~allowed) != 0 || (o.Flags & (BuildFlags.Transient | BuildFlags.GameSave)) == (BuildFlags.Transient | BuildFlags.GameSave)
            || o.LoadTimeout < TimeSpan.Zero || o.ColumnsPerStep is < 1 or > 64)
            throw new ArgumentException("invalid water flags, timeout or column budget", nameof(options));
        o.Transaction?.Validate(o.BuildOptions);
        return o;
    }

    /// <summary>Calls the game's Add with a full-cell volume and radius in metres. Water can leave the affected box.
    /// Radius is 0 to MaxRadius; amounts are rounded to 1/256 cell. Since 0.2.0-dev.32.18.</summary>
    [TickThreadOnly, RequiresCapability("build.water")]
    public static Task<WaterResult> Pour(WorldPosition at, double cells, double radius = .5, WaterOptions? options = null) => Point(at, cells, radius, options, false);
    /// <summary>Calls the game's Remove with a full-cell volume and radius in metres. Same safety bounds as Pour.
    /// Since 0.2.0-dev.32.18.</summary>
    [TickThreadOnly, RequiresCapability("build.water")]
    public static Task<WaterResult> Draw(WorldPosition at, double cells, double radius = .5, WaterOptions? options = null) => Point(at, cells, radius, options, true);
    private static async Task<WaterResult> Point(WorldPosition at, double cells, double radius, WaterOptions? options, bool draw)
    {
        if (!double.IsFinite(at.X) || !double.IsFinite(at.Y) || !double.IsFinite(at.Z)
            || !double.IsFinite(cells) || cells < 0 || cells * UnitsPerCell > int.MaxValue
            || !double.IsFinite(radius) || radius < 0 || radius > MaxRadius)
            throw new ArgumentException("water position, amount or radius is invalid");
        Ensure(); var o = Options(options);
        // Include the possible vertical volume and the native disk's extra half-cell fringe.
        var margin = radius + World.Grid.CellSize;
        var height = Math.Max(margin, cells * World.Grid.CellSize);
        CellPos lo, hi;
        try { lo = Cell(new(at.X - margin, at.Y - height, at.Z - margin)); hi = Cell(new(at.X + margin, at.Y + height, at.Z + margin)); }
        catch (OverflowException) { throw new ArgumentException("water position or volume is outside the grid"); }
        var box = CellBox.FromCorners(lo, hi); CheckBox(box);
        return await Run(box, o, draw ? Mode.Draw : Mode.Pour, at, (int)Math.Round(cells * UnitsPerCell), radius);
    }

    /// <summary>Pours the box's empty-cell volume minus existing sampled water, column by column at the lowest empty cell.
    /// Water then settles; this is not a fixed water shape. Since 0.2.0-dev.32.18.</summary>
    [TickThreadOnly, RequiresCapability("build.water")]
    public static async Task<WaterResult> Fill(CellBox box, WaterOptions? options = null)
    {
        Ensure(); CheckBox(box); return await Run(box, Options(options), Mode.Fill, default, 0, 0);
    }
    /// <summary>Clears water inside the box with the game's altar operation, sliced by column. Since 0.2.0-dev.32.18.</summary>
    [TickThreadOnly, RequiresCapability("build.water")]
    public static async Task<WaterResult> Clear(CellBox box, WaterOptions? options = null)
    {
        Ensure(); CheckBox(box); return await Run(box, Options(options), Mode.Clear, default, 0, 0);
    }
    /// <summary>Samples one XZ column over [yMin, yMax), at most 128 cells. No writes or waits.
    /// Since 0.2.0-dev.32.18.</summary>
    [TickThreadOnly, RequiresCapability("build.water")]
    public static WaterColumn Column(int x, int z, int yMin, int yMax)
    {
        Ensure();
        var size = (long)yMax - yMin;
        if (size <= 0 || size > MaxColumnHeight) throw new ArgumentException("invalid water column height");
        var box = new CellBox(x, yMin, z, 1, (int)size, 1); CheckBox(box);
        var (units, why) = World.Sample(box);
        return new(units is not null, why, box, units is null ? Array.Empty<ushort>() : Array.AsReadOnly(units));
    }
    /// <summary>Reads the current WaterWorldResource and its reflected enum by name; Unknown if unavailable or unfamiliar.
    /// No material ids or game enum numbers are compiled in. Since 0.2.0-dev.32.18.</summary>
    [TickThreadOnly]
    public static WaterBehaviour BehaviourOf(byte material)
    {
        Services.RequireTickThread("Water.BehaviourOf");
        if (!ReflectedResources.Available) return WaterBehaviour.Unknown;
        try
        {
            var resources = ReflectedResources.All("WaterWorldResource").Take(2).ToArray();
            if (resources.Length != 1) return WaterBehaviour.Unknown;
            var resource = resources[0];
            var field = resource.Type.Fields.FirstOrDefault(x => x.Name == "waterBehaviourTypes");
            var type = field.Type?.Resolved.Inner?.Resolved;
            if (type is null || resource.Count("waterBehaviourTypes") <= material) return WaterBehaviour.Unknown;
            var value = resource.Get<long>($"waterBehaviourTypes[{material}]");
            var name = type.EnumValues.FirstOrDefault(x => x.Value == value).Name;
            return Enum.TryParse<WaterBehaviour>(name, out var result) ? result : WaterBehaviour.Unknown;
        }
        catch (Exception e) when (e is ArgumentException or InvalidDataException or KeyNotFoundException or InvalidOperationException or NotSupportedException)
        { return WaterBehaviour.Unknown; }
    }

    private enum Mode { Fill, Clear, Pour, Draw }
    private static IEnumerable<CellBox> Columns(CellBox box)
    {
        for (var z = 0; z < box.SizeZ; z++)
        for (var x = 0; x < box.SizeX; x++) yield return new(box.X + x, box.Y, box.Z + z, 1, box.SizeY, 1);
    }
    private static async Task<WaterResult> Run(CellBox box, WaterOptions o, Mode mode, WorldPosition at, int units, double radius)
    {
        var generation = Lifecycle.ServerSession;
        if (!Build.Editing(BuildEditKind.Water, box, o.BuildOptions))
            return new(false, "the water edit was canceled", 0, 0, 0, box.SizeX * box.SizeZ, 0);
        var entry = o.Journal ? Journal.Begin(BuildEditKind.Water, o.BuildOptions) : null;
        using var pending = o.Transaction?.HoldWater();
        var mod = ModContext.CurrentMod;
        Func<string?> unloading = () => "a water edit is finishing its current slice";
        if (mod is not null) mod.UnloadStarting += unloading;
        var total = box.SizeX * box.SizeZ;
        int processed = 0, slice = 0;
        long added = 0, removed = 0;
        var why = "";
        var point = mode is Mode.Pour or Mode.Draw;
        var snapshots = new List<(CellBox Box, ushort[] Before)>();
        long id = 0;
        try
        {
            foreach (var column in Columns(box))
            {
                if (slice++ == o.ColumnsPerStep) { slice = 1; await World.NextTick(); }
                if (SessionEnded(generation)) { why = "server stopped during the water edit"; break; }
                o.Transaction?.Validate(o.BuildOptions);
                // A point call's whole disk is checked again immediately before writing, after all loading waits.
                why = World.Check(point ? box : column, o);
                if (why.Length > 0) break;
                var start = DateTime.UtcNow;
                while (!World.IsLoaded(column))
                {
                    if (DateTime.UtcNow - start >= o.LoadTimeout) { why = "the water area's voxel tiles aren't loaded yet (timed out)"; break; }
                    await World.NextTick();
                    if (SessionEnded(generation)) { why = "server stopped during the water edit"; break; }
                }
                if (why.Length > 0) break;
                var sample = await Sample(column, o.LoadTimeout, generation);
                if (sample.Units is null) { why = sample.Reason; break; }
                if (point) { snapshots.Add((column, sample.Units)); continue; }
                var before = sample.Units;
                var amount = 0; var bottom = -1;
                if (mode == Mode.Fill)
                {
                    var voxels = World.Read(column);
                    for (var y = 0; y < voxels.Length; y++)
                        if (voxels[y].IsAir && !voxels[y].IsBuilding)
                        { if (bottom < 0) bottom = y; amount += UnitsPerCell - before[y]; }
                }
                if ((o.Flags & BuildFlags.DryRun) != 0 || mode == Mode.Fill && amount == 0) { processed++; continue; }
                why = World.Check(column, o); // callbacks/waits must not leave stale permission data
                if (why.Length > 0) break;
                o.Transaction?.Validate(o.BuildOptions);
                Keep(column, o);
                var result = await Write(() => mode == Mode.Clear ? Writes.ClearBox(Corner(column.Min), Corner(column.End))
                    : Writes.Add(Center(column.Min with { Y = column.Y + bottom }), amount, World.Grid.CellSize / 2, false), o, column, generation);
                // Record the mutation before a potentially yielding readback. An unavailable after-sample is
                // explicit, never a silently lost edit or a guessed distribution that undo would write back.
                var pendingPatch = PendingPatch(entry, column, before, 0, mode == Mode.Clear);
                var expected = mode == Mode.Clear ? before.Sum(x => (int)x) : result.Units;
                if (entry is not null) entry.WaterUnknownUnits += expected;
                var after = await Sample(column, o.LoadTimeout, generation);
                if (after.Units is { } values)
                {
                    if (pendingPatch is not null) { values.CopyTo(pendingPatch.After, 0); pendingPatch.Verified = true; }
                    var observed = Math.Max(0, mode == Mode.Clear ? before.Sum(x => (long)x) - values.Sum(x => (long)x)
                        : values.Sum(x => (long)x) - before.Sum(x => (long)x));
                    if (mode == Mode.Clear) removed += observed;
                    if (entry is not null) entry.WaterUnknownUnits -= Math.Min(expected, observed);
                }
                else { why = after.Reason; }
                if (mode == Mode.Fill) added += result.Units;
                processed++;
                if (result.Status != WaterStatus.Ok) why = result.Refusal.Length > 0 ? result.Refusal : Reason(result.Status);
                if (why.Length > 0) break;
            }
            if (point && why.Length == 0)
            {
                why = World.Check(box, o); o.Transaction?.Validate(o.BuildOptions);
                if (why.Length == 0 && (o.Flags & BuildFlags.DryRun) == 0 && units > 0)
                {
                    Keep(box, o);
                    var result = await Write(() => mode == Mode.Pour ? Writes.Add(at, units, radius, o.Sphere) : Writes.Remove(at, units, radius), o, box, generation);
                    if (mode == Mode.Pour) added = result.Units; else removed = result.Units;
                    var patches = snapshots.Select(s => PendingPatch(entry, s.Box, s.Before, 0, mode == Mode.Draw)).ToArray();
                    if (entry is not null) entry.WaterUnknownUnits += result.Units;
                    slice = 0; long observed = 0;
                    for (var i = 0; i < snapshots.Count; i++)
                    {
                        var s = snapshots[i];
                        if (slice++ == o.ColumnsPerStep) { slice = 1; await World.NextTick(); }
                        var after = await Sample(s.Box, o.LoadTimeout, generation);
                        if (after.Units is { } values)
                        {
                            if (patches[i] is { } patch) { values.CopyTo(patch.After, 0); patch.Verified = true; }
                            observed += Math.Max(0, mode == Mode.Draw ? s.Before.Sum(x => (long)x) - values.Sum(x => (long)x)
                                : values.Sum(x => (long)x) - s.Before.Sum(x => (long)x));
                        }
                        else why = after.Reason;
                    }
                    if (entry is not null) entry.WaterUnknownUnits -= Math.Min(result.Units, observed);
                    if (result.Status != WaterStatus.Ok) why = result.Refusal.Length > 0 ? result.Refusal : Reason(result.Status);
                }
                processed = total;
            }
        }
        finally
        {
            // Retain completed slices even if a mod callback throws or a later slice refuses.
            if (mod is not null) mod.UnloadStarting -= unloading;
            // A load retry can be refused before it writes. Do not turn its unchanged readback into an empty edit.
            entry?.Water.RemoveAll(p => p.Before.SequenceEqual(p.After));
            if (entry?.HasContent == true && generation == Lifecycle.ServerSession && Lifecycle.Phase is not (ServerPhase.Stopping or ServerPhase.Idle))
            {
                if (o.Transaction is { } tx) { tx.Append(entry); Journal.Edited(entry.Owner); }
                else id = Journal.Commit(entry, o.Label ?? "water");
            }
            else if (added > 0 || removed > 0) Journal.Edited(Journal.OwnerOf(o.BuildOptions));
        }
        if (Events.HasSubscribers<BuildEditEvent>())
            Events.Post(new BuildEditEvent(BuildEditKind.Water, box, o.Actor, Build.Caller, o.Label, null, [], [], id,
                historyChanged: added > 0 || removed > 0));
        return new(why.Length == 0, why, added / (double)UnitsPerCell, removed / (double)UnitsPerCell, processed,
            why.Length == 0 ? 0 : Math.Max(1, total - processed), id);
    }
    private static WaterPatch? PendingPatch(JournalEntry? entry, CellBox box, ushort[] before, int units, bool remove)
    {
        if (entry is null) return null;
        var patch = new WaterPatch(box, (ushort[])before.Clone(), (ushort[])before.Clone()) { Verified = false };
        var remaining = units;
        for (var i = 0; i < patch.After.Length && remaining > 0; i++)
        {
            var n = Math.Min(remaining, remove ? patch.After[i] : UnitsPerCell - patch.After[i]);
            patch.After[i] = (ushort)(remove ? patch.After[i] - n : patch.After[i] + n); remaining -= n;
        }
        entry.WaterUnknownUnits += remaining;
        entry.Water.Add(patch);
        return patch;
    }
    private static void Keep(CellBox box, WaterOptions o)
    {
        if ((o.Flags & (BuildFlags.Transient | BuildFlags.GameSave)) == 0) World.Keep(box);
    }
    private static async Task<(ushort[]? Units, string Reason)> Sample(CellBox box, TimeSpan timeout, long generation)
    {
        var start = DateTime.UtcNow;
        while (true)
        {
            if (SessionEnded(generation)) return (null, "server stopped during the water edit");
            var r = World.Sample(box);
            if (r.Units is not null || !Retry(r.Reason)) return r;
            if (DateTime.UtcNow - start >= timeout) return (null, "that water isn't loaded or its read budget is spent (timed out)");
            await World.NextTick();
        }
    }
    private static bool SessionEnded(long generation) => generation != Lifecycle.ServerSession
        || Lifecycle.Phase is ServerPhase.Stopping or ServerPhase.Idle || ModContext.CurrentMod?.Unloading == true;
    private static bool Retry(string why) => why is "BudgetExceeded" or "FrameBudget" or "WorldNotReady";
    private static async Task<(WaterStatus Status, int Units, string Refusal)> Write(Func<(WaterStatus Status, int Units)> write, WaterOptions options, CellBox box, long generation)
    {
        var start = DateTime.UtcNow;
        while (true)
        {
            if (SessionEnded(generation)) return (WaterStatus.Off, 0, "server stopped or the mod unloaded during the water edit");
            options.Transaction?.Validate(options.BuildOptions);
            var refusal = World.Check(box, options);
            if (refusal.Length > 0) return (WaterStatus.Fault, 0, refusal);
            var r = write();
            if (r.Status != WaterStatus.ChunkNotLoaded || r.Units != 0 || DateTime.UtcNow - start >= options.LoadTimeout) return (r.Status, r.Units, "");
            await World.NextTick();
        }
    }
    internal static string Reason(WaterStatus status) => status switch
    {
        WaterStatus.Ok => "",
        WaterStatus.Off => "water is off on this server",
        WaterStatus.WrongThread => "not on the server's water thread",
        WaterStatus.OutsideArea => "outside the water area",
        WaterStatus.ChunkNotLoaded => "that water isn't loaded yet (timed out)",
        WaterStatus.OutOfMemory => "the game ran out of room for water",
        WaterStatus.BadArguments => "the game refused the water position, amount or radius",
        _ => "the game's water operation faulted",
    };
}
