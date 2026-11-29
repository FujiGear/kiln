// SPDX-License-Identifier: MIT
// The hub of the Gate's worldState kind (world_state.h). It knows no game memory: each field goes to the part that serves
// it, and an unserved field answers gate:no_binder naming the service that is not loaded.
#include "world_state.h"

#include <cstdio>
#include <cstring>
#include <iterator>
#include <mutex>

#include "../../core/src/gate_schema.g.h"

namespace kiln::worldstate {
namespace {

std::string_view sv(KilnStr s) { return s.ptr ? std::string_view(s.ptr, s.len) : std::string_view(); }

void refuse(KilnGateResult* out, const std::string& why) {
    if (!out) return;
    out->outcome = KILN_GATE_REFUSED;
    std::snprintf(out->reason, sizeof out->reason, "%s", why.c_str());
}

KilnResult copy_text(std::string_view s, char* buf, size_t cap, size_t* out_len) {
    if (out_len) *out_len = s.size();
    if (!buf || cap <= s.size()) return KILN_ERR_BUFFER_TOO_SMALL;
    std::memcpy(buf, s.data(), s.size());
    buf[s.size()] = 0;
    return KILN_OK;
}

constexpr KilnGateKey kWorld{sizeof(KilnGateKey), KILN_GATE_KEY_WORLD, 0, 0};

}  // namespace

Hub::Hub() : actions_(kiln::gate::schema::kWorldStateActions, kiln::gate::schema::kWorldStateActionCount) {
    using namespace kiln::gate::schema;
    for (uint32_t i = 0; i < kWorldStateActionCount; ++i) actions_.on(i, &Hub::on_action, this);
    fields_.assign(kWorldStateFields, kWorldStateFields + kWorldStateFieldCount);
    slots_.resize(fields_.size());
    desc_.size = sizeof desc_;
    desc_.space = KILN_GATE_SPACE_INST;
    desc_.registry = KilnStr{kWorldStateRegistry, sizeof(kWorldStateRegistry) - 1};
    desc_.fields = fields_.data();
    desc_.field_count = static_cast<uint32_t>(fields_.size());
    desc_.key_kind = kWorldStateKey;
    desc_.world_kind = KILN_WORLD_SERVER;
    desc_.side = kWorldStateSide;
    desc_.hold_point = KILN_GATE_POINT_PRE;  // step holds (the settings) at the turn; timeScale and weather are inline
    desc_.flags = 0;
    desc_.user = this;
    desc_.resolve_key = &Hub::resolve_key;
    desc_.format_key = &Hub::format_key;
    desc_.key_alive = &Hub::key_alive;
    desc_.read = &Hub::read;
    desc_.write = &Hub::write;
    desc_.persist_key = &Hub::persist_key;
    desc_.action = &Hub::action;
    desc_.match_key = &Hub::match_key;
}

std::string_view Hub::field_name(uint32_t index) const {
    return index < fields_.size() ? sv(fields_[index].name) : std::string_view();
}

std::string_view Hub::service_of(std::string_view field) {
    if (field.starts_with("settings.")) return "kiln.settings";
    if (field == "flameLevel") return "kiln.knowledge";
    if (field == "spawn" || field == "destroy") return "kiln.spawn";
    if (field == "build" || field == "terrain") return "kiln.build";
    if (field == "zone" || field == "spawnRule" || field == "offer" || field == "inject") return "kiln.gameplay";
    if (field == "craft" || field == "collect" || field == "craftSource") return "kiln.stations";
    return "kiln.time";
}

KilnResult Hub::start(const KilnGateInternalApi* gate, const KilnGateActionsInternalApi* actions, KilnOwner service) {
    if (kind_) return KILN_OK;
    if (!gate || gate->header.version != KILN_GATE_INTERNAL_VERSION || gate->kind_desc_size != sizeof(KilnGateKindDesc) ||
        gate->bind_write_size != sizeof(KilnGateBindWrite) ||
        gate->header.size < offsetof(KilnGateInternalApi, register_kind) + sizeof(gate->register_kind) || !gate->register_kind)
        return KILN_ERR_UNAVAILABLE;
    uint32_t kind = 0, first = 0;
    const KilnResult rc = gate->register_kind(service, &desc_, &kind, &first);
    if (rc != KILN_OK) return rc;
    gate_ = gate;
    service_ = service;
    first_ = first;
    kind_ = kind;
    actions_.attach(actions, service, desc_, first);  // without the framework the actions still run (no catalog, no records)
    std::vector<uint32_t> unserved;
    {
        std::shared_lock l(mu_);
        for (uint32_t i = 0; i < slots_.size(); ++i)
            if (!slots_[i].part || !parts_[slots_[i].part - 1].alive) unserved.push_back(i);
    }
    for (uint32_t i : unserved) serve(i, false);
    return KILN_OK;
}

// A field's mapping on the Gate follows its part: unserved fields are refused at once (their service is not loaded), a
// served one has its schema's mapping back. Never under mu_ (the Gate's own lock comes after).
void Hub::serve(uint32_t index, bool served) {
    if (!kind_ || !gate_->set_mapping || index >= fields_.size()) return;
    if (served) {
        gate_->set_mapping(gate_field(index), fields_[index].mapping, fields_[index].reason);
        return;
    }
    const std::string_view name = field_name(index);
    const std::string why = "gate:no_binder: worldState." + std::string(name) + " is served by " + std::string(service_of(name)) +
                            ", which is not loaded (or is off on this game build)";
    gate_->set_mapping(gate_field(index), KILN_REGISTRY_UNMAPPED, KilnStr{why.data(), why.size()});
}

KilnResult Hub::attach(KilnOwner service, const KilnWorldStatePart* part, KilnHandle* out) {
    if (out) *out = 0;
    if (!service || !part || part->size < sizeof(KilnWorldStatePart) || !part->prefix.ptr || part->prefix.len == 0 ||
        !part->bind || !part->read || !part->write)
        return KILN_ERR_INVALID_ARGUMENT;
    const std::string prefix(sv(part->prefix));
    const bool is_prefix = prefix.back() == '.';
    const auto matches = [&](uint32_t i) {
        const std::string_view name = field_name(i);
        return is_prefix ? name.starts_with(prefix) : name == prefix;
    };
    {
        std::shared_lock l(mu_);  // a field another part serves: refused before the part's bind runs
        for (uint32_t i = 0; i < fields_.size(); ++i)
            if (matches(i) && slots_[i].part && parts_[slots_[i].part - 1].alive) return KILN_ERR_INVALID_ARGUMENT;
    }
    std::vector<std::pair<uint32_t, uint32_t>> bound;  // field index, part id
    for (uint32_t i = 0; i < fields_.size(); ++i) {
        const std::string_view name = field_name(i);
        if (!matches(i)) continue;
        uint32_t id = 0;
        if (part->bind(part->user, KilnStr{name.data(), name.size()}, &id) == KILN_OK) bound.emplace_back(i, id);
    }
    if (bound.empty()) return KILN_ERR_NOT_FOUND;
    std::unique_lock l(mu_);
    for (const auto& [i, id] : bound)
        if (slots_[i].part && parts_[slots_[i].part - 1].alive) return KILN_ERR_INVALID_ARGUMENT;  // served by another part
    PartRec r;
    r.service = service;
    r.handle = next_handle_++;
    r.p = *part;
    r.prefix = prefix;
    r.label.assign(part->label.ptr && part->label.len ? sv(part->label) : service_of(prefix));
    r.p.prefix = KilnStr{nullptr, 0};
    r.p.label = KilnStr{nullptr, 0};
    r.alive = true;
    parts_.push_back(std::move(r));
    const uint32_t index = static_cast<uint32_t>(parts_.size());
    for (const auto& [i, id] : bound) slots_[i] = Slot{index, id};
    if (out) *out = parts_.back().handle;
    l.unlock();
    for (const auto& [i, id] : bound) serve(i, true);
    return KILN_OK;
}

KilnResult Hub::detach(KilnOwner service, KilnHandle handle) {
    std::unique_lock l(mu_);
    for (uint32_t p = 0; p < parts_.size(); ++p) {
        PartRec& r = parts_[p];
        if (!r.alive || r.handle != handle) continue;
        if (r.service != service) return KILN_ERR_NOT_FOUND;
        r.alive = false;
        std::vector<uint32_t> gone;
        for (uint32_t i = 0; i < slots_.size(); ++i)
            if (slots_[i].part == p + 1) slots_[i] = Slot{}, gone.push_back(i);
        l.unlock();
        for (uint32_t i : gone) serve(i, false);
        return KILN_OK;
    }
    return KILN_ERR_NOT_FOUND;
}

uint32_t Hub::field(std::string_view name) const {
    for (uint32_t i = 0; i < fields_.size(); ++i)
        if (field_name(i) == name) return i + 1;
    return 0;
}

bool Hub::part_of(uint32_t field, KilnWorldStatePart* out, uint32_t* id, std::string* label) const {
    std::shared_lock l(mu_);
    if (field >= slots_.size() || !slots_[field].part) return false;
    const PartRec& r = parts_[slots_[field].part - 1];
    if (!r.alive) return false;
    *out = r.p;
    *id = slots_[field].id;
    if (label) *label = r.label;
    return true;
}

// An old member's call whose caller named no owner (kiln.spawn's spawn, kiln.build's write, kiln.settings' set for a
// native caller: "counted under kiln.spawn itself", kiln_spawn.h) counts under the service whose part serves the field;
// a field no part serves, under kiln-time's own owner.
KilnOwner Hub::caller_or_service(KilnOwner owner, uint32_t index) const {
    if (owner) return owner;
    std::shared_lock l(mu_);
    if (index < slots_.size() && slots_[index].part && parts_[slots_[index].part - 1].alive) return parts_[slots_[index].part - 1].service;
    return service_;
}

KilnResult Hub::note(KilnOwner owner, uint32_t field, const KilnContentValue* before, const KilnContentValue* after,
                     uint32_t kind, KilnStr source) {
    if (!field || field > fields_.size() || !before || !after) return KILN_ERR_INVALID_ARGUMENT;
    if (!kind_ || !gate_->note) return KILN_ERR_UNAVAILABLE;
    return gate_->note(caller_or_service(owner, field - 1), gate_field(field - 1), &kWorld, before, after, kind, source);
}

KilnResult Hub::foreign(uint32_t field, const KilnContentValue* now, KilnStr who) {
    if (!field || field > fields_.size() || !now) return KILN_ERR_INVALID_ARGUMENT;
    if (!kind_ || !gate_->foreign) return KILN_ERR_UNAVAILABLE;
    return gate_->foreign(gate_field(field - 1), &kWorld, now, who);
}

KilnResult Hub::complete(uint64_t ticket, const KilnGateResult* r) {
    if (!ticket || !r) return KILN_ERR_INVALID_ARGUMENT;
    if (!kind_ || !gate_->complete) return KILN_ERR_UNAVAILABLE;
    return gate_->complete(ticket, r);
}

uint32_t Hub::action_index(uint32_t field) const {
    for (uint32_t i = 0; i < kiln::gate::schema::kWorldStateActionCount; ++i)
        if (kiln::gate::schema::kWorldStateActions[i].field + 1 == field) return i;
    return UINT32_MAX;
}

KilnResult Hub::noted(KilnOwner owner, uint32_t field, KilnStr arguments, KilnStr receipt, KilnStr source) {
    const uint32_t i = action_index(field);
    if (i == UINT32_MAX) return KILN_ERR_INVALID_ARGUMENT;
    actions_.noted(caller_or_service(owner, field - 1), i, kWorld, 0, sv(arguments), sv(receipt), sv(source));
    return KILN_OK;
}

KilnResult Hub::action_done(uint64_t ticket, uint32_t field, KilnOwner owner, uint32_t outcome, KilnStr receipt, KilnStr reason) {
    const uint32_t i = action_index(field);
    if (i == UINT32_MAX || !ticket) return KILN_ERR_INVALID_ARGUMENT;
    if (!kind_) return KILN_ERR_UNAVAILABLE;
    return actions_.complete(gate_, ticket, i, owner, kWorld, 0, outcome, sv(receipt), sv(reason));
}

void Hub::on_action(void* user, kiln::gate::actions::Call& c) {
    auto* h = static_cast<Hub*>(user);
    KilnWorldStatePart p;
    uint32_t id = 0;
    const uint32_t field = c.action.field;
    if (!h->part_of(field, &p, &id, nullptr) || !p.action) {
        const std::string_view name = h->field_name(field);
        c.refuse("gate:no_binder: worldState." + std::string(name) + " is served by " + std::string(service_of(name)) +
                 ", which is not loaded (or is off on this game build)");
        return;
    }
    // The part gets the checked arguments with an optional one sent as null left out, as parse() took it: the parts read
    // them with nlohmann's value(), which throws on a null member, and a throw here would mark the whole kind failed.
    nlohmann::json args = c.args.all();
    for (auto it = args.begin(); it != args.end();) it = it->is_null() ? args.erase(it) : std::next(it);
    const std::string args_text = args.dump();
    KilnGateBindWrite pw = c.w;
    pw.field = id;
    pw.json = KilnStr{args_text.data(), args_text.size()};
    KilnGateResult r{};
    r.size = sizeof r;
    r.ticket = c.w.ticket;
    r.step = c.w.step;
    r.outcome = KILN_GATE_APPLIED;
    char receipt[kiln::gate::actions::kMaxReceipt + 1] = "";
    const KilnResult rc = p.action(p.user, id, &pw, receipt, sizeof receipt, &r);
    receipt[sizeof receipt - 1] = 0;
    c.before = r.before, c.after = r.after;
    if (rc != KILN_OK && r.outcome == KILN_GATE_APPLIED) {
        c.refuse("gate:refused: the action failed (" + std::to_string(rc) + ")");
        return;
    }
    switch (r.outcome) {
    case KILN_GATE_APPLIED: c.applied(receipt); break;
    case KILN_GATE_PENDING: c.pending(); break;
    case KILN_GATE_DROPPED: c.drop(r.reason); break;
    default: c.refuse(r.reason[0] ? r.reason : "gate:refused: the action was refused"); break;
    }
}

// ---- the kind's callbacks ----
KilnResult KILN_CALL Hub::resolve_key(void*, KilnStr text, KilnGateKey* out) {
    const std::string_view t = sv(text);
    if (!out || (t != "world" && !t.empty())) return KILN_ERR_NOT_FOUND;  // one key: the running world
    *out = kWorld;
    return KILN_OK;
}

KilnResult KILN_CALL Hub::format_key(void*, const KilnGateKey*, char* buf, size_t cap, size_t* out_len) {
    return copy_text("world", buf, cap, out_len);
}

int32_t KILN_CALL Hub::key_alive(void*, const KilnGateKey* key) {
    // the kind's values are the server world's: the Gate turns it only while that world runs
    return key && (key->kind == KILN_GATE_KEY_WORLD || key->kind == KILN_GATE_KEY_NONE) ? 1 : 0;
}

KilnResult KILN_CALL Hub::read(void* user, const KilnGateKey*, uint32_t field, KilnContentValue* out) {
    auto* h = static_cast<Hub*>(user);
    KilnWorldStatePart p;
    uint32_t id = 0;
    if (!out || !h->part_of(field, &p, &id, nullptr)) return KILN_ERR_UNAVAILABLE;
    return p.read(p.user, id, out);
}

KilnResult KILN_CALL Hub::write(void* user, const KilnGateKey*, const KilnGateBindWrite* w, KilnGateResult* out) {
    auto* h = static_cast<Hub*>(user);
    if (!w || !out) return KILN_ERR_INVALID_ARGUMENT;
    KilnWorldStatePart p;
    uint32_t id = 0;
    if (!h->part_of(w->field, &p, &id, nullptr)) {
        const std::string_view name = h->field_name(w->field);
        refuse(out, "gate:no_binder: worldState." + std::string(name) + " is served by " + std::string(service_of(name)) +
                        ", which is not loaded (or is off on this game build)");
        return KILN_OK;
    }
    KilnGateBindWrite pw = *w;
    pw.field = id;
    return p.write(p.user, id, &pw, out);
}

KilnResult KILN_CALL Hub::action(void* user, const KilnGateKey* key, const KilnGateBindWrite* w, KilnGateResult* out) {
    return static_cast<Hub*>(user)->actions_.dispatch(key, w, out);
}

KilnResult KILN_CALL Hub::persist_key(void*, const KilnGateKey*, char* buf, size_t cap, size_t* out_len) {
    return copy_text("world", buf, cap, out_len);
}

KilnResult KILN_CALL Hub::match_key(void*, KilnStr persisted, KilnGateKey* out) {
    if (!out || sv(persisted) != "world") return KILN_ERR_NOT_FOUND;
    *out = kWorld;
    return KILN_OK;
}

// ---- kiln-time's hub and table ----
Hub& hub() {
    static Hub h;
    return h;
}

namespace {
KilnResult KILN_CALL t_attach(KilnOwner service, const KilnWorldStatePart* part, KilnHandle* out) {
    return hub().attach(service, part, out);
}
KilnResult KILN_CALL t_detach(KilnOwner service, KilnHandle part) { return hub().detach(service, part); }
uint32_t KILN_CALL t_field(KilnStr name) { return hub().field(sv(name)); }
KilnResult KILN_CALL t_note(KilnOwner owner, uint32_t field, const KilnContentValue* before, const KilnContentValue* after,
                            uint32_t kind, KilnStr source) {
    return hub().note(owner, field, before, after, kind, source);
}
KilnResult KILN_CALL t_foreign(uint32_t field, const KilnContentValue* now, KilnStr who) {
    return hub().foreign(field, now, who);
}
KilnResult KILN_CALL t_complete(uint64_t ticket, const KilnGateResult* r) { return hub().complete(ticket, r); }
KilnResult KILN_CALL t_noted(KilnOwner owner, uint32_t field, KilnStr arguments, KilnStr receipt, KilnStr source) {
    return hub().noted(owner, field, arguments, receipt, source);
}
KilnResult KILN_CALL t_action_done(uint64_t ticket, uint32_t field, KilnOwner owner, uint32_t outcome, KilnStr receipt,
                                   KilnStr reason) {
    return hub().action_done(ticket, field, owner, outcome, receipt, reason);
}

const KilnWorldStateApi kTable = {{sizeof(KilnWorldStateApi), KILN_WORLDSTATE_INTERNAL_VERSION},
                                  sizeof(KilnWorldStatePart), 0, &t_attach, &t_detach, &t_field, &t_note, &t_foreign,
                                  &t_complete, &t_noted, &t_action_done};
}  // namespace

const KilnWorldStateApi* table() { return &kTable; }

}  // namespace kiln::worldstate
