// SPDX-License-Identifier: MIT
// Kiln.Quests test mod, the knowledge part (kiln.knowledge, Kiln.Knowledge, Journal, events). Three parts:
//  0. Before the world runs (the game's knowledge update starts with it; maps are empty until the save's load): a grant
//     submitted now waits for the first update and reads the save's value.
//  1. Always, once the world runs (no player needed): the service and its parts; GameKnowledgeResource sizes; the catalog
//     (what the game's data holds plus what Kiln's mods built at boot, read from the game's registries and the boot build's manifest,
//     never counted here; 35 NPCs, 188 quests, 406 steps on svn 1287369): every name resolves and maps back; the
//     save's load fired no change events; the world map; the
//     NPC registry's unlock state against the world knowledge; journal states of the world through the game's
//     evaluator against direct reads; world query evaluation; dialogue-line names; refusals and argument checks;
//     settings round trip; a Counter and a Flags round trip (grant / set / revoke) on world objects.
//  2. Across restarts (the persistence check), driven by <data>/state.txt:
//     run 1 grants the unlock knowledge of a locked NPC (NPC_Workshop_Bard01 unless it is unlocked already) to the
//     world and checks the map, the change event and the NpcRegistry; run 2 (after a restart) checks it is still set,
//     then revokes it and checks map, event and registry; run 3 (after another restart) checks it stayed revoked.
//     kiln/control/quests-test.reset starts over.
//  3. Always: logs every DialogueLineEvent, KnowledgeRequestEvent and DialogueKnowledgeEvent (client checklist K3, K4).
//     kiln/control/quests-test.live with a player in game: grants and revokes the first-step knowledge of a player
//     quest for the first player (client checklist K1, K2; throwaway character only), see docs/kiln/services/knowledge.md.
//  4. kiln/control/quests-test.share with a player in game (a lab bot; throwaway character only): shared progression
//     (0.2.0-dev.32.13): the object lists, a grant without its XP, a grant with it, the experience guard, a catch-up
//     without XP run twice (the second raises nothing), a cancelled catch-up, PlayerExperienceGainedEvent.
//  5. kiln/control/quests-test.questxp with a player in game (a lab bot; throwaway character only): quest rewards under
//     the experience guard (kf-quest-xp): a quest whose entry id is guarded is finished (its last step's knowledge
//     granted) and pays no XP while the event reports it withheld; a second quest, not guarded, pays and its event
//     carries its entry id.
//  6. kiln/control/quests-test.categories (no player needed): the objects' categories (0.2.0-dev.32.13): the coverage per
//     category and source, the journal's and the roster's ids in theirs, ObjectsIn against Objects; every categorized id
//     written to <data>/categories.tsv (id, list, categories, via query, reason) for a comparison with the game's data.
//  7. kiln/control/quests-test.kfapi with a player in game (a lab bot; throwaway character only; 0.2.0-dev.32.14,
//     kf-api-fixes): a player Counter and a player Flags object are granted to the bot, then every state Knowledge.List
//     gives for the player and the world has its object's type (as Knowledge.Info reads it), Unknown only with a reason,
//     never None, the granted ones Counter and Flags; the experience guard says it is ready
//     (ShareStatus.GuardReady, WhenGuardReady), TryWithholdExperience holds and releases an id, and a player not in game
//     is PlayerNotInGame.
// Output: "quests-test: PASS <what>" / "FAIL <what>: <why>" lines in kiln/logs/kiln.log, then a summary.
using Kiln;

namespace QuestsTest;

public sealed class QuestsTestMod : Mod
{
    private int _pass, _fail;
    private ulong _start;
    private bool _done, _running;
    private string _control = "", _statePath = "";
    private readonly List<KnowledgeChangedEvent> _changes = new();
    private Task<KnowledgeResult>? _early;
    private ulong _earlyStep;
    private bool _earlyTried;

    private void Pass(string what) { _pass++; Log.Info($"quests-test: PASS {what}"); }
    private void Fail(string what, string why) { _fail++; Log.Error($"quests-test: FAIL {what}: {why}"); }
    private void Check(bool ok, string what, string why = "") { if (ok) Pass(what); else Fail(what, why); }
    private void Note(string s) => Log.Info($"quests-test: {s}");

    public override void OnLoad()
    {
        Note($"loading (kiln.knowledge available: {Knowledge.Available})");
        _control = Path.Combine(Path.GetDirectoryName(Path.GetDirectoryName(Context.DataDirectory)!)!, "control");
        Directory.CreateDirectory(Context.DataDirectory);
        _statePath = Path.Combine(Context.DataDirectory, "state.txt");
        if (!Knowledge.Available) return;
        Events.On<KnowledgeChangedEvent>(e =>
        {
            lock (_changes) _changes.Add(e);
            Note($"changed: {e}");
        });
        Events.On<DialogueLineEvent>(e => Note($"dialogue: {e} (player {e.Player?.Name})"));
        Events.On<KnowledgeRequestEvent>(e => Note($"client knowledge: {e} name {e.Name ?? "-"}"), EventPriority.Monitor);
        Events.On<DialogueKnowledgeEvent>(e => Note($"dialogue knowledge: {e}; ops [{string.Join(", ", e.Operations)}], default " +
                                                     $"{(e.DefaultApplies ? "applies" : "dropped")}"), EventPriority.Monitor);
        Context.Tick.Pre += OnPre;
    }

    private void OnPre(in TickInfo tick)
    {
        if (_start == 0) _start = tick.Step;
        if (!_earlyTried && tick.Step - _start >= 40 && !Lifecycle.IsServerRunning)
        {
            _earlyTried = true;
            _earlyStep = tick.Step;
            Note($"before the world runs (step {tick.Step}): {Knowledge.Status}");
            _early = Knowledge.World.Grant(EarlyCounter, 1);
        }
        // The save is parsed and the game's knowledge update starts when the world runs (lab: step ~270)
        var ready = Lifecycle.IsServerRunning && tick.Step >= Lifecycle.StartedAtStep + 25 && Knowledge.Status is { Quests: > 0, Applying: true };
        if (!_done && !_running && (ready || tick.Step - _start > 12000))
        {
            _running = true;
            _ = RunAll().ContinueWith(t =>
            {
                if (t.Exception is { } e) Fail("run", e.GetBaseException().ToString());
                Note($"done: {_pass} PASS, {_fail} FAIL");
                _done = true;
                _running = false;
            }, TaskContinuationOptions.ExecuteSynchronously);
        }
        if (_done && !_running && tick.Step % 25 == 0)
        {
            var reset = Path.Combine(_control, "quests-test.reset");
            if (File.Exists(reset))
            {
                TryDelete(reset);
                TryDelete(_statePath);
                Note("state reset: the next start begins with the grant run");
            }
            var share = Path.Combine(_control, "quests-test.share");
            if (File.Exists(share))
            {
                TryDelete(share);
                _running = true;
                _ = RunShare().ContinueWith(t =>
                {
                    if (t.Exception is { } e) Fail("share run", e.GetBaseException().ToString());
                    Note($"share done: {_pass} PASS, {_fail} FAIL");
                    _running = false;
                }, TaskContinuationOptions.ExecuteSynchronously);
            }
            var questxp = Path.Combine(_control, "quests-test.questxp");
            if (File.Exists(questxp))
            {
                TryDelete(questxp);
                _running = true;
                _ = RunQuestXp().ContinueWith(t =>
                {
                    if (t.Exception is { } e) Fail("questxp run", e.GetBaseException().ToString());
                    Note($"questxp done: {_pass} PASS, {_fail} FAIL");
                    _running = false;
                }, TaskContinuationOptions.ExecuteSynchronously);
            }
            var kfapi = Path.Combine(_control, "quests-test.kfapi");
            if (File.Exists(kfapi))
            {
                TryDelete(kfapi);
                _running = true;
                _ = RunKfApi().ContinueWith(t =>
                {
                    if (t.Exception is { } e) Fail("kfapi run", e.GetBaseException().ToString());
                    Note($"kfapi done: {_pass} PASS, {_fail} FAIL");
                    _running = false;
                }, TaskContinuationOptions.ExecuteSynchronously);
            }
            var categories = Path.Combine(_control, "quests-test.categories");
            if (File.Exists(categories))
            {
                TryDelete(categories);
                _running = true;
                _ = RunCategories().ContinueWith(t =>
                {
                    if (t.Exception is { } e) Fail("categories run", e.GetBaseException().ToString());
                    Note($"categories done: {_pass} PASS, {_fail} FAIL");
                    _running = false;
                }, TaskContinuationOptions.ExecuteSynchronously);
            }
            var live = Path.Combine(_control, "quests-test.live");
            if (File.Exists(live))
            {
                var arg = SafeRead(live).Trim();
                TryDelete(live);
                _running = true;
                _ = RunLive(arg).ContinueWith(t =>
                {
                    if (t.Exception is { } e) Fail("live run", e.GetBaseException().ToString());
                    Note($"live done: {_pass} PASS, {_fail} FAIL");
                    _running = false;
                }, TaskContinuationOptions.ExecuteSynchronously);
            }
        }
    }

