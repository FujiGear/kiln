## Edit it from a data pack

This registry has one entry, `game:map_zoom`: the map's zoom levels **on the player's own game**. Its display name is Map Zoom.
`levels` is the list of the map's zoom levels in the game's order, five on this build, each with its `scale` (16, 8, 4, 2 and 0.7).
It is a look, not a rule: the server has no map screen.

- One level: `"field": "levels[3].scale", "op": 1.5`. A relative edit works too: `"field": "levels[*].scale", "op": {"mul": 2}`
  doubles every level's scale.
- The levels are written **in place**: the number of levels cannot change. An edit that appends, removes or replaces levels with a
  list of another length is refused at the start (kiln.log and registry.json say why); each level's other settings (the map's
  contour lines at that level) stay the game's.
- The map menu takes its zoom steps from the first four levels; the map's drawing reads every level, the fifth too.

The scale's range is the storage's full range (a 32-bit float): Kiln adds no limits of its own. Every field applies after a
**restart** of the player's game, and only from `GameStart`.

## Edit it from C#

```csharp
[RegistryEntryPoints(RegistryEntryPoint.GameStart)]
public sealed class WiderMap : Mod
{
    public override void OnRegistry(RegistryContext context)
    {
        if (!Kiln.Registry.Registries.Available) return;
        Kiln.Registry.Registries.For(context).Alter(stage =>
        {
            var levels = stage.MapZoom.Levels;
            for (var i = 0; i < levels.Count; i++)
                levels[i].Scale = levels[i].Scale * 2;  // the value below this mod
        });
    }
}
```

`RegistryStage.MapZoom` is the one `MapZoomEntry`; `Levels` is a list of `MapZoomLevel` (`Scale`, a `double`). On a dedicated
server the stage skips these edits with an informational line (`client-only field: it applies on each player's own game`): the
server has no map screen.

## Views

`RegistryViews.Find("mapZoom")` is the stable view of the one entry and the levels the stage composed on this player's game.

## Worked example

Every level twice as far out, the closest one a little closer in:

```json
{
  "format": 1,
  "registry": {
    "alter": [
      { "registry": "mapZoom", "select": "game:map_zoom", "field": "levels[*].scale", "op": { "mul": 2 } },
      { "registry": "mapZoom", "select": "game:map_zoom", "field": "levels[4].scale", "op": 1 }
    ]
  }
}
```

A pack of these edits alone is a look each player chooses for their own game: give it `"side": "client"`. The server needs
nothing.

## In multiplayer

The values are **client-authored**: each player's game composes its own zoom levels from the mods it has, at its own start. They
are never sent to a server, never received from one and **never compared when a player joins** (`joinedClient: localOnly`; they
are not part of the join's registry values). A server cannot change a player's map, and one player's zoom changes nobody else's.
In a mod that runs on both sides (`"side": "both"`), the dedicated server skips these edits (an informational line in kiln.log
and registry.json `skipped`, never a refusal) and applies its shared ones.

## Known limits

- Not checked in a real game yet: the native tests write a level's scale into a copy of the map's data with Kiln's real boot
  writer (only that level's four bytes change), and Kiln's offline client proof, run with the release, reads, writes and reverts it on a copy of the
  client's own data; a map that zooms differently has not been seen.
- The number of levels cannot change (written in place).
- Which scale reads as closer or farther, and how far the map then shows, is the game's: a scale far outside the game's own may
  draw the map oddly; not tried.
