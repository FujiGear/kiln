// SPDX-License-Identifier: MIT
using System.Numerics;
using Xunit;

namespace Kiln.Rules.Tests;

/// <summary>Rule zones (Kiln Shaper K8) without a game: which zone decides where (the smallest, ties to the newest), who is
/// exempt (the host always), what each rule asks of kiln.gameplay, rules that wait for their hooks, the respawn
/// destination, the book kept with the world, and the row's exact inputs.</summary>
public class RuleZoneTests
{
    internal sealed class Game : IRuleZoneGame
    {
        public readonly Dictionary<string, Capability> Rows = new(StringComparer.Ordinal);
        public readonly HashSet<string> Loaded = new(StringComparer.Ordinal) { "mod-a", "mod-b" };
        public List<PlayerBase>? BaseList = new();
        public readonly List<RulePlayer> Online = new();
        public Func<RulePlayer, RuleExemptions, bool> ExemptBy = (_, _) => false;
        public RuleZoneBook? World = new();
        public bool Ready = true, BuildPending, TerraformPending;
        public readonly SortedDictionary<uint, ProtectionZone> Native = new();
        public readonly Dictionary<EntityId, string?> Gliders = new();
        public readonly List<KilnEvent> Posted = new();
        public int GliderCalls, BasesCalls;
        private uint _next = 1;

        public Capability Row(string name) =>
            Rows.TryGetValue(name, out var c) ? c : new Capability(name, CapabilityState.Available, CapabilityReason.None, "", "test");

        public void Set(string name, CapabilityState state, string text = "off in this test") =>
            Rows[name] = new Capability(name, state, state == CapabilityState.Pending ? CapabilityReason.Session : CapabilityReason.SymbolMissing, text, "test");

        public bool ModLoaded(string owner) => Loaded.Contains(owner);
        public IReadOnlyList<PlayerBase>? Bases()
        {
            BasesCalls++;
            return BaseList;
        }
        public IReadOnlyList<RulePlayer> Players() => Online;
        public bool Exempt(RulePlayer player, RuleExemptions exempt) => ExemptBy(player, exempt);

        public RuleZoneBook? Book(bool create)
        {
            if (!Ready) return null;
            if (World is null && create) World = new RuleZoneBook();
            return World;
        }

        public uint Protect(ProtectionZone zone)
        {
            Refuse(zone.Deny);
            var id = _next++;
            Native[id] = zone;
            return id;
        }

        public void Update(uint id, ProtectionZone zone)
        {
            Refuse(zone.Deny);
            Assert.True(Native.ContainsKey(id));
            Native[id] = zone;
        }

        private void Refuse(GameplayActions deny)
        {
            if (BuildPending && (deny & (GameplayActions.Build | GameplayActions.Break)) != 0)
                throw new KilnUnavailableException("gameplay.build_hooks", "build protection is waiting for checked installation at a safe Pre");
            if (TerraformPending && (deny & GameplayActions.Terraform) != 0)
                throw new KilnUnavailableException("gameplay.terraform_hooks", "terraform hooks pending");
        }

        public void Unprotect(uint id) => Assert.True(Native.Remove(id));

        public void NoGlider(EntityId player, string? zone)
        {
            GliderCalls++;
            if (zone is null) Gliders.Remove(player);
            else Gliders[player] = zone;
        }

        public void Post(KilnEvent ev) => Posted.Add(ev);
        public void Log(LogLevel level, string text) { }

        /// <summary>kiln.gameplay's decision at a position for a player (zone_check with SMALLEST_WINS: the smallest ranked
        /// zone that holds it, ties to the higher id; refused when it denies the action and the player is not allowed).</summary>
        public uint Check(ulong steam, WorldPosition p, GameplayActions action)
        {
            uint best = 0;
            ProtectionZone? b = null;
            double bv = 0;
            foreach (var (id, z) in Native)
            {
                Assert.Equal(ZoneOverlap.SmallestWins, z.Overlap);
                if (!z.Contains(p)) continue;
                var v = RuleZoneMath.Volume(z.Shape, z.Radius, z.Min, z.Max);
                if (b is null || v < bv || (v == bv && id > best)) (best, b, bv) = (id, z, v);
            }
            return b is not null && (b.Deny & action) != 0 && !b.AllowedSteamIds.Contains(steam) ? best : 0;
        }
    }

    private static readonly EntityId Host = new(1), Ann = new(2), Bo = new(3);
    private const ulong HostSteam = 76561198000000001, AnnSteam = 76561198000000002, BoSteam = 76561198000000003;

    private static RuleZone Box(double x0, double y0, double z0, double x1, double y1, double z1, ZoneRules rules) =>
        new() { Shape = ZoneShape.Box, Min = new(x0, y0, z0), Max = new(x1, y1, z1), Rules = rules };

