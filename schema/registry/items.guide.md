## Edit it from a data pack

A data pack is a `content/*.json` file of your mod: `"format": 1` and a `registry` section with the three stages `add`, `alter`
and `final` (what they mean: [README](README.md#stages-and-conflicts)). An edit names the registry, the entries (`select`),
a field and an operation:

- `select`: `{"id": "game:material_t1_wood_logs"}`, a glob (`"game:material_t1_*"`), or a trait (`"has": ["weapon"]`, see Traits).
  `where` keeps the entries whose fields meet a condition (`{"maxStack": ">=100"}`).
- `op`: a value (set), or `{"mul": 2, "max": 9999}` (relative operations stack with other mods' edits), or for `perks` a list
  operation: `"list": {"append": ["game:perk_damage_ice"]}`. One slot: `"field": "perks[0]"`.
- Add and remove an item (GameStart only): `{"registry": "items", "entry": "add", "id": "my-mod:crate", "like": "game:material_t1_wood_logs",
  "fields": {"maxStack": 50}}` in `add`, and `{"registry": "items", "entry": "remove", "select": {"id": "..."}}`.
  What removal hides and what it keeps: [entry add and remove](README.md#entry-add-and-remove-gamestart-only).

The gear numbers (`power`, `speed`, `damage.*`, `armor.*`) are what the tooltip shows at `levels.min`; Kiln solves the
game's own factors for them. A data pack's older `gear` section says the same things by other names
([content.md](../../services/content.md#gear-values-and-the-items-registry-020-dev32)).

An item's own effect numbers (items 0.1.2 to 0.1.4, dev.32) are its impact configurations:

- `launch.speed` and `launch.lift`: the speed what the item launches (a spell's bolt, an arrow, a throw) leaves with, straight
  ahead and upward, read at each launch ([impacts](impacts.md) holds the projectile's own lifetime, size and gravity).
- `gem.damage`, `gem.debuffDuration`, `gem.debuffDamageMod`: a gem's damage, its debuff's time and damage modifier at the gem's
  first level (the game grows them with the gem's level). A gem takes them when its effect starts: when the weapon is equipped or
  taken into the hand.
- `buff.duration`: how long the buff an item gives lasts (a food's, times the world's food duration setting).
- `bonus.*` (`health`, `stamina`, `mana`, their `*Regen`, `meleeDamage`, `rangedDamage`, `magicDamage`, `movement`, `attribute`):
  what a food's buff or worn gear adds to its user.
- `restore.health`, `restore.mana`, `restore.healthShare` (a bandage's share), `restore.manaGain` (a mana-over-time potion's per tick).
- Each is read when the item's effect starts; an item without the value reads `null` and refuses an edit for that item alone. The
  whole-number ones refuse a fraction (`not_exact`). An item that applies a buff with its own amount replaces the buff's
  `magnitude` ([buffs](buffs.md)): edit the item's field.
- `bonus.fellDamage` (items 0.1.5): the damage against the Fell the Fog Elixir's buff adds, as a share (its 0.1 on this build). A
  food's or a ring's damage against the Fell is another config, not this field.
- Read-only (items 0.1.6, round 3): `category` (where the inventory sorts it), `equipSlot` (the slot it goes in: a weapon, a
  tool, an armour piece, a ring, a body part, a building material; `none` for an item no slot takes), `placedTemplate` (what it
  places, casts or throws: a `templates` id) and `visualTemplate` (what it is drawn with while equipped, the template a holster
  shows). Select by them with `where`: `{"where": {"equipSlot": "ring"}}`.

## Edit it from C#

```csharp
[RegistryEntryPoints(RegistryEntryPoint.GameStart | RegistryEntryPoint.WorldLoad)]
public sealed class Stacks : Mod
{
    public override void OnRegistry(RegistryContext context)
    {
        if (!Kiln.Registry.Registries.Available) return;                      // kiln.registry: the host's registry transport
        var registry = Kiln.Registry.Registries.For(context);
        registry.Alter(stage =>
        {
            stage.Items["game:material_t1_wood_logs"].MaxStack = 500;
            foreach (var weapon in stage.Items.Select("game:weapon_t1_*"))
                if (weapon.HasDamage) weapon.Power = weapon.Power * 2;
        });
        if (context.EntryPoint == RegistryEntryPoint.GameStart && Capabilities.Is("registry.items.add"))   // adding has its own row
            registry.Add(stage => stage.Items.AddLike(new("my-mod:stout_logs"), new("game:material_t1_wood_logs"), item => item.MaxStack = 100));
    }
}
```

`stage.Items[id]` is an `ItemEntry`; `Select(pattern)` lists entries by glob. What a read inside the callback shows:
[C# authoring](README.md#c-authoring-api-0217). To change an item while a world runs, use `Registries.Change(stage => ...)`
(and `change.Revert()`); to follow a setting, declare the `WorldLoad` point and call
`Registries.Reauthor()` when it changes. [RegistryEdits sample](../../../../mods/samples/RegistryEdits/RegistryEditsMod.cs).

## Views

`RegistryViews.Find("items")` is the registry's stable view: every field above as it resolves on the running build
(`Mapped`, `Unmapped` or `Unproven`, with the reason), read-only. The advanced view over the game's item data
(`itemInfo`) lists members this registry does not map; where it does, the member reports `CoveredBy` (`"items.maxStack"`).
Write through the registry, read through either ([views.md](views.md)).

## Worked example

Every tier 1 material stacks twice as high (but never above 9,999), and one sword gets a socket and 10 more power. As a data pack (`content/stacks.json`):

```json
{
  "format": 1,
  "registry": {
    "alter": [
      { "registry": "items", "select": { "id": "game:material_t1_*" }, "field": "maxStack", "op": { "mul": 2, "max": 9999 } },
      { "registry": "items", "select": { "id": "game:weapon_t1_1h_sword_craft" }, "field": "socket", "op": true },
      { "registry": "items", "select": { "id": "game:weapon_t1_1h_sword_craft" }, "field": "power", "op": { "add": 10 } }
    ]
  }
}
```

`maxStack` applies at the next world load (`worldLoad`), `socket` and `power` at the next use (`now`; `socket` only for
copies made afterwards). In C# the data pack's `max` is `item.MaxStack = Math.Min(item.MaxStack * 2, 9999)`.

## In multiplayer

The server applies every edit. A joined Kiln client gets the item layer through the content sync (the Joined client column:
`now` for the gear numbers, perks, levels and costs; `worldLoad` for `maxStack`, which a client reads at its next world load;
`serverOnly` for `rolled`, `socket`, `hasDamage` and `hasArmor`), so its tooltips match. A vanilla client keeps the game's
numbers on its screen while the server's numbers decide what happens. For a pack with only item edits set `clients` to `kiln`
(matching tooltips) or `none` (vanilla players welcome; their tooltips differ). Adding or removing an item needs `kiln` at least,
and `mod` for assets of your own ([choosing clients](README.md#registry-only-packs-choosing-clients)).

## Known limits

- `fuel.burnTime` is refused on this build: no game code reads an item's burn time, so an edit would change nothing.
- A gem's numbers reach a weapon at its next equip; the tooltip rows of the effect numbers follow on Kiln clients, a vanilla client
  shows the game's. Which of the heal-over-time potions' two `restore.health` configs their heal reads is not traced (the first
  one is the field).
- `perks` and `socket` reach new copies only; a copy that exists keeps its rarity, perks and socket. A lower `maxStack`
  is guarded (stacks a save holds stay whole). Lowering `levels.max` is allowed: saved items above the new maximum keep their level (Kiln turns off the game's upper level clamp while needed); raising `levels.min` is still refused. A level lowering is refused if its guard is unavailable, and any resulting minimum above the maximum is refused for that entry
  ([edits that change existing saves](README.md#edits-that-change-existing-saves)).
- `toolWear` is Kiln's own value (no game member holds it): kiln.items' per-use debit applies it to axes, pickaxes and the
  other tools with an item entity of their own; other items are refused per entry, and kiln.items keeps values for 256 items
  per game process (past that the entry is refused). It sits above `Items.SetToolWearPerDebit` and a ToolBlock's
  `wearPerDebit`; a relative edit of a mod built for the Gate computes on such a rule's cost (taken when the edit applies: a rule
  set later is not seen until the next application), an older mod's on the game's 1. Not yet seen in a real game: a pickaxe's hits
  spending the edited wear.
- `glider.*` (since 0.2.0-dev.32.1) is read at every step of a glide, on the server and in the player's own prediction: a joined
  vanilla client keeps the game's values in its prediction, so its glide stutters toward the server's; Kiln clients get the edit.
  The drags are never negative (a negative drag grows the speed at every step without end). `altarSlot` is read at each
  placement: altars already placed keep counting as they did.
- `placedMaterial` and `placedTerrain` (since 0.2.0-dev.32.1) are read-only: what a block or terrain item places is named by a
  material number and the material's own reference, and Kiln does not yet write the reference in step with the number.
- Not yet seen in a real game: a glide and a Flame Altar placement after an edit (both traced in the game's code only).
- Not yet seen in a real game: a joined client's tooltips after a server edit, equipped copies after an item is removed,
  and an item added here on a vanilla client (it has no look for it).
