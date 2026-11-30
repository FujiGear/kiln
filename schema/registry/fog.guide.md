## Edit it from a data pack

This registry has one entry, `game:fog`: how the world's volumetric fog looks **on the player's own game**. Its display name is
Fog. It is a look, not a rule: the server has no fog, and where the Shroud is, how long a player can stay in it and what it does
to them are not here.

- The five fog materials are named structs, each with `density` (how much of it there is: a scale) and `extinction` (how much light
  it takes away per metre: how thick it looks): `decorative` (the world's ordinary fog), `dangerous` and `deadly` (the Shroud),
  `cloud` and `trees`. Each is its own material of the game's, never another's: `"field": "deadly.density", "op": 0.8`.
- `weather.rain`, `weather.snow` and `weather.blizzard` are the extinction each kind of weather adds.
- `barrier.dangerous` and `barrier.deadly` are the extinction of the walls of fog at the Shroud's borders.
- `height.density` and `height.extinction` are the height fog's material. The game replaces both with values of its own every
  frame on this build, so an edit of them would change nothing: it is refused with that reason, never silently kept.
- A relative edit (`"op": {"mul": 0.5}`) works on every value: `{"mul": 0.5}` of `decorative.density` halves the world's fog.

The numbers are the storage's full range (a 32-bit float): Kiln adds no limits of its own. Every field applies after a
**restart** of the player's game, and only from `GameStart`.

## Edit it from C#

```csharp
[RegistryEntryPoints(RegistryEntryPoint.GameStart)]
public sealed class ClearerAir : Mod
{
    public override void OnRegistry(RegistryContext context)
    {
        if (!Kiln.Registry.Registries.Available) return;
        Kiln.Registry.Registries.For(context).Alter(stage =>
        {
            var fog = stage.Fog;
            fog.Decorative.Density = fog.Decorative.Density * 0.5;  // the value below this mod
            fog.Weather.Rain = 0;
            fog.Barrier.Deadly = 0.8;
        });
    }
}
```

`RegistryStage.Fog` is the one `FogEntry`; each material is a struct (`FogDecorative`, `FogDeadly`, ...) of two `double`s. On a
dedicated server the stage skips these edits with an informational line (`client-only field: it applies on each player's own
game`): the server has no fog.

## Views

`RegistryViews.Find("fog")` is the stable view of the one entry and the values the stage composed on this player's game.

## Worked example

Half the ordinary fog, no extra fog in rain, and thicker walls at the deadly Shroud's borders:

```json
{
  "format": 1,
  "registry": {
    "alter": [
      { "registry": "fog", "select": "game:fog", "field": "decorative.density", "op": { "mul": 0.5 } },
      { "registry": "fog", "select": "game:fog", "field": "weather.rain", "op": 0 },
      { "registry": "fog", "select": "game:fog", "field": "barrier.deadly", "op": 0.8 }
    ]
  }
}
```

A pack of these edits alone is a look each player chooses for their own game: give it `"side": "client"`. The server needs
nothing.

## In multiplayer

The values are **client-authored**: each player's game composes its own fog from the mods it has, at its own start. They are never
sent to a server, never received from one and **never compared when a player joins** (`joinedClient: localOnly`; they are not part
of the join's registry values). A server cannot change a player's fog, and thinner fog on one player's screen changes nothing for
the others. In a mod that runs on both sides (`"side": "both"`), the dedicated server skips these edits (an informational line in
kiln.log and registry.json `skipped`, never a refusal) and applies its shared ones.

## Known limits

- Not checked in a real game yet: the native tests write each value into a copy of the fog's data with Kiln's real boot writer,
  and Kiln's offline client proof, run with the release, reads, writes and reverts each one on a copy of the client's own data; fog that looks different
  on a player's screen has not been seen.
- The game copies these values when its fog data changes (at the start, after Kiln's edit), not every frame: an edit needs a
  restart.
- `height.density` and `height.extinction` are replaced by the game every frame: their edits are refused.
- The fog's other settings (its noise, the camera fade, the height fog's heights, the clouds' scattering) are not in this
  registry.
