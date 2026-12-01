// Custom game folders (dev.29.17, docs/kiln/launcher/custom-game-folders.md) in browser-mock mode: a folder no Steam
// library knows is added, marked custom, offered the start dialog with "Start the game directly" as its default, never
// says Steam is needed, and says plainly when Kiln does not know its game build (Play and Settings). Steam's own copy
// keeps "Through Steam" and says nothing about its known build. `?mock=windows-start` shows the dialog as on Windows,
// `?mock=no-steam` a PC without Steam (umu-run and GE-Proton outside Steam).
import { expect, test, type Page } from "@playwright/test";

async function start(page: Page, mock: string | null = null, route = "/") {
  await page.goto(mock ? `/?mock=${mock}#${route}` : `/#${route}`);
  await page.locator(".k-splash").waitFor({ state: "detached" });
}

async function addFolder(page: Page, path: string) {
  await page.locator(".k-foot").getByRole("button", { name: "Add", exact: true }).click();
  const add = page.getByRole("dialog", { name: "Add a game folder" });
  // the path box takes its value on Enter or blur (ui PathPicker)
  await add.getByRole("textbox").fill(path);
  await add.getByRole("textbox").press("Enter");
  await add.getByRole("button", { name: "Add", exact: true }).click();
}

test("Steam's copy starts through Steam and its known build says nothing", async ({ page }) => {
  await start(page);
  const link = page.getByTestId("start-mode");
  await expect(link).toHaveText("Starts through Steam");
  await expect(page.getByTestId("unknown-build")).toHaveCount(0);
  await link.click();
  const dialog = page.getByRole("dialog", { name: "How Kiln starts this game" });
  await expect(dialog.getByRole("radio", { name: "Through Steam" })).toHaveAttribute("aria-checked", "true");
  await expect(dialog.getByTestId("direct-only")).toHaveCount(0);
  await dialog.getByRole("button", { name: "Cancel" }).click();
});

