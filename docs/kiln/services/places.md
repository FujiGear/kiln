# Places (Kiln.Blocks, since 0.2.0-dev.31.35, mod API 0.2.32)

The game's named places at a position: "Thornhold", "Huckster Square", "Hollow Halls", "Grind Teeth Grotto". Asked for by
Living Legends (#35, Marshall) for villager lines that name where the player is.

```csharp
if (Places.Ready && Places.At(player.Position!.Value) is { } here)   // Ready: read off the tick thread at world start
    Npcs.Say(gunther.Entity, $"So this is {here.DisplayName}.");

[Subscribe] void OnPlace(PlaceChangedEvent e)   // a player walked into another place
{
    if (e.To is { Kind: PlaceKind.Dungeon } d) Notices.Show(e.Player, $"{d.DisplayName}: stay close.");
}
```

| Member | What |
|---|---|
| `Places.At(position)` | the place the position is in, the most specific one when places nest (the smallest space first: a district before the capital); null when none |
| `Places.AllAt(position)` | every place it is in, the most specific first |
| `Places.Nearest(position, maxDistance = 1000)` | the place whose marker is nearest along the ground, within that many metres ("near Thornhold") |
| `Places.All`, `Places.Available` | every place (706 on this build); whether they are read (on the tick thread: now, without waiting) |
| `Places.Ready`, `Places.WhenReady` | (since 0.2.0-dev.32.3) the places are read; a task that completes `true` when they are, `false` when this build's data cannot be read or the world changes before the read finishes |
| `Place.Kind` | `Region` (an area the map names without an icon: a district, a lake, a peak, a ruined village), `Dungeon` (Hollow Halls, dungeons, ancient vaults, hidden tombs, shroud lairs, elixir wells), `PointOfInterest` (villages, camps, farms, mines, caves, enemy camps, flame shrines, spires, obelisks, night sanctums, balefires, gem forges) |
| `Place.Category` | the admin map's category id: `area`, `village`, `camp`, `farm`, `mine`, `cave`, `enemy-camp`, `flame-shrine`, `ancient-spire`, `fast-travel`, `ancient-obelisk`, `night-sanctum`, `balefire`, `gem-forge`, `hollow-halls`, `dungeon`, `ancient-vault`, `tomb`, `shroud-lair`, `elixir-well`; `other` for a marker type this Kiln does not know |
| `Place.DisplayName`, `DisplayNameSource`, `DisplayNameIn(language)` | the name players see, never null, as every Kiln `DisplayName` ([display-names.md](../modding/display-names.md)): the game's text of `NameTag` (the game's text language on a game client; English from a Kiln catalog on a dedicated server, whose own data has no texts), else one made from `DebugName` |
| `Place.DebugName`, `NameTag`, `Position`, `Radius`, `Contains(position)` | the template's name (stable), the name's loca tag, where its map marker stands, how far it reaches, whether a position is in its space |
| `PlaceChangedEvent` | `Player`, `From`, `To` (null: none), `Position`: the most specific place a player is in changed |

**Where it comes from.** The game's own world data, read once per world through kiln.assets (any thread after that;
capability `world.places`): the places whose name a player discovers when walking in (templates with the game's
`Location` component in the world's global chunk, each with its trigger range: a sphere, or a box turned as it is placed,
with an offset) and the big dungeons' boxes from the scene. The same bytes on a dedicated server, a game that hosts and a
joined client. The kind comes from the marker type; a server does not load the game's marker registry (it is UI data), so
Kiln ships the ids of the types the places use. Static evidence: [docs/re/map.md](../../re/map.md) section 5b.

**When it is read** (since 0.2.0-dev.32.3; Living Legends, PR #47 review). The table is the world's global chunk and about
600 templates, and the first `Places` call used to read it on the caller's thread: on the tick thread, a hitch mid-play.
Kiln now reads it off the tick thread (a thread-pool thread) as soon as a world is there (a server world starting or
running: a dedicated server, a game that hosts; a joined game), and publishes it whole, at once, when it is done (about a
second). The tick thread never reads it and never waits for it: a call there before it is ready
(`At`, `AllAt`, `Nearest`, `All`) throws `KilnUnavailableException` for `world.places` saying it is still being read (the
capability is pending), and starts the read if none runs; `Available` is false then. So on the tick thread check
`Places.Ready` (no wait, no exception) or `await Places.WhenReady` (it resumes on your scheduler; `false`: this build's data
cannot be read for this world, or the world changed before the read finished). A world change resets the table and
`Ready`; an unfinished old `WhenReady` completes `false`, and asking again gets the new world's task. A read from the
previous world cannot publish into the next one. Off the tick thread (a mod's own worker) a call waits for the read as
every call did before. Data that is not there yet (resources still loading) is tried again after 10 s; data of another
shape (another game build) is not read again in that world and turns `world.places` off with the reason.

**The event.** Kiln looks where each player in game stands about twice a second, only while a handler of
`PlaceChangedEvent` listens, and posts on the tick thread when their most specific place changed (also to or from none).
The first look after you subscribe (or after a world load, or once the places are read) only learns where everyone is,
and so does a player's first look after a join; a player who leaves posts nothing. Server side.

**Limits.** The space of a place is read from its trigger range; the game's own in-range test was not disassembled. A
radius is read as a sphere. A place with three sizes (238 of them, the capital and most towns and lakes among them) is
read as a box of those half sizes, turned as the placement is (both checked against the game's own data, docs/re/map.md
5b, not against the game's test): if the game tests an ellipsoid or a cylinder there instead, the corners of a big box
differ from the game's by tens of metres, while well inside and near the middle of each side the answer is the same. Treat
`Contains` and `At` near the edge of a big place as approximate. A biome is not a place: `Biomes.At` answers that.
