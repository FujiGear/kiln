// The pickers' pictures (src/admin/pick/icons.tsx) beyond the item icons: creature portraits from the host's root
// (AdminHost.creatureIconsRoot, the asset API's layout), the type glyphs without one (beast, humanoid, undead, boss),
// the neutral tile where no type fits, and no mod overlay asked of a root on another origin.
//   bun test unit/admin-pick-icons.test.tsx
import { afterEach, expect, test } from "bun:test";
import { renderToStaticMarkup } from "react-dom/server";
import { configureAdmin } from "../src/api/admin";
import { CreaturePickerView, type CreatureRow } from "../src/admin/pick/CreaturePicker";
import { CreatureGlyph, CreatureIcon, creatureGlyph, creatureIconUrl, creatureIconsRoot, isRemoteRoot } from "../src/admin/pick/icons";

afterEach(() => configureAdmin({ transport: null }));
const noop = () => {};
const ROOT = "https://assets.kiln.nexus/v1/creatures/1287369";

test("a creature's glyph: a boss first, then its faction, then its kind; none where nothing fits", () => {
  expect(creatureGlyph({ boss: true, faction: "Skeleton" })).toBe("boss");
  expect(creatureGlyph({ faction: "Skeleton" })).toBe("undead");
  expect(creatureGlyph({ faction: "Fogger", kind: "enemy" })).toBe("undead");
  expect(creatureGlyph({ faction: "WildBeast", kind: "enemy" })).toBe("beast");
  expect(creatureGlyph({ faction: "Vukah", kind: "enemy" })).toBe("beast");
  expect(creatureGlyph({ faction: "Scavenger", kind: "enemy" })).toBe("humanoid");
  expect(creatureGlyph({ kind: "wildlife" })).toBe("beast");
  expect(creatureGlyph({ kind: "animal", faction: "None" })).toBe("beast");
  expect(creatureGlyph({ kind: "villager", faction: "Player" })).toBe("humanoid");
  expect(creatureGlyph({ kind: "villager" })).toBe("humanoid");
  expect(creatureGlyph({ kind: "enemy", faction: "Ancients" })).toBeNull();
  expect(creatureGlyph({ kind: "enemy", faction: "HitAll" })).toBeNull();
  expect(creatureGlyph(null)).toBeNull();
});

test("the portraits' root and URL: the 64 px variant by template name; no URL for a name that is not a file name", () => {
  expect(creatureIconsRoot()).toBeNull();
  configureAdmin({ transport: null, host: { creatureIconsRoot: () => ROOT } });
  expect(creatureIconsRoot()).toBe(`${ROOT}/`);
  expect(creatureIconUrl(`${ROOT}/`, "Enemy_Fogger_Ranger")).toBe(`${ROOT}/Enemy_Fogger_Ranger@64.webp`);
  for (const bad of ["kiln:frost_wolf", "../x", "a b", "", "a..b", "x".repeat(161)]) expect(creatureIconUrl(`${ROOT}/`, bad)).toBeNull();
});

test("without a portrait root: the type's glyph, or the neutral tile; with one: the portrait", () => {
  const boss = renderToStaticMarkup(<CreatureIcon creature={{ name: "Enemy_Boss", boss: true }} />);
  expect(boss).toContain('data-glyph="boss"');
  expect(boss).not.toContain("<img");
  const none = renderToStaticMarkup(<CreatureIcon creature={{ name: "Enemy_Construct", faction: "Ancients" }} />);
  expect(none).toContain("ka-icon-none");
  expect(none).not.toContain("data-glyph");
  configureAdmin({ transport: null, host: { creatureIconsRoot: () => ROOT } });
  const img = renderToStaticMarkup(<CreatureIcon creature={{ name: "Enemy_Fogger_Ranger", faction: "Fogger" }} size={26} />);
  expect(img).toContain(`src="${ROOT}/Enemy_Fogger_Ranger@64.webp"`);
  expect(img).toContain('loading="lazy"');
  // a mod's variant id is no file name: its glyph
  expect(renderToStaticMarkup(<CreatureIcon creature={{ name: "kiln:frost_wolf", kind: "wildlife" }} />)).toContain('data-glyph="beast"');
});

test("every glyph is drawn on the tile, hidden from screen readers", () => {
  for (const t of ["beast", "humanoid", "undead", "boss"] as const) {
    const h = renderToStaticMarkup(<CreatureGlyph type={t} size={20} />);
    expect(h).toContain('aria-hidden="true"');
    expect(h).toContain('width="20"');
    expect(h).toContain("<rect");
    expect(h).toContain("<path");
  }
});

test("the creature picker shows the stored creature's picture", () => {
  const rows: CreatureRow[] = [{ guid: "6e2a3b1d-1111-4222-8333-444455556666", name: "Enemy_Skeleton_Melee", display: "Skeleton", kind: "enemy", faction: "Skeleton", level: 3 }];
  expect(renderToStaticMarkup(<CreaturePickerView value="Enemy_Skeleton_Melee" onChange={noop} rows={rows} has />)).toContain('data-glyph="undead"');
});

test("a root on another web origin has no mod overlay to ask for", () => {
  expect(isRemoteRoot("https://assets.kiln.nexus/v1/items/1287369/", "https://panel.example.com")).toBe(true);
  expect(isRemoteRoot("https://assets.kiln.nexus/v1/items/1287369/", null)).toBe(true);
  expect(isRemoteRoot("https://panel.example.com/art/", "https://panel.example.com")).toBe(false);
  expect(isRemoteRoot("/assets-local/editor/", "http://localhost:1420")).toBe(false);
  expect(isRemoteRoot("kiln-asset://localhost/editor/", "tauri://localhost")).toBe(false);
  // the launcher on Windows and Android: Tauri's convertFileSrc gives http(s)://<protocol>.localhost/ while the page
  // is http(s)://tauri.localhost, another origin, yet the launcher's own game art with its mods' overlay
  expect(isRemoteRoot("http://kiln-asset.localhost/editor/", "http://tauri.localhost")).toBe(false);
  expect(isRemoteRoot("https://kiln-asset.localhost/editor/", "https://tauri.localhost")).toBe(false);
  // an asset API stand-in on a loopback address (Kilnwarden's tests) is still another origin's
  expect(isRemoteRoot("http://127.0.0.1:18080/v1/items/1287369/", "http://127.0.0.1:15871")).toBe(true);
});