    // The world Counter of the editor's query "8k_test_counter" (see FindWorldObject): +1 from 0 fires nothing.
    private const uint EarlyCounter = 0xc07ee179;

    private async Task EarlyGrant()
    {
        if (_early is null)
        {
            Note("early grant: the world was already running at step 40 (not tested)");
            return;
        }
        var r = await _early;
        Check(r.Ok && r.Changed && r.After == r.Before + 1 && r.Steps > (int)KnowledgeApplyWaitSteps,
            $"a grant submitted while the world loads (step {_earlyStep}) waited {r.Steps} steps for the first knowledge update", r.ToString());
        var back = await Knowledge.World.Set(EarlyCounter, r.Before);
        Check(back.Ok && back.After == r.Before, $"early grant: Counter set back to {r.Before}", back.ToString());
    }

    private const ulong KnowledgeApplyWaitSteps = 50;

    private async Task RunAll()
    {
        try
        {
            lock (_changes)
            {
                var unasked = _changes.Count(c => !c.ByKiln);
                Check(unasked < 20, $"the save's load fired no change events ({unasked} game changes so far, {Knowledge.Status?.WorldEntries} entries in the map)");
            }
            await EarlyGrant();
            Offline();
        }
        catch (Exception e)
        {
            Fail("offline checks", e.ToString());
        }
        Note($"offline done: {_pass} PASS, {_fail} FAIL");
        await RecordLoad();
        await RoundTrips();
        await Persistence();
        if (Knowledge.Status is { } end)
            Note($"counters: {end.Submitted} submitted, {end.Applied} applied, {end.Failed} failed, {end.ChangesSeen} change events, queue max {end.QueueMax}");
    }

