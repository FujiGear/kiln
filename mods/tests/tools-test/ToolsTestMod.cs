// SPDX-License-Identifier: MIT
// Lab servers only: one building-tool family stroked by a lab bot player, end to end through kiln.tools' impact binding
// (the game's TerraformImpact with the family's program, the whole-brush building-area guard, the terrain filter or the
// paid Add, the game's own permissions and undo). A bot has no client: its build cursor is what this mod writes into its
// PlayerInput (fromClient.cursorInput.primaryTransform), and its stroke is the brush's own sequence started with the brush as
// the used item, as a hand use starts it (kiln.abilities' item_use, the call Abilities.UseItem makes for a consumable).
// The lab script (tools/labbot) spawns the bot, gives it the brush and the pool's item, and runs `tt` as the bot. The
// standard lab save has no base, so `tt altar` spawns one (fine on server 26430253; server 27054986 ends ~50 ms after a
// spawned Flame Altar's zone appears, with or without this mod's family: SmallDynamicArray is out of elements 16).
using System.Globalization;
using System.Reflection;
using Kiln;

namespace ToolsTest;

public sealed class ToolsTestMod : Mod
{
    private const string Id = "tools-test";
    private const string PoolKey = "tt-pool", BrushKey = "tt-brush", ToolKey = "tt-tool";
    internal const string PoolItem = "Build_TerrainMaterial_T1_Rubble";  // cell 8, 16 voxels an item (the Rubble Tool's first)
    private static readonly string[] Caps = ["tools.actions", "tools.actions.remove", "tools.actions.add", "tools.build_area"];

    private void L(string m) => Context.Log.Info("tt: " + m);

    public override void OnLoad()
    {
        Commands.Register("tt", OnCommand, usage: "status | altar x y z [kept] | place x y z | stroke remove|add dx dy dz");
        // a control run: kiln/data/tools-test/noblocks keeps the family out (the altar and the bot alone)
        if (File.Exists(Path.Combine(Context.DataDirectory, "noblocks")))
        {
            L("no blocks (control run)");
            _ = Status();
            return;
        }
        Blocks.Define(PoolKey, new ToolMaterialPoolBlock
        {
            Name = "Lab rubble",
            Entries = new[] { new ToolMaterialPoolEntry(PoolItem, 8, 16) },
        });
        Blocks.Define(BrushKey, new TerrainBrushBlock { Name = "Lab brush", Radius = 1.5 });
        // every terrain cell may be removed: the stroke shows the binding and the game's own hardness, not a material list
        var cells = Enumerable.Range(1, 127).Select(c => (byte)c).ToArray();
        var tool = Blocks.Define(ToolKey, new BuildingToolBlock
        {
            Name = "Lab tool",
            MaterialPool = PoolKey,
            Brushes = new PartRef<TerrainBrushBlock>[] { BrushKey },
            Primary = new TerrainToolAction { Mode = TerrainToolMode.Remove, RemoveMaterials = cells, TerrainOnly = true },
            Secondary = new TerrainToolAction { Mode = TerrainToolMode.Add },
        });
        L($"defined: tool {tool}, brush item {BrushItem}, primary sequence {Sequence("primary")}, secondary {Sequence("secondary")}");
        _ = Status();
    }

    internal static string BrushItem => $"{Id}.{BrushKey}";
    private static Guid Sequence(string action) => BlockIds.Derive(Id, "sequence", $"{ToolKey}.{action}");

    private async Task Status()
    {
        for (var i = 0; i < 24 * 600 && !Content.Ready; i++) await Context.Scheduler.NextTick();
        for (var i = 0; i < 240; i++) await Context.Scheduler.NextTick();
        L("status at start: " + CapsLine());
    }

    private static string CapsLine() => string.Join("; ", Caps.Select(c => Capabilities.Get(c)).Select(c =>
        $"{c.Name} {c.State} {c.Reason}{(string.IsNullOrEmpty(c.ReasonText) ? "" : ": " + c.ReasonText)}"));

