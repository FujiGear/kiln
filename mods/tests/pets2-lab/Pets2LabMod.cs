// SPDX-License-Identifier: MIT
// PETS-2's bot lab (dev.32): a lab bot (tools/labbot) owns this mod's pets on a dedicated lab server, no game client; a
// second lab peer stands in for the bot's Kiln game on kiln:pets (labbot-test's standin), so the owner's view and the
// command path run on the wire. This mod defines the pets and records what Kiln.Pets did; admin commands the lab script
// runs as the bot (bot.command("p2 ...")):
//   p2 hello                     capabilities
//   p2 grant <hound|lying|minded|cat> a record of pets2-lab:<kind> for the caller (cat: a black cat, PETS-4's small pet)
//   p2 tame <dx> <dz>            a wild dog at the caller + (dx, dz), its taming progress written to its required steps (the
//                                game's farm transformation, lab only), then Pets.Adopt as the caller's pets2-lab:dog
//   p2 lethal <pet> <attacker>   a lethal engine hit on the pet's body from that creature (an unowned enemy)
//   p2 hit <pet> <amount>        an engine hit on the pet's decorative body (it must take nothing)
//   p2 state                     the caller's pets as an evidence line
// Policy of this lab mod (the mods' choice the command path asks): a game's Release command is refused (RefusedByMod).
// Evidence: kiln/data/pets2-lab/p2.jsonl (kind, wall and game seconds, the step).
using System.Diagnostics;
using System.Globalization;
using System.Numerics;
using System.Text.Json.Nodes;
using Kiln;

namespace Pets2Lab;

public sealed class Pets2LabMod : Mod
{
    internal const string Me = "pets2-lab";
    private StreamWriter? _out;
    private readonly object _gate = new();
    private readonly Stopwatch _wall = Stopwatch.StartNew();
    private double _game;
    private ulong _step;
    private readonly List<EventSubscription> _subs = [];
    private readonly List<EntityId> _spawned = [];
    private static int _stateOffset = -2, _inputSize;
    internal long BrainTicks, BrainPetTicks, BrainMoves;
    internal string BrainLastOrder = "";