    // ------------------------------------------------------------------------------------------- no player ------
    private void Offline()
    {
        var st = Knowledge.Status;
        Check(st is not null, "status", "Knowledge.Status is null");
        if (st is null) return;
        Note($"status: {st}");
        Check(st.Knowledge && st.World, "knowledge reads + world", st.Reason);
        Check(st.Applying, "the game's knowledge update runs (Status.Applying)", st.Reason);
        Check(st.Changes, "in-step apply (revoke/set/ordered grants/change events)", st.Reason);
        Check(st.Journal, "journal + query evaluator", st.Reason);
        Check(st.Npc, "NPC registry", st.Reason);
        Check(st.Dialogue, "dialogue events (program events_in)", st.Reason);
        Check(st.ClientInput, "client knowledge input hook", st.Reason);
        Check(st.Program, "program kiln_knowledge active", st.Reason);
        // What the mods added at boot, from the boot build's own manifest: the rest of what the registries hold is the game's. A count
        // that is off here is a mod's object the game did not take, or one it has that nobody built.
        var built = NativeQuests.Mods.Where(m => m.Ok).ToList();
        var ownIds = built.SelectMany(m => m.Knowledge.Values).Distinct().ToList();
        var ownInfo = ownIds.Select(id => Knowledge.Info(id)).ToList();
        var ownWorld = ownInfo.Count(i => i?.IsWorld == true);
        var ownPlayer = ownInfo.Count(i => i?.IsPlayer == true);
        Check(ownInfo.All(i => i is not null), $"the game has every knowledge object the mods built ({ownIds.Count}: {ownWorld} world, {ownPlayer} player)",
            $"{ownInfo.Count(i => i is null)} missing");
        var ownQuests = built.Sum(m => m.Quests.Count);
        var ownSteps = built.Sum(m => m.Quests.Sum(q => q.Steps.Count));
        var ownNpcs = built.Sum(m => m.Npcs.Count(n => n.Roster));
        var ownUnlocks = built.Sum(m => m.Npcs.Count(n => n.Roster && n.Unlock != 0));
        Note($"the mods' native data: {ownWorld} world and {ownPlayer} player objects, {ownQuests} quests with {ownSteps} steps, {ownNpcs} roster NPCs ({ownUnlocks} with an unlock)");
        var gameWorld = st.WorldObjects - ownWorld;
        var gamePlayer = st.PlayerObjects - ownPlayer;
        Check(gameWorld > 0 && gamePlayer > 0, $"GameKnowledgeResource sizes: the game's {gameWorld} world and {gamePlayer} player objects + the mods'", $"{st.WorldObjects} world, {st.PlayerObjects} player");

        // catalog
        var npcs = Knowledge.Npcs;
        var gameNpcs = npcs.Count - ownNpcs;
        Check(st.Npcs == npcs.Count && gameNpcs > 0 && npcs.Count(n => built.Any(m => m.Npcs.Any(x => x.Roster && x.NpcId == n.NpcId))) == ownNpcs,
            $"the roster: the game's {gameNpcs} NPCs + the mods' {ownNpcs}", $"status {st.Npcs}, listed {npcs.Count}");
        var withUnlock = npcs.Where(n => !n.Unlock.IsEmpty).ToList();
        Check(withUnlock.Count > ownUnlocks && built.All(m => m.Npcs.Where(n => n.Roster && n.Unlock != 0).All(n => withUnlock.Any(x => x.NpcId == n.NpcId && x.Unlock.Id == n.Unlock))),
            $"NPCs with an unlock requirement: the game's {withUnlock.Count - ownUnlocks} + the mods' {ownUnlocks}", $"{withUnlock.Count}");
        var quests = Journal.Quests();
        var steps = quests.Sum(q => q.Steps.Count);
        var gameQuests = quests.Count - ownQuests;
        Check(st.Quests == quests.Count && gameQuests > 0 && built.All(m => m.Quests.All(q => quests.Any(x => x.EntryId == q.EntryId))),
            $"journal: the game's {gameQuests} quests and {steps - ownSteps} steps + the mods' {ownQuests} and {ownSteps}", $"status {st.Quests}, listed {quests.Count}, {steps} steps");
        var queries = Knowledge.Catalog(KnowledgeCatalog.Queries);
        Check(st.Queries == queries.Count && queries.Count > 0, $"{queries.Count} named queries", $"status {st.Queries}, listed {queries.Count}");
        // the numbers of the build this was written on: news, not a failure (a game update changes them)
        if (gameNpcs != 35 || gameQuests != 188 || steps - ownSteps != 406 || gameWorld != 5825 || gamePlayer != 10744 || queries.Count != 5296)
            Note($"not the counts of svn 1287369 (35 NPCs, 188 quests, 406 steps, 5825 world and 10744 player objects, 5296 queries): {gameNpcs}, {gameQuests}, {steps - ownSteps}, {gameWorld}, {gamePlayer}, {queries.Count}");

        // every name resolves and maps back
        int ok = 0, bad = 0, noUnlock = 0;
        string firstBad = "";
        foreach (var cat in new[] { KnowledgeCatalog.Npcs, KnowledgeCatalog.Quests, KnowledgeCatalog.Queries })
            foreach (var n in Knowledge.Catalog(cat))
            {
                if (cat == KnowledgeCatalog.Npcs && n.Id == 0)
                {
                    noUnlock++;  // listed, but no requirement: nothing to resolve to
                    if (Knowledge.TryResolve(n.Text, out _)) bad++;
                    continue;
                }
                if (Knowledge.TryResolve(n.Text, out var r) && r.Id == n.Id && r.IsQuery == n.IsQuery &&
                    Knowledge.NameOf(n.Id, n.IsQuery) is { } back && Knowledge.TryResolve(back, out var r2) && r2.Id == n.Id)
                    ok++;
                else
                {
                    bad++;
                    if (firstBad.Length == 0) firstBad = n.Text;
                }
            }
        Check(bad == 0 && ok == withUnlock.Count + quests.Count + queries.Count && noUnlock == npcs.Count - withUnlock.Count,
            $"names resolve and map back ({ok}; {noUnlock} NPCs without an unlock have no name)", $"{bad} bad, first '{firstBad}', {ok} of {withUnlock.Count + quests.Count + queries.Count}, {noUnlock} without an unlock");
        var bard = Knowledge.Resolve("npc:NPC_Workshop_Bard01.unlock");
        Check(bard.Id == 0xff6000e2 && !bard.IsQuery, "npc:NPC_Workshop_Bard01.unlock = 0xff6000e2", bard.ToString());
        Check(Knowledge.Resolve("NPC:npc_workshop_alchemist01").Id == 0x6da00be7, "names are case-insensitive (Alchemist unlock 0x6da00be7)");
        var shelter = Knowledge.Resolve("query:NPC_Alchemist_Hint01_HAS_Shelter_Journal");
        Check(shelter.IsQuery && shelter.Id == 0x4f5c5b09, "query name -> query id 0x4f5c5b09", shelter.ToString());
        var step = Knowledge.Resolve("quest:0x8755c335.step1.visible");
        Check(step.Id == 0x88b160c1 && !step.IsQuery, "quest:0x8755c335.step1.visible = 0x88b160c1 (Alchemist Needs Shelter)", step.ToString());
        Check(!Knowledge.TryResolve("npc:NoSuchNpc", out _), "unknown name refused");

        // info
        var bi = Knowledge.Info(0xff6000e2);
        Check(bi is { IsWorld: true, IsPlayer: true, WorldType: KnowledgeType.Bool } && (bi.Value.Flags & KnowledgeObjectFlags.Twin) != 0,
            "info: the Bard's unlock is a world Bool with a player twin", bi?.ToString() ?? "null");
        Check(Knowledge.Info(0x12345678) is null, "info: unknown id is null");

        // world map
        var world = Knowledge.World.List();
        Check(world.Count >= 500, $"world map lists {world.Count} set entries (the lab save: 566)");
        Check(world.All(s => Knowledge.Info(s.Id)?.IsWorld == true), "every world entry is a static world object");
        var g = Knowledge.World.Get(0x6da00be7);
        Check(g is { IsSet: true, Type: KnowledgeType.Bool, Present: true }, "Get: the Alchemist's unlock is set in this world", g?.ToString() ?? "null");

        // NPC registry vs knowledge
        int agree = 0, disagree = 0, unlocked = 0;
        foreach (var n in withUnlock)
        {
            var has = Knowledge.World.Has(n.Name);
            if (n.Unlocked == true) unlocked++;
            if (n.Unlocked == has) agree++;
            else
            {
                disagree++;
                Note($"npc {n.DebugName}: registry {n.Unlocked}, knowledge {has}");
            }
        }
        Check(disagree == 0, $"NpcRegistry unlock state agrees with the world knowledge for {agree} NPCs ({unlocked} unlocked)");

        // journal: the evaluator against direct reads for SimpleBool world steps
        int simple = 0, simpleOk = 0, visible = 0, extern_ = 0, externErr = 0;
        foreach (var q in quests)
        {
            var state = Journal.State(EntityId.None, q);
            foreach (var s in state.Steps)
            {
                if (s.Visible == true) visible++;
                var v = s.Step.Visible;
                if (v.Type == KnowledgeQueryType.SimpleBool && !v.PlayerOnly)
                {
                    simple++;
                    if (s.Visible == (Knowledge.World.Get(v.Id)?.IsSet ?? false)) simpleOk++;
                    else if (simple - simpleOk <= 5) Note($"journal: quest 0x{q.EntryId:x8} step 0x{v.Id:x8}: the evaluator says {s.Visible}, the world's map {Knowledge.World.Get(v.Id)}, info {Knowledge.Info(v.Id)}");
                }
                else if (v.Type == KnowledgeQueryType.Extern)
                {
                    extern_++;
                    if (s.Visible is null) externErr++;
                }
            }
        }
        Check(simple > 0 && simpleOk == simple, $"journal: the evaluator equals direct reads for {simple} SimpleBool steps", $"{simple - simpleOk} differ (the first are in the notes above)");
        Note($"journal (world): {visible} visible steps; {extern_} named-query steps, {externErr} not evaluable for the world (player queries)");
        Check(visible >= 29, $"journal: at least the 29 SimpleBool-visible steps of the lab world are visible ({visible})");

        // world query evaluation
        int qt = 0, qf = 0, qe = 0;
        foreach (var n in queries.Take(2000))
        {
            var r = Knowledge.TryQuery(EntityId.None, n.Requirement, KnowledgeMode.Shared);
            if (r is null) qe++;
            else if (r.Value) qt++;
            else qf++;
        }
        Check(qt + qf > 500, $"world queries evaluate ({qt} true, {qf} false, {qe} player/unevaluable of the first 2000)");

        // dialogue line names through kiln.gamedata
        if (Knowledge.TryResolve("line:NPC_Workshop_Alchemist01/option0", out var line))
        {
            var li = Knowledge.Info(line.Id);
            Check(li is { IsWorld: true }, $"line:NPC_Workshop_Alchemist01/option0 = 0x{line.Id:x8} is world knowledge (line heard)", li?.ToString() ?? "unknown id");
        }
        else Note("line names: kiln.gamedata did not resolve line:NPC_Workshop_Alchemist01/option0 (not a failure: optional)");

        // refusals and argument checks
        Throws<ArgumentException>(() => Knowledge.World.Grant(0x12345678), "grant of an unknown id throws");
        Throws<InvalidOperationException>(() => Knowledge.World.Grant("query:NPC_Alchemist_Hint01_HAS_Shelter_Journal"), "grant of a query name throws");
        var noPlayer = Knowledge.For(new EntityId(7)).Grant(0xff6000e2).Result;
        Check(!noPlayer.Ok && noPlayer.Status == "unavailable", "grant for a player who is not in game fails cleanly", noPlayer.ToString());
        Throws<NotSupportedException>(() => Knowledge.For(new EntityId(7)).Get(0xff6000e2), "Get for a player who is not in game throws NotSupported");
        var playerQuery = queries.FirstOrDefault(n => Knowledge.TryQuery(EntityId.None, n.Requirement) is null);
        if (playerQuery is not null)
            Throws<ArgumentException>(() => Knowledge.Query(EntityId.None, playerQuery.Requirement), $"a player query for the world throws ({playerQuery.Text})");

        // settings round trip (native configure; the file is not touched)
        var before = Knowledge.Security.Current;
        Knowledge.Security.Apply(before with { VetoClientKnowledge = true, CheckDialogue = true, DialogueRange = 7 });
        var on = Knowledge.Security.Current;
        Knowledge.Security.Apply(before);
        var off = Knowledge.Security.Current;
        Check(on.VetoClientKnowledge && on.CheckDialogue && Math.Abs(on.DialogueRange - 7) < 0.01 && !off.VetoClientKnowledge && !off.CheckDialogue,
            "security settings apply and restore", $"{before} / {on} / {off}");
        Check((Knowledge.Status?.QueueMax ?? 9999) < 2048, $"KnowledgeTriggerQueue never full (max seen {Knowledge.Status?.QueueMax})");
    }

