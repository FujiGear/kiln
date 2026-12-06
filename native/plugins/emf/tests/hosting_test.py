# SPDX-License-Identifier: MIT
# Run the production ownership decision with an already-present EMF loader/core.
from pathlib import Path
import subprocess
import sys
src, out = map(Path, sys.argv[1:])
s = (src / "plugin.cpp").read_text()
a = s.index('    // 1. ')
b = s.index('    // services ', a)
body = s[a:b]
test = r'''
#include <cassert>
#include <string>
#include <cstdint>
[[maybe_unused]] static int hosted, notes;
[[maybe_unused]] static std::string g_stepped_aside;
[[maybe_unused]] static uint64_t g_owner, g_aside_tick;
enum { KILN_LOG_WARN, KILN_TICK_PRE };
struct Api { template<class... T> void subscribe_tick(T...) {} } api;
[[maybe_unused]] static Api* g_api = &api;
[[maybe_unused]] static void on_aside_pre() {}
[[maybe_unused]] static void aside_mods() {}
[[maybe_unused]] static void write_status() {}
[[maybe_unused]] static void logf(int, const char*, ...) {}
static std::string emf_in_process() { return "EMF's core is loaded"; }
static bool note_chain_lists() { ++notes; return true; }
static void ready() {
''' + body + r'''
    ++hosted;
}
int main() { ready(); assert(hosted == 1); assert(notes == 1); }
'''
f = out / "hosting_test.cpp"
f.write_text(test)
subprocess.run(["clang++", "-std=c++20", "-Wall", "-Wextra", "-Werror", str(f), "-o", str(out / "hosting_test")], check=True)
subprocess.run([str(out / "hosting_test")], check=True)
print("EMF host ownership: 2 checks passed")

# Exercise the actual status-row reason expression and unsupported-call bookkeeping.
import re
util = (src / "util.cpp").read_text()
a = util.index('std::string unsupported_reason(std::string_view id) {')
b = util.index('std::string unsupported_json() {', a)
expr = re.search(r'\{"reason", (.+)\},', s := (src / "plugin.cpp").read_text()).group(1)
code = """#include <cassert>
#include <map>
#include <mutex>
#include <set>
#include <string>
std::mutex g_once_mutex;
std::map<std::string, std::set<std::string>> g_unsupported;
""" + util[a:b] + """
int main() {
 struct Mod { std::string id, reason; } mod{"pet", ""}; auto* m = &mod;
 g_unsupported["path_find"].insert("pet");
 std::string reason = """ + expr + """;
 assert(reason == "Some features are not available on Kiln yet: path_find");
 assert(unsupported_reason("another").empty());
 mod.reason = "needs dependency";
 assert((""" + expr + """) == mod.reason);
}
"""
f = out / "unsupported_test.cpp"
f.write_text(code)
subprocess.run(["clang++", "-std=c++20", "-Wall", "-Wextra", "-Werror", str(f), "-o", str(out / "unsupported_test")], check=True)
subprocess.run([str(out / "unsupported_test")], check=True)
print("EMF per-mod unavailable reason: 3 checks passed")

# Notification discovery must include a play-once chain and UTF-16 loader markers/INI files.
a = s.index('bool is_emf_loader_file(')
b = s.index('// ---------------------------------------------------------------------------------------------- ticks', a)
code = r'''
#include <algorithm>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <string>
struct { std::filesystem::path game, kiln; } P;
enum { KILN_LOG_WARN, KILN_LOG_INFO };
void logf(int, const char*, ...) {}
std::string lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
std::wstring to_wide(std::string s) { std::replace(s.begin(), s.end(), '\\', '/'); return {s.begin(), s.end()}; }
std::string to_utf8(const std::wstring& s) { return {s.begin(), s.end()}; }
std::string path_utf8(const std::filesystem::path& p) { return p.string(); }
bool read_file(const std::filesystem::path& p, std::string* s) {
 std::ifstream f(p, std::ios::binary); if (!f) return false;
 s->assign(std::istreambuf_iterator<char>(f), {}); return true;
}
''' + s[a:b] + r'''
int main(int, char** argv) { P.game = argv[1]; P.kiln = P.game / "kiln"; assert(note_chain_lists()); }
'''
f = out / "notice_test.cpp"
f.write_text(code)
subprocess.run(["clang++", "-std=c++20", "-Wall", "-Wextra", "-Werror", str(f), "-o", str(out / "notice_test")], check=True)
for name, ini in [("once", "kiln/chain/once.ini"), ("utf16", "kiln/chain.ini")]:
    root = out / ("notice-" + name)
    (root / "kiln/chain").mkdir(parents=True, exist_ok=True)
    text = "[chain]\n..\\special.dll\n"
    (root / ini).write_bytes(text.encode("utf-16") if name == "utf16" else text.encode())
    (root / "special.dll").write_bytes("EMF-LOADER-7d3c9f".encode("utf-16-le") if name == "utf16" else b"emf_loader_identity")
    subprocess.run([str(out / "notice_test"), str(root)], check=True)
print("EMF loader notice discovery: 2 checks passed")