    public override void OnLoad()
    {
        Directory.CreateDirectory(Context.DataDirectory);
        _out = new StreamWriter(Path.Combine(Context.DataDirectory, "p2.jsonl"), append: false) { AutoFlush = true };
        Context.Tick.Pre += OnPre;
        // the pets: a hound (Kiln's safe defaults), a hound left lying when downed, a wild dog (adopted), a cat, a brain pet
        Define(new PetDefinition { Id = $"{Me}:hound", Creature = "game:enemy_wildbeast_wolf_earlygame", DisplayName = "Hound" });
        Define(new PetDefinition
        {
            Id = $"{Me}:lying", Creature = "game:enemy_wildbeast_wolf_earlygame", DisplayName = "Lying hound",
            Downed = new PetDownedPolicy { Outcome = PetDownedOutcome.Body },
        });
        Define(new PetDefinition { Id = $"{Me}:dog", Creature = "game:animal_wildlife_dog_05_white_ag2", DisplayName = "Dog" });
        // PETS-4's small pet: a cat (0.35 x 0.8 m), whose measured clearance walks it under low ceilings and through 1 m gaps
        Define(new PetDefinition { Id = $"{Me}:cat", Creature = "game:animal_wildlife_cat_01_black_ag2", DisplayName = "Cat" });
        var minded = Blocks.Define("minded", new CreatureBlock { Body = Bodies.Vukah, Behaviour = Behaviours.None with { Brain = () => new LabBrain(this) } });
        Blocks.Define("minded-pet", new PetBlock
        {
            Creature = (BlockHandle<CreatureBlock>)minded, Name = "Minded", Movement = new PetMovementPolicy { Mode = PetMovementMode.Brain },
        });
        _subs.Add(Events.On<PetChangeEvent>(e =>
        {
            var c = e.Change;
            var o = new JsonObject
            {
                ["ev"] = e.GetType().Name, ["pet"] = Short(e.Pet), ["def"] = c.After.Definition, ["cause"] = c.Cause.ToString(), ["op"] = c.OperationId.ToString(),
                ["life"] = c.After.Life.ToString(), ["presence"] = c.After.Presence.ToString(), ["order"] = c.After.RequestedOrder.ToString(),
                ["body"] = c.After.Body.Id.Value, ["downedBody"] = c.After.DownedBody.Id.Value, ["health"] = c.After.Health, ["max"] = c.After.HealthMax,
                ["rev"] = c.After.StateRevision,
            };
            if (c.After.RecoveryAnchor is { } a) o["anchor"] = Pos(a);
            if (!c.After.Body.IsNone && World.Position(c.After.Body.Id) is { } bp) o["bodyAt"] = Pos(bp);
            Write("pet", o);
        }));
        _subs.Add(Events.On<PetControlChangedEvent>(e => Write("lease", new JsonObject
        {
            ["pet"] = Short(e.Pet), ["lease"] = e.After.Lease.Value, ["role"] = e.After.RequestedRole.ToString(), ["effective"] = e.After.EffectiveRole.ToString(),
            ["state"] = e.After.State.ToString(), ["result"] = e.After.Result.ToString(), ["before"] = e.Before?.State.ToString(),
        })));
        _subs.Add(Events.On<PetCommandRequestedEvent>(e =>
        {
            // this lab mod's rule for orders from a player's game: no release from the HUD
            if (e.Command.Kind == PetCommandKind.Release)
            {
                e.Cancel();
                e.Reason = "lab: no release from a game";
            }
            Write("command", new JsonObject
            {
                ["pet"] = Short(e.Command.Pet), ["cmd"] = e.Command.Kind.ToString(), ["op"] = e.Command.OperationId.ToString(), ["player"] = e.Player.Entity.Id.Value,
                ["known"] = e.Pet is not null, ["canceled"] = e.Canceled,
            });
        }));
        Write("load", new JsonObject { ["step"] = 0 });
        Log.Info($"{Me}: loaded; evidence in p2.jsonl");
    }

    public override void OnUnload()
    {
        Context.Tick.Pre -= OnPre;
        foreach (var s in _subs) s.Dispose();
        foreach (var e in _spawned)
            try { Spawn.Destroy(e); } catch (Exception) { }
        lock (_gate)
        {
            _out?.Dispose();
            _out = null;
        }
    }

    private void Define(PetDefinition d)
    {
        var r = Pets.Define(d);
        Write("define", new JsonObject { ["id"] = d.Id, ["ok"] = r.Ok, ["reason"] = r.Reason });
    }

    internal void Write(string kind, JsonObject o)
    {
        o["kind"] = kind;
        o["wall"] = R(_wall.Elapsed.TotalSeconds);
        o["game"] = R(_game);
        o["step"] = _step;
        lock (_gate) _out?.WriteLine(o.ToJsonString());
    }

    private void OnPre(in TickInfo t)
    {
        _game += t.ClockDelta / 60.0;
        _step = t.Step;
        if (_step % 6 != 0) return;
        try { Trace(); }
        catch (Exception e) { Write("error", new JsonObject { ["where"] = "trace", ["error"] = e.Message }); }
    }

    // every pet of every player in game: body and decorative body positions, the decorative body's animation state
    private void Trace()
    {
        var rows = new JsonArray();
        foreach (var p in Players.All)
        {
            if (!p.InGame) continue;
            var key = CharacterData.KeyOf(p.Entity);
            if (key.IsNone || key.IsAccountOnly) continue;
            IReadOnlyList<PetSnapshot> pets;
            try { pets = Pets.Of(key); }
            catch (Exception) { continue; }
            foreach (var s in pets)
            {
                if (s.Body.IsNone && s.DownedBody.IsNone) continue;
                var o = new JsonObject { ["pet"] = Short(s.Id), ["def"] = s.Definition, ["owner"] = p.Entity.Value, ["order"] = s.RequestedOrder.ToString() };
                if (World.Position(p.Entity) is { } op) o["ownerAt"] = Pos(op);
                if (!s.Body.IsNone && World.Position(s.Body.Id) is { } bp) o["bodyAt"] = Pos(bp);
                if (!s.DownedBody.IsNone) Decor(o, s.DownedBody.Id);
                rows.Add(o);
            }
        }
        if (rows.Count > 0) Write("trace", new JsonObject { ["pets"] = rows, ["brainTicks"] = BrainTicks, ["brainPetTicks"] = BrainPetTicks, ["brainMoves"] = BrainMoves, ["brainOrder"] = BrainLastOrder });
    }

