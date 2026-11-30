// SPDX-License-Identifier: MIT
// The Native tier through the Gate (dev.32 round 3, lane G5a; DESIGN 5.1, owner decision D7): kiln.hooks' memory members
// (read, write, patch, unpatch, write_owned, read_owned) and KilnApi's advanced members (symbol, constant, singleton,
// server_world) answer through kiln.gate's raw tier, and this file is that tier's back-end.
// gate: binder raw (the Native tier's back-end of kiln.gate: classification, symbols, guarded reads, writes and patches)
//
// The back-end (KilnGateRawBackend, registered with kiln.internal.gate register_raw as "kiln.hooks"):
//  - classify: the game exe's sections (code, read-only data, data), Kiln's own images (kiln-core.dll, kiln-*.dll) and
//    other modules' images (a cached, sorted module table: no system call for an address it knows; a module is forgotten
//    when it unloads, raw_read_path.h ModuleTable: module-unload), committed private
//    and mapped memory (game data; executable memory outside any module is "another module's"), and unmapped, no-access
//    and guard pages. A range across several classes takes the most restrictive one. Memory outside the images is asked
//    about at every call, page by page (QueryWorkingSetEx; VirtualQuery for a page outside the working set: fix-read-perf,
//    raw_read_path.h classify_live);
//  - resolve: "sym:<sigdb name>[+|-<offset>]:<bytes>" through sigdb (Kiln's definitions, then the mod fragment the name's
//    "<modid>/" prefix names). A game path ("game:<view>/<id>/<member path>") is a definitions edit, the registry IR's raw
//    form (kiln.content), never an address here: NOT_FOUND;
//  - read, write, patch, unpatch: kiln.hooks' own bodies (hooks.cpp): SEH-guarded, the code lock, protected engine ranges
//    refused. A patch made through the Gate is restored when its owner retires (the core reports it restored then);
//  - covered: the Kiln field whose memory holds the range. No binder declares its fields' memory to the Native tier yet,
//    so it answers 0 (a seam for the binder lanes: their fields' address ranges).
//
// The front-ends (NativeTier, hooks_internal.h; old members keep their signatures and results):
//  - write (the old one, no owner) lands now, as before the Gate, and is recorded with kiln.gate note_raw as a raw entry of
//    the module that called it ("hooks:<dll>", kept when that module goes: nothing to revert for an ownerless write);
//    write_owned: a generation-0 owner's lands now too, recorded as that owner's (reverted when it goes); a generation-1
//    owner's is kiln.gate's RAW_WRITE (NOW on the raw world's thread, else queued);
//  - read (the old one): a guarded copy as before, counted per calling module (no owner to budget; through raw_read it
//    cost about 18 times as much); read_owned: kiln.gate raw_read under the owner (classified, budgeted);
//  - patch: lands now (as before), recorded as the owner's raw patch; unpatch, revoke and revoke_owner close it;
//  - Kiln's own binder code (kiln-core.dll and the kiln/services DLLs of this build, told by api.cpp's loader) keeps the
//    plain bodies: its reads and writes are binder access, not mods' raw entries. Plugins, native mods and hosted loaders'
//    DLLs are callers like any other, whatever their file name;
//  - without kiln.gate (an early plugin before the services start, safe idle, a build without the Gate) every member
//    is what it was before the Gate.
// KilnApi symbol/constant/singleton/server_world/world and kiln.client's client_world are counted per calling module the
// same way (no game memory is read there: they hand out an address). hooks.json gains a "nativeTier" section with the
// callers and their counts.
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "../common.h"
#include "../image.h"
#include "../log.h"
#include "../registry.h"
#include "../sigdb.h"
#include "../tick.h"
#include "../worldinfo.h"
#include "gate_host.h"
#include "hooks_internal.h"
#include "hooks_modules.h"
#include "raw_read_path.h"
#include "nlohmann/json.hpp"
#include "services/kiln_hooks.h"

