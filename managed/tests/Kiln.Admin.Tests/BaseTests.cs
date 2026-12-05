// SPDX-License-Identifier: MIT
// Protected bases (Ops.Bases.cs): off until an admin turns it on, the zone on the base's box with the private kinds, the
// team's members allowed and kept current, the zone following the base and going with it, founders from placements,
// records kept by altar id across a base id change, and the kept file.
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Admin.Tests;

public sealed class BaseTests : AdminTest
{
    private const ulong Ann = 76561198000000001, Bo = 76561198000000002, Cy = 76561198000000003;
    private static readonly Guid A1 = Guid.Parse("10000000-0000-0000-0000-000000000001"), A2 = Guid.Parse("00000000-0000-0000-0000-000000000002");
    private readonly ZoneFactoryFake _made = new();
    private readonly BaseWorldFake _world = new();
    private readonly TeamStore _teams;
    private readonly BaseStore _store;
    private BaseProtector _guard;
    private long _now = 1_700_000_000_000;

    public BaseTests()
    {
        Ops.ZoneFactory = _made.Make;
        _teams = new TeamStore(Path.Combine(Dir, "teams.json"));
        _store = new BaseStore(Path.Combine(Dir, "bases.json"));
        _guard = new BaseProtector(_world, _store, _teams, () => _now, Log);
        _world.Bases!.Add(BaseWorldFake.Base(A1, 300, new WorldPosition(0, 0, 0), new WorldPosition(40, 30, 40)));
        _world.Names[new BaseId(A1)] = "Hilltop";
    }

    private BaseRecord Set(string json) => _store.Set(J.O(json), J.O(json)["altar"]!.GetValue<string>(), id => _teams.Get(id) is not null);

    [Fact]
    public void More_than_1024_founders_are_remembered()
    {
        var altars = Enumerable.Range(0, 1025).Select(_ => Guid.NewGuid().ToString()).ToArray();
        for (var i = 0; i < altars.Length; i++) _store.SetFounder(altars[i], Ann, i);
        Assert.Equal(Ann, _store.FounderOf(altars[0]));
        Assert.Equal(Ann, _store.FounderOf(altars[^1]));
        var loaded = new BaseStore(Path.Combine(Dir, "bases.json"));
        loaded.Load(Log);
        Assert.Equal(Ann, loaded.FounderOf(altars[0]));
    }

    [Fact]
    public void Protection_is_off_until_an_admin_turns_it_on_then_the_defaults_make_the_usual_kinds_private()
    {
        Assert.True(_guard.Sync());
        Assert.Empty(_made.Made);
        var red = _teams.Set(J.O($$$"""{"name":"Red","members":["{{{Ann}}}","{{{Bo}}}"]}"""));
        Set($$$"""{"altar":"{{{A1}}}","team":"{{{red.Id}}}"}""");
        _guard.Sync();
        Assert.Empty(_made.Made);  // an owner alone protects nothing
        Set($$$"""{"altar":"{{{A1}}}","protect":{"on":true}}""");
        _guard.Sync();
        var z = Assert.Single(_made.Made).Zone;
        Assert.Equal((ZoneShape.Box, new WorldPosition(0, 0, 0), new WorldPosition(40, 30, 40)), (z.Shape, z.Min, z.Max));
        Assert.Equal(GameplayActions.Build | GameplayActions.Break | GameplayActions.Terraform | GameplayActions.Interact |
            GameplayActions.Loot | GameplayActions.Transfer | GameplayActions.Altar | GameplayActions.Craft | GameplayActions.Station, z.Deny);
        Assert.Equal(InteractionKinds.Door | InteractionKinds.Station | InteractionKinds.Altar | InteractionKinds.Container | InteractionKinds.Bed, z.Kinds);
        Assert.Equal([Ann, Bo], z.AllowedSteamIds);
        Assert.True(z.AllowAdmins);
        Assert.Equal("base Hilltop", z.Name);
        Assert.True(Backend.Logged("protected base 'Hilltop': zone on"));
    }

