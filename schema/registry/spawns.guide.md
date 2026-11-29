## Edit it from a data pack

An entry is one of the game's natural spawners: a template the world's scene places that brings creatures near players (a
wolf pack's den, a scattering of critters). Its id is its template's, as a creature's is. Every field applies **now**: each
spawner reads its template's values at its next update, also spawners already in the world. Edits use the same shape as every
registry ([items](items.md#edit-it-from-a-data-pack)):

- `"field": "maxAlive", "op": 2`: at most two of the spawner's creatures alive at once (`0` is no limit: the game's own value
  for most spawners, every wolf den among them, so `{"mul": ...}` or `Math.Min` on a 0 keeps it unlimited);
- `"field": "amount.max", "op": {"mul": 2}`: twice as many at most in one spawn (`amount.min`, `amount.max`: 0 to 255);
- `"field": "timeout.min", "op": 120`: at least two minutes between spawns (`timeout.initial`, `.min`, `.max`, in seconds);
- `"field": "range.max", "op": 40`: creatures appear up to 40 m from the spawner;
- `respawn` (it spawns again once its creatures are gone) and `despawnRange` (how far players must be before its creatures may go).

The world setting for how many spawners run (Few to Extreme) and a scene node's own scaling switches stay the game's: they are
not part of a spawner's values.

## Edit it from C#

```csharp
[RegistryEntryPoints(RegistryEntryPoint.GameStart)]
public sealed class FewerWolves : Mod
{
    public override void OnRegistry(RegistryContext context)
    {
        if (!Kiln.Registry.Registries.Available) return;
        var registry = Kiln.Registry.Registries.For(context);
        registry.Alter(stage =>
        {
            foreach (var spawner in stage.Spawns.Select("game:spawnpoints_*wolf*"))
                spawner.MaxAlive = spawner.MaxAlive == 0 ? 2 : Math.Min(spawner.MaxAlive, 2);  // 0: no limit
        });
    }
}
```

`stage.Spawns` holds `SpawnerEntry`s (`Amount`, `MaxAlive`, `Range`, `Timeout`, `Respawn`, `DespawnRange`).

## Views

`RegistryViews.Find("spawns")` is the stable view of every natural spawner; it reads the values the stage and the live edits composed.

## Worked example

Wolf dens keep at most two wolves alive and wait at least two minutes between spawns:

```json
{
  "format": 1,
  "registry": {
    "alter": [
      { "registry": "spawns", "select": "game:spawnpoints_*wolf*", "field": "maxAlive", "op": 2 },
      { "registry": "spawns", "select": "game:spawnpoints_*wolf*", "field": "timeout.min", "op": 120 }
    ]
  }
}
```

## In multiplayer

The server spawns: every field is server-only (`serverOnly`), so a vanilla client may join and sees the server's creatures.

## Known limits

- The game runs a natural spawner only near players: a playerless lab proves the mapping (write, read back, revert), not a spawn.
- What a spawner brings (its entries and their weights) is not a field yet; Kiln's `Gameplay.ReplaceNaturalSpawns` still swaps a
  natural spawn's template per spawn.
- Not yet seen in a real game: a spawner following an edit while a player is near.
