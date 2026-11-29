# Display names

Every Kiln API type that names a game thing a player can see has a name for players: an item, a creature, a buff, a
skill node, a quest, an NPC, a station, a place. Since 0.2.0-dev.31.35 it is a `string` property that is **never null**
and **never a debug name as it stands**. Show it instead of names like `Material_T2_Ore_Copper`.

```csharp
foreach (var slot in Items.Read(player.Entity)!.Slots)
    if (!slot.IsEmpty) Log.Info($"{slot.Count} x {slot.DisplayName}");   // "12 x Copper Ore"
foreach (var buff in Abilities.BuffsOf(player.Entity))
    Log.Info($"{buff.DisplayName} ({buff.DisplayNameSource})");          // "Chill (Game)"
```

## Where a name comes from

Each name is the first of these that has one:

1. **Game**: the game's own text. On a game client it is in the game's text language (German on a German client),
   read from the game's data; `DisplayNameIn(language)` asks for another language the game ships. A dedicated
   server's data has no texts (see [What a server can name](#what-a-server-can-name)).
2. **Catalog**: the English names Kiln ships with itself: its item catalog (4,262 items) and its creature catalog.
3. **Mod**: the name the mod that added the thing gives it in its definition (`displayName`, or its `texts` in the
   player's language): kiln.content's new items, gamedata perk and buff clones, Kiln quests.
4. **Derived**: a readable name made from the debug name by `DisplayNames.FromDebugName` (below). It is readable, but
   it is not the game's name: `Weapon_T1_1H_Sword_01` is "Sword (T1)", while the game calls it "Rusty Sword".

`DisplayNameSource` (an enum: `Game`, `Catalog`, `Mod`, `Derived`) says which one answered, so a mod can tell a real name
from a made one, for example to fall back to its own name list:

```csharp
var name = info.LabelSource == DisplayNameSource.Derived ? myNames.GetValueOrDefault(info.Name, info.Label) : info.Label;
```

The names are worked out each time they are read, from tables Kiln reads in the background: they never wait. The first
read of a game client's texts or of the game's buff and skill lists starts the read and answers with the next source
meanwhile (a fraction of a second). Keep a name per frame, not per call, when you draw many.

## Made from the debug name

`DisplayNames.FromDebugName(debugName)` turns a game debug name into words:

| Debug name | Derived name |
|---|---|
| `Material_T2_Ore_Copper` | Copper Ore (T2) |
| `Consumable_Potion_Mana_T5` | Mana Potion (T5) |
| `Weapon_T1_1H_Sword_01` | Sword (T1) |
| `Armor_T1_Warrior_DPS_Arms` | Warrior DPS Arms (T1) |
| `Enemy_Vukah_Melee` | Vukah Melee |
| `NPC_Workshop_Bard01` | Workshop Bard |
| `buff_1a2b3c4d` | Buff 1a2b3c4d |

The rules:
- The words are split at `_ - . : /` and spaces and inside CamelCase (`HammerEpic` is "Hammer Epic").
- Leading kind words go while another word follows: `Material`, `Weapon`, `Armor`, `Consumable`, `Food`, `Ammo`,
  `Prop`, `Vanity`, `Craft`, `Tool`, `Shield`, `Blueprint`, `Build`, `Block`, `Enemy`, `NPC`, `Ability`, `Animal` and the
  like.
- The first tier tag `T1` to `T9` moves to the end in brackets.
- Handedness (`1H`, `2H`), level tags (`lvl47`), designer markers (`Loot`, `CRAFTING`) and a trailing variant number
  (`_01`) go.
- A kind noun the game puts first moves behind its qualifier: `Ore_Copper` is "Copper Ore", `Potion_Mana` "Mana
  Potion", `Torch_Wall` "Wall Torch".
- Words are capitalised. Short acronyms (`DPS`, `NPC`), roman numerals (`III`) and hexadecimal ids keep their case.

A GUID comes back as it is, and null or blank gives "". Every `DisplayName` falls back to an id ("Item 2b0cf1d5",
"Entity 0000002a") when there is not even a debug name, so it is never empty for a thing that exists.

## The types

Types that had no name for players get `DisplayName` and `DisplayNameSource`. Eight types already had a `DisplayName`
that is null or "" when Kiln's catalog has no name, and mods check it for that (to fall back to names of their own).
Those keep it as it was. Their never-null name is **`Label`**, with `LabelSource`. `ItemInfo.Label` existed
already: it was the catalog name, else the debug name; now it is the full chain.

| Type | Never-null name | Sources, in order |
|---|---|---|
| `ItemInfo` | `Label`, `LabelSource` | the game's text of the item's name tag, Kiln's catalog (`DisplayName`, unchanged), the mod's name, derived from `Name` |
| `InventorySlot`, `StationStack`, `PlayerItem` | `DisplayName` | as `ItemInfo.Label` ("" for no item) |
| `CreatureTemplate`, `TemplateInfo` | `Label`, `LabelSource` | Kiln's catalog (`DisplayName`, unchanged), derived from `Name` |
| `CreatureInfo`, `EntityInfo`, `TrackedEntity` | `DisplayName` | the template's `Label`, derived from the template name, the entity id |
| `EntityBuff`, `PlayerBuff` | `DisplayName`, `DisplayNameIn` | the game's text of the buff's name tag, "Buff 1a2b3c4d" |
| `SkillNode`, `UnlockedSkillNode`, `ClientSkillNode`, `GameNodeInfo` | `DisplayName` (`SkillNode.DisplayNameIn`) | the game's text of the node's name tag, derived from `GameNodeInfo.Name`, "Skill 81d8b64f" |
| `KnowledgeNpc`, `JournalQuest`, `Spire`, `FlameShrine`, `Boss`, `Survivor` | `DisplayName`, `DisplayNameIn` | the game's text of `NameTag`, derived from the debug name or id |
| `QuestEntry` | `DisplayName`, `DisplayNameIn` | vanilla: as `JournalQuest`; a Kiln quest: its definition's name (Mod) |
| `SurvivorInfo` | `DisplayName` | derived from `DebugName` (its roster read has no name tag: `KnowledgeNpc` and `Survivor` have the game's name) |
| `ContentEntry` | `DisplayName` | items and loot: the item's name; recipes: the first result's name, else the recipe's name text; drops: derived |
| `GameDataEntry` | `DisplayName` | buffs, perks, skill nodes: the game's text, a clone's mod name; items: the item's name; templates, arsenals, sequences: derived |
| `VoxelMaterial` | `DisplayName` | `Label` (an item's name), derived from `Name` ("Terrain Stone", "Cell 12") |
| `StationInfo`, `ClientStationInfo` | `Label`, `LabelSource` | the station item's name or the workshop's text (`DisplayName`, unchanged), derived from `StationInfo.Template`, "Workshop 1a2b3c4d" |
| `StationRecipe` | `Label`, `LabelSource` | the first output's name or the recipe's text (`DisplayName`, unchanged), derived from `Name` |
| `GemInfo` | `Label`, `LabelSource` | a game gem's item name, a mod gem's name (`DisplayName`, unchanged), derived from `Name` |
| `SelectedEntity` | `Label`, `LabelSource` | a player's name, Kiln's catalog (`DisplayName`, unchanged), derived from `TemplateName` |
| `PlacedProp`, `SchematicProp` | `DisplayName` | the name of the item it gives back, its template's `Label`, derived from the template name |

Not given one, because they are already names for players or a mod's own text: `Player.Name` (the character's name),
the definition types a mod fills in (`ItemDefinition`, `AbilityDefinition`, `RecipeDefinition`, `GemDefinition`,
`GameDataClone`: their `DisplayName` is what the mod gives), `CreatureVariant.Name`, `TalentTree` and `TalentNode`
(`UiText` names), the authoring blocks (`ItemBlock.Name`...). Types that only refer to a thing by id (`ItemId`,
`KnowledgeInfo`, `GameplayRecipe`) are named through the thing: `Items.Get(id).Label`, `Items.DisplayName(id)`.

## Other languages

`DisplayNameIn(language)` (`"de-de"`, `"pt-br"`; null or "" for the game's text language) is on the types whose name is a
game text. It answers that language's text where the game's texts are here (a game client has the 15 languages the game
ships) and the derived name otherwise. Items have `Items.DisplayNameIn(item, language)`, and any loca tag
`Content.TextIn(tag, language)`.

## What a server can name

A dedicated server's game data has no texts: the game ships them with its client only
([world-status](../../re/world-status.md), section 12). So on a server:
- **Items**: Kiln's shipped English names (4,262 items), the mods' names, and derived names for the rest (items of a newer
  game build).
- **Creatures and templates**: Kiln's shipped English names, else derived.
- **Buffs, skill nodes, perks, quests, NPCs, spires, shrines, bosses, recipe and workshop texts**: English when the
  server has a Kiln catalog of the owner's game (`kiln catalog build --side client`, then copy `client.json` to the
  server's `kiln/catalog/`; [texts.md](texts.md)), else derived. The ids and name tags themselves are in the server's
  data: Kiln reads `BuffTypeCollectionResource` and `SkillTreeResource` there too.
- **No other language** than English. A server mod that wants a player's language asks that player's client.

A game client (also one that hosts a world) has all of it in the game's text language.

## In the admin protocol

KAP answers that name a game thing carry `displayName` (camelCase) next to their existing name fields:
[admin-protocol.md](../launcher/admin-protocol.md), section 8.
