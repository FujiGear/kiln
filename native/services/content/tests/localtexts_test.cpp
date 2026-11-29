// SPDX-License-Identifier: MIT
// localtexts.h (dev.32 round 3 G3b): the game client's loca tables as the Gate's localTexts pages, over hand-made bytes in
// client 26430625's layout (tools/kfc types: the collection's languages at 0x20, 40-byte languages, 24-byte tags). The rules
// are Kiln.Api's GameTextData's before G3b; the pages are whole rows of at most 60 KiB of JSON.
#include "../localtexts.h"

#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

using namespace kc::localtexts;
using nlohmann::json;

static int g_fail = 0, g_checks = 0;
#define CHECK(c)                                                         \
    do {                                                                 \
        ++g_checks;                                                      \
        if (!(c)) {                                                      \
            ++g_fail;                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);     \
        }                                                                \
    } while (0)

static Layout measured() {
    Layout l;
    l.languages = 0x20, l.language_stride = 40, l.language_value = 0, l.language_data = 8;
    l.tag_stride = 24, l.tag_id = 0, l.tag_text = 4;
    return l;
}

static void put32(std::vector<uint8_t>& b, size_t at, uint32_t v) { std::memcpy(b.data() + at, &v, 4); }

struct Row {
    uint32_t tag;
    std::string text;
    uint32_t len_override = 0;  // a length past the blob
};

// A blob: a BlobArray of 24-byte LocaTagResource rows at 0, the texts after the rows.
static std::vector<uint8_t> blob(const std::vector<Row>& rows) {
    const size_t start = 8, texts = start + 24 * rows.size();
    size_t total = texts;
    for (const Row& r : rows) total += r.text.size();
    std::vector<uint8_t> b(total, 0);
    put32(b, 0, static_cast<uint32_t>(start));
    put32(b, 4, static_cast<uint32_t>(rows.size()));
    size_t at = texts;
    for (size_t i = 0; i < rows.size(); ++i) {
        const size_t r = start + 24 * i;
        put32(b, r, rows[i].tag);
        put32(b, r + 4, static_cast<uint32_t>(at - (r + 4)));
        put32(b, r + 8, rows[i].len_override ? rows[i].len_override : static_cast<uint32_t>(rows[i].text.size()));
        std::memcpy(b.data() + at, rows[i].text.data(), rows[i].text.size());
        at += rows[i].text.size();
    }
    return b;
}

// every page parsed back into tag -> text (a later row of a tag wins, as the managed dictionary did)
static std::map<uint32_t, std::string> all(const Table& t) {
    std::map<uint32_t, std::string> m;
    for (size_t p = 0; p < t.pages(); ++p)
        for (const auto& r : json::parse(page_json(t, p))) m[r["tag"].get<uint32_t>()] = r["text"].get<std::string>();
    return m;
}

static void test_table_rules() {
    std::string nul = "Wood";
    nul.push_back('\0');
    nul.push_back('\0');
    const auto b = blob({{0x10, "<b>Sword</b>"}, {0, "no tag"}, {0x11, nul}, {0x12, ""}, {0x10, "Sword II"}});
    const auto t = table(b.data(), b.size(), measured());
    CHECK(t.has_value());
    CHECK(t->count == 4);  // tag 0 left out; the empty text and the second 0x10 kept
    CHECK(t->pages() == 1);
    const auto m = all(*t);
    CHECK(m.size() == 3);
    CHECK(m.at(0x10) == "Sword II");   // a later row of the same tag wins
    CHECK(m.at(0x11) == "Wood");       // trailing NULs off
    CHECK(m.at(0x12).empty());
    // markup stays (GameTextStore's texts are the game's; GameNames takes it off)
    const auto t2 = table(blob({{7, "<lorename>x</lorename>"}}).data(), blob({{7, "<lorename>x</lorename>"}}).size(), measured());
    CHECK(all(*t2).at(7) == "<lorename>x</lorename>");
}

static void test_refusals() {
    // a text that runs past the blob: no table at all, never one with wrong texts
    auto b = blob({{1, "a"}, {2, "bc"}});
    put32(b, 8 + 24 + 8, 1000);
    CHECK(!table(b.data(), b.size(), measured()).has_value());
    // the row array outside the blob
    auto c = blob({{1, "a"}});
    put32(c, 4, 99);
    CHECK(!table(c.data(), c.size(), measured()).has_value());
    // a text longer than 64 KiB inside the blob: left out, the rest read
    const auto d = blob({{1, std::string(kMaxTextBytes + 1, 'x')}, {2, "ok"}});
    const auto t = table(d.data(), d.size(), measured());
    CHECK(t && t->count == 1 && t->left_out == 1 && all(*t).at(2) == "ok");
    // ... and one longer than 64 KiB that is not inside it: no table
    auto e = blob({{1, "y"}});
    put32(e, 8 + 8, kMaxTextBytes + 5);
    CHECK(!table(e.data(), e.size(), measured()).has_value());
    // an invalid layout, an empty blob
    Layout bad = measured();
    bad.tag_text = 20;  // the text's 8 bytes would leave the 24-byte row
    CHECK(!table(d.data(), d.size(), bad).has_value());
    const auto empty = blob({});
    const auto te = table(empty.data(), empty.size(), measured());
    CHECK(te && te->count == 0 && te->pages() == 1 && page_json(*te, 0) == "[]");
    // a bad UTF-8 byte reads as U+FFFD, as .NET's decoder gave it
    const auto u = blob({{3, std::string("a\xff" "b")}});
    CHECK(all(*table(u.data(), u.size(), measured())).at(3) == "a\xef\xbf\xbd" "b");
}

