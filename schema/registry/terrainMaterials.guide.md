## Edit it from a data pack

An entry is one of the game's terrain materials, named by a terrain material's cell id (1 to 127) in 8 hex digits (`game:terrain_00000002` is Cell 2). kiln.worldtables' names
(`GameMaterials`, `Cell<id>`) name the same materials ([services/worldtables.md](../../services/worldtables.md)).
Every field applies at the next **game start** (`restart`): Kiln writes it before the game reads its tables. Edits use the
same shape as every registry ([items](items.md#edit-it-from-a-data-pack)):

- `"field": "hardness", "op": "hard"` (soft, slightlyHard, moderatelyHard, hard, veryHard, unbreakable);
- `"field": "health", "op": {"mul": 2}`: twice as long to dig with the same tool;
- `"field": "breaks", "op": "stone"`: the class a tool's class modifier is for (none, wood, stone, metal);
- `"field": "blocksPerLoot", "op": 25`: one loot item per 25 dug;
- `loot` (the item digging gives back) is read-only.

A `MaterialTweakBlock` of the same field lies **below** a registry edit: the tweak leaves that field out (kiln.log names the
registry edit) and applies its other fields. A relative edit (`mul`, `add`) of a mod built for the Gate stacks on the value
beneath it, a tweak's included: a tweak's health 500 with such a mod's `{"mul": 2}` is 1000 (decision 5; `health` and
`blocksPerLoot`). A mod built before the Gate keeps computing on the game's value, and its edit replaces the tweak's, as does an
absolute value or `"base": "game"`. registry.json's result for a stacked field is still computed on the game's value (kiln.content
writes it before kiln.worldtables stacks); the value in effect is in `kiln/data/worldtables/status.json` (the tweak's `registry`
row, `"decision": "stacked"`) and in kiln.log.

## Edit it from C#

```csharp
[RegistryEntryPoints(RegistryEntryPoint.GameStart)]
public sealed class HarderMaterials : Mod
{
    public override void OnRegistry(RegistryContext context)
    {
        if (!Kiln.Registry.Registries.Available) return;
        var registry = Kiln.Registry.Registries.For(context);
        registry.Alter(stage =>
        {
            var m = stage.TerrainMaterials["game:terrain_00000002"];
            m.Health = m.Health * 2;
            m.BlocksPerLoot = 25;
        });
    }
}
```

`stage.TerrainMaterials` holds `TerrainMaterialEntry`s (`Hardness`, `Health`, `Breaks`, `BlocksPerLoot`, `Loot`). Restart fields are written at
**GameStart**; from a later entry point an edit is refused with `RestartRequired`.

## Views

`RegistryViews.Find("terrainMaterials")` is the stable view of every game terrain material; it reads the values the stage composed.

## Worked example

Cell 2 twice as tough, one loot item per 25 dug:

```json
{
  "format": 1,
  "registry": {
    "alter": [
      { "registry": "terrainMaterials", "select": { "id": "game:terrain_00000002" }, "field": "health", "op": { "mul": 2 } },
      { "registry": "terrainMaterials", "select": { "id": "game:terrain_00000002" }, "field": "blocksPerLoot", "op": 25 }
    ]
  }
}
```

## In multiplayer

The server digs: every field is server-only (`serverOnly`), so a vanilla client may join, and digs as the server says. Edits of
these fields ask nothing of players' games (as a `MaterialTweakBlock`'s strength does not).

## Known limits

- Only the game's own materials are entries; materials a mod adds (`TerrainMaterialBlock`) are kiln.worldtables' and not edited here.
- The loot item is read-only: the boot back-end writes no references.
- The server reads every field at each dig (docs/re/building.md 8); this release writes them at start only (a live back-end
  could make them apply at once).
- Not yet seen in a real game: a player's dig with an edited hardness or health, and the loot it gives.
