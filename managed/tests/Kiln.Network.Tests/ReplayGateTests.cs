// SPDX-License-Identifier: MIT
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Network.Tests;

/// <summary>Effect replay at the join (0.2.0-dev.32, J3c; docs/kiln/network.md "Effect replay at the join"): the
/// <c>kiln.registry.replay</c> property from the start snapshot's <c>replaySync</c>, its decoder, the sentences for the player, and replay
/// sync on the client (its own opt-in file: the server's replayed packages added, the others kept, an unreadable file never written over).
/// The server's decision through a hello: BootGateTests.</summary>
[Collection(nameof(SteamGuardRelayTests))]  // the engine's statics (its config, the mods' replay sync requests): never at once with the engine tests
public sealed class ReplayGateTests : IDisposable
{
    private readonly string _dir = Path.Combine(Path.GetTempPath(), "kiln-replaygate-" + Guid.NewGuid().ToString("N"));

    public ReplayGateTests() => ReplayGate.TestOptInPath = Path.Combine(_dir, "replay", "opt-in.json");

    public void Dispose()
    {
        ReplayGate.TestOptInPath = null;
        try { Directory.Delete(_dir, true); } catch (IOException) { }
    }

    private static string? Encode(string json)
    {
        using var doc = JsonDocument.Parse(json);
        return ReplayGate.FromSync(doc.RootElement, out _);
    }

    [Fact]
    public void The_property_lists_each_package_in_order_with_its_state()
    {
        var v = Encode("""
            {"format": 1, "packages": [
              {"who": "shroudforge:zeta", "state": "ran"},
              {"who": "eml:alpha", "state": "replayed", "record": "0123456789abcdef"},
              {"who": "shroudforge:Beta", "state": "failed"},
              {"who": "shroudforge:bad id", "state": "ran"},
              {"who": "shroudforge:nodigest", "state": "replayed"}]}
            """);
        Assert.Equal("1:eml:alpha=r:0123456789abcdef,shroudforge:Beta=f,shroudforge:zeta=a", v);
        var d = ReplayGate.Decode(v)!;
        Assert.Equal(ReplayGate.State.Replayed, d["eml:alpha"].State);
        Assert.Equal("0123456789abcdef", d["eml:alpha"].Record);
        Assert.Equal(ReplayGate.State.Failed, d["shroudforge:Beta"].State);
        Assert.Equal("1:", Encode("""{"format": 1, "packages": []}"""));
        Assert.Null(Encode("""{"format": 2, "packages": []}"""));
    }

    [Fact]
    public void The_property_keeps_to_its_budget_in_whole_entries()
    {
        var rows = string.Join(",", Enumerable.Range(0, 200).Select(i => $$"""{"who": "shroudforge:package_{{i:000}}_with_a_long_name", "state": "ran"}"""));
        using var doc = JsonDocument.Parse("{\"format\": 1, \"packages\": [" + rows + "]}");
        var v = ReplayGate.FromSync(doc.RootElement, out var left)!;
        Assert.True(v.Length <= ReplayGate.MaxValueBytes && left > 0);
        Assert.Equal(200 - left, ReplayGate.Decode(v)!.Count);
    }

    [Theory]
    [InlineData(null)]
    [InlineData("")]
    [InlineData("2:shroudforge:a=a")]
    [InlineData("1:shroudforge:a=x")]
    [InlineData("1:shroudforge:a=r:12")]
    [InlineData("1:other:a=a")]
    [InlineData("1:shroudforge:a=a,shroudforge:a=f")]
    public void A_malformed_or_unknown_part_compares_nothing(string? value)
    {
        Assert.Null(ReplayGate.Decode(value));
        Assert.Empty(ReplayGate.Differences(value, "1:shroudforge:a=r:0123456789abcdef", false));
    }

