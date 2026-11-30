## Edit it from a data pack

This registry has one entry per kind of map marker (49 on this build: altars, spires, dungeons, custom pins, ...), named by the
kind's own 32-bit id: `game:marker_1095684e`. The id never depends on where the kind sits in the game's list, so a game update
that reorders the list moves no edit; a kind the game drops refuses the edits naming it. Each entry's display name is the kind's
name in the game's text where it has one (few kinds have one), else a name made from its icon's name in the game's data (the
icon catalog's `well_plant` gives "Well Plant"), else one made from the id ("Marker 1095684e").

`fastTravelAction` says whether the map offers its fast-travel action on markers of that kind and draws them as fast-travel points,
**on the player's own game** (true for six kinds on this build). It is presentation, not permission:

- `"select": "game:marker_6a56c5b3", "field": "fastTravelAction", "op": false` stops the map offering fast travel on that kind.
- Setting it **true** on another kind lets the map's own code treat that kind as a fast-travel point (what the map then shows is not
  checked in a real game); whether a player may travel there stays the game's and the server's rule, which check the destination
  separately. A kind made a "fast-travel point" here is not a destination the server accepts.

Every field applies after a **restart** of the player's game, and only from `GameStart`.

## Edit it from C#

```csharp
[RegistryEntryPoints(RegistryEntryPoint.GameStart)]
public sealed class QuietMap : Mod
{
    public override void OnRegistry(RegistryContext context)
    {
        if (!Kiln.Registry.Registries.Available) return;
        Kiln.Registry.Registries.For(context).Alter(stage =>
        {
            var spire = stage.MapMarkerLooks["game:marker_a17072be"];
            spire.FastTravelAction = false;
        });
    }
}
```

`RegistryStage.MapMarkerLooks` holds `MapMarkerLookEntry` values by Kiln id; `DisplayName` names the kind as the paragraph above
says. On a dedicated server the stage skips these edits with an informational line (`client-only field: it applies on each
player's own game`): the server has no marker settings.

## Views

`RegistryViews.Find("mapMarkerLooks")` is the stable view of the kinds and their flags as the stage composed them on this player's
game.

## Worked example

No fast-travel action on one kind of marker:

```json
{
  "format": 1,
  "registry": {
    "alter": [
      { "registry": "mapMarkerLooks", "select": "game:marker_a17072be", "field": "fastTravelAction", "op": false }
    ]
  }
}
```

A pack of these edits alone is a look each player chooses for their own game: give it `"side": "client"`. The server needs
nothing.

## In multiplayer

The values are **client-authored**: each player's game composes its own from the mods it has, at its own start. They are never
sent to a server, never received from one and **never compared when a player joins** (`joinedClient: localOnly`; they are not part
of the join's registry values). The server decides where a player may travel whatever a player's map offers. In a mod that runs on
both sides (`"side": "both"`), the dedicated server skips these edits (an informational line in kiln.log and registry.json
`skipped`, never a refusal) and applies its shared ones.

## Known limits

- Not checked in a real game yet: the native tests write the flag of one kind into a copy of the marker data with Kiln's real boot
  writer (only that kind's byte changes, wherever the list puts it), and Kiln's offline client proof, run with the release, reads, writes and reverts it on
  a copy of the client's own data; a map offering or hiding the action has not been seen.
- `fastTravelAction` is presentation only: it grants no fast-travel destination.
- A name made from an icon's name is the game's data's, not a text the game shows; most kinds have no text of their own.
- The kinds' other settings (icon, label, colours, zoom steps) are not in this registry.