    private static void Decor(JsonObject o, EntityId d)
    {
        o["decor"] = d.Value;
        o["decorExists"] = World.Exists(d);
        if (World.Position(d) is { } dp) o["decorAt"] = Pos(dp);
        if (Combat.TryGetHealth(d, out var h)) o["decorHealth"] = h.ToString();
        try { o["decorFaction"] = Creatures.Of(d).Faction.ToString(); } catch (Exception) { }
        if (AnimState(d) is { } st) o["decorAnimState"] = $"0x{st:x8}";
    }

    // ActorInput.defaultAnimationStateId, read back (the offset from the game's reflection, as Kiln.Pets writes it)
    private static uint? AnimState(EntityId e)
    {
        if (_stateOffset == -2)
        {
            _stateOffset = -1;
            try
            {
                var t = Content.Templates.Get("Enemy_Vukah_Melee");
                long A(string path) => t?.GetJson(path)?["address"]?.GetValue<long>() ?? -1;
                var at = A("ActorInput");
                var f = A("ActorInput.defaultAnimationStateId");
                if (at > 0 && f >= at) _stateOffset = (int)(f - at);   // the field is at +0 on this build
            }
            catch (Exception) { }
        }
        if (_stateOffset < 0 || World.ReadBytes(e, "ActorInput") is not { } b || b.Length < _stateOffset + 4) return null;
        _inputSize = b.Length;
        return BitConverter.ToUInt32(b, _stateOffset);
    }

    // ---- commands ----

    private static (EntityId Who, CharacterKey Key) Caller(CommandContext c)
    {
        if (c.Source.Player.IsNone) throw new CommandException("only a player in the world");
        var key = CharacterData.KeyOf(c.Source.Player);
        if (key.IsNone || key.IsAccountOnly) throw new CommandException("the caller's character is not known");
        return (c.Source.Player, key);
    }

    private static PetSnapshot PetOf(CharacterKey key, string prefix) =>
        Pets.Of(key).FirstOrDefault(p => p.Id.ToString().StartsWith(prefix, StringComparison.Ordinal)) ?? throw new CommandException($"no pet {prefix}");

    [Command("p2 hello", Description = "is the PETS-2 lab mod there", Permission = CommandPermission.Admin)]
    private void Hello(CommandContext c) => c.Reply(new JsonObject
    {
        ["mod"] = Me, ["records"] = Capabilities.Is("pets.records"), ["summon"] = Capabilities.Is("pets.summon"), ["downed"] = Capabilities.Is("pets.downed"),
        ["commands"] = Capabilities.Is("pets.commands"), ["hud"] = Capabilities.Is("pets.hud.server"),
        ["defs"] = new JsonArray(Pets.Definitions.Where(d => d.Id.StartsWith(Me + ":", StringComparison.Ordinal)).Select(d => (JsonNode)d.Id).ToArray()),
        ["why"] = $"summon: {Capabilities.Why("pets.summon")}; downed: {Capabilities.Why("pets.downed")}; commands: {Capabilities.Why("pets.commands")}",
    }.ToJsonString());

    [Command("p2 grant", Description = "a record of pets2-lab:<kind> for the caller", Permission = CommandPermission.Admin)]
    private async Task Grant(CommandContext c, string kind)
    {
        var (_, key) = Caller(c);
        var def = kind == "minded" ? $"{Me}:minded-pet" : $"{Me}:{kind}";
        var r = await Pets.Grant(key, def, PetRequest.New());
        Write("grant", new JsonObject { ["def"] = def, ["ok"] = r.Ok, ["reason"] = r.Reason, ["pet"] = r.Pet?.Id.ToString() });
        c.Reply(new JsonObject { ["ok"] = r.Ok, ["reason"] = r.Reason, ["pet"] = r.Pet?.Id.ToString() }.ToJsonString());
    }

