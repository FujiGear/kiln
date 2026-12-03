// SPDX-License-Identifier: MIT
using Xunit;

namespace Kiln.Rules.Tests;

/// <summary>Altar classes (Kiln Shaper K9) without a game: the teleport gate (the host and exempt players pass, a dead
/// player's respawn stands), the class kept with the altar, the parts no build supports refused with their reasons, and
/// the rows' exact inputs.</summary>
public class AltarClassTests
{
    private sealed class Game : IAltarClassGame
    {
        public readonly Dictionary<string, Capability> Rows = new(StringComparer.Ordinal);
        public readonly HashSet<string> Loaded = new(StringComparer.Ordinal) { "mod-a" };
        public readonly HashSet<EntityId> Altars = new();
        public bool BasesReadable = true, Keeps = true;
        public readonly Dictionary<EntityId, string> Kept = new();
        public Func<RulePlayer, RuleExemptions, bool> ExemptBy = (_, _) => false;

        public Capability Row(string name) =>
            Rows.TryGetValue(name, out var c) ? c : new Capability(name, CapabilityState.Available, CapabilityReason.None, "", "test");
        public bool ModLoaded(string owner) => Loaded.Contains(owner);
        public bool? IsAltar(EntityId entity) => BasesReadable ? Altars.Contains(entity) : null;

        public bool Keep(EntityId altar, string? json)
        {
            if (json is null) Kept.Remove(altar);
            else Kept[altar] = json;
            return Keeps;
        }

        public bool Exempt(RulePlayer player, RuleExemptions exempt) => ExemptBy(player, exempt);
    }

    private static readonly EntityId Altar = new(600), Other = new(601);
    private static readonly RulePlayer Host = new(new EntityId(1), 11, null, true), Ann = new(new EntityId(2), 22, null, false),
        Bo = new(new EntityId(3), 33, null, false);

    private static (AltarClassCore Core, Game Game) Make()
    {
        var g = new Game();
        g.Altars.Add(Altar);
        // what the runtime reports: the classes on, the parts off with their reasons
        var classes = AltarClassRows.Base(RuleZoneSide.Server, g.Row);
        Report(g, AltarClasses.UncountedCapability, AltarClassRows.Uncounted(classes));
        Report(g, AltarClasses.HiddenCapability, AltarClassRows.Hidden(classes));
        return (new AltarClassCore(g), g);
    }

    private static void Report(Game g, string name, RuleZoneRow row) => g.Rows[name] = new Capability(name, row.State, row.Reason, row.Text, "test");

    [Fact]
    public void AGatedAltarRefusesTheTeleportOfPlayersWhoAreNotExempt()
    {
        var (c, g) = Make();
        g.ExemptBy = (p, x) => p.Entity == Bo.Entity && x.Groups.Contains("staff");
        var r = c.Set("mod-a", Altar, new AltarClass { Name = "Event hub", NoTeleport = true, Exempt = new RuleExemptions { Groups = ["staff"], SteamIds = [44] } });
        Assert.True(r.Ok);
        Assert.True(c.Gates);
        var refused = c.RefusesTeleport(Ann, Altar, dead: false);
        Assert.Equal("Event hub", refused!.DisplayName);
        Assert.Equal("mod-a", refused.Owner);
        Assert.Null(c.RefusesTeleport(Host, Altar, dead: false));                         // the host always passes
        Assert.Null(c.RefusesTeleport(Bo, Altar, dead: false));                           // a staff member
        Assert.Null(c.RefusesTeleport(new RulePlayer(new EntityId(4), 44, null, false), Altar, dead: false));  // a listed SteamID
        Assert.Null(c.RefusesTeleport(Ann, Altar, dead: true));                           // a respawn there stands
        Assert.Null(c.RefusesTeleport(Ann, Other, dead: false));                          // another altar
        g.Loaded.Remove("mod-a");
        Assert.Null(c.RefusesTeleport(Ann, Altar, dead: false));                          // its mod is not loaded
        Assert.False(c.Get(Altar)!.Active);
        // a class without the gate
        g.Loaded.Add("mod-a");
        c.Set("mod-a", Altar, new AltarClass { Name = "Plain" });
        Assert.Null(c.RefusesTeleport(Ann, Altar, dead: false));
        Assert.False(c.Gates);
    }