    private static (RuleZoneCore Core, Game Game) Make()
    {
        var g = new Game();
        return (new RuleZoneCore(g), g);
    }

    private static void Online(Game g, params (EntityId E, ulong S, WorldPosition? At, bool Host)[] players)
    {
        g.Online.Clear();
        foreach (var p in players) g.Online.Add(new RulePlayer(p.E, p.S, p.At, p.Host));
    }

    // ---- which zone decides ----

    [Fact]
    public void TheSmallestZoneDecidesAndLiftsTheBiggerOnesRules()
    {
        var (c, g) = Make();
        Assert.True(c.Set("mod-a", "town", Box(0, 0, 0, 100, 100, 100, ZoneRules.NoBuilding | ZoneRules.NoGlider)).Ok);
        Assert.True(c.Set("mod-b", "market", Box(40, 40, 40, 60, 60, 60, ZoneRules.None)).Ok);  // no rule: it lifts the town's
        var inTown = new WorldPosition(10, 10, 10);
        var inMarket = new WorldPosition(50, 50, 50);
        Assert.Equal("town", c.At(inTown)!.Key);
        Assert.Equal("market", c.At(inMarket)!.Key);
        Assert.Null(c.At(new WorldPosition(200, 0, 0)));
        Assert.Equal(ZoneRules.NoBuilding | ZoneRules.NoGlider, c.RulesFor(Ann, inTown));
        Assert.Equal(ZoneRules.None, c.RulesFor(Ann, inMarket));
        // kiln.gameplay decides the same: both are SmallestWins zones and the market denies nothing
        Assert.NotEqual(0u, g.Check(AnnSteam, inTown, GameplayActions.Build));
        Assert.Equal(0u, g.Check(AnnSteam, inMarket, GameplayActions.Build));
        Assert.All(g.Native.Values, z => Assert.False(z.AllowAdmins));
    }

    [Fact]
    public void OfTwoZonesTheSameSizeTheNewestDecides()
    {
        var (c, g) = Make();
        c.Set("mod-a", "old", Box(0, 0, 0, 10, 10, 10, ZoneRules.NoBuilding));
        c.Set("mod-b", "new", Box(0, 0, 0, 10, 10, 10, ZoneRules.NoTerraforming));
        var p = new WorldPosition(5, 5, 5);
        Assert.Equal("new", c.At(p)!.Key);
        Assert.Equal(ZoneRules.NoTerraforming, c.RulesFor(Ann, p));
        Assert.Equal(0u, g.Check(AnnSteam, p, GameplayActions.Build));
        Assert.NotEqual(0u, g.Check(AnnSteam, p, GameplayActions.Terraform));
        // set again, a zone keeps its place in the order: "old" stays older
        c.Set("mod-a", "old", Box(0, 0, 0, 10, 10, 10, ZoneRules.NoGlider));
        Assert.Equal("new", c.At(p)!.Key);
        Assert.True(c.Get("mod-a", "old")!.Order < c.Get("mod-b", "new")!.Order);
    }

    [Fact]
    public void ShapesCompareByVolume()
    {
        var (c, _) = Make();
        c.Set("mod-a", "box", Box(-10, -10, -10, 10, 10, 10, ZoneRules.NoBuilding));                     // 8000 m^3
        c.Set("mod-a", "ball", new RuleZone { Shape = ZoneShape.Sphere, Center = default, Radius = 5, Rules = ZoneRules.NoGlider });  // 523.6
        c.Set("mod-a", "tower", new RuleZone
        {
            Shape = ZoneShape.Cylinder, Center = default, Radius = 3, Min = new(0, -1, 0), Max = new(0, 1, 0), Rules = ZoneRules.NoTerraforming,
        });  // 56.5
        Assert.Equal("tower", c.At(new WorldPosition(0, 0, 0))!.Key);
        Assert.Equal("ball", c.At(new WorldPosition(0, 4, 0))!.Key);
        Assert.Equal("box", c.At(new WorldPosition(9, 9, 9))!.Key);
        Assert.Equal(4.0 / 3.0 * Math.PI * 125, c.Get("mod-a", "ball")!.Volume);
        Assert.True(RuleZoneMath.Contains(ZoneShape.Sphere, default, 5, default, default, new WorldPosition(3, 4, 0)));  // the edge counts
        Assert.True(RuleZoneMath.Before(1, 1, 2, 9));
        Assert.True(RuleZoneMath.Before(2, 9, 2, 1));
        Assert.False(RuleZoneMath.Before(2, 1, 2, 9));
    }