    private void Throws<T>(Action a, string what) where T : Exception
    {
        try
        {
            a();
            Fail(what, "no exception");
        }
        catch (T)
        {
            Pass(what);
        }
        catch (AggregateException e) when (e.InnerException is T)
        {
            Pass(what);
        }
        catch (Exception e)
        {
            Fail(what, e.GetType().Name + ": " + e.Message);
        }
    }

    // ------------------------------------------------------------------------------------------- round trips ----
    private async Task RoundTrips()
    {
        // a world Counter: +1, then SET back
        var counter = FindWorldObject(KnowledgeType.Counter);
        if (counter != 0)
        {
            var v0 = Knowledge.World.Get(counter)?.Value ?? 0;
            var r1 = await Knowledge.World.Grant(counter, 1);
            Check(r1.Ok && r1.Before == v0 && r1.After == v0 + 1, $"Counter 0x{counter:x8}: grant +1 ({v0} -> {r1.After})", r1.ToString());
            var r2 = await Knowledge.World.Set(counter, v0);
            Check(r2.Ok && r2.After == v0 && (Knowledge.World.Get(counter)?.Value ?? 99) == v0, $"Counter 0x{counter:x8}: set back to {v0}", r2.ToString());
        }
        else Note("no world Counter object found to test (skipped)");

        // a world Flags object that is not set: grant its lowest flag, revoke it
        var flags = FindWorldObject(KnowledgeType.Flags, unset: true);
        if (flags != 0)
        {
            var info = Knowledge.Info(flags)!.Value;
            var bit = System.Numerics.BitOperations.TrailingZeroCount(info.WorldFlags);
            var r1 = await Knowledge.World.Grant(flags, (uint)bit);
            Check(r1.Ok && r1.After == 1u << bit, $"Flags 0x{flags:x8}: grant flag {bit} -> {r1.After}", r1.ToString());
            await Steps(2);
            var ev = TakeChange(flags);
            Check(ev is { ByKiln: true, NewValue: var nv } && nv == 1u << bit, "KnowledgeChangedEvent for the flag grant (by Kiln)", ev?.ToString() ?? "none");
            var r2 = await Knowledge.World.Revoke(flags, bit);
            Check(r2.Ok && r2.Before == 1u << bit && r2.After == 0, $"Flags 0x{flags:x8}: revoke flag {bit} -> 0", r2.ToString());
            await Steps(2);
            var ev2 = TakeChange(flags);
            Check(ev2 is { Lost: true, ByKiln: true }, "KnowledgeChangedEvent for the revoke (value 0)", ev2?.ToString() ?? "none");
            var s = Knowledge.World.Get(flags);
            Check(s is { IsSet: false }, $"Flags 0x{flags:x8} reads 0 after the revoke (entry present: {s?.Present})", s?.ToString() ?? "null");
            Throws<ArgumentException>(() => Knowledge.World.Grant(flags, 5), $"grant of a flag the object does not have (5) throws");
        }
        else Note("no unset world Flags object found to test (skipped)");
        var rr = await Knowledge.World.Grant(0x6da00be7);
        Check(rr.Ok && !rr.Changed && rr.Before == 1 && rr.After == 1, "grant of a set Bool: no change (the game only raises values)", rr.ToString());
    }

    // Test objects chosen offline from the decoded GameKnowledgeResource / query db / triggers / journal / NPC roster
    // (tools/kfc, client data 1287369): 0xc07ee179 is the world Counter of the editor's query "8k_test_counter" (a
    // trigger fires above 1: +1 from 0 fires nothing); the Flags ids are world Flags objects (expectedFlags 1) that no
    // query, trigger, journal step, NPC or scene trigger names. The first one that exists and is unset is used.
    private static uint FindWorldObject(KnowledgeType type, bool unset = false)
    {
        uint[] candidates = type == KnowledgeType.Counter ? [0xc07ee179u] : [0x003374adu, 0x00382e0eu, 0x006b0c01u, 0x0090fa03u];
        foreach (var id in candidates)
        {
            if (Knowledge.Info(id) is not { } i || i.WorldType != type) continue;
            if (unset && Knowledge.World.Get(id)?.IsSet != false) continue;
            return id;
        }
        return 0;
    }

    private KnowledgeChangedEvent? TakeChange(uint id)
    {
        lock (_changes)
        {
            var e = _changes.LastOrDefault(c => c.Id == id);
            _changes.RemoveAll(c => c.Id == id);
            return e;
        }
    }

    private async Task Steps(int n)
    {
        for (var i = 0; i < n; i++) await Context.Scheduler.NextTick();
    }

    // ------------------------------------------------------------------------------------------- a player's record ----
    // A joining player's knowledge is not a change. The real path, on a free player block: the login activates the block,
    // 3.5 s later the client's record goes straight into the map and raises the game's record flag; the game's own
    // knowledge update consumes the flag in its step (0x9a48e0: list cleared, one marker entry, version + 1), so nothing of
    // this can be seen as a flag from Post. One join gave 978 "changed" lines without this.
    private async Task RecordLoad()
    {
        var block = new EntityId(16);  // the last block; a lab has no players
        var ids = Journal.Quests().Select(q => q.EntryId).Where(i => i != 0).Distinct().Take(6).ToArray();
        if (ids.Length < 6 || !Knowledge.LabRecord(block, 0))
        {
            Fail("record load", $"no free block 16 or too few quest ids ({ids.Length})");
            return;
        }
        await Steps(3);
        lock (_changes) _changes.RemoveAll(c => c.Target == block);
        var record = ids.Take(4).Select(i => (i, 1u)).ToArray();
        Check(Knowledge.LabRecord(block, 1, record), "a character's record loads into a free block (the game's way: map, record flag)");
        await Steps(5);
        int seen;
        lock (_changes) seen = _changes.Count(c => c.Target == block);
        Check(seen == 0, "a character's record is the baseline: no change events", $"{seen} events: {string.Join("; ", _changes.Where(c => c.Target == block).Take(5))}");
        Check(Knowledge.For(block).Get(ids[0])?.Value == 1, "the record's values read back", $"{Knowledge.For(block).Get(ids[0])}");
        lock (_changes) _changes.RemoveAll(c => c.Target == block);
        var rv = await Knowledge.For(block).Revoke(ids[0]);
        var ev = TakeChange(ids[0]);
        Check(rv.Ok && rv.Changed && ev is { Lost: true }, "after the load a revoke is one real change (1 -> 0)", $"{rv}; {ev}");
        var st = await Knowledge.For(block).Set(ids[5], 1);
        var ev2 = TakeChange(ids[5]);
        Check(st.Ok && st.Changed && ev2 is { Gained: true }, "after the load a new id is one real change (0 -> 1)", $"{st}; {ev2}");
        lock (_changes) seen = _changes.Count(c => c.Target == block);
        Check(seen == 0, "and nothing else changed", $"{seen} more events");
        // What decides a notification: the client's journal notifies for a query that holds unless its state has the save's mark
        // (bits 32..39; client 0xf04d90 and 0x2fc8e0). A direct write keeps the mark, the game's apply clears it. Done quests that
        // notified again after a world switch came back the second way (NativeQuests.Apply).
        Check(Knowledge.For(block).Get(ids[5])?.NewMask == 0xff, "a direct write of a new id keeps the save's mark: its notification stays quiet", $"{Knowledge.For(block).Get(ids[5])}");
        Check(Knowledge.For(block).Get(ids[1])?.NewMask == 0xff, "the record's values have it too", $"{Knowledge.For(block).Get(ids[1])}");
        var loud = await Knowledge.For(block).Grant(ids[4]);
        Check(loud.Ok && Knowledge.For(block).Get(ids[4])?.NewMask == 0, "the game's own apply clears it: its notification fires", $"{loud}; {Knowledge.For(block).Get(ids[4])}");
        Knowledge.LabRecord(block, 2);
        await Steps(2);
        lock (_changes) _changes.RemoveAll(c => c.Target == block);
    }