    [Fact]
    public void Each_kind_and_switch_shapes_the_zone()
    {
        Set($$$"""{"altar":"{{{A1}}}","players":["{{{Cy}}}"],"protect":{"on":true,"build":false,"kinds":["door"],"transfer":true,"altar":false,"allowAdmins":false}}""");
        _guard.Sync();
        var z = Assert.Single(_made.Made).Zone;
        Assert.Equal(GameplayActions.Interact | GameplayActions.Loot, z.Deny);  // no container: transfer has nothing to cover
        Assert.Equal(InteractionKinds.Door, z.Kinds);
        Assert.Equal([Cy], z.AllowedSteamIds);
        Assert.False(z.AllowAdmins);
        // chests private: moves and crafts (the base's stock) are refused too
        Set($$$"""{"altar":"{{{A1}}}","protect":{"kinds":["container"]}}""");
        _guard.Sync();
        Assert.Equal(GameplayActions.Interact | GameplayActions.Loot | GameplayActions.Transfer | GameplayActions.Craft, _made.Made[0].Zone.Deny);
        // stations private: crafts and the stations' buttons (select, stop, fill, water; since 0.2.0-dev.32.17)
        Set($$$"""{"altar":"{{{A1}}}","protect":{"kinds":["station"]}}""");
        _guard.Sync();
        Assert.Equal(GameplayActions.Interact | GameplayActions.Loot | GameplayActions.Craft | GameplayActions.Station, _made.Made[0].Zone.Deny);
        // nothing refused: no zone
        Set($$$"""{"altar":"{{{A1}}}","protect":{"kinds":[]}}""");
        _guard.Sync();
        Assert.Empty(_made.Live);
        Assert.Throws<AdminError>(() => Set($$$"""{"altar":"{{{A1}}}","protect":{"kinds":["vault"]}}"""));
        Assert.Throws<AdminError>(() => Set($$$"""{"altar":"{{{A1}}}","team":"t-none"}"""));
        // players named alone take the base from its team; a team named alone takes it from its players
        var crew = _teams.Set(J.O("""{"name":"Crew"}"""));
        Set($$$"""{"altar":"{{{A1}}}","team":"{{{crew.Id}}}"}""");
        var r = Set($$$"""{"altar":"{{{A1}}}","players":["{{{Ann}}}"]}""");
        Assert.Null(r.Team);
        Assert.Equal([Ann], r.Players);
        r = Set($$$"""{"altar":"{{{A1}}}","team":"{{{crew.Id}}}"}""");
        Assert.Equal((crew.Id, 0), (r.Team, r.Players.Length));
        var x = _teams.Set(J.O("""{"name":"X"}""")).Id;
        Assert.Contains("not both", Assert.Throws<AdminError>(() => Set($$$"""{"altar":"{{{A1}}}","team":"{{{x}}}","players":["{{{Ann}}}"]}""")).Message);
    }

    [Fact]
    public void The_team_s_members_now_are_allowed()
    {
        var red = _teams.Set(J.O($$$"""{"name":"Red","members":["{{{Ann}}}"]}"""));
        Set($$$"""{"altar":"{{{A1}}}","team":"{{{red.Id}}}","protect":{"on":true}}""");
        _guard.Sync();
        var fake = Assert.Single(_made.Made);
        _teams.Member(J.O($$$"""{"team":"Red","steamId":"{{{Cy}}}","action":"add"}"""));
        _guard.Sync();
        Assert.Equal([Ann, Cy], fake.Zone.AllowedSteamIds);
        Assert.Equal(1, fake.Updates);
        _guard.Sync();
        Assert.Equal(1, fake.Updates);  // unchanged: no update
        // the team goes: the base has no owner, admins only
        _store.TeamGone(red.Id);
        _teams.Remove(red.Id);
        _guard.Sync();
        Assert.Empty(fake.Zone.AllowedSteamIds);
        Assert.Null(_store.Get(A1.ToString())!.Team);
    }

