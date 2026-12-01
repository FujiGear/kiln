-- SPDX-License-Identifier: MIT
-- setxplab: the Lua half of kiln-set's combat_xp lab check (native/plugins/set/tests/lab, docs/kiln/set.md "Lab tests").
-- Registers kiln-set's real rules on the catalog target combat_xp round by round and asks kiln-set-labprobe.dll, which
-- calls the game's own function, for each round's results (request.txt / result.txt in this folder; xp_probe.cpp has
-- the protocol and the numbers). Lab only: without the probe it reports one FAIL and stops.
-- Lines: "setxplab: PASS|FAIL <check>[: detail]", last "setxplab done: <n> PASS, <m> FAIL".
local pass, fail = 0, 0
local function check(name, ok, detail)
  if ok then pass = pass + 1 else fail = fail + 1 end
  print(("setxplab: %s %s%s"):format(ok and "PASS" or "FAIL", name, detail ~= nil and (": " .. tostring(detail)) or ""))
end
local function read(name)
  local f = io.open(name, "r")
  if not f then return nil end
  local s = f:read("a")
  f:close()
  return s
end
local function write(name, s)
  local f = assert(io.open(name, "w"))
  f:write(s)
  f:close()
end

-- The SET 0.2.0 surface the rules rely on (the first lab's probe checked the same).
check("GetVersion", GetVersion() == "0.2.0", GetVersion())
local build = GetGameBuild()
check("GetGameBuild", type(build) == "number" and build > 0, build)
local f = Features()
check("Features().game_build", f.game_build.compatible and f.game_build.available, f.game_build.label .. " " .. f.game_build.reason)
check("Features().combat_xp", f.combat_xp.compatible and f.combat_xp.available, f.combat_xp.reason)
check("Features().hit stays client-only on a server", not f.hit.available, f.hit.reason)
local opts = Settings.define{{key = "runs", type = "int", default = 0, min = 0, max = 1000000},
                             {key = "cap", type = "int", default = 5, min = 0, max = 10}}
opts.runs = opts.runs + 1
opts.cap = 50
check("Settings.define clamps", opts.cap == 10, opts.cap)
check("settings.json is read-only for the mod", io.open("settings.json", "w") == nil, opts.runs .. " runs")

-- The rounds. R: the probe's resource context (player 10, victim 20: 350 XP), Z: the zeroed context (returns 0),
-- H: R with the victim on the heap (the catalog's level field is "on the stack" only: a field rule leaves it alone).
local h = {}
local function rule(t)
  local id = Hooks.rule(t)
  check("Hooks.rule " .. t.name .. " registers", id ~= nil, id or Features().combat_xp.reason)
  return id
end
local rounds = {
  {"original, no rules", function() end, R = "350/20", Z = "0/20", H = "350/20"},
  {"after: add $bonus (17)", function() h.after = rule{name = "after", target = "combat_xp", params = {bonus = 17}, after = {{add = "$bonus"}}} end,
   R = "367/20", Z = "17/20", H = "367/20"},
  {"Hooks.param bonus 31", function() Hooks.param(h.after, "bonus", 31) end, R = "381/20", Z = "31/20", H = "381/20"},
  {"field: victim level add 5 (on the stack only)", function()
     Hooks.remove(h.after)
     h.field = rule{name = "field", target = "combat_xp", set = {{arg = 2, field = "level", add = 5}}}
   end, R = "475/25", Z = "0/25", H = "350/20"},
  {"argument: xpMod mul 2", function()
     Hooks.remove(h.field)
     h.arg = rule{name = "arg", target = "combat_xp", set = {{arg = 3, mul = 2}}}
   end, R = "700/20", Z = "0/20", H = "700/20"},
  {"block with 41", function()
     Hooks.remove(h.arg)
     h.block = rule{name = "block", target = "combat_xp", block = 41}
   end, R = "41/20", Z = "41/20", H = "41/20"},
  {"block when the victim's level is 21 or more (20: no match)", function()
     Hooks.remove(h.block)
     h.cond = rule{name = "cond", target = "combat_xp", when = {{arg = 2, field = "level", ge = 21}}, block = 7}
   end, R = "350/20", Z = "0/20", H = "350/20"},
  {"all rules removed (the raw link stays, passive)", function() Hooks.remove(h.cond) end,
   R = "350/20", Z = "0/20", H = "350/20"},
}

local state, i, waited = "probe", 0, 0
local function finish()
  state = "done"
  print(("setxplab done: %d PASS, %d FAIL"):format(pass, fail))
end
local function ask()
  i = i + 1
  waited = 0
  if i > #rounds then return finish() end
  local ok, err = pcall(rounds[i][2])
  if not ok then check("round " .. i .. " set up", false, err) end
  write("request.txt", tostring(i) .. "\n")
  state = "wait"
end

Tick.add(function()
  if state == "done" then return end
  waited = waited + 1
  if state == "probe" then
    local p = read("probe.txt")
    if p and p:find("^ready") then
      check("kiln-set-labprobe found combat_xp", true, (p:gsub("%s+$", "")))
      -- the probe scanned before any rule: the entry still had the exe's bytes
      check("the entry is the exe's before any rule", p:find("code=0") ~= nil, p:match("code=%d"))
      ask()
    elseif p or waited > 400 then
      check("kiln-set-labprobe found combat_xp", false, p or "no probe.txt (is kiln-set-labprobe.dll staged with its marker?)")
      finish()
    end
    return
  end
  local r = read("result.txt")
  local n = r and tonumber(r:match("^(%d+)"))
  if n ~= i then
    if waited > 200 then
      check("round " .. i .. " answered", false, "no result.txt for it after 200 ticks")
      finish()
    end
    return
  end
  local want = rounds[i]
  local got = {R = r:match("R=(%S+)"), Z = r:match("Z=(%S+)"), H = r:match("H=(%S+)")}
  local code = tonumber(r:match("code=(%d+)"))
  local ok = got.R == want.R and got.Z == want.Z and got.H == want.H
  check(("round %d %s"):format(i, want[1]), ok,
        ("R %s Z %s H %s (want %s %s %s), entry code %s"):format(got.R, got.Z, got.H, want.R, want.Z, want.H, code))
  -- from the first rule on, the entry is kiln.hooks' detour (code_state 1), and it stays after the rules go
  if i > 1 then check(("round %d entry is kiln.hooks'"):format(i), code == 1, code) end
  ask()
end)

return {ready = true}