    // ------------------------------------------------------------------------------------------- persistence ----
    private async Task Persistence()
    {
        var state = SafeRead(_statePath).Trim().Split(' ', StringSplitOptions.RemoveEmptyEntries);
        var phase = state.Length > 0 ? state[0] : "";
        if (phase == "done")
        {
            Note("persistence: all three runs passed earlier (touch kiln/control/quests-test.reset to start over)");
            return;
        }
        if (phase == "")
        {
            var npc = Knowledge.FindNpc("NPC_Workshop_Bard01") is { Unlocked: false } b ? b
                : Knowledge.Npcs.FirstOrDefault(n => n.Unlocked == false && n.Unlock.Type == KnowledgeQueryType.SimpleBool && !n.Unlock.PlayerOnly);
            if (npc is null)
            {
                Fail("persistence run 1", "no locked NPC with a world unlock knowledge in this world");
                return;
            }
            var id = npc.Unlock.Id;
            var before = Knowledge.World.Get(id);
            Check(before is { IsSet: false }, $"run 1: {npc.DebugName}'s unlock 0x{id:x8} is not set in this world", before?.ToString() ?? "null");
            var r = await Knowledge.World.Grant(npc.Name + ".unlock");
            Check(r.Ok && r.Changed && r.Before == 0 && r.After == 1, $"run 1: world grant of {npc.Name}.unlock (0 -> 1)", r.ToString());
            await Steps(3);
            var ev = TakeChange(id);
            Check(ev is { Gained: true, IsWorld: true } && ev.Request == r.Request, "run 1: KnowledgeChangedEvent with the request id", ev?.ToString() ?? "none");
            var unlocked = await WaitUnlocked(npc.DebugName, true);
            Check(unlocked, $"run 1: NpcRegistry reports {npc.DebugName} unlocked (npc_unlock_state_server followed the knowledge)");
            File.WriteAllText(_statePath, $"granted 0x{id:x8} {npc.DebugName}\n");
            Note($"persistence: granted 0x{id:x8} ({npc.DebugName}); restart the server (lab.sh stop/start) for run 2");
            return;
        }
        if (state.Length < 3 || !Knowledge.TryParseId(state[1], out var kid))
        {
            Fail("persistence", $"bad state file '{string.Join(' ', state)}'");
            return;
        }
        var name = state[2];
        if (phase == "granted")
        {
            var s = Knowledge.World.Get(kid);
            Check(s is { IsSet: true }, $"run 2: 0x{kid:x8} ({name}) is still set after the restart (the world save kept it)", s?.ToString() ?? "null");
            Check(await WaitUnlocked(name, true), $"run 2: NpcRegistry reports {name} unlocked after the restart");
            var r = await Knowledge.World.Revoke(kid);
            Check(r.Ok && r.Changed && r.Before == 1 && r.After == 0, $"run 2: world revoke of 0x{kid:x8} (1 -> 0)", r.ToString());
            await Steps(3);
            var ev = TakeChange(kid);
            Check(ev is { Lost: true, IsWorld: true } && ev.Request == r.Request, "run 2: KnowledgeChangedEvent for the revoke", ev?.ToString() ?? "none");
            Check(await WaitUnlocked(name, false), $"run 2: NpcRegistry reports {name} locked again");
            File.WriteAllText(_statePath, $"revoked 0x{kid:x8} {name}\n");
            Note($"persistence: revoked 0x{kid:x8} ({name}); restart the server for run 3");
            return;
        }
        if (phase == "revoked")
        {
            var s = Knowledge.World.Get(kid);
            Check(s is { IsSet: false, Present: false }, $"run 3: 0x{kid:x8} ({name}) is absent after the restart (the save left it out)", s?.ToString() ?? "null");
            Check(await WaitUnlocked(name, false), $"run 3: NpcRegistry reports {name} locked after the restart");
            File.WriteAllText(_statePath, "done\n");
            Note("persistence: grant, restart, revoke, restart: done");
        }
    }

    private async Task<bool> WaitUnlocked(string npc, bool unlocked)
    {
        for (var i = 0; i < 40; i++)
        {
            if (Knowledge.FindNpc(npc)?.Unlocked == unlocked) return true;
            await Steps(1);
        }
        Note($"{npc}: registry says {Knowledge.FindNpc(npc)?.Unlocked}");
        return false;
    }

    // ------------------------------------------------------------------------------------------- live -----------
    // K1/K2: arg "" or "grant" grants the first-step visibility knowledge of the first quest whose first step is a
    // player-only SimpleBool the player does not have yet (lab: 51 of 188 quests qualify, the first is quest:0xe6f1d494),
    // or of the quest named in the file ("grant quest:0x…"). "revoke" takes it back from the quest of the last live
    // grant, or the named one.
    private JournalQuest? _liveQuest;

    private async Task RunLive(string arg)
    {
        var p = Players.All.FirstOrDefault(x => x.InGame);
        if (p is null)
        {
            Fail("live", "no player in game");
            return;
        }
        var parts = arg.Split(' ', StringSplitOptions.RemoveEmptyEntries);
        var verb = parts.Length > 0 ? parts[0].ToLowerInvariant() : "grant";
        JournalQuest? quest = parts.Length > 1 ? Journal.Find(parts[1]) : null;
        if (verb == "revoke") quest ??= _liveQuest;
        quest ??= Journal.Quests().FirstOrDefault(q => q.Steps.Count > 0 && q.Steps[0].Visible is { Type: KnowledgeQueryType.SimpleBool, PlayerOnly: true } v &&
                                                      Knowledge.For(p).Get(v.Id)?.IsSet == false);
        if (quest is null)
        {
            Fail("live", "no quest to use");
            return;
        }
        _liveQuest = quest;
        var vis = quest.Steps[0].Visible;
        Note($"live: {p.Name} (entity {p.Entity}): {verb} {quest} step 1 visibility 0x{vis.Id:x8}; state before: {Journal.State(p, quest)}");
        var r = verb == "revoke" ? await Knowledge.For(p).Revoke(vis.Id) : await Knowledge.For(p).Grant(vis.Id);
        Check(r.Ok && r.Changed, $"live: {verb} 0x{vis.Id:x8} for {p.Name} ({r.Before} -> {r.After})", r.ToString());
        await Steps(4);
        var after = Journal.State(p, quest);
        Check(after.Steps[0].Visible == (verb != "revoke"), $"live: the server's journal state follows (step 1 visible: {after.Steps[0].Visible})", after.ToString());
        Note($"live: state after: {after}; look at the journal in the client");
    }