namespace kiln::hooks {
namespace {

// ---- classification -------------------------------------------------------------------------------------------------
struct Range {
    uintptr_t lo = 0, hi = 0;
    uint32_t cls = KILN_GATE_RAW_UNKNOWN;
};
struct Module {
    uintptr_t lo = 0, hi = 0;  // the image
    bool exe = false;
    bool kiln = false;         // Kiln's image: kiln-core.dll, a kiln/services DLL of this build, a kiln-*.dll
    std::string file;          // lower-case file name
};

// the module table (raw_read_path.h ModuleTable): never destroyed, the loader may tell it about an unload until the end
ModuleTable<Module>& g_table = *new ModuleTable<Module>;
std::vector<Range> g_exe;          // the game exe's header and sections, sorted
std::once_flag g_exe_once;
std::once_flag g_self_once;
HMODULE g_self_module = nullptr;   // kiln-core.dll (this module): self() below
std::mutex g_own_mu;
std::vector<uintptr_t> g_own;      // kiln/services DLLs of this build (api.cpp load_one: native_own_module)

// Kiln's own binder code: kiln-core.dll and the kiln/services DLLs of this build. Their kiln.hooks reads and writes are
// binder access, not raw entries. A plugin, a native mod or a hosted loader's DLL is never "own", whatever its name.
HMODULE self();
bool own_code(uintptr_t module_base) {
    if (module_base == reinterpret_cast<uintptr_t>(self())) return true;
    std::lock_guard l(g_own_mu);
    return std::find(g_own.begin(), g_own.end(), module_base) != g_own.end();
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>((c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c);
    return s;
}

std::string file_of(HMODULE h) {
    wchar_t path[MAX_PATH];
    const DWORD n = GetModuleFileNameW(h, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return {};
    std::wstring w(path, n);
    const size_t slash = w.find_last_of(L"\\/");
    if (slash != std::wstring::npos) w.erase(0, slash + 1);
    return lower(to_utf8(w));
}

HMODULE self() {
    std::call_once(g_self_once, [] {
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&own_code), &g_self_module);
    });
    return g_self_module;
}

// SizeOfImage from a module's PE header (0 when it cannot be read)
size_t image_size(uintptr_t base) {
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    if (!copy_bytes(&dos, base, sizeof dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 || dos.e_lfanew > 4096)
        return 0;
    if (!copy_bytes(&nt, base + static_cast<uintptr_t>(dos.e_lfanew), sizeof nt) || nt.Signature != IMAGE_NT_SIGNATURE) return 0;
    return nt.OptionalHeader.SizeOfImage;
}

void load_exe_sections() {
    const uintptr_t base = image().base;
    if (!base || !image().size) return;
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    if (!copy_bytes(&dos, base, sizeof dos) || dos.e_lfanew <= 0 || dos.e_lfanew > 4096 ||
        !copy_bytes(&nt, base + static_cast<uintptr_t>(dos.e_lfanew), sizeof nt) || nt.Signature != IMAGE_NT_SIGNATURE)
        return;
    const uint32_t align = nt.OptionalHeader.SectionAlignment ? nt.OptionalHeader.SectionAlignment : 4096;
    const uintptr_t first = base + static_cast<uintptr_t>(dos.e_lfanew) + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) +
                            nt.FileHeader.SizeOfOptionalHeader;
    std::vector<Range> out;
    uintptr_t header_end = base + image().size;
    for (uint32_t i = 0; i < nt.FileHeader.NumberOfSections && i < 96; ++i) {
        IMAGE_SECTION_HEADER sh{};
        if (!copy_bytes(&sh, first + i * sizeof sh, sizeof sh)) break;
        const size_t vs = std::max<size_t>(sh.Misc.VirtualSize, sh.SizeOfRawData);
        if (!vs) continue;
        Range r;
        r.lo = base + sh.VirtualAddress;
        r.hi = r.lo + ((vs + align - 1) / align) * align;
        r.cls = (sh.Characteristics & IMAGE_SCN_MEM_EXECUTE) ? KILN_GATE_RAW_GAME_CODE
                : (sh.Characteristics & IMAGE_SCN_MEM_WRITE) ? KILN_GATE_RAW_GAME_DATA
                                                               : KILN_GATE_RAW_GAME_RDATA;
        header_end = std::min(header_end, r.lo);
        out.push_back(r);
    }
    out.push_back(Range{base, header_end, KILN_GATE_RAW_GAME_RDATA});  // the headers
    std::sort(out.begin(), out.end(), [](const Range& a, const Range& b) { return a.lo < b.lo; });
    g_exe = std::move(out);
}

// the cached module whose image holds `a`: no system call and no copy of its name (fix-step-perf: the per-read path)
bool cached_module(uintptr_t a, uintptr_t* lo, uintptr_t* hi, bool* kiln) {
    return g_table.find(a, [&](const Module& m) { *lo = m.lo, *hi = m.hi, *kiln = m.kiln; });
}

// the image holding `a` as the system tells it now (VirtualQuery, the header's SizeOfImage, the loader's file name); false:
// `a` is in no image whose header reads. Called outside the table's lock (GetModuleFileNameW takes the loader's)
bool image_module(uintptr_t a, Module* out) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(a), &mbi, sizeof mbi) || mbi.State != MEM_COMMIT || mbi.Type != MEM_IMAGE)
        return false;
    Module m;
    m.lo = reinterpret_cast<uintptr_t>(mbi.AllocationBase);
    const size_t size = image_size(m.lo);
    if (!size || a >= m.lo + size) return false;
    m.hi = m.lo + size;
    const HMODULE h = reinterpret_cast<HMODULE>(mbi.AllocationBase);
    m.file = file_of(h);
    m.exe = m.lo == image().base;
    m.kiln = h == self() || modules::kiln_own_name(m.file) || own_code(m.lo);
    *out = std::move(m);
    return true;
}

// the module whose image holds `a`: the table's, else the system's now, kept in the table unless the table refuses it (an
// unload tombstoned its range, or a module loaded or went meanwhile: raw_read_path.h module_lookup); false: no module's.
// *kept: whether the table keeps it
bool module_at(uintptr_t a, Module* out, bool* kept = nullptr) {
    bool k = false;
    const bool found = module_lookup(g_table, a, out, &k, image_module);
    if (kept) *kept = k;
    return found;
}

// ---- module loads and unloads (fix-read-perf, module-unload) -------------------------------------------------------------
// The loader tells every load and unload (LdrRegisterDllNotification): an unloaded module leaves the table, with a
// tombstone over its image until a module loads there (the notification comes before the unmap: a lookup in between must
// not add it again), and the table's generation moves. What a thread remembers about memory outside the modules (the
// region types below, module_caller's memory) is dropped then, as an image can take addresses that were something else.
// The generation is 0 while the loader does not tell (nothing outside the modules is remembered then).
std::atomic<bool> g_module_watch{false};