    [Fact]
    public void AZoneAddedAnewIsFollowedByTheZonesAfterItSoTheNativeOrderFollowsTheZones()
    {
        var (c, g) = Make();
        c.Set("mod-a", "first", Box(0, 0, 0, 10, 10, 10, ZoneRules.NoBuilding));
        c.Set("mod-b", "second", Box(0, 0, 0, 10, 10, 10, ZoneRules.NoTerraforming));
        var p = new WorldPosition(5, 5, 5);
        g.Loaded.Remove("mod-a");
        c.Reconcile(g.Online, bases: false);
        Assert.False(c.Get("mod-a", "first")!.Active);
        Assert.Contains("mod-a is not loaded", c.Get("mod-a", "first")!.Reason);
        Assert.Single(g.Native);
        g.Loaded.Add("mod-a");
        c.Reconcile(g.Online, bases: false);
        // "first" is back with a new id; "second" was added again after it, so the newer zone still wins the tie natively
        Assert.Equal(2, g.Native.Count);
        Assert.Equal(0u, g.Check(AnnSteam, p, GameplayActions.Build));
        Assert.NotEqual(0u, g.Check(AnnSteam, p, GameplayActions.Terraform));
        Assert.Equal("second", c.At(p)!.Key);
    }

    // ---- what each rule asks of kiln.gameplay ----

    [Fact]
    public void EachRuleDeniesItsActions()
    {
        Assert.Equal(GameplayActions.Build | GameplayActions.Break, RuleZoneParts.Deny(ZoneRules.NoBuilding));
        Assert.Equal(GameplayActions.Terraform, RuleZoneParts.Deny(ZoneRules.NoTerraforming));
        Assert.Equal(GameplayActions.Loot | GameplayActions.Transfer | GameplayActions.Craft | GameplayActions.Altar | GameplayActions.Break,
            RuleZoneParts.Deny(ZoneRules.VisitorsOnly));
        Assert.Equal(GameplayActions.None, RuleZoneParts.Deny(ZoneRules.NoGlider | ZoneRules.NoRespawn));  // Kiln.Rules' own
        Assert.Equal(0u, (uint)(RuleZoneParts.Deny(ZoneRules.VisitorsOnly) & GameplayActions.Interact));  // visitors may interact
        Assert.Equal(ZoneRules.NoBuilding, RuleZoneParts.RuleOf(ZoneRules.NoBuilding | ZoneRules.VisitorsOnly, GameplayActions.Break));
        Assert.Equal(ZoneRules.VisitorsOnly, RuleZoneParts.RuleOf(ZoneRules.VisitorsOnly, GameplayActions.Break));
        Assert.Equal(ZoneRules.VisitorsOnly, RuleZoneParts.RuleOf(ZoneRules.VisitorsOnly, GameplayActions.Transfer));
    }

    [Fact]
    public void VisitorKindsLimitTheZonesInteractionKinds()
    {
        var (c, g) = Make();
        c.Set("mod-a", "shop", Box(0, 0, 0, 10, 10, 10, ZoneRules.VisitorsOnly) with { VisitorKinds = InteractionKinds.Container });
        Assert.Equal(InteractionKinds.Container, g.Native.Values.Single().Kinds);
        c.Set("mod-a", "shop", Box(0, 0, 0, 10, 10, 10, ZoneRules.NoBuilding) with { VisitorKinds = InteractionKinds.Container });
        Assert.Equal(InteractionKinds.All, g.Native.Values.Single().Kinds);  // only "visitors only" uses it
        g.Set("gameplay.kinds", CapabilityState.Unavailable);
        var r = c.Set("mod-a", "shop2", Box(0, 0, 0, 10, 10, 10, ZoneRules.VisitorsOnly) with { VisitorKinds = InteractionKinds.Container });
        Assert.Equal(RuleZoneStatus.RuleUnavailable, r.Status);
        Assert.Contains("gameplay.kinds", r.Reason);
    }

