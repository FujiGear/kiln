# The `buffs` registry

<!-- Generated from schema/registry/buffs.json by tools/registrygen/registrygen.py. Do not edit. -->

Every buff and debuff the game defines (food buffs, Well Rested, Poisoned, Burning, the slows and the shields of spells and potions): how long one lasts, what applying it again does, how strong it is and how often it acts.

Schema version 0.1.1, experimental (KILNX031: may change in any release until it is marked stable). C# entry type `Kiln.Registry.BuffEntry`. What registries are, the stages, the conflict rules and how ids are made: [README](README.md).

Edits per call: 4,096. One `OnRegistry` callback (one phase of one entry point) or one `Registry.Change` takes at most this many edits of this registry; a call with more is refused whole, with the reason in kiln.log and registry.json, and nothing of it applies (the other calls do). The default for a registry whose schema declares none (4,096).

## Ids

- Game entries: `game:buff_<its 32-bit buff id as 8 hex digits>`. Mod entries: `(none: a mod adds a buff as a kiln.gamedata clone or a status block)`. All ids are lower case. The mod ids `game` and `kiln` are reserved: no mod's entries use them.
- A game buff has no debug name: its stable name is buff_ and its 32-bit buff id in lower-case hex (the id kiln.gamedata shows, and the one saves and the network carry), so the buff kiln.gamedata calls buff_cdbe9c80 is game:buff_cdbe9c80.

## Fields

Applies: `now` = takes effect at the next use; `worldLoad` = takes effect when a world loads; `restart` = takes effect after a game restart. Ops: `number` = a value or the relative operations (mul, add, min, max, raiseOnly, lowerOnly); `set` = a value; `list` = clear, append, remove, replace; `indexed` = a list of fixed length, edited one element at a time (`xpPerLevel[2]`) with a value or a number operation. A field of a list's elements is named with [] in this table and with the element's index in an edit (`entries[3].chance`, or [*] for every element). Mapping: whether this Kiln maps the field onto the game; an unproven or unmapped field is refused per entry, with the reason, until a Kiln update maps it. Joined client: when a joined Kiln client consumes a server edit; see [README](README.md#what-a-joined-client-sees).

Groups of fields:

- `tick`: How often a buff that acts again and again (a burn, a shock, a poison that spawns its damage) acts while it runs.

| Field | Type | Applies | Ops | Since | Mapping | Joined client | About |
|---|---|---|---|---|---|---|---|
| `duration` | time s 0..86400 | now | number | 0.1.0 | mapped | serverOnly | How long the buff lasts when it is applied without a time of its own (an item, an ability or a program that gives one overrides it; a food buff's time is also scaled by the world's food buff duration setting). The next new application takes it; a buff already running keeps its end, and applying it again while it runs (refresh) restarts it with the length it started with. |
| `stacking` | enum (keep, refresh, replace, replaceAtEnd) | now | set | 0.1.0 | mapped | serverOnly | What applying the buff again does while it runs: keep (the running one stays and the new one is refused), refresh (the running one starts its time again), replace (the running one ends and a new one starts, its effects with it). replaceAtEnd: on this game build the game applies it as replace. A buff in the same place as another buff (a food slot) always replaces it. |
| `kind` | enum (food, buff, debuff, rested, terrain) | now | read-only | 0.1.0 | mapped | serverOnly | Where the buff sits on a character: a food slot, the buffs, the debuffs, the rested slot or the terrain debuff slot. |
| `saved` | bool | now | read-only | 0.1.0 | mapped | serverOnly | The buff stays on a character through a save and a load. |
| `magnitude` | float -1000000..1000000 | now | number | 0.1.1 | mapped | now | How strong the buff is: its one amount, whatever it changes (a slow's share of movement speed, below 0; a burn's damage per tick; the damage modifier of a shock's ticks; a regeneration's points; an attribute's change). A buff with no amount of its own, or with more than one (the food buffs, an explosion's damage and radius), has none: an edit of it is refused for that buff, and its value reads null. The next application takes it; a buff already running keeps the amount it started with. An item that applies the buff with an amount of its own overrides it every time that item applies it (the item's amount replaces the buff's as the buff starts): the buffs of the bandages and of the health and fog potions carry 0 for their item to fill, and a bad food's slow carries its food's, so an edit of such a buff is applied to the buff but changes nothing where its item applies it: edit the item's own amount instead (items.restore.health and healthShare, restore.manaGain, bonus.movement, bonus.attribute, gem.debuffDamageMod; since 0.2.0-dev.32's items 0.1.3 and 0.1.4). The fog potion's own amount has no Kiln field yet (what it does is not traced). A buff whose game value is a whole number takes whole numbers only (a fraction is refused, never rounded); its tooltip row follows. |
| `tick.interval` | time s 0..3600 | now | number | 0.1.1 | mapped | serverOnly | The time from one of the buff's ticks to the next, in seconds (0: every game step). Only the buffs whose way of ticking Kiln knows and that carry the time themselves have one; other buffs read null and refuse an edit. The next application takes it; a buff already running keeps its interval. |

## Entries

- Add (stage add, id `<your mod id>:<name>`): no.
- Remove: no.
- Raw game paths in edits (the Advanced tier): refused.