test("a folder no Steam library knows is custom, starts directly by default and says its build is unknown", async ({ page }) => {
  await start(page);
  await addFolder(page, "/games/Enshrouded-old");
  const dialog = page.getByRole("dialog", { name: "A custom game folder" });
  await expect(dialog).toBeVisible();
  await expect(dialog.getByText("This copy of the game is one Kiln starts itself.")).toBeVisible();
  await expect(dialog.getByRole("radio", { name: "Start the game directly" })).toHaveAttribute("aria-checked", "true");
  // a direct start needs no Steam and says nothing of it: Kiln starts the exe, nothing else
  await expect(dialog.getByTestId("direct-only")).toHaveText(/^Kiln starts the exe and sets up nothing else/);
  await expect(dialog.getByText(/Steam must|isn't running/)).toHaveCount(0);
  // Linux: no umu-run here, so the newest Proton; Kiln's own prefix, the command shown as it runs
  await expect(dialog.getByLabel("Proton or Wine")).toHaveValue("");
  await expect(dialog.getByRole("option", { name: "Automatic (GE-Proton10-25)" })).toHaveCount(1);
  await expect(dialog.getByTestId("runner-auto")).toHaveText(/umu-run when it is installed, else the newest Proton found, else Wine\. Now: GE-Proton10-25/);
  await expect(dialog.getByTestId("start-command")).toContainText("WINEDLLOVERRIDES=dinput8=n,b");
  await expect(dialog.getByTestId("start-command")).toContainText("proton run /games/Enshrouded-old/enshrouded.exe");
  await expect(dialog.getByTestId("start-command")).not.toContainText("SteamAppId");
  await dialog.getByRole("button", { name: "Keep the default" }).click();
  await expect(dialog).toBeHidden();

  // Play: the new folder is selected, starts directly, and its build is one Kiln does not know
  await expect(page.getByTestId("start-mode")).toHaveText("Starts directly");
  const unknown = page.getByTestId("unknown-build");
  // plain words; the exe's sha256 only in the hover
  await expect(unknown).toHaveText("This game version is not verified by Kiln yet. Saves may not be safe and things may not work right.");
  await expect(unknown).not.toHaveText(/[0-9a-f]{12}/);
  await expect(unknown).toHaveAttribute("title", /^The game's exe \(sha256\): [0-9a-f]{64}$/);
  await expect(page.locator("select.k-kicker-select")).toContainText("custom folder");

  // another Proton or Wine and a prefix of the player's, kept with the install
  await page.getByTestId("start-mode").click();
  const again = page.getByRole("dialog", { name: "How Kiln starts this game" });
  await again.getByLabel("Proton or Wine").selectOption({ label: "Wine (/usr/bin/wine) · Wine" });
  await again.getByRole("radio", { name: "Pick a folder" }).click();
  await again.locator("#start-prefix").fill("/games/prefixes/old");
  await again.locator("#start-prefix").press("Enter");
  await again.getByRole("button", { name: "Save" }).click();
  await expect(again).toBeHidden();
  await page.getByTestId("start-mode").click();
  const third = page.getByRole("dialog", { name: "How Kiln starts this game" });
  await expect(third.getByLabel("Proton or Wine")).toHaveValue("/usr/bin/wine");
  await expect(third.locator("#start-prefix")).toHaveValue("/games/prefixes/old");
  await expect(third.getByTestId("start-command")).toContainText("WINEPREFIX=/games/prefixes/old");
  // through Steam after all: Steam starts its own copy, said before it is saved
  await third.getByRole("radio", { name: "Through Steam" }).click();
  await expect(third.getByText("not this folder", { exact: false })).toBeVisible();
  await third.getByRole("button", { name: "Save" }).click();
  await expect(page.getByTestId("start-mode")).toHaveText("Starts through Steam");
});

test("Settings' game list marks a custom folder and its unknown build", async ({ page }) => {
  await start(page, null, "/settings/game");
  const folder = page.getByPlaceholder("…/common/Enshrouded");
  await folder.scrollIntoViewIfNeeded();
  await folder.fill("/games/Enshrouded 2025");
  await folder.press("Enter");
  // the Add next to the path box (the outer input group of Settings' "Add a folder")
  await folder.locator("xpath=ancestor::div[contains(@class,'k-input-group')][2]").getByRole("button", { name: "Add", exact: true }).click();
  const dialog = page.getByRole("dialog", { name: "A custom game folder" });
  await expect(dialog).toBeVisible();
  await dialog.getByRole("button", { name: "Keep the default" }).click();
  const row = page.locator("[data-testid^='game-row-client-']").filter({ hasText: "Enshrouded 2025" });
  await expect(row.getByText("custom folder")).toBeVisible();
  await expect(row.getByRole("button", { name: "Starts directly" })).toBeVisible();
  await expect(row.getByTestId("unknown-build")).toContainText("This game version is not verified by Kiln yet.");
  await expect(row.getByTestId("unknown-build")).not.toHaveText(/[0-9a-f]{12}/);
  await expect(row.getByTestId("unknown-build")).toHaveAttribute("title", /[0-9a-f]{64}/);
  // Steam's copy: neither
  const steam = page.getByTestId("game-row-client-steam");
  await expect(steam.getByRole("button", { name: "Starts through Steam" })).toBeVisible();
  await expect(steam.getByTestId("unknown-build")).toHaveCount(0);
});

test("a known build in a custom folder says nothing extra", async ({ page }) => {
  await start(page, "known-custom");
  await addFolder(page, "/games/Enshrouded-kept");
  await page.getByRole("dialog", { name: "A custom game folder" }).getByRole("button", { name: "Keep the default" }).click();
  await expect(page.getByTestId("start-mode")).toHaveText("Starts directly");
  await expect(page.getByTestId("unknown-build")).toHaveCount(0);
});

test("Steam's copy says its build", async ({ page }) => {
  await start(page);
  await expect(page.getByTestId("game-build")).toHaveText("Enshrouded · build 26404966, verified");
});

// (0.2.0-dev.32.7) the owner's report: after two game updates the header said the old build "verified" (the install
// record's build id, the last boot's word) while the banner under it said Kiln does not know the build
test("a game updated since it was added: the header says the manifest's build, not verified yet, as the banner does", async ({ page }) => {
  await start(page, "game-updated");
  const header = page.getByTestId("game-build");
  await expect(header).toHaveText("Enshrouded · build 27063612, not verified yet");
  await expect(header).not.toContainText("26404966");
  await expect(header).not.toContainText("20f1d447dffb");
  // the exe's identity only in the hover
  await expect(header).toHaveAttribute("title", /20f1d447dffb/);
  const banner = page.getByTestId("unknown-build");
  await expect(banner).toHaveText("This game version is not verified by Kiln yet. Saves may not be safe and things may not work right.");
  await expect(banner).toHaveAttribute("title", /20f1d447dffb/);
  // the Runtime page's chain says the same
  await page.goto("/?mock=game-updated#/runtime");
  await expect(page.getByText("Build 27063612, not verified yet")).toBeVisible();
});

test("on Windows a direct start runs the exe in the game folder: nothing to pick", async ({ page }) => {
  await start(page, "windows-start");
  await addFolder(page, "/games/Enshrouded-old");
  const dialog = page.getByRole("dialog", { name: "A custom game folder" });
  await expect(dialog.getByRole("radio", { name: "Start the game directly" })).toHaveAttribute("aria-checked", "true");
  await expect(dialog.getByLabel("Proton or Wine")).toHaveCount(0);
  await expect(dialog.getByText("Prefix", { exact: true })).toHaveCount(0);
  await expect(dialog.getByTestId("start-command")).toContainText("enshrouded.exe");
  await expect(dialog.getByTestId("direct-only")).toBeVisible();
});

test("a PC without Steam: add the folder, umu-run starts it, and nothing says Steam", async ({ page }) => {
  await start(page, "no-steam");
  // no game found: Add a folder
  await page.getByRole("button", { name: "Add a folder" }).click();
  const add = page.getByRole("dialog", { name: "Add a game folder" });
  await add.getByRole("textbox").fill("/games/Enshrouded");
  await add.getByRole("textbox").press("Enter");
  await add.getByRole("button", { name: "Add", exact: true }).click();
  const dialog = page.getByRole("dialog", { name: "A custom game folder" });
  await expect(dialog).toBeVisible();
  // nothing to choose but the direct start, and no word of Steam anywhere in the dialog
  await expect(dialog.getByRole("radio", { name: "Through Steam" })).toHaveCount(0);
  await expect(dialog.getByText(/Steam/)).toHaveCount(0);
  // automatic is umu-run (umu-launcher), running the GE-Proton found outside Steam, with umu's default game id
  await expect(dialog.getByRole("option", { name: "Automatic (umu-run with GE-Proton10-25)" })).toHaveCount(1);
  await expect(dialog.getByTestId("runner-auto")).toHaveText(/Now: umu-run, running GE-Proton10-25\.$/);
  const cmd = dialog.getByTestId("start-command");
  await expect(cmd).toContainText("GAMEID=umu-default");
  await expect(cmd).toContainText("PROTONPATH=/home/player/.config/heroic/tools/proton/GE-Proton10-25");
  await expect(cmd).toContainText("/usr/bin/umu-run /games/Enshrouded/enshrouded.exe");
  for (const never of ["SteamAppId", "SteamGameId", "steam://"]) await expect(cmd).not.toContainText(never);
  // Proton picked by hand: told about Kiln's own client folder, not a Steam install
  await dialog.getByLabel("Proton or Wine").selectOption({ label: "GE-Proton10-25 · compatibility tools" });
  await dialog.getByRole("button", { name: "Save" }).click();
  await expect(dialog).toBeHidden();
  await page.getByTestId("start-mode").click();
  const again = page.getByRole("dialog", { name: "How Kiln starts this game" });
  await expect(again.getByTestId("start-command")).toContainText("STEAM_COMPAT_CLIENT_INSTALL_PATH=/home/player/.local/share/kiln-prefixes/_compat-client");
  await again.getByRole("button", { name: "Cancel" }).click();
  // Play: starts directly, no banner about Steam, and the start's toast says nothing of it either
  await expect(page.getByTestId("start-mode")).toHaveText("Starts directly");
  await expect(page.locator(".k-hero")).not.toContainText("Steam");
});
