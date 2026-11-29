// SPDX-License-Identifier: MIT
// Places (KAP places_list / places_set / places_remove, kiln/data/kiln-admin/places.json) and the shared data-file
// rules of B3's files: format 1, atomic, names 1-48 characters, the coordinate range.
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Admin.Tests;

public sealed class PlaceTests : AdminTest
{
    private string File => Path.Combine(Dir, "places.json");

    private static JsonObject Req(string json) => (JsonObject)JsonNode.Parse(json)!;

    [Fact]
    public void A_place_is_set_listed_replaced_by_name_and_removed()
    {
        var s = new PlaceStore(File);
        s.Set(Req("""{"name":"Camp","x":10,"y":20,"z":30,"note":"by the river"}"""));
        s.Set(Req("""{"name":"Tower","x":1,"y":2,"z":3}"""));
        s.Set(Req("""{"name":"camp","x":11,"y":21,"z":31}"""));  // the same place, any case
        var list = s.ToJson();
        Assert.Equal(2, list.Count);
        Assert.Equal("camp", list[0]!["name"]!.GetValue<string>());
        Assert.Equal(11, list[0]!["pos"]!["x"]!.GetValue<double>());
        Assert.Equal("", list[0]!["note"]!.GetValue<string>());
        Assert.Equal("Tower", list[1]!["name"]!.GetValue<string>());
        s.Remove("TOWER");
        Assert.Single(s.ToJson());
        Assert.Throws<AdminError>(() => s.Remove("Tower"));
    }

    [Fact]
    public void Places_are_kept_in_format_1_and_come_back()
    {
        var s = new PlaceStore(File);
        s.Set(Req("""{"name":"Camp","x":10.5,"y":20,"z":-30,"note":"n"}"""));
        var root = (JsonObject)JsonNode.Parse(System.IO.File.ReadAllText(File))!;
        Assert.Equal(1, root["format"]!.GetValue<int>());
        Assert.Equal("Camp", root["places"]![0]!["name"]!.GetValue<string>());
        Assert.False(System.IO.File.Exists(File + ".tmp"));
        var again = new PlaceStore(File);
        again.Load(Log);
        var p = again.Get("camp")!;
        Assert.Equal(new WorldPosition(10.5, 20, -30), p.Position);
        Assert.Equal("n", p.Note);
    }

    [Theory]
    [InlineData("""{"x":1,"y":2,"z":3}""", "name")]
    [InlineData("""{"name":"   ","x":1,"y":2,"z":3}""", "name")]
    [InlineData("""{"name":"0123456789012345678901234567890123456789012345678","x":1,"y":2,"z":3}""", "name")]
    [InlineData("""{"name":"a\u0007b","x":1,"y":2,"z":3}""", "name")]
    [InlineData("""{"name":"a","y":2,"z":3}""", "x must be a number")]
    [InlineData("""{"name":"a","x":1e7,"y":2,"z":3}""", "x: within")]
    [InlineData("""{"name":"a","x":1,"y":2,"z":3,"note":5}""", "note")]
    public void Bad_places_are_refused_with_the_reason(string json, string reason)
    {
        var s = new PlaceStore(File);
        var e = Assert.Throws<AdminError>(() => s.Set(Req(json)));
        Assert.Contains(reason, e.Message);
        Assert.False(System.IO.File.Exists(File));
    }

    [Fact]
    public void A_note_is_at_most_256_characters_and_there_are_at_most_128_places()
    {
        var s = new PlaceStore(File);
        Assert.Contains("note", Assert.Throws<AdminError>(() => s.Set(Req($$"""{"name":"a","x":1,"y":2,"z":3,"note":"{{new string('n', 257)}}"}"""))).Message);
        s.Set(Req($$"""{"name":"a","x":1,"y":2,"z":3,"note":"{{new string('n', 256)}}"}"""));
        for (var i = 1; i < PlaceStore.Max; i++) s.Set(Req($$"""{"name":"p{{i}}","x":{{i}},"y":0,"z":0}"""));
        Assert.Contains("128", Assert.Throws<AdminError>(() => s.Set(Req("""{"name":"one more","x":1,"y":2,"z":3}"""))).Message);
        s.Set(Req("""{"name":"p5","x":1,"y":2,"z":3}"""));  // replacing one is still fine
    }

