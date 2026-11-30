// SPDX-License-Identifier: MIT
// kiln.content registry: the bytes of compact JSON text a value takes, exactly as nlohmann::json::dump() writes it (and the registry
// views' append_json, and a registry's read), counted without writing it, and the budget such counts are charged to.
//
// Codex R4-02/R4-04: a registry view batch's 64 MiB is charged on the text its answer holds, as each value is made (the Kiln values
// the conversion gives, never the game's form they are made from), so an answer that fits is made byte for byte and one that would
// not stops at the value that goes over. A registry's read (stage.cpp, declared.cpp) measures a value's text before it writes it.
#pragma once
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "nlohmann/json.hpp"

namespace kc::registry::text {

// What a read or a conversion may still make: bytes of compact JSON text, each value charged as it is made. over: it stopped because a
// value would take more than is left (the read or conversion then gives nothing more). The default is unbounded.
struct Budget {
    size_t left = SIZE_MAX;
    bool over = false;
    bool take(size_t n) {  // false (and over, nothing left) when n is more than is left
        if (over || n > left) return over = true, left = 0, false;
        left -= n;
        return true;
    }
};

// A string's text: its quotes and each byte as dump writes it (UTF-8 as it is; '"', '\\', \b \f \n \r \t two bytes, any other byte
// below 0x20 six: "\u00XX"). Text that is not UTF-8 makes dump throw; it is counted byte for byte here.
inline size_t string_text(std::string_view s) {
    size_t n = 2;
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        if (c == '"' || c == '\\' || c == '\b' || c == '\f' || c == '\n' || c == '\r' || c == '\t') n += 2;
        else n += c < 0x20 ? 6 : 1;
    }
    return n;
}
// A float's text: dump's shortest digits that read back as d, with ".0" on a whole number ("2.0", "1.5", "1e+20"); not finite: null.
inline size_t float_text(double d) {
    if (!std::isfinite(d)) return 4;
    char b[64];
    return static_cast<size_t>(nlohmann::detail::to_chars(b, b + sizeof b, d) - b);
}
inline size_t int_text(int64_t v) {
    char b[24];
    return static_cast<size_t>(std::to_chars(b, b + sizeof b, v).ptr - b);
}
inline size_t uint_text(uint64_t v) {
    char b[24];
    return static_cast<size_t>(std::to_chars(b, b + sizeof b, v).ptr - b);
}
// A value's text, counted no further than limit (more: limit + 1).
inline size_t value_text(const nlohmann::json& v, size_t limit = SIZE_MAX) {
    using T = nlohmann::json::value_t;
    switch (v.type()) {
        case T::null: return 4;
        case T::boolean: return v.get<bool>() ? 4 : 5;
        case T::number_integer: return int_text(v.get<int64_t>());
        case T::number_unsigned: return uint_text(v.get<uint64_t>());
        case T::number_float: return float_text(v.get<double>());
        case T::string: return string_text(v.get_ref<const std::string&>());
        case T::array:
        case T::object: {
            size_t n = 2 + (v.empty() ? 0 : v.size() - 1);
            for (auto it = v.begin(); it != v.end() && n <= limit; ++it) {
                if (v.is_object()) n += string_text(it.key()) + 1;
                if (n <= limit) n += value_text(*it, limit - n);
            }
            return n > limit ? limit + 1 : n;
        }
        default: return v.dump().size();  // binary: never in these values
    }
}

}  // namespace kc::registry::text
