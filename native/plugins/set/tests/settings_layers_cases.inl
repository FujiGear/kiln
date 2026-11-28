// SPDX-License-Identifier: MIT
// SET-NOLIMITS (dev.32): at a start, before the registry's stage (kiln-set's on_ready), kiln-set hands each installed SET mod's
// widened settings bounds (kiln/state/settings-bounds.json "set", which kiln.settings keeps for that mod's values outside the game's
// range) to kiln.registry as that mod's layer, as Kiln.Host does for a Kiln mod's. Included in lua_runtime_test.cpp's main.
{
 namespace fs = std::filesystem;
 static unsigned phase;
 static KilnResult submitRc;
 static std::vector<std::pair<KilnOwner, std::string>> batches;
 static std::map<KilnOwner, std::string> ownerIds;
 static std::set<KilnOwner> revoked;
 static bool registryOn;
 KilnRegistryApi reg{};
 reg.header = {sizeof(reg), KILN_REGISTRY_VERSION};
 reg.status = [](KilnRegistryStatus* o) -> KilnResult { o->size = 40; o->phase = phase; return KILN_OK; };
 reg.submit = [](KilnOwner owner, KilnStr ir, KilnRegistrySubmitResult* out, char* report, size_t cap, size_t* len) -> KilnResult {
  if (submitRc != KILN_OK) {
   const std::string why = R"({"accepted": 0, "refused": [{"n": 0, "reason": "no such field"}]})";
   if (len) *len = why.size();
   if (report && cap) { const size_t k = std::min(cap - 1, why.size()); memcpy(report, why.data(), k); report[k] = 0; }
   return submitRc; }
  batches.emplace_back(owner, std::string(ir.ptr, ir.len));
  if (out) { out->accepted = 1; out->refused = 0; }
  if (report && cap) report[0] = 0;
  if (len) *len = 0;
  return KILN_OK; };
 static const KilnRegistryApi* regPtr;
 regPtr = &reg;
 static decltype(core.service) savedService;
 savedService = core.service;
 const auto savedCreate = core.owner_create;
 const auto savedRevoke = core.owner_revoke;
 core.service = [](KilnStr n, uint32_t v) -> const void* {
  if (std::string_view(n.ptr, n.len) == KILN_REGISTRY_SERVICE) return registryOn ? static_cast<const void*>(regPtr) : nullptr;
  return savedService(n, v); };
 core.owner_create = [](KilnStr id) -> KilnOwner { const KilnOwner o = ++nextOwner; ownerIds[o] = std::string(id.ptr, id.len); return o; };
 core.owner_revoke = [](KilnOwner o) { revoked.insert(o); };

 const fs::path base = fs::path(argv[1]) / "layers";
 fs::remove_all(base);
 const fs::path mods = base / "mods", store = base / "state" / "settings-bounds.json";
 fs::create_directories(mods / "MyHeal");
 std::ofstream(mods / "MyHeal" / "init.lua") << "-- a SET mod";
 fs::create_directories(mods / "Other");
 std::ofstream(mods / "Other" / "init.lua") << "-- a SET mod with no widened bound";
 fs::create_directories(mods / "noinit");  // a folder without init.lua is no SET mod (loadMods skips it)
 fs::create_directories(store.parent_path());
 const std::string storeText = R"({"format": 1, "about": "x",
   "mods": {"hello": {"enemyDamageFactor.max": 8}},
   "set": {"myheal": {"enemyDamageFactor.max": 8, "dayTimeDuration.min": 60}, "gone": {"bossDamageFactor.max": 9},
           "noinit": {"bossHealthFactor.max": 7}}})";
 auto write = [&](const std::string& text) { std::ofstream(store, std::ios::binary | std::ios::trunc) << text; };
 auto reset = [&] { batches.clear(); ownerIds.clear(); revoked.clear(); logs.clear(); phase = KILN_REGISTRY_PHASE_NONE; submitRc = KILN_OK; registryOn = true; };
 auto dump = [&] { for (auto& l : logs) std::cerr << "  [" << l << "]\n"; };
 rt::configure(mods.string(), sink);

 // ---- before the stage: one layer per installed SET mod with widened bounds, under an owner bound to its layer's mod id
 reset();
 write(storeText);
 rt::keepSettingsBounds(&core, store.string());
 if (batches.size() != 1) { dump(); assert(false); }
 {
  const auto& [owner, ir] = batches[0];
  assert(ownerIds[owner] == "settings:kiln-set.myheal");  // kiln.registry binds it to the mod id kiln-set.myheal
  const nlohmann::json doc = nlohmann::json::parse(ir);
  assert(doc["mod"] == "kiln-set.myheal" && doc["stage"] == "final" && doc["source"] == "kiln.settings" && doc["edits"].size() == 2);
  assert(!revoked.count(owner));  // revoking it would drop the queued batch
 }
 if (!logged("MyHeal: the settings it set outside the game's own range keep their bounds at this start") ||
     !logged("enemyDamageFactor.max >= 8") || !logged("left out: not installed at this start") || !logged("gone") || !logged("noinit")) {
  dump(); assert(false); }
 assert(!logged("hello"));  // a Kiln mod's are Kiln.Host's

 // ---- the registry refuses the batch: the owner goes, kiln.log says why
 reset();
 submitRc = KILN_ERR_INVALID_ARGUMENT;
 rt::keepSettingsBounds(&core, store.string());
 assert(batches.empty() && ownerIds.size() == 1 && revoked.count(ownerIds.begin()->first));
 if (!logged("MyHeal") || !logged("no such field")) { dump(); assert(false); }

 // ---- the stage already ran (a late start of kiln-set): nothing can be kept at this start, and it says so
 reset();
 phase = KILN_REGISTRY_PHASE_START;
 rt::keepSettingsBounds(&core, store.string());
 assert(batches.empty() && ownerIds.empty());
 if (!logged("the registry's stage already ran")) { dump(); assert(false); }

 // ---- no kiln.registry: said, nothing submitted
 reset();
 registryOn = false;
 rt::keepSettingsBounds(&core, store.string());
 assert(batches.empty() && ownerIds.empty());
 if (!logged("kiln.registry is not running")) { dump(); assert(false); }

 // ---- a file Kiln cannot read: said (kiln.settings keeps it aside before it writes a new one), nothing submitted
 reset();
 write("{\"format\": 1, \"mods\": {}, \"set\": {\"myheal\": {\"enemyDamageFactor.max\": 8}");  // cut short
 rt::keepSettingsBounds(&core, store.string());
 assert(batches.empty() && ownerIds.empty());
 if (!logged("is not a file Kiln can read")) { dump(); assert(false); }

 // ---- review of SET-NOLIMITS: a store that is there but cannot be opened (no permission; on Windows another process holding it,
 // an antivirus scan): said, as Kiln.Host says it for the Kiln mods' rows ("is not readable"), never taken for no file; nothing
 // submitted. Root reads a file without permissions anyway: then this case cannot be made here.
 reset();
 write(storeText);
 fs::permissions(store, fs::perms::none);
 if (!std::ifstream(store)) {
  rt::keepSettingsBounds(&core, store.string());
  assert(batches.empty() && ownerIds.empty());
  if (!logged("settings-bounds.json could not be read")) { dump(); assert(false); }
 }
 fs::permissions(store, fs::perms::owner_read | fs::perms::owner_write);

 // ---- nothing to do: no file, a store with no SET mod, or no installed SET mod with widened bounds: no word, no batch
 reset();
 fs::remove(store);
 rt::keepSettingsBounds(&core, store.string());
 write(R"({"format": 1, "mods": {"hello": {"enemyDamageFactor.max": 8}}})");
 rt::keepSettingsBounds(&core, store.string());
 assert(batches.empty() && ownerIds.empty() && logs.empty());
 reset();
 write(R"({"format": 1, "mods": {}, "set": {"other": {}}})");
 rt::keepSettingsBounds(&core, store.string());
 assert(batches.empty() && ownerIds.empty() && logs.empty());

 core.service = savedService; core.owner_create = savedCreate; core.owner_revoke = savedRevoke;
 rt::configure(root.string(), sink);
 fs::remove_all(base);
 logs.clear();
 std::cout << "SET mods' settings layers at start (installed only, before the stage, refusals said): PASS\n";
}