    [Fact]
    public void The_zone_follows_the_base_keeps_its_record_by_altar_and_goes_with_the_base()
    {
        Set($$$"""{"altar":"{{{A1}}}","protect":{"on":true}}""");
        _guard.Sync();
        var fake = Assert.Single(_made.Made);
        // an overlapping altar placed: a new base id (the smaller GUID), a bigger box, the record still found by A1
        _world.Bases![0] = BaseWorldFake.Base(A1, 300, new WorldPosition(-30, 0, 0), new WorldPosition(40, 30, 40), (A2, 301));
        Assert.NotEqual(new BaseId(A1), _world.Bases[0].Id);
        _guard.Sync();
        Assert.Equal(new WorldPosition(-30, 0, 0), fake.Zone.Min);
        Assert.Same(fake, Assert.Single(_made.Made));
        var listed = Assert.Single(_guard.ToJson())!;
        Assert.Equal(A2.ToString(), listed["id"]!.GetValue<string>());
        Assert.Equal(A1.ToString(), listed["key"]!.GetValue<string>());
        Assert.True(listed["protect"]!["on"]!.GetValue<bool>());
        // the base is gone: its zone too; the record stays, listed as not present
        _world.Bases.Clear();
        _guard.Sync();
        Assert.True(fake.Disposed);
        var gone = Assert.Single(_guard.ToJson())!;
        Assert.False(gone["present"]!.GetValue<bool>());
        // not readable (no world): the zones stay as they are
        _world.Bases.Add(BaseWorldFake.Base(A1, 300, new WorldPosition(0, 0, 0), new WorldPosition(1, 1, 1)));
        _guard.Sync();
        var again = _made.Made[^1];
        _world.Bases = null;
        Assert.False(_guard.Sync());
        Assert.False(again.Disposed);
        // turned off: the zone goes
        _world.Bases = [BaseWorldFake.Base(A1, 300, new WorldPosition(0, 0, 0), new WorldPosition(1, 1, 1))];
        Set($$$"""{"altar":"{{{A1}}}","protect":{"on":false}}""");
        _guard.Sync();
        Assert.Empty(_made.Live);
        Assert.Null(_store.Get(A1.ToString()));  // no owner, no protection: no record
    }

    [Fact]
    public void The_founder_is_who_placed_a_new_altar_never_an_old_one()
    {
        _world.Positions[new EntityId(300)] = new WorldPosition(10, 5, 10);
        _guard.Placed(Ann, new WorldPosition(10, 5, 10));
        _guard.Sync();  // the first read: A1 was there before, no founder
        Assert.Null(_store.FounderOf(A1.ToString()));
        // Bo places an altar at (100, 5, 100); Cy placed something far away
        var a3 = Guid.NewGuid();
        _world.Positions[new EntityId(302)] = new WorldPosition(100, 5, 100);
        _guard.Placed(Cy, new WorldPosition(300, 5, 300));
        _now += 1000;
        _guard.Placed(Bo, new WorldPosition(101, 5, 99));
        _world.Bases!.Add(BaseWorldFake.Base(a3, 302, new WorldPosition(80, 0, 80), new WorldPosition(120, 30, 120)));
        _guard.Sync();
        Assert.Equal(Bo, _store.FounderOf(a3.ToString()));
        Assert.Null(_store.FounderOf(A1.ToString()));
        Assert.Equal(Bo.ToString(), _guard.ToJson().Single(b => b!["key"]!.GetValue<string>() == a3.ToString())!["founder"]!.GetValue<string>());
        // a placement older than a minute does not count
        var a4 = Guid.NewGuid();
        _world.Positions[new EntityId(303)] = new WorldPosition(200, 5, 200);
        _guard.Placed(Ann, new WorldPosition(200, 5, 200));
        _now += BaseProtector.FounderMs + 1;
        _world.Bases.Add(BaseWorldFake.Base(a4, 303, new WorldPosition(180, 0, 180), new WorldPosition(220, 30, 220)));
        _guard.Sync();
        Assert.Null(_store.FounderOf(a4.ToString()));
        // an admin sets one
        Set($$$"""{"altar":"{{{a4}}}","founder":"{{{Cy}}}"}""");
        Assert.Equal(Cy, _store.FounderOf(a4.ToString()));
    }

    [Fact]
    public void A_prop_placed_beside_a_new_altar_after_it_does_not_take_its_founder()
    {
        _guard.Sync();  // the first read
        var a3 = Guid.NewGuid();
        _world.Positions[new EntityId(302)] = new WorldPosition(100, 5, 100);
        _guard.Placed(Bo, new WorldPosition(100, 5, 100));  // the altar itself
        _now += 1000;
        _guard.Placed(Cy, new WorldPosition(102.5, 5, 100));  // a prop beside it a second later, before the bases are read again
        _world.Bases!.Add(BaseWorldFake.Base(a3, 302, new WorldPosition(80, 0, 80), new WorldPosition(120, 30, 120)));
        _guard.Sync();
        Assert.Equal(Bo, _store.FounderOf(a3.ToString()));
    }

