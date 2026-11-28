# The `items` registry

<!-- Generated from schema/registry/items.json by tools/registrygen/registrygen.py. Do not edit. -->

Every item the game or a mod defines: stack sizes, rarity, levels, the gear numbers a tooltip shows (power, speed, damage, armour), costs, perks and sockets.

Schema version 0.1.4, experimental (KILNX031: may change in any release until it is marked stable). C# entry type `Kiln.Registry.ItemEntry`. What registries are, the stages, the conflict rules and how ids are made: [README](README.md).

Edits per call: 4,096. One `OnRegistry` callback (one phase of one entry point) or one `Registry.Change` takes at most this many edits of this registry; a call with more is refused whole, with the reason in kiln.log and registry.json, and nothing of it applies (the other calls do). The default for a registry whose schema declares none (4,096).

## Ids

- Game entries: `game:<stable name>`. Mod entries: `<mod id>:<name>`. All ids are lower case. The mod ids `game` and `kiln` are reserved: no mod's entries use them.
- The stable name starts as the item's debug name in lower case (Material_T1_Wood_Logs is game:material_t1_wood_logs). An item without a debug name is game:item_<its 32-bit item id as 8 hex digits>. When two items would get the same name, the one that held it first keeps it and the other is game:<name>~<first 8 hex digits of its GUID>.

## Fields

Applies: `now` = takes effect at the next use; `worldLoad` = takes effect when a world loads; `restart` = takes effect after a game restart. Ops: `number` = a value or the relative operations (mul, add, min, max, raiseOnly, lowerOnly); `set` = a value; `list` = clear, append, remove, replace; `indexed` = a list of fixed length, edited one element at a time (`xpPerLevel[2]`) with a value or a number operation. A field of a list's elements is named with [] in this table and with the element's index in an edit (`entries[3].chance`, or [*] for every element). Mapping: whether this Kiln maps the field onto the game; an unproven or unmapped field is refused per entry, with the reason, until a Kiln update maps it. Joined client: when a joined Kiln client consumes a server edit; see [README](README.md#what-a-joined-client-sees).

Groups of fields:

- `levels`: The item's level range. New copies are made inside it; a save load clamps existing copies into it.
- `damage`: The kinds of damage a hit deals. The hit kinds (cut to poison) are shares that should add up to 1; wood, stone, metal and explosion are whole numbers.
- `armor`: The armour of each kind the tooltip shows at levels.min. Kiln solves the game's share for it with the balance table's constants.
- `fuel`: What the item gives as fuel. No game code reads the burn time on this game build (only whether an item is a fuel), so edits of it stay refused.
- `launch`: What the item launches when it is used: a spell's projectile, an arrow, a thrown bomb or bait. The launch's speed, in metres per second, relative to the one who launches it. A staff's or a bow's own value counts when its ammunition (the spell, the arrow) has none of its own. Read at each launch: the next one takes it. A cast whose spawn sets a speed of its own ignores the item's (the Lightning Ball spells' cast): an edit changes nothing there.
- `gem`: A gem's own numbers (an item of the gem kind, in a weapon's socket): the values its effect starts from at the gem's first level; the game grows each with the gem's level. Read when the gem's effect starts: when the weapon is equipped or taken into the hand, or the socket's gem changes. A gem already at work keeps its numbers until then.
- `buff`: The buff an item gives when it is used, such as the status a food gives when it is eaten.
- `bonus`: What an item adds to its user's numbers: a food or a potion with the buff it gives, a ring or a piece of armour while it is worn. These are the item's own amounts: a food's buff takes them from the item that applied it. Read when the item's effect starts: the next use of a food, the next time gear is put on (gear worn keeps its numbers until it is taken off and put on again).
- `restore`: What a use of the item gives back: a potion's health or mana, a bandage's share of health, a mana-over-time potion's mana per tick.

