## Edit it from a data pack

This registry has one entry, `game:difficulty_ui`: the steps of the world settings menu's sliders **on the player's own game**.
Its display name is Difficulty Sliders. Each field is the ordered list of numbers one slider offers when a player creates a world
or changes its settings (`enemyDamage` is the enemy damage slider: 0.25, 0.5, 0.75, 1, 1.25, 1.5, 1.75, 2 and 2.5 on this build).

- A list is the whole slider: `"field": "enemyDamage", "list": {"replace": [0.5, 1, 2, 4]}` gives the slider those four steps, in
  that order. The menu shows them in the order you write them; several of the game's own lists run from high to low
  (`playerHealth`: 4 down to 0.25), so keep the order you want players to see. One step: `"field": "enemyDamage[2]", "op": 0.8`.
- A list may be **longer or shorter** than the game's: `{"append": [3]}`, `{"remove": [0.25]}` and `{"clear": true}` work as on
  every list of plain values ([README](README.md#registry-only-packs-choosing-clients), "Lists").
- `dayTime`, `nightTime` and `starvingTime` are in **minutes**, as the menu shows them (`dayTime`: 2 to 60). The other lists are
  the factors the menu shows (or, for `flameLevelFogRemoval`, Flame levels 1 to 11).
- The steps change what the menu **offers**. They do not change a world's settings, the bounds the game clamps a Custom world's
  settings into ([difficulty](difficulty.md)), or the named presets (`difficultyPresets`). A step outside those bounds is offered,
  then clamped by the game where it clamps.
- `durability` and `worldRefreshTime` are in the game's data, but no game code is known to read them on this build: an edit of
  them is refused with that reason, never silently kept.

Every field applies after a **restart** of the player's game, and only from `GameStart`.

## Edit it from C#

```csharp
[RegistryEntryPoints(RegistryEntryPoint.GameStart)]
public sealed class FinerSliders : Mod
{
    public override void OnRegistry(RegistryContext context)
    {
        if (!Kiln.Registry.Registries.Available) return;
        Kiln.Registry.Registries.For(context).Alter(stage =>
        {
            var menu = stage.DifficultyUi;
            menu.EnemyDamage.Replace([0.1, 0.25, 0.5, 1, 2, 4, 8]);
            menu.DayTime.Append(90);  // minutes
        });
    }
}
```

`RegistryStage.DifficultyUi` is the one `DifficultyUiEntry`; each slider is a list of `double`s. On a dedicated server the stage
skips these edits with an informational line (`client-only field: it applies on each player's own game`): the server has no
settings menu.

## Views

`RegistryViews.Find("difficultyUi")` is the stable view of the one entry and the lists the stage composed on this player's game.
It is not a world's settings: those are the server's or the hosting game's.

## Worked example

A menu with finer enemy damage steps and longer days to choose from:

```json
{
  "format": 1,
  "registry": {
    "alter": [
      { "registry": "difficultyUi", "select": "game:difficulty_ui", "field": "enemyDamage", "list": { "replace": [0.1, 0.25, 0.5, 1, 2, 4, 8] } },
      { "registry": "difficultyUi", "select": "game:difficulty_ui", "field": "dayTime", "list": { "append": [90, 120] } }
    ]
  }
}
```

A pack of these edits alone is a look each player chooses for their own game: give it `"side": "client"`. The server needs
nothing.

## In multiplayer

The values are **client-authored**: each player's game composes its own lists from the mods it has, at its own start. They are
never sent to a server, never received from one and **never compared when a player joins** (`joinedClient: localOnly`; they are
not part of the join's registry values, `kiln.registry.boot`). A server cannot change a player's menu, and one player's lists
change nobody else's. In a mod that runs on both sides (`"side": "both"`), the dedicated server skips these edits (an
informational line in kiln.log and registry.json `skipped`, never a refusal) and applies its shared ones.

## Known limits

- Not checked in a real game yet: the native tests write the lists into a copy of the menu's data with Kiln's real boot writer
  (in place and longer or shorter), and Kiln's offline client proof, run with the release, reads, writes and reverts each list on a copy of the client's
  own data; a player's menu showing the new steps has not been seen.
- The menu copies the steps when it builds its settings section; a list of no steps, or of many, has not been tried in the game.
- `durability` and `worldRefreshTime` have no known reader on this build: their edits are refused.
- The menu's preset descriptions and comparisons are copies of their own, not in this registry.
