// SPDX-License-Identifier: MIT
// (0.2.0-dev.31.33, lane B6) server_stats: the overview cards' answer, each part optional; the players op's new fields.
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Admin.Tests;

public sealed class StatsTests : AdminTest
{
    private static readonly DateTimeOffset Now = new(2026, 11, 29, 8, 0, 0, TimeSpan.Zero);

    private static Ops.StatsSources All() => new(
        Now: Now, StartedAt: Now.AddHours(-26).AddMinutes(-3), KilnVersion: "0.2.0-dev.31.33", ApiVersion: "0.2.30", GameBuild: "26430253",
        Slots: 16, Players: 3, Entities: 48211, SaveBytes: 73_400_320, WorldFile: "3ad85aea", LastSaved: Now.AddMinutes(-4),
        AutosaveSeconds: 300, SaveState: "idle");

    [Fact]
    public void The_answer_has_every_field_the_spec_names()
    {
        var o = Ops.ServerStatsJson(All());
        Assert.Equal("2026-11-28T05:57:00.0000000+00:00", o["startedAt"]!.GetValue<string>());
        Assert.Equal(26 * 3600 + 3 * 60, o["uptimeSeconds"]!.GetValue<double>());
        Assert.Equal("0.2.0-dev.31.33", o["kilnVersion"]!.GetValue<string>());
        Assert.Equal("0.2.30", o["apiVersion"]!.GetValue<string>());
        Assert.Equal("26430253", o["gameBuild"]!.GetValue<string>());
        Assert.Equal(16, o["slots"]!.GetValue<int>());
        Assert.Equal(3, o["players"]!.GetValue<int>());
        Assert.Equal(48211, o["entities"]!.GetValue<int>());
        Assert.Equal(73_400_320L, o["saveBytes"]!.GetValue<long>());
        Assert.Equal("3ad85aea", o["worldFile"]!.GetValue<string>());
        Assert.Equal("2026-11-29T07:56:00.0000000+00:00", o["lastSaved"]!.GetValue<string>());
        Assert.Equal(300, o["autosaveSeconds"]!.GetValue<double>());
        Assert.Equal("idle", o["saveState"]!.GetValue<string>());
    }

    [Fact]
    public void A_part_that_cannot_be_read_is_null_and_the_rest_stays()
    {
        var o = Ops.ServerStatsJson(new Ops.StatsSources(Now, null, "k", "a", null, null, 0, null, null, null, null, null, null));
        Assert.Null(o["startedAt"]);
        Assert.Equal(0, o["uptimeSeconds"]!.GetValue<double>());
        foreach (var key in new[] { "gameBuild", "slots", "entities", "saveBytes", "worldFile", "lastSaved", "autosaveSeconds", "saveState" })
            Assert.True(o.ContainsKey(key) && o[key] is null, key + " is there and null");
        Assert.Equal("k", o["kilnVersion"]!.GetValue<string>());
        Assert.Equal(0, o["players"]!.GetValue<int>());
    }

    [Fact]
    public void A_start_in_the_future_is_zero_uptime_not_a_negative_one()
    {
        var o = Ops.ServerStatsJson(All() with { StartedAt = Now.AddMinutes(5) });
        Assert.Equal(0, o["uptimeSeconds"]!.GetValue<double>());
    }

    [Fact]
    public void The_build_id_is_read_from_an_appmanifest_beside_common_or_inside_the_install_folder()
    {
        Assert.Equal("26430253", Ops.BuildIdIn("\"AppState\"\n{\n\t\"appid\"\t\t\"2278520\"\n\t\"buildid\"\t\t\"26430253\"\n}"));
        Assert.Null(Ops.BuildIdIn("\"AppState\" { \"appid\" \"2278520\" }"));
        Assert.Null(Ops.BuildIdIn("\"buildid\" \"not-a-number\""));

        var lib = Path.Combine(Dir, "lib", "steamapps");
        var server = Path.Combine(lib, "common", "EnshroudedServer");
        Directory.CreateDirectory(server);
        Assert.Null(Ops.GameBuildOf(server));
        File.WriteAllText(Path.Combine(lib, $"appmanifest_{Ops.ServerAppId}.acf"), "\"AppState\" { \"buildid\" \"111\" }");
        Assert.Equal("111", Ops.GameBuildOf(server));

        var own = Path.Combine(Dir, "steamcmd");
        Directory.CreateDirectory(Path.Combine(own, "steamapps"));
        File.WriteAllText(Path.Combine(own, "steamapps", $"appmanifest_{Ops.ServerAppId}.acf"), "\"AppState\" { \"buildid\" \"222\" }");
        Assert.Equal("222", Ops.GameBuildOf(own));
    }

    [Fact]
    public void An_oversized_manifest_is_not_read()
    {
        var own = Path.Combine(Dir, "big");
        Directory.CreateDirectory(Path.Combine(own, "steamapps"));
        File.WriteAllText(Path.Combine(own, "steamapps", $"appmanifest_{Ops.ServerAppId}.acf"), "\"buildid\" \"5\"" + new string(' ', 70_000));
        Assert.Null(Ops.GameBuildOf(own));
    }

    [Fact]
    public void Slots_come_from_the_server_config_and_only_when_they_make_sense()
    {
        var root = Path.Combine(Dir, "srv");
        Directory.CreateDirectory(root);
        Assert.Null(Ops.SlotsOf(root));
        File.WriteAllText(Path.Combine(root, "enshrouded_server.json"), "{\"name\":\"x\",\"slotCount\":12}");
        Assert.Equal(12, Ops.SlotsOf(root));
        File.WriteAllText(Path.Combine(root, "enshrouded_server.json"), "{\"slotCount\":0}");
        Assert.Null(Ops.SlotsOf(root));
        File.WriteAllText(Path.Combine(root, "enshrouded_server.json"), "{\"slotCount\":\"many\"}");
        Assert.Null(Ops.SlotsOf(root));
    }