    private void OnCommand(CommandContext ctx)
    {
        var what = ctx.Count > 0 ? ctx.Args[0] : "status";
        try
        {
            var p = ctx.Source.Player;
            switch (what)
            {
                case "status":
                    ctx.Reply(CapsLine());
                    L("status: " + CapsLine() + "; " + Counters() + "; bases " + BasesLine());
                    break;
                case "place" when ctx.Count >= 4 && ctx.Source.IsPlayer:
                {
                    var to = new WorldPosition(D(ctx, 1), D(ctx, 2), D(ctx, 3));
                    ctx.Reply($"placing at {to}");
                    _ = Place(p, to);
                    break;
                }
                case "altar" when ctx.Count >= 4:
                {
                    var at = new WorldPosition(D(ctx, 1), D(ctx, 2), D(ctx, 3));
                    var kept = ctx.Count > 4 && ctx.Args[4] == "kept";
                    ctx.Reply($"a Flame Altar at {at}{(kept ? ", kept" : ", transient")}");
                    _ = Altar(at, kept);
                    break;
                }
                case "stroke" when ctx.Count >= 5 && ctx.Source.IsPlayer && ctx.Args[1] is "remove" or "add":
                {
                    var add = ctx.Args[1] == "add";
                    var at = World.Position(p) ?? throw new InvalidOperationException("the bot has no position");
                    var cursor = new WorldPosition(at.X + D(ctx, 2), at.Y + D(ctx, 3), at.Z + D(ctx, 4));
                    ctx.Reply($"stroke {ctx.Args[1]} at {cursor}");
                    _ = Stroke(p, add, cursor);
                    break;
                }
                default:
                    ctx.Reply("tt status | altar x y z [kept] | place x y z | stroke remove|add dx dy dz (as a player)");
                    break;
            }
        }
        catch (Exception e)
        {
            ctx.Reply("tt: " + e.Message);
            L($"{what} failed: {e}");
        }
    }

    // A Flame Altar spawned now (transient: gone at the restart; base-rules-test's way, a lab save may have no base): the
    // game's base programs give it a build zone, the base area the binding's whole-brush guard admits a stroke in.
    private async Task Altar(WorldPosition at, bool kept)
    {
        try
        {
            var altar = await Spawn.Entity("Home_Base_FlameAltar", at, 0, kept ? null : new SpawnOptions { Flags = SpawnFlags.Transient });
            await Context.Scheduler.NextTick();
            PlayerBase? zone = null;
            for (var i = 0; i < 30 * 60 && (zone is null || zone.Half.X <= 0); i++)
            {
                zone = Build.Bases.FirstOrDefault(b => b.Altar == altar);
                await Context.Scheduler.NextTick();
            }
            L($"altar {altar} at {at}{(kept ? " (kept)" : " (transient)")}: zone {(zone is null ? "none" : $"centre {zone.Center} half {zone.Half}")}; bases {BasesLine()}");
        }
        catch (Exception e)
        {
            L($"altar failed: {e}");
        }
    }

    private async Task Place(EntityId player, WorldPosition to)
    {
        try
        {
            var r = await Teleport.To(player, to, new TeleportOptions { FindGround = true });
            await Context.Scheduler.NextTick();
            L($"place {to}: {r.Status} at {World.Position(player)}");
        }
        catch (Exception e)
        {
            L($"place failed: {e}");
        }
    }

    private static double D(CommandContext ctx, int i) => double.Parse(ctx.Args[i], CultureInfo.InvariantCulture);

    private async Task Stroke(EntityId player, bool add, WorldPosition cursor)
    {
        var name = add ? "add" : "remove";
        try
        {
            // the bot's build cursor, as its client would report it: the primary transform at the cursor
            static long Fixed(double metres) => (long)Math.Round(metres * 4294967296.0);
            const string at = "fromClient.cursorInput.primaryTransform";
            var writes = new (string Path, object Value)[]
            {
                ($"{at}.position.x", Fixed(cursor.X)), ($"{at}.position.y", Fixed(cursor.Y)), ($"{at}.position.z", Fixed(cursor.Z)),
                ($"{at}.orientation.x", 0f), ($"{at}.orientation.y", 0f), ($"{at}.orientation.z", 0f), ($"{at}.orientation.w", 1f),
                ($"{at}.scale.x", 1f), ($"{at}.scale.y", 1f), ($"{at}.scale.z", 1f),
            };  // a bot's cursor flags stay clear: no client reports any
            foreach (var (path, value) in writes)
            {
                var r = await World.WriteField(player, "PlayerInput", path, value);
                await Context.Scheduler.NextTick();
                if (r.Status is not (WorldWriteStatus.Written or WorldWriteStatus.Unchanged)) { L($"stroke {name}: cursor write {path} {r.Status} {r}"); return; }
            }
            var inv = Items.Read(player) ?? throw new InvalidOperationException("no inventory");
            var brush = Content.Items.Get(BrushItem) ?? throw new InvalidOperationException($"no item {BrushItem}");
            var slot = inv.Slots.FirstOrDefault(s => !s.IsEmpty && s.Item.Value == brush.Id)
                       ?? throw new InvalidOperationException($"the bot holds no {BrushItem}");
            var before = Count(player, PoolItem);
            var counters = Counters();
            var result = Use(player, slot.Slot, slot.Item, Sequence(add ? "secondary" : "primary"));
            L($"stroke {name} at {cursor} (bot at {World.Position(player)}, cursor reads {CursorOf(player)}): use {result}, " +
              $"{PoolItem} x{before}; {counters}");
            for (var i = 0; i < 90; i++) await Context.Scheduler.NextTick();
            L($"after {name}: {PoolItem} x{Count(player, PoolItem)} (was {before}); {Counters()}; {CapsLine()}");
        }
        catch (Exception e)
        {
            L($"stroke {name} failed: {e}");
        }
    }