    [Fact]
    public void The_file_keeps_records_and_founders()
    {
        var red = _teams.Set(J.O($$$"""{"name":"Red","members":["{{{Ann}}}"]}"""));
        Set($$$"""{"altar":"{{{A1}}}","team":"{{{red.Id}}}","protect":{"on":true,"kinds":["door","bed"]}}""");
        _store.SetFounder(A2.ToString(), Bo, 5);
        var back = new BaseStore(Path.Combine(Dir, "bases.json"));
        back.Load(Log);
        var r = back.Get(A1.ToString())!;
        Assert.Equal((red.Id, true), (r.Team, r.Protect.On));
        Assert.Equal(["door", "bed"], r.Protect.Kinds);
        Assert.Equal(Bo, back.FounderOf(A2.ToString()));
        Assert.Contains("\"format\": 1", File.ReadAllText(Path.Combine(Dir, "bases.json")));
    }

    [Fact]
    public void Bases_list_altars_carry_pos_level_and_name_from_the_altar_list()
    {
        // K4 (Kilnwarden kw-zones): each altar line of a base names the altar, its level and where it stands, from what
        // altars_list reads (keyed by the altar's entity)
        _world.Bases![0] = BaseWorldFake.Base(A1, 300, new WorldPosition(0, 0, 0), new WorldPosition(40, 30, 40), (A2, 301));
        _world.Altars = new Dictionary<uint, JsonObject>
        {
            [300] = J.O("""{"entity":300,"pos":{"x":20,"y":5,"z":20},"level":3,"name":"Brannoc's hall","abandoned":false}"""),
            [301] = J.O("""{"entity":301,"pos":{"x":30,"y":5,"z":10},"level":null,"abandoned":false}"""),
        };
        Assert.True(_guard.Sync());
        var altars = Assert.Single(_guard.ToJson())!["altars"]!.AsArray();
        Assert.Equal(2, altars.Count);
        var first = altars[0]!;
        Assert.Equal((300u, A1.ToString(), "Brannoc's hall", 3), (first["entity"]!.GetValue<uint>(), first["id"]!.GetValue<string>(),
            first["name"]!.GetValue<string>(), first["level"]!.GetValue<int>()));
        Assert.Equal(20, first["pos"]!["x"]!.GetValue<double>());
        var second = altars[1]!;
        Assert.Equal(30, second["pos"]!["x"]!.GetValue<double>());
        Assert.Null(second["name"]);
        Assert.Null(second["level"]);
        // the altar list not readable here (no kiln.build): the lines are as before, entity and id only
        _world.Altars = null;
        var plain = _guard.ToJson()[0]!["altars"]![0]!.AsObject();
        Assert.Equal(["entity", "id"], plain.Select(kv => kv.Key));
    }

    [Fact]
    public void The_ops_list_and_set_bases_and_base_zones_follow()
    {
        Ops.DataDirectory = Dir;
        Ops.ReloadZonesForTests(Log);
        using var bridge = new Bridge(Path.Combine(Dir, "bridge"), Log);
        var teams = Ops.RegisterTeams(bridge, Log);
        var guard = Ops.RegisterBases(bridge, Log, teams, _world, () => _now);
        JsonObject? r = null;
        bridge.Execute(J.O("""{"op":"bases_list"}"""), x => r = x);
        var b = Assert.Single(r!["data"]!.AsArray())!;
        Assert.Equal(("Hilltop", false), (b["name"]!.GetValue<string>(), b["protect"]!["on"]!.GetValue<bool>()));
        Assert.Equal(300u, b["altars"]![0]!["entity"]!.GetValue<uint>());
        bridge.Execute(J.O($$$"""{"op":"bases_set","altar":"{{{Guid.NewGuid()}}}","protect":{"on":true}}"""), x => r = x);
        Assert.Contains("no base has", r!["error"]!.GetValue<string>());
        bridge.Execute(J.O($$$"""{"op":"bases_set","altar":"{{{A1}}}","players":["{{{Ann}}}"],"protect":{"on":true}}"""), x => r = x);
        Assert.True(r!["ok"]!.GetValue<bool>(), r.ToJsonString());
        Assert.True(r["data"]![0]!["protect"]!["on"]!.GetValue<bool>());
        Assert.Equal(1, guard.ZoneCount);
        Assert.True(Backend.Logged("kiln-admin: base of altar " + A1));
        // a zones_add zone on this base follows it
        Ops.ZonesAdd(J.O($$$"""{"name":"Hill","base":"{{{A1}}}","deny":["spawn"]}"""), Log);
        _world.Bases![0] = BaseWorldFake.Base(A1, 300, new WorldPosition(0, 0, 0), new WorldPosition(80, 30, 40));
        guard.Sync();
        Assert.Equal(1, Ops.SyncBaseZones(Log));
        Assert.Equal(new WorldPosition(40, 15, 20), Ops.RaidTargetOf("Hill", null)!.Value.Center);
        Ops.ReloadZonesForTests(Log);
        File.Delete(Path.Combine(Dir, "zones.json"));
        Ops.ReloadZonesForTests(Log);
    }

