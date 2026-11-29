## Edit it from a data pack

Stations take **no edit**: every field is read-only. The registry exists so a recipe can name its station and a mod can select
recipes by it. A station's id is the id of the item that builds it (`game:prop_production_t1_forge`; a villager's station: the
villager's item), or `game:station_<8 hex>` for the few without one.

What a data pack does with it is select recipes: `"select": {"id": "*", "where": {"station": "game:prop_production_t1_forge"}}`
over the [recipes](recipes.md) registry. Traits: `npc` (a villager's station).

## Edit it from C#

```csharp
registry.Alter(stage =>
{
    var forge = new RegistryId("game:prop_production_t1_forge");
    foreach (var recipe in stage.Recipes.Select())
        if (recipe.Station == forge) recipe.Duration /= 2;           // every forge recipe takes half as long
});
```

Reading the stations themselves is outside a pass, on the tick thread in your mod (`Registries.Read` is tick-thread only,
so an `OnRegistry` pass that calls it gets KILN101):

```csharp
if (!Kiln.Registry.Registries.Available) return;                 // kiln.registry
Kiln.Registry.Registries.Read(stage =>
{
    foreach (var station in stage.Stations.Select())
        Log.Info($"{station.Id.Value}: built by {station.Item}, villager's: {station.Npc}");
});
```

`stage.Stations` is a `RegistryEntries<StationEntry>` (`Item`, `Npc`: read-only properties, no setters).

## Views

`RegistryViews.Find("stations")` is the stable view (51 stations on the current server build, 7 without an item); every field
reads `Readable` and is marked `ReadOnly` ([views.md](views.md)).

## Worked example

Every forge recipe takes half as long. The station is only the selector; the edit is the recipes':

```json
{
  "format": 1,
  "registry": {
    "alter": [
      { "registry": "recipes", "select": { "id": "*", "where": { "station": "game:prop_production_t1_forge" } }, "field": "duration", "op": { "mul": 0.5 } }
    ]
  }
}
```

## In multiplayer

The registry is read-only and `serverOnly`: nothing syncs. What the example edits (recipe durations) syncs as the
[recipes](recipes.md#in-multiplayer) registry says.

## Known limits

- Read-only for the game's stations and recipes: a game recipe cannot move to another station and a station cannot be removed.
- **Entry add** (0.2.0-dev.32, GameStart only): `{"registry": "stations", "entry": "add", "id": "<mod>:<name>", "like":
  "game:craftingstation_workbench", "fields": {"item": "<mod>:<its item>"}}` (C# `Stations.AddLike(id, like, item, ...)`) is a
  workshop of the mod's own, placed by that item (one a mod adds); the recipes a mod adds with `"station": "<mod>:<name>"` (C#
  `Recipes.AddLike(id, like, station, ...)`) are its recipes. What a player places is a copy of what the like station's item
  places, running the mod's workshop, and the station's recipes are listed in a menu laid out as the like station's. The like is
  a station a player places (a villager's is refused), and one item places one station.
- One station has many placed forms (the game has 17 for the workbench), so what a placed chest or station does for its base is
  not a station's data: which containers count as a base's crafting stock and which take area deposits are the containers'
  templates, and no registry maps them yet ([README](README.md#stations-recipes-and-the-bases-storage)).
