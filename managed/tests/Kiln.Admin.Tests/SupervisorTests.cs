// SPDX-License-Identifier: MIT
// (0.2.0-dev.31.31, Genshi on Nexus 301) What brings a server back: a restart counts as supported under the launcher or
// kilnctl supervise only while their heartbeat names this run, under a host only when the operator says so; the marker
// carries the request for a SteamCMD update; supervisor_set writes only the known settings (never a program or a path);
// backup_delete deletes only a listed backup folder, by name, inside the backup folder, never one staged for restore.
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Admin.Tests;

public sealed class RestartSupportTests
{
    private static readonly DateTimeOffset Now = new(2026, 11, 28, 20, 0, 0, TimeSpan.Zero);

    private static string State(string via, string run, DateTimeOffset beat) =>
        new JsonObject { ["format"] = 1, ["via"] = via, ["runId"] = run, ["heartbeat"] = beat.ToString("yyyy-MM-dd'T'HH:mm:ss'Z'") }.ToJsonString();

    private static RestartSupport Detect(string? restart, string? run, string? state) =>
        RestartSupport.Detect(k => k switch { "KILN_RESTART" => restart, "KILN_RUN_ID" => run, _ => null }, () => state, Now);

    [Fact]
    public void A_launcher_or_supervise_run_is_supported_while_its_heartbeat_names_it()
    {
        foreach (var via in new[] { "launcher", "supervise" })
        {
            var s = Detect(via, "r1", State(via, "r1", Now.AddSeconds(-20)));
            Assert.True(s.Supported, via);
            Assert.Equal(via, s.Via);
            Assert.Equal("supported", s.ToJson()["supported"]!.GetValue<string>());
            Assert.Null(s.ToJson()["code"]);  // 75 is kilnctl run's exit code only
            Assert.False(Detect(via, "r1", State(via, "r1", Now.AddSeconds(-61))).Supported, "a stale heartbeat: the launcher was closed");
            Assert.False(Detect(via, "r1", State(via, "r0", Now)).Supported, "another run's heartbeat");
            Assert.False(Detect(via, "r1", State(via == "launcher" ? "supervise" : "launcher", "r1", Now)).Supported, "another supervisor's");
            Assert.False(Detect(via, "r1", State(via, "r1", Now.AddMinutes(5))).Supported, "a heartbeat from the future");
            Assert.False(Detect(via, "r1", null).Supported, "no state file");
            Assert.False(Detect(via, "r1", "not json").Supported);
            Assert.False(Detect(via, null, State(via, "r1", Now)).Supported, "no run id");
        }
    }

    [Fact]
    public void Kilnctl_needs_no_heartbeat_and_host_is_the_operators_word()
    {
        var k = Detect("kilnctl", "r1", null);
        Assert.True(k.Supported);
        Assert.Equal(75, k.ToJson()["code"]!.GetValue<int>());
        var h = Detect("host", null, null);
        Assert.True(h.Supported);
        Assert.Equal("host", h.Via);
        Assert.Null(h.ToJson()["code"]);
        Assert.False(Detect(null, "r1", State("launcher", "r1", Now)).Supported, "a state file alone says nothing");
    }

    private sealed class Host : IRestartHost
    {
        public long NowMs { get; set; } = 1_000_000;
        public readonly List<string> Chat = [];
        public JsonObject? Marker;
        public void Broadcast(string text) => Chat.Add(text);
        public Task<string?> SaveAndMark(JsonObject marker)
        {
            Marker = marker;
            return Task.FromResult<string?>(null);
        }
        public void DeleteMarker() { }
        public string? RaiseStop(int attempt) => "test";
        public void Log(LogLevel level, string text) { }
    }

    [Fact]
    public void The_marker_asks_for_the_update_only_when_the_request_did()
    {
        var h = new Host();
        var r = new RestartController(h, new RestartSupport(true, "launcher", "r9"));
        var info = r.Schedule(0, null, "Kilnwarden", update: true);
        Assert.True(info["update"]!.GetValue<bool>());
        Assert.True(h.Marker!["update"]!.GetValue<bool>());
        Assert.Equal("r9", h.Marker["runId"]!.GetValue<string>());
        var h2 = new Host();
        new RestartController(h2, new RestartSupport(false, null, null)).Schedule(0, null, "x");
        Assert.False(h2.Marker!.ContainsKey("update") && h2.Marker["update"] is not null, "no update asked: none in the marker");
    }

