// SPDX-License-Identifier: MIT
// kiln.ui: the mod authors' setting for Dear ImGui errors in kiln.json (ui.cpp reads it once at start; imgui_errors.h;
// host test tests/imgui_errors_test.sh). No windows.h. Since 0.2.0-dev.32.17.
//
//   "ui": { "imguiErrors": "log" }    the default: each error is one kiln.log line the first time, nothing on the screen
//   "ui": { "imguiErrors": "show" }   also Dear ImGui's own error tooltip over the game, as up to 0.2.0-dev.32.16
//   "ui": { "imguiErrors": "break" }  "show", and a breakpoint at each newly logged error while a debugger is attached
//
// KILN_IMGUI_ERRORS (log, show or break), where it is set to one of them, wins.
#pragma once
#include <string>
#include <string_view>

#include "imgui_errors.h"
#include "nlohmann/json.hpp"

namespace kui {

// "log", "show" or "break" -> its mode; anything else (the values are exact: "Show", true and 1 are not "show") -> false.
inline bool imgui_errors_mode_of(std::string_view value, imerr::Mode& out) {
    if (value == "log") out = imerr::Mode::Log;
    else if (value == "show") out = imerr::Mode::Show;
    else if (value == "break") out = imerr::Mode::Break;
    else return false;
    return true;
}

// kiln.json's text (and KILN_IMGUI_ERRORS's value, nullptr when it is not set) -> the mode: the variable's when it is
// one of the values, else the "ui" section's "imguiErrors" when it is one, else Mode::Log (a file, section or key that
// is missing, not readable or not one of them). Comments allowed, as the core reads kiln.json.
inline imerr::Mode imgui_errors_setting(std::string_view kiln_json, const char* env = nullptr) {
    imerr::Mode m = imerr::Mode::Log;
    if (env && imgui_errors_mode_of(env, m)) return m;
    try {
        const auto doc = nlohmann::json::parse(kiln_json.begin(), kiln_json.end(), nullptr, false, true);
        if (!doc.is_object()) return imerr::Mode::Log;
        const auto ui = doc.find("ui");
        if (ui == doc.end() || !ui->is_object()) return imerr::Mode::Log;
        const auto v = ui->find("imguiErrors");
        if (v == ui->end() || !v->is_string()) return imerr::Mode::Log;
        if (imgui_errors_mode_of(v->get_ref<const std::string&>(), m)) return m;
    } catch (...) {
    }
    return imerr::Mode::Log;
}

}  // namespace kui