// LDR_DLL_LOADED_NOTIFICATION_DATA and LDR_DLL_UNLOADED_NOTIFICATION_DATA (one layout)
struct DllNotice {
    ULONG flags;
    const void* full_name;  // PCUNICODE_STRING
    const void* base_name;
    void* base;             // DllBase
    ULONG size;             // SizeOfImage
};

// whether an image is still mapped at a tombstone's base (its unmap still to come): one VirtualQuery, which takes no lock of
// the loader's and allocates nothing; asked only when every tombstone slot is in use
bool image_mapped_at(uintptr_t base) {
    MEMORY_BASIC_INFORMATION mbi{};
    return VirtualQuery(reinterpret_cast<const void*>(base), &mbi, sizeof mbi) && mbi.State != MEM_FREE && mbi.Type == MEM_IMAGE;
}

// with the loader's lock held: only the table's lock is taken (nothing under it calls into the loader), nothing allocated
void CALLBACK on_module_change(ULONG reason, const void* data, void*) {
    const auto* d = static_cast<const DllNotice*>(data);
    g_table.note(reason, d ? reinterpret_cast<uintptr_t>(d->base) : 0, d ? d->size : 0, image_mapped_at);
}

// once, outside every lock of this file (the loader takes its own lock to register)
void watch_modules() {
    static std::atomic<bool> asked{false};
    if (asked.load(std::memory_order_acquire) || asked.exchange(true)) return;
    using Callback = void(CALLBACK*)(ULONG, const void*, void*);
    using Register = LONG(NTAPI*)(ULONG, Callback, void*, void**);
    const auto reg = reinterpret_cast<Register>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification"));
    static void* cookie = nullptr;  // kept: kiln-core is never unloaded
    if (reg && reg(0, &on_module_change, nullptr, &cookie) >= 0) g_module_watch.store(true, std::memory_order_release);
    else KLOG_W("hooks: no module load notifications: the Native tier asks the system about memory outside the modules more often");
}

uint64_t module_gen() { return g_module_watch.load(std::memory_order_acquire) ? g_table.gen() : 0; }

// ---- the page check (fix-read-perf, raw_read_path.h classify_live) ---------------------------------------------------------
using NtQueryVm = LONG(NTAPI*)(HANDLE, PVOID, ULONG, PVOID, SIZE_T, PSIZE_T);
constexpr ULONG kMemoryWorkingSetExInformation = 4;
struct WorkingSetEx {  // PSAPI_WORKING_SET_EX_INFORMATION
    void* address;
    ULONG_PTR flags;   // Valid:1, ShareCount:3, Win32Protection:11, Shared:1, ...
};

NtQueryVm nt_query_vm() {
    static const NtQueryVm f = reinterpret_cast<NtQueryVm>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryVirtualMemory"));
    return f;
}

// QueryWorkingSetEx for `count` pages from `first`, one system call: ~0.28 µs on Windows for any region size (VirtualQuery
// walks the region: 0.55 ms at the start of a 344 MB one); ~2 µs under Wine (one pread of /proc/self/pagemap)
bool pages_now(uintptr_t first, size_t count, PageNow* out) {
    const NtQueryVm q = nt_query_vm();
    if (!q || !count || count > kPageBatch) return false;
    WorkingSetEx w[kPageBatch];
    for (size_t i = 0; i < count; ++i) w[i] = WorkingSetEx{reinterpret_cast<void*>(first + i * kPageSize), 0};
    if (q(GetCurrentProcess(), nullptr, kMemoryWorkingSetExInformation, w, count * sizeof w[0], nullptr) < 0) return false;
    for (size_t i = 0; i < count; ++i) {
        const ULONG_PTR f = w[i].flags;
        out[i] = PageNow{(f & 1) != 0, static_cast<uint32_t>((f >> 4) & 0x7FF), ((f >> 15) & 1) != 0};
    }
    return true;
}

// whether `a` is in an image now (MemoryImageInformation: ~0.19 µs on Windows for any region size, no walk; success with a
// null ImageBase outside every image); true when it cannot tell (free memory, an older system), and classify_live asks
// VirtualQuery then. Asked only for a shared page of private memory (review: Windows' page combining)
bool image_now(uintptr_t a) {
    struct ImageInfo {  // MEMORY_IMAGE_INFORMATION
        void* base;
        SIZE_T size;
        ULONG flags;
    } info{};
    constexpr ULONG kMemoryImageInformation = 6;
    const NtQueryVm q = nt_query_vm();
    return !q || q(GetCurrentProcess(), reinterpret_cast<PVOID>(a), kMemoryImageInformation, &info, sizeof info, nullptr) < 0 || info.base;
}

// Under Wine VirtualQuery walks a byte per page (8 at a time: ~10 µs at the start of a 344 MB region) and its
// QueryWorkingSetEx costs about two VirtualQuery calls of a short run: a run shorter than this is asked of VirtualQuery
uintptr_t query_below() {
    static const uintptr_t below = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") ? uintptr_t{32} << 20 : 0;
    return below;
}