    [Fact]
    public void ARuleWaitingForItsHooksHoldsOnceTheyAreIn()
    {
        var (c, g) = Make();
        g.BuildPending = true;
        var r = c.Set("mod-a", "spawn", Box(0, 0, 0, 10, 10, 10, ZoneRules.NoBuilding | ZoneRules.NoTerraforming | ZoneRules.VisitorsOnly));
        Assert.True(r.Ok);
        var native = g.Native.Values.Single();
        Assert.Equal(GameplayActions.Terraform | GameplayActions.Loot | GameplayActions.Transfer | GameplayActions.Craft | GameplayActions.Altar,
            native.Deny);  // build and dismantle wait
        var info = c.Get("mod-a", "spawn")!;
        Assert.Equal(ZoneRules.NoTerraforming, info.Enforced);
        Assert.Contains("no building waits for gameplay.build_hooks (build protection is waiting", info.Reason);
        Assert.Contains("visitors only waits", info.Reason);
        g.BuildPending = false;
        c.Reconcile(g.Online, bases: false);
        Assert.Equal(RuleZoneParts.Deny(ZoneRules.NoBuilding | ZoneRules.NoTerraforming | ZoneRules.VisitorsOnly), g.Native.Values.Single().Deny);
        info = c.Get("mod-a", "spawn")!;
        Assert.Equal(ZoneRules.NoBuilding | ZoneRules.NoTerraforming | ZoneRules.VisitorsOnly, info.Enforced);
        Assert.Equal("", info.Reason);
        // a zone whose only rule waits still decides its area (it denies nothing meanwhile)
        g.TerraformPending = true;
        Assert.True(c.Set("mod-a", "garden", Box(2, 2, 2, 4, 4, 4, ZoneRules.NoTerraforming)).Ok);
        var garden = g.Native[g.Native.Keys.Max()];
        Assert.Equal(GameplayActions.None, garden.Deny);
        Assert.Equal("garden", c.At(new WorldPosition(3, 3, 3))!.Key);
        Assert.Equal(0u, g.Check(AnnSteam, new WorldPosition(3, 3, 3), GameplayActions.Build));  // it lifts "spawn" inside it
        Assert.Contains("no terraforming waits for gameplay.terraform_hooks (terraform hooks pending)", c.Get("mod-a", "garden")!.Reason);
        // both hooks wait: each rule names its own
        g.BuildPending = true;
        Assert.True(c.Set("mod-a", "yard", Box(20, 20, 20, 30, 30, 30, ZoneRules.NoBuilding | ZoneRules.NoTerraforming)).Ok);
        var yard = c.Get("mod-a", "yard")!;
        Assert.Equal(ZoneRules.None, yard.Enforced);
        Assert.Contains("no building waits for gameplay.build_hooks (", yard.Reason);
        Assert.Contains("no terraforming waits for gameplay.terraform_hooks (", yard.Reason);
    }

    [Fact]
    public void ARuleWhoseRowIsOffIsRefusedAndNothingChanges()
    {
        var (c, g) = Make();
        g.Set("rules.no_glider", CapabilityState.Unavailable, "symbol rules/GliderAllowed: not found");
        var r = c.Set("mod-a", "sky", Box(0, 0, 0, 10, 10, 10, ZoneRules.NoGlider | ZoneRules.NoBuilding));
        Assert.Equal(RuleZoneStatus.RuleUnavailable, r.Status);
        Assert.Equal("no glider needs rules.no_glider (symbol rules/GliderAllowed: not found)", r.Reason);
        Assert.Empty(c.All());
        Assert.Empty(g.Native);
        Assert.Equal(RuleZoneParts.Known & ~ZoneRules.NoGlider, RuleZoneParts.Available(g.Row));
        g.Set("rules.no_glider", CapabilityState.Pending);  // pending is not off: set, it holds once on
        Assert.True(c.Set("mod-a", "sky", Box(0, 0, 0, 10, 10, 10, ZoneRules.NoGlider)).Ok);
        Assert.Equal(ZoneRules.None, c.Get("mod-a", "sky")!.Enforced);
        Assert.Contains("no glider waits for rules.no_glider", c.Get("mod-a", "sky")!.Reason);
    }

    [Fact]
    public void BadValuesAreArgumentErrors()
    {
        var (c, _) = Make();
        Assert.Throws<ArgumentException>(() => c.Set("mod-a", "", Box(0, 0, 0, 1, 1, 1, ZoneRules.None)));
        Assert.Throws<ArgumentException>(() => c.Set("mod-a", new string('k', 101), Box(0, 0, 0, 1, 1, 1, ZoneRules.None)));
        Assert.Throws<ArgumentException>(() => c.Set("mod-a", "flat", Box(0, 0, 0, 1, 0, 1, ZoneRules.None)));
        Assert.Throws<ArgumentException>(() => c.Set("mod-a", "x", Box(0, 0, 0, 1, 1, 1, (ZoneRules)0x40)));
        Assert.Throws<ArgumentException>(() => c.Set("mod-a", "x", new RuleZone { Shape = ZoneShape.Sphere, Radius = 0 }));
        Assert.Throws<ArgumentException>(() => c.Set("mod-a", "x", new RuleZone { Shape = ZoneShape.Cylinder, Radius = 2, Min = new(0, 5, 0), Max = new(0, 5, 0) }));
        Assert.Throws<ArgumentException>(() => c.Set("mod-a", "x", Box(0, 0, 0, 1, 1, 1, ZoneRules.None) with { Exempt = new RuleExemptions { Groups = [""] } }));
        Assert.Throws<ArgumentException>(() => c.Set("mod-a", "x", Box(0, 0, 0, 1, 1, 1, ZoneRules.None) with { RespawnFallback = new WorldPosition(double.NaN, 0, 0) }));
        // corners in any order are kept ordered
        Assert.True(c.Set("mod-a", "x", Box(5, 5, 5, 0, 0, 0, ZoneRules.None)).Ok);
        Assert.Equal(new WorldPosition(0, 0, 0), c.Get("mod-a", "x")!.Zone.Min);
        Assert.Equal(RuleZoneStatus.NotFound, c.Remove("mod-b", "x").Status);  // keys are the mod's own
        Assert.True(c.Remove("mod-a", "x").Ok);
    }