    [Fact]
    public void TheClassIsKeptWithTheAltarAndFoundAgain()
    {
        var (c, g) = Make();
        c.Set("mod-a", Altar, new AltarClass { Name = "Hub", NoTeleport = true, Exempt = new RuleExemptions { Groups = ["staff"], Permission = "hub.travel", Admins = true } });
        Assert.True(c.Get(Altar)!.Kept);
        var json = g.Kept[Altar];
        // a restart: kiln.saves matches the altar (another entity id now) and hands the value over
        var (c2, _) = Make();
        c2.Loaded(new EntityId(900), json);
        var back = c2.Get(new EntityId(900))!;
        Assert.Equal("mod-a", back.Owner);
        Assert.Equal("Hub", back.Class.Name);
        Assert.True(back.Class.NoTeleport);
        Assert.Equal(new[] { "staff" }, back.Class.Exempt.Groups.ToArray());
        Assert.Equal("hub.travel", back.Class.Exempt.Permission);
        Assert.True(back.Class.Exempt.Admins);
        Assert.True(back.Kept);
        c2.Loaded(new EntityId(901), "{ not json");  // a value that does not read is skipped
        Assert.Null(c2.Get(new EntityId(901)));
        // removed: from the altar's kept data too
        Assert.True(c.Remove(Altar).Ok);
        Assert.False(g.Kept.ContainsKey(Altar));
        Assert.Equal(AltarClassStatus.NotFound, c.Remove(Altar).Status);
        // an altar kiln.saves cannot keep (no saved identity): for this session only
        g.Keeps = false;
        c.Set("mod-a", Altar, new AltarClass());
        Assert.False(c.Get(Altar)!.Kept);
        Assert.Equal($"altar {Altar}", c.Get(Altar)!.DisplayName);
        c.Clear();  // the world's data let go
        Assert.Empty(c.All());
    }

    [Fact]
    public void PartsNoBuildSupportsAreRefusedWithTheirReasonAndNothingChanges()
    {
        var (c, g) = Make();
        var r = c.Set("mod-a", Altar, new AltarClass { Uncounted = true });
        Assert.Equal(AltarClassStatus.PartUnavailable, r.Status);
        Assert.Contains("rules.altar_classes.uncounted", r.Reason);
        Assert.Contains("altar counter", r.Reason);
        r = c.Set("mod-a", Altar, new AltarClass { Hidden = true });
        Assert.Equal(AltarClassStatus.PartUnavailable, r.Status);
        Assert.Contains("replication", r.Reason);
        Assert.Empty(c.All());
        Assert.Empty(g.Kept);
        Assert.Equal(AltarClassStatus.NotAnAltar, c.Set("mod-a", Other, new AltarClass()).Status);
        g.BasesReadable = false;
        Assert.Equal(AltarClassStatus.NotAnAltar, c.Set("mod-a", Altar, new AltarClass()).Status);
        Assert.Throws<ArgumentException>(() => c.Set("mod-a", Altar, new AltarClass { Exempt = new RuleExemptions { Permission = " " } }));
    }

    [Fact]
    public void TheRowsRestOnExactlyTheirInputs()
    {
        Assert.Equal(new[] { "kiln.gameplay", "kiln.build", "kiln.saves" }, AltarClassRows.Inputs);
        var rows = new Dictionary<string, Capability>();
        Capability Row(string n) => rows.TryGetValue(n, out var c) ? c : new Capability(n, CapabilityState.Available, CapabilityReason.None, "", "test");
        var on = AltarClassRows.Base(RuleZoneSide.Server, Row);
        Assert.Equal(CapabilityState.Available, on.State);
        Assert.Equal(CapabilityReason.WrongSide, AltarClassRows.Base(RuleZoneSide.Joined, Row).Reason);
        Assert.Equal(CapabilityState.Pending, AltarClassRows.Base(RuleZoneSide.NoWorld, Row).State);
        // the parts are off on their own reasons while the classes are on
        Assert.Equal(new RuleZoneRow(CapabilityState.Unavailable, CapabilityReason.SymbolMissing, AltarClassRows.UncountedText), AltarClassRows.Uncounted(on));
        Assert.Equal(new RuleZoneRow(CapabilityState.Unavailable, CapabilityReason.ServiceOlder, AltarClassRows.HiddenText), AltarClassRows.Hidden(on));
        foreach (var input in AltarClassRows.Inputs)
        {
            rows.Clear();
            rows[input] = new Capability(input, CapabilityState.Unavailable, CapabilityReason.ServiceMissing, "gone", "test");
            var off = AltarClassRows.Base(RuleZoneSide.Server, Row);
            Assert.Equal($"needs {input} (gone)", off.Text);
            Assert.StartsWith("needs rules.altar_classes: needs " + input, AltarClassRows.Uncounted(off).Text);
        }
        rows.Clear();
        foreach (var other in new[] { "kiln.players", "gameplay.zone_overlap", "kiln.combat", "net.withhold" })
            rows[other] = new Capability(other, CapabilityState.Unavailable, CapabilityReason.ServiceMissing, "gone", "test");
        Assert.Equal(CapabilityState.Available, AltarClassRows.Base(RuleZoneSide.Server, Row).State);
    }
}
