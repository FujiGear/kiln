// SPDX-License-Identifier: MIT
// kiln.worldtables, the portable part: what a mod's file says, the id allocator, and the writers over a resource's bytes.
// No Windows, no game, no Kiln API, so tests/ runs it on the host. The layouts come from the game's reflection (reflect.cpp).
#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

namespace kwt {

using Bytes = std::vector<uint8_t>;
using ojson = nlohmann::ordered_json;

struct Guid {
    std::array<uint8_t, 16> b{};
    bool zero() const;
    std::string text() const;  // lower-case .NET "D" form
    static bool parse(const std::string& s, Guid* out);
    auto operator<=>(const Guid&) const = default;
};

uint32_t fnv1a(const void* data, size_t n);
// Kiln.Blocks' BlockIds.Derive: UUIDv5(<mod>:<kind>:<name>) in Kiln's namespace. A C# handle and the boot merge agree on it.
Guid derive_guid(const std::string& mod, const std::string& kind, const std::string& name);
// A GUID's ItemId: FNV-1a over its bytes.
uint32_t item_id_of(const Guid& g);

// Field offsets from the game's reflection, so a game update that moves a field needs nothing from Kiln.
struct ConfigLayout {
    uint32_t stride = 0, id = 0, item = 0, hardness = 0, rate = 0, health = 0, klass = 0, conditional = 0;
    uint32_t roof = UINT32_MAX;  // buildings only
    uint32_t flatten = UINT32_MAX, sliding = UINT32_MAX;  // terrain only: canBeFlattened, isSlidingMaterial
};
struct Layouts {
    uint32_t reg_terrain = 0, reg_building = 0, reg_size = 0;
    ConfigLayout terrain, building;
    uint32_t world_guids = 0, world_size = 0;
    uint32_t pools = 0, pool_stride = 0, pool_materials = 0, pool_name = 0;
    uint32_t blueprints = 0, bp_stride = 0, bp_item = 0, bp_data = 0, bp_size = 4, bp_compressed = 24;
    uint32_t item_pool_ref = UINT32_MAX;
    std::string pool_reason;
    uint32_t pool_id = UINT32_MAX, pool_slot = UINT32_MAX;  // custom pools only; unresolved refuses the writer
    std::vector<std::string> hardness_names, class_names;  // value = index
};

struct Strength {
    std::optional<int> hardness;
    std::optional<int32_t> health;
    std::optional<int> breaks;
    std::optional<uint32_t> items_per_blocks;
    std::optional<std::string> drops;  // an item: its GUID text once resolved
    bool any() const { return hardness || health || breaks || items_per_blocks || drops; }
};

// What the materials registries decided for one strength field of a tweak (yield_to_registry, review-gate-g11b): left out (the
// registry's value stands) or stacked (a Gate mod's relative edit on the tweak's value: `value` is what the merge writes, where
// registry.json's result, written by kiln.content before this merge, is computed on the game's value). status.json lists them.
struct RegistryDecision {
    std::string field, by;  // "health"; "materials[game:building_0000001b].health (mod newdig2)"
    bool stacked = false;
    double value = 0;
};

struct Tweak {
    std::string mod, dir, block, material, definition;
    Strength strength;
    // after resolving
    int cell = -1;
    std::vector<RegistryDecision> registry;  // after yield_to_registry
};

struct Material {
    Guid guid;
    std::string mod, dir, block, definition = "{}";
    Strength strength;
    bool roof = false;
    bool live = true;
    bool item = false;      // has a block item: FNV of derive_guid(mod, "item", name)
    uint32_t item_id = 0;
    Guid item_guid;         // that block item
    // What digging it gives back unless its strength says: the main input of its recipe, at the recipe's ratio, as every game block does.
    std::string loot_from;  // the recipe's first input, as written
    uint32_t loot_count = 0, loot_makes = 1;
    // A terrain material (cell 1..127, terrain.h): the game material it starts from and the one whose look it takes, by name, then by cell; the
    // game's flatten and sliding flags. `item` is its placeable item in the terrain pool.
    bool terrain = false;
    std::string like, look;
    int like_cell = -1, look_cell = -1;
    std::optional<bool> flatten, sliding;
};
// strength.drops of a new material: its own block item, rather than an item by name.
inline const char* const kDropsOwnBlock = "block";
// Blocks dug per loot item for a recipe that makes `makes` blocks from `count` of its main input: the recipe's ratio, at least 1.
uint32_t loot_rate(uint32_t makes, uint32_t count);

struct Placed {
    Material m;
    int cell = 0;
    bool reused = false;
};

// Reads the sections of one file. Errors name the file, the block and the field; a wrong block is left out and the
// file's other blocks stay.
// A shape of the mod's own (BlueprintBlock): its blueprint item's entry in the shapes table, one bit per half-metre cell, and its preview model.
struct Shape {
    std::string mod, block, definition;  // definition: the normal form a define compares
    Guid item;                           // the blueprint item: UUIDv5(<mod>:item:<name or was>), as Kiln.Blocks makes it
    uint32_t item_id = 0;
    uint32_t x = 0, y = 0, z = 0;
    Bytes bits;                          // bit i = cell x + X * (y + Y * z), y up, lowest bit first
    bool roof = false;
    std::string material_pool;
    Guid pool;
    std::set<std::string> dependencies;
    bool terrain_brush = false;          // raw fill bytes rather than building-shape bits
    // A scaled copy of a game shape (ScaledShapeBlock, a file's "scaledShapes" section, since 0.2.0-dev.32.16): the game shape as mods
    // name it (its Kiln id, game:<its debug name in lower case>) and the factor (kMinShapeScale..kMaxShapeScale). Its size, cells and
    // preview come from the game's own when the tables merge (resolve_scaled); until then x/y/z/bits are empty.
    std::string scale_of;
    uint32_t scale = 0;
    std::string base_name;               // the game shape item's debug name, once resolved
    uint32_t base_item_id = 0;
    Bytes model;                         // the preview model scaled from the game's own; empty: made from the cells (voxel_model)
    bool scaled() const { return scale != 0; }
};
// "block blueprint <name> (mod <mod>)", "block scaledShape <name> (mod <mod>)": how the merge names a shape in what it refuses.
std::string shape_label(const Shape& s);

// A crafting prop of a mod (PropBlock.Provides): a place in the game's table of props a recipe can ask to stand near (WorkshopRegistryResource.craftingProps), kiln.worldtables'
// own like a material's id. Read from the "provides" of a prop block in a data file, or from a "craftingProps" block that code defined. docs/kiln/services/worldtables.md.
struct CraftingProp {
    std::string mod, block, name;   // name: what players read, from the block's "name"
    std::string definition;         // the normal form a define compares
    Guid guid;                      // UUIDv5(<mod>:craftingprop:<key>): as Kiln.Blocks makes it
    uint32_t prop_id = 0;           // keen::CraftingPropId: the GUID's FNV-1a
    Guid item;                      // the item that places it: UUIDv5(<mod>:item:<key>)
    uint32_t item_id = 0, name_tag = 0;
    int index = -1;                 // its place in the game's mask of props, once allocated
};

struct PoolEntry {
    std::string material, game_material;
    // Tool pools alone: the item that places this terrain cell, and its authoritative placement rate.
    std::string item;
    uint32_t terrain_material = 0, voxels_per_item = 0;
};
struct PoolDefinition {
    std::string mod, block, definition;
    Guid guid;
    bool roof = false, valid = true;
    std::vector<PoolEntry> entries;
    std::set<std::string> dependencies;
    bool tool = false;
};
struct PoolGameMaterial { uint32_t item = 0; bool roof = false; bool ambiguous = false; int cell = -1; bool vanilla_terrain = false; };
// An item of the game that places a voxel material (its voxel reference is set): its debug name, its ItemId and the
// cell it places (building cells 128..255).
struct GameBlockItem { std::string debug_name; uint32_t item_id = 0; int cell = -1; };
struct ModFile {
    std::string mod, dir, file, clients;
    std::vector<PoolDefinition> pools;
    std::set<std::string> dependencies;
    std::vector<CraftingProp> craft_props;
    std::vector<Shape> shapes;
    std::map<std::string, ojson> strengths;  // the mod's "strengths" section: what "strength": "<name>" means
    std::map<std::string, ojson> surfaces;   // the mod's "surfaces" sections: what "surface": "<name>" means
    std::vector<Tweak> tweaks;
    std::vector<Material> materials;
    std::vector<std::string> errors;
};
ojson parse_relaxed(const std::string& text);
void read_blocks(const ojson& doc, ModFile* out);
void read_shape(const std::string& name, const ojson& j, const ModFile& mf, Shape* out, std::vector<std::string>* errors);
bool base64_decode(const std::string& text, Bytes* out);
void read_strength(const ojson& j, const std::string& where, const std::string& mod_block, Strength* s, std::vector<std::string>* errors);

// The enum values mods write; the numbers are the game's.
inline const char* const kHardnessJson[] = {"soft", "slightlyHard", "moderatelyHard", "hard", "veryHard", "unbreakable"};
inline const char* const kBreaksJson[] = {"none", "wood", "stone", "metal"};

// The ids. free_ids: never used by the game, ascending; deprecated: reusable, ascending. A live material over the room goes in
// `refused` by name; kept materials are never dropped, so what they hold is what live ones can't have.
struct Allocation {
    std::vector<Placed> placed;  // live first, then kept, each sorted by GUID text
    std::vector<std::string> refused;
    size_t room = 0;
};
Allocation allocate(std::vector<Material> live, std::vector<Material> kept, const std::vector<int>& free_ids, const std::vector<int>& deprecated,
                    const std::vector<Material>& remembered = {});

// What client and server have to agree on: 16 hex digits over the live materials' ids and GUIDs.
std::string handshake_hash(const std::vector<Placed>& placed);
inline const char* const kEmptyHash = "0000000000000000";

// ---- the build menu's pools ---------------------------------------------------------------------------------------
// A block item is placed with the game's shapes through its pool: walls in BuildingDefaultMaterials, roofs in BuildingRoofMaterials, placeable terrain
// in TerrainMaterials. A client copies the pool of each item that names one into an array of 64 items, each frame (program player_ui), and a 65th
// item stops the game ("SmallDynamicArray is out of elements 64", then an access violation). So a pool lists 64 items at most, the game's own among them.
// The current builds have 61 walls, 14 roofs and 56 terrain items: room for 3, 50 and 8 new ones across all mods. Evidence: docs/re/building.md 1.2.
inline constexpr uint32_t kPoolCapacity = 64;
inline const char* const kWallPool = "BuildingDefaultMaterials";
inline const char* const kRoofPool = "BuildingRoofMaterials";

// The pool a material's item goes in; "" when it has no item, so it takes no room in any.
std::string pool_of(const Material& m);
// Actual vanilla selector ownership, also used by late-definition admission.
std::string pool_of(const Material& m,const std::set<Guid>& grouped);
// Every pool's name and how many items it lists. false + *why: the pools don't read as their layout says.
bool pool_counts(const Bytes& pools, const Layouts& L, std::map<std::string, uint32_t>* out, std::string* why);
// "the game's build menu lists at most 64 wall materials and has 61 of its own: 3 new ones fit across all mods"
std::string pool_room_text(const std::string& pool, uint32_t game_count);
// Live materials with an item take room in their pool in sorted GUID order, the order ids go in, so every game with the same mods agrees. One past
// its pool's room leaves *live and is refused by name in *refused. When a world remembers it (`remembered`), it also goes in *held, not live and
// without its item: kept like an absent mod's material, so that world's cells of it stay.
void fit_pools(std::vector<Material>* live, const std::map<std::string, uint32_t>& game_counts, const std::set<Guid>& remembered, std::vector<Material>* held,
               std::vector<std::string>* refused);
// Custom-pool admission supplies even members of refused groups: those stay usable for scripted Build.
void fit_pools(std::vector<Material>* live, const std::map<std::string, uint32_t>& game_counts, const std::set<Guid>& remembered,
               std::vector<Material>* held, std::vector<std::string>* refused, const std::set<Guid>& grouped);

// ---- reading the game's resources ------------------------------------------------------------------------------
struct ArrayView {
    const uint8_t* base = nullptr;
    uint32_t count = 0;
};
// A BlobArray at `field`: {int32 offset from the field, uint32 count}. false: it doesn't fit the resource.
bool array_at(const Bytes& res, uint32_t field, uint32_t stride, ArrayView* out);

struct RegistryInfo {
    std::map<int, uint32_t> building_at;  // cell id -> byte offset of its config
    std::map<int, uint32_t> terrain_at;
    std::vector<int> free_after_game;     // filled by the caller from the GUID table
};
bool read_registry(const Bytes& res, const Layouts& L, RegistryInfo* out, std::string* why);

// Cell ids 128..255 with no GUID in the table.
std::vector<int> free_building_ids(const Bytes& world, const Layouts& L);
// Whether this world resource has a material table at all (most have zeros).
bool world_has_table(const Bytes& world, const Layouts& L);
// Configured building ids without a loot item: the game's deprecated slots.
std::vector<int> deprecated_ids(const Bytes& reg, const RegistryInfo& info, const Layouts& L);

// ---- writing ----------------------------------------------------------------------------------------------------
// Each returns the resource's new bytes. Parts that don't apply leave the bytes as they are, so "no change" compares
// equal to the game's. false + *why: the resource isn't what the layout says.
struct RegistryChange {
    std::string text;  // for the log
};
bool merge_registry(const Bytes& game, const Layouts& L, const std::vector<Tweak>& tweaks, const std::vector<Placed>& placed, Bytes* out,
                    std::vector<RegistryChange>* changes, std::string* why);

// The materials registries (schema/registry/materials.json, terrainMaterials.json; 0.2.0-dev.32 round 3, the Gate): their
// restart fields are written into the terraforming registry's bytes by kiln.content's boot back-end before this merge reads
// those bytes (kiln-content.dll registers for resources-ready first). A registry edit is a layer above the older writers
// (docs/kiln/adding-a-registry.md 1), so a MaterialTweakBlock leaves out each strength field the registry wrote for that
// material, and says so; the rest of the tweak applies. The registries' fields and a strength's: hardness, health, breaks
// (the same names), blocksPerLoot (a strength's itemsPerBlocks), loot (its drops).
// G11b, decision 5: the relative op of a mod built for the Gate (a registry row of generation 1), as registry.json writes it.
struct StackOp {
    std::optional<double> mul, add, min, max;
    bool raise_only = false, lower_only = false;
};
struct RegistryWrite {
    std::string registry, id, field, mod;  // "materials", "game:woodrough", "hardness", the mod whose edit decided it
    // decision 5: when every registry row of the field is a Gate mod's relative op (no older mod's registry edit, no absolute value,
    // no "base": "game"), they stack on the value beneath, a tweak's of that field included: their ops in chain order. Empty:
    // the registry's value stands (computed on the game's value), and the tweak leaves the field out.
    std::vector<StackOp> stacks;
};
inline const char* const kMaterialRegistries[] = {"materials", "terrainMaterials"};
// From the body of state/registry.json (kiln.registry report_json): every field of the two materials registries whose writers
// include a registry edit (kind "registry"; a replayed package's stand-in, "standIn", is none: it lies below Kiln's older
// paths, a tweak included), with the mod that decided it (its "winner"). A body that does not read: none, *why;
// a report that left field rows out (its "truncated"): the rows it has, and *why says what may be missing.
std::vector<RegistryWrite> registry_material_writes(const std::string& report, std::string* why);
// Leaves out of `tweaks` every strength field a registry edit wrote for that tweak's material (cell_of: a write's Kiln id ->
// its cell, -1 when it names no game material; a write of the wrong registry for the cell, terrain against building, names no
// such material either). A tweak with no strength field left stays: its surface is no registry field. Decision 5 (G11b): where
// the field's registry rows are only a Gate mod's relative ops (RegistryWrite::stacks), they apply over the tweak's value instead
// (health, blocksPerLoot; a result outside the field's range leaves the field out as before). One line per field goes in *notes.
// Returns how many fields the registry decided.
size_t yield_to_registry(std::vector<Tweak>* tweaks, const std::vector<RegistryWrite>& written,
                         const std::function<int(const RegistryWrite&)>& cell_of, std::vector<std::string>* notes);
// A game material's Kiln id in the materials registries (their id rule, regmap/common/materials.json and terrainMaterials.json):
// game:building_<cell - 128 as 8 hex digits> for a building cell (128..255), game:terrain_<cell as 8 hex digits> for a terrain
// one (1..127); and back (-1: not such an id).
std::string material_kiln_id(int cell);
int material_cell(const std::string& registry, const std::string& id);
bool merge_world(const Bytes& game, const Layouts& L, const std::vector<Placed>& placed, Bytes* out, std::string* why);
// Live block items after their pool's own. A pool that would list more than kPoolCapacity items is false + *why, never served.
bool merge_pools(const Bytes& game, const Layouts& L, const std::vector<Placed>& placed, Bytes* out, std::string* why);
// Resolved boot rows. Admission resolves references/roof/dependencies before constructing these.
struct MaterialPool {
    Guid guid;
    std::string name;  // canonical mod:key, never the localized display name
    bool roof = false;
    std::vector<uint32_t> items;  // declared UI order, 1..64 distinct nonzero item ids
    bool tool = false;           // immutable policy subset of vanilla terrain items; NEVER a game-visible pool row
    std::vector<uint32_t> terrain_materials, voxels_per_item; // tool entries in the same order
};
std::string handshake_hash(const std::vector<Placed>& placed, const std::vector<CraftingProp>& props,
                           const std::vector<MaterialPool>& pools, const std::vector<Shape>& shapes);

struct PoolResolution {
    bool arguments_invalid = false;  // the author's own mistake (a duplicate, a roof disagreement): a bad argument
    std::string argument_reason;     // the first such, naming the entries
    std::vector<MaterialPool> pools;
    std::set<Guid> grouped;
    std::vector<std::string> errors;
};
// What a pool entry's "gameMaterial" names: a game building material (the material_name of the item that places it)
// -> that block item, with the material's roof flag from its registry config.
// Read the original TerrainMaterials membership. The ID must match the qualified vanilla pool GUID used by tool items.
// Tool policies never append a second row: the selector enumerates every row's magic stock even with vanilla held.
bool terrain_pool_items(const Bytes& pools, const Layouts& L, std::set<uint32_t>* items, std::string* why);
std::map<std::string, PoolGameMaterial> pool_game_materials(const std::vector<GameBlockItem>& items, const Bytes& registry,
                                                              const RegistryInfo& info, const Layouts& L, bool include_tools = false,
                                                              const std::set<uint32_t>& vanilla_terrain = {});
PoolResolution resolve_pools(const std::vector<PoolDefinition>& definitions, const std::vector<Material>& materials,
                             const std::map<std::string, PoolGameMaterial>& game);
void bind_shape_pools(std::vector<Shape>* shapes, const std::vector<PoolDefinition>& definitions,
                      const std::vector<MaterialPool>& pools, std::vector<std::string>* errors);
// The custom-pool writer's checks of the game's own pool table, run before any material is fitted: "" when the
// accepted pools can be written into these bytes, else why not. The writer runs the same checks.
std::string check_custom_pools(const Bytes& game, const Layouts& L, const std::vector<MaterialPool>& groups);
// A game build whose pool table fails those checks refuses its pools by name and groups nothing. Materials return to
// ordinary selector fitting; shapes bound to a refused pool are refused too.
void admit_custom_pools(const Bytes& game, const Layouts& L, PoolResolution* r);
void refuse_custom_pools(PoolResolution* r, const std::string& reason);
// Allocation can refuse a member after reference resolution. Remove those pools and restore grouping to the surviving
// pools only; true means selector fitting and allocation must be repeated before publishing any resource.
bool retain_allocated_pools(PoolResolution* r, const std::vector<Material>& materials, const std::vector<Placed>& placed,
                            const std::map<std::string, PoolGameMaterial>& game);
// Budgets from what the game's own bytes held before Kiln's merge (no vanilla constants). capacity 0: unknown.
struct BudgetCounts { uint32_t capacity = 0, game = 0, kiln = 0, reserved = 0; bool ready = false; };
BudgetCounts material_budget_counts(uint32_t category, uint32_t game_used, uint64_t live, uint64_t retained);
BudgetCounts pool_budget_counts(const std::string& pool, uint32_t original, uint32_t served);
// The automatic prune: a stored file (a kept block or a pool envelope) of a mod loaded this session goes when that
// mod did not define its block again; a mod that is not loaded keeps every file (the profile's business).
bool stored_file_goes(const std::string& stem, const std::string& block, bool owner_loaded, const std::set<std::string>& defined);
// The note for a stored file whose mod is not loaded: kept, not unsafe.
std::string kept_file_text(const std::string& path);
// Transactional custom-row writer: failure leaves *out unchanged. Grouped mod materials are
// excluded from vanilla auto-append only while an accepted group contains them.
bool merge_pools(const Bytes& game, const Layouts& L, const std::vector<Placed>& placed,
                 const std::vector<MaterialPool>& groups, Bytes* out, std::string* why,
                 const std::set<Guid>& grouped = {});
bool merge_blueprints(const Bytes& game, const Layouts& L, const std::vector<Placed>& placed, uint32_t template_item, Bytes* out, std::string* why);
// The first item of the pool a block item joins: what a new block item's blueprint entry is copied from.
uint32_t first_pool_item(const Bytes& pools, const Layouts& L);

// The shapes' entries appended to a blueprint-items table, each with its own size and cells (isDataCompressed: one bit per cell). An item id the table
// already has is refused by name in *refused; the others go in.
bool merge_shapes(const Bytes& table, const Layouts& L, const std::vector<Shape>& shapes, Bytes* out, std::vector<std::string>* refused, std::string* why);
// What the client draws under the cursor: a keen::VoxelModelResource of the shape, one byte per cell. A byte of 3 or more is a building material
// id less 0x7d, the one drawn until the player picks one of the pool's: 0x12 (Rough Wood Block, 143) in every wall-pool shape of the game, 0x08
// (Tared Shingles, 133) in every roof-pool one; 0..2 draw nothing (the game's 1 marks the space under a slope or a stair). The client's model
// builder (client 0x1df330) puts the picked material in each drawn cell.
struct ModelLayout {
    uint32_t size = 0, size_field = 0, data = 0, terrain = 0;
};
Bytes voxel_model(const Shape& s, const ModelLayout& M);
inline constexpr uint8_t kFullCell = 0x12, kRoofCell = 0x08;
inline constexpr uint32_t kMaxShapeCells = 32;

// ---- scaled game shapes (ScaledShapeBlock, K11, since 0.2.0-dev.32.16) -------------------------------------------------------------
// Kiln's own bounds, not the game's: a factor of 2..4, each side at most kMaxShapeCells, and a ghost of at most kMaxPreviewCells cells
// (a preview model is one byte per cell of its box). A game client draws a ghost of more cells than its own preview holds only with
// worldtables.shape_preview_large (preview.h); the game's own capacity is read from its code, never written here.
inline constexpr uint32_t kMinShapeScale = 2, kMaxShapeScale = 4, kMaxPreviewCells = 4096;
// One entry of the game's blueprint-items table: the item, its size in cells and its cells (compressed: one bit per cell; otherwise one
// fill byte per cell, the terrain shapes).
struct ShapeEntry {
    uint32_t item_id = 0, x = 0, y = 0, z = 0;
    bool compressed = true;
    Bytes data;
};
// Every entry of the table whose item is not in `skip` (the block items, which are in the table too). false + *why: it doesn't read.
bool read_shape_entries(const Bytes& table, const Layouts& L, const std::set<uint32_t>& skip, std::vector<ShapeEntry>* out, std::string* why);
// Each cell becomes k x k x k cells: cell (x, y, z) of the result is cell (x / k, y / k, z / k) of the shape, in the table's order (x
// fastest, then y, then z). false: the data is not one bit (compressed) or one byte per cell of its size, or k is 0.
bool scale_cells(uint32_t x, uint32_t y, uint32_t z, bool compressed, const Bytes& data, uint32_t k, Bytes* out);
// A preview model (keen::VoxelModelResource) at k times its size: the game's header with its size times k, each cell's byte k^3 times
// as scale_cells places them. false + *why: the model doesn't read as its layout says.
bool scale_model(const Bytes& model, const ModelLayout& M, uint32_t k, Bytes* out, std::string* why);
// A game item's debug name as Kiln ids hold it (DisplayNames.StableName): lower case, and any other character than a-z 0-9 _ . - as _.
std::string stable_item_name(const std::string& debug_name);
// A game item's Kiln id (ItemRegistryNames): game:<its stable name>, and ~<its GUID's first 8 hex digits> after it when more than one
// item of the game has that name (`shared`).
std::string game_item_id(const std::string& debug_name, const Guid& item, bool shared);
// What follows "game:" in a Kiln id a mod writes, in the stable form: "game:Blueprint_Voxel_Block_Wall_Straight_4m" ->
// "blueprint_voxel_block_wall_straight_4m". "" when the id is no game id.
std::string game_item_key(const std::string& id);
// A shape of the game's table as mods see it: its item's Kiln id and debug name, its GUID, the GUID of its preview model (zero: none)
// and its entry.
struct GameShape {
    std::string id, debug_name;
    Guid item, model;
    ShapeEntry entry;
};
// The game shape a Kiln id names, or nullptr and *why: no game shape has that id, or (written without its ~ suffix) more than one does.
const GameShape* find_game_shape(const std::vector<GameShape>& shapes, const std::string& id, std::string* why);
// What a placement of a shape fills in the open, as the game counts it (docs/re/building.md 1.2): one per cell of a building shape,
// and for a terrain shape its fill bytes over 255, rounded.
uint64_t filled_cells(bool compressed, const Bytes& data);
// Why a game shape of this size can't be made `k` times bigger ("" when it can): the factor, a side past kMaxShapeCells, a ghost past
// kMaxPreviewCells.
std::string scale_refusal(uint32_t x, uint32_t y, uint32_t z, uint32_t k);
// A scaled shape resolved against its game shape: size, cells (fill bytes for a terrain shape), and the preview scaled from the game's
// model when there is one. "" when it is made, else the reason (the shape is then not made).
std::string resolve_scaled(Shape* s, const ShapeEntry& base, const std::string& base_name, const Bytes* base_model, const ModelLayout* M);

// ---- crafting props -----------------------------------------------------------------------------------------------
// keen::WorkshopRegistryResource.craftingProps: BlobArray<keen::CraftingPropResource> {guid, id (FNV-1a of the GUID), index (the bit in the 64-bit CraftingPropMask), name (a loca
// tag), item, itemRef}. The game uses 51 of the 64 places. Offsets come from the game's reflection (reflect.cpp), so a game update that moves a field turns the feature off with a line.
struct CraftingPropLayout {
    bool ok = false;
    uint32_t array = 0, stride = 0, guid = 0, id = 0, index = 0, name = 0, item = 0, item_ref = 0;
};
inline constexpr uint32_t kCraftingPropPlaces = 64;
// kiln.content's tag of an item's name (a clone's name slot): what a prop's "name" shows in a recipe's tooltip, the name of the item that places it.
uint32_t name_tag_of_item(const Guid& item);
// Reads the "craftingProps" blocks of a document (code's define) and the "provides" of its prop blocks (data files).
void read_crafting_props(const ojson& doc, ModFile* out);
// The places the game's own table uses (bit i = place i) and the ids it has. false + *why: the table doesn't read as its layout says.
bool read_crafting_prop_table(const Bytes& res, const CraftingPropLayout& C, uint64_t* used, std::set<uint32_t>* ids, std::string* why);
// Gives each live prop a free place, in the order of the GUIDs, so every game with the same mods agrees. A prop over the room goes in *refused by name and is left out of *props.
void allocate_crafting_props(std::vector<CraftingProp>* props, uint64_t used, std::vector<std::string>* refused);
// The game's table with the props appended (each by its place); the rest of the resource is the game's. Nothing to add: the same bytes.
bool merge_crafting_props(const Bytes& game, const CraftingPropLayout& C, const std::vector<CraftingProp>& props, Bytes* out, std::string* why);
// The handshake hash with the props in it: the same as handshake_hash(placed) when there are none.
std::string handshake_hash(const std::vector<Placed>& placed, const std::vector<CraftingProp>& props);

// The stable name of a game material, the one mods write: from the debug name of the item that places it.
// "Block_T1_Wood_Rough_CRAFTING" -> "WoodRough", "Block_Roof_T1_PlantFibre" -> "RoofPlantFibre",
// "Build_TerrainMaterial_T1_Stone" -> "TerrainStone". Any id also answers to "Cell<id>".
std::string material_name(const std::string& item_debug_name);
// A stored definition the pending store refused (kiln_pending_io's diagnostic): the line a player reads.
std::string stored_refusal_text(const std::string& path, const std::string& why);
// The merge's error list as it logs it: what was already logged when it happened (the store's refusals) is not
// repeated, so a refused file is named once.
std::vector<std::string> merge_error_lines(const std::vector<std::string>& errors, const std::set<std::string>& logged);

}  // namespace kwt
