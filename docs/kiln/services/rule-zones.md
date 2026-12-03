# Rule zones and altar classes (Kiln.Rules, since 0.2.0-dev.32.16)

A mod marks areas of the world with rules, each a switch: **no building** (placing, dismantling, picking props up: the
hammer's undo is a dismantle), **no terraforming**, **no glider**, **no respawn here** and **visitors only** (players may
interact but not take). Exemptions are by permission group, permission node, admin or SteamID, and the host of a hosted
world is always exempt. Where zones overlap, the **smallest decides, and of two the same size the newest**. The zones are
kept with the world. What a zone says is the mod's choice (mechanism, not policy): Kiln has no default zone or rule.

A mod also marks a Flame Altar with an **altar class**: players who are not exempt cannot fast travel to it.

```csharp
if (!RuleZones.Available) return;    // Available also starts the service: ask it in OnLoad
var r = RuleZones.Set("spawn-hub", new RuleZone
{
    Name = "Town square", Shape = ZoneShape.Cylinder, Center = new(3800, 835, 1430), Radius = 40, Min = new(0, 800, 0), Max = new(0, 900, 0),
    Rules = ZoneRules.NoBuilding | ZoneRules.NoTerraforming | ZoneRules.NoGlider | ZoneRules.VisitorsOnly,
    Exempt = new RuleExemptions { Groups = ["admin", "builders"] },
});
// a market inside the town: a smaller zone with no rule lifts the town's rules inside it
if (r.Ok) r = RuleZones.Set("market", new RuleZone { Shape = ZoneShape.Box, Min = new(3790, 830, 1420), Max = new(3810, 850, 1440) });
if (!r.Ok) Log.Warn(r.Reason!);    // RuleUnavailable names the row that is off
```

```csharp
[Subscribe] void OnRefused(RuleZoneRefusedEvent e) => Log.Info($"{e.Player}: {e.Rule} in {e.Zone.DisplayName} ({e.Action})");
```

Server side (a dedicated server, or a game that hosts), tick thread. A game joined to a server has no zones of its own
(capability `wrong-side`): the server's Kiln enforces them, for players with Kiln and without.

## Members