    [Fact]
    public void A_place_in_use_is_not_removed()
    {
        var s = new PlaceStore(File) { UsedBy = n => n == "Camp" ? "spawner 'Wolves'" : null };
        s.Set(Req("""{"name":"Camp","x":1,"y":2,"z":3}"""));
        Assert.Contains("spawner 'Wolves'", Assert.Throws<AdminError>(() => s.Remove("camp")).Message);
        Assert.NotNull(s.Get("Camp"));
    }

    [Fact]
    public void A_file_of_another_format_or_broken_is_kept_aside_so_the_next_change_does_not_overwrite_it()
    {
        var newer = """{"format":2,"places":[{"name":"x","x":1,"y":2,"z":3}]}""";
        System.IO.File.WriteAllText(File, newer);
        var s = new PlaceStore(File);
        s.Load(Log);
        Assert.Equal(0, s.Count);
        Assert.True(Backend.Logged("format 2"));
        var aside = Assert.Single(Directory.GetFiles(Dir, "places.json.unreadable-*"));
        Assert.Equal(newer, System.IO.File.ReadAllText(aside));
        Assert.True(Backend.Logged(Path.GetFileName(aside)));
        s.Set(Req("""{"name":"Camp","x":1,"y":2,"z":3}"""));  // a fresh file; the other one is still there
        Assert.Equal(newer, System.IO.File.ReadAllText(aside));

        System.IO.File.WriteAllText(File, "{not json");
        var t = new PlaceStore(File);
        t.Load(Log);
        Assert.Equal(0, t.Count);
        Assert.Equal(2, Directory.GetFiles(Dir, "places.json.unreadable-*").Length);
        Assert.False(System.IO.File.Exists(File));
    }

    [Fact]
    public void A_file_with_more_than_128_places_loads_the_first_128()
    {
        var items = new JsonArray([.. Enumerable.Range(0, PlaceStore.Max + 5).Select(i => (JsonNode)new JsonObject { ["name"] = $"p{i}", ["x"] = i, ["y"] = 0, ["z"] = 0 })]);
        System.IO.File.WriteAllText(File, new JsonObject { ["format"] = 1, ["places"] = items }.ToJsonString());
        var s = new PlaceStore(File);
        s.Load(Log);
        Assert.Equal(PlaceStore.Max, s.Count);
        Assert.NotNull(s.Get("p127"));
        Assert.Null(s.Get("p128"));
        Assert.True(Backend.Logged("128"));
    }

    [Fact]
    public void The_ops_answer_the_list_through_the_bridge()
    {
        Ops.DataDirectory = Dir;
        using var bridge = new Bridge(Path.Combine(Dir, "bridge"), Log);
        Ops.RegisterPlaces(bridge, Log);
        JsonObject? r = null;
        bridge.Execute(Req("""{"op":"places_set","name":"Camp","x":1,"y":2,"z":3,"note":"hi"}"""), x => r = x);
        Assert.True(r!["ok"]!.GetValue<bool>());
        Assert.Equal("Camp", r["data"]![0]!["name"]!.GetValue<string>());
        bridge.Execute(Req("""{"op":"places_set","name":"","x":1,"y":2,"z":3}"""), x => r = x);
        Assert.False(r!["ok"]!.GetValue<bool>());
        bridge.Execute(Req("""{"op":"places_list"}"""), x => r = x);
        Assert.Single(r!["data"]!.AsArray());
        Assert.True(Backend.Logged("kiln-admin: place 'Camp' set"));
        bridge.Execute(Req("""{"op":"places_remove","name":"camp"}"""), x => r = x);
        Assert.Empty(r!["data"]!.AsArray());
    }
}
