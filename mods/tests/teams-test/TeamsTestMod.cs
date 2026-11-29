// SPDX-License-Identifier: MIT
// Lab only. /tt commands, typed by lab bots (tools/labbot: bot.command("tt ...")), for mods/tests/teams-test/drive.py:
// kept props next to the bot (a chest that survives a restart, a Flame Altar), template and base lists, and a log line
// for every BasesChangedEvent. The checks themselves are drive.py's, through Kiln.Admin's file bridge.
using Kiln;

namespace TeamsTest;

public sealed class TeamsTestMod : Mod
{
    private IDisposable? _cmd;

    public override void OnLoad()
    {
        _cmd = Commands.Register("tt", Run, CommandPermission.Admin,
            usage: "templates <filter> | spawn <template> <dx> <dz> [items] | bases | where <entity>", description: "teams-test (lab)");
        Events.On<BasesChangedEvent>(e => Info($"bases changed: {e}; added {string.Join(",", e.Added)}; changed {string.Join(",", e.Changed.Select(c => $"{c.Old}->{c.New}"))}"));
        Info("loaded");
    }

    public override void OnUnload() => _cmd?.Dispose();

    private void Info(string s) => Log.Info("teams-test: INFO " + s);

    private void Run(CommandContext c)
    {
        var a = c.Args;
        var me = c.Source.Player;
        switch (a.Count > 0 ? a[0] : "")
        {
            case "templates":
            {
                var f = a.Count > 1 ? a[1] : "";
                var list = Spawn.Templates.Where(t => t.Name.Contains(f, StringComparison.OrdinalIgnoreCase)).Take(30).Select(t => $"{t.Name}={t.Id}").ToList();
                Info($"templates '{f}': {string.Join(" ", list)}");
                c.Reply(string.Join(" ", list));
                return;
            }
            case "spawn":
            {
                var at = World.Position(me) ?? throw new CommandException("no position");
                var pos = new WorldPosition(at.X + double.Parse(a[2], System.Globalization.CultureInfo.InvariantCulture), at.Y,
                    at.Z + double.Parse(a[3], System.Globalization.CultureInfo.InvariantCulture));
                var items = a.Count > 4 ? int.Parse(a[4]) : 0;
                _ = SpawnKept(a[1], pos, items);
                c.Reply("spawn");
                return;
            }
            case "bases":
            {
                var lines = Bases.Available ? Bases.All.Select(b => $"{b} altars {string.Join(",", b.Altars.Select(x => $"{x.Entity}:{x.Id}"))} box {b.Min} {b.Max}").ToList() : ["bases not readable"];
                Info("bases: " + string.Join(" | ", lines));
                c.Reply(string.Join(" | ", lines));
                return;
            }
            case "where":
            {
                var e = new EntityId(uint.Parse(a[1]));
                var i = Spawn.Inspect(e);
                Info($"where {e}: {(i is null ? "gone" : $"{i.TemplateName} at {i.Position}")}");
                c.Reply(i is null ? "gone" : $"{i.TemplateName} {i.Position}");
                return;
            }
            default:
                c.Reply("tt templates <filter> | spawn <template> <dx> <dz> [items] | bases | where <entity>");
                return;
        }
    }

    // a kept prop (no Transient flag: written to the save, so it is there after a restart)
    private async Task SpawnKept(string template, WorldPosition pos, int items)
    {
        try
        {
            var e = await Spawn.Entity(template, pos, 0, new SpawnOptions { Tag = "teams-test" });
            await Context.Scheduler.NextTick();
            await Context.Scheduler.NextTick();
            if (items > 0) await Items.Give(e, "Ammo_T1_Arrow_Scrap_lvl10", items);
            Info($"spawned {template} {e.Value} at {pos}; kind {Gameplay.KindOf(e)}");
        }
        catch (Exception ex)
        {
            Info($"spawn {template} failed: {ex.Message}");
        }
    }
}
