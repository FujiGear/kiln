// SPDX-License-Identifier: MIT
using System.Globalization;
using Kiln;

namespace MapActionsTest;

/// <summary>
/// The server half of Kiln.Map's map actions in a lab (issue 154), driven by lab bots through the command maplab: each
/// verb serves one of map-actions-sample's actions for the bot that ran it, through MapActionsLab.Submit (Kiln.Map's one
/// server entry point: rate, the action, its permission, its handler; the identity is the player's, from its connection),
/// and replies "MAPLAB &lt;verb&gt; &lt;status&gt; ..." so the lab script can judge it.
/// </summary>
public sealed class MapActionsTestMod : Mod
{
    private const string Sample = "map-actions-sample";
    private static readonly CultureInfo Inv = CultureInfo.InvariantCulture;

    // the lab entry is asked again at each command: a lab server's labbot.join row may come after OnLoad
    public override void OnLoad() =>
        Log.Info($"map-actions-test: loaded; lab entry {(MapActionsLab.Enabled ? "on" : "off for now (a lab server with kiln/control/map.lab only)")}");

    [Command("maplab", Description = "map actions lab test: tp X Z | altar | remove BASE | forged BASE | base BASE | where")]
    private async Task MapLab(CommandContext c, [Greedy] string? line = null)
    {
        if (!c.Source.IsPlayer) throw new CommandException("run it as a player");
        var p = c.Source.Player;
        var a = (line ?? "").Split(' ', StringSplitOptions.RemoveEmptyEntries);
        var verb = a.Length > 0 ? a[0] : "where";
        string Say(string s)
        {
            Log.Info($"map-actions-test: {c.Source.Name} ({p}): {s}");
            c.Reply(s);
            return s;
        }
        try
        {
            switch (verb)
            {
                case "where":
                {
                    World.TryGetPosition(p, out var at);
                    Say($"MAPLAB where ok {at.X.ToString("0.0", Inv)} {at.Y.ToString("0.0", Inv)} {at.Z.ToString("0.0", Inv)} " +
                        $"admin={Permissions.IsAdmin(PermissionSubject.ForPlayer(p))}");
                    break;
                }
                case "tp":
                {
                    var x = double.Parse(a[1], Inv);
                    var z = double.Parse(a[2], Inv);
                    var r = await MapActionsLab.Submit(p, Sample, "teleport-here", new WorldPosition(x, 0, z));
                    for (var i = 0; i < 10; i++) await Context.Scheduler.NextTick();
                    World.TryGetPosition(p, out var at);
                    Say($"MAPLAB tp {r.Status} {Text(r)} at {at.X.ToString("0.0", Inv)} {at.Y.ToString("0.0", Inv)} {at.Z.ToString("0.0", Inv)}");
                    break;
                }
                case "altar":
                {
                    World.TryGetPosition(p, out var me);
                    var at = me with { X = me.X + 6 };
                    var altar = await Spawn.Entity("Home_Base_FlameAltar", at, 0, new SpawnOptions { Flags = SpawnFlags.Transient });
                    BaseInfo? b = null;
                    for (var i = 0; i < 25 * 60 && b is null; i++)
                    {
                        await Context.Scheduler.NextTick();
                        if (i % 10 == 0 && Bases.Available) b = Bases.Of(altar) ?? Bases.All.FirstOrDefault(x => x.Altars.Any(y => y.Entity == altar));
                    }
                    Say(b is null
                        ? $"MAPLAB altar Failed {altar} no base within 60 s (bases {(Bases.Available ? Bases.All.Count : -1)})"
                        : $"MAPLAB altar Ok {altar} base={b.Id.Value:N} altars={b.Altars.Count}");
                    break;
                }
                case "remove" or "forged":
                {
                    var id = "base:" + a[1];
                    var owner = verb == "forged" ? "some-other-mod" : Sample;
                    var marker = new MapMarkerRef(id, owner, MarkerSource.Received, default, default);
                    var r = await MapActionsLab.Submit(p, Sample, "remove-base", default, marker);
                    for (var i = 0; i < 10; i++) await Context.Scheduler.NextTick();
                    Say($"MAPLAB {verb} {r.Status} {Text(r)}");
                    break;
                }
                case "base":
                {
                    var b = Guid.TryParseExact(a[1], "N", out var g) ? Bases.Get(new BaseId(g)) : null;
                    Say(b is null ? "MAPLAB base gone" : $"MAPLAB base there altars={b.Altars.Count}");
                    break;
                }
                default:
                    Say($"MAPLAB {verb} unknown");
                    break;
            }
        }
        catch (Exception e)
        {
            Say($"MAPLAB {verb} Error {e.GetType().Name}: {e.Message}");
        }
    }

    private static string Text(MapActionResult r) => (r.Ok ? r.Message : r.Reason) ?? "-";
}