    [Fact]
    public void The_support_is_asked_when_a_restart_is_scheduled_and_kept_for_it()
    {
        var supported = false;
        var h = new Host();
        var r = new RestartController(h, () => new RestartSupport(supported, supported ? "launcher" : null, "r1"));
        Assert.Equal("unknown", r.Support.ToJson()["supported"]!.GetValue<string>());
        supported = true;  // the launcher's heartbeat came
        Assert.Equal("supported", r.Support.ToJson()["supported"]!.GetValue<string>());
        r.Schedule(120, null, "web:alice");
        Assert.Equal("The server restarts in 2 minutes.", h.Chat[0]);
        supported = false;  // gone during the countdown: the request keeps what it told the players
        Assert.Equal("supported", r.Support.ToJson()["supported"]!.GetValue<string>());
        r.Cancel("web:alice");
        Assert.Equal("unknown", r.Support.ToJson()["supported"]!.GetValue<string>());  // after the request: what it is now
    }
}

public sealed class SupervisorFilesTests : AdminTest
{
    private static readonly RestartSupport Unknown = new(false, null, null);

    [Fact]
    public void Get_answers_the_defaults_without_a_file_and_the_state_with_its_freshness()
    {
        var g = SupervisorFiles.Get(Dir, Unknown);
        Assert.True(g["config"]!["crashRestart"]!["enabled"]!.GetValue<bool>());
        Assert.Equal(3, g["config"]!["crashRestart"]!["limit"]!.GetValue<int>());
        Assert.Equal("[10,30,60]", g["config"]!["crashRestart"]!["backoffSeconds"]!.ToJsonString());
        Assert.False(g["config"]!["updateOnRestart"]!.GetValue<bool>());
        Assert.Null(g["configError"]);
        Assert.Null(g["state"]);
        Directory.CreateDirectory(Dir);
        File.WriteAllText(Path.Combine(Dir, "supervisor-state.json"), new JsonObject
        {
            ["format"] = 1, ["via"] = "launcher", ["runId"] = "r1", ["heartbeat"] = DateTimeOffset.UtcNow.ToString("yyyy-MM-dd'T'HH:mm:ss'Z'"),
            ["phase"] = "running", ["steamcmd"] = "steamcmd (PATH)",
        }.ToJsonString());
        g = SupervisorFiles.Get(Dir, Unknown);
        Assert.Equal("running", g["state"]!["phase"]!.GetValue<string>());
        Assert.Equal("steamcmd (PATH)", g["state"]!["steamcmd"]!.GetValue<string>());
        Assert.True(g["fresh"]!.GetValue<bool>());
    }

    [Fact]
    public void Set_writes_the_known_settings_and_refuses_paths_programs_and_ranges()
    {
        var c = SupervisorFiles.Set(Dir, new JsonObject { ["crashRestart"] = new JsonObject { ["limit"] = 5, ["backoffSeconds"] = new JsonArray(5, 20) }, ["updateOnRestart"] = true, ["by"] = "web:alice" });
        Assert.Equal(5, c["crashRestart"]!["limit"]!.GetValue<int>());
        Assert.Equal(10, c["crashRestart"]!["windowMinutes"]!.GetValue<int>());  // kept
        Assert.True(c["updateOnRestart"]!.GetValue<bool>());
        var onDisk = JsonNode.Parse(File.ReadAllText(Path.Combine(Dir, "supervisor.json")))!;
        Assert.Equal(5, onDisk["crashRestart"]!["limit"]!.GetValue<int>());
        Assert.Null(onDisk["by"]);
        foreach (var bad in new[]
        {
            new JsonObject { ["steamcmd"] = "C:\\x\\evil.exe" },
            new JsonObject { ["steamcmdPath"] = "/bin/sh" },
            new JsonObject { ["crashRestart"] = new JsonObject { ["program"] = "x" } },
            new JsonObject { ["crashRestart"] = new JsonObject { ["limit"] = 0 } },
            new JsonObject { ["crashRestart"] = new JsonObject { ["limit"] = 11 } },
            new JsonObject { ["crashRestart"] = new JsonObject { ["backoffSeconds"] = new JsonArray() } },
            new JsonObject { ["crashRestart"] = new JsonObject { ["backoffSeconds"] = new JsonArray(3601) } },
            new JsonObject { ["crashRestart"] = new JsonObject { ["enabled"] = "yes" } },
            new JsonObject { ["format"] = 2 },
        })
            Assert.Throws<AdminError>(() => SupervisorFiles.Set(Dir, bad));
        Assert.Equal(5, JsonNode.Parse(File.ReadAllText(Path.Combine(Dir, "supervisor.json")))!["crashRestart"]!["limit"]!.GetValue<int>());
    }