// the class of the region holding `a` (not the exe's, not a cached module's) from one VirtualQuery: [*lo, *hi) its region;
// *q: the allocation it is in when that is not an image (RegionTypes). The page's protection first, an image's too
// (review-mu: an image the table refused, one that is unloading, answered to its SizeOfImage whatever its pages were)
uint32_t classify_queried(uintptr_t a, uintptr_t* lo, uintptr_t* hi, Queried* q) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(a), &mbi, sizeof mbi)) return *lo = a, *hi = a + 4096, KILN_GATE_RAW_UNMAPPED;
    *lo = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
    *hi = *lo + mbi.RegionSize;
    if (*hi <= a) *hi = a + 1;
    if (mbi.State != MEM_FREE && (mbi.Type == MEM_PRIVATE || mbi.Type == MEM_MAPPED)) {
        q->alloc = reinterpret_cast<uintptr_t>(mbi.AllocationBase);
        q->kind = mbi.Type == MEM_PRIVATE ? RegionKind::private_memory : RegionKind::mapped;
    }
    if (mbi.State != MEM_COMMIT || !mbi.Protect || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return KILN_GATE_RAW_UNMAPPED;
    if (mbi.Type == MEM_IMAGE) {
        Module m;
        bool kept = false;
        if (module_at(a, &m, &kept)) {
            // kept: the table's answer, its whole image (as at its next read). Refused (it is unloading: a tombstone, or a
            // module loaded or went meanwhile): only this readable run of it, as asked now; another page may be a guard
            if (kept) *lo = m.lo, *hi = m.hi;
            else *hi = std::min(*hi, m.hi);
            return m.kiln ? KILN_GATE_RAW_KILN_IMAGE : KILN_GATE_RAW_OTHER_IMAGE;
        }
        return KILN_GATE_RAW_OTHER_IMAGE;  // an image module_at could not read the header of
    }
    if (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))
        return KILN_GATE_RAW_OTHER_IMAGE;  // code outside any module (JIT, trampolines): nobody's game data
    return KILN_GATE_RAW_GAME_DATA;        // the heap, resource memory, ECS chunks, mapped views
}

// the class of the region `a` starts and where that region ends (`stop`: the end of the span asked about)
uint32_t classify_one(uintptr_t a, uintptr_t stop, uintptr_t* end) {
    const uintptr_t base = image().base;
    if (base && a >= base && a < base + image().size) {
        std::call_once(g_exe_once, load_exe_sections);
        for (const Range& r : g_exe)
            if (a >= r.lo && a < r.hi) return *end = r.hi, r.cls;
        return *end = a + 1, KILN_GATE_RAW_GAME_RDATA;  // between sections: padding of the image
    }
    // A module's image from the table (an unloaded module's addresses are not there any more: module-unload), else asked at
    // the time of the call, never remembered between reads (Codex R2-01: the page may be a guard page, no-access or
    // decommitted by the next read). fix-read-perf: QueryWorkingSetEx on the pages the read touches, not VirtualQuery's
    // walk of the whole region; VirtualQuery when a page is not in the working set (raw_read_path.h classify_live)
    thread_local RegionTypes<16> t_types;
    watch_modules();
    return classify_outside(a, stop, end, g_table, t_types, module_gen(), query_below(), pages_now, classify_queried, image_now);
}

}  // namespace

uint32_t raw_classify(uintptr_t a, size_t n) {
    const uintptr_t stop = a + n;
    return classify_span(a, n, [stop](uintptr_t cur, uintptr_t* end) { return classify_one(cur, stop, end); });
}

size_t module_tombstones() { return g_table.tombstones(); }

// "sym:<name>[+|-<offset>]:<bytes>" -> address and length
bool raw_symbol_ref(std::string_view ref, uintptr_t* address, size_t* n) {
    if (ref.rfind("sym:", 0) != 0) return false;
    std::string_view r = ref.substr(4);
    const size_t colon = r.rfind(':');
    if (colon == std::string_view::npos || colon == 0) return false;
    const std::string count(r.substr(colon + 1));
    r = r.substr(0, colon);
    size_t at = r.find_last_of("+-");
    int64_t off = 0;
    if (at != std::string_view::npos && at > 0 && at + 1 < r.size()) {
        const std::string o(r.substr(at + 1));
        char* e = nullptr;
        const unsigned long long v = std::strtoull(o.c_str(), &e, 0);
        if (!e || *e) at = std::string_view::npos;  // a '-' inside the name, not an offset
        else off = r[at] == '-' ? -static_cast<int64_t>(v) : static_cast<int64_t>(v);
    } else {
        at = std::string_view::npos;
    }
    const std::string_view name = at == std::string_view::npos ? r : r.substr(0, at);
    char* e = nullptr;
    const unsigned long long len = std::strtoull(count.c_str(), &e, 0);
    if (name.empty() || !e || *e || len == 0 || len > 4096) return false;
    uintptr_t sym = 0;
    if (!sigdb::any_symbol(name, &sym) || !sym) return false;
    *address = static_cast<uintptr_t>(static_cast<int64_t>(sym) + off);
    *n = static_cast<size_t>(len);
    return true;
}