    // ------------------------------------------------------------------------------------------- categories ---------
    private async Task RunCategories()
    {
        var r = await Knowledge.WhenCategorized(TimeSpan.FromMinutes(5));
        await Steps(1);   // back on the tick thread
        Note($"categories: {r}");
        foreach (var s in r.Sources) Note($"categories: source {s}");
        Check(r.State == KnowledgeCategoryState.Ready, "categories: every source read", r.Reason);
        Check(Capabilities.Is("quests.object_categories"), "categories: quests.object_categories is available");
        foreach (var c in Enum.GetValues<KnowledgeCategory>())
            if (c != KnowledgeCategory.Unknown)
                Check(r.Player.GetValueOrDefault(c) + r.World.GetValueOrDefault(c) > 0, $"categories: {c} has objects ({r.Player.GetValueOrDefault(c)} player, {r.World.GetValueOrDefault(c)} world)");
        Note($"categories: unknown: {r.World[KnowledgeCategory.Unknown]} of {r.WorldObjects} world, {r.Player[KnowledgeCategory.Unknown]} of {r.PlayerObjects} player objects");

        var world = Knowledge.Objects(KnowledgeObjectKind.World);
        var player = Knowledge.Objects(KnowledgeObjectKind.Player);
        Check(player.Count(o => o.Category != KnowledgeCategory.Unknown) == r.PlayerObjects - r.Player[KnowledgeCategory.Unknown],
            "categories: Objects carries the categories the report counts");
        Check(world.Concat(player).All(o => !string.IsNullOrEmpty(o.CategoryReason)), "categories: every object has a category reason");
        var lore = Knowledge.ObjectsIn(KnowledgeObjectKind.Player, KnowledgeCategory.Lore);
        Check(lore.Count == r.Player[KnowledgeCategory.Lore] && lore.All(o => o.Is(KnowledgeCategory.Lore)), $"categories: ObjectsIn(Player, Lore) gives {lore.Count}");
        var unknown = Knowledge.ObjectsIn(KnowledgeObjectKind.Player, KnowledgeCategory.Unknown);
        Check(unknown.Count == r.Player[KnowledgeCategory.Unknown] && unknown.All(o => o.CategoryReason.StartsWith("no source", StringComparison.Ordinal)),
            $"categories: ObjectsIn(Player, Unknown) gives {unknown.Count}, each with its reason", unknown.FirstOrDefault()?.CategoryReason ?? "");
        Note($"categories: an unknown one: {unknown.FirstOrDefault()} ({unknown.FirstOrDefault()?.CategoryReason})");

        // the journal's own ids (kiln.knowledge's catalog) are in theirs: each quest's rewarded mark, each step's knowledge
        var byId = player.ToDictionary(o => o.Id);
        int rewards = 0, steps = 0, stepOk = 0, viaQuery = 0;
        foreach (var q in Journal.Quests())
        {
            if (byId.TryGetValue(q.EntryId, out var o) && o.Is(KnowledgeCategory.QuestReward)) rewards++;
            foreach (var st in q.Steps)
                foreach (var req in new[] { st.Visible, st.Done })
                {
                    if (req.IsEmpty) continue;
                    if (req.Type != KnowledgeQueryType.Extern)
                    {
                        steps++;
                        if (byId.TryGetValue(req.Id, out var so) ? so.Is(KnowledgeCategory.QuestStep) : world.Any(w => w.Id == req.Id && w.Is(KnowledgeCategory.QuestStep))) stepOk++;
                    }
                }
        }
        viaQuery = player.Count(o => (o.CategoryViaQuery & KnowledgeCategory.QuestStep) != 0);
        Check(rewards == Journal.Quests().Count, $"categories: {rewards} of {Journal.Quests().Count} quests' rewarded marks are QuestReward");
        Check(stepOk == steps, $"categories: {stepOk} of {steps} step requirements on knowledge are QuestStep");
        Check(viaQuery > 0, $"categories: {viaQuery} player objects are quest steps through a named query");
        // the Alchemist's "Shelter" option sets the visibility of "Alchemist Needs Shelter" (docs/re/quests.md 1.1)
        if (byId.TryGetValue(0x88b160c1, out var shelter))
            Check(shelter.Is(KnowledgeCategory.QuestStep) && shelter.Is(KnowledgeCategory.DialogueOutcome),
                $"categories: 0x88b160c1 is a quest step and a dialogue outcome ({shelter.Category}: {shelter.CategoryReason})");
        var npcs = Knowledge.Npcs.Count(n => n.Unlock.Type != KnowledgeQueryType.Extern && n.Unlock.Id != 0);
        Note($"categories: {npcs} NPC unlocks; their categories: {string.Join(", ", Knowledge.Npcs.Where(n => n.Unlock.Id != 0).Take(4).Select(n => world.FirstOrDefault(w => w.Id == n.Unlock.Id)?.Category.ToString() ?? "-"))}");

        // every categorized id, for the comparison with the game's data offline
        var tsv = new System.Text.StringBuilder("id\tlist\tcategory\tviaQuery\treason\n");
        foreach (var o in world.Concat(player))
            tsv.Append($"{o.Id}\t{o.Kind}\t{(uint)o.Category}\t{(uint)o.CategoryViaQuery}\t{o.CategoryReason}\n");
        File.WriteAllText(Path.Combine(Context.DataDirectory, "categories.tsv"), tsv.ToString());
        Note($"categories: {world.Count + player.Count} objects written to categories.tsv");
    }

    // ------------------------------------------------------------------------------------------- shared progression -
    // Player Bool objects that pay XP, the player does not have, and no catalog name (not a journal quest or step: no
    // quest reward path), in the game's order.
    private static List<KnowledgeObjectInfo> FreeXpObjects(Player p, IReadOnlyList<KnowledgeObjectInfo> objects) =>
        objects.Where(o => o.PaysExperience && o.Type == KnowledgeType.Bool && o.CatalogName is null &&
                           Knowledge.For(p).Get(o.Id)?.IsSet == false).ToList();

    private static (int Level, uint Experience, uint Pending) Xp(Player p) =>
        Progression.Get(p.Entity) is { } s ? (s.Level, s.Experience, s.ExperiencePending) : (-1, 0u, 0u);

