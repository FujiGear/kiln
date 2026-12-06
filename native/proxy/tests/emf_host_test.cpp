// SPDX-License-Identifier: MIT
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <cwchar>
static std::string bytes;
static unsigned exports;
enum { kAccept, kSystem, kKiln, kNotDll, kShroudForge, kEmf = 8 };
struct FileView { const unsigned char* bytes; size_t size; };
static bool view_open(const wchar_t*, FileView* v) { *v = {reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size()}; return true; }
static void view_close(FileView*) {}
static const char* symbol = "";
static bool contains(const unsigned char* b, size_t n, const void* p, size_t m) {
    return std::string(reinterpret_cast<const char*>(b), n).find(std::string(static_cast<const char*>(p), m)) != std::string::npos;
}
[[maybe_unused]] static bool wieq(const wchar_t* a, const wchar_t* b) { return wcscasecmp(a, b) == 0; }
#include "classify.inc"
int main() {
    for (unsigned flag : {2u, 6u}) { // includes EMF's ShroudForge chain-host export
        bytes.assign(128, '\0'); exports = flag;
        assert(classify(L"renamed.dll") != kAccept);
    }
    exports = 0; bytes = std::string(128, '\0') + "EMF-LOADER-7d3c9f";
    assert(classify(L"unknown-dinput8.dll") != kAccept);
    bytes.assign(128, '\0');
    assert(classify(L"C:\\game\\emf\\EMF_CORE.DLL") != kAccept);
    assert(classify(L"emf_core.dll") != kAccept);
    assert(classify(L"other.dll") == kAccept);
    symbol = "emf_core_start";
    assert(classify(L"renamed-core.dll") == kEmf);
    symbol = "emf_mod_load";
    bytes += "emf_loader_identity"; // mentioning the loader is not exporting its identity
    assert(classify(L"emf-dinput8.dll") == kAccept);
    exports = 1; assert(classify(L"kiln.dll") == kKiln);
    std::puts("EMF no-chain classification: 9 checks passed");
}
