// SPDX-License-Identifier: MIT
// SET-NOLIMITS (dev.32, owner 2026-11-27: "Yes, no limits"): Admin.changeSettings from a SET mod has no range, as a Kiln or EMF
// mod's value has none; only what a setting cannot store is refused at once (kiln.settings' own check, bounds.h storable, and the
// option list). The console is an operator's and keeps the game's own range, as the game's admin menu and the launcher do. A
// mod's change runs under that mod's own owner (kiln-set/<mod>), so kiln.settings keeps a value outside the game's range past a
// restart as that mod's layer. Included in lua_runtime_test.cpp's main (L, the mod environment `two`, logs).
{
 struct Fake { const char* name; uint32_t kind, flags; double min, max; };
 static const Fake fake[] = {
  {"enemyDamageFactor", KILN_SETTING_FLOAT, KILN_SETTING_F_RANGE, 0.25, 2.5},
  {"dayTimeDuration", KILN_SETTING_DURATION, KILN_SETTING_F_RANGE, 120e9, 3600e9},
  {"flameLevelFogRemoval", KILN_SETTING_INT, KILN_SETTING_F_RANGE, 1, 11},
  {"weatherFrequency", KILN_SETTING_ENUM, 0, 0, 3},
  {"enableDurability", KILN_SETTING_BOOL, 0, 0, 1},
  {"mysteryField", KILN_SETTING_FLOAT, KILN_SETTING_F_UNKNOWN, 0, 0},
 };
 static const char* options[] = {"Disabled", "Rare", "Normal", "Often"};
 struct Write { KilnOwner owner; uint32_t index; KilnSettingValue v; };
 static std::vector<Write> writes;
 static std::string lastError;
 KilnSettingsApi fs{};
 fs.header = {sizeof(fs), 1};
 fs.find = [](KilnStr n, uint32_t* idx) -> KilnResult {
  for (uint32_t i = 0; i < 6; ++i) if (lower(std::string(n.ptr, n.len)) == lower(fake[i].name)) { *idx = i; return KILN_OK; }
  return KILN_ERR_NOT_FOUND; };
 fs.info = [](uint32_t i, KilnSettingInfo* o) -> KilnResult {
  if (i >= 6) return KILN_ERR_NOT_FOUND;
  o->index = i; o->name = KilnStr{fake[i].name, strlen(fake[i].name)}; o->kind = fake[i].kind; o->flags = fake[i].flags;
  o->min = fake[i].min; o->max = fake[i].max; o->option_count = fake[i].kind == KILN_SETTING_ENUM ? 4 : 0;
  return KILN_OK; };
 fs.option = [](uint32_t i, uint32_t o, KilnStr* n, int64_t* v) -> KilnResult {
  if (i != 3 || o >= 4) return KILN_ERR_NOT_FOUND;
  *n = KilnStr{options[o], strlen(options[o])}; *v = o; return KILN_OK; };
 // kiln.settings' check when the change is written: here only what Admin.changeSettings cannot see, the width of
 // flameLevelFogRemoval's field (a byte)
 fs.set = [](KilnOwner owner, uint32_t i, const KilnSettingValue* v, uint32_t, KilnSettingValue*) -> KilnResult {
  if (i == 2 && (v->integer < 0 || v->integer > 255)) {
   lastError = "flameLevelFogRemoval: " + std::to_string(v->integer) + " does not fit the game's 8-bit field (0 to 255)";
   return KILN_ERR_INVALID_ARGUMENT; }
  lastError.clear(); writes.push_back({owner, i, *v}); return KILN_OK; };
 fs.last_error = [](char* b, size_t cap, size_t* n) -> KilnResult {
  if (n) *n = lastError.size();
  if (b && cap) { const size_t k = std::min(cap - 1, lastError.size()); memcpy(b, lastError.data(), k); b[k] = 0; }
  return KILN_OK; };
 const KilnSettingsApi* savedSettings = gKSettings;
 const uintptr_t savedWorld = gWorld;
 const bool savedIn = gInWorld;
 gKSettings = &fs; gWorld = 1; gInWorld = true;
 const KilnOwner twoOwner = gSystemOwners.count("two") ? gSystemOwners.at("two") : 0;
 assert(twoOwner && twoOwner != gKOwner);  // kiln-set's own owner for the mod `two` (Systems.enable's, lua_api.cpp pushModEnv)
 // a mod's call (its code: a chunk of its folder), then the next server tick that runs the queued change
 auto byMod = [&](const char* script) { gAdminQueue.clear(); writes.clear(); bool ok = runAs(L, two, "two", script); armAdmin(1); return ok; };
 auto byConsole = [&](const char* line) { gAdminQueue.clear(); writes.clear(); logs.clear(); rt::exec(L, line); armAdmin(1); };
 auto refused = [&](const char* script, const char* why) {
  logs.clear();
  const bool ok = byMod(script);
  if (ok || !writes.empty() || !logged(why)) {
   std::cerr << "Admin.changeSettings: " << script << " should be refused at once (" << why << "):";
   for (auto& l : logs) std::cerr << " [" << l << "]";
   std::cerr << "\n";
   assert(false);
  }
 };

 // ---- a SET mod: no range
 assert(byMod("Admin.changeSettings{enemyDamageFactor=8}"));
 if (writes.size() != 1) { for (auto& l : logs) std::cerr << l << '\n'; }
 assert(writes.size() == 1 && writes[0].index == 0 && writes[0].v.number == 8);
 assert(writes[0].owner == twoOwner);  // the mod's own owner: kiln.settings widens the bound for this mod
 assert(byMod("Admin.changeSettings{enemyDamageFactor=-3}") && writes.size() == 1 && writes[0].v.number == -3);
 assert(byMod("Admin.changeSettings{enemyDamageFactor=1e30}") && writes.size() == 1 && writes[0].v.number == 1e30);
 assert(byMod("Admin.changeSettings{dayTimeDuration=7200*1e9}") && writes.size() == 1 && writes[0].v.integer == 7200000000000);
 assert(byMod("Admin.changeSettings{dayTimeDuration=1}") && writes.size() == 1 && writes[0].v.integer == 1);
 assert(byMod("Admin.changeSettings{flameLevelFogRemoval=200}") && writes.size() == 1 && writes[0].v.integer == 200);
 assert(byMod("Admin.changeSettings{weatherFrequency='often'}") && writes.size() == 1 && writes[0].v.integer == 3);
 assert(byMod("Admin.changeSettings{weatherFrequency=2}") && writes.size() == 1 && writes[0].v.integer == 2);
 assert(byMod("Admin.changeSettings{enableDurability=false}") && writes.size() == 1 && writes[0].v.integer == 0);
 assert(byMod("Admin.changeSettings{enemyDamageFactor=8,dayTimeDuration=600e9}") && writes.size() == 2);
 for (const auto& w : writes) assert(w.owner == twoOwner);

 // ---- what a setting cannot store: refused at once, nothing queued
 refused("Admin.changeSettings{enemyDamageFactor=0/0}", "finite");
 refused("Admin.changeSettings{enemyDamageFactor=math.huge}", "finite");
 refused("Admin.changeSettings{enemyDamageFactor=-math.huge}", "finite");
 refused("Admin.changeSettings{enemyDamageFactor=1e39}", "float32");
 refused("Admin.changeSettings{enemyDamageFactor='lots'}", "enemyDamageFactor");
 refused("Admin.changeSettings{dayTimeDuration=2^63}", "64-bit nanosecond count");
 refused("Admin.changeSettings{dayTimeDuration=-1e300}", "64-bit nanosecond count");
 refused("Admin.changeSettings{dayTimeDuration=1.5}", "whole");
 refused("Admin.changeSettings{flameLevelFogRemoval=2.5}", "whole");
 refused("Admin.changeSettings{weatherFrequency='Sometimes'}", "no option");
 refused("Admin.changeSettings{weatherFrequency=7}", "no option");
 // review of SET-NOLIMITS: the refusal names the value given, all of it (it was cut to an int: 2^40 read "has no option 0")
 refused("Admin.changeSettings{weatherFrequency=2^40}", "has no option 1099511627776 (");
 refused("Admin.changeSettings{weatherFrequency=-5}", "has no option -5 (");
 refused("Admin.changeSettings{enableDurability=1}", "true or false");
 refused("Admin.changeSettings{mysteryField=1}", "not a setting Kiln knows");
 refused("Admin.changeSettings{nope=1}", "unknown setting");
 refused("Admin.changeSettings{enemyDamageFactor=8,weatherFrequency='Bogus'}", "no option");  // the whole call, nothing of it

 // ---- what only kiln.settings can check (the field's width): refused when the change runs, kiln.log says why
 logs.clear();
 assert(byMod("Admin.changeSettings{flameLevelFogRemoval=300}") && writes.empty());
 if (!logged("was not run by the game: flameLevelFogRemoval: 300 does not fit")) { for (auto& l : logs) std::cerr << l << '\n'; assert(false); }

 // ---- a mod without an owner of its own (none could be made): kiln-set's, still without a range
 gAdminQueue.clear(); writes.clear();
 mustAs(L, two, "ghost", "Admin.changeSettings{enemyDamageFactor=6}");
 armAdmin(1);
 assert(writes.size() == 1 && writes[0].owner == gKOwner && writes[0].v.number == 6);

 // ---- the console: an operator's change keeps the game's own range (as the game's admin menu and the launcher)
 byConsole("Admin.changeSettings{enemyDamageFactor=8}");
 if (!writes.empty() || !logged("the game's own range")) { for (auto& l : logs) std::cerr << l << '\n'; assert(false); }
 byConsole("Admin.changeSettings{dayTimeDuration=7200e9}");
 assert(writes.empty() && logged("the game's own range"));
 byConsole("Admin.changeSettings{enemyDamageFactor=2}");
 assert(writes.size() == 1 && writes[0].owner == gKOwner && writes[0].v.number == 2);
 byConsole("Admin.changeSettings{enemyDamageFactor=0/0}");
 assert(writes.empty() && logged("finite"));

 gKSettings = savedSettings; gWorld = savedWorld; gInWorld = savedIn; gAdminQueue.clear(); logs.clear();
 std::cout << "SET Admin.changeSettings: no range for a SET mod, the mod's own owner, storage refusals, the console's range: PASS\n";
}