    [Fact]
    public void Each_difference_names_the_package_and_what_to_do()
    {
        const string server = "1:shroudforge:big_stacks=r:0123456789abcdef,eml:quiet=a,eml:both=r:1111111111111111";
        var lines = ReplayGate.Differences(server, "1:shroudforge:big_stacks=f,eml:quiet=r:2222222222222222,eml:both=r:3333333333333333", false);
        Assert.Equal(3, lines.Count);
        Assert.Contains(lines, l => l.Contains("this server and your game replay different recorded effects of both (EML package)", StringComparison.Ordinal));
        Assert.Contains(lines, l => l.Contains("this server replays the recorded effect of big_stacks (ShroudForge package)", StringComparison.Ordinal) &&
                                    l.Contains("not opted in there", StringComparison.Ordinal) && l.Contains("Conflicts page", StringComparison.Ordinal));
        Assert.Contains(lines, l => l.Contains("your game replays the recorded effect of quiet (EML package); its Lua runs on the server", StringComparison.Ordinal));
        Assert.Empty(ReplayGate.Differences(server, server, false));
        Assert.Empty(ReplayGate.Differences("1:eml:x=f", "1:", false));  // neither replays: nothing differs in replay
        Assert.Contains("restart the game to replay it", Assert.Single(ReplayGate.Differences("1:eml:x=r:0123456789abcdef", "1:", true)));
    }

    /// <summary>A record of package <paramref name="modId"/>'s effect in this game's data folder (replay.cpp file_of: the record
    /// beside the opt-in file, named by the package's stand-in mod id).</summary>
    private static void Record(string modId)
    {
        var dir = Path.GetDirectoryName(ReplayGate.OptInPath())!;
        Directory.CreateDirectory(dir);
        File.WriteAllText(Path.Combine(dir, modId + ".json"), "{}");
    }

    [Fact]
    public void Replay_sync_opts_in_only_packages_this_game_has_a_record_of()
    {
        Record("replay.sf.big_stacks");
        Record("replay.sf.mixedcase.23362f46");  // a capital letter: the id is told apart by 8 hex digits of its SHA-256 (replay.cpp mod_id_of)
        const string R = "=r:0123456789abcdef";
        var line = ReplayGate.Follow("1:eml:stranger" + R + ",shroudforge:MixedCase" + R + ",shroudforge:big_stacks" + R, out var error);
        Assert.Null(error);
        var packages = JsonNode.Parse(File.ReadAllText(ReplayGate.OptInPath()))!["packages"]!;
        Assert.True(packages["shroudforge:big_stacks"]!.GetValue<bool>());
        Assert.True(packages["shroudforge:MixedCase"]!.GetValue<bool>());
        Assert.Null(packages["eml:stranger"]);  // no record here: a server's list never opts in a package this game never recorded
        Assert.DoesNotContain("stranger", line);
        // a server whose replayed packages this game has no record of: nothing is written
        File.Delete(ReplayGate.OptInPath());
        Assert.Null(ReplayGate.Follow("1:eml:stranger" + R + ",shroudforge:" + new string('x', 80) + R, out error));
        Assert.Null(error);
        Assert.False(File.Exists(ReplayGate.OptInPath()));
    }

    [Fact]
    public void Many_differences_stay_a_few_lines_within_the_welcome()
    {
        var server = "1:" + string.Join(",", Enumerable.Range(0, 40).Select(i => $"shroudforge:package_{i:00}=r:0123456789abcdef"));  // 1681 bytes
        Assert.NotNull(ReplayGate.Decode(server));
        var lines = ReplayGate.Differences(server, "1:", true);
        // WELCOME is one frame (8000 bytes with the mods, channels and properties; a warning over 2048 bytes does not decode):
        // three packages named in full, one line for the rest
        Assert.InRange(lines.Count, 2, 4);
        Assert.True(lines.Sum(l => Encoding.UTF8.GetByteCount(l)) <= 2048, $"{lines.Sum(l => l.Length)} bytes in {lines.Count} line(s)");
        Assert.Contains("package_00 (ShroudForge package)", lines[0]);
        Assert.Contains("37 more package(s)", lines[^1]);
        Assert.Contains("package_03", lines[^1]);
    }