| Field | Type | Applies | Ops | Since | Mapping | Joined client | About |
|---|---|---|---|---|---|---|---|
| `maxStack` | int 1..65535 | worldLoad | number | 0.1.0 | mapped | worldLoad | The largest stack. In place before the world's save is read: a lower value cuts stacks in that save. |
| `rarity` | enum (common, uncommon, rare, epic, legendary) | now | set | 0.1.0 | mapped | now | The rarity a new copy gets when it does not roll one. Copies that exist keep theirs. |
| `rolled` | bool | now | set | 0.1.0 | mapped | serverOnly | New copies roll their rarity (and perks) instead of taking rarity. Copies that exist keep theirs. |
| `levels.min` | int 1..105 | now | number | 0.1.0 | mapped | now | The lowest level (also the level power and armour are shown at). |
| `levels.max` | int 1..105 | now | number | 0.1.0 | mapped | now | The highest level. |
| `socket` | bool | now | set | 0.1.0 | mapped | serverOnly | New copies get a gem socket. |
| `perks` | list of ref perks, at most 5 | now | list | 0.1.0 | mapped | now | The perk of each rarity slot, common first. A copy fills rarity + 1 slots. New copies only. |
| `power` | int 0..100000 | now | number | 0.1.0 | mapped | now | The damage the tooltip shows at levels.min. Kiln solves the game's damage factor for it with the balance table's constants. Formula: `gear.power`. |
| `speed` | float 0.01..100 | now | number | 0.1.0 | mapped | now | The speed factor of the weapon's damage (multiplies power). |
| `hasDamage` | bool | now | read-only | 0.1.0 | mapped | serverOnly | The item deals damage (power, speed and damage apply). |
| `damage.cut` | float 0..10 | now | number | 0.1.0 | mapped | now | The share of a hit dealt as cut damage. |
| `damage.pierce` | float 0..10 | now | number | 0.1.0 | mapped | now | The share of a hit dealt as pierce damage. |
| `damage.blunt` | float 0..10 | now | number | 0.1.0 | mapped | now | The share of a hit dealt as blunt damage. |
| `damage.fire` | float 0..10 | now | number | 0.1.0 | mapped | now | The share of a hit dealt as fire damage. |
| `damage.ice` | float 0..10 | now | number | 0.1.0 | mapped | now | The share of a hit dealt as ice damage. |
| `damage.shroud` | float 0..10 | now | number | 0.1.0 | mapped | now | The share of a hit dealt as shroud damage. |
| `damage.lightning` | float 0..10 | now | number | 0.1.0 | mapped | now | The share of a hit dealt as lightning damage. |
| `damage.poison` | float 0..10 | now | number | 0.1.0 | mapped | now | The share of a hit dealt as poison damage. |
| `damage.healing` | float 0..10 | now | number | 0.1.0 | mapped | now | The share of a hit that heals instead of hurting; not counted in the hit shares. |
| `damage.wood` | int 0..1000000 | now | number | 0.1.0 | mapped | now | The damage a hit deals to wood, a whole number. |
| `damage.stone` | int 0..1000000 | now | number | 0.1.0 | mapped | now | The damage a hit deals to stone, a whole number. |
| `damage.metal` | int 0..1000000 | now | number | 0.1.0 | mapped | now | The damage a hit deals to metal, a whole number. |
| `damage.explosion` | int 0..1000000 | now | number | 0.1.0 | mapped | now | The explosion damage a hit deals, a whole number. |
| `hasArmor` | bool | now | read-only | 0.1.0 | mapped | serverOnly | The item gives armour (armor applies). |
| `armor.physical` | int 0..100000 | now | number | 0.1.0 | mapped | now | The physical armour the tooltip shows at levels.min. Formula: `gear.armor`. |
| `armor.magical` | int 0..100000 | now | number | 0.1.0 | mapped | now | The magical armour the tooltip shows at levels.min. Formula: `gear.armor`. |
| `armor.cut` | int 0..100000 | now | number | 0.1.0 | mapped | now | The cut armour the tooltip shows at levels.min. Formula: `gear.armor`. |
| `armor.pierce` | int 0..100000 | now | number | 0.1.0 | mapped | now | The pierce armour the tooltip shows at levels.min. Formula: `gear.armor`. |
| `armor.blunt` | int 0..100000 | now | number | 0.1.0 | mapped | now | The blunt armour the tooltip shows at levels.min. Formula: `gear.armor`. |
| `armor.fire` | int 0..100000 | now | number | 0.1.0 | mapped | now | The fire armour the tooltip shows at levels.min. Formula: `gear.armor`. |
| `armor.ice` | int 0..100000 | now | number | 0.1.0 | mapped | now | The ice armour the tooltip shows at levels.min. Formula: `gear.armor`. |
| `armor.shroud` | int 0..100000 | now | number | 0.1.0 | mapped | now | The shroud armour the tooltip shows at levels.min. Formula: `gear.armor`. |
| `armor.lightning` | int 0..100000 | now | number | 0.1.0 | mapped | now | The lightning armour the tooltip shows at levels.min. Formula: `gear.armor`. |
| `block` | float 0..1 | now | number | 0.1.0 | mapped | now | How well the item blocks (0 to 1). The game reads it for each new block or attack of the item, so an edit applies at the next one. |
| `staminaCost` | float 0..100000 | now | number | 0.1.0 | mapped | now | The stamina a use costs, at the next payment. |
| `manaCost` | float 0..100000 | now | number | 0.1.0 | mapped | now | The mana a use costs, at the next cast. |
| `fuel.burnTime` | time s 0..86400 | worldLoad | number | 0.1.0 | unproven: no game code reads an item's burn time on this build, only whether the item is a fuel, so an edit of it would change nothing | unknown | How long one item burns. |
| `comfort` | int 0..1000 | now | number | 0.1.0 | mapped | now | The comfort the item gives while a player plays it (the game's instruments). The game reads it at every pass, so an edit applies at once. |
| `launch.speed` | float m/s 0..1000 | now | number | 0.1.2 | mapped | now | The forward speed: how fast a projectile or a throw leaves (0: the item launches nothing at a speed of its own). |
| `launch.lift` | float m/s -1000..1000 | now | number | 0.1.2 | mapped | now | The upward part of the launch: the arc of a throw (0 for spells and arrows, which fly straight). |
| `gem.damage` | float 0..100000 | now | number | 0.1.3 | mapped | now | The damage the gem's effect deals (its cut, fire, shock or other damage, per hit or per tick), at the gem's first level. A whole number on this game build: a fraction is refused. Gems without one read null and refuse an edit. |
| `gem.debuffDuration` | time s 0..3600 | now | number | 0.1.3 | mapped | now | How long the debuff the gem applies lasts (a bleed, a burn, a slow), in seconds, at the gem's first level. Gems whose debuff has no time of their own read null and refuse an edit. |
| `gem.debuffDamageMod` | float 0..100 | now | number | 0.1.4 | mapped | now | The damage modifier the gem's debuff hits with (the bleed's, the burn's: a factor of its damage). It replaces the debuff's own amount (buffs.magnitude) whenever the gem applies it. Gems without one read null and refuse an edit. |
| `buff.duration` | time s 0..86400 | now | number | 0.1.3 | mapped | now | How long the buff the item gives lasts, in seconds (a food's status after it is eaten; the world's food duration setting still applies on top). Read at each use: the next one takes it; a buff already running keeps its end. Items without a time of their own read null and refuse an edit. |
| `bonus.health` | float -100000..100000 | now | number | 0.1.3 | mapped | now | What the item adds to its user's maximum health, in points: a food's buff while it lasts, a ring or a piece of armour while it is worn. A whole number on this game build: a fraction is refused. Items without it read null and refuse an edit. |
| `bonus.stamina` | float -100000..100000 | now | number | 0.1.3 | mapped | now | What the item adds to its user's maximum stamina, in points: a food's buff while it lasts, a ring or a piece of armour while it is worn. A whole number on this game build: a fraction is refused. Items without it read null and refuse an edit. |
| `bonus.mana` | float -100000..100000 | now | number | 0.1.3 | mapped | now | What the item adds to its user's maximum mana, in points: a food's buff while it lasts, a ring or a piece of armour while it is worn. A whole number on this game build: a fraction is refused. Items without it read null and refuse an edit. |
| `bonus.healthRegen` | float -100000..100000 | now | number | 0.1.3 | mapped | now | What the item adds to its user's health regeneration, in points: a food's buff while it lasts, a ring or a piece of armour while it is worn. A whole number on this game build: a fraction is refused. Items without it read null and refuse an edit. |
| `bonus.staminaRegen` | float -100000..100000 | now | number | 0.1.3 | mapped | now | What the item adds to its user's stamina regeneration, in points: a food's buff while it lasts, a ring or a piece of armour while it is worn. Whole numbers on this game build (a fraction is refused there), but for one boot armour that keeps it as a fraction. Items without it read null and refuse an edit. |
| `bonus.manaRegen` | float -100000..100000 | now | number | 0.1.3 | mapped | now | What the item adds to its user's mana regeneration, in points: a food's buff while it lasts, a ring or a piece of armour while it is worn. A whole number on this game build: a fraction is refused. Items without it read null and refuse an edit. |
| `bonus.meleeDamage` | float -10..10 | now | number | 0.1.3 | mapped | now | What the item adds to its user's melee damage, as a share (0.05 is 5%): a food's buff while it lasts, a ring or a piece of armour while it is worn. Items without it read null and refuse an edit. |
| `bonus.rangedDamage` | float -10..10 | now | number | 0.1.3 | mapped | now | What the item adds to its user's ranged damage, as a share (0.05 is 5%): a food's buff while it lasts, a ring or a piece of armour while it is worn. Items without it read null and refuse an edit. |
| `bonus.magicDamage` | float -10..10 | now | number | 0.1.3 | mapped | now | What the item adds to its user's magic damage, as a share (0.05 is 5%): a food's buff while it lasts, a ring or a piece of armour while it is worn. Items without it read null and refuse an edit. |
| `bonus.movement` | float -1..10 | now | number | 0.1.4 | mapped | now | What the item adds to its user's movement speed, as a share (below 0: a slow; the bad butter's -0.9, a gem's -0.3). It replaces the amount of the buff the item applies (buffs.magnitude) whenever this item applies it. Items without it read null and refuse an edit. |
| `bonus.attribute` | float -100000..100000 | now | number | 0.1.4 | mapped | now | What the item adds to the attribute the item names (an attribute flask's amount, some armour's share): the item's own amount, which replaces that of the buff it applies (buffs.magnitude). Its unit is the attribute's (points, a share, seconds). Whole numbers on the items that keep it whole (a fraction is refused there). Items without it read null and refuse an edit. |
| `restore.health` | float 0..100000 | now | number | 0.1.3 | mapped | now | The health a use of the item gives (a health potion's heal). Most potions keep it as whole points (a fraction is refused there). The game's heal-over-time potions hold it twice, a whole number and a fraction: Kiln's field is the first of the two, the fraction on four of them and the whole number on two (T1 and T4), and which of the two their heal reads is not traced. Read at each use. Items without it read null and refuse an edit. |
| `restore.mana` | float 0..100000 | now | number | 0.1.3 | mapped | now | The mana a use of the item gives (a mana potion's). A whole number on this game build: a fraction is refused. Read at each use. Items without it read null and refuse an edit. |
| `restore.healthShare` | float 0..1 | now | number | 0.1.4 | mapped | now | The share of its user's maximum health a use of the item heals (a bandage's: 0.04 to 0.08). It replaces the amount of the buff the item applies (buffs.magnitude). Read at each use. Items without it read null and refuse an edit. |
| `restore.manaGain` | float 0..100000 | now | number | 0.1.4 | mapped | now | The mana a use gains as it goes: a mana-over-time potion's at each tick, a mana leech beam spell's at each hit. It replaces the amount of the buff the item applies (buffs.magnitude). The spells keep it as whole numbers (a fraction is refused there). Read at each use. Items without it read null and refuse an edit. |

## Traits

Selectors ask for these with `has` / `hasNot`.

| Trait | Means |
|---|---|
| `weapon` | deals damage (hasDamage) |
| `armor` | gives armour (hasArmor) |
| `stackable` | maxStack above 1 |

## Entries

- Add (stage add, id `<your mod id>:<name>`): yes.
- Add requires GameStart and an explicit present Kiln `like` id; clone chains end at a game entry. Kiln retains the stable identity and pins the structural base install-wide. Use a new id for an incompatible base.
- Remove (hidden): GameStart only. Retains records and usable saved copies in inventory, equipment and containers; hides random loot and dependent recipes, and disables direct-drop slots without resizing. Whole removal is refused for unproven drop/recipe dependencies, missing group metadata or a group with no surviving spawnable stack. Removal wins later registry chance/weight conflicts.
- Raw game paths in edits (the Advanced tier): allowed.
