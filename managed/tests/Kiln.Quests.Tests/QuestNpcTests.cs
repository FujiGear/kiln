// SPDX-License-Identifier: MIT
// Living Legends #27 (since 0.2.0-dev.31.33): the NPC being talked to in the conditions and actions, so one predicate or
// action serves every villager that shares a dialogue. Without a game: the contexts, the manifest's per-NPC conditions
// and the choice of the NPC's entity.
using Kiln;
using Xunit;

namespace Kiln.QuestTests;

public class QuestNpcTests
{
    private static readonly Guid Hugo = new("0b1c2d3e-4f50-6172-8394-a5b6c7d8e9f0");

    [Fact]
    public void A_context_names_the_npc_template_and_its_game_id()
    {
        var c = new QuestContext(QuestHolder.Synthetic("ada"), null, new EntityId(2034), "legends") { NpcTemplate = Hugo };
        Assert.Equal(Hugo, c.NpcTemplate);
        Assert.Equal(NativeIds.Fnv(Hugo), c.NpcId);  // Villager.NpcId and SurvivorId use the same FNV-1a of the GUID
        Assert.Equal(0u, new QuestContext(QuestHolder.World, null, EntityId.None, "legends").NpcId);
    }

    [Fact]
    public void An_action_passes_its_npc_to_the_option_s_condition()
    {
        var a = new QuestActionContext(QuestHolder.Synthetic("ada"), null, new EntityId(2034), "legends") { NpcTemplate = Hugo };
        var c = a.Condition;
        Assert.Equal((new EntityId(2034), Hugo, NativeIds.Fnv(Hugo)), (c.Npc, c.NpcTemplate, c.NpcId));
        Assert.Equal(a.NpcId, c.NpcId);
    }

    [Fact]
    public void One_predicate_answers_for_each_npc()
    {
        var seen = new List<uint>();
        var come = QuestCondition.When(ctx =>
        {
            seen.Add(ctx.NpcId);
            return ctx.NpcId == NativeIds.Fnv(Hugo);
        });
        var other = new Guid("11111111-2222-4333-8444-555555555555");
        Assert.True(QuestActions.Holds(come, new QuestContext(QuestHolder.Synthetic("ada"), null, EntityId.None, "legends") { NpcTemplate = Hugo }));
        Assert.False(QuestActions.Holds(come, new QuestContext(QuestHolder.Synthetic("ada"), null, EntityId.None, "legends") { NpcTemplate = other }));
        Assert.Equal([NativeIds.Fnv(Hugo), NativeIds.Fnv(other)], seen);
    }

    [Fact]
    public void The_manifest_names_the_npc_of_each_computed_condition()
    {
        // the shape native/services/quests/questpack.cpp writes for a dialogue two NPCs share and one only one opens
        const string raw = """
        {"mods":[{"id":"sh","ok":true,"knowledge":{},"quests":[],"markers":[],
          "lines":[{"dialogue":"sh:d","npc":"a","node":"hello","option":0,"line":"0x68446a2d"},
                   {"dialogue":"sh:d","npc":"b","node":"hello","option":0,"line":"0x68446a2d"}],
          "npcs":[{"id":"a","fullId":"sh:a","template":"NpcA","guid":"11111111-2222-4333-8444-555555555555","clone":false,"dialogue":"sh:d"},
                  {"id":"b","fullId":"sh:b","template":"NpcB","guid":"11111111-2222-4333-8444-666666666666","clone":false,"dialogue":"sh:d"}],
          "computed":[{"id":"0x6f5cf928","kind":"if","target":"sh:d","npc":"a","node":"hello","index":0},
                      {"id":"0x1fd32189","kind":"if","target":"sh:d","npc":"b","node":"hello","index":0},
                      {"id":"0xb9d0d174","kind":"available","target":"sh:q"}]}]}
        """;
        var m = Assert.Single(NativeQuests.Parse(raw));
        Assert.Equal(["a", "b", ""], m.Computed.Select(c => c.Npc));
        Assert.Equal([0x6f5cf928u, 0x1fd32189u, 0xb9d0d174u], m.Computed.Select(c => c.Id));
        Assert.Equal(2, m.Lines.Count);
        Assert.Equal(new Guid("11111111-2222-4333-8444-666666666666"), m.Npcs.Single(n => n.Id == "b").Guid);
    }

    [Fact]
    public void The_npc_s_entity_is_the_one_nearest_the_player()
    {
        var at = new Dictionary<uint, WorldPosition> { [1] = new(100, 0, 0), [2] = new(10, 0, 0), [3] = new(50, 0, 0) };
        WorldPosition? Pos(EntityId e) => at.TryGetValue(e.Value, out var p) ? p : null;
        EntityId[] three = [new(1), new(2), new(3)];
        Assert.Equal(new EntityId(2), QuestNpc.Nearest(three, new WorldPosition(0, 0, 0), Pos));
        Assert.Equal(new EntityId(1), QuestNpc.Nearest(three, new WorldPosition(99, 0, 0), Pos));
        Assert.Equal(new EntityId(1), QuestNpc.Nearest(three, null, Pos));  // no place for the player: the first
        Assert.Equal(new EntityId(9), QuestNpc.Nearest([new EntityId(9)], new WorldPosition(0, 0, 0), Pos));
        Assert.Equal(EntityId.None, QuestNpc.Nearest([], new WorldPosition(0, 0, 0), Pos));
    }
    // The game's menu asks every computed condition each second, per player: the NPC's entity must not cost a scan of
    // every entity in the world each time (Spawn.Find lists them all). A survivor's comes from the roster; any other
    // NPC's from Spawn.Find at most once per QuestNpc.SpawnCacheMs (review ll-api2).
    [Fact]
    public void The_npc_s_entities_come_from_the_roster_or_from_a_rare_world_scan()
    {
        var cache = new Dictionary<Guid, (long Until, IReadOnlyList<EntityId> Entities)>();
        var other = new Guid("11111111-2222-4333-8444-555555555555");
        var scans = 0;
        IReadOnlyList<EntityId>? Roster(Guid g) => g == Hugo ? [new EntityId(2034)] : null;
        IReadOnlyList<EntityId> Scan(Guid g)
        {
            scans++;
            return [new EntityId(77)];
        }
        for (long now = 0; now < 9_000; now += 1_000)
        {
            Assert.Equal([new EntityId(2034)], QuestNpc.EntitiesOf(cache, Hugo, now, Roster, Scan));
            Assert.Equal([new EntityId(77)], QuestNpc.EntitiesOf(cache, other, now, Roster, Scan));
        }
        Assert.Equal(1, scans);  // the survivor never; the other NPC once in 9 s
        QuestNpc.EntitiesOf(cache, other, QuestNpc.SpawnCacheMs, Roster, Scan);
        Assert.Equal(2, scans);
        // a survivor who is not in the world: none, and no scan either
        Assert.Empty(QuestNpc.EntitiesOf(cache, Hugo, 20_000, _ => [], Scan));
        Assert.Equal(2, scans);
    }
}
