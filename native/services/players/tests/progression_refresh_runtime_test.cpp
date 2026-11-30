// SPDX-License-Identifier: MIT
// Production refresh glue with host fakes. No Windows/game code is executed; C++ exceptions only model a stage fault.
// SEH itself, native function addresses, actual job scheduling and network/save delivery are not tested here.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "../progression.cpp"

namespace kiln::players {
bool in_game(KilnEntity) { return true; }
}
namespace kiln::gate_players {
void progression_done(KilnOwner, const KilnProgressionRequest&, const KilnProgressionResult&) {}
}

namespace kiln::progression {
namespace {
int pass = 0, fail = 0;
#define CHECK(x) ((x) ? ++pass : (++fail, std::printf("FAIL line %d: %s\n", __LINE__, #x)))
std::vector<std::string> logs;
KilnApi api{};
KilnWorldApi world_api{};
uint32_t wrap_state = KILN_WRAP_PENDING, wrap_disabled = KILN_WRAP_OK;
uint32_t cap_value = 60;
bool fault_iteration = false;
int marks = 0;
int world_token = 0, reg_token = 0, bal_token = 0;
struct LevelBlock {
    uint32_t hash = H_LEVEL;
    uint16_t offset = 8;
    uint8_t flags = 1, count = 2;
    uint32_t level = 50, maximum = 50;
} level_block;
struct ExperienceBlock {
    uint32_t hash = H_EXPERIENCE;
    uint16_t offset = 8;
    uint8_t flags = 1, count = 3;
    uint32_t earned = 2000, pending = 17, need = 100;
} exp_block;
uint64_t iterator[20]{};

void* fake_find(void* out, uint32_t id, void*) {
    static uint8_t info[16];
    const uint32_t hash = id == L.attr_level || id == g_attr_level_max ? H_LEVEL : H_EXPERIENCE;
    const uint16_t slot = id == g_attr_level_max ? 1 : id == L.attr_need ? 2 : 0;
    std::memset(info, 0, sizeof info);
    std::memcpy(info, &hash, 4);
    std::memcpy(info + 12, &slot, 2);
    std::memset(out, 0, 16);
    auto* ptr = info;
    std::memcpy(static_cast<uint8_t*>(out) + 8, &ptr, 8);
    return out;
}
void fake_recompute(void* block, void*) {
    if (block == &level_block) level_block.level = std::min(level_block.level, level_block.maximum);
}
void reset_runtime() {
    logs.clear();
    fault_iteration = false;
    marks = 0;
    for (auto* a : {&g_rstats.characters, &g_rstats.unreachable, &g_rstats.max_written, &g_rstats.need_written, &g_rstats.clamped,
                    &g_rstats.wrap, &g_rstats.program})
        a->store(0);
    for (auto& a : g_rstats.problems) a.store(0);
    g_refresh.reset();
    g_wrap = 1;
    g_wrap_given_up = g_wrap_active_logged = g_parked_logged = false;
    g_wrap_ready = false;
    g_wrap_broken = 0;
    g_wrap_reason = "stage pending";
    wrap_state = KILN_WRAP_PENDING;
    wrap_disabled = KILN_WRAP_OK;
    g_level_ok = g_program_ok = true;
    g_prog = 2;
    g_attr_level_max = 0x638a979a;
    L.attr_level = 0x724bf568;
    L.attr_need = 0x04723f62;
    F.attr_find = &fake_find;
    F.level_cap = +[](void*) { return cap_value; };
    F.per_level = +[](void*) { return 2u; };
    F.xp_for_level = +[](uint32_t lv, void*) { return lv * 2; };
    F.recompute = F.recompute_need = &fake_recompute;
    level_block = LevelBlock{};
    exp_block = ExperienceBlock{};
    cap_value = 60;
    s_level = 1, s_exp = 7, s_reg = 13, s_bal = 14;
    std::memset(iterator, 0, sizeof iterator);
    iterator[s_level] = reinterpret_cast<uintptr_t>(&level_block);
    iterator[s_exp] = reinterpret_cast<uintptr_t>(&exp_block);
    iterator[s_level + 5] = iterator[s_exp + 5] = 1;
    iterator[s_reg] = reinterpret_cast<uintptr_t>(&reg_token);
    iterator[s_bal] = reinterpret_cast<uintptr_t>(&bal_token);
    api = {};
    api.log = +[](KilnOwner, int32_t, KilnStr s) { logs.emplace_back(s.ptr, s.len); };
    api.on_tick_thread = +[] { return true; };
    api.server_world = +[] { return reinterpret_cast<uintptr_t>(&world_token); };
    api.singleton = +[](uintptr_t, KilnStr) { return reinterpret_cast<uintptr_t>(&bal_token); };
    world_api = {};
    world_api.header.size = sizeof world_api;
    world_api.program_info = +[](KilnHandle, KilnProgramInfo* out) -> KilnResult { out->state = KILN_PROGRAM_ACTIVE; return KILN_OK; };
    world_api.game_wrap_info = +[](KilnHandle, KilnGameWrapInfo* out) -> KilnResult {
        out->state = wrap_state;
        out->disabled = wrap_disabled;
        return KILN_OK;
    };
    world_api.mark_written = +[](KilnProgramCtx*, const uint64_t*) { ++marks; };
    world_api.game_program_unwrap = +[](KilnHandle) -> KilnResult { return KILN_OK; };
    w_level = 0, w_exp = 1, w_reg = 0, w_bal = 1;
    world_api.game_slice_iterate = +[](KilnGameSlice*, KilnSliceEntityFn each, void* user) -> KilnResult {
        if (fault_iteration) throw 1;  // kiln.world catches this outside refresh_stage, just as its SEH guard does
        each(iterator, 0, 1, user);
        return KILN_OK;
    };
    world_api.game_slice_slot = +[](KilnGameSlice*, const uint64_t*, int32_t list, int32_t i, uint32_t* n, uint8_t* writable) -> void* {
        *writable = list == KILN_GAME_LIST_WRITE;
        *n = list == KILN_GAME_LIST_WRITE ? (i == w_level ? 16 : 20) : 0;
        if (list == KILN_GAME_LIST_WRITE) return i == w_level ? static_cast<void*>(&level_block) : &exp_block;
        return i == w_reg ? &reg_token : &bal_token;
    };
    world_api.game_slice_mark = +[](KilnGameSlice*, const uint64_t*, int32_t, int32_t) -> KilnResult { ++marks; return KILN_OK; };
    g_api = &api;
    W = &world_api;
    g_caps = nullptr;
}
int fallback_notes() {
    return static_cast<int>(std::count_if(logs.begin(), logs.end(), [](const auto& s) {
        return s.find("level cap refresh runs one step late (wrap unavailable: ") != std::string::npos;
    }));
}
void late_batch_logs_fallback() {
    reset_runtime();
    live_balance_pre();  // players' Pre has already run; the stage is still pending
    progression_balance_changed();  // a later tick callback applies the batch
    prog_each(nullptr, iterator, 1, nullptr);
    CHECK(level_block.maximum == 60 && exp_block.earned == 2000 && exp_block.pending == 17);
    live_balance_pre();  // the completed program revision is settled here
    CHECK(fallback_notes() == 1);
    progression_balance_changed();
    prog_each(nullptr, iterator, 1, nullptr);
    live_balance_pre();
    CHECK(fallback_notes() == 1);  // not again in this world
    g_refresh.reset();
    progression_balance_changed();
    prog_each(nullptr, iterator, 1, nullptr);
    live_balance_pre();
    CHECK(fallback_notes() == 2);  // a new world's first fallback says so again
}
void fault_after_an_earlier_slice_keeps_the_revision(uint32_t disabled) {
    reset_runtime();
    wrap_state = KILN_WRAP_ACTIVE;
    live_balance_pre();
    progression_balance_changed();
    KilnGameSlice slice{};
    slice.world_kind = KILN_WORLD_SERVER;
    slice.count = 1;
    refresh_stage(&slice, nullptr);  // the first slice completes, recording ran_wrap_
    CHECK(level_block.maximum == 60 && g_refresh.wrap_pending() != 0);
    level_block = LevelBlock{};  // a second slice's character still has the old maximum
    fault_iteration = true;
    try {
        refresh_stage(&slice, nullptr);
    } catch (...) {
        wrap_disabled = disabled;  // kiln.world disables a faulting or over-budget stage outside the callback
    }
    live_balance_pre();
    CHECK(g_refresh.program_pending() != 0 && g_refresh.wrap_pending() == 0);
    prog_each(nullptr, iterator, 2, nullptr);
    CHECK(level_block.maximum == 60);  // the failed slice's character must still get its refresh
    CHECK(fallback_notes() == 1);
}
void production_wrap_and_program_do_not_both_refresh() {
    reset_runtime();
    wrap_state = KILN_WRAP_ACTIVE;
    live_balance_pre();
    progression_balance_changed();
    KilnGameSlice slice{};
    slice.world_kind = KILN_WORLD_SERVER;
    slice.count = 1;
    refresh_stage(&slice, nullptr);
    CHECK(level_block.maximum == 60 && marks == 1);  // already corrected before the original update can run
    CHECK(exp_block.earned == 2000 && exp_block.pending == 17 && exp_block.need == 100);
    // Model only the original's increment/subtraction. The callback itself above is production, not the pure test's model.
    level_block.level = std::min(level_block.level + 1, level_block.maximum);
    exp_block.earned -= exp_block.need;
    prog_each(nullptr, iterator, 1, nullptr);
    CHECK(level_block.level == 51 && exp_block.earned == 1900 && marks == 1 && g_rstats.characters == 1);
    live_balance_pre();
    CHECK(g_refresh.wrap_pending() == 0 && fallback_notes() == 0);
    world_api.game_slice_iterate = nullptr;  // an idle stage must not even try to enumerate
    refresh_stage(nullptr, nullptr);
    CHECK(marks == 1);
}
void refused_and_pending_stages_use_the_program() {
    for (uint32_t state : {KILN_WRAP_PENDING, KILN_WRAP_REFUSED, KILN_WRAP_REMOVED}) {
        reset_runtime();
        wrap_state = state;
        g_refresh.arm(true, true);  // a notification before this Pre saw the old readiness
        live_balance_pre();
        CHECK(g_refresh.wrap_pending() == 0 && g_refresh.program_pending() != 0);
        CHECK(fallback_notes() == 1);
        prog_each(nullptr, iterator, 1, nullptr);
        CHECK(level_block.maximum == 60 && marks == 1);
    }
}
}  // namespace
int runtime_tests() {
    late_batch_logs_fallback();
    fault_after_an_earlier_slice_keeps_the_revision(KILN_WRAP_FAULT);
    fault_after_an_earlier_slice_keeps_the_revision(KILN_WRAP_BUDGET);
    production_wrap_and_program_do_not_both_refresh();
    refused_and_pending_stages_use_the_program();
    std::printf("progression_refresh_runtime_test: %d PASS, %d FAIL\n", pass, fail);
    return fail ? 1 : 0;
}
}  // namespace kiln::progression
int main() { return kiln::progression::runtime_tests(); }
