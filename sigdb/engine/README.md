# Engine profiles

Per-build engine profiles of ShroudForge. Each file is the profile of one exact executable; kiln.engine
(`native/services/engine/`, docs/kiln/services/engine.md) selects one only when the running exe matches it exactly.

Licence: MIT, Copyright (c) 2026 bonsaibauer (`licenses/ShroudForge-LICENSE.txt`, `CREDITS.md`). Source: ShroudForge
`modules/game-runtime/profiles/enshrouded/<side>/<build>.json` at upstream `bonsaibauer/shroudforge` 38ef448d (1.8.0);
byte-identical in the 1.7.9 fork pin d8a394bc. Kiln's own ports (below) are the same format, made from such a file.

| File | sha256 of the file | Exe | Exe sha256 | TimeDateStamp | SizeOfImage | Origin |
|---|---|---|---|---|---|---|
| `client/26430625.json` | e6d2afca2636e7ea89f9a3548c1c93ccb97cac78b5cd234522e2c4546bc9ddf7 | enshrouded.exe | 5d9ef2f1…0c77 | 1793791052 | 44298240 | ShroudForge, copied verbatim |
| `server/26430253.json` | 08a4a910b7e26e8a1d4cfd1b7ff5a8b76f4a72914eeeee3bd6e0f8707b6c87f0 | enshrouded_server.exe | f0d824be…aeb2 | 1793791038 | 31318016 | ShroudForge, copied verbatim |
| `server/27054986.json` | c8f720079a25d9c4ffc21e56ac7263c79e4d9653191e066a7b28bfbc7f877547 | enshrouded_server.exe | d6037fd6…3605 | 1796113531 | 31444992 | Kiln's static port of `server/26430253.json` (2026-12-01) |

One section is Kiln's own, not ShroudForge's: `engineCalls`, the reviewed engine calls of that exact build. It is added
only by the change that brings the service calling it, and the rest of the file stays verbatim (format and review
checklist: `docs/kiln/services/engine-call-recipes.md`). No profile has one yet. Adding one changes the file's sha256:
update the table above (`profiles.g.h` names the new one); everything outside the section is still ShroudForge's text.

Apart from `engineCalls`, do not edit a profile by hand; copy a new one from ShroudForge, or port one (below), then:

```sh
python3 -I tools/engine/generate.py                     # native/services/engine/profiles.g.h (--check: drift)
python3 -I tools/engine/test_generate.py                # ShroudForge's rules
python3 -I tools/engine/validate.py <profile> <a read-only COPY of that exe>   # never the installed game, never run
```

Static validation (2026-11-15, read-only copies of the two exes): 23/23 checks pass for the client profile, 22/22 for the
server profile (sha256, PE TimeDateStamp and SizeOfImage, file name, the change tracker's 33 guard bytes at its RVA, every
code RVA a `.pdata` function start in `.text`, the thread registry lock/rows/count in `.data`, owner vtables in `.rdata`
pointing into `.text`, the "GameServer" and "KfcResourceContent" thread names present). Since 2026-12-01 validate.py also
reads the named-service, program-table, execution-mode and spawn-source fields from code and the named-service contract
from the image's data; all three files pass on their exact executables.

## Kiln's ports

A game update before ShroudForge publishes the new build's profile: `tools/engine/port.py` ports the last profile of the
same side, statically (docs/kiln/services/engine.md, "A new game build: porting a profile"). ShroudForge's own static
rebase proves the addresses and the unchanged layouts; port.py completes the fields whose consumer code changed. The old
profile is copied whole: only the image identity and the re-derived values differ, provenance and flags stay its own, as
ShroudForge's own ports keep them. The same file is committed to the ShroudForge fork
(`modules/game-runtime/profiles/enshrouded/<side>/<build>.json`, with an evidence page under
`docs/evidence/runtime/`) so the bundled runtime has it too. When ShroudForge publishes its own profile for the build,
compare the two leaf by leaf and take ShroudForge's.

- `server/27054986.json` (dedicated server, game update 2026-12-01): from `server/26430253.json`. 26 build values
  changed: the world's program table entries grew by 8 bytes (`serviceLayout.systemStride` 7976 -> 7984, the four
  binding offsets inside an entry +8, `systemCountOffset`, `executionEntityManagerOffset` and `executionModeOffset`
  +0x1c00), the building query context's source entity list moved by 8 (`sourceEntityIdsOffset` 2096 -> 2104), the
  GameSettings contract's four addresses and 13 other function, data and vtable addresses. Profile fork commit 03dd54ff;
  release pin 3075807a adds only the review correction to its evidence page's direct-callee count (eight, including the
  logging and library helpers). Branch kiln-dev32.4 on kiln-dev32.1 6df0a6ec, evidence
  `docs/evidence/runtime/2026-12-01-port-server-27054986.en.md` there. Statically checked; the three attribute-program
  interpreters are code-identical apart from relocated references, so the attribute model stays.
  Lab 2026-12-01 (two runs each on 27054986 and 26430253, Kiln tree 6ab60210, the bundled ShroudForge runtime 6df0a6ec
  with this profile, the gate's 11 self tests, a read-only ShroudForge probe mod): kiln.engine selects the profile;
  loaded resources and their writes, voxel grid tasks, ECS reads and writes and the GameSettings named service are on;
  ShroudForge's native runtime initializes with this profile (its discovery: "a normal profile already exactly matches",
  no beta profile) and the probe reads ecs::GameSettings through runtime.services and 97 Health entities through
  runtime.ecs; the self tests give what they give on 26430253.