    [Fact]
    public void The_op_is_registered_and_answers_without_any_game_service()
    {
        var data = Path.Combine(Dir, "kiln", "data", "kiln-admin");
        Directory.CreateDirectory(data);
        Ops.DataDirectory = data;
        var bridge = new Bridge(Path.Combine(Dir, "bridge"), Log);
        Ops.RegisterStatsSafe(bridge, Log);
        Assert.True(bridge.Has("server_stats"));
        JsonObject? r = null;
        bridge.Execute(new JsonObject { ["op"] = "server_stats" }, x => r = x);
        Assert.NotNull(r);
        Assert.True(r!["ok"]!.GetValue<bool>(), r.ToJsonString());
        var d = r["data"]!.AsObject();
        Assert.Equal("test", d["kilnVersion"]!.GetValue<string>());
        Assert.False(string.IsNullOrEmpty(d["apiVersion"]!.GetValue<string>()));
        Assert.Equal(0, d["players"]!.GetValue<int>());
        Assert.Null(d["entities"]);
        Assert.True(d["uptimeSeconds"]!.GetValue<double>() >= 0);
    }

    // ---------------------------------------------------------------------------------------------- the players op

    [Fact]
    public void A_players_record_gives_its_group_id_and_rights_by_name()
    {
        var p = new Player { Name = "Wren", UserGroupId = 2, Permissions = PlayerPermissions.KickBan | PlayerPermissions.EditBase | PlayerPermissions.ReceiveExp, PermissionsKnown = true };
        var o = new JsonObject();
        Ops.AddRights(p, fromRecords: true, o);
        Assert.Equal(2u, o["userGroupId"]!.GetValue<uint>());
        Assert.Equal(["kickBan", "editBase"], o["rights"]!.AsArray().Select(n => n!.GetValue<string>()));
    }

    [Fact]
    public void A_group_without_rights_is_an_empty_list_and_unknown_rights_are_left_out()
    {
        var known = new JsonObject();
        Ops.AddRights(new Player { UserGroupId = 0, Permissions = PlayerPermissions.ReceiveExp, PermissionsKnown = true }, true, known);
        Assert.Empty(known["rights"]!.AsArray());

        var unknown = new JsonObject();
        Ops.AddRights(new Player { UserGroupId = 5, PermissionsKnown = false }, true, unknown);
        Assert.Equal(5u, unknown["userGroupId"]!.GetValue<uint>());
        Assert.False(unknown.ContainsKey("rights"));
    }

    [Fact]
    public void Nothing_is_added_when_only_the_game_log_is_read()
    {
        var o = new JsonObject();
        Ops.AddRights(new Player { UserGroupId = 3, Permissions = PlayerPermissions.KickBan, PermissionsKnown = true }, fromRecords: false, o);
        Assert.Empty(o);
    }

    [Fact]
    public void Every_right_the_server_config_can_give_has_a_name()
    {
        var all = PlayerPermissions.KickBan | PlayerPermissions.AccessInventories | PlayerPermissions.EditBase | PlayerPermissions.EditWorld | PlayerPermissions.ExtendBase;
        Assert.Equal(["kickBan", "accessInventories", "editBase", "editWorld", "extendBase"], Ops.RightsJson(all).Select(n => n!.GetValue<string>()));
    }

    // ---------------------------------------------------------------------------------------------- team and powers in the players op

    [Fact]
    public void A_team_is_listed_with_its_colour_and_whether_the_player_leads_it()
    {
        var team = new Team { Id = "t1", Name = "Ember Guard", Color = "#e5530a" };
        team.Members.Add(76561198000000001UL);
        team.Members.Add(76561198000000002UL);
        team.Leaders.Add(76561198000000001UL);
        var lead = Ops.TeamJson(team, 76561198000000001UL);
        Assert.Equal("t1", lead["id"]!.GetValue<string>());
        Assert.Equal("Ember Guard", lead["name"]!.GetValue<string>());
        Assert.Equal("#e5530a", lead["color"]!.GetValue<string>());
        Assert.True(lead["leader"]!.GetValue<bool>());
        Assert.False(Ops.TeamJson(team, 76561198000000002UL)["leader"]!.GetValue<bool>());
    }

    [Fact]
    public void Only_the_powers_that_are_on_are_listed_and_none_is_nothing()
    {
        Assert.Null(Ops.PowersListJson(default, godInEffect: true));
        var o = Ops.PowersListJson(new Ops.PowerFlags(God: true, Stamina: false, Mana: true, NoFall: false, Aura: true), godInEffect: true)!;
        Assert.Equal(["god", "mana", "aura"], o.Select(kv => kv.Key));
        Assert.All(o, kv => Assert.True(kv.Value!.GetValue<bool>()));
    }

    [Fact]
    public void God_mode_that_rules_json_denies_is_not_listed_as_on()
    {
        Assert.Null(Ops.PowersListJson(new Ops.PowerFlags(God: true, false, false, false, false), godInEffect: false));
        var o = Ops.PowersListJson(new Ops.PowerFlags(God: true, false, false, false, Aura: true), godInEffect: false)!;
        Assert.Equal(["aura"], o.Select(kv => kv.Key));
    }
}