| Member | What |
|---|---|
| `RuleZones.Available` | capability `rules.zones` (below). The first call starts the service (kiln.saves too) and takes up the world's saved zones: a mod that sets zones asks it in `OnLoad` |
| `RuleZones.AvailableRules` | the rules a zone can hold here: those none of whose rows is off (a rule whose hooks are still being installed counts) |
| `RuleZones.Set(key, zone)` | sets the calling mod's zone `key` (1 to 100 characters, the mod's own name), replacing the one it had (a replaced zone keeps its place in the order). Ok, `RuleUnavailable` (a rule's row is off: the reason names it; nothing changed), `NoAltar`, `TooMany` (1,024 per world) |
| `RuleZones.Remove(key)`, `Get(key)` | the calling mod's zone; `NotFound` / null when it has none |
| `RuleZones.All` | every mod's zones, in the order they were made |
| `RuleZones.At(position)` | the zone that decides there (`RuleZoneInfo`), null for none |
| `RuleZones.RulesFor(player, position)` | the rules that apply to that player there: the deciding zone's enforced rules, `None` when exempt |
| `RuleZones.LastAllowedRespawn(player)` | where the player last respawned with no zone refusing it (kept with the world, by SteamID) |
| `RuleZoneInfo` | `Key`, `Owner`, `DisplayName` (the name, else the key), `Zone`, `Active` (its mod is loaded and its area known), `Enforced` (the rules that hold now), `Reason` (why not active, or which rules wait and why), `Min`/`Max` (its box now), `Volume`, `Order` |
| `RuleZoneRefusedEvent` | a rule stopped a player: `Player`, `Zone`, `Rule`, `Action`, `Position`, `MovedTo` (a respawn) |
| `PlayerRuleZoneChangedEvent` | the zone deciding where a player stands changed (checked four times a second): `Player`, `From`, `To`, `Rules` (those that apply to the player) |

A bad value (an empty key, a box with no size, an unknown rule, a non-finite position, an empty group name) is an
`ArgumentException` naming it; a capability that is off is a `KilnUnavailableException`; what the server decides is a
`RuleZoneResult` with `Ok` and `Reason`.

## The zone

| `RuleZone` | What |
|---|---|
| `Name` | the zone's name for players and events (empty: the key) |
| `Rules` | `ZoneRules` flags; `None` is a zone that only decides its area (inside a bigger zone it lifts that zone's rules) |
| `Shape`, `Center`, `Radius`, `Min`, `Max` | a box (`Min`..`Max`, corners in any order), a sphere (`Center`, `Radius`) or an upright cylinder (`Center`, `Radius`, `Min.Y`..`Max.Y`) |
| `Altar` | a Flame Altar of `Build.Bases`: the zone is its base's build area, followed as the base grows (about every two seconds), held while the altar is gone, and found again after a restart by the base's centre (within 1 m) |
| `Exempt` | `RuleExemptions`: `Groups` (Kiln.Permissions groups: the player's own, their server user group's, inherited), `SteamIds`, `Permission` (a node), `Admins` (Kiln.Permissions' admins) |
| `VisitorKinds` | which hosts "visitors only" covers for interaction kinds (default all; `InteractionKinds.Container` keeps chests shut to taking and leaves stations open); needs `gameplay.kinds` |
| `RespawnFallback` | "no respawn": where a player goes who has no earlier allowed respawn point (null: the respawn stands, and the event says so) |
| `Persistent` | kept with the world (default); false: until the server stops |

## How each rule is enforced

Each rule uses the mechanism that already covers it, so nothing is duplicated:

| Rule | Mechanism | Rows it needs (besides `rules.zones`) |
|---|---|---|
| `NoBuilding` | a kiln.gameplay zone denying `Build` and `Break`: the game's own building code asks it on the server | `gameplay.build_hooks` |
| `NoTerraforming` | the same zone denying `Terraform` | `gameplay.terraform_hooks` |
| `VisitorsOnly` | the same zone denying `Loot`, `Transfer`, `Craft`, `Altar` and `Break` (not `Interact`), limited to `VisitorKinds` | `gameplay.intercept`, `gameplay.transfer`, `gameplay.altar_actions`, `gameplay.build_hooks` |
| `NoGlider` | `PlayerRules.NoGlider` for each player inside who is not exempt (a rule set per player, Kiln's own) | `kiln.rules`, `rules.no_glider` |
| `NoRespawn` | the respawn's teleport moved (below) | `kiln.combat`, `kiln.world` |

Every rule zone is one kiln.gameplay zone with `ZoneOverlap.SmallestWins` ([gameplay.md](gameplay.md#overlapping-zones-zoneoverlap-since-020-dev3216)),
registered as Kiln (no mod's unload removes it; the zone goes when its mod is not loaded, and comes back when it is).
Its allowed players are the exempt ones online (refreshed about once a second, and when a player joins or leaves or
permissions.json changes) plus `Exempt.SteamIds`; kiln.gameplay's own admin pass is off (`AllowAdmins`): `Exempt.Admins`
asks Kiln.Permissions, whose admins are its admin groups and, when permissions.json says so, players with the server's
kick/ban right. A player who has just joined is treated as not exempt until the next refresh (under a second).

A rule whose hooks are still being installed (kiln.gameplay installs the building and terraforming hooks on demand, at a
safe moment) is set and holds once they are in: meanwhile the zone is registered without those denies, `Enforced` leaves
the rule out and `Reason` says what it waits for. A rule whose row is off is refused by `Set` (`RuleUnavailable`).

## Overlaps

The smallest active zone that holds a position decides there, with its own rules and exemptions; of two the same size,
the newer one (`Order`: a replaced zone keeps its place). A zone with no rule inside a bigger one lifts the bigger one's
rules inside it. Kiln.Rules decides the glider and respawns with the same order kiln.gameplay uses for the rest (the
volumes are computed alike), so a position is decided by one zone for every rule. Plain `Gameplay.Protect` zones
(`ZoneOverlap.Combine`, every mod's claims) still deny wherever they hold, inside rule zones too; another mod's
`SmallestWins` zones take part in kiln.gameplay's decision but not in `RuleZones.At`. A tool hit made larger by
`PlayerRules.DigRadius` and the other radii ([rules.md](rules.md)) is checked over its whole sphere with the same order:
it keeps its size only when the whole sphere lies inside a zone that allows terraforming there and ranks before every
zone that denies it; otherwise it runs at the game's size.

## Respawns

"No respawn here" moves a respawn that would land inside the zone, for players who are not exempt: to the player's last
respawn point no zone refused (`LastAllowedRespawn`, recorded at every respawn Kiln did not move once the world has a
"no respawn" zone, kept with the world by SteamID), unless that point is refused now too; else to the zone's `RespawnFallback`; else the respawn stands and
`RuleZoneRefusedEvent.MovedTo` is null. Kiln moves the respawn's own teleport (`TeleportEvent` while the player is dead,
after every other handler): no second loading screen. When a player is alive again away from where they fell and no such
teleport was seen, Kiln teleports them (`Teleport.To`) instead. A player revived where they fell (within 6 m) is not
respawning. That the game's respawn shows as a `TeleportEvent` is not yet confirmed in a running game (the gameplay
client checklist, item 7); the second path covers it either way.

## Refusals

`RuleZoneRefusedEvent` follows kiln.gameplay's refusals of a rule zone's denies: `BuildEvent` with
`Outcome = DeniedByZone` (building, dismantling, terraforming), and `LootEvent`, `CraftEvent`, `ContainerTransferEvent`,
`ContainerActionEvent` or `AltarActionEvent` still canceled after every handler and naming the zone; one per player,
zone and step. A respawn Kiln moved is one too. The glider gives none: the game asks every step whether it may open, with
no attempt to report; `PlayerRuleZoneChangedEvent` says when a player enters a zone where it is shut. Kiln subscribes to
these events only once a zone needs them (a world without rule zones subscribes to nothing); the building events are
what installs kiln.gameplay's building hooks, so a world with a "no terraforming" zone gets them too.

## Kept with the world

The zones (each mod's, persistent ones) and the players' last allowed respawn points are Kiln.Rules' own world data
(Kiln.Saves `WorldData`, owner `kiln-rules`, key `rule-zones`), saved with every world save. A zone of a mod that is not
loaded stays in the book, inactive. Zones a hosted world's mods set before the game loads the world (their `OnLoad`)
stay and count as newer than the saved ones; a saved zone under the same key is replaced by the new one. The saved zones
are taken up at the first `RuleZones` call, or as soon as kiln.saves runs for any other reason.

## With other mods and players without Kiln

All rules are the server's: a game without Kiln joined to the server is refused building, terraforming and taking as the
server's building code and kiln.gameplay refuse them, and its glider is closed by the server's answer (one without
Kiln's glider hook predicts it opening and is corrected). **What a joined game shows while it is refused (a ghost
placement, a glider that opens and closes, a container window) is not yet tried with a real joined client.**

Loot chests (Kiln.Blocks' `LootChests`, also new in 0.2.0-dev.32.16): a chest's lock is an object protection, checked
before zones, so a locked chest refuses the press itself; a paid-open loot chest inside a "visitors only" zone still
refuses taking (the zone's `Loot`/`Transfer` deny); a mod that wants such chests open sets `VisitorKinds` without
`InteractionKinds.Container`, or a smaller zone around them.

## Altar classes

| Member | What |
|---|---|
| `AltarClasses.Available` | capability `rules.altar_classes`: a server world runs and `kiln.gameplay`, `kiln.build`, `kiln.saves` are on. When on, it starts kiln.saves, which hands back the classes kept with the altars: a mod that gates altars asks it in `OnLoad`, so its gates hold again after a restart |
| `AltarClasses.Set(altar, class)` | marks a Flame Altar of `Build.Bases` (replacing its class, whoever set it). Ok, `NotAnAltar`, `PartUnavailable` (`Uncounted` or `Hidden` asked: the reason names the row; nothing changed) |
| `AltarClasses.Remove(altar)`, `Get(altar)`, `All` | `NotFound` / null when it has none |
| `AltarClass` | `Name`, `NoTeleport` (players not exempt cannot fast travel to it), `Uncounted`, `Hidden`, `Exempt` (as a zone's; the host always) |
| `AltarClassInfo` | `Altar`, `Owner`, `DisplayName` (the name, else "altar" and the entity), `Class`, `Active` (its mod is loaded), `Kept` (kept with the altar for a restart) |
| `AltarTeleportRefusedEvent` | a fast travel was refused: `Player`, `Altar`, `From` |
| `AltarClasses.UncountedAvailable`, `HiddenAvailable` | capabilities `rules.altar_classes.uncounted` and `.hidden`: off on every build so far (below) |

A class is kept with its altar in kiln.saves' entity data (strict identity: the altar is matched by its template and
place after a restart, never to a look-alike); `Kept` is false for an altar kiln.saves cannot keep. The teleport gate
cancels the game's teleport on the server when a living player who is not exempt travels to the altar
(`TeleportEvent.TargetEntity`), after every other handler: every player's game obeys, with Kiln or without. A dead
player's respawn at the altar stands. **That a fast travel names the altar itself as its target entity, and that a
canceled fast travel leaves a joined game's loading screen cleanly, are not yet tried in a running game.**

What the game replicates, and why two parts are defined refusals on every build so far:

- **Uncounted** (`rules.altar_classes.uncounted`, `symbol-missing`): the base limit is the game's own altar counter on
  the server (the server's progress), raised when an altar is placed and sent to every player's game, whose build cursor
  refuses a new altar at the limit by that count. Leaving one altar out means lowering that counter on the server (the
  replicated count then lets every player's cursor place one more); Kiln has no sigdb name for the counter yet, and
  whether the game counts its altars again when a world loads is not known. A follow-up.
- **Hidden** (`rules.altar_classes.hidden`, `service-older`): an altar's relevance is the game's replication; every
  player's game builds its base zones and map markers from the replicated altar entity. kiln.net holds back Kiln-only
  templates from a game without Kiln, not one entity from one player; per-entity relevance needs a kiln.net change and a
  real joined client to check what a game does with a base it never received. A follow-up.

## Capability rows

| Row | Kind | Reported by | What it says |
|---|---|---|---|
| `rules.zones` | managed | Kiln.Rules, at its first service tick and about once a second | rule zones work: a server world runs and `kiln.gameplay`, `gameplay.zone_overlap`, `kiln.players` and `kiln.saves` are on; `pending`/`session` before a server world runs, `wrong-side` on a game joined to a server, the input's reason when one is off. Each rule's own rows are checked at `Set` and in `Enforced` (table above) |
| `rules.altar_classes` | managed | Kiln.Rules, as above | altar classes and their teleport gate work: a server world runs and `kiln.gameplay`, `kiln.build`, `kiln.saves` are on |
| `rules.altar_classes.uncounted` | managed | Kiln.Rules | unavailable (`symbol-missing`) on every build so far, or as `rules.altar_classes` when that is off |
| `rules.altar_classes.hidden` | managed | Kiln.Rules | unavailable (`service-older`) on every build so far, or as `rules.altar_classes` when that is off |
| `gameplay.zone_overlap` | managed, static | Kiln.Gameplay, at its start | kiln.gameplay's zones resolve `ZoneOverlap.SmallestWins` (`service-older` with an older kiln-gameplay.dll) |
