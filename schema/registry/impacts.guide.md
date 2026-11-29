## Edit it from a data pack

An impact is a template that runs an impact program: a projectile (`has: ["projectile"]`: a spell's bolt, an arrow, a thrown bomb,
an enemy's shot) or an area (`has: ["area"]`: an explosion, a zone, a slam's hit volume). Its id is its template's:
`game:projectile_player_staff_fireball_1`. **An edit is global**: every impact of the entry that spawns after it.

- `"field": "lifetime", "op": {"mul": 0.5}`: how long the impact exists, in seconds (a projectile's reach with its speed, an area's
  duration). Impacts that spawn after the edit get it; one already in the world keeps the end it spawned with.
- `"field": "pushBack", "op": "veryBig"`: how hard it pushes back what it hits (`pullSmall` and `pullNormal` pull it in), read when
  its program starts.
- `"field": "radius", "op": {"mul": 1.5}`: its size, the radius of its sphere (the first sphere of its normal collider: explosions,
  zones, most projectiles; impacts 0.1.1). One shaped as a box or a capsule reads `null`. It reaches impacts that spawn after the
  edit, and one in the world at its next move.
- `"field": "gravity", "op": 0`: how strongly gravity pulls it, a factor of the world's (Fireball I's bolt 0.1; impacts 0.1.1).
  Only the impacts with a factor of their own have one (60 on this build, all but one projectiles).
- An impact without a value of a field (no lifetime of its own, no push-back in its own data: the Fireball's explosion uses its
  program's default) reads `null`: an absolute value is refused for that impact alone and a relative operation refuses the edit.
  Select the impacts that have it, or name them.
- `kind` is read-only. A projectile's speed is the item that launches it: [items](items.md) `launch.speed` (straight ahead) and
  `launch.lift` (upward, a throw's arc), read at each launch; a cast whose spawn sets a speed of its own (the Lightning Ball spells')
  ignores the item's.
- No entry remove. **Entry add** (0.2.0-dev.32, GameStart only): `{"registry": "impacts", "entry": "add", "id": "<mod>:<name>", "like":
  "game:<impact>"}` (C# `Impacts.AddLike`) is a kiln.gamedata template clone of the like impact, running its program; the fields given
  are its own. A template clone of an impact that a mod makes through kiln.gamedata or Kiln.Blocks (a spell's projectile, its area) is
  an entry of its mod too. Raw paths are allowed (the template's own members); kiln.gamedata's `templates` section keeps working, and
  a registry edit is the later layer and wins (reported).

## Edit it from C#

```csharp
Kiln.Registry.Registries.For(context).Alter(stage =>
{
    var bolt = stage.Impacts["game:projectile_player_staff_fireball_1"];
    bolt.Lifetime = TimeSpan.FromSeconds(bolt.Lifetime.TotalSeconds * 0.6667);   // with a 1.5x launch speed: the same reach
    stage.Impacts["game:explosion_player_spell_lightburst_explosion1"].PushBack = ImpactPushBack.VeryBig;
    stage.Items["game:ammo_t1_spell_fire_ball_lvl10"].Launch.Speed *= 1.5;
});
```

`stage.Impacts` is a `RegistryEntries<ImpactEntry>` (`Kind` an `ImpactKind`, read-only; `Lifetime` a `TimeSpan`; `PushBack` an
`ImpactPushBack`; `Radius` and `Gravity` `double`s). The complete mod: [SpellRegistry sample](../../../../mods/samples/SpellRegistry/SpellRegistryMod.cs).

## Views

`RegistryViews.Find("impacts")` is the stable view (863 impacts on the current server build: 339 projectiles, 524 areas). The
advanced view `template` lists every template and reports `CoveredBy` where this registry maps the member ([views.md](views.md)).

Since 0.2.0-dev.32 an entry's `Template` is its template in that view, every component readable by kind
(`stage.Impacts["game:projectile_player_staff_fireball_1"].Template.Get<double>("components[staticGravityModifier].modifier")`; [views.md](views.md#kinds-of-value-a-templates-components)). A component path this registry maps one to one names the
field (`CoveredBy`, or `Covers` for one index), and `stage.View("template")[id].Set(path, value)` edits it as this registry's field
(at WorldLoad, HotReload or in `Registries.Change`; never inside GameStart, where views are not open yet).

## Worked example

Fireball I's bolt flies 1.5 times as fast for two thirds of its time, so it reaches as far, Light Burst's first blast pushes
harder, and the Fireball's explosion is half again as wide (SpellTweaks' collider radius edit):

```json
{
  "format": 1,
  "registry": {
    "alter": [
      { "registry": "items", "select": { "id": "game:ammo_t1_spell_fire_ball_lvl10" }, "field": "launch.speed", "op": { "mul": 1.5 } },
      { "registry": "impacts", "select": { "id": "game:projectile_player_staff_fireball_1" }, "field": "lifetime", "op": { "mul": 0.6667 } },
      { "registry": "impacts", "select": { "id": "game:explosion_player_spell_lightburst_explosion1" }, "field": "pushBack", "op": "veryBig" },
      { "registry": "impacts", "select": { "id": "game:explosion_player_spell_fireball_1" }, "field": "radius", "op": { "mul": 1.5 } }
    ]
  }
}
```

This is part of [`mods/samples/SpellRegistry`](../../../../mods/samples/SpellRegistry/content/spell-registry.json)'s pack.

## In multiplayer

Impact fields are the server's (`serverOnly`): the server spawns and ends the impacts and applies their push-back. A pack of impact
edits is `clients: none` ([choosing clients](README.md#registry-only-packs-choosing-clients)); `items.launch.*` follows the content
sync like the other item fields.

## Known limits

- Only impacts whose own data carries a value can take an edit of it; the others keep their program's default.
- A cast that sets its own spawn speed (the Lightning Ball spells) ignores `items.launch.*`.
- Not yet seen in a real game: a projectile living for its new lifetime, a hit pushing by the new push-back, an explosion of the new
  radius hitting what it reaches, a projectile falling by its new gravity, what a vanilla client shows of a changed projectile.