    [Command("p2 lethal", Description = "a lethal engine hit on the pet's body from a creature", Permission = CommandPermission.Admin)]
    private void Lethal(CommandContext c, string pet, string attacker)
    {
        var (_, key) = Caller(c);
        var p = PetOf(key, pet);
        if (p.Body.IsNone) throw new CommandException("the pet has no body");
        var body = p.Body.Id;
        var task = Combat.Damage(body, 1_000_000, new EntityId(uint.Parse(attacker, CultureInfo.InvariantCulture)));
        _ = Finish();
        c.Reply(new JsonObject { ["body"] = body.Value }.ToJsonString());

        async Task Finish()
        {
            var h = await task;
            Write("lethal", new JsonObject { ["pet"] = Short(p.Id), ["body"] = body.Value, ["state"] = h.State.ToString(), ["before"] = h.HealthBefore, ["after"] = h.HealthAfter });
        }
    }

    [Command("p2 hit", Description = "an engine hit on the pet's decorative body", Permission = CommandPermission.Admin)]
    private void Hit(CommandContext c, string pet, int amount)
    {
        var (who, key) = Caller(c);
        var p = PetOf(key, pet);
        if (p.DownedBody.IsNone) throw new CommandException("the pet has no decorative body");
        var d = p.DownedBody.Id;
        Combat.TryGetHealth(d, out var before);
        var task = Combat.Damage(d, amount, who);
        _ = Finish();
        c.Reply(new JsonObject { ["decor"] = d.Value }.ToJsonString());

        async Task Finish()
        {
            var h = await task;
            Combat.TryGetHealth(d, out var after);
            Write("hit", new JsonObject
            {
                ["pet"] = Short(p.Id), ["decor"] = d.Value, ["state"] = h.State.ToString(), ["hitBefore"] = h.HealthBefore, ["hitAfter"] = h.HealthAfter,
                ["before"] = before.ToString(), ["after"] = after.ToString(), ["exists"] = World.Exists(d),
            });
        }
    }

    [Command("p2 state", Description = "the caller's pets as an evidence line", Permission = CommandPermission.Admin)]
    private void State(CommandContext c)
    {
        var (who, key) = Caller(c);
        var arr = new JsonArray();
        foreach (var p in Pets.Of(key))
        {
            var o = new JsonObject
            {
                ["pet"] = Short(p.Id), ["id"] = p.Id.ToString(), ["def"] = p.Definition, ["life"] = p.Life.ToString(), ["presence"] = p.Presence.ToString(),
                ["order"] = p.RequestedOrder.ToString(), ["body"] = p.Body.Id.Value, ["health"] = p.Health, ["max"] = p.HealthMax, ["rev"] = p.StateRevision,
            };
            if (!p.Body.IsNone && World.Position(p.Body.Id) is { } bp) o["bodyAt"] = Pos(bp);
            if (!p.Body.IsNone)
                try { o["faction"] = Creatures.Of(p.Body.Id).Faction.ToString(); } catch (Exception) { }
            if (p.RecoveryAnchor is { } a) o["anchor"] = Pos(a);
            if (!p.DownedBody.IsNone) Decor(o, p.DownedBody.Id);
            arr.Add(o);
        }
        var seq = ++_stateSeq;
        Write("state", new JsonObject { ["seq"] = seq, ["owner"] = who.Value, ["ownerAt"] = World.Position(who) is { } at ? Pos(at) : null, ["pets"] = arr, ["inputSize"] = _inputSize });
        c.Reply(new JsonObject { ["stateSeq"] = seq }.ToJsonString());
    }

    private long _stateSeq;