    [Fact]
    public void TheWorldHoldsAtMostSoManyZones()
    {
        var (c, _) = Make();
        for (var i = 0; i < RuleZoneCore.MaxZones; i++) Assert.True(c.Set("mod-a", $"z{i}", Box(i, 0, 0, i + 1, 1, 1, ZoneRules.None)).Ok);
        Assert.Equal(RuleZoneStatus.TooMany, c.Set("mod-a", "one-more", Box(0, 0, 0, 1, 1, 1, ZoneRules.None)).Status);
        Assert.True(c.Set("mod-a", "z0", Box(0, 0, 0, 2, 2, 2, ZoneRules.None)).Ok);  // replacing is fine
    }

    // ---- exemptions ----

    [Fact]
    public void TheHostIsAlwaysExemptAndGroupsAndSteamIdsExemptToo()
    {
        var (c, g) = Make();
        var p = new WorldPosition(5, 5, 5);
        Online(g, (Host, HostSteam, p, true), (Ann, AnnSteam, p, false), (Bo, BoSteam, p, false));
        g.ExemptBy = (pl, x) => pl.Entity == Bo && x.Groups.Contains("builders");
        c.Set("mod-a", "hub", Box(0, 0, 0, 10, 10, 10, ZoneRules.NoBuilding | ZoneRules.NoGlider) with
        {
            Exempt = new RuleExemptions { Groups = ["builders"] },
        });
        Assert.Equal(ZoneRules.None, c.RulesFor(Host, p));
        Assert.Equal(ZoneRules.NoBuilding | ZoneRules.NoGlider, c.RulesFor(Ann, p));
        Assert.Equal(ZoneRules.None, c.RulesFor(Bo, p));
        // kiln.gameplay's zone allows the host and Bo by their SteamIDs, nobody by the game's admin bit
        var native = g.Native.Values.Single();
        Assert.Equal(new[] { HostSteam, BoSteam }, native.AllowedSteamIds.ToArray());
        Assert.Equal(0u, g.Check(HostSteam, p, GameplayActions.Build));
        Assert.NotEqual(0u, g.Check(AnnSteam, p, GameplayActions.Build));
        // the glider: only Ann's is shut
        Assert.Equal(new Dictionary<EntityId, string?> { [Ann] = "hub" }, g.Gliders);
        // a listed SteamID is exempt offline too: kiln.gameplay's list carries it
        c.Set("mod-a", "hub", Box(0, 0, 0, 10, 10, 10, ZoneRules.NoBuilding) with { Exempt = new RuleExemptions { SteamIds = [AnnSteam, 99] } });
        Assert.Equal(new ulong[] { 99, HostSteam, AnnSteam }, g.Native.Values.Single().AllowedSteamIds.ToArray());
        Assert.Equal(ZoneRules.None, c.RulesFor(Ann, p));
    }

    [Fact]
    public void TheGliderFollowsThePlayerInAndOutAndEveryChangeIsAnEvent()
    {
        var (c, g) = Make();
        c.Set("mod-a", "canyon", Box(0, 0, 0, 10, 10, 10, ZoneRules.NoGlider) with { Name = "Canyon" });
        Online(g, (Ann, AnnSteam, new WorldPosition(50, 0, 0), false));
        c.Step(g.Online);
        Assert.Empty(g.Gliders);
        Online(g, (Ann, AnnSteam, new WorldPosition(5, 5, 5), false));
        c.Step(g.Online);
        Assert.Equal("Canyon", g.Gliders[Ann]);
        var entered = Assert.IsType<PlayerRuleZoneChangedEvent>(g.Posted.Last());
        Assert.Null(entered.From);
        Assert.Equal("canyon", entered.To!.Key);
        Assert.Equal("Canyon", entered.To.DisplayName);
        Assert.Equal(ZoneRules.NoGlider, entered.Rules);
        var calls = g.GliderCalls;
        var posted = g.Posted.Count;
        c.Step(g.Online);  // nothing changed: nothing said
        Assert.Equal(calls, g.GliderCalls);
        Assert.Equal(posted, g.Posted.Count);
        Online(g, (Ann, AnnSteam, new WorldPosition(50, 0, 0), false));
        c.Step(g.Online);
        Assert.Empty(g.Gliders);
        var left = Assert.IsType<PlayerRuleZoneChangedEvent>(g.Posted.Last());
        Assert.Equal("canyon", left.From!.Key);
        Assert.Null(left.To);
        // a player who leaves the server inside gets their glider back (the rule set goes)
        Online(g, (Ann, AnnSteam, new WorldPosition(5, 5, 5), false));
        c.Step(g.Online);
        Online(g);
        c.Step(g.Online);
        Assert.Empty(g.Gliders);
    }