    [Fact]
    public void A_list_cut_to_its_budget_says_so_and_what_it_left_out_is_never_called_missing()
    {
        var rows = string.Join(",", Enumerable.Range(0, 120).Select(i => $$"""{"who": "shroudforge:package_{{i:000}}", "state": "ran"}"""));
        using var doc = JsonDocument.Parse("{\"format\": 1, \"packages\": [" + rows + "]}");
        var server = ReplayGate.FromSync(doc.RootElement, out var left)!;
        Assert.True(left > 0 && server.Length <= ReplayGate.MaxValueBytes && server.EndsWith(",+", StringComparison.Ordinal), server[^40..]);
        var listed = ReplayGate.Decode(server)!;
        Assert.Equal(120 - left, listed.Count);
        Assert.Equal(Enumerable.Range(0, listed.Count).Select(i => $"shroudforge:package_{i:000}"), listed.Keys.OrderBy(k => k, StringComparer.Ordinal));  // a prefix
        // the client replays package_119, which the server's cut list does not reach: not "this server does not have that package"
        Assert.Empty(ReplayGate.Differences(server, "1:shroudforge:package_119=r:0123456789abcdef", false));
        // one the server's list holds is compared as before
        Assert.Contains("its Lua runs on the server", Assert.Single(ReplayGate.Differences(server, "1:shroudforge:package_000=r:0123456789abcdef", false)));
    }

    // Kiln.Network.ReplaySync (the class Kiln.Network; this namespace is Kiln.Network.Tests, so by reflection)
    private static readonly System.Reflection.PropertyInfo SyncProperty = typeof(NetEngine).Assembly.GetType("Kiln.Network", true)!.GetProperty("ReplaySync")!;
    private static bool Sync
    {
        get => (bool)SyncProperty.GetValue(null)!;
        set => SyncProperty.SetValue(null, value);
    }

    [Fact]
    public void A_mod_turning_replay_sync_off_takes_back_only_its_own_request()
    {
        NetEngine.UseConfigForTests(new NetworkConfig());  // network.json's replaySync off
        var a = HostAccess.CreateContext(new ModInfo("replay-sync-a", "a", "1", Path.GetTempPath()), 981, Path.GetTempPath());
        var b = HostAccess.CreateContext(new ModInfo("replay-sync-b", "b", "1", Path.GetTempPath()), 982, Path.GetTempPath());
        var previous = ModContext.CurrentMod;
        try
        {
            ModContext.CurrentMod = a;
            Sync = true;
            ModContext.CurrentMod = b;
            Sync = true;
            Sync = false;
            Assert.True(Sync, "b's false takes back b's request only: a's stands");
        }
        finally { ModContext.CurrentMod = previous; }
        a.Retire();
        Assert.False(Sync, "a's request goes with a when it unloads");
        b.Retire();
    }

    [Fact]
    public void Replay_sync_opts_in_what_the_server_replays_and_keeps_the_rest()
    {
        var path = ReplayGate.OptInPath();
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        Record("replay.sf.big_stacks");
        File.WriteAllText(path, """{"format": 1, "packages": {"eml:mine": true, "shroudforge:big_stacks": false}}""");
        var line = ReplayGate.Follow("1:shroudforge:big_stacks=r:0123456789abcdef,eml:other=a", out var error);
        Assert.Null(error);
        Assert.Contains("big_stacks (ShroudForge package)", line);
        Assert.Contains("restart the game", line);
        var doc = JsonNode.Parse(File.ReadAllText(path))!;
        Assert.Equal(1, doc["format"]!.GetValue<int>());
        Assert.True(doc["packages"]!["shroudforge:big_stacks"]!.GetValue<bool>());
        Assert.True(doc["packages"]!["eml:mine"]!.GetValue<bool>());
        Assert.Null(doc["packages"]!["eml:other"]);
        Assert.Null(ReplayGate.Follow("1:shroudforge:big_stacks=r:0123456789abcdef", out error));  // already opted in: nothing to say
        Assert.Null(error);
    }

    [Fact]
    public void Replay_sync_writes_a_new_file_and_never_over_an_unreadable_one()
    {
        var path = ReplayGate.OptInPath();
        Record("replay.eml.a");
        Record("replay.eml.b");
        Assert.NotNull(ReplayGate.Follow("1:eml:a=r:0123456789abcdef", out _));
        Assert.True(JsonNode.Parse(File.ReadAllText(path))!["packages"]!["eml:a"]!.GetValue<bool>());
        File.WriteAllText(path, "{ not json");
        Assert.Null(ReplayGate.Follow("1:eml:b=r:0123456789abcdef", out var error));
        Assert.Contains("left as it is", error);
        Assert.Equal("{ not json", File.ReadAllText(path));
        Assert.Null(ReplayGate.Follow("1:eml:b=a", out error));  // the server replays nothing: nothing is written
        Assert.Null(error);
    }
}