    [Fact]
    public void A_hand_edited_file_is_read_like_the_supervisor_reads_it()
    {
        Directory.CreateDirectory(Dir);
        var p = Path.Combine(Dir, "supervisor.json");
        File.WriteAllText(p, """{"format":1,"crashRestart":{"enabled":false},"note":"mine","steamcmd":"ignored"}""");
        var (c, why) = SupervisorFiles.ReadConfig(Dir);
        Assert.Null(why);
        Assert.False(c["crashRestart"]!["enabled"]!.GetValue<bool>());
        Assert.Null(c["steamcmd"]);  // unknown keys are dropped, as kiln-manage ignores them
        File.WriteAllText(p, """{"format":1,"crashRestart":{"limit":99}}""");
        (c, why) = SupervisorFiles.ReadConfig(Dir);
        Assert.Contains("using the defaults", why);
        Assert.Equal(3, c["crashRestart"]!["limit"]!.GetValue<int>());
    }
}

public sealed class BackupDeleteTests : AdminTest
{
    private string Backups => Path.Combine(Dir, "backups");

    private string Make(string name)
    {
        var d = Path.Combine(Backups, name);
        Directory.CreateDirectory(Path.Combine(d, "savegame"));
        File.WriteAllText(Path.Combine(d, "backup.json"), "{}");
        File.WriteAllText(Path.Combine(d, "savegame", "world0.ksd"), "0123456789");
        return d;
    }

    [Fact]
    public void Deletes_a_listed_backup_folder_by_name()
    {
        var d = Make("20261128-040000-scheduled-20261128-0400");
        var path = BackupDelete.Check(Backups, "20261128-040000-scheduled-20261128-0400", ["20261128-040000-scheduled-20261128-0400"], null);
        Assert.Equal(Path.GetFullPath(d), path);
        Assert.Equal(12, BackupDelete.Delete(path));
        Assert.False(Directory.Exists(d));
    }

    [Fact]
    public void Refuses_paths_unlisted_backups_and_a_staged_restore()
    {
        Make("20261128-040000-manual");
        Make("other");
        string[] known = ["20261128-040000-manual", "other", "../other", "..", "."];
        foreach (var bad in new[] { "", " ", "../other", "..", ".", "a/b", "a\\b", "C:\\x", "/etc", ".hidden", "x..y", "name with space" })
            Assert.Throws<AdminError>(() => BackupDelete.Check(Backups, bad, known, null));
        Assert.Throws<AdminError>(() => BackupDelete.Check(Backups, "not-listed", known, null));
        var e = Assert.Throws<AdminError>(() => BackupDelete.Check(Backups, "20261128-040000-manual", known, "20261128-040000-manual"));
        Assert.Contains("staged for restore", e.Message);
        Assert.True(Directory.Exists(Path.Combine(Backups, "other")));
        Assert.True(Directory.Exists(Path.Combine(Backups, "20261128-040000-manual")));
    }

    [Fact]
    public void Refuses_a_backup_that_is_or_holds_a_link()
    {
        var outside = Path.Combine(Dir, "outside");
        Directory.CreateDirectory(outside);
        File.WriteAllText(Path.Combine(outside, "keep.txt"), "x");
        var d = Make("holds-link");
        Directory.CreateDirectory(Backups);
        try
        {
            Directory.CreateSymbolicLink(Path.Combine(d, "elsewhere"), outside);
            Directory.CreateSymbolicLink(Path.Combine(Backups, "is-link"), outside);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or PlatformNotSupportedException)
        {
            return;  // Windows without the right to make links: the name checks above still hold
        }
        Assert.Contains("holds a link", Assert.Throws<AdminError>(() => BackupDelete.Check(Backups, "holds-link", ["holds-link"], null)).Message);
        Assert.Contains("is a link", Assert.Throws<AdminError>(() => BackupDelete.Check(Backups, "is-link", ["is-link"], null)).Message);
        Assert.True(File.Exists(Path.Combine(outside, "keep.txt")));
    }
}
