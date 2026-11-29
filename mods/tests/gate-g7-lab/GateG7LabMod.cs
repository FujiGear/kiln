// SPDX-License-Identifier: MIT
// G7's lab probe (dev.32 round 3): creatureState and petState through the Gate on a dedicated lab server, driven by a lab bot
// player (tools/labbot, never a game client) with the command g7:
//   g7 hold     a held min health on the bot under a creature's hits: a wolf spawned next to it, the engine's hits with the
//               wolf as attacker (Combat.Damage) and the wolf's own AI; health after each step and the field's journal (the
//               game's changes, coalesced);
//   g7 once     once writes read back (stamina, a creature's scale), the old API's write journaled under this mod
//               (Combat.SetHealth), invulnerable pinned (a hit dropped), then released;
//   g7 refund write|read   petState taming.heldRefunds of a fixed record (as Kiln.Taming writes a mod's held refunds),
//               saved with the world by the Gate and read back after a restart;
//   g7 tame     the creatures registry's taming fields: tameable false on a dog (accepted), true on a fish (refused: the game
//               cannot tame it), favoriteBait of the dog to the cat bait (accepted) and to a rock (refused), reverted.
// Every result is a 'gate-g7: PASS|FAIL|INFO ...' line in kiln.log and the command's reply.
using Kiln;
using Kiln.Registry;
using DataRegistry = Kiln.Registry.Registries;

namespace GateG7Lab;

public sealed class GateG7LabMod : Mod
{
    private static readonly Guid RefundRecord = new("6a7e0000-0000-4000-8000-0000000000a7");
    private readonly List<EntityId> _spawned = new();

    public override void OnLoad()
    {
        Log.Info("gate-g7: loaded; commands g7 hold | once | refund write | refund read | tame | pet grant | pet read");
        try
        {
            var d = Pets.Define(new PetDefinition { Id = "gate-g7-lab:hound", Creature = "game:animal_wildlife_dog_05_white_ag2" });
            Log.Info($"gate-g7: INFO pet definition gate-g7-lab:hound: {(d.Ok ? "defined" : d.Reason)}");
        }
        catch (Exception e) { Log.Info($"gate-g7: INFO no pet definition: {e.Message}"); }
        Commands.Register("g7", ctx =>
        {
            var what = ctx.Count > 0 ? ctx.Args[0].ToLowerInvariant() : "help";
            var arg = ctx.Count > 1 ? ctx.Args[1].ToLowerInvariant() : "";
            var p = ctx.Source.IsPlayer ? ctx.Source.Player : EntityId.None;
            if (p.IsNone && what is "hold" or "once" or "pet") { ctx.Reply("players only"); return; }
            _ = what switch
            {
                "hold" => Run("hold", () => Hold(p)),
                "once" => Run("once", () => Once(p)),
                "refund" => Run("refund", () => Refund(arg)),
                "tame" => Run("tame", Tame),
                "pet" => Run("pet", () => Pet(p, arg)),
                _ => Task.CompletedTask,
            };
            ctx.Reply($"g7 {what} {arg}: started");
        }, CommandPermission.Everyone, "hold|once|refund write|refund read|tame", "G7's lab probe");
    }

    public override void OnUnload()
    {
        foreach (var e in _spawned)
            try { Spawn.Destroy(e); } catch { }
    }

    private void Info(string s) => Log.Info("gate-g7: INFO " + s);
    private void Check(bool ok, string s) => Log.Info($"gate-g7: {(ok ? "PASS" : "FAIL")} {s}");

    private async Task Run(string name, Func<Task> body)
    {
        try { await body(); }
        catch (Exception e) { Log.Info($"gate-g7: FAIL {name} threw: {e.GetType().Name}: {e.Message}"); }
        Log.Info($"gate-g7: DONE {name}");
    }

    private async Task Steps(int n)
    {
        for (var i = 0; i < n; i++) await Context.Scheduler.NextTick();
    }

    private static int HealthOf(EntityId e) => Combat.GetHealth(e)?.Current ?? -1;