    // Since 0.2.0-dev.32.16 (Shaper K12): Kiln.Admin gives each base's owners to Kiln's base members (Kiln.BaseMembers), so
    // other mods (Bases.MayBuild) see them: the players its protection zone lets in, by the altar the record is kept by, not
    // kept in Kiln's file (bases.json stays the record). A founder grants nothing there either.
    [Fact]
    public void A_base_s_owners_go_to_Kiln_s_base_members_as_the_protection_lets_them_in_and_a_founder_never()
    {
        var members = new BaseMembersFake();
        _guard = new BaseProtector(_world, _store, _teams, () => _now, Log, members);
        var red = _teams.Set(J.O($$$"""{"name":"Red","members":["{{{Ann}}}","{{{Bo}}}"]}"""));
        _store.SetFounder(A1.ToString(), Cy, 5);
        _store.SetFounder(A2.ToString(), Cy, 5);  // a founder alone: no members
        Set($$$"""{"altar":"{{{A1}}}","team":"{{{red.Id}}}"}""");
        _guard.Sync();
        var given = members.Records[A1.ToString()];
        Assert.Equal((0UL, false), (given.Owner, given.Kept));
        Assert.Equal([Ann, Bo], given.Members);
        Assert.False(members.Records.ContainsKey(A2.ToString()));
        // the team's members change: given again; nothing changed: nothing written
        _teams.Member(J.O($$$"""{"team":"Red","steamId":"{{{Cy}}}","action":"add"}"""));
        _guard.Sync();
        Assert.Equal([Ann, Bo, Cy], members.Records[A1.ToString()].Members);
        var writes = members.Writes;
        _guard.Sync();
        Assert.Equal(writes, members.Writes);
        // players instead of the team
        Set($$$"""{"altar":"{{{A1}}}","players":["{{{Cy}}}"]}""");
        _guard.Sync();
        Assert.Equal([Cy], members.Records[A1.ToString()].Members);
        // protection with no owner: no members (the zone lets admins only, as before)
        Set($$$"""{"altar":"{{{A1}}}","players":[],"protect":{"on":true}}""");
        _guard.Sync();
        Assert.False(members.Records.ContainsKey(A1.ToString()));
        Assert.Empty(Assert.Single(_made.Made).Zone.AllowedSteamIds);
        // bases.json is as it was: altar, founder, record
        var rows = J.O(File.ReadAllText(Path.Combine(Dir, "bases.json")))["bases"]!.AsArray();
        Assert.All(rows, r => Assert.Subset(new HashSet<string> { "altar", "founder", "foundedAt", "record" }, r!.AsObject().Select(kv => kv.Key).ToHashSet()));
    }

    [Fact]
    public void Kiln_Admin_takes_away_only_the_members_it_gave_and_gives_them_once_they_can_be()
    {
        var members = new BaseMembersFake { Available = false };
        _guard = new BaseProtector(_world, _store, _teams, () => _now, Log, members);
        Set($$$"""{"altar":"{{{A1}}}","players":["{{{Ann}}}"]}""");
        _guard.Sync();
        Assert.Empty(members.Records);  // off here: nothing given yet
        members.Available = true;
        _guard.Sync();
        Assert.Equal([Ann], members.Records[A1.ToString()].Members);
        // another mod wrote the base's members since: Kiln.Admin leaves them when its own owners go
        members.Records[A1.ToString()] = (Bo, [Cy], true, "other-mod");
        Set($$$"""{"altar":"{{{A1}}}","players":[]}""");
        Assert.Null(_store.Get(A1.ToString()));
        _guard.Sync();
        Assert.Equal(Bo, members.Records[A1.ToString()].Owner);
        // its own are taken away
        Set($$$"""{"altar":"{{{A2}}}","players":["{{{Ann}}}"]}""");
        _guard.Sync();
        Assert.Equal([Ann], members.Records[A2.ToString()].Members);
        Set($$$"""{"altar":"{{{A2}}}","players":[]}""");
        _guard.Sync();
        Assert.False(members.Records.ContainsKey(A2.ToString()));
        // a refusal is logged once and the owners are given at a later check
        members.Refuse = "Kiln already keeps the members of 4096 bases";
        Set($$$"""{"altar":"{{{A2}}}","players":["{{{Bo}}}"]}""");
        _guard.Sync();
        _guard.Sync();
        lock (Backend.Lines) Assert.Single(Backend.Lines, l => l.Contains("4096 bases", StringComparison.Ordinal));
        Assert.False(members.Records.ContainsKey(A2.ToString()));
        members.Refuse = null;
        _guard.Sync();
        Assert.Equal([Bo], members.Records[A2.ToString()].Members);
    }

