## Edit it from a data pack

`abilities` is [kiln.gamedata](../../services/gamedata.md)'s sequence data under Kiln names: every action the game plays as a
timed sequence. An id is the name of the ability's first part in lower case (`game:attack_player_staff_fixedanim_fireball_fast`
is Fireball I's quick cast). The fields are its first moments of each kind, in seconds from the ability's start:

| Field | The moment |
|---|---|
| `timing.release` | the ability releases what it spawns (a projectile, a thrown item, a summon) |
| `timing.hit` | its first hit or area effect starts |
| `timing.cost` | it pays its cost (mana, stamina, a charge) |
| `timing.buff` | it applies its first buff |
| `timing.sound` | its first sound plays (a cast's whoosh, a swing's sound; abilities 0.1.1) |
| `timing.effect` | its first visual effect plays (a cast's flash at the hand; only clients show it; abilities 0.1.1) |
| `timing.shake` | it first shakes the camera (abilities 0.1.1) |
| `timing.noise` | it first makes a noise creatures can hear, which draws enemies (abilities 0.1.1) |

`length` (abilities 0.1.1) is how long the ability plays, in seconds: the next playback takes a change (one already playing keeps
its end), and a moment after the new end never comes.

- `"field": "timing.release", "op": 0.45`, or `{"mul": 0.8}`. Each field is the **first** such moment: every event of the same kind
  at that moment moves with it, and every other event stays (later moments of that kind, the other kinds and the animation
  events).
- An ability that has no such moment refuses the edit; a time after the ability ends never comes.
- A spell's costs are its item's (`items.manaCost`, `items.staminaCost`); the game has no cooldown for players beyond this timing.
- No raw paths and no entry remove. **Entry add** (0.2.0-dev.32, GameStart only): `{"registry": "abilities", "entry": "add", "id":
  "<mod>:<name>", "like": "game:<ability>"}` (C# `Abilities.AddLike`) is a kiln.gamedata sequence clone of the like ability; the
  fields given are its own. A sequence clone a mod makes through kiln.gamedata or an ability block is an entry of its mod too
  (`<mod>:<its name without "<mod>.">`), listed in registry.json's `added`, and other mods' edits reach it. The old `sequences`
  data-pack section (the game's own paths) keeps working; a registry edit is the later layer and wins (reported).

## Edit it from C#

```csharp
Kiln.Registry.Registries.For(context).Alter(stage =>
{
    var cast = stage.Abilities["game:attack_player_staff_fixedanim_fireball_fast"];
    cast.Timing.Release = TimeSpan.FromSeconds(0.45);      // the projectile leaves earlier...
    cast.Timing.Cost = TimeSpan.FromSeconds(0.45);         // ...and the mana is paid at the same moment
});
```

`stage.Abilities` is a `RegistryEntries<AbilityEntry>` with one group, `Timing` (`Release`, `Hit`, `Cost`, `Buff`, `Sound`, `Effect`, `Shake`, `Noise`;
`TimeSpan`s), and `Length` (a `TimeSpan`). The
complete mod: [SpellRegistry sample](../../../../mods/samples/SpellRegistry/SpellRegistryMod.cs).

## Views

`RegistryViews.Find("abilities")` is the stable view; the buff an ability applies is the [buffs](buffs.md) registry's
([views.md](views.md)).

## Worked example

Fireball I releases its projectile at 0.45 s instead of 0.65 s and pays its mana at the same moment:

```json
{
  "format": 1,
  "registry": {
    "alter": [
      { "registry": "abilities", "select": { "id": "game:attack_player_staff_fixedanim_fireball_fast" }, "field": "timing.release", "op": 0.45 },
      { "registry": "abilities", "select": { "id": "game:attack_player_staff_fixedanim_fireball_fast" }, "field": "timing.cost", "op": 0.45 }
    ]
  }
}
```

This is [`mods/samples/SpellRegistry`](../../../../mods/samples/SpellRegistry/content/spell-registry.json)'s pack
([SpellTweaks](../../../../mods/samples/SpellTweaks) moves each event by its kiln.gamedata path instead).

## In multiplayer

A `timing.*` edit makes the server spawn, hit, pay, apply buffs and make noise at the new time (its sound and camera shake
moments it takes at the new time too; what a dedicated server does with them is not traced). The Joined client column says `now`:
a Kiln client gets the new time through the content sync (kiln.gamedata's sequence values) and plays the ability at it. A vanilla
client keeps playing the ability's animation and effects at the old times. `timing.effect` (the first visual effect) is the
clients' alone: a dedicated server never reads it, so on one only Kiln clients show the new time. One exception: a time moved past a later event of the same
kind in that ability is not sent, so Kiln clients keep the old time there too (the server still acts at the new one); a move that
keeps the order (earlier, or later but not past such an event) is sent. `length` acts on the server the same way (the server ends
the ability; a vanilla client plays its own length, a Kiln client gets the new one). A pack of timing or length edits is `clients: kiln`
([choosing clients](README.md#registry-only-packs-choosing-clients)).

## Known limits

- Only the first moment of each kind is a field; later events of a kind move through the older `sequences` paths.
- Only the first sound, visual effect, camera shake and noise are fields; the animation events are not: they stay where the game
  put them.
- Not yet seen in a real game: an ability's timing on a joined client, and a moved moment against the animation.