static void test_pages() {
    // rows whose JSON makes exactly 60 KiB with the brackets and commas: one page; one byte more: two
    const std::string probe = row_json(1, "");
    const size_t per = 1000;  // texts of 1000 - overhead bytes: rows of 1000 bytes of JSON
    std::vector<std::string> rows;
    size_t n = 0, size = 2;
    while (size + per + (n ? 1 : 0) <= kPageBudget - per) {
        rows.push_back(std::string(per, 'r'));
        size += per + (n ? 1 : 0);
        ++n;
    }
    // the last row fills the page to exactly kPageBudget
    const size_t last = kPageBudget - size - (n ? 1 : 0);
    rows.push_back(std::string(last, 'z'));
    size += last + 1;
    CHECK(size == kPageBudget);
    CHECK(paginate(rows).size() == 1);
    rows.back().push_back('z');  // one byte over the split
    const auto two = paginate(rows);
    CHECK(two.size() == 2 && two[1] == rows.size() - 1);

    // the same through a table: a text placed so that its row ends exactly at 60 KiB stays on page 0
    std::vector<Row> rs;
    size_t json_size = 2;
    uint32_t tag = 1;
    while (true) {
        const std::string text(900, 'a' + static_cast<char>(tag % 26));
        const size_t add = row_json(tag, text).size() + (rs.empty() ? 0 : 1);
        if (json_size + add > kPageBudget - 2000) break;
        rs.push_back({tag++, text});
        json_size += add;
    }
    const size_t overhead = row_json(tag, "").size() + 1;  // ,{"tag":n,"text":""}
    rs.push_back({tag, std::string(kPageBudget - json_size - overhead, 'q')});
    rs.push_back({tag + 1, "next page"});
    const auto b = blob(rs);
    const auto t = table(b.data(), b.size(), measured());
    CHECK(t && t->pages() == 2);
    CHECK(page_json(*t, 0).size() == kPageBudget);
    CHECK(json::parse(page_json(*t, 1)).size() == 1 && json::parse(page_json(*t, 1))[0]["text"] == "next page");
    CHECK(all(*t).size() == rs.size());
    CHECK(page_json(*t, 2) == "[]");

    // a row larger than a page is a page of its own; one whose JSON would not fit 64 KiB is left out
    const std::string big(kPageBudget + 100, 'b');
    const std::string quotes(kMaxPage / 2, '"');  // escaped, twice as long: past 64 KiB
    const auto c = blob({{1, "a"}, {2, big}, {3, "c"}, {4, quotes}});
    const auto tc = table(c.data(), c.size(), measured());
    CHECK(tc && tc->count == 3 && tc->left_out == 1 && tc->pages() == 3);
    CHECK(page_json(*tc, 1).size() > kPageBudget && page_json(*tc, 1).size() <= kMaxPage);
    for (size_t p = 0; p < tc->pages(); ++p) CHECK(page_json(*tc, p).size() <= kMaxPage);
    // 10,000 rows of mixed sizes: every page within the budget (no row is larger), every row once
    std::vector<Row> many;
    for (uint32_t i = 1; i <= 10000; ++i) many.push_back({i, std::string(1 + (i * 37) % 300, 'm')});
    const auto mb = blob(many);
    const auto tm = table(mb.data(), mb.size(), measured());
    CHECK(tm && tm->count == 10000);
    size_t rows_seen = 0;
    for (size_t p = 0; p < tm->pages(); ++p) {
        const std::string s = page_json(*tm, p);
        CHECK(s.size() <= kPageBudget);
        rows_seen += json::parse(s).size();
    }
    CHECK(rows_seen == 10000 && all(*tm).size() == 10000);
    (void)probe;
}

static void test_languages_and_keys() {
    std::vector<uint8_t> c(0x20 + 8 + 3 * 40, 0);
    put32(c, 0x20, 8);
    put32(c, 0x24, 3);
    for (int i = 0; i < 3; ++i) {
        put32(c, 0x28 + 40 * i, static_cast<uint32_t>(i * 2));
        c[0x28 + 40 * i + 8] = static_cast<uint8_t>(0xa0 + i);
    }
    const auto l = languages(c.data(), c.size(), measured());
    CHECK(l && l->size() == 3 && (*l)[2].value == 4 && (*l)[1].hash[0] == 0xa1);
    put32(c, 0x24, 4);  // one past the resource
    CHECK(!languages(c.data(), c.size(), measured()).has_value());
    CHECK(language_key("De_De") == "de-de" && language_key("Zh_Tw") == "zh-tw");

    std::string lang;
    uint32_t page = 9;
    CHECK(parse_key("de-de", &lang, &page) && lang == "de-de" && page == 0);
    CHECK(parse_key("pt-br:17", &lang, &page) && lang == "pt-br" && page == 17);
    CHECK(!parse_key("", &lang, &page));
    CHECK(!parse_key("De-De", &lang, &page));
    CHECK(!parse_key("de-de:", &lang, &page));
    CHECK(!parse_key("de-de:x", &lang, &page));
    CHECK(!parse_key("-de", &lang, &page));
    CHECK(!parse_key("de-de:12345678", &lang, &page));
}

int main() {
    test_table_rules();
    test_refusals();
    test_pages();
    test_languages_and_keys();
    std::printf("localtexts-test: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