    // a creature that attacks: the early-game wolf, else a Vukah melee (both spawn on a lab server)
    private async Task<EntityId> Creature(WorldPosition at)
    {
        foreach (var t in new[] { "Enemy_Wildbeast_Wolf_earlygame", "Enemy_Vukah_Melee" })
        {
            try
            {
                var e = await Spawn.Entity(t, at);
                if (!e.IsNone) { Info($"spawned {t}"); return e; }
            }
            catch (SpawnException ex) { Info($"{t}: {ex.Message}"); }
        }
        return EntityId.None;
    }

    // ---- a held min health under a creature's hits ----
    private async Task Hold(EntityId p)
    {
        var h = Combat.GetHealth(p) ?? throw new InvalidOperationException("the bot has no health");
        Info($"bot {p}: health {h.Current}/{h.Max}");
        var key = GateKey.Of(p);
        Combat.SetHealth(p, h.Max);  // the old API (journaled under this mod)
        await Steps(3);
        var floor = Math.Max(1, h.Max * 6 / 10);
        var hold = Gate.Hold(CreatureState.Health, key, GateHoldKind.Min, floor);
        Check(hold.Ok, $"Gate.Hold(creatureState[{key}].health, min {floor}): {hold.Reason ?? "armed"}");
        await Steps(3);
        // a wolf next to the bot: its own AI and the engine's hits with it as the attacker
        var at = Players.PositionOf(p) ?? new WorldPosition(0, 0, 0);
        var wolf = await Creature(new WorldPosition(at.X + 2, at.Y, at.Z));
        if (!wolf.IsNone) _spawned.Add(wolf);
        Info($"wolf {wolf} at 2 m");
        var hit = Math.Max(1, h.Max / 4);
        var lowest = int.MaxValue;
        for (var i = 0; i < 4; i++)
        {
            var r = await Combat.Damage(p, hit, wolf.IsNone ? default : wolf);
            var right = HealthOf(p);
            lowest = Math.Min(lowest, right);
            await Steps(2);
            var after = HealthOf(p);
            Info($"hit {i + 1} by the wolf: {r} (health then {right}, after the Gate's turn {after})");
            Check(after >= floor, $"after hit {i + 1} the hold keeps health at or above {floor}: {after}");
        }
        await Steps(150);  // the wolf's own attacks meanwhile (if its AI is ready near the bot)
        var now = HealthOf(p);
        Check(now >= floor, $"after the wolf's own time near the bot health is held at or above {floor}: {now}");
        var journal = Gate.Journal(CreatureState.Health, key);
        Info("journal: " + journal);
        Check(journal.Contains("\"game\"", StringComparison.Ordinal) && journal.Contains("gate-g7-lab", StringComparison.Ordinal),
            "the journal names this mod and the game's own changes (coalesced)");
        var report = Gate.Report().Json;
        Info("report: " + report[..Math.Min(1500, report.Length)]);
        hold.Dispose();
        await Steps(3);
        Combat.SetHealth(p, h.Max);
        foreach (var e in _spawned)
            try { Spawn.Destroy(e); } catch { }
        _spawned.Clear();
    }

