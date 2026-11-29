// SPDX-License-Identifier: MIT
// gate: binder localTexts (the loca bytes kiln.assets gives, as the binder's pages: localtexts_gate.cpp; lane G3b)
// kiln.content's localTexts (dev.32 round 3 lane G3b): the game client's text tables as pages of the Gate's read-only,
// client-owned kind localTexts (schema/registry/localTexts.json; DESIGN 2.6, owner decision 12). Plain data in and out: the
// loca bytes as kiln.assets gives them, the layout from the game's reflection (kiln.types), the pages as JSON. No game
// memory, no service table, no lock: localtexts_gate.cpp binds it to the game, localtexts_test.cpp to hand-made bytes.
//
// Where the texts are (client 26430625, tools/kfc types; the offsets are the reflection's, never Kiln's numbers):
//  - keen::LocaTagCollectionResource (one resource, game clients only): `languages`, a BlobArray of
//    keen::LocaTagCollectionResourceLanguage {LanguageId language, ResourceContentReference data}: each language's content
//    blob, data's first 16 bytes its KilnContentHash;
//  - the blob: a BlobArray at offset 0 of keen::LocaTagResource {LocaTagId id, BlobString text, ...}. A text is UTF-8 with
//    the game's markup (<b>, <lorename>); trailing NULs are not part of it.
// The rules are Kiln.Api's GameTextData's before G3b (the managed reader this replaces), so a table reads the same: a row of
// tag 0 and a text longer than 64 KiB are left out; a row or text outside the blob makes the whole blob no table (never a
// table with wrong texts); a later row of the same tag wins.
//
// Pages: the Gate gives a list field at most 64 KiB of JSON (Gate::read_json), so a table is served in pages of whole rows,
// each at most 60 KiB ([{"tag":n,"text":"..."},...]); a row larger than that is a page of its own, and a row whose JSON
// would not fit 64 KiB is left out (counted). A text that is not valid UTF-8 is served with U+FFFD for its bad bytes, as
// .NET's decoder gave it.
#pragma once
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "nlohmann/json.hpp"

