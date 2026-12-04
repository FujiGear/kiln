# kiln.gameplay.hammer / `HammerMaterials`: the hammer's material per player

A voxel material per player for the game's own hammer. While a player has one, every shape that player's hammer places is
made of it instead of the material the selected building item gives: stone, dirt, an ore, or any building material the
game defines. The game takes the cost as always (the selected item's) and runs every check as always; the shape's cells
are the server's own voxel edit, replicated to every client like any placement. Which player may use which material is
the mod's decision.

**Since 0.2.0-dev.32.16.** Bound on servers 26430253, 27054986 and 27094742 and on the clients 26430625, 27054636,
27063612 and 27093864 for a host's own world (sigdb feature `gameplay.blueprint_material`). **Not checked in a real game
yet:** a read-only sigdb test on each exe, host tests of the store and the substitution, and C# tests over a stand-in
table cover it. How a shape of a terrain material looks and behaves once placed, only a real game shows. Tell us what you
see.

| Layer | Where |
|---|---|
| C table | `native/core/abi/services/kiln_gameplay_hammer.h` (`kiln.gameplay.hammer` v1, registered by kiln-gameplay) |
| Native | `native/services/gameplay/hammer_core.cpp` (the store, the rules), `hammer.cpp` (the hook, the table, the row) |
| Managed | `managed/services/Kiln.Gameplay/HammerMaterials.cs`: `HammerMaterials`, `HammerMaterialResult` |
| sigdb | `sigdb/symbols/server.d/gameplay-hammer.json` (`gameplay.blueprint_material`; in both compositions) |
| Game side | [docs/re/building.md, "The hammer's material"](../../re/building.md#9-the-hammers-material-kilngameplayhammer-since-020-dev3216-dis) |
| Tests | `native/services/gameplay/tests/hammer_test.cpp` (asan, tsan; `tests/run.sh`); `tools/sigport/tests/test_gameplay_hammer.py`; `managed/tests/Kiln.Api.Tests/HammerMaterialsTests.cs` |

## C#

```csharp
// server side (a dedicated server, or the host): the voxel material catalog says which ids the game defines
var catalog = await Content.LoadVoxelMaterialsAsync();
if (!HammerMaterials.Available || catalog.Get(cellId) is not { } stone) return;
var r = HammerMaterials.Set(player, stone.CellId);      // every shape this player's hammer places is stone now
if (!r.Ok) Log.Info($"no hammer material: {r.Reason}");

int? now = HammerMaterials.MaterialOf(player);           // whichever mod set it
HammerMaterials.Clear(player);                           // the selected item's material again (only what this mod set)
```

- `HammerMaterials.Available`: the row `gameplay.hammer_material` is on and kiln.gameplay.hammer is there. Any thread;
  never throws. A joined client has the row too (from its own kiln-gameplay) but no server world: `Set` refuses there.
- `HammerMaterials.Set(EntityId player, int cellId)`: the player's material from now on, replacing any earlier one
  (whichever mod set it). `cellId` is a `VoxelMaterial.CellId`: 1..127 terrain, 128..255 building. Not `Ok`, with the
  reason, when the id is not a material the game defines, the catalog is not read yet (the first call starts reading it:
  try again, or `await Content.LoadVoxelMaterialsAsync` first), the entity is not a player in game, no server world
  runs here, or 64 other players have one. Throws `ArgumentException` for `EntityId.None` and `KilnUnavailableException`
  where the row is off.
- `HammerMaterials.Clear(EntityId player)`: false when the calling mod set none for that player (another mod's stays).
- `HammerMaterials.MaterialOf(EntityId player)`: the cell id, or null. Its name: `VoxelMaterialCatalog.Get(id).DisplayName`.

A material goes when the player leaves, when the server world stops, when the mod that set it unloads, and with `Clear`.
The leave rule is kiln-gameplay's own (kiln.players' leave event, for C and C# callers alike): a player's entity id is
the game's slot + 1, so the next player in that slot never inherits a material.

## What changes in the game

- **Only the cells.** The game's placement of a hammer shape (`PlaceBlueprint`) loads the voxel material of the
  selected building item; Kiln replaces that one value for a player with a material. The cost, the checks (reach, zones,
  occupied space, permission) and the shape are the game's as always.
- **The game's effects still see the item.** The same placement reads the item's material twice more: to pick the
  placement's sound and particles, and for its own "terrain or building material" test. Both still see the selected
  item's own material (Advanced Terrain Edit's Material Overlay does the same at the same instruction).
- **Terrain materials** (1..127) are written into the shape's cells as the game writes any material; how such a shape
  looks, digs and drops afterwards is the game's and is not checked in a real game yet.
- **Authority only.** The placement runs where the server world runs (a dedicated server, or a host's own world); the
  result reaches clients as any voxel edit does. Nothing is changed on a joined client.

## Threads

Any thread for every member. The link runs on the game's worker thread that places the shape; it reads one entry of a
small lock-free table and never waits.

## The lazy hook

Kiln adds its link at the **first `Set` of the process**, never at boot: a server without a mod that uses hammer
materials never has the hook. The install is a checked one (every other thread stopped and checked to stand outside the
replaced bytes). When some thread could not be checked nothing is written and that `Set` is refused with "try again
later" (the row stays available); a `Set` at least a second later tries again, three attempts in all. Any other
failure, or the third refusal, is final for the process: the row turns `faulted`.

## Capability row `gameplay.hammer_material`

| State | Reason | When |
|---|---|---|
| available | none | kiln-gameplay with kiln.gameplay.hammer, the site verified on this build: "ready ... hooked at the first set", then "hooked" |
| unavailable | `service-older` | a kiln-gameplay before 0.2.0-dev.32.16 (Kiln.Gameplay says so then) |
| unavailable | `symbol-missing` | sigdb `gameplay.blueprint_material` did not resolve on this build, or its offsets are out of range (the text names it) |
| unavailable | `faulted` | the first set's install failed for good |

## C

```c
const KilnGameplayHammerApi* hm =
    (const KilnGameplayHammerApi*)api->service((KilnStr){"kiln.gameplay.hammer", 20}, 1);
if (hm && hm->set(owner, player, 3u) == KILN_OK) { /* the player's hammer places material 3 */ }
uint32_t material = 0; KilnOwner by = 0;
if (hm && hm->get(player, &material, &by) == KILN_OK) { /* ... */ }
hm->clear(owner, player);                    /* player 0: every material this owner set */
```

- `set(owner, player, material)`: `KILN_OK`; `KILN_ERR_INVALID_ARGUMENT` (owner 0, player 0, material 0 or above 255),
  `KILN_ERR_REVOKED`, `KILN_ERR_UNAVAILABLE` (the row is off, or the first install was refused: try again later),
  `KILN_GAMEPLAY_HAMMER_ERR_NO_WORLD` (no server world runs in this process), `KILN_ERR_BUFFER_TOO_SMALL`
  (`KILN_GAMEPLAY_HAMMER_MAX_PLAYERS`, 64, other players have one). The C table checks only the range; which ids the
  game defines is the content catalog's (Kiln.Content's voxel materials, which the C# layer asks).
- `clear(owner, player)`: `KILN_ERR_NOT_FOUND` when the owner set none for that player. A player who leaves loses the
  material without a `clear` (kiln.players' leave event, once kiln.players is loaded).
- `get(player, &material, &owner)`: either out may be NULL; `KILN_ERR_NOT_FOUND` when none.
- `status(&out)`: `KilnGameplayHammerStatus` (24 bytes): `players`, `installed`, `applied` (placements that took a
  mod's material since boot).