    private async Task RunShare()
    {
        var p = Players.All.FirstOrDefault(x => x.InGame);
        if (p is null)
        {
            Fail("share", "no player in game");
            return;
        }
        var gains = new List<PlayerExperienceGainedEvent>();
        using var sub = Events.On<PlayerExperienceGainedEvent>(e => { lock (gains) gains.Add(e); });
        var st = Knowledge.ShareStatus;
        Note($"share: {p.Name} (entity {p.Entity}); {st}; progression {Progression.Status}");
        Check(st is { GrantWithoutExperience: true, Objects: true, CatchUps: true, ExperienceGuard: true }, "share: every part is on", st?.ToString() ?? "null");
        Check(st is { QueueLimit: 2016 }, "share: the queue limit is 2016 of 2048", st?.QueueLimit.ToString() ?? "null");
        Check(Progression.Status is { ExperienceGains: true }, "share: kiln.progression sees the game's XP gains", Progression.Status?.ToString() ?? "null");
        if (st is null) return;

        var world = Knowledge.Objects(KnowledgeObjectKind.World);
        var player = Knowledge.Objects(KnowledgeObjectKind.Player);
        Check(world.Count > 1000 && world.Count == st.WorldObjects, $"share: {world.Count} world objects listed", st.WorldObjects.ToString());
        Check(player.Count > 1000 && player.Count == st.PlayerObjects, $"share: {player.Count} player objects listed", st.PlayerObjects.ToString());
        Check(player.All(o => !string.IsNullOrEmpty(o.DisplayName)) && world.All(o => !string.IsNullOrEmpty(o.DisplayName)),
            "share: every object has a display name");
        Check(player.All(o => Knowledge.Info(o.Id) is { IsPlayer: true }), "share: every listed player object is a player object to Knowledge.Info");
        var named = player.Count(o => o.DisplayNameSource != DisplayNameSource.Derived);
        Note($"share: {named} player objects named from the journal or the roster; first: {string.Join(", ", player.Take(3))}");
        var free = FreeXpObjects(p, player);
        Note($"share: {player.Count(o => o.PaysExperience)} player objects pay XP; {free.Count} free ones for this test");
        if (free.Count < 40)
        {
            Fail("share", $"only {free.Count} free XP objects");
            return;
        }

        // 1. a grant without its XP
        var x0 = Xp(p);
        int Gains() { lock (gains) return gains.Count(g => g.Entity == p.Entity); }
        var g0 = Gains();
        var r = await Knowledge.For(p).GrantWith(free[0].Id, 1, new KnowledgeGrantOptions { SuppressExperience = true });
        await Steps(8);
        var x1 = Xp(p);
        Check(r is { Ok: true, Changed: true, ExperienceDropped: true } && r.ExperienceQueued >= 1,
            $"share: a grant without XP applied and took {r.ExperienceQueued} XP entry out ({free[0]})", r.ToString());
        Check(x1 == x0 && Gains() == g0, $"share: no XP paid for it (before {x0}, after {x1}, XP events {Gains() - g0})");

        // 2. a grant with its XP (the control): paid, and seen as an event
        var r2 = await Knowledge.For(p).Grant(free[1].Id);
        await Steps(8);
        var x2 = Xp(p);
        PlayerExperienceGainedEvent[] seen;
        lock (gains) seen = gains.Where(g => g.Entity == p.Entity).Skip(g0).ToArray();
        Check(r2 is { Ok: true, Changed: true, ExperienceDropped: false } && r2.ExperienceQueued >= 1,
            $"share: a plain grant queued {r2.ExperienceQueued} XP entry ({free[1]})", r2.ToString());
        Check(x2 != x1, $"share: its XP was paid (before {x1}, after {x2})");
        Check(seen.Length >= 1 && seen.All(g => g.Amount > 0), $"share: PlayerExperienceGainedEvent seen: {string.Join("; ", seen.Select(g => g.ToString()))}");

        // 3. the experience guard: a plain grant of a guarded id pays nothing
        var withheld0 = Knowledge.ShareStatus?.ExperienceWithheld ?? 0;
        Knowledge.For(p).WithholdExperience([free[2].Id]);
        var g3 = Gains();
        var r3 = await Knowledge.For(p).Grant(free[2].Id);
        await Steps(8);
        var x3 = Xp(p);
        var withheld = (Knowledge.ShareStatus?.ExperienceWithheld ?? 0) - withheld0;
        Check(r3 is { Ok: true, Changed: true } && withheld >= 1 && x3 == x2 && Gains() == g3,
            $"share: the guard withheld a plain grant's XP ({withheld} entries; before {x2}, after {x3})", r3.ToString());
        Knowledge.For(p).WithholdExperience([]);
        Check(Knowledge.ShareStatus is { GuardedIds: 0 }, "share: the guard's ids cleared");

        // 4. a catch-up without XP over 30 ids, then the same again (nothing left to raise)
        var values = free.Skip(3).Take(30).Select(o => new KnowledgeValue(o.Id, 1)).ToList();
        var c = Knowledge.CatchUp(p.Entity, values, new KnowledgeCatchUpOptions { SuppressExperience = true, StartNow = true, GrantsPerStep = 7 });
        var done = await WaitFinal(c, 600);
        var x4 = Xp(p);
        Check(done is { State: KnowledgeCatchUpState.Done, Reached: 30, Raised: 30, Applied: 30, Failed: 0 } && done.Steps >= 5,
            $"share: a catch-up raised 30 ids, 7 a step ({done})");
        Check(x4 == x3, $"share: the catch-up paid no XP (before {x3}, after {x4}; {done?.ExperienceDropped} entries taken out)");
        Check(values.All(v => Knowledge.For(p).Get(v.Id)?.IsSet == true), "share: the 30 ids are set");
        var again = await WaitFinal(Knowledge.CatchUp(p.Entity, values, new KnowledgeCatchUpOptions { StartNow = true }), 200);
        Check(again is { State: KnowledgeCatchUpState.Done, Reached: 30, Raised: 0, Applied: 0 }, $"share: the same catch-up again raises nothing ({again})");

        // 5. a cancelled catch-up: grants before the cancel stay, none after
        var slow = free.Skip(33).Take(6).Select(o => new KnowledgeValue(o.Id, 1)).ToList();
        var c5 = Knowledge.CatchUp(p.Entity, slow, new KnowledgeCatchUpOptions { SuppressExperience = true, StartNow = true, GrantsPerStep = 1 });
        for (var i = 0; i < 40 && c5.Progress.Applied < 2; i++) await Steps(1);
        Check(c5.Cancel(), "share: cancel answers true while it runs");
        var cancelled = await WaitFinal(c5, 50);
        await Steps(4);
        var set = slow.Count(v => Knowledge.For(p).Get(v.Id)?.IsSet == true);
        Check(cancelled is { State: KnowledgeCatchUpState.Cancelled } && cancelled.Applied >= 2 && cancelled.Applied < 6 && set == cancelled.Applied,
            $"share: a cancelled catch-up stopped ({cancelled}; {set} of 6 set)");
        Note($"share: {Knowledge.ShareStatus}; {Progression.Get(p.Entity)}");
    }

    // ------------------------------------------------------------------------------------------- kf-api-fixes -------
    private async Task RunKfApi()
    {
        var p = Players.All.FirstOrDefault(x => x.InGame);
        if (p is null)
        {
            Fail("kfapi", "no player in game");
            return;
        }
        // a player Counter and a player Flags object the bot does not have (no catalog name: no journal path), so the
        // list holds every type
        var objects = Knowledge.Objects(KnowledgeObjectKind.Player);
        var expect = new Dictionary<uint, KnowledgeType>();
        foreach (var type in new[] { KnowledgeType.Counter, KnowledgeType.Flags })
        {
            var o = objects.FirstOrDefault(x => x.Type == type && x.CatalogName is null && Knowledge.For(p).Get(x.Id)?.IsSet == false &&
                (type != KnowledgeType.Flags || Knowledge.Info(x.Id) is { PlayerFlags: not 0 }));
            if (o is null)
            {
                Note($"kfapi: no free player {type} object (skipped)");
                continue;
            }
            var value = type == KnowledgeType.Counter ? 3u : (uint)System.Numerics.BitOperations.TrailingZeroCount(Knowledge.Info(o.Id)!.Value.PlayerFlags);
            var g = await Knowledge.For(p).Grant(o.Id, value);
            Check(g.Ok && g.Changed, $"kfapi: granted the player {type} {o.DisplayName} 0x{o.Id:x8} ({value})", g.ToString());
            if (g.Ok) expect[o.Id] = type;
        }
        await Steps(2);
        uint held = 0;
        foreach (var (scope, what) in new[] { (Knowledge.For(p), "player"), (Knowledge.World, "world") })
        {
            var list = scope.List();
            var unknown = list.Where(s => s.Type == KnowledgeType.Unknown).ToList();
            Note($"kfapi: {what} list of {list.Count} states: {string.Join(", ", list.GroupBy(s => s.Type).Select(g => $"{g.Key} {g.Count()}"))}; " +
                 $"{list.Count(s => s.NewMask != 0)} with new markers; Unknown: {string.Join("; ", unknown.Take(3).Select(s => $"0x{s.Id:x8} {s.TypeReason}"))}");
            Check(list.Count > 0, $"kfapi: the {what} list has states");
            var none = list.Where(s => s.Type == KnowledgeType.None).Take(3).ToList();
            Check(none.Count == 0, $"kfapi: no {what} state is listed with Type None", string.Join("; ", none));
            Check(unknown.All(s => s.TypeReason.Length > 0) && list.All(s => s.Type == KnowledgeType.Unknown || s.TypeReason.Length == 0),
                $"kfapi: a {what} state has a TypeReason exactly when its type is Unknown ({unknown.Count} Unknown)");
            var wrong = list.Where(s => s.Type != KnowledgeType.Unknown &&
                (Knowledge.Info(s.Id) is not { } i || (what == "player" ? i.PlayerType : i.WorldType) != s.Type)).Take(3).ToList();
            Check(wrong.Count == 0, $"kfapi: every {what} state's type is its object's (Knowledge.Info)", string.Join("; ", wrong));
            if (what != "player") continue;
            held = list.Select(s => s.Id).FirstOrDefault();
            var missing = expect.Where(kv => !list.Any(s => s.Id == kv.Key && s.Type == kv.Value)).Select(kv => $"0x{kv.Key:x8} {kv.Value}").ToList();
            Check(expect.Count == 2 && missing.Count == 0, $"kfapi: the granted Counter and Flags are listed with their types ({expect.Count} granted)",
                string.Join("; ", missing));
        }
        var st = Knowledge.ShareStatus;
        Note($"kfapi: {st}");
        Check(st is { ExperienceGuard: true, GuardReady: true }, "kfapi: the experience guard is ready with a player in game", st?.ToString() ?? "null");
        var ready = await Knowledge.WhenGuardReady(TimeSpan.FromSeconds(30));
        Check(ready is { GuardReady: true }, "kfapi: WhenGuardReady completes ready", ready?.ToString() ?? "null");
        if (held == 0) return;
        var r = Knowledge.For(p).TryWithholdExperience([held]);
        Check(r is { Ok: true, Outcome: KnowledgeGuardOutcome.Held } && Knowledge.ShareStatus is { GuardedIds: 1 },
            $"kfapi: TryWithholdExperience holds 0x{held:x8} ({r})");
        var rel = Knowledge.For(p).TryWithholdExperience([]);
        Check(rel.Ok && Knowledge.ShareStatus is { GuardedIds: 0 }, $"kfapi: an empty list releases it ({rel})");
        var gone = Knowledge.For(new EntityId(60)).TryWithholdExperience([held]);
        Check(gone.Outcome == KnowledgeGuardOutcome.PlayerNotInGame, $"kfapi: a player not in game is PlayerNotInGame, not Unavailable ({gone})");
    }

