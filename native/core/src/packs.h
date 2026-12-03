// SPDX-License-Identifier: MIT
// gate: exempt kiln record (Kiln's own pack files under <game>/kiln/packs: never game memory)
// Data-only build packs (docs/kiln/build-packs.md, since 0.2.0-dev.32.15): the launcher or kilnctl installs a pack into
// <game>/kiln/packs/<id>/ (the zip's files, kiln-pack.json, and installed.json: the index entry it was installed from).
// At boot, before the build record is read and before sigdb resolves, select() decides once whether one installed
// pack stands in for the release's data of the running exe; the core never fetches anything (no network code here).
//
// A pack counts only when every check holds (fail closed: any doubt and the release's data stays as it is):
//   - installed.json is format 1 with the index entry (id = the folder's name, manifest_sha256, not withdrawn);
//   - kiln-pack.json's sha256 is the entry's manifest_sha256, its id and Kiln range are the entry's, and the running
//     Kiln version is inside the range;
//   - the manifest lists this exe (side and sha256), and every file the core and its services read for it (the record,
//     the side's definitions overlay, the exe's regmap record and engine profile) is on a path a pack may hold, there,
//     and of the manifest's size and sha256; the record names this exe and side; the overlay loads (check_overlay).
// Which data wins: the release's record of the exe when it is verified, always. Otherwise the newest valid pack
// (created, then id) when the release has no record of the exe, or when its record is not verified and the pack was
// created on a later UTC day than the release's build stamp (+YYYYMMDD.<git>; a stamp without a date never yields).
// The active pack's files replace the release's for that exe as one unit: the record, the overlay over the release's
// definitions and the regmap record (kiln.content, through KILN_PATH_PACK, when it ranks the same or better). The
// engine profile is no file the core reads: the installer lands the standing-in pack's copy where kiln.engine and
// ShroudForge read profiles, only where the catalog has no profile of the exe (kiln_manage::buildpacks::land).
#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace kiln::packs {

struct Skipped {
    std::string folder;  // the folder under <kiln>/packs
    std::string reason;  // why it is not used for this exe (one line, for kiln.log and boot.json)
};

struct Selection {
    std::string id;              // the active pack, empty for none
    std::string created;         // its manifest's created
    std::filesystem::path dir;   // <kiln>/packs/<id>
    std::string reason;          // one line: why this pack, or why none
    std::vector<Skipped> skipped;
    bool active() const { return !id.empty(); }
};

// Loads an overlay file as sigdb would (sigdb::check_overlay); false with a reason when it would not load.
using OverlayCheck = std::function<bool(const std::filesystem::path& file, std::string* why)>;

// The decision for the running exe. kiln_dir: <game>/kiln. release_record: the release's own record of this exe
// (<kiln>/sigdb/builds/<side>/<sha256>.json). kiln_version: the core's version (kVersion); kiln_build: its build stamp
// (KILN_BUILD, "+YYYYMMDD.<git>"). Reads files only; writes nothing.
Selection select(const std::filesystem::path& kiln_dir, const std::filesystem::path& release_record, uint32_t side,
                 std::string_view sha256, std::string_view kiln_version, std::string_view kiln_build,
                 const OverlayCheck& check_overlay);

// The selection boot made (an empty one before), set once at boot.
const Selection& active();
void set_active(Selection s);

// The paths a pack may hold (the same list as tools/packs/buildpack.py PATH and the launcher's installer).
bool allowed_path(std::string_view rel);

}  // namespace kiln::packs