    // ---- once writes, the old API's journal, invulnerable ----
    private async Task Once(EntityId p)
    {
        var key = GateKey.Of(p);
        var st = Attributes.Get(p, GameAttribute.Stamina) ?? throw new InvalidOperationException("the bot has no stamina");
        var want = Math.Max(1, (st.Max ?? st.Current) / 2);
        var t = Gate.Write(CreatureState.Attributes.Stamina, key, want);
        await Steps(3);
        var back = Gate.Read(CreatureState.Attributes.Stamina, key);
        var r = t.Result.IsCompleted ? t.Result.Result : null;
        Check(back == want || Math.Abs(back - want) <= 1, $"a once write of stamina reads back {back} (wrote {want}; result {r?.Outcome})");
        Combat.SetHealth(p, Math.Max(1, (Combat.GetHealth(p)?.Max ?? 2) - 1));  // the old API: journaled under this mod
        await Steps(3);
        var j = Gate.Journal(CreatureState.Health, key);
        Check(j.Contains("gate-g7-lab", StringComparison.Ordinal) && j.Contains("Combat.SetHealth", StringComparison.Ordinal),
            "Combat.SetHealth (the old API) is journaled under this mod: " + j[..Math.Min(400, j.Length)]);
        var pin = Gate.Hold(CreatureState.Invulnerable, key, GateHoldKind.Pin, true);
        await Steps(3);
        Check(Combat.IsInvulnerable(p), $"invulnerable pinned true: god mode on ({pin.Reason ?? "armed"})");
        var before = HealthOf(p);
        var hit = await Combat.Damage(p, 10);
        await Steps(2);
        Check(!hit.Applied && HealthOf(p) >= before, $"a hit on the pinned bot is dropped ({hit})");
        pin.Dispose();
        await Steps(3);
        Check(!Combat.IsInvulnerable(p), "released: god mode off");
        // a creature's per-entity value through the Gate's layer
        var at = Players.PositionOf(p) ?? new WorldPosition(0, 0, 0);
        var wolf = await Creature(new WorldPosition(at.X + 6, at.Y, at.Z));
        if (!wolf.IsNone)
        {
            _spawned.Add(wolf);
            var ws = Gate.Write(CreatureState.Scale, GateKey.Of(wolf), 1.5);
            await Steps(3);
            Check(Math.Abs(Gate.Read(CreatureState.Scale, GateKey.Of(wolf)) - 1.5) < 1e-4, $"a wolf's scale written once reads back 1.5 ({ws.Reason ?? "queued"})");
            Spawn.Destroy(wolf);
            _spawned.Remove(wolf);
        }
    }

    // ---- petState's held taming refunds, saved with the world ----
    private async Task Refund(string arg)
    {
        var key = GateKey.Pet(FoldKey(RefundRecord));
        var reference = $"petState[pet:{RefundRecord:D}].taming.heldRefunds";
        const string list = """[{"item":"0xb59dfc2c","taken":2,"requested":2,"kind":"StackTake","attempt":"6a7e0000-0000-4000-8000-0000000000b1","steamId":76561198000000001,"definition":"gate-g7-lab:hound","secondsLeft":3000}]""";
        if (arg == "write")
        {
            var t = Gate.Write(PetState.Taming.HeldRefunds, key, "{\"set\":" + list + "}", GateOp.Set, GateRemoval.Keep, "gate-g7-lab held refunds");
            await Steps(3);
            var back = Gate.ReadJson(reference);
            Check(back.Contains("0xb59dfc2c", StringComparison.Ordinal), $"petState held refunds written and read back ({t.Reason ?? "queued"}): {back}");
            Info("the world saves at the next autosave and at the stop");
            return;
        }
        // after the restart: the Gate's load handed the saved list back to kiln.pets' binder (a turn after the world loads)
        string got = "[]";
        for (var i = 0; i < 600 && got is "[]" or ""; i++)
        {
            try { got = Gate.ReadJson(reference); } catch (KilnUnavailableException) { }
            await Context.Scheduler.NextTick();
        }
        Check(got.Contains("0xb59dfc2c", StringComparison.Ordinal) && got.Contains("gate-g7-lab:hound", StringComparison.Ordinal),
            "after the restart the held refunds are back through the Gate save: " + got);
    }