    [Command("p2 tame", Description = "a wild dog beside the caller, tamed by the game's own farm transformation (lab), then adopted", Permission = CommandPermission.Admin)]
    private void Tame(CommandContext c, double dx, double dz)
    {
        var (who, _) = Caller(c);
        var at = World.Position(who) ?? throw new CommandException("the caller has no position");
        var template = Creatures.Templates.FirstOrDefault(t => string.Equals(t.Name, "Animal_Wildlife_Dog_05_white_AG2", StringComparison.OrdinalIgnoreCase))
                       ?? throw new CommandException("no Animal_Wildlife_Dog_05_white_AG2 on this build");
        var r = Spawn.TryEntity(template.Id, new WorldPosition(at.X + dx, at.Y + 0.5, at.Z + dz), 0, new SpawnOptions { Tag = Me, Flags = SpawnFlags.Transient });
        if (!r.Ok) throw new CommandException($"no dog: {r.Reason}");
        var dog = r.Entity.Id;
        _spawned.Add(dog);
        _ = Finish();
        c.Reply(new JsonObject { ["dog"] = dog.Value }.ToJsonString());

        async Task Finish()
        {
            var o = new JsonObject { ["dog"] = dog.Value };
            await Context.Scheduler.NextTick();
            foreach (var comp in new[] { "Health", "NetworkHealth", "DynamicWildlife", "Actor", "ActorInput", "SteeringAgent", "Animal", "AnimalSaved", "DynamicEnemy01BehaviorState" })
                o["has" + comp] = World.Has(dog, comp);
            try
            {
                NativeTamingState? s = null;
                for (var i = 0; i < 300 && (s = NativeTaming.Read(dog)) is null; i++) await Context.Scheduler.NextTick();
                o["read"] = s is not null;
                if (s is not null)
                {
                    o["tameable"] = s.Tameable;
                    o["required"] = s.Required;
                    o["progressBefore"] = s.Progress;
                    o["rawState"] = s.RawState;
                    // lab only: the game's progress byte set to its required steps; the farm transformer does the rest
                    World.WriteRaw(dog, "DynamicWildlife", 0x8e, (byte)Math.Max(1, s.Required));
                    for (var i = 0; i < 600 && !World.Has(dog, "IsTame"); i++) await Context.Scheduler.NextTick();
                }
                o["isTame"] = World.Has(dog, "IsTame");
                try { o["faction"] = Creatures.Of(dog).Faction.ToString(); } catch (Exception x) { o["faction"] = x.Message; }
                if (Combat.TryGetHealth(dog, out var hp)) o["health"] = hp.ToString();
                var adopted = await Pets.Adopt(PlayerRef.Of(who), $"{Me}:dog", EntityRef.Of(dog), PetRequest.New(), new PetAdoptOptions { Summon = false });
                o["adoptOk"] = adopted.Ok;
                o["adoptReason"] = adopted.Reason;
                o["pet"] = adopted.Pet?.Id.ToString();
                o["dogGone"] = !World.Exists(dog);
            }
            catch (Exception e) { o["error"] = e.ToString(); }
            Write("tame", o);
        }
    }

    internal static string Short(PetId p) => p.ToString()[..8];
    internal static JsonArray Pos(WorldPosition p) => [R(p.X), R(p.Y), R(p.Z)];
    internal static double R(double v) => Math.Round(v, 3);
}

/// <summary>The brain of the lab's own creature (a creature block): as a pet it follows its owner its own way (to 3 m,
/// running past 10 m), stands while it stays; as a wild creature it stands.</summary>
internal sealed class LabBrain(Pets2LabMod mod) : NpcBrain
{
    public override void Tick(NpcControl npc)
    {
        mod.BrainTicks++;
        if (npc.Pet is not { } pet) { npc.Stop(); return; }
        mod.BrainPetTicks++;
        mod.BrainLastOrder = pet.RequestedOrder.ToString();
        if (pet.RequestedOrder == PetOrder.Stay || !World.TryGetPosition(npc.PetOwner, out var owner) || npc.Position is not { } at)
        {
            npc.Stop();
            return;
        }
        var d = at.DistanceTo(owner);
        if (d > 3)
        {
            npc.MoveTo(owner, run: d > 10);
            mod.BrainMoves++;
        }
        else npc.Stop();
    }
}
