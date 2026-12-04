# Data packs

A mod can change game data with `content/*.json`, without an entry assembly. The general format and live sections are
in [kiln.content](../services/content.md#data-packs). Startup values use the file's `registry` section.

## Rules on your own added items (mods built for the Gate)

In a mod built for the Gate (`"gate": 1`), most data pack rules become the mod's registry edits
([kiln.content](../services/content.md#mods-built-for-the-gate-their-data-is-their-registry-edits-020-dev32-round-3)).
A rule that names an entry **the same mod adds**, named `<modid>.<name>` in an `add` list in any of its valid
`content/*.json` files, is the exception (since 0.2.0-dev.32.11). The registry knows such an item only from each world's
begin, as `<mod>:<name>`, after the start's edits were composed, so the rule stays a data pack rule and applies to the item
as it did before the Gate. Flamebound Ledger's placement collider is such a rule:

```json
{
  "format": 1,
  "items": { "add": [ { "name": "kiln-storage-terminal.flamebound-ledger", "base": "Prop_Storage_24_T1_Box", "guid": "..." } ] },
  "itemdata": {
    "kiln-storage-terminal.flamebound-ledger": {
      "equipment.placementColliders[0].dataArray[0].shape.halfSize.x": 0.438,
      "equipment.placementColliders[0].joltObjects[0].hash": 3894202687
    }
  }
}
```

The pack's report and kiln.log name the rule. This is not an error:

```
pack kiln-storage-terminal/content/ledger.json: itemdata kiln-storage-terminal.flamebound-ledger: stays a data pack rule of the old path (...): it names kiln-storage-terminal's own added item ("kiln-storage-terminal.flamebound-ledger"), ...
```

- **Which selectors.** Name added entries `<modid>.<name>` (for example, `kiln-storage-terminal.ledger-page`). Exact
  matches are case-insensitive. A glob counts only when its literal prefix starts with `<modid>.` and it matches one
  of the same mod's added entries (`kiln-storage-terminal.ledger-*`). That whole rule stays on the old path: if the glob
  also matches game entries, it applies to those too, in the old data-pack band below registry edits; it is not split.
  `*`, `Prop_*`, Kiln-id selectors and unprefixed names are lowered exactly as before. In particular, an `add` named
  `Material_T1_Wood_Logs` does not take that game selector off the registry path. For an added entry not named in your
  namespace, use its Kiln id from `registry.json` instead (for fields that apply live; see below).
- **Which sections.** `items`, `gear`, `itemdata` and `loot` rules on your added items, `recipes` rules on your added
  recipes, and `perks`, `arsenals`, `buffs` and `skills` rules on entries you add there. A recipe's `inputs` or
  `outputs` list that names one of your added items stays too.
- **Not covered.** An item your mod adds from code (`NewContent.Register`) is not in a pack's `add` list. A rule that
  names it by its debug name is still a registry edit and is refused, as is a rule that names **another mod's** added
  item by its debug name (`registry.json`: `no entry game:other-mod.thing in items`). Name such an item by its Kiln id,
  `other-mod:thing` as `registry.json` lists it. The edit then reaches the item once it is a registry entry at the
  world's begin, for fields that apply live. A restart field of such an item is refused for the start.

Before 0.2.0-dev.32.11 the stage refused each value of such a rule (`no entry game:<mod>.<name> in items`) and the rule
was not applied anywhere. Values in the `add` entry itself (`fields`, `refs`) and in a template were not affected.

## Structures (since 0.2.0-dev.32.16)

A data pack can place buildings: put schematics (`.kschem`, from `Schematic.Save` or `/build capture`) in the mod's
`structures/` folder and say in a `"structures"` section when each one goes into the world: once per world at a
point, when an admin or a mod asks, or when a named event is raised. No code is needed.

```json
{
  "format": 1,
  "structures": {
    "watchtower": { "at": [3024, 902.6, 1552], "rotation": 90 },
    "camp": { "schematic": "camp-small", "place": "command" },
    "shrine": { "place": "event", "event": "first-flame", "at": [3100, 905, 1600] }
  }
}
```

Kiln.Build places each one as your mod, once per world (a restart does not place it again), on the server. Admins
use `/structure list | place | event | forget`; mods use `Build.PlaceStructure` and `Build.RaiseStructureEvent`. Every
key, the refusals and the row `build.structures` are in
[kiln.build](../services/build.md#structures-in-data-packs-since-020-dev3216).

## Skill-point rewards

`balance.skillPoints.shroudRoot` and `balance.skillPoints.elixirWell` control the two reward families;
`balance.skillPointsPerLevel` controls levels. The `knowledge` registry also exposes each flag's `skillPoints` for
per-entry control. These are **restart** fields: they are composed at the registry stage,
written into Kiln's served resource copy before world setup, and therefore visible to the game's join check and awards.
A recorded recipe's automatic knowledge layer builds on that same copy; it does not discard these edits.

**With another mod that writes skill points (since 0.2.0-dev.32.14).** A mod outside Kiln's registry can write the
amounts at run time. Examples are a ShroudForge Lua mod such as UTL, under hosted ShroudForge, and a native DLL. Such a
mod writes the game's own copy of the table. Kiln keeps the copy the game reads in step with it, and a data pack's
explicit edit wins:
- An amount your pack sets, through `knowledge.skillPoints` or a family control, stays your pack's value. kiln.log
  says "keeps Kiln's value" with the resource and offset, once per amount.
- Every amount your pack does not set follows the other mod. So a pack that only sets `skillPointsPerLevel` leaves the
  roots and wells to the other mod.
- An edit to the vanilla value sets nothing, because it is the value the game's copy has. Such an amount follows the
  other mod.
Before 32.14, the other mod's root and well amounts were lost as soon as Kiln served its own copy of the table, for
example when any Kiln mod had a recipe record.

For Shroud Roots **2**, Elixir Wells **4**, and level-ups **3** (the game defaults are 1/3/2):

```json
{
  "format": 1,
  "registry": {
    "alter": [
      { "registry": "balance", "select": "game:balance", "field": "skillPoints.shroudRoot", "op": 2 },
      { "registry": "balance", "select": "game:balance", "field": "skillPoints.elixirWell", "op": 4 },
      { "registry": "balance", "select": "game:balance", "field": "skillPointsPerLevel", "op": 3 }
    ]
  }
}
```

This is the complete pack in `mods/samples/SkillPointRewards`. Its manifest is `side: both`, `clients: mod`; install it
on the server and each client, then restart both. To edit a particular flag, use its id from the `knowledge` registry
view, `game:knowledge_<eight hexadecimal digits>`. Entries are enumerated from the running build, not a compiled list.
The normal registry numeric operations and load-order composition apply. Families are classified from the game's named
knowledge flags, not their current point amounts. A per-entry `knowledge.skillPoints` edit wins over a family control for
that entry even if its pack loads earlier; relative per-entry edits read the family result. Within each band, several packs
follow normal registry layering. A family edit that overflows any member is refused atomically.

Each individual reward is 0–255. The game's original knowledge sum wraps at 256; Kiln's
`players.knowledge_points_wide` hook returns the same sum in 32 bits, without altering flag ownership or the per-level
formula. If that hook cannot resolve, Kiln logs why the widening is unavailable.

Rewards are recomputed from owned flags, not saved as a separate point balance. Changing them affects existing
characters too. Lowering a total below points already spent can fail the join check; another loader's keep-skills patch
may keep an over-budget tree instead of resetting it. Back up characters before changing progression rules.

`/skillpoints` and `Progression.GiveSkillPoints` unlock whole, unowned reward flags. They report the actual points
applied, never a count of flags. If the requested amount cannot be represented, they apply the largest fitting amount;
for example, with only two-point rewards left, a request for three applies two, not four.

See the [knowledge field reference](registries/knowledge.md) and [balance reference](registries/balance.md).