    // ---- one pet value through petState, before and after the restart (Kiln.Pets publishes it; the roster is saved) ----
    private string PetFile => Path.Combine(Context.DataDirectory, "pet-id.txt");
    private async Task Pet(EntityId p, string arg)
    {
        Guid id;
        if (arg == "grant")
        {
            var r = await Pets.Grant(PlayerRef.Of(p), "gate-g7-lab:hound", PetRequest.New());
            Check(r.Ok && r.Pet is not null, $"Pets.Grant to the bot: {(r.Ok ? r.Pet!.Id.Value.ToString("D") : r.Reason)}");
            if (!r.Ok || r.Pet is null) return;
            id = r.Pet.Id.Value;
            Directory.CreateDirectory(Context.DataDirectory);
            File.WriteAllText(PetFile, id.ToString("D"));
        }
        else
        {
            if (!File.Exists(PetFile)) { Check(false, "no pet id kept from the first start"); return; }
            id = Guid.Parse(File.ReadAllText(PetFile).Trim());
        }
        var key = GateKey.Pet(FoldKey(id));
        int level = -1;
        for (var i = 0; i < 300 && level < 1; i++)
        {
            try { level = Gate.Read(PetState.Level, key); } catch (KilnUnavailableException) { }
            if (level < 1) await Context.Scheduler.NextTick();
        }
        var json = "";
        try { json = Gate.ReadJson($"petState[pet:{id:D}].level"); } catch (KilnUnavailableException e) { json = e.Message; }
        Check(level >= 1, $"petState[pet:{id:D}].level reads the pet's level through the Gate ({arg}): {level} ({json})");
    }

    private static ulong FoldKey(Guid record)
    {
        Span<byte> b = stackalloc byte[16];
        record.TryWriteBytes(b);
        var lo = BitConverter.ToUInt64(b[..8]);
        var hi = BitConverter.ToUInt64(b[8..]);
        var k = lo ^ unchecked(hi * 0x9E3779B97F4A7C15UL);
        return k == 0 ? 1 : k;
    }

    // ---- the creatures registry's taming fields ----
    private Task Tame()
    {
        var dog = RegistryId.Game("animal_wildlife_dog_05_white_ag2");
        var fish = RegistryId.Game("animal_wildlife_fish_small01_greenyellow");
        bool tameDog = true, tameFish = false;
        string? bait = null;
        DataRegistry.Read(view =>
        {
            tameDog = view.Creatures[dog].Tameable;
            tameFish = view.Creatures[fish].Tameable;
            bait = view.Creatures[dog].FavoriteBait?.Value;
        });
        Info($"before: dog tameable {tameDog}, bait {bait}; fish tameable {tameFish}");
        var off = DataRegistry.Change(view => view.Creatures[dog].Tameable = false);
        bool now = true;
        DataRegistry.Read(view => now = view.Creatures[dog].Tameable);
        Check(off.Result.Ok && !now, $"tameable false on the dog: accepted ({off.Result.Outcome} {off.Result.Reason})");
        off.Revert();
        var on = DataRegistry.Change(view => view.Creatures[fish].Tameable = true);
        DataRegistry.Read(view => now = view.Creatures[fish].Tameable);
        Check(!on.Result.Ok && !now && (on.Result.Reason ?? "").Contains("cannot tame", StringComparison.Ordinal),
            $"tameable true on a fish: refused ({on.Result.Outcome}: {on.Result.Reason})");
        var cat = DataRegistry.Change(view => view.Creatures[dog].FavoriteBait = RegistryId.Game("foodbait_t2_cat"));
        string? b2 = null;
        DataRegistry.Read(view => b2 = view.Creatures[dog].FavoriteBait?.Value);
        Check(cat.Result.Ok && b2 == "game:foodbait_t2_cat", $"favoriteBait of the dog to the cat bait: accepted ({cat.Result.Outcome} {cat.Result.Reason}; reads {b2})");
        cat.Revert();
        var rock = DataRegistry.Change(view => view.Creatures[dog].FavoriteBait = RegistryId.Game("animal_wildlife_fish_small01_greenyellow"));
        Check(!rock.Result.Ok && (rock.Result.Reason ?? "").Contains("not a bait", StringComparison.Ordinal),
            $"favoriteBait to a template that is no bait: refused ({rock.Result.Outcome}: {rock.Result.Reason})");
        DataRegistry.Read(view => b2 = view.Creatures[dog].FavoriteBait?.Value);
        Check(b2 == bait, $"the dog's bait is its own again: {b2}");
        return Task.CompletedTask;
    }
}
