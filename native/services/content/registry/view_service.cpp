// SPDX-License-Identifier: MIT
// kiln.content registry views: the service behind kiln.registry.view (view_service.h).
#include "view_service.h"
#include "declared.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <set>

#include "live_table.h"
#include "schema_ir.h"

namespace kc::registry::views {

namespace {

// The game's text of a GUID (kc::guid_text, game.cpp: the first three groups are numbers stored little-endian), as the game's
// members, the registries, the build record and .NET's Guid.ToString() write it (review of J1d: the key's bytes in order gave
// another text, so a reference by GUID never found its entry, and unnamed ids and clash suffixes were not the registries')
std::string guid_of(const uint8_t g[16]) {
    const auto le = [&](int at, int n) {
        uint32_t v = 0;
        for (int i = n - 1; i >= 0; --i) v = (v << 8) | g[at + i];
        return v;
    };
    char b[40];
    std::snprintf(b, sizeof b, "%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x", static_cast<unsigned>(le(0, 4)), static_cast<unsigned>(le(4, 2)),
                  static_cast<unsigned>(le(6, 2)), g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
    return b;
}

constexpr size_t kMaxNotes = 256;

std::string lower_ascii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
// 8-4-4-4-12 lower-case hex digits
bool guid_text_ok(const std::string& g) {
    if (g.size() != 36) return false;
    for (size_t i = 0; i < g.size(); ++i) {
        const bool dash = i == 8 || i == 13 || i == 18 || i == 23;
        if (dash ? g[i] != '-' : !std::isxdigit(static_cast<unsigned char>(g[i]))) return false;
    }
    return true;
}

}  // namespace

Service::Service(ServiceEnv env) : env_(std::move(env)) {}

void Service::note(const std::string& line) {
    std::lock_guard lock(mu_);
    if (!env_.log || noted_.size() >= kMaxNotes || !noted_.insert(line).second) return;
    env_.log(0, "registry view: " + line + (noted_.size() == kMaxNotes ? " (the last view refusal kiln.log names this start)" : ""));
}

KilnResult Service::prepare(std::string* why) {
    std::lock_guard lock(mu_);
    if (env_.ready && !env_.ready(why)) return KILN_ERR_UNAVAILABLE;
    if (!warmed_) {
        warmed_ = true;
        if (env_.warm) env_.warm();  // posts only: the preparation runs on the registry's worker
    }
    if (built_) return KILN_OK;
    schema_ = env_.schema ? *env_.schema : generated_schema();
    declared::host().merge_into(&schema_);  // G13: the declared registries are stable views too (their reads go to the Host)
    const Schema& schema = schema_;
    map::RegMap& rm = rm_;
    have_rm_ = env_.regmap && env_.regmap(&rm);
    const bool have_rm = have_rm_;
    std::vector<std::string> errs;
    if (env_.aliases && !env_.aliases(&aliases_, &errs)) aliases_ = {};
    for (const std::string& e : errs) note(e + " (the alias table is not used)");
    std::vector<TypeDesc> types;
    std::string no_types;
    if (env_.resource_types && env_.describe) {
        for (const auto& [name, hash] : env_.resource_types(&no_types))
            if (auto d = env_.describe(name)) {
                d->name = name, d->hash = hash;
                types.push_back(std::move(*d));
            }
    } else {
        no_types = "the game's type list is not available here";
    }
    if (types.empty() && !no_types.empty()) unbuilt_ = no_types;
    catalog_ = catalog(schema, types, aliases_, have_rm ? &rm : nullptr);
    for (const std::string& n : catalog_.notes) note(n);
    for (const auto& [name, why] : catalog_.refused) note(why + " (a maintainer pins it in the alias table, regmap/views.json)");
    if (env_.exported) {
        // review of J1d (G3b): the catalog file says how many parts the resources of a view have (views_check.py: a change moves what
        // the "<id>.p<k>" ids name)
        if (env_.parts)
            for (View& v : catalog_.views)
                if (!v.stable) v.parts = env_.parts(v.type_hash);
        env_.exported(views_json(catalog_, {}, true));
    }
    built_ = true;  // catalog_, aliases_ and unbuilt_ never change from here on: read without the lock
    return KILN_OK;
}

namespace {
bool same_keys(const std::vector<KilnAssetKey>& a, const std::vector<KilnAssetKey>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::memcmp(a[i].guid, b[i].guid, 16) != 0 || a[i].type != b[i].type || a[i].part != b[i].part) return false;
    return true;
}
}  // namespace

Service::Listing Service::entries(const View& v, std::string* why) {
    // INT3: the listing of this generation, while the type's count is the same, without listing every key again
    const uint64_t gen = env_.generation ? env_.generation() : 0;
    if (env_.generation && env_.count) {
        const size_t n = env_.count(v.type_hash);
        std::lock_guard lock(mu_);
        const auto it = entries_.find(v.name);
        if (it != entries_.end() && it->second->generation == gen && it->second->keys.size() == n) return it->second;
    }
    std::vector<KilnAssetKey> keys;
    if (!env_.list || !env_.list(v.type_hash, &keys)) return *why = v.name + ": its entries cannot be listed on this game build", nullptr;
    std::shared_ptr<std::mutex> one;
    {
        std::lock_guard lock(mu_);
        const auto it = entries_.find(v.name);
        if (it != entries_.end() && it->second->generation == gen && same_keys(it->second->keys, keys)) return it->second;
        auto& m = listing_[v.name];
        if (!m) m = std::make_shared<std::mutex>();
        one = m;
    }
    // one listing of this view at a time (another thread asking for it waits for that one); the service lock is not held, so
    // every other view, the registries and the catalog answer meanwhile
    std::lock_guard listing(*one);
    {
        std::lock_guard lock(mu_);
        const auto it = entries_.find(v.name);
        if (it != entries_.end() && it->second->generation == gen && same_keys(it->second->keys, keys)) return it->second;
    }
    auto es = std::make_shared<Entries>();
    es->keys = std::move(keys);
    es->generation = gen;
    // review of J1d (G3b): a resource in several parts (a world scene's chunks) is one entry per part (views.h part_ids). Its name
    // is read from the key that names it (part 0, or its first part when the listing has no part 0 of it) and given to that
    // entry alone: a name selects the resource's part 0, and a reference by GUID names that entry.
    std::set<std::string> whole;  // GUIDs listed with their part 0
    for (const KilnAssetKey& k : es->keys)
        if (k.part == 0) whole.insert(guid_of(k.guid));
    std::vector<map::GameEntry> game;
    std::vector<uint32_t> parts;
    std::vector<bool> names_it;
    game.reserve(es->keys.size());
    std::set<std::string> named;
    for (const KilnAssetKey& k : es->keys) {
        map::GameEntry e;
        e.guid = guid_of(k.guid);
        const bool it = (k.part == 0 || !whole.count(e.guid)) && named.insert(e.guid).second;
        if (it && !v.name_member.empty()) {
            json n;
            std::string ignored;
            if (env_.member && env_.member(k, v.type, v.name_member, &n, &ignored) && n.is_string()) e.name = n.get<std::string>();
        }
        es->names.push_back(e.name);
        es->guids.push_back(e.guid);
        parts.push_back(k.part);
        names_it.push_back(it);
        game.push_back(std::move(e));
    }
    std::vector<std::string> notes;
    es->ids = part_ids(v, aliases_, game, parts, &notes, have_rm_ ? &rm_ : nullptr);  // the record's pins, as the registries' (one table)
    for (const std::string& n : notes) note(n);
    for (size_t i = 0; i < es->ids.size(); ++i) {
        es->by_id[es->ids[i]] = i;
        if (names_it[i]) es->by_guid[game[i].guid] = i;
    }
    Listing done = std::move(es);
    std::lock_guard lock(mu_);
    entries_[v.name] = done;  // a call still holding the previous listing keeps it whole
    return done;
}

KilnResult Service::find_entry(const View& v, const std::string& id, Listing* es, size_t* i, std::string* why) {
    *es = entries(v, why);
    if (!*es) return KILN_ERR_UNAVAILABLE;
    const auto it = (*es)->by_id.find(id);
    if (it == (*es)->by_id.end()) return *why = v.name + " has no entry " + id + " on this game build", KILN_ERR_NOT_FOUND;
    *i = it->second;
    return KILN_OK;
}

RefFn Service::refs_of(Taken* taken) {
    // an id's entry, from one listing of its view per call (this call's own view: the listing it started on)
    return [this, taken](const std::string& view, const std::string& guid) -> std::optional<std::string> {
        Listing te;
        if (const auto it = taken->find(view); it != taken->end()) {
            te = it->second;
        } else if (const View* t = catalog_.find(view)) {
            std::string ignored;
            te = entries(*t, &ignored);
            (*taken)[view] = te;
        }
        if (!te) return std::nullopt;
        const auto it = te->by_guid.find(guid);
        return it == te->by_guid.end() ? std::nullopt : std::optional<std::string>(te->ids[it->second]);
    };
}

std::shared_ptr<const KindView> Service::kind_view(const View& v, const ViewField& variant, const Kind& k, std::string* why) {
    const std::string key = v.name + "|" + variant.path + "[" + k.name + "]";
    std::lock_guard lock(mu_);
    if (const auto it = kinds_.find(key); it != kinds_.end()) return it->second;
    std::optional<TypeDesc> t = env_.describe ? env_.describe(k.type) : std::nullopt;
    if (!t) return *why = v.name + "." + variant.path + "[" + k.name + "]: its fields cannot be listed on this game build", nullptr;
    auto kv = std::make_shared<KindView>(derive_kind(v, variant, k, *t, aliases_, have_rm_ ? &rm_ : nullptr));
    // an id field names the view of its referenced type, as the catalog's own fields do (review of J1d: a kind's named none, so a
    // component's reference read as the GUID text)
    for (ViewField& f : kv->fields)
        if (!f.ref_type.empty()) {
            const auto it = catalog_.by_type.find(f.ref_type);
            f.ref = it == catalog_.by_type.end() ? "" : it->second;
        }
    mark_writable(&kv->fields, schema_);
    kinds_[key] = kv;
    return kv;
}

KilnResult Service::find_field(const View& v, const std::string& generic, Found* out, std::string* why) {
    *out = Found{};
    std::string var, kind, rest;
    if (!last_kind(generic, &var, &kind, &rest)) {
        if (const ViewField* f = v.field(generic)) return out->field = f, KILN_OK;
        if (generic.size() > 2 && generic.compare(generic.size() - 2, 2, "[]") == 0) {
            const ViewField* f = v.field(generic.substr(0, generic.size() - 2));
            if (f && f->kind == FieldKind::List && f->element != FieldKind::Struct) return out->field = f, out->element = true, KILN_OK;
        }
        return *why = v.name + " has no field " + generic + " on this game build", KILN_ERR_NOT_FOUND;
    }
    Found parent;
    if (const KilnResult rc = find_field(v, var, &parent, why); rc != KILN_OK) return rc;
    if (!parent.field || parent.whole || parent.element || !parent.field->variant())
        return *why = v.name + "." + var + " holds no kinds of value: " + v.name + " has no field " + generic + " on this game build", KILN_ERR_NOT_FOUND;
    const Kind* k = parent.field->kind_named(kind);
    if (!k) {
        if (const auto r = parent.field->kinds_refused.find(kind); r != parent.field->kinds_refused.end()) return *why = r->second, KILN_ERR_NOT_FOUND;
        return *why = v.name + "." + var + " has no kind " + kind + " on this game build", KILN_ERR_NOT_FOUND;
    }
    auto kv = kind_view(v, *parent.field, *k, why);
    if (!kv) return KILN_ERR_UNAVAILABLE;
    if (rest.empty()) return out->field = parent.field, out->whole = k, out->kv = std::move(kv), KILN_OK;
    const std::string full = kv->prefix + "." + rest;
    if (const ViewField* f = kv->field_at(full)) return out->field = f, out->kv = std::move(kv), KILN_OK;
    if (full.size() > 2 && full.compare(full.size() - 2, 2, "[]") == 0) {
        const ViewField* f = kv->field_at(full.substr(0, full.size() - 2));
        if (f && f->kind == FieldKind::List && f->element != FieldKind::Struct) return out->field = f, out->element = true, out->kv = std::move(kv), KILN_OK;
    }
    return *why = v.name + " has no field " + generic + " on this game build", KILN_ERR_NOT_FOUND;
}

// dev.32 J1d: a path through a kind ("components[lifeTime].lifeTime", "components[lifeTime#1]", "a.shape[sphere].radius")
KilnResult Service::read_kind(const View& v, const Listing& es, size_t i, const std::string& field, const std::string& generic,
                              Taken* taken, json* out, std::string* why) {
    Found fd;
    if (const KilnResult rc = find_field(v, generic, &fd, why); rc != KILN_OK) return rc;
    ViewField one = *fd.field;
    if (fd.whole) {
        one.path = fd.field->path + "[" + fd.whole->name + "]";
        one.game = fd.field->game + (fd.field->kind == FieldKind::Variant ? "[=" : "[") + fd.whole->type + "]";
    } else if (fd.element) {
        one.path += "[]", one.game += "[]", one.kind = fd.field->element;
    } else if (one.removed || one.kind == FieldKind::Unread || (one.kind == FieldKind::List && one.element == FieldKind::Unread)) {
        return *why = v.name + "." + one.path + ": " + one.reason, KILN_ERR_UNAVAILABLE;
    }
    std::vector<TypeCheck> checks;
    std::string err;
    const auto gp = concrete_game_path(v.name, one, field, &checks, &err);
    if (!gp) return *why = err, KILN_ERR_INVALID_ARGUMENT;
    const std::string place = v.name + "[" + es->ids[i] + "]";
    const auto no_value = [&] { return *why = place + "." + generic + ": this entry has no value of it on this game build", KILN_ERR_UNAVAILABLE; };
    const auto& object = env_.member_object ? env_.member_object : env_.member;
    for (const TypeCheck& c : checks) {  // one member holding a kind: it must hold that kind
        json held;
        if (!object || !object(es->keys[i], v.type, c.path, &held, &err) || !held.is_object() || held.value("$type", std::string()) != c.type)
            return no_value();
    }
    json game;
    const auto& read = fd.whole || (fd.element && fd.field->element == FieldKind::Variant) ? object : env_.member;
    if (!read || !read(es->keys[i], v.type, *gp, &game, &err)) return no_value();
    const RefFn refs = refs_of(taken);
    const KindFn kinds = [this, &v](const ViewField& variant, const Kind& k, std::string* w) { return kind_view(v, variant, k, w).get(); };
    std::optional<json> val;
    if (fd.whole) val = kind_object(v, *fd.kv, game, refs, &err, kinds);
    else val = kind_value(v, *fd.kv, one, game, refs, &err, kinds);
    if (!val) {
        *why = err.compare(0, v.name.size() + 1, v.name + ".") == 0 ? place + err.substr(v.name.size()) : place + ": " + err;
        return KILN_ERR_UNAVAILABLE;
    }
    *out = std::move(*val);
    return KILN_OK;
}

KilnResult Service::read_one(const View& v, const Listing& es, size_t i, const std::string& field, Taken* taken, json* out, std::string* why) {
    if (const std::string generic = kind_generic(field); generic.find('[') != std::string::npos) {
        std::string var, kind, rest;
        if (last_kind(generic, &var, &kind, &rest)) return read_kind(v, es, i, field, generic, taken, out, why);
    }
    const ViewField* f = nullptr;
    const auto gp = game_path(v, field, &f, why);
    if (!gp) return f ? KILN_ERR_UNAVAILABLE : KILN_ERR_NOT_FOUND;
    json game;
    std::string err;
    if (f->kind == FieldKind::Unread || (f->kind == FieldKind::List && f->element == FieldKind::Unread)) {
        *why = v.name + "." + f->path + ": " + f->reason;
        return KILN_ERR_UNAVAILABLE;
    }
    // dev.32 J1d: one member holding a variant, and one element of a list of them, are read as the object of its kind's members
    // (a kind of one scalar too: the walker's path ends at the variant's value)
    const bool variant_element = f->kind == FieldKind::List && f->element == FieldKind::Variant && field.back() == ']' && generic_path(field) != f->path;
    const auto& read = (variant_element || f->kind == FieldKind::Variant) && env_.member_object ? env_.member_object : env_.member;
    if (!read || !read(es->keys[i], v.type, *gp, &game, &err)) {
        *why = v.name + "[" + es->ids[i] + "]." + f->path + ": this entry has no value of it on this game build";
        return KILN_ERR_UNAVAILABLE;
    }
    const RefFn refs = refs_of(taken);
    const KindFn kinds = [this, &v](const ViewField& variant, const Kind& k, std::string* w) { return kind_view(v, variant, k, w).get(); };
    // a list element by index reads as the element's kind
    ViewField one = *f;
    if (field.size() > 1 && field.back() == ']' && f->kind == FieldKind::List && generic_path(field) != f->path) one.kind = f->element;
    auto val = kiln_value(v, one, game, refs, &err, kinds);
    if (!val) {
        // "quest.kind: ..." -> "quest[game:quest_odd].kind: ..."
        const std::string place = v.name + "[" + es->ids[i] + "]";
        *why = err.compare(0, v.name.size() + 1, v.name + ".") == 0 ? place + err.substr(v.name.size()) : place + ": " + err;
        return KILN_ERR_UNAVAILABLE;
    }
    *out = std::move(*val);
    return KILN_OK;
}

// dev.32 J1b: a name the catalog refuses (two kinds of game data derive it, or its pinned type is gone) says why
std::string Service::no_view(const std::string& view) const {
    const std::string why = catalog_.why_not(view);
    return why.empty() ? "there is no view " + view + " on this game build" : why;
}

KilnResult Service::views(std::string* out) {
    std::string why;
    if (const KilnResult rc = prepare(&why); rc != KILN_OK) return *out = why, rc;
    std::map<std::string, size_t> counts;
    {
        std::lock_guard lock(mu_);
        for (const auto& [name, es] : entries_) counts[name] = es->keys.size();
    }
    json j = views_json(catalog_, counts);
    if (!unbuilt_.empty()) j["advanced"] = unbuilt_;
    *out = j.dump();
    return KILN_OK;
}

KilnResult Service::fields(const std::string& view, std::string* out) {
    std::string why;
    if (const KilnResult rc = prepare(&why); rc != KILN_OK) return *out = why, rc;
    const View* v = catalog_.find(view);
    if (!v) return *out = no_view(view), KILN_ERR_NOT_FOUND;
    json j = fields_json(*v);
    if (v->stable && env_.registry_mapping)
        for (json& f : j["fields"]) {
            std::string state, reason;
            if (!env_.registry_mapping(view + "." + f["path"].get<std::string>(), &state, &reason)) continue;
            f["state"] = state;
            if (!reason.empty()) f["reason"] = reason;
        }
    *out = j.dump();
    return KILN_OK;
}

KilnResult Service::read_stable(const View& v, const std::string& id, const std::string& field, std::string* out) {
    const ViewField* f = v.field(field);
    if (!f) return *out = v.name + " has no field " + field, KILN_ERR_NOT_FOUND;
    std::string state, reason;
    if (env_.registry_mapping && env_.registry_mapping(v.name + "." + f->path, &state, &reason) && state != "mapped")
        return *out = v.name + "[" + id + "]." + f->path + ": " + (reason.empty() ? state : reason), KILN_ERR_UNAVAILABLE;
    if (!env_.registry_read) return *out = "the registry is not available here", KILN_ERR_UNAVAILABLE;
    const KilnResult rc = env_.registry_read(v.name, id, field, out);
    if (rc == KILN_ERR_NOT_FOUND) *out = v.name + " has no entry " + id;
    else if (rc != KILN_OK) *out = v.name + "[" + id + "]." + field + ": the registry cannot read it now";
    return rc;
}

KilnResult Service::read(const std::string& view, const std::string& id, const std::string& field, std::string* out) {
    std::string why;
    if (const KilnResult rc = prepare(&why); rc != KILN_OK) return *out = why, rc;
    const View* v = catalog_.find(view);
    if (!v) return *out = no_view(view), KILN_ERR_NOT_FOUND;
    if (v->stable) return read_stable(*v, id, field, out);
    Listing es;
    size_t i = 0;
    if (const KilnResult rc = find_entry(*v, id, &es, &i, &why); rc != KILN_OK) return *out = why, rc;
    json val;
    Taken taken{{v->name, es}};
    const KilnResult rc = read_one(*v, es, i, field, &taken, &val, &why);
    if (rc != KILN_OK) {
        // logged once per field and kind of refusal (the entry's id is left out, so a refusal of every entry is one line)
        const ViewField* f = v->field(field);
        std::string var, kind, rest;
        const std::string generic = kind_generic(field);
        if (last_kind(generic, &var, &kind, &rest)) {  // dev.32 J1d: once per kind path and kind of refusal
            Found fd;
            std::string ignored;
            const bool known = find_field(*v, generic, &fd, &ignored) == KILN_OK;
            note(known ? v->name + "." + generic + " refused: " + (fd.whole || fd.field->reason.empty() ? "an entry has no value of it" : fd.field->reason) : why);
            return *out = why, rc;
        }
        note(f ? v->name + "." + f->path + " refused: " + (f->reason.empty() ? "an entry has no value of it" : f->reason) : why);
        return *out = why, rc;
    }
    *out = val.dump();
    return KILN_OK;
}

KilnResult Service::select(const std::string& view, const std::string& selector, std::string* out) {
    std::string why;
    if (const KilnResult rc = prepare(&why); rc != KILN_OK) return *out = why, rc;
    const View* v = catalog_.find(view);
    if (!v) return *out = no_view(view), KILN_ERR_NOT_FOUND;
    if (selector.empty()) return *out = "a selector is an id, a glob over ids or a name", KILN_ERR_INVALID_ARGUMENT;
    // review of J1d (G3b): "guid:<GUID>" selects the entries of the resource with that GUID (the game's text, any case, braces
    // allowed): the Kiln id of a GUID a live API gave (Spawn's Template, an event's template); a resource in parts gives part 0
    // first, then its other parts in the view's order
    const bool by_guid = selector.size() >= 5 && lower_ascii(selector.substr(0, 5)) == "guid:";
    std::string guid;
    if (by_guid) {
        guid = lower_ascii(selector.substr(5));
        if (guid.size() == 38 && guid.front() == '{' && guid.back() == '}') guid = guid.substr(1, 36);
        if (!guid_text_ok(guid))
            return *out = "a GUID selector is guid:<GUID>, its 32 hex digits as 8-4-4-4-12 (guid:023b8911-d151-4d56-887b-40c0f09da660)",
                   KILN_ERR_INVALID_ARGUMENT;
        if (v->stable)
            return *out = view + " is a registry: guid:<GUID> selects an advanced view's entries (a template's: the template view, whose ids "
                                 "are the template registries' too)",
                   KILN_ERR_INVALID_ARGUMENT;
    }
    if (v->stable) {
        if (!env_.registry_select) return *out = "the registry is not available here", KILN_ERR_UNAVAILABLE;
        // the old debug-name forms name game entries, as in a registry edit (D3): "Material_T1_Wood_Logs" is
        // game:material_t1_wood_logs, "Material_*" game:material_*; Kiln ids are lower case
        std::string sel = selector;
        if (sel != "*" && sel.find(':') == std::string::npos) sel = "game:" + sel;
        for (char& c : sel) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const KilnResult rc = env_.registry_select(view, json(sel).dump(), out);
        if (rc != KILN_OK) *out = view + ": the registry cannot select now";
        return rc;
    }
    const Listing es = entries(*v, &why);
    if (!es) return *out = why, KILN_ERR_UNAVAILABLE;
    json a = json::array();
    if (by_guid) {
        const auto first = es->by_guid.find(guid);
        if (first != es->by_guid.end()) a.push_back(es->ids[first->second]);
        for (size_t i = 0; i < es->ids.size() && i < es->guids.size(); ++i)
            if (es->guids[i] == guid && (first == es->by_guid.end() || i != first->second)) a.push_back(es->ids[i]);
        *out = a.dump();
        return KILN_OK;
    }
    for (size_t i = 0; i < es->ids.size(); ++i)
        if (selects(selector, es->ids[i], es->names[i])) a.push_back(es->ids[i]);
    *out = a.dump();
    return KILN_OK;
}

KilnResult Service::entry(const std::string& view, const std::string& id, std::string* out) {
    std::string why;
    if (const KilnResult rc = prepare(&why); rc != KILN_OK) return *out = why, rc;
    const View* v = catalog_.find(view);
    if (!v) return *out = no_view(view), KILN_ERR_NOT_FOUND;
    json fields = json::object(), refused = json::object();
    if (v->stable) {
        for (const ViewField& f : v->fields) {
            if (f.path.find("[]") != std::string::npos) continue;  // element leaves come with their list
            std::string text;
            if (read_stable(*v, id, f.path, &text) == KILN_OK) fields[f.path] = json::parse(text, nullptr, false);
            else refused[f.path] = text;
        }
        if (fields.empty() && !refused.empty() && refused.begin()->get<std::string>().find("has no entry") != std::string::npos)
            return *out = view + " has no entry " + id, KILN_ERR_NOT_FOUND;
    } else {
        Listing es;
        size_t i = 0;
        if (const KilnResult rc = find_entry(*v, id, &es, &i, &why); rc != KILN_OK) return *out = why, rc;
        Taken taken{{v->name, es}};  // every field of the entry from the listing it was found in
        for (const ViewField& f : v->fields) {
            if (f.path.find("[]") != std::string::npos) continue;
            json val;
            std::string r;
            if (read_one(*v, es, i, f.path, &taken, &val, &r) == KILN_OK) fields[f.path] = std::move(val);
            else refused[f.path] = r;
        }
    }
    *out = json{{"view", view}, {"id", id}, {"tier", v->stable ? "stable" : "advanced"}, {"fields", fields}, {"refused", refused}}.dump();
    return KILN_OK;
}

void Service::warm() {
    std::string why;
    prepare(&why);
}

KilnResult Service::kind_fields(const std::string& view, const std::string& kind, std::string* out) {
    std::string why;
    if (const KilnResult rc = prepare(&why); rc != KILN_OK) return *out = why, rc;
    const View* v = catalog_.find(view);
    if (!v) return *out = no_view(view), KILN_ERR_NOT_FOUND;
    if (v->stable) return *out = view + " is a registry: its fields are its own (fields_json), no kinds of value", KILN_ERR_NOT_FOUND;
    const std::string generic = kind_generic(kind);
    std::string var, k, rest;
    if (!last_kind(generic, &var, &k, &rest) || !rest.empty())
        return *out = "name one kind of a variant field: " + view + ".<field>[<kind>] (template.components[lifeTime])", KILN_ERR_INVALID_ARGUMENT;
    Found fd;
    if (const KilnResult rc = find_field(*v, generic, &fd, &why); rc != KILN_OK) return *out = why, rc;
    *out = kind_fields_json(*fd.kv).dump();
    return KILN_OK;
}

// ---- the C table

namespace {

Service* g_service = nullptr;
using stage::copy_out;
using stage::str;
using stage::str_ok;
constexpr size_t kMaxName = 1024, kMaxSelector = 4096;

KilnResult answer(KilnResult rc, const std::string& text, char* buf, size_t cap, size_t* out_len) {
    if (!buf && cap) return KILN_ERR_INVALID_ARGUMENT;
    const KilnResult copied = copy_out(text, buf, cap, out_len);
    return rc == KILN_OK ? copied : rc;  // a refusal keeps its code; its reason is in buf as far as it fits
}
KilnResult KILN_CALL t_views(char* buf, size_t cap, size_t* out_len) {
    if (!g_service) return KILN_ERR_UNAVAILABLE;
    std::string out;
    const KilnResult rc = g_service->views(&out);
    return answer(rc, out, buf, cap, out_len);
}
KilnResult KILN_CALL t_fields(KilnStr view, char* buf, size_t cap, size_t* out_len) {
    if (!str_ok(view, kMaxName)) return KILN_ERR_INVALID_ARGUMENT;
    if (!g_service) return KILN_ERR_UNAVAILABLE;
    std::string out;
    const KilnResult rc = g_service->fields(str(view), &out);
    return answer(rc, out, buf, cap, out_len);
}
KilnResult KILN_CALL t_read(KilnStr view, KilnStr id, KilnStr field, char* buf, size_t cap, size_t* out_len) {
    if (!str_ok(view, kMaxName) || !str_ok(id, kMaxName) || !str_ok(field, kMaxName)) return KILN_ERR_INVALID_ARGUMENT;
    if (!g_service) return KILN_ERR_UNAVAILABLE;
    std::string out;
    const KilnResult rc = g_service->read(str(view), str(id), str(field), &out);
    return answer(rc, out, buf, cap, out_len);
}
KilnResult KILN_CALL t_select(KilnStr view, KilnStr selector, char* buf, size_t cap, size_t* out_len) {
    if (!str_ok(view, kMaxName) || !str_ok(selector, kMaxSelector)) return KILN_ERR_INVALID_ARGUMENT;
    if (!g_service) return KILN_ERR_UNAVAILABLE;
    std::string out;
    const KilnResult rc = g_service->select(str(view), str(selector), &out);
    return answer(rc, out, buf, cap, out_len);
}
KilnResult KILN_CALL t_entry(KilnStr view, KilnStr id, char* buf, size_t cap, size_t* out_len) {
    if (!str_ok(view, kMaxName) || !str_ok(id, kMaxName)) return KILN_ERR_INVALID_ARGUMENT;
    if (!g_service) return KILN_ERR_UNAVAILABLE;
    std::string out;
    const KilnResult rc = g_service->entry(str(view), str(id), &out);
    return answer(rc, out, buf, cap, out_len);
}
KilnResult KILN_CALL t_kind_fields(KilnStr view, KilnStr kind, char* buf, size_t cap, size_t* out_len) {
    if (!str_ok(view, kMaxName) || !str_ok(kind, kMaxName)) return KILN_ERR_INVALID_ARGUMENT;
    if (!g_service) return KILN_ERR_UNAVAILABLE;
    std::string out;
    const KilnResult rc = g_service->kind_fields(str(view), str(kind), &out);
    return answer(rc, out, buf, cap, out_len);
}
const KilnRegistryViewApi kTable = {{sizeof(KilnRegistryViewApi), KILN_REGISTRY_VIEW_VERSION}, &t_views, &t_fields, &t_read, &t_select, &t_entry,
                                    &t_kind_fields};

}  // namespace

const KilnRegistryViewApi* view_table(Service* service) {
    g_service = service;
    return &kTable;
}

// review of J1b: the file follows the catalog, not just the build. The catalog also holds what this Kiln makes of the build (the
// registries, the alias table's pins, the collisions), so a Kiln update on the same game build changes it; and a file a start
// left cut (written in place, then the process ended) was kept for good, the maintainer's check failing to read it. The same text
// is not written again (every start of the build gives the same catalog); a new one goes to a temporary file renamed over it.
bool write_catalog_file(const std::filesystem::path& file, const std::string& text) {
    namespace fs = std::filesystem;
    std::error_code ec;
    {
        std::ifstream in(file, std::ios::binary);
        if (in) {
            const std::string was((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (was == text) return true;
        }
    }
    fs::create_directories(file.parent_path(), ec);
    fs::path tmp = file;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << text;
        f.flush();
        if (!f) {
            f.close();
            fs::remove(tmp, ec);
            return false;
        }
    }
    fs::rename(tmp, file, ec);  // replaces the older file
    if (ec) fs::remove(tmp, ec);
    return !ec;
}

}  // namespace kc::registry::views
