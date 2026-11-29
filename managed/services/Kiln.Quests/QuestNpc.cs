// SPDX-License-Identifier: MIT
// The NPC a condition or an action is about (QuestContext.NpcTemplate, since 0.2.0-dev.31.33): one predicate or action
// for every villager that shares a dialogue (Living Legends #27). An option the player picks names the NPC's entity;
// the game's menu asks the engine ahead, per NPC of a dialogue, so there the NPC is the manifest's npcs entry
// (native/services/quests/questpack.cpp: a shared dialogue's conditions are kept per NPC), and its entity is the bound
// one or the template's entity nearest the player.
namespace Kiln;

internal static class QuestNpc
{
    /// <summary>The template of an NPC entity (a clone's own GUID); Empty when it has none or kiln.spawn cannot say.</summary>
    internal static Guid TemplateOf(EntityId npc)
    {
        if (npc.IsNone) return Guid.Empty;
        try
        {
            return Spawn.Available && Spawn.Inspect(npc)?.Template is { } g ? g : Guid.Empty;
        }
        catch (Exception e) when (e is NotSupportedException or InvalidOperationException or SpawnException)
        {
            return Guid.Empty;
        }
    }

    /// <summary>The condition context with the NPC entity and its template filled in.</summary>
    internal static QuestContext About(QuestContext c, EntityId npc) => c with { Npc = npc, NpcTemplate = TemplateOf(npc) };

    /// <summary>The action context with the NPC entity and its template filled in.</summary>
    internal static QuestActionContext About(QuestActionContext c, EntityId npc) => c with { Npc = npc, NpcTemplate = TemplateOf(npc) };

    // ---- the game's menu: an npcs entry of the manifest -> its entity near the holder ------------------------------

    private const long CacheMs = 1000;
    private static readonly Dictionary<Guid, (long At, IReadOnlyList<EntityId> Entities)> ByTemplate = [];

    /// <summary>Forgets what was found (a new world).</summary>
    internal static void Forget() => ByTemplate.Clear();

    /// <summary>The condition context for an NPC of the boot build (<see cref="NativeNpcInfo"/>) and a holder: its
    /// template, and its entity (the bound one, else the one nearest the holder; None when none is in the world).</summary>
    internal static QuestContext About(QuestContext c, NativeNpcInfo npc, QuestHolder holder)
    {
        var entity = Dialogues.BoundEntity(npc.FullId);
        if (entity.IsNone) entity = Nearest(EntitiesOf(npc.Guid), QuestObjectives.PositionOf(holder), Position);
        return c with { Npc = entity, NpcTemplate = npc.Guid };
    }

    private static IReadOnlyList<EntityId> EntitiesOf(Guid template)
    {
        var now = Environment.TickCount64;
        if (ByTemplate.TryGetValue(template, out var hit) && now - hit.At < CacheMs) return hit.Entities;
        IReadOnlyList<EntityId> found;
        try
        {
            found = Spawn.Available ? Spawn.Find(template, max: 8) : [];
        }
        catch (Exception e) when (e is NotSupportedException or InvalidOperationException or SpawnException)
        {
            found = [];
        }
        ByTemplate[template] = (now, found);
        return found;
    }

    private static WorldPosition? Position(EntityId e) => World.Available && World.TryGetPosition(e, out var p) ? p : null;

    /// <summary>The entity nearest <paramref name="to"/>; the first one when the place is unknown; None when there are none.</summary>
    internal static EntityId Nearest(IReadOnlyList<EntityId> entities, WorldPosition? to, Func<EntityId, WorldPosition?> positionOf)
    {
        if (entities.Count == 0) return EntityId.None;
        if (entities.Count == 1 || to is not { } at) return entities[0];
        var best = entities[0];
        var bestD = double.MaxValue;
        foreach (var e in entities)
        {
            if (positionOf(e) is not { } p) continue;
            var d = p.DistanceTo(at);
            if (d < bestD)
            {
                best = e;
                bestD = d;
            }
        }
        return best;
    }
}