    // work-49 decision (k12 review): Kiln.Admin never replaces or removes a membership another mod wrote; it writes only where
    // there is none or the one there is its own, and says so once per altar.
    [Fact]
    public void Kiln_Admin_never_replaces_or_removes_members_another_mod_wrote()
    {
        var members = new BaseMembersFake();
        members.Records[A1.ToString()] = (Bo, [Cy], true, "other-mod");  // there before this start (kept by Kiln)
        _guard = new BaseProtector(_world, _store, _teams, () => _now, Log, members);
        Set($$$"""{"altar":"{{{A1}}}","players":["{{{Ann}}}"]}""");
        _guard.Sync();
        _guard.Sync();
        Assert.Equal((Bo, true, "other-mod"), (members.Records[A1.ToString()].Owner, members.Records[A1.ToString()].Kept, members.Records[A1.ToString()].By));
        Assert.Equal(0, members.Writes);
        lock (Backend.Lines) Assert.Single(Backend.Lines, l => l.Contains("other-mod", StringComparison.Ordinal) && l.Contains(A1.ToString(), StringComparison.OrdinalIgnoreCase));
        // its owners change, then go: still left as they are
        Set($$$"""{"altar":"{{{A1}}}","players":["{{{Ann}}}","{{{Bo}}}"]}""");
        _guard.Sync();
        Set($$$"""{"altar":"{{{A1}}}","players":[]}""");
        _guard.Sync();
        Assert.Equal("other-mod", members.Records[A1.ToString()].By);
        Assert.Equal(0, members.Writes);
        lock (Backend.Lines) Assert.Single(Backend.Lines, l => l.Contains("other-mod", StringComparison.Ordinal) && l.Contains(A1.ToString(), StringComparison.OrdinalIgnoreCase));
        // the other mod takes its record away: there is none, so Kiln.Admin gives its owners
        Set($$$"""{"altar":"{{{A1}}}","players":["{{{Ann}}}"]}""");
        members.Records.Remove(A1.ToString());
        _guard.Sync();
        Assert.Equal([Ann], members.Records[A1.ToString()].Members);
        Assert.Equal((false, "kiln-admin"), (members.Records[A1.ToString()].Kept, members.Records[A1.ToString()].By));
        // another mod writes over Kiln.Admin's later: left alone at Kiln.Admin's next change and when its owners go
        members.Records[A1.ToString()] = (Cy, [], false, "other-mod");
        Set($$$"""{"altar":"{{{A1}}}","players":["{{{Bo}}}"]}""");
        _guard.Sync();
        Assert.Equal((Cy, "other-mod"), (members.Records[A1.ToString()].Owner, members.Records[A1.ToString()].By));
        Set($$$"""{"altar":"{{{A1}}}","players":[]}""");
        _guard.Sync();
        Assert.Equal((Cy, "other-mod"), (members.Records[A1.ToString()].Owner, members.Records[A1.ToString()].By));
    }

    [Fact]
    public void The_bases_ops_give_the_owners_from_the_start()
    {
        Ops.DataDirectory = Dir;
        Ops.ReloadZonesForTests(Log);
        Set($$$"""{"altar":"{{{A1}}}","players":["{{{Ann}}}","{{{Bo}}}"]}""");  // kept before this start
        var members = new BaseMembersFake();
        using var bridge = new Bridge(Path.Combine(Dir, "bridge"), Log);
        var teams = Ops.RegisterTeams(bridge, Log);
        Ops.RegisterBases(bridge, Log, teams, _world, () => _now, members);
        Assert.Equal([Ann, Bo], members.Records[A1.ToString()].Members);
        JsonObject? r = null;
        bridge.Execute(J.O($$$"""{"op":"bases_set","altar":"{{{A1}}}","players":["{{{Cy}}}"]}"""), x => r = x);
        Assert.True(r!["ok"]!.GetValue<bool>(), r.ToJsonString());
        Assert.Equal([Cy], members.Records[A1.ToString()].Members);
        Ops.ReloadZonesForTests(Log);
    }
}
