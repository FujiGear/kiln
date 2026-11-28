# The `impacts` registry

<!-- Generated from schema/registry/impacts.json by tools/registrygen/registrygen.py. Do not edit. -->

Every effect an ability or a creature spawns that hits or acts by itself: projectiles (a spell's bolt, an arrow, a thrown bomb, an enemy's shot) and areas (an explosion, a zone, a slam's hit volume). How long one lasts, and how hard it pushes what it hits. An edit is global: every impact of the entry that spawns after it.

Schema version 0.1.1, experimental (KILNX031: may change in any release until it is marked stable). C# entry type `Kiln.Registry.ImpactEntry`. What registries are, the stages, the conflict rules and how ids are made: [README](README.md).

Edits per call: 4,096. One `OnRegistry` callback (one phase of one entry point) or one `Registry.Change` takes at most this many edits of this registry; a call with more is refused whole, with the reason in kiln.log and registry.json, and nothing of it applies (the other calls do). The default for a registry whose schema declares none (4,096).

## Ids

- Game entries: `game:<the impact's stable name>`. Mod entries: `<mod id>:<name>`. All ids are lower case. The mod ids `game` and `kiln` are reserved: no mod's entries use them.
- An impact has the id of its template: the template's debug name in lower case (Projectile_Player_Staff_Fireball_1 is game:projectile_player_staff_fireball_1). A template without a name is game:template_<first 8 hex digits of its GUID>. When two templates would get the same name, the one that held it first keeps it and the other is game:<name>~<first 8 hex digits of its GUID>. The entries are the templates that run an impact program; the same id names the template in every registry (a spell item's launch, creatures).

## Fields

Applies: `now` = takes effect at the next use; `worldLoad` = takes effect when a world loads; `restart` = takes effect after a game restart. Ops: `number` = a value or the relative operations (mul, add, min, max, raiseOnly, lowerOnly); `set` = a value; `list` = clear, append, remove, replace; `indexed` = a list of fixed length, edited one element at a time (`xpPerLevel[2]`) with a value or a number operation. A field of a list's elements is named with [] in this table and with the element's index in an edit (`entries[3].chance`, or [*] for every element). Mapping: whether this Kiln maps the field onto the game; an unproven or unmapped field is refused per entry, with the reason, until a Kiln update maps it. Joined client: when a joined Kiln client consumes a server edit; see [README](README.md#what-a-joined-client-sees).

| Field | Type | Applies | Ops | Since | Mapping | Joined client | About |
|---|---|---|---|---|---|---|---|
| `kind` | enum (projectile, area) | now | read-only | 0.1.0 | mapped | serverOnly | What the impact is: a projectile, which flies from where it is launched (its speed is the launching item's, items.launch.speed), or an area, which acts where it is spawned. |
| `lifetime` | time s 0..3600 | now | number | 0.1.0 | mapped | serverOnly | How long the impact exists, in seconds, unless it ends itself first (a projectile that hits something, an explosion's program): a projectile's reach with its speed, an area's duration. Only impacts that have a lifetime of their own can take one (an impact without one reads null and refuses an edit). Impacts that spawn after the edit get it; one already in the world keeps the end it spawned with. |
| `pushBack` | enum (none, verySmall, small, normal, big, veryBig, pullSmall, pullNormal) | now | set | 0.1.0 | mapped | serverOnly | How hard the impact pushes back what it hits (pullSmall and pullNormal pull it in), for the impacts whose own data carries it (others read null and refuse an edit; their program's default applies). Read when the impact's program starts: impacts that spawn after the edit get it. |
| `radius` | float m 0..100 | now | number | 0.1.1 | mapped | serverOnly | How big the impact is: the radius, in metres, of its sphere (the first sphere of its normal shape), the volume an explosion or a zone hits or a projectile collides with. Only impacts shaped as a sphere have one (others, a box or a capsule, read null and refuse an edit). Impacts that spawn after the edit get it; one already in the world takes it at its next move. |
| `gravity` | float -100..100 | now | number | 0.1.1 | mapped | serverOnly | How strongly gravity pulls a projectile, as a factor of the world's gravity (0: it flies straight, 1: it falls like a thrown stone). Only impacts with a gravity factor of their own have one (60 on this game build, all but one of them projectiles; others read null and refuse an edit). Impacts that spawn after the edit get it; one already in the world keeps its own. |

## Traits

Selectors ask for these with `has` / `hasNot`.

| Trait | Means |
|---|---|
| `projectile` | a projectile: it flies (kind projectile) |
| `area` | an area: an explosion, a zone or a hit volume (kind area) |

## Entries

- Add (stage add, id `<your mod id>:<name>`): no.
- Remove: no.
- Raw game paths in edits (the Advanced tier): allowed.