namespace {

// ---- the back-end -----------------------------------------------------------------------------------------------------
uint32_t KILN_CALL b_classify(void*, uintptr_t a, size_t n) { return raw_classify(a, n); }
KilnResult KILN_CALL b_resolve(void*, KilnStr ref, uintptr_t* a, size_t* n) {
    if (!ref.ptr || !a || !n) return KILN_ERR_INVALID_ARGUMENT;
    return raw_symbol_ref(std::string_view(ref.ptr, ref.len), a, n) ? KILN_OK : KILN_ERR_NOT_FOUND;
}
// guarded, and the destination left as it was unless every byte was read (Codex R2-01: memory that changed since its class);
// the copy into the destination guarded too (Codex R3-01: a destination that cannot be written is the read's refusal)
KilnResult KILN_CALL b_read(void*, uintptr_t a, void* out, size_t n) {
    auto put = [](void* dst, const unsigned char* tmp, size_t k) { return copy_bytes(dst, reinterpret_cast<uintptr_t>(tmp), k); };
    return out && n && copy_whole(out, a, n, copy_bytes, put, heap_scratch) ? KILN_OK : KILN_ERR_UNAVAILABLE;
}
KilnResult KILN_CALL b_write(void*, uintptr_t a, const void* bytes, size_t n) { return write_bytes(a, bytes, n, 0); }
KilnResult KILN_CALL b_patch(void*, KilnOwner owner, uintptr_t a, const void* bytes, size_t n, KilnHandle* out) {
    return patch_bytes(owner, a, bytes, n, out, true, nullptr);
}
KilnResult KILN_CALL b_unpatch(void*, KilnHandle h) { return unpatch_bytes(h, "unpatched"); }
uint32_t KILN_CALL b_covered(void*, uintptr_t, size_t, char* name, size_t cap) {
    if (name && cap) name[0] = 0;
    return 0;  // no binder declares the memory its fields live in yet
}

KilnGateRawBackend g_backend{sizeof(KilnGateRawBackend), 0, nullptr, &b_classify, &b_resolve, &b_read, &b_write,
                             &b_patch, &b_unpatch, &b_covered};

std::mutex g_reg_mu;
std::atomic<bool> g_registered{false};
KilnOwner g_owner = 0;  // "kiln.hooks": the back-end's service owner
KilnHandle g_retiring = 0;

void KILN_CALL on_retiring(KilnOwner retiring, void*) {
    const size_t n = restore_gate_patches(retiring);
    if (n) KLOG_I("hooks: restored %zu patch(es) owner %llu made through kiln.gate's raw tier", n, static_cast<unsigned long long>(retiring));
}

void map_section(void* json, const char* phase);

// the Gate's tables once the back-end is registered with them; null: not (yet) there
bool gate_ready() {
    if (g_registered.load(std::memory_order_acquire)) return true;
    const KilnGateInternalApi* in = gate::table_internal();
    if (!in || !gate::table() || in->header.version != KILN_GATE_INTERNAL_VERSION ||
        in->header.size < offsetof(KilnGateInternalApi, register_raw) + sizeof(in->register_raw) || !in->register_raw)
        return false;
    // the read path's lookups in ntdll, made here (boot end) before any read can classify, outside every lock of this file
    watch_modules();
    (void)nt_query_vm();
    (void)query_below();
    std::lock_guard l(g_reg_mu);
    if (g_registered.load(std::memory_order_relaxed)) return true;
    if (!g_owner) g_owner = reg::owner_create("kiln.hooks");
    if (!g_owner || in->register_raw(g_owner, &g_backend) != KILN_OK) return false;
    if (!g_retiring && reg::add_owner_retiring(g_owner, &on_retiring, nullptr, &g_retiring) != KILN_OK)
        KLOG_W("hooks: no owner-retiring observer: patches made through kiln.gate stay when their owner goes");
    add_map_extension(&map_section);
    g_registered.store(true, std::memory_order_release);
    KLOG_I("hooks: the Native tier answers through kiln.gate's raw tier (writes and patches are raw entries of their owner)");
    return true;
}

// ---- callers: the module an old member's caller is in, or an owner of the owned members ----------------------------------
struct Caller {
    std::string who;               // "hooks:<dll>" (old members), the owner's name (owned members)
    bool own = false;              // Kiln's own module: the plain bodies, nothing counted
    std::atomic<KilnOwner> owner{0};
    std::atomic<uint64_t> reads{0}, writes{0}, patches{0}, symbols{0}, singletons{0}, worlds{0}, unrecorded{0};
};
std::shared_mutex g_callers_mu;
std::unordered_map<uintptr_t, std::unique_ptr<Caller>> g_by_module;   // module base (0: code outside any module)
std::unordered_map<KilnOwner, std::unique_ptr<Caller>> g_by_owner;

// Callers are never removed, so a thread keeps the last one it found (fix-step-perf: a lookup per call, without the
// table's lock or a copy of the module's name, for the modules and owners that call every step or every hook). Code
// outside any module (JIT: a managed mod calling KilnApi.world) has no range to keep: fix-read-perf keeps the thread's last
// few such return addresses instead (each cost a VirtualQuery: 49,611 calls in one player's session). Both are dropped when
// a module loads or goes (module_gen): an image can take addresses that were JIT code or another module's. A module the
// table did not keep (unloading: module-unload) is looked up again at the next call (raw_read_path.h CallerCache).
Caller& module_caller(const void* return_address) {
    thread_local CallerCache<Caller> t_cache;
    const uintptr_t a = reinterpret_cast<uintptr_t>(return_address);
    watch_modules();
    const uint64_t gen = module_gen();  // before the table is asked: a module that goes after this moves it
    if (Caller* c = t_cache.find(a, gen)) return *c;
    uintptr_t lo = 0, hi = 0;
    bool kiln = false;
    if (a && cached_module(a, &lo, &hi, &kiln)) {
        std::shared_lock l(g_callers_mu);
        auto it = g_by_module.find(lo);
        if (it != g_by_module.end()) {
            t_cache.found(a, gen, true, true, lo, hi, it->second.get());
            return *it->second;
        }
    }
    Module m;
    bool kept = false;
    const bool known = return_address && module_at(a, &m, &kept);
    const uintptr_t key = known ? m.lo : 0;
    Caller* found = nullptr;
    {
        std::shared_lock l(g_callers_mu);
        auto it = g_by_module.find(key);
        if (it != g_by_module.end()) found = it->second.get();
    }
    if (!found) {
        auto c = std::make_unique<Caller>();
        c->own = known && own_code(m.lo);
        c->who = "hooks:" + (known ? (m.file.empty() ? std::string("module") : m.file) : std::string("unknown-code"));
        std::unique_lock l(g_callers_mu);
        found = g_by_module.emplace(key, std::move(c)).first->second.get();
    }
    t_cache.found(a, gen, known, kept, m.lo, m.hi, found);
    return *found;
}

Caller& owner_caller(KilnOwner owner) {
    thread_local KilnOwner t_owner = 0;
    thread_local Caller* t_last = nullptr;
    if (t_last && owner && owner == t_owner) return *t_last;
    Caller* found = nullptr;
    {
        std::shared_lock l(g_callers_mu);
        auto it = g_by_owner.find(owner);
        if (it != g_by_owner.end()) found = it->second.get();
    }
    if (!found) {
        auto c = std::make_unique<Caller>();
        c->who = reg::owner_name(owner);
        c->owner = owner;
        std::unique_lock l(g_callers_mu);
        found = g_by_owner.emplace(owner, std::move(c)).first->second.get();
    }
    t_owner = owner, t_last = found;
    return *found;
}

// the Gate owner an old member's raw entries and views are filed under: "hooks:<dll>" (made once per module)
KilnOwner gate_owner(Caller& c) {
    KilnOwner o = c.owner.load(std::memory_order_acquire);
    if (o) return o;
    std::unique_lock l(g_callers_mu);
    o = c.owner.load(std::memory_order_relaxed);
    if (!o) {
        o = reg::owner_create(c.who);
        c.owner.store(o, std::memory_order_release);
    }
    return o;
}

uint32_t generation_of(KilnOwner owner) {
    const KilnGateInternalApi* in = gate::table_internal();
    if (!in || !in->owner_info) return 0;
    KilnGateOwnerInfo info{};
    info.size = sizeof info;
    return in->owner_info(owner, &info) == KILN_OK ? info.generation : 0;
}

uint32_t raw_world() {
    return worldinfo::world(KILN_WORLD_SERVER) || image().side == KILN_SIDE_SERVER ? KILN_WORLD_SERVER : KILN_WORLD_CLIENT;
}

std::string addr_ref(uintptr_t a, size_t n) {
    char b[64];
    std::snprintf(b, sizeof b, "addr:0x%llx:%llu", static_cast<unsigned long long>(a), static_cast<unsigned long long>(n));
    return b;
}

// ---- the front-ends ---------------------------------------------------------------------------------------------------
constexpr size_t kViewMax = size_t{1} << 20;  // kiln.gate raw_read's bound

KilnResult t_read(const void* ra, KilnOwner owner, uintptr_t a, void* dst, size_t n) {
    if (!owner) {
        // the old read has no owner to budget: a guarded copy as before, counted per calling module (hooks.json). Through
        // raw_read it cost about 18 times a plain copy (classification on every call, measured in hooks_gate_test),
        // which an old native mod reading every step would feel; read_owned is the budgeted Gate raw view
        Caller& c = module_caller(ra);
        if (!c.own && g_registered.load(std::memory_order_relaxed)) c.reads.fetch_add(1, std::memory_order_relaxed);
        return copy_bytes(dst, a, n) ? KILN_OK : KILN_ERR_NOT_FOUND;
    }
    if (n > kViewMax) return KILN_ERR_INVALID_ARGUMENT;
    if (!gate_ready()) return copy_bytes(dst, a, n) ? KILN_OK : KILN_ERR_NOT_FOUND;
    owner_caller(owner).reads.fetch_add(1, std::memory_order_relaxed);
    const KilnResult rc = gate::table()->raw_read(owner, KilnStr{nullptr, 0}, a, dst, n);
    return rc == KILN_OK ? KILN_OK : rc == KILN_ERR_REVOKED ? KILN_ERR_REVOKED : KILN_ERR_NOT_FOUND;
}

// lands now (before the Gate's behaviour), then recorded as `o`'s raw entry
KilnResult write_now(Caller& c, KilnOwner o, uintptr_t a, const void* src, size_t n, KilnOwner requester, uint32_t removal,
                     const char* source) {
    if (!o || n > 4096) {
        const KilnResult rc = write_bytes(a, src, n, requester);
        if (rc == KILN_OK) c.unrecorded.fetch_add(1, std::memory_order_relaxed);
        return rc;
    }
    // Serialize immediate legacy writers through the queue push, so their notes follow mutation order.
    // The code lock protects the before-image and the write itself, and is released before calling the Gate.
    static std::mutex writers;
    std::lock_guard lock(writers);
    gate::RawNote note;
    note.address = a;
    note.kind = KILN_GATE_RAW_WRITE;
    note.removal = removal;
    note.source = source;
    note.after.resize(n);
    if (!copy_bytes(note.after.data(), reinterpret_cast<uintptr_t>(src), n)) return KILN_ERR_NOT_FOUND;
    const KilnResult rc = write_bytes(a, note.after.data(), n, requester, &note.before);
    if (rc != KILN_OK) return rc;
    try {
        if (!note.before.empty() && gate::note_raw(o, note) == KILN_OK) return rc;
    } catch (...) {
        // The bytes already landed. Queue allocation failure follows the same accounting path as a full queue.
    }
    c.unrecorded.fetch_add(1, std::memory_order_relaxed);
    return rc;
}

// a generation-1 owner: kiln.gate's RAW_WRITE (at once on the raw world's thread, else at the next turn)
KilnResult write_gate(KilnOwner owner, uintptr_t a, const void* src, size_t n) {
    if (n > 4096) return KILN_ERR_INVALID_ARGUMENT;
    std::string bytes(n, '\0');
    if (!copy_bytes(bytes.data(), reinterpret_cast<uintptr_t>(src), n)) return KILN_ERR_NOT_FOUND;
    const std::string ref = addr_ref(a, n);
    std::string hex;
    KilnGateWrite w{};
    w.size = sizeof w;
    w.kind = KILN_GATE_RAW_WRITE;
    w.ref = KilnStr{ref.data(), ref.size()};
    w.value.type = KILN_CV_INT;
    if (n <= 8) {
        uint64_t v = 0;
        std::memcpy(&v, bytes.data(), n);
        w.value.i = static_cast<int64_t>(v);
    } else {
        static const char* d = "0123456789abcdef";
        for (unsigned char ch : bytes) hex += d[ch >> 4], hex += d[ch & 15];
        w.json = KilnStr{hex.data(), hex.size()};
    }
    const bool now = tick::on_world_thread(raw_world());
    w.flags = now ? KILN_GATE_NOW : 0;
    static constexpr char kSource[] = "kiln.hooks write_owned";
    w.source = KilnStr{kSource, sizeof kSource - 1};
    uint64_t ticket = 0;
    const KilnResult rc = gate::table()->write(owner, &w, &ticket);
    if (rc != KILN_OK) return rc == KILN_ERR_REVOKED ? KILN_ERR_REVOKED : KILN_ERR_INVALID_ARGUMENT;
    if (!now) return KILN_OK;
    KilnGateResult r{};
    r.size = sizeof r;
    if (gate::table()->result(ticket, &r) == KILN_OK && r.outcome == KILN_GATE_REFUSED) return KILN_ERR_UNAVAILABLE;
    return KILN_OK;
}

KilnResult t_write(const void* ra, KilnOwner owner, uintptr_t a, const void* src, size_t n) {
    if (!owner) {
        Caller& c = module_caller(ra);
        if (c.own || !gate_ready()) return write_bytes(a, src, n, 0);
        c.writes.fetch_add(1, std::memory_order_relaxed);
        // nobody to revert for: the module's write stays when it goes, as before the Gate
        return write_now(c, gate_owner(c), a, src, n, 0, KILN_GATE_REMOVAL_KEEP, "kiln.hooks write");
    }
    if (!gate_ready()) return write_bytes(a, src, n, owner);
    Caller& c = owner_caller(owner);
    c.writes.fetch_add(1, std::memory_order_relaxed);
    if (generation_of(owner) == KILN_GATE_GEN_STACK) return write_gate(owner, a, src, n);
    return write_now(c, owner, a, src, n, owner, KILN_GATE_REMOVAL_REVERT, "kiln.hooks write_owned");
}

void t_patched(KilnOwner owner, uintptr_t a, const uint8_t* original, const uint8_t* installed, size_t n, KilnHandle h) {
    if (!owner || !gate_ready()) return;
    Caller& c = owner_caller(owner);
    c.patches.fetch_add(1, std::memory_order_relaxed);
    gate::RawNote note;
    note.address = a;
    note.before.assign(reinterpret_cast<const char*>(original), n);
    note.after.assign(n, '\0');  // the caller's bytes, guarded: patch copied them a moment ago
    if (!copy_bytes(note.after.data(), reinterpret_cast<uintptr_t>(installed), n)) return;
    note.kind = KILN_GATE_RAW_PATCH, note.patch = h, note.removal = KILN_GATE_REMOVAL_REVERT, note.source = "kiln.hooks patch";
    if (gate::note_raw(owner, note) != KILN_OK) c.unrecorded.fetch_add(1, std::memory_order_relaxed);
}

void t_restored(KilnHandle h, const char* outcome) {
    if (g_registered.load(std::memory_order_acquire)) gate::raw_closed(h, outcome);
}

// note_owned (G5b): a write the caller (a hosted loader: SET, Shroudtopia, EMF's in-place component diff) already made with
// its own copy, recorded as the owner's raw entry like write_owned's: the bytes are not written again, never refused for the
// memory's class (recorded with it), reverted with compare-before-write when the owner goes unless `removal` keeps them
KilnResult t_noted(KilnOwner owner, uintptr_t a, const void* before, const void* after, size_t n, uint32_t removal,
                   KilnStr source) {
    if (!gate_ready()) return KILN_ERR_UNAVAILABLE;
    Caller& c = owner_caller(owner);
    c.writes.fetch_add(1, std::memory_order_relaxed);
    gate::RawNote note;
    note.address = a;
    note.before.assign(n, '\0');
    note.after.assign(n, '\0');
    if (!copy_bytes(note.before.data(), reinterpret_cast<uintptr_t>(before), n) ||
        !copy_bytes(note.after.data(), reinterpret_cast<uintptr_t>(after), n)) {
        c.unrecorded.fetch_add(1, std::memory_order_relaxed);
        return KILN_ERR_NOT_FOUND;
    }
    note.kind = KILN_GATE_RAW_WRITE;
    note.removal = removal == KILN_GATE_REMOVAL_KEEP ? KILN_GATE_REMOVAL_KEEP : KILN_GATE_REMOVAL_REVERT;
    note.source = source.len ? std::string(source.ptr, source.len) : std::string("kiln.hooks note_owned");
    const KilnResult rc = gate::note_raw(owner, note);
    if (rc != KILN_OK) c.unrecorded.fetch_add(1, std::memory_order_relaxed);
    return rc;
}

// G14 (D13): a module outside Kiln hooking a game function Kiln hooks: an outside loader row of kiln.gate's report (the name
// lower case, as the report's loaders are)
void t_outside(const char* module, const char* detail) {
    if (!module || !*module) return;
    std::string name(module);
    for (char& ch : name) ch = static_cast<char>(ch >= 'A' && ch <= 'Z' ? ch - 'A' + 'a' : ch);
    gate::note_loader(name, detail ? detail : "");
}

const NativeTier kTier{&t_read, &t_write, &t_patched, &t_restored, &gate_ready, &t_noted, &t_outside};

// hooks.json "nativeTier": who used the Native tier, and how much
void map_section(void* json, const char* /*phase*/) {
    auto& j = *static_cast<nlohmann::ordered_json*>(json);
    nlohmann::ordered_json rows = nlohmann::ordered_json::array();
    std::shared_lock l(g_callers_mu);
    auto row = [&](const Caller& c) {
        if (c.own) return;
        nlohmann::ordered_json r;
        r["who"] = c.who;
        r["reads"] = c.reads.load();
        r["writes"] = c.writes.load();
        r["patches"] = c.patches.load();
        r["symbols"] = c.symbols.load();
        r["singletons"] = c.singletons.load();
        r["worlds"] = c.worlds.load();
        if (c.unrecorded.load()) r["unrecorded"] = c.unrecorded.load();
        rows.push_back(std::move(r));
    };
    for (const auto& [k, c] : g_by_module) row(*c);
    for (const auto& [k, c] : g_by_owner) row(*c);
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a["who"].template get<std::string>() < b["who"].template get<std::string>(); });
    j["nativeTier"] = {{"gate", g_registered.load()}, {"callers", std::move(rows)}};
}