    // ------------------------------------------------------------------------------------------- quest rewards ------
    // Journal quests with XP rewards that this player can be made to finish with one grant: not rewarded yet, and the
    // last step's completion is a direct Bool requirement on a player object that is not set (the game's reward program
    // reads the player's own objects).
    private static List<(JournalQuest Quest, uint Done)> FinishableQuests(Player p) =>
        Journal.Quests()
            .Where(q => q.RewardExperience.Count > 0 && q.Steps.Count > 0)
            .Select(q => (Quest: q, Done: q.Steps[^1].Done))
            .Where(x => x.Done.Type == KnowledgeQueryType.SimpleBool &&
                        ((x.Done.Compare == KnowledgeCompare.Equals && x.Done.CompareValue == 1) ||
                         (x.Done.Compare == KnowledgeCompare.GreaterThan && x.Done.CompareValue == 0)) &&
                        x.Done.Id != x.Quest.EntryId && Knowledge.Info(x.Done.Id) is { IsPlayer: true } &&
                        Knowledge.For(p).Get(x.Done.Id)?.IsSet == false && Knowledge.For(p).Get(x.Quest.EntryId)?.IsSet == false)
            .Select(x => (x.Quest, x.Done.Id)).ToList();

    private async Task RunQuestXp()
    {
        var p = Players.All.FirstOrDefault(x => x.InGame);
        if (p is null)
        {
            Fail("questxp", "no player in game");
            return;
        }
        var gains = new List<PlayerExperienceGainedEvent>();
        using var sub = Events.On<PlayerExperienceGainedEvent>(e => { lock (gains) gains.Add(e); });
        var st = Knowledge.ShareStatus;
        Note($"questxp: {p.Name} (entity {p.Entity}); {st}");
        Check(st is { ExperienceGuard: true, QuestRewardGuard: true }, "questxp: the guard covers quest rewards on this build", st?.ToString() ?? "null");
        if (st is not { QuestRewardGuard: true }) return;
        var quests = FinishableQuests(p);
        Note($"questxp: {quests.Count} quests finishable with one grant: {string.Join(", ", quests.Take(6).Select(x => $"{x.Quest} done 0x{x.Done:x8}"))}");
        if (quests.Count < 2)
        {
            Fail("questxp", $"only {quests.Count} finishable quests");
            return;
        }
        PlayerExperienceGainedEvent[] For(uint entry) { lock (gains) return gains.Where(g => g.Entity == p.Entity && g.QuestEntryId == entry).ToArray(); }

        // 1. guarded: the quest is finished and marked rewarded, no XP is paid, the event reports what was withheld
        var (a, aDone) = quests[0];
        Knowledge.For(p).WithholdExperience([a.EntryId]);
        var withheld0 = Knowledge.ShareStatus?.QuestExperienceWithheld ?? 0;
        await Steps(10);
        var x0 = Xp(p);
        var ra = await Knowledge.For(p).GrantWith(aDone, 1, new KnowledgeGrantOptions { SuppressExperience = true });
        for (var i = 0; i < 60 && Knowledge.For(p).Get(a.EntryId)?.IsSet != true; i++) await Steps(1);
        await Steps(16);
        var x1 = Xp(p);
        var aEvents = For(a.EntryId);
        var withheld = (Knowledge.ShareStatus?.QuestExperienceWithheld ?? 0) - withheld0;
        Note($"questxp: guarded {a} ({a.DisplayName}): grant {ra}; events {string.Join("; ", aEvents.Select(g => g.ToString()))}; withheld {withheld}");
        Check(ra.Ok && Knowledge.For(p).Get(a.EntryId)?.IsSet == true, $"questxp: the guarded quest {a.Name} was finished and marked rewarded", ra.ToString());
        Check(x1 == x0, $"questxp: no XP paid for the guarded quest (before {x0}, after {x1})");
        Check(aEvents.Length >= 1 && aEvents.All(g => g.Withheld && g.Amount > 0 && g.Source == ExperienceSource.Quest),
            $"questxp: PlayerExperienceGainedEvent reports the withheld reward ({string.Join("; ", aEvents.Select(g => g.ToString()))})");
        Check(withheld > 0 && withheld == (ulong)aEvents.Sum(g => (long)g.Amount),
            $"questxp: ShareStatus.QuestExperienceWithheld grew by the reported amounts ({withheld})");
        Knowledge.For(p).WithholdExperience([]);

        // 2. the control: not guarded, the quest pays and its event carries the entry id
        var (b, bDone) = quests[1];
        var rb = await Knowledge.For(p).GrantWith(bDone, 1, new KnowledgeGrantOptions { SuppressExperience = true });
        for (var i = 0; i < 60 && Knowledge.For(p).Get(b.EntryId)?.IsSet != true; i++) await Steps(1);
        await Steps(16);
        var x2 = Xp(p);
        var bEvents = For(b.EntryId);
        Note($"questxp: control {b} ({b.DisplayName}): grant {rb}; events {string.Join("; ", bEvents.Select(g => g.ToString()))}");
        Check(rb.Ok && Knowledge.For(p).Get(b.EntryId)?.IsSet == true, $"questxp: the control quest {b.Name} was finished and marked rewarded", rb.ToString());
        Check(x2 != x1, $"questxp: the control quest's XP was paid (before {x1}, after {x2})");
        Check(bEvents.Length >= 1 && bEvents.All(g => !g.Withheld && g.Amount > 0 && g.Source == ExperienceSource.Quest),
            $"questxp: its PlayerExperienceGainedEvent carries QuestEntryId 0x{b.EntryId:x8} ({string.Join("; ", bEvents.Select(g => g.ToString()))})");
        Note($"questxp: {Knowledge.ShareStatus}; {Progression.Get(p.Entity)}");
    }

    private async Task<KnowledgeCatchUpProgress?> WaitFinal(KnowledgeCatchUp c, int steps)
    {
        for (var i = 0; i < steps && !c.Completion.IsCompleted; i++) await Steps(1);
        return c.Completion.IsCompleted ? c.Completion.Result : null;
    }

    private static string SafeRead(string path)
    {
        try
        {
            return File.Exists(path) ? File.ReadAllText(path) : "";
        }
        catch (IOException)
        {
            return "";
        }
    }

    private static void TryDelete(string path)
    {
        try
        {
            File.Delete(path);
        }
        catch (IOException) { }
    }
}
