// SPDX-License-Identifier: MIT
// kiln.content registry views: the service behind kiln.registry.view (native/core/abi/services/kiln_registry_view.h).
//
// One catalog per process (the game's types do not change while it runs), built at the first call after the stage (resources
// are resident from then on): every registry of the schema as a stable view, every struct type that has resources as an
// advanced one (views.h). Entries of an advanced view are listed from kiln.assets when first needed and again when the type's
// resources change (a mod's new resources); reads decode the resident bytes through the game's reflection under kiln.content's store
// lock (rbytes::member), so a read never sees a half-written slot. Stable views read through the registry (kiln.registry's
// resolved view), so what they give is what the registry gives, mapped and proven per build.
// Every refusal names the view, the entry and the field in Kiln words; kiln.log gets each distinct one once (at most 256).
// The game is reached only through the Env: the service and its host test have no game memory and no service table.
#pragma once
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "../../../core/abi/kiln_api.h"
#include "services/kiln_assets.h"
#include "services/kiln_registry_view.h"
#include "views.h"

namespace kc::registry::views {

struct ServiceEnv {
    // The game's resources are resident (the registry stage ran); false + *why while they are not.
    std::function<bool(std::string* why)> ready;
    // Every struct type of the game's reflection that has at least one resource: qualified name and hash.
    std::function<std::vector<std::pair<std::string, uint32_t>>(std::string* why)> resource_types;
    // One type, depth-limited (rbytes describe); nullopt: not a struct type of this build.
    std::function<std::optional<TypeDesc>(const std::string& type)> describe;
    // The resources of a type, in the archive's order (parts other than 0 left out).
    std::function<bool(uint32_t type_hash, std::vector<KilnAssetKey>* out)> list;
    // INT3: a cheap count of a type's resources (no copy) and the generation of what a listing names (the registry's): a view's
    // listing is taken again only when either moves. Unset: listed at every call, compared with the last listing (the world
    // index made ~110k reads over 12,269 templates, each listing every key)
    std::function<size_t(uint32_t type_hash)> count;
    std::function<uint64_t()> generation;
    // review of J1d (G3b): the highest part number + 1 of a type's resources (1: each resource is one part; a world scene's chunks
    // are parts), for the build's catalog file (views_check.py); unset: not named there
    std::function<uint32_t(uint32_t type_hash)> parts;
    // One member of a resource (path "" = the whole resource) as rbytes::member_typed gives it (each variant with its "$type");
    // false + *why.
    std::function<bool(const KilnAssetKey& key, const std::string& type, const std::string& path, json* out, std::string* why)> member;
    // dev.32 J1d: the same, a struct the path names given as the object of its members with its "$type" (a variant's kind, a list's
    // element), never the one scalar it may hold (rbytes::member_typed object). Unset: member.
    std::function<bool(const KilnAssetKey& key, const std::string& type, const std::string& path, json* out, std::string* why)> member_object;
    // The regmap of the running build (the registries' rows: coveredBy) and the alias table (regmap/views.json; missing: none).
    std::function<bool(map::RegMap* out)> regmap;
    std::function<bool(Aliases* out, std::vector<std::string>* errs)> aliases;
    std::optional<Schema> schema;  // unset: the generated one
    // Stable views: the registry's resolved view (kiln.registry read/select) and a field's mapping on this build.
    std::function<KilnResult(const std::string& registry, const std::string& id, const std::string& field, std::string* out)> registry_read;
    std::function<KilnResult(const std::string& registry, const std::string& selector, std::string* out)> registry_select;
    std::function<bool(const std::string& qualified, std::string* state, std::string* reason)> registry_mapping;
    std::function<void(int level, const std::string& line)> log;  // 0 info, 1 warn
    // Called once, at the first call after the stage: the registry prepares a deferred base on its worker now, so a stable view's
    // first read finds it ready (stage::Runner::warm; dev.32 J1b). Unset: nothing.
    std::function<void()> warm;
    // Called once, when the catalog is built: views_json of the catalog (Kiln names, type hashes, collisions; no entry counts).
    // kiln.content writes it per game build to its data folder for the maintainer's check (tools/registrygen/views_check.py;
    // dev.32 J1b), again when a Kiln update changes it (write_catalog_file). Unset: nothing.
    std::function<void(const json& catalog)> exported;
};

class Service {
   public:
    explicit Service(ServiceEnv env);
    // kiln.registry.view's members. On a refusal (KILN_ERR_UNAVAILABLE, KILN_ERR_NOT_FOUND, KILN_ERR_INVALID_ARGUMENT) *out is
    // the reason in Kiln words; on KILN_OK it is the JSON the header describes. Any thread: the service lock is held only to
    // build the catalog (once) and to take or publish an entry listing, never while the game's bytes are read, so a long
    // listing of one view (thousands of entries: seconds) holds back no other call.
    KilnResult views(std::string* out);
    KilnResult fields(const std::string& view, std::string* out);
    KilnResult read(const std::string& view, const std::string& id, const std::string& field, std::string* out);
    KilnResult select(const std::string& view, const std::string& selector, std::string* out);
    KilnResult entry(const std::string& view, const std::string& id, std::string* out);
    // dev.32 J1d: the fields of one kind of a variant field ("components[lifeTime]"), derived when first asked and kept.
    KilnResult kind_fields(const std::string& view, const std::string& kind, std::string* out);
    // review of J1d: builds the catalog now, on the calling thread (Kiln's worker at the end of a start with a view reader:
    // warm_catalog), so a first call from the tick finds it built; a call meanwhile waits for it (prepare holds the service lock),
    // and nothing is built twice. Not ready yet (before the stage): nothing, the first call builds it.
    void warm();

