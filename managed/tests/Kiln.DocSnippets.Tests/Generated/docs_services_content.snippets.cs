// Made by tools/docs-site/snippets.py from docs/kiln/services/content.md: do not edit; edit the page or
// tools/docs-site/snippets.json and run python3 -I tools/docs-site/snippets.py
#pragma warning disable CS1591

namespace DocSnippets.docs_services_content_1
{
#line 191 "docs/kiln/services/content.md"
public sealed class FixedLootLevel : Mod
{
    private IDisposable? _roll;

    public override void OnLoad()
    {
        if (!Capabilities.Is("content.loot_roll")) return;
        _roll = Content.OnRoll((ref LootRoll roll) => roll.SetExactLevel(25));
    }

    public override void OnUnload() => _roll?.Dispose();
}
#line default
}

namespace DocSnippets.docs_services_content_2
{
    using System.Threading;
#line 218 "docs/kiln/services/content.md"


public sealed class OpenerLevelLootFloor : Mod
{
    private IDisposable? _roll;
    private Dictionary<EntityId, float> _levels = new();

    public override void OnLoad()
    {
        if (!Capabilities.Is("content.loot_roll")) return;
        Context.Tick.Pre += CaptureLevels;
        _roll = Content.OnRoll((ref LootRoll roll) =>
        {
            var levels = Volatile.Read(ref _levels);
            if (!roll.Opener.IsNone && levels.TryGetValue(roll.Opener, out var floor))
                roll.SetFloor(floor);
        });
    }

    private void CaptureLevels(in TickInfo tick)
    {
        var next = new Dictionary<EntityId, float>();
        if (Capabilities.Is("kiln.players") && Capabilities.Is("kiln.progression"))
        {
            foreach (var player in Players.All)
                if (Progression.Get(player.Entity) is { HasLevel: true } snapshot)
                    next[player.Entity] = snapshot.Level;
        }
        Volatile.Write(ref _levels, next);
    }

    public override void OnUnload() => _roll?.Dispose();
}
#line default
}