// set once at load: kiln.hooks' memory members answer through this file from the start (each one falls back to its body
// from before the Gate while kiln.gate is not running)
[[maybe_unused]] const bool g_installed = (set_native_tier(&kTier), true);

}  // namespace

// a kiln/services DLL of this build (api.cpp load_one, before its kiln_plugin_main runs): Kiln's own binder code
void native_own_module(uintptr_t module_base) {
    std::lock_guard l(g_own_mu);
    if (std::find(g_own.begin(), g_own.end(), module_base) == g_own.end()) g_own.push_back(module_base);
}

// ---- KilnApi's advanced members (api.cpp): the Native tier's answers, counted per calling module ----------------------
KilnResult native_symbol(const void* caller, std::string_view name, uintptr_t* out) {
    Caller& c = module_caller(caller);
    if (!c.own) c.symbols.fetch_add(1, std::memory_order_relaxed);
    return sigdb::symbol(name, out) ? KILN_OK : KILN_ERR_NOT_FOUND;
}
KilnResult native_constant(const void* caller, std::string_view name, int64_t* out) {
    Caller& c = module_caller(caller);
    if (!c.own) c.symbols.fetch_add(1, std::memory_order_relaxed);
    return sigdb::constant(name, out) ? KILN_OK : KILN_ERR_NOT_FOUND;
}
uintptr_t native_singleton(const void* caller, uintptr_t world, std::string_view name) {
    Caller& c = module_caller(caller);
    if (!c.own) c.singletons.fetch_add(1, std::memory_order_relaxed);
    return worldinfo::singleton(world, name);
}
uintptr_t native_server_world(const void* caller) { return native_world(caller, KILN_WORLD_SERVER); }
// KilnApi.world(kind) and kiln.client's client_world (the client world: the client side's raw tier, whose raw rows the
// client's Gate keeps): a world pointer handed out, counted per calling module
uintptr_t native_world(const void* caller, uint32_t kind) {
    Caller& c = module_caller(caller);
    if (!c.own) c.worlds.fetch_add(1, std::memory_order_relaxed);
    return worldinfo::world(kind);
}

}  // namespace kiln::hooks