namespace kc::localtexts {

constexpr size_t kMaxTexts = 2'000'000;           // rows of one table
constexpr uint32_t kMaxTextBytes = 1u << 16;      // a longer text is left out
constexpr size_t kPageBudget = 60 * 1024;         // a page's JSON, unless one row is larger
constexpr size_t kMaxPage = 64 * 1024 - 1;        // what the Gate's list read takes (its buffer, less the NUL)
constexpr size_t kMaxLanguages = 4096;

// The reflected offsets and sizes (-1: the type or member is missing on this build).
struct Layout {
    int64_t languages = -1, language_stride = -1, language_value = -1, language_data = -1;
    int64_t tag_stride = -1, tag_id = -1, tag_text = -1;
    // every member read must fit its row: the language value (4 bytes), its blob hash (16), the tag id (4), the text (8)
    bool valid() const {
        return languages >= 0 && language_value >= 0 && language_data >= 0 && tag_id >= 0 && tag_text >= 0 &&
               language_stride >= language_value + 4 && language_stride >= language_data + 16 && tag_stride >= tag_id + 4 &&
               tag_stride >= tag_text + 8;
    }
};

inline uint32_t u32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}
inline int32_t i32(const uint8_t* p) {
    int32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

// A keen::BlobArray {i32 offset from the field, u32 count} at `at`: its first element and count; false when it does not fit.
inline bool blob_array(const uint8_t* d, size_t n, int64_t at, int64_t stride, size_t* start, size_t* count) {
    *start = *count = 0;
    if (at < 0 || static_cast<uint64_t>(at) + 8 > n || stride <= 0) return false;
    const int64_t rel = i32(d + at);
    const uint64_t c = u32(d + at + 4);
    if (c == 0) return true;
    const int64_t s = at + rel;
    if (s < 0 || c > static_cast<uint64_t>(INT32_MAX) / static_cast<uint64_t>(stride) ||
        static_cast<uint64_t>(s) + c * static_cast<uint64_t>(stride) > n)
        return false;
    *start = static_cast<size_t>(s), *count = static_cast<size_t>(c);
    return true;
}

// A keen::BlobString at `at`, trailing NULs off: 1 read, 0 does not fit the data (or is longer than kMaxTextBytes and not
// inside it), -1 inside the data but longer than kMaxTextBytes (left out).
inline int blob_string(const uint8_t* d, size_t n, int64_t at, std::string* out) {
    out->clear();
    if (at < 0 || static_cast<uint64_t>(at) + 8 > n) return 0;
    const int64_t rel = i32(d + at);
    const uint64_t len = u32(d + at + 4);
    if (len == 0) return 1;
    const int64_t s = at + rel;
    const bool inside = s >= 0 && static_cast<uint64_t>(s) + len <= n;
    if (len > kMaxTextBytes) return inside ? -1 : 0;
    if (!inside) return 0;
    size_t m = static_cast<size_t>(len);
    while (m > 0 && d[s + m - 1] == 0) --m;
    out->assign(reinterpret_cast<const char*>(d + s), m);
    return 1;
}

struct Language {
    int64_t value = 0;
    uint8_t hash[16] = {};
};

// The languages of a LocaTagCollectionResource, in its order; nullopt when the array does not read.
inline std::optional<std::vector<Language>> languages(const uint8_t* d, size_t n, const Layout& l) {
    size_t start = 0, count = 0;
    if (!l.valid() || !blob_array(d, n, l.languages, l.language_stride, &start, &count) || count > kMaxLanguages) return std::nullopt;
    std::vector<Language> out(count);
    for (size_t i = 0; i < count; ++i) {
        const size_t e = start + i * static_cast<size_t>(l.language_stride);
        out[i].value = i32(d + e + l.language_value);
        std::memcpy(out[i].hash, d + e + l.language_data, 16);
    }
    return out;
}

// "De_De" (a keen::LanguageId value's name) -> "de-de", as Kiln names languages.
inline std::string language_key(std::string_view name) {
    std::string s(name);
    for (char& c : s) c = c == '_' ? '-' : (c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c);
    return s;
}

// A key's text: "<language>" (page 0) or "<language>:<page>"; a language is lower case letters and digits with '-' between
// parts ("en-us", "zh-tw"), at most 16 characters.
inline bool parse_key(std::string_view text, std::string* language, uint32_t* page) {
    *page = 0;
    const size_t colon = text.find(':');
    const std::string_view lang = text.substr(0, colon);
    if (lang.empty() || lang.size() > 16 || lang.front() == '-' || lang.back() == '-') return false;
    for (char c : lang)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
    if (colon != std::string_view::npos) {
        const std::string_view p = text.substr(colon + 1);
        if (p.empty() || p.size() > 7) return false;
        uint32_t v = 0;
        for (char c : p) {
            if (c < '0' || c > '9') return false;
            v = v * 10 + static_cast<uint32_t>(c - '0');
        }
        *page = v;
    }
    language->assign(lang);
    return true;
}

// One language's table, as rows of JSON and the pages they make.
struct Table {
    std::vector<std::string> rows;  // {"tag":n,"text":"..."}, in the blob's order
    std::vector<size_t> starts;     // the first row of each page (pages = starts.size(); an empty table has one empty page)
    size_t count = 0;               // rows served
    size_t left_out = 0;            // a text longer than 64 KiB, or a row whose JSON would not fit a page of 64 KiB
    size_t pages() const { return starts.size(); }
};

inline std::string row_json(uint32_t tag, const std::string& text) {
    nlohmann::json j = nlohmann::json::object();
    j["tag"] = tag;
    j["text"] = text;
    return j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

// The pages of rows: whole rows, each page's JSON at most `budget` bytes ("[" rows joined by "," "]"), a row larger than
// that a page of its own.
inline std::vector<size_t> paginate(const std::vector<std::string>& rows, size_t budget = kPageBudget) {
    std::vector<size_t> starts{0};
    size_t size = 2;  // "[]"
    for (size_t i = 0; i < rows.size(); ++i) {
        const size_t add = rows[i].size() + (size > 2 ? 1 : 0);
        if (size > 2 && size + add > budget) {
            starts.push_back(i);
            size = 2 + rows[i].size();
        } else {
            size += add;
        }
    }
    return starts;
}

// One language's blob as a table; nullopt when the blob does not read as one (a row or a text outside it).
inline std::optional<Table> table(const uint8_t* d, size_t n, const Layout& l, size_t budget = kPageBudget) {
    size_t start = 0, count = 0;
    if (!l.valid() || !blob_array(d, n, 0, l.tag_stride, &start, &count) || count > kMaxTexts) return std::nullopt;
    Table t;
    t.rows.reserve(count);
    std::string text;
    for (size_t i = 0; i < count; ++i) {
        const size_t r = start + i * static_cast<size_t>(l.tag_stride);
        const uint32_t id = u32(d + r + l.tag_id);
        const int rc = blob_string(d, n, static_cast<int64_t>(r) + l.tag_text, &text);
        if (rc < 0) {  // inside the blob, but longer than a text Kiln keeps: left out
            ++t.left_out;
            continue;
        }
        if (rc == 0) return std::nullopt;
        if (id == 0) continue;
        std::string row = row_json(id, text);
        if (row.size() + 2 > kMaxPage) {  // escaped past what one page of the Gate can carry
            ++t.left_out;
            continue;
        }
        t.rows.push_back(std::move(row));
    }
    t.count = t.rows.size();
    t.starts = paginate(t.rows, budget);
    return t;
}

// Page `page` of a table as the Gate's list value ("[]" past the last page).
inline std::string page_json(const Table& t, size_t page) {
    if (page >= t.starts.size()) return "[]";
    const size_t end = page + 1 < t.starts.size() ? t.starts[page + 1] : t.rows.size();
    std::string s = "[";
    for (size_t i = t.starts[page]; i < end; ++i) {
        if (i > t.starts[page]) s += ',';
        s += t.rows[i];
    }
    s += ']';
    return s;
}

// localtexts_gate.cpp: registers localTexts with kiln.internal.gate (kiln.content's start; every side: a server's exists only to
// be refused).
void attach();

}  // namespace kc::localtexts
