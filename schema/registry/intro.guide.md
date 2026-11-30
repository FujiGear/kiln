## Edit it from a data pack

This registry has one entry, `game:intro`: the timing of the start-up logos and the main menu's fade-in **on the player's own
game**, in seconds. Its display name is Intro.

- `logoFade`: how long each start-up logo takes to fade in and out (1.6 on this build).
- `logoHold`: how long each logo stays on screen between its fades (1.5).
- `afterLogos`: the pause after the last logo before the main menu (0.6).
- `menuFade`: how long the main menu takes to fade in (1.75).

`"field": "logoHold", "op": 0.2` shows each logo for a fifth of a second; `"op": {"mul": 0.5}` halves a time. Times are seconds in
JSON (the game keeps nanoseconds); the range is the storage's full range, Kiln adds no limits of its own. Every field applies
after a **restart** of the player's game, and only from `GameStart`.

## Edit it from C#

```csharp
[RegistryEntryPoints(RegistryEntryPoint.GameStart)]
public sealed class QuickStart : Mod
{
    public override void OnRegistry(RegistryContext context)
    {
        if (!Kiln.Registry.Registries.Available) return;
        Kiln.Registry.Registries.For(context).Alter(stage =>
        {
            var intro = stage.Intro;
            intro.LogoFade = TimeSpan.FromSeconds(0.25);
            intro.LogoHold = TimeSpan.FromSeconds(0.2);
            intro.AfterLogos = TimeSpan.Zero;
            intro.MenuFade = TimeSpan.FromSeconds(0.5);
        });
    }
}
```

`RegistryStage.Intro` is the one `IntroEntry`; each time is a `TimeSpan`. On a dedicated server the stage skips these edits with an
informational line (`client-only field: it applies on each player's own game`): a server shows no intro.

## Views

`RegistryViews.Find("intro")` is the stable view of the one entry and the times the stage composed on this player's game.

## Worked example

A quicker start: short logos, no pause, a quick menu fade:

```json
{
  "format": 1,
  "registry": {
    "alter": [
      { "registry": "intro", "select": "game:intro", "field": "logoFade", "op": 0.25 },
      { "registry": "intro", "select": "game:intro", "field": "logoHold", "op": 0.2 },
      { "registry": "intro", "select": "game:intro", "field": "afterLogos", "op": 0 },
      { "registry": "intro", "select": "game:intro", "field": "menuFade", "op": 0.5 }
    ]
  }
}
```

A pack of these edits alone is a look each player chooses for their own game: give it `"side": "client"`. The server needs
nothing.

## In multiplayer

The values are **client-authored**: each player's game composes its own timing from the mods it has, at its own start. They are
never sent to a server, never received from one and **never compared when a player joins** (`joinedClient: localOnly`; they are
not part of the join's registry values). In a mod that runs on both sides (`"side": "both"`), the dedicated server skips these
edits (an informational line in kiln.log and registry.json `skipped`, never a refusal) and applies its shared ones.

## Known limits

- The logos play right after the game starts. Whether Kiln's values are in place before the first logo shows is **not checked in
  a real game yet**: Kiln writes them when the game's data is ready, and the start-up sequence may already be reading the game's
  own by then.
- Not seen in a real game: the native tests write each time into a copy of the game's data with Kiln's real boot writer (seconds
  in, nanoseconds in the copy), and Kiln's offline client proof, run with the release, reads, writes and reverts each one on a copy of the client's own
  data.
- The logos themselves (their images, sounds and colours) are not in this registry.
