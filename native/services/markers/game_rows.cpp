// SPDX-License-Identifier: MIT
// kiln.markers.map v2: rules on the game's own map rows (game_rows.h). Pure: no game memory is reached from here except
// through the pointer the glue hands apply_game_rules under its fault guard.
#include "game_rows.h"

#include <algorithm>
#include <cstring>

namespace kmk {

namespace {
double unfixed(const uint8_t* p) {  // the entry's signed 32.32 metres
    int64_t v = 0;
    std::memcpy(&v, p, 8);
    return static_cast<double>(v) / 4294967296.0;
}
}  // namespace

const GameRule* RuleSet::find(uint32_t type) const {
    auto it = std::lower_bound(rules.begin(), rules.end(), type, [](const GameRule& r, uint32_t t) { return r.type < t; });
    return it != rules.end() && it->type == type ? &*it : nullptr;
}

KilnResult check_game_rules(const KilnMarkerGameRule* rules, uint32_t n, bool (*known)(uint32_t, void*), void* user) {
    if (n && !rules) return KILN_ERR_INVALID_ARGUMENT;
    if (n > KILN_MARKERS_MAP_RULES_MAX) return KILN_ERR_INVALID_ARGUMENT;
    std::vector<uint32_t> types;
    types.reserve(n);
    for (uint32_t i = 0; i < n; ++i) {
        const KilnMarkerGameRule& r = rules[i];
        if (r.size < sizeof(KilnMarkerGameRule) || !r.type) return KILN_ERR_INVALID_ARGUMENT;
        switch (r.action) {
        case KILN_MARKER_GAME_HIDE:
            if (r.value) return KILN_ERR_INVALID_ARGUMENT;
            break;
        case KILN_MARKER_GAME_SHOW:
            if (r.value < KILN_MARKER_GAME_HINT || r.value > KILN_MARKER_GAME_COMPLETED) return KILN_ERR_INVALID_ARGUMENT;
            break;
        case KILN_MARKER_GAME_RETYPE:
            if (!r.value) return KILN_ERR_INVALID_ARGUMENT;
            break;
        default:
            return KILN_ERR_INVALID_ARGUMENT;
        }
        types.push_back(r.type);
    }
    std::sort(types.begin(), types.end());
    if (std::adjacent_find(types.begin(), types.end()) != types.end()) return KILN_ERR_INVALID_ARGUMENT;
    if (known)
        for (uint32_t i = 0; i < n; ++i)
            if (rules[i].action == KILN_MARKER_GAME_RETYPE && !known(rules[i].value, user)) return KILN_ERR_NOT_FOUND;
    return KILN_OK;
}

void GameRules::set(KilnOwner owner, const KilnMarkerGameRule* rules, uint32_t n) {
    std::lock_guard lk(mu_);
    owned_.erase(std::remove_if(owned_.begin(), owned_.end(), [&](const Owned& o) { return o.owner == owner; }), owned_.end());
    if (n) {
        Owned o{owner, next_++, {}};
        for (uint32_t i = 0; i < n; ++i) o.rules.push_back(GameRule{rules[i].type, rules[i].action, rules[i].value});
        owned_.push_back(std::move(o));
    }
    publish_locked();
}

void GameRules::drop(KilnOwner owner) {
    std::lock_guard lk(mu_);
    const size_t before = owned_.size();
    owned_.erase(std::remove_if(owned_.begin(), owned_.end(), [&](const Owned& o) { return o.owner == owner; }), owned_.end());
    if (owned_.size() != before) publish_locked();
}

void GameRules::clear() {
    std::lock_guard lk(mu_);
    owned_.clear();
    publish_locked();
}

std::shared_ptr<const RuleSet> GameRules::get() const {
    std::lock_guard lk(mu_);
    return set_;
}

void GameRules::publish_locked() {
    auto s = std::make_shared<RuleSet>();
    // owned_ is in set order: a later owner's rule for a type replaces an earlier one
    for (const Owned& o : owned_)
        for (const GameRule& r : o.rules) {
            auto it = std::find_if(s->rules.begin(), s->rules.end(), [&](const GameRule& x) { return x.type == r.type; });
            if (it == s->rules.end())
                s->rules.push_back(r);
            else
                *it = r;
        }
    std::sort(s->rules.begin(), s->rules.end(), [](const GameRule& a, const GameRule& b) { return a.type < b.type; });
    for (const GameRule& r : s->rules) {
        s->show = s->show || r.action == KILN_MARKER_GAME_SHOW;
        s->retype = s->retype || r.action == KILN_MARKER_GAME_RETYPE;
    }
    set_ = std::move(s);
}

uint64_t apply_game_rules(uint8_t* data, uint64_t game, uint64_t total, const MapLayout& l, uint32_t tag,
                          const RuleSet& rules, uint64_t* kept, std::vector<GameRowInfo>* info) {
    const uint32_t size = l.entry_size;
    if (info) info->clear();
    uint64_t out = 0;
    for (uint64_t i = 0; i < game; ++i) {
        uint8_t* e = data + i * size;
        uint32_t type = 0, loca = 0;
        std::memcpy(&type, e + l.type, 4);
        if (tag + 4 <= size) std::memcpy(&loca, e + tag, 4);
        const uint8_t vis = e[l.visibility];
        GameRowInfo row{type, type, vis, 0, loca, unfixed(e + l.position), unfixed(e + l.position + 8), unfixed(e + l.z)};
        const GameRule* r = rules.find(type);
        bool keep = true;
        if (r && r->action == KILN_MARKER_GAME_HIDE) {
            keep = false;
        } else if (vis == KILN_MARKER_GAME_HIDDEN) {
            // a hidden row is listed only while a SHOW rule is set (the mid at the replicate's hidden test)
            keep = r && r->action == KILN_MARKER_GAME_SHOW;
            if (keep) {
                e[l.visibility] = static_cast<uint8_t>(r->value);
                row.flags |= KILN_MARKER_GAME_ROW_SHOWN;
            }
        } else if (r && r->action == KILN_MARKER_GAME_RETYPE) {
            std::memcpy(e + l.type, &r->value, 4);
            row.shown_type = r->value;
            row.flags |= KILN_MARKER_GAME_ROW_RETYPED;
        }
        if (!keep) {
            row.flags = KILN_MARKER_GAME_ROW_REMOVED;
            row.shown_type = 0;
        } else {
            if (out != i) std::memmove(data + out * size, e, size);
            ++out;
        }
        if (info) info->push_back(row);
    }
    *kept = out;
    // kiln.markers' own rows follow the kept ones
    if (out != game && total > game) std::memmove(data + out * size, data + game * size, (total - game) * size);
    return out + (total - game);
}

void GameRowsSnapshot::publish(std::vector<GameRowInfo> rows, uint64_t step) {
    if (rows.size() > KILN_MARKERS_MAP_ROWS_MAX) rows.resize(KILN_MARKERS_MAP_ROWS_MAX);
    auto l = std::make_shared<List>();
    l->rows = std::move(rows);
    l->step = step;
    std::lock_guard lk(mu_);
    list_ = std::move(l);
}

void GameRowsSnapshot::clear() {
    std::lock_guard lk(mu_);
    list_.reset();
}

KilnResult GameRowsSnapshot::copy(KilnMarkerGameRow* rows, uint32_t capacity, uint32_t* count, uint64_t* step) const {
    if (!count || (capacity && (!rows || rows[0].size < sizeof(KilnMarkerGameRow)))) return KILN_ERR_INVALID_ARGUMENT;
    std::shared_ptr<const List> l;
    {
        std::lock_guard lk(mu_);
        l = list_;
    }
    *count = l ? static_cast<uint32_t>(l->rows.size()) : 0;
    if (step) *step = l ? l->step : 0;
    if (!l || !capacity) return KILN_OK;
    const uint32_t stride = rows[0].size;
    const uint32_t n = std::min<uint32_t>(capacity, *count);
    for (uint32_t i = 0; i < n; ++i) {
        auto* out = reinterpret_cast<KilnMarkerGameRow*>(reinterpret_cast<uint8_t*>(rows) + static_cast<size_t>(i) * stride);
        const GameRowInfo& r = l->rows[i];
        KilnMarkerGameRow v{};
        v.size = stride;
        v.type = r.type;
        v.shown_type = r.shown_type;
        v.visibility = r.visibility;
        v.flags = r.flags;
        v.loca_id = r.loca_id;
        v.position = KilnVec3{r.x, r.y, r.z};
        std::memcpy(out, &v, sizeof v);
    }
    return KILN_OK;
}

GameRules& game_rules() {
    static GameRules* r = new GameRules;
    return *r;
}

GameRowsSnapshot& game_snapshot() {
    static GameRowsSnapshot* s = new GameRowsSnapshot;
    return *s;
}

}  // namespace kmk
