# The `storage` registry

<!-- Generated from schema/registry/storage.json by tools/registrygen/registrygen.py. Do not edit. -->

What a base's containers give its crafting: which placed containers count as the base's crafting stock (the linked storage a station's fill and crafting from base storage take from), which of them take area deposits, and which placed things are its water sources. Entries are the game's templates of containers (anything placed or spawned with an inventory: chests, production stations, villagers, loot containers) and of water sources. A crafting stock container counts for the base it stands in: the base's build zone is its reach (balance.buildzoneSizesPerAltarLevel).

Schema version 0.1.0, experimental (KILNX031: may change in any release until it is marked stable). C# entry type `Kiln.Registry.StorageEntry`. What registries are, the stages, the conflict rules and how ids are made: [README](README.md).

Edits per call: 4,096. One `OnRegistry` callback (one phase of one entry point) or one `Registry.Change` takes at most this many edits of this registry; a call with more is refused whole, with the reason in kiln.log and registry.json, and nothing of it applies (the other calls do). The default for a registry whose schema declares none (4,096).

## Ids

- Game entries: `game:<the template's stable name>`. Mod entries: `(none: entries are the game's templates)`. All ids are lower case. The mod ids `game` and `kiln` are reserved: no mod's entries use them.
- An entry has the id of its template: the template's debug name in lower case (the Magic chest Prop_Decoration_T1_Storage_24_Magic is game:prop_decoration_t1_storage_24_magic). A template without a name is game:template_<first 8 hex digits of its GUID>. When two templates would get the same name, the one that held it first keeps it and the other is game:<name>~<first 8 hex digits of its GUID>. The same id names the template in every registry (creatures share it).

## Fields

Applies: `now` = takes effect at the next use; `worldLoad` = takes effect when a world loads; `restart` = takes effect after a game restart. Ops: `number` = a value or the relative operations (mul, add, min, max, raiseOnly, lowerOnly); `set` = a value; `list` = clear, append, remove, replace; `indexed` = a list of fixed length, edited one element at a time (`xpPerLevel[2]`) with a value or a number operation. A field of a list's elements is named with [] in this table and with the element's index in an edit (`entries[3].chance`, or [*] for every element). Mapping: whether this Kiln maps the field onto the game; an unproven or unmapped field is refused per entry, with the reason, until a Kiln update maps it. Joined client: when a joined Kiln client consumes a server edit; see [README](README.md#what-a-joined-client-sees).

| Field | Type | Applies | Ops | Since | Mapping | Joined client | About |
|---|---|---|---|---|---|---|---|
| `craftingStock` | bool | restart | set | 0.1.0 | mapped | restart | The container counts as its base's crafting stock (its linked storage): a station's fill and crafting from base storage take from it. The game's Magic chests and the refilling fruit plants a player plants are; ordinary chests are not. Only a container can be made crafting stock (an entry without an inventory is refused). One made crafting stock starts with area deposits off: areaDeposit turns them on. False takes any container out, the game's own Magic chests too: what it holds stays in it and a saved world loads as before, but a player's own deposit switch on such a container goes with it (once it is crafting stock again, it follows areaDeposit). Every placed container of the entry follows from the next start, also those in a saved world. |
| `areaDeposit` | bool | now | set | 0.1.0 | mapped | now | A crafting stock container takes area deposits (the quick stack station's deposit into the base's storage) unless a player switched it off on that container: a player's own switch on one container decides for that container. Read at every deposit. Only crafting stock has the value: an entry that is not reads null and an edit of it is refused for that entry (make it crafting stock first). |
| `water` | bool | restart | read-only | 0.1.0 | mapped | serverOnly | The entry is one of its base's water sources while it holds water (the game's wells and water barrels): a seedling bed's or a recipe's water comes from it. |

## Traits

Selectors ask for these with `has` / `hasNot`.

| Trait | Means |
|---|---|
| `container` | has an inventory (chests, production stations, villagers, loot containers) |
| `station` | a production station (a kiln, a forge, a loom) |

## Entries

- Add (stage add, id `<your mod id>:<name>`): no. Containers are the game's templates: a mod adds a new container as a template of its own (a kiln.gamedata template clone or a placeable block), and gives it crafting stock here by its id.
- Remove: no. A template is never removed: every container of it placed in a saved world needs it. Set craftingStock to false to take a container out of the base's crafting stock.
- Raw game paths in edits (the Advanced tier): refused.
