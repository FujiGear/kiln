# Build packs (since 0.2.0-dev.32.14)

A game update brings a new exe. Most of what Kiln needs for that exe is data: the exe's build record, changes to the
symbol definitions, the regmap record and the engine profile. A **build pack** delivers that data without a Kiln
release. It is a zip of JSON files made for one Kiln version range. The launcher and kilnctl fetch it from frostdev.io
and install it into the game folder. The core picks it up at the next start. The game process never fetches anything.

A pack is never code. Some changes still need a Kiln release (see [What needs code](#what-needs-code)).

## What a pack holds

| Path in the zip | What it is | When |
|---|---|---|
| `kiln-pack.json` | The manifest: `format` 1, `id`, `created` (UTC), `kiln {min, max}`, `builds [{side, sha256, verified, steam_build}]`, `parts`, a summary of the overlay, and `files [{path, part, side, sha256, size, exe}]` for every other file. | always |
| `sigdb/builds/<side>/<exe sha256>.json` | The exe's build record (`verified`, `holds`, `qualified`, ...), as the core reads it. | always |
| `sigdb/overlay/<side>.json` | The definitions overlay: what the pack's tree defines differently from the release it targets. Format `{"format":1,"overlay":1,"side",<sections>,"remove"}`, applied after `<side>.d/` with the rules of `tools/sigport/sides.py`. | when the definitions differ |
| `regmap/<side>/<exe sha256>.json` | The regmap record (kiln.content's registry proof). | when there is one |
| `sigdb/engine/<side>/<steam build>.json` | The engine profile that kiln.engine and ShroudForge read. | when there is one and the base release does not ship it already |
| `sigdb/types\|typealias\|programs/<side>/<exe sha256>.json` | Inputs of the compiled `Kiln.Game` variants. They are carried along, but no runtime reads them yet. | when there are some |

No other path is allowed. Every file is JSON text and at most 16 MiB, a pack has at most 64 files, and the zip is at
most 64 MiB. The same list of allowed paths is checked in three places: `tools/packs/buildpack.py` `PATH`,
`kiln_manage::buildpacks::allowed_path` and `native/core/src/packs.cpp` `allowed_path`.

## Making a pack

```
python3 -I tools/packs/buildpack.py build --exe server:<sha256> --exe client:<sha256> --base <release ref> \
    --kiln-min 0.2.0-dev.32.14 --kiln-max 0.2.0-dev.32.14 --out <dir> [--ref <tree ref>] [--created <RFC 3339>]
python3 -I tools/packs/buildpack.py validate <dir>/<id>.zip --entry <dir>/<id>.entry.json --kiln 0.2.0-dev.32.14
```

`--base` is the release whose players get the pack. `--ref` is the tree that has the new data (`HEAD` by default). The
same arguments always give the same bytes. `build` refuses a pack, and `validate` reports it, when:

- any pack JSON gives a key twice in one object. pr-q6 makes a doubled `qualified` key or name qualify nothing, and a
  pack can't be the way such a file gets through;
- the overlay changes, drops or removes values that a feature's definition measured on one of the pack's exes. A record
  never overrides a definition's own measured values (pr-q6), so a pack can't either;
- a qualification in the overlay lists an exe twice, or is empty;
- the regmap record is not for its exe and side, says `markedLocally`, or has a `provenBy` other than `lab`, `mirror`
  or `carry`;
- an engine profile is not for one of the pack's exes, is a beta profile, has a `target` that is not the side's exe,
  has an `image.timestamp` or `image.size` that is not a 32-bit count, or is a second profile of the same exe;
- a file is not the one its manifest lists, or the entry is not the zip's (size, sha256, manifest sha256, id, created,
  Kiln range).

When the base already ships the exe's engine profile byte for byte, `build` leaves it out. When the base ships a
different profile of the same exe, `build` warns: the installer will keep the pack's copy aside.

## The index and publishing

The launcher and kilnctl read `https://frostdev.io/kiln/downloads/packs/index.json`:

```
{"format": 1, "updated": "<RFC 3339>", "packs": [
  {"id", "file": "<id>.zip", "sha256", "size", "manifest_sha256", "created", "kiln": {"min", "max"},
   "builds": [{"side", "sha256"}], "withdrawn": false, "reason": ""}]}
```

`buildpack.py index add|withdraw|check` maintains the index. A withdrawal needs a reason, which players read. An entry
that does not parse is left out, and so is every entry whose id appears twice.

The release session publishes with `tools/packs/publish.sh PACKS_DIR --host <ssh host> [--dry-run]`. It runs only by
hand:

1. It checks the index and every pack.
2. It uploads new zips without replacing any existing file.
3. It uploads the index through a temporary name and a rename.
4. It reads both back over https and compares their sha256.

Nothing on the host is ever deleted: a withdrawn pack stays in the index, marked withdrawn. R2 and the old-release move
never touch `downloads/packs/`.

## Fetching and installing

**Who fetches.** The launcher fetches for every client install it knows and every server it runs from this computer,
as long as Kiln is installed there (an install receipt). It reads the index 20 s after it starts and then every two
hours. Every ten minutes it also looks for a game folder whose exe or Kiln changed (a game update, a Kiln update) and
syncs that folder at once. kilnctl fetches with `kilnctl build-packs <name>`, and also before `kilnctl start` on
Linux; a failure there is one line and the start goes on. The requests go to frostdev.io only, with the tool's name and
version as the user agent, and send nothing else.

**What a sync does** (`kiln_manage::buildpacks::sync`):

1. It reads the index (at most 1 MiB).
2. It removes the installed packs that the index withdraws, or that were made for another Kiln version than the
   installed one.
3. When the installed Kiln has a verified record of the exe, no pack is needed and it stops there.
4. Otherwise it picks the newest entry for the exe and the Kiln version, by `created` and then `id`. If that pack is
   not installed yet, it downloads it. The download is capped at the entry's size and must match the entry's sha256.
   The zip is then checked: allowed paths, plain files, stored or deflate, not encrypted, no duplicates, the manifest
   that the entry names, every file listed with its sha256, and JSON text only.
5. It installs the pack atomically into `<game>/kiln/packs/<id>/` (a work folder, then one rename), with
   `installed.json` holding the index entry.
6. It lands the engine profile (see [Engine profiles](#engine-profiles)).
7. It writes `<game>/kiln/packs/.sync.json`. The lines go to `launcher.log` or to kilnctl's output.

If the network fails, nothing new is installed; what is already installed keeps working.

**Withdrawal.** First `installed.json` is marked withdrawn, so the core refuses the pack even if its folder can't be
removed right away. Then the folder is removed. Any engine profile the pack landed goes with it.

**Where it shows.**

- The Play page and Settings > Game show a line when a pack stands in, and when one was removed and why.
- So does the server's overview page.
- In the contracts, these are `build.pack` / `from: "pack"` in `game_status` and `pack` in `ServerStatus`.
- The core writes `buildPack` to `kiln/state/boot.json`.

## What the core does at start

`native/core/src/packs.h`. Before the build record is read, `packs::select` decides once whether an installed pack
stands in for the running exe. A pack counts only if every check holds; any doubt keeps the release's data as it is:

- `installed.json` is format 1, its id is the folder's name, and it is not withdrawn.
- The manifest's sha256 is the entry's, its id and Kiln range are the entry's, and the running Kiln version is inside
  the range.
- The manifest lists this exe, and every file the core reads for it (the record, the overlay, the regmap record) is
  there, on an allowed path, with the size and sha256 the manifest gives.
- No JSON file gives a key twice. The record names this exe and side. The regmap record names this exe and does not
  say `markedLocally`.
- The overlay loads, and it does not change a value the definitions measured on this exe (`sigdb::check_overlay`).
- No unlisted file sits where the core or a service would read it.

**Which data wins:**

- The release's record of the exe, when it is verified. Always.
- Otherwise the newest valid pack, by `created` and then `id`. It wins when the release has no record of the exe at
  all, or when the release's record is unverified and the pack was created on a later UTC day than the release's
  build stamp (`+YYYYMMDD.<git>`). A Kiln without a dated stamp never gives way to a pack.

The active pack replaces the release's record, applies its overlay over the release's definitions (after `<side>.d/`),
and offers its regmap record to kiln.content. `KILN_PATH_PACK` (8, see `kiln_api.h`) returns the active pack's folder,
or `KILN_ERR_NOT_FOUND` when there is none. kiln.log says which pack is used and why the others are not.

## Regmap records

kiln.content's `load_dir` reads the pack's regmap record of the exe (through `KILN_PATH_PACK`) next to the one in
`kiln/regmap/<side>/`. Each is ranked; ties are settled by the rules after the table:

| Rank | Record |
|---|---|
| 3 | proven locally in a lab on this server (`markedLocally`, not `carry`). A pack's record never replaces it. |
| 2 | `provenBy: lab`, `mirror`, or no `provenBy` |
| 1 | `provenBy: carry` (pr-b5) |
| 0 | unverified, made for another common-rows digest, or (from a pack) an unknown `provenBy` |

A pack record is ranked at most 2. It is used when its rank is at least the local one and above 0; same or better
replaces. Otherwise it is kept aside and logged, and never applied. A pack record that can't be read is kept aside too.
So the order is: lab-proven here, then carry, then nothing.

## Engine profiles

kiln.engine reads `kiln/sigdb/engine/<side>/`. The bundled ShroudForge runtime reads its catalog at
`kiln/plugins/shroudforge/profiles/`; `tools/package/stage.sh` (pr-b4) lays the same files under `enshrouded/<side>/`
there. Neither one reads `kiln/packs`. So `kiln_manage::buildpacks::land` copies the profile of the pack that stands in
(the same choice the core makes, `standing_in`) into both places, following stage.sh. The ShroudForge copy is only
made when ShroudForge is installed. It never makes a second profile of an exe:

- If a catalog already has a profile of the exe, under any name (Kiln's own or ShroudForge's), the pack's profile is
  kept aside for that catalog. ShroudForge's mod-profiles and beta profiles don't count.
- A file with the same name that is not the pack's is never replaced.
- A newer pack's profile replaces the older pack's landing (same or better).
- The landing is removed once no pack stands in for the exe: it was withdrawn, it is for another Kiln, Kiln now has a
  verified record, or the game updated to another exe.
- Only files listed in `kiln/packs/.landed.json`, and still holding the bytes the pack wrote, are ever replaced or
  removed.

A Kiln install, update or uninstall first removes what packs landed. Otherwise the installer would meet those files as
foreign ones. After an install, the landing is put back if a pack still stands in.

## What needs code

A pack can't carry anything compiled into Kiln. `tools/packs/replay.py` lists the files outside the data that name an
exe. After 0.2.0-dev.32.14 (pr-q6's record qualifications and pr-b4's runtime engine profiles), that list for
27094742 and 27093864 is:

- `native/services/vfx/cook/bindings.json`: the client's particle binding layout, cooked into kiln.vfx;
- `tools/typegen/catalog.py`: the build-time `Kiln.Game` type catalog (the `types`, `typealias` and `programs` parts
  are carried, but no runtime reads them);
- `native/services/engine/profiles.g.h`: only the host tests' oracle since pr-b4;
- comments in four ABI headers and in SET's `contracts.cpp`.

A new build that needs a new hook strategy, a new binding or a new compiled-in game value still needs a release.

## Replay

```
python3 -I tools/packs/replay.py --base <old release> --tree <new tree> --exe server:<exe> --exe client:<exe> \
    [--head <ref>] [--out <dir>] [--json <file>]
```

`replay.py` builds the pack and validates it. Then, for each exe (read as data, never run), it resolves three things
with sigdb_check's resolver, the core's offline twin:

- **A**: the base's definitions alone;
- **B**: the base's definitions plus the pack's overlay;
- **C**: the tree's definitions.

It compares B with C feature by feature, symbol by symbol and constant by constant. It also compares the record, the
regmap record and the engine profile byte for byte. The exit status is 0 when B matches C on every exe.

0.2.0-dev.32.12 (e1365a4b) plus a pack for server 27094742 and client 27093864, built from 0.2.0-dev.32.13
(8bfea760), matches 32.13 on both exes:

| Exe | Features on: A / B / C | B vs C |
|---|---|---|
| server 27094742 | 247 / 254 / 254 of 254 | 0 features, 0 symbols, 0 constants differ; record, regmap and engine profile the same |
| client 27093864 | 370 / 392 / 392 of 396 | 0 features, 0 symbols, 0 constants differ; record, regmap and engine profile the same |

The features the pack turns on:

- on the server: abilities.ecs_pin, events.thread_report, players.xp_gained, quests.grant_no_xp, quests.objects,
  quests.quest_rewards and world.systems;
- on the client: those same seven, plus chat.ui.lognames, chat.ui.rich, items.client_moves, map.fog, map.fog.reveal,
  map.markers.refresh, map.open, markers.game_hidden, markers.game_visibility, markers.map_tooltip_text, ui.confirm,
  ui.entity_screens, ui.game_compass, ui.game_hints and ui.world_outline.mesh.

32.12's code still compared exes in code for seven services. Since 0.2.0-dev.32.14 those decisions are record
`qualified` entries, which a pack carries.

## Security

- Integrity is TLS to frostdev.io plus the sha256 and size in the index. There is no signature (owner, 12-01).
- Every pack can be withdrawn: launchers and kilnctl remove it at their next index read, and the core refuses a pack
  marked withdrawn.
- A pack holds JSON on a fixed list of paths and nothing that runs. Nothing a pack brings is ever executed.
- The core and the game never fetch. Only the launcher and kilnctl do, and they send no player data.
- Every check fails closed. A pack that does not check is skipped with a reason, and the release's data stays.

## Public members (since 0.2.0-dev.32.14)

- ABI: `KILN_PATH_PACK` (8).
- `kiln/state/boot.json`: `buildPack {id, created, reason, skipped[]}` (schema/state-boot.schema.json).
- Launcher contracts: `BuildCheck.pack` and `from: "pack"`; `ServerStatus.pack` (`PackNote {used, created, verified,
  removed, checked}`).
- kiln-manage: `buildpacks::{sync, land, unland_all, landed, standing_in, note, last_sync, install_zip, check_zip,
  parse_index, choose, apply_withdrawals, allowed_path, policy}` and their types.
- kilnctl: `kilnctl build-packs <name>`.
- Tools: `tools/packs/buildpack.py`, `tools/packs/publish.sh`, `tools/packs/replay.py`.

The mod API is unchanged.