   private:
    // One listing of an advanced view's entries, never changed once published: a call keeps the one it started on (a later
    // listing replaces it in entries_, never in place).
    struct Entries {
        std::vector<KilnAssetKey> keys;  // the type's resources they were made from
        uint64_t generation = 0;         // ServiceEnv::generation when they were listed (INT3)
        std::vector<std::string> ids, names;
        std::vector<std::string> guids;  // each entry's resource GUID (the game's text): a "guid:" selector (review of J1d)
        std::map<std::string, size_t> by_id, by_guid;
    };
    using Listing = std::shared_ptr<const Entries>;
    // The other views' listings one call has taken (an id field resolves each view's GUIDs from one listing per call).
    using Taken = std::map<std::string, Listing>;
    KilnResult prepare(std::string* why);  // the catalog (under mu_); KILN_OK: catalog_ is built and never changes again
    Listing entries(const View& v, std::string* why);  // the current listing (listed again when the type's resources changed)
    KilnResult read_one(const View& v, const Listing& es, size_t i, const std::string& field, Taken* taken, json* out, std::string* why);
    KilnResult find_entry(const View& v, const std::string& id, Listing* es, size_t* i, std::string* why);
    KilnResult read_stable(const View& v, const std::string& id, const std::string& field, std::string* out);
    void note(const std::string& line);
    std::string no_view(const std::string& view) const;  // the refusal of a name no view has
    // dev.32 J1d: a kind's catalog (derived once, kept for the process: the game's types do not change while it runs)
    std::shared_ptr<const KindView> kind_view(const View& v, const ViewField& variant, const Kind& k, std::string* why);
    // The field a generic Kiln path with a kind selector names: a kind catalog's field, or (*whole) the variant field and the
    // kind when the path ends at the selector, or (*element) a list's element ("...dataStorage[]").
    struct Found {
        const ViewField* field = nullptr;
        std::shared_ptr<const KindView> kv;  // the catalog the field is in (a whole kind: that kind's)
        const Kind* whole = nullptr;
        bool element = false;
    };
    KilnResult find_field(const View& v, const std::string& generic, Found* out, std::string* why);
    KilnResult read_kind(const View& v, const Listing& es, size_t i, const std::string& field, const std::string& generic, Taken* taken,
                         json* out, std::string* why);
    RefFn refs_of(Taken* taken);

    ServiceEnv env_;
    std::recursive_mutex mu_;
    bool built_ = false;
    bool warmed_ = false;  // env_.warm was called
    std::string unbuilt_;  // why the catalog has no advanced views (no type list on this build), "" when it has
    Catalog catalog_;
    Aliases aliases_;
    Schema schema_;          // dev.32 J1d: kept for the kinds' catalogs (which fields an edit can take)
    map::RegMap rm_;         // ... and the rows that cover them
    bool have_rm_ = false;
    std::map<std::string, std::shared_ptr<const KindView>> kinds_;  // "<view>|<kind prefix>"
    std::map<std::string, Listing> entries_;
    std::map<std::string, std::shared_ptr<std::mutex>> listing_;  // one listing of a view at a time
    std::set<std::string> noted_;
};

// The catalog file of a game build (<data>/content/registry/views-<side>-<exe sha256>.json, views_check.py's input; the
// exported env member's production half, view_table.cpp): written when it does not hold text yet (a first start of the build, a
// Kiln update that changes the catalog, a file left cut), through a temporary file renamed over it. true: the file holds text.
bool write_catalog_file(const std::filesystem::path& file, const std::string& text);

// The C table (kiln_registry_view.h) over a service: argument checks, the copies out (a refusal's reason too). Binds the one
// service the table serves (once, before it is registered; a later call replaces it).
const KilnRegistryViewApi* view_table(Service* service);

// Registers kiln.registry.view over the game (view_table.cpp; kiln-content.dll only). stage_service.cpp's bind_service calls it.
void bind_view_service();
// review of J1d: builds the bound service's catalog now, on the calling thread (stage_service.cpp posts it to Kiln's base worker
// through the stage's Env::warm_views at the end of a start with a view reader). Nothing before bind_view_service.
void warm_catalog();

// The game's reflection as views.h's plain types (view_types.cpp, over gamedata's type graph); nullopt: not a struct type.
std::optional<TypeDesc> describe_type(const std::string& qualified);

}  // namespace kc::registry::views