    // ---- respawns ----

    [Fact]
    public void ARefusedRespawnGoesToTheLastAllowedPointElseTheFallback()
    {
        var (c, g) = Make();
        var ann = new RulePlayer(Ann, AnnSteam, null, false);
        var arena = new WorldPosition(5, 5, 5);
        var home = new WorldPosition(500, 0, 500);
        var gate = new WorldPosition(-100, 0, 0);
        c.Set("mod-a", "arena", Box(0, 0, 0, 10, 10, 10, ZoneRules.NoRespawn) with { RespawnFallback = gate });
        Assert.Null(c.Respawn(ann, home));  // outside: no zone refuses it
        // no allowed point known yet: the fallback
        var r = c.Respawn(ann, arena);
        Assert.Equal("arena", r!.Value.Zone.Key);
        Assert.Equal(gate, r.Value.To);
        // she respawned at home once: that is her last allowed point now
        c.Respawned(ann, home);
        Assert.Equal(home, c.Respawn(ann, arena)!.Value.To);
        Assert.Null(c.LastAllowedRespawn(Ann));  // not online: their SteamID is not known
        g.Online.Add(new RulePlayer(Ann, AnnSteam, home, false));
        Assert.Equal(home, c.LastAllowedRespawn(Ann));
        // a respawn inside the zone is never an allowed point
        c.Respawned(ann, arena);
        Assert.Equal(home, c.LastAllowedRespawn(Ann));
        // a zone around her home that refuses respawns too: the old point is refused, so the fallback
        c.Set("mod-a", "home", Box(490, -10, 490, 510, 10, 510, ZoneRules.NoRespawn));
        Assert.NotEqual(home, c.Respawn(ann, arena)!.Value.To);
        Assert.Equal(gate, c.Respawn(ann, arena)!.Value.To);
        // without a fallback: nowhere to go, the respawn stands (null)
        c.Set("mod-a", "arena", Box(0, 0, 0, 10, 10, 10, ZoneRules.NoRespawn));
        Assert.Null(c.Respawn(ann, arena)!.Value.To);
        // the host is exempt
        Assert.Null(c.Respawn(new RulePlayer(Host, HostSteam, null, true), arena));
    }

    // ---- refusals ----

    [Fact]
    public void KilnGameplaysRefusalsOfARuleZoneBecomeKilnsEvent()
    {
        var (c, g) = Make();
        c.Set("mod-a", "vault", Box(0, 0, 0, 10, 10, 10, ZoneRules.VisitorsOnly) with { Name = "Vault" });
        var id = g.Native.Keys.Single();
        Assert.True(c.Refused(id, Ann, GameplayActions.Transfer, null));
        var e = Assert.IsType<RuleZoneRefusedEvent>(g.Posted.Last());
        Assert.Equal(Ann, e.Player);
        Assert.Equal(ZoneRules.VisitorsOnly, e.Rule);
        Assert.Equal(GameplayActions.Transfer, e.Action);
        Assert.Equal("Vault", e.Zone.DisplayName);
        Assert.False(c.Refused(id + 100, Ann, GameplayActions.Loot, null));  // another mod's zone: not ours to say
    }

    // ---- the book ----