    // The game's base build zones (Kiln.Build), what the binding's whole-brush guard checks a stroke against.
    private static string BasesLine()
    {
        try
        {
            return string.Join(" | ", Build.Bases.Select(b => $"altar {b.Altar} at {b.Center} half {b.Half}{(b.Abandoned ? " abandoned" : "")}"));
        }
        catch (Exception e)
        {
            return "unreadable: " + e.Message;
        }
    }

    // The bot's PlayerInput.fromClient.cursorInput.primaryTransform.position, read back through the build's reflection.
    private static string CursorOf(EntityId player)
    {
        try
        {
            var input = GameTypes.Find("keen::ecs::PlayerInput") ?? throw new InvalidOperationException("no PlayerInput type");
            var from = input.Field("fromClient") ?? throw new InvalidOperationException("no fromClient");
            var cursor = from.Type.Field("cursorInput") ?? throw new InvalidOperationException("no cursorInput");
            var primary = cursor.Type.Field("primaryTransform") ?? throw new InvalidOperationException("no primaryTransform");
            var at = from.Offset + cursor.Offset + primary.Offset;
            var bytes = World.ReadBytes(player, "PlayerInput") ?? throw new InvalidOperationException("no PlayerInput");
            double M(int i) => BitConverter.ToInt64(bytes, at + 8 * i) / 4294967296.0;
            return $"({M(0):0.0}, {M(1):0.0}, {M(2):0.0}) at +0x{at:x}";
        }
        catch (Exception e)
        {
            return "unreadable: " + e.Message;
        }
    }

    // kiln.tools' status (KilnToolsStatus): strokes the binding passed to the game and refused, through the service table
    // (Kiln.Api's internal Services.Get: a lab diagnostic, no API a mod has).
    private static unsafe string Counters()
    {
        try
        {
            var services = typeof(Capabilities).Assembly.GetType("Kiln.Services") ?? throw new InvalidOperationException("no Services");
            var get = services.GetMethod("Get", BindingFlags.Public | BindingFlags.Static)!.MakeGenericMethod(typeof(long));
            var table = (nint*)Pointer.Unbox(get.Invoke(null, ["kiln.tools", 1u])!);
            if (table == null) return "kiln.tools absent";
            var status = (delegate* unmanaged[Cdecl]<ToolsStatus*, int>)table[1];
            ToolsStatus st = default;
            st.Size = (uint)sizeof(ToolsStatus);
            var rc = status(&st);
            return $"binding: rc {rc}, dispatched {st.Dispatched}, refused {st.Refused}, families {st.Registrations}";
        }
        catch (Exception e)
        {
            return "counters unreadable: " + e.Message;
        }
    }

    [System.Runtime.InteropServices.StructLayout(System.Runtime.InteropServices.LayoutKind.Sequential)]
    private struct ToolsStatus
    {
        public uint Size;
        public byte Actions, Session, Reserved0, Reserved1;
        public uint Reason, Registrations;
        public ulong Dispatched, Refused;
    }

    private static int Count(EntityId player, string item)
    {
        var id = Content.Items.Get(item)?.Id;
        return Items.Read(player)?.Slots.Where(s => !s.IsEmpty && s.Item.Value == id).Sum(s => s.Count) ?? -1;
    }

    // kiln.abilities' item_use with the brush's own tool sequence: Abilities.UseItem takes consumables only, so the lab
    // calls the internal helper it uses (UseResolved: no cost item; the tool sequence consumes nothing).
    private static ItemUseResult Use(EntityId player, SlotId slot, ItemId item, Guid sequence)
    {
        const BindingFlags flags = BindingFlags.NonPublic | BindingFlags.Static;
        var t = typeof(Abilities);
        var table = t.GetMethod("ItemUseTable", flags)!.Invoke(null, ["tools-test"]);
        return (ItemUseResult)t.GetMethod("UseResolved", flags)!.Invoke(null, [table, player, slot, item, sequence, false, false])!;
    }
}