    [Fact]
    public void ZonesAndRespawnPointsAreKeptWithTheWorld()
    {
        var (c, g) = Make();
        g.World = null;  // a world without a book yet: the first kept zone makes it
        c.Set("mod-a", "town", Box(0, 0, 0, 100, 100, 100, ZoneRules.NoBuilding | ZoneRules.VisitorsOnly) with
        {
            Name = "Town", VisitorKinds = InteractionKinds.Container, RespawnFallback = new WorldPosition(1, 2, 3),
            Exempt = new RuleExemptions { Groups = ["mods"], SteamIds = [7], Permission = "town.build", Admins = true },
        });
        c.Set("mod-b", "fair", new RuleZone { Shape = ZoneShape.Sphere, Center = new(5, 5, 5), Radius = 3, Rules = ZoneRules.NoGlider, Persistent = false });
        c.Respawned(new RulePlayer(Ann, AnnSteam, null, false), new WorldPosition(900, 0, 0));
        var book = g.World!;
        Assert.Single(book.Zones);  // "fair" lives for this session only
        Assert.Equal("town", book.Zones[0].Key);
        Assert.True(book.Next > book.Zones[0].Order);
        Assert.Equal(900, book.Respawns[$"steam/{AnnSteam}"].X);

        // a restart: a new core reads the book
        var g2 = new Game { World = book };
        var c2 = new RuleZoneCore(g2);
        var town = c2.Get("mod-a", "town")!;
        Assert.Equal("Town", town.DisplayName);
        Assert.Equal(ZoneRules.NoBuilding | ZoneRules.VisitorsOnly, town.Zone.Rules);
        Assert.Equal(InteractionKinds.Container, town.Zone.VisitorKinds);
        Assert.Equal(new WorldPosition(1, 2, 3), town.Zone.RespawnFallback);
        Assert.Equal(new[] { "mods" }, town.Zone.Exempt.Groups.ToArray());
        Assert.Equal(new[] { 7ul }, town.Zone.Exempt.SteamIds.ToArray());
        Assert.Equal("town.build", town.Zone.Exempt.Permission);
        Assert.True(town.Zone.Exempt.Admins);
        Assert.Equal(new WorldPosition(100, 100, 100), town.Max);
        Assert.Null(c2.Get("mod-b", "fair"));
        c2.Reconcile(g2.Online, bases: false);
        Assert.Single(g2.Native);
        g2.Online.Add(new RulePlayer(Ann, AnnSteam, null, false));
        Assert.Equal(new WorldPosition(900, 0, 0), c2.LastAllowedRespawn(Ann));
        // a new zone after the restart is newer than every kept one
        c2.Set("mod-a", "later", Box(0, 0, 0, 100, 100, 100, ZoneRules.None));
        Assert.Equal("later", c2.At(new WorldPosition(1, 1, 1))!.Key);
    }

    [Fact]
    public void ZonesSetBeforeAHostedWorldLoadsStayAndComeAfterTheKeptOnes()
    {
        var kept = new RuleZoneBook { Next = 5 };
        kept.Zones.Add(new RuleZoneRecord { Owner = "mod-a", Key = "old", Order = 4, Rules = (uint)ZoneRules.NoBuilding, Shape = (int)ZoneShape.Box,
            Min = new RuleZonePoint(), Max = new RuleZonePoint { X = 10, Y = 10, Z = 10 } });
        kept.Zones.Add(new RuleZoneRecord { Owner = "mod-a", Key = "again", Order = 2, Rules = (uint)ZoneRules.NoBuilding, Shape = (int)ZoneShape.Box,
            Min = new RuleZonePoint(), Max = new RuleZonePoint { X = 1, Y = 1, Z = 1 } });
        var g = new Game { Ready = false, World = kept };
        var c = new RuleZoneCore(g);
        // OnLoad of a hosted world: its data is not read yet
        c.Set("mod-b", "fresh", Box(0, 0, 0, 10, 10, 10, ZoneRules.NoTerraforming));
        c.Set("mod-a", "again", Box(0, 0, 0, 2, 2, 2, ZoneRules.NoGlider));  // set again before the load: this one stands
        Assert.Equal(2, c.All().Count);
        g.Ready = true;
        c.Sync();
        var all = c.All();
        Assert.Equal(new[] { "old", "fresh", "again" }, all.Select(z => z.Key).ToArray());
        Assert.Equal(ZoneRules.NoGlider, c.Get("mod-a", "again")!.Zone.Rules);
        Assert.True(all[1].Order > 4);
        Assert.Equal("fresh", c.At(new WorldPosition(5, 5, 5))!.Key);  // the same size as "old": newer
        Assert.Equal(3, kept.Zones.Count);  // written back
    }

    [Fact]
    public void AnAltarZoneFollowsItsBaseAndFindsItAgainAfterARestart()
    {
        var (c, g) = Make();
        var altar = new EntityId(700);
        g.BaseList!.Add(new PlayerBase(altar, new WorldPosition(100, 50, 100), new Vector3(20, 20, 20), false));
        Assert.Equal(RuleZoneStatus.NoAltar, c.Set("mod-a", "base", new RuleZone { Altar = new EntityId(9), Rules = ZoneRules.NoBuilding }).Status);
        Assert.True(c.Set("mod-a", "base", new RuleZone { Altar = altar, Rules = ZoneRules.NoBuilding }).Ok);
        var z = c.Get("mod-a", "base")!;
        Assert.Equal(new WorldPosition(80, 30, 80), z.Min);
        Assert.Equal(ZoneShape.Box, g.Native.Values.Single().Shape);
        // the base grows: the zone follows
        g.BaseList[0] = new PlayerBase(altar, new WorldPosition(100, 50, 100), new Vector3(40, 40, 40), false);
        c.Reconcile(g.Online, bases: true);
        Assert.Equal(new WorldPosition(60, 10, 60), c.Get("mod-a", "base")!.Min);
        Assert.Equal(new WorldPosition(140, 90, 140), g.Native.Values.Single().Max);
        // the altar is gone: the zone waits
        g.BaseList.Clear();
        c.Reconcile(g.Online, bases: true);
        Assert.False(c.Get("mod-a", "base")!.Active);
        Assert.Empty(g.Native);
        // a restart: the altar has another entity id; the zone finds its base by the centre it was set on
        var g2 = new Game { World = g.World };
        g2.BaseList!.Add(new PlayerBase(new EntityId(812), new WorldPosition(100.4, 50, 100), new Vector3(40, 40, 40), false));
        g2.BaseList.Add(new PlayerBase(new EntityId(813), new WorldPosition(300, 50, 100), new Vector3(10, 10, 10), false));
        var c2 = new RuleZoneCore(g2);
        c2.Reconcile(g2.Online, bases: true);
        var back = c2.Get("mod-a", "base")!;
        Assert.True(back.Active);
        Assert.Equal(new EntityId(812), back.Zone.Altar);
    }

    [Fact]
    public void TheBasesAreReadOnlyForAltarZones()
    {
        // every world where kiln.saves runs takes the zones up: with no altar zone, kiln.build is never asked
        var (c, g) = Make();
        c.Reconcile(g.Online, bases: true);
        Assert.True(c.Set("mod-a", "box", Box(0, 0, 0, 10, 10, 10, ZoneRules.NoBuilding)).Ok);
        c.Reconcile(g.Online, bases: true);
        Assert.Equal(0, g.BasesCalls);
        var altar = new EntityId(700);
        g.BaseList!.Add(new PlayerBase(altar, new WorldPosition(100, 50, 100), new Vector3(20, 20, 20), false));
        Assert.True(c.Set("mod-a", "base", new RuleZone { Altar = altar, Rules = ZoneRules.NoBuilding }).Ok);
        var before = g.BasesCalls;
        c.Reconcile(g.Online, bases: true);
        Assert.Equal(before + 1, g.BasesCalls);
    }

    // ---- the row: its exact inputs (S5) ----

    [Fact]
    public void TheRowRestsOnExactlyItsInputs()
    {
        Assert.Equal(new[] { "kiln.gameplay", "gameplay.zone_overlap", "kiln.players", "kiln.saves" }, RuleZoneRows.Inputs);
        Assert.Equal(new[] { "gameplay.build_hooks" }, RuleZoneParts.Inputs(ZoneRules.NoBuilding));
        Assert.Equal(new[] { "gameplay.terraform_hooks" }, RuleZoneParts.Inputs(ZoneRules.NoTerraforming));
        Assert.Equal(new[] { "kiln.rules", "rules.no_glider" }, RuleZoneParts.Inputs(ZoneRules.NoGlider));
        Assert.Equal(new[] { "kiln.combat", "kiln.world" }, RuleZoneParts.Inputs(ZoneRules.NoRespawn));
        Assert.Equal(new[] { "gameplay.intercept", "gameplay.transfer", "gameplay.altar_actions", "gameplay.build_hooks" },
            RuleZoneParts.Inputs(ZoneRules.VisitorsOnly));
        var rows = new Dictionary<string, Capability>();
        Capability Row(string n) => rows.TryGetValue(n, out var c) ? c : new Capability(n, CapabilityState.Available, CapabilityReason.None, "", "test");
        Assert.Equal(CapabilityState.Available, RuleZoneRows.Base(RuleZoneSide.Server, Row).State);
        Assert.Equal(CapabilityReason.WrongSide, RuleZoneRows.Base(RuleZoneSide.Joined, Row).Reason);
        Assert.Equal(CapabilityState.Pending, RuleZoneRows.Base(RuleZoneSide.NoWorld, Row).State);
        // every input lowers it; nothing else does
        foreach (var input in RuleZoneRows.Inputs)
        {
            rows.Clear();
            rows[input] = new Capability(input, CapabilityState.Unavailable, CapabilityReason.ServiceMissing, "gone", "test");
            var off = RuleZoneRows.Base(RuleZoneSide.Server, Row);
            Assert.Equal(CapabilityState.Unavailable, off.State);
            Assert.Equal($"needs {input} (gone)", off.Text);
        }
        rows.Clear();
        foreach (var other in new[] { "kiln.build", "rules.no_glider", "gameplay.build_hooks", "kiln.combat", "gameplay.objects" })
            rows[other] = new Capability(other, CapabilityState.Unavailable, CapabilityReason.ServiceMissing, "gone", "test");
        Assert.Equal(CapabilityState.Available, RuleZoneRows.Base(RuleZoneSide.Server, Row).State);
        rows["gameplay.zone_overlap"] = new Capability("gameplay.zone_overlap", CapabilityState.Pending, CapabilityReason.Session, "later", "test");
        Assert.Equal(CapabilityState.Pending, RuleZoneRows.Base(RuleZoneSide.Server, Row).State);
    }
}
