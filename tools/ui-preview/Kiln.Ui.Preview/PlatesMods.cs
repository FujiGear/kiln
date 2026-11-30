// SPDX-License-Identifier: MIT
// The Mods plates (01 the library, 07 at 3440x1440, 12 with keyboard / controller focus, 15 scrolled to rows 12-19) drawn by
// lane C2's page (managed/services/Kiln.Ui/PageMods.cs) inside C1's shell, over the design's review profile
// (PlatesFixture.cs) and the mock's own facts about its mods: Flame Altars' ledger entry in the pause menu and its
// restart-pending radius, the mods with settings forms (settings.js), the authors and descriptions of the mods of other
// engines, EML and the "other" engine reporting their mods on or off as the mock has them. Replaces the baseline scenes of
// PlatesScenes.cs when the preview starts (its own file, so the lanes' files never meet).
// What stays different from the plates, by design or by data: Kiln's catalog lists engines in its own order (Kiln's mods,
// then EML, XHL, ShroudForge, the others), where the mock interleaves them; XHL mods are off (XHL-Core runs them, not Kiln)
// and ShroudForge's are not reported (no ShroudForge state in the fixture); an EML mod has no load order and no Settings
// form; "Runs on" uses Kiln's words (Game and server).
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text.Json;

#pragma warning disable CA2255 // the preview's own start: its scene table gets the Mods scenes

namespace Kiln.UiPreview;

internal static unsafe class PlatesMods
{
    [ModuleInitializer]
    internal static void Register()
    {
        PlateScenes.All["mods"] = r => Scene(r, "Flame Altars");
        PlateScenes.All["mods-ultrawide"] = r => Scene(r, "Flame Altars");
        PlateScenes.All["controller"] = r => Scene(r, "Hearth & Home", focused: true);
        PlateScenes.All["mods-scrolled"] = r => Scene(r, "Lantern Keeper", rowsAbove: 2);
    }

    private const int ImGuiKeyUp = 515, ImGuiKeyDown = 516;

    /// <summary>The shell open on the Mods page with <paramref name="selected"/> chosen. <paramref name="rowsAbove"/> (plate
    /// 15): the library scrolled by pressing and dragging its rail, as a player would, until that many rows are above the
    /// selected one with the first of them cut. <paramref name="focused"/> (plate 12): a controller in use (the shim's input
    /// snapshot, when it has one) and the selected row focused by keys: the cream focus fill.</summary>
    private static void Scene(PlateRun r, string selected, int rowsAbove = -1, bool focused = false)
    {
        Catalog(r);
        Pad(focused);
        r.Owned.Add(new Undo(() => Pad(false)));
        foreach (var region in new[] { "mast", "nav", "hints" })
            r.NotImplemented(region, "C1's shell (or D1's glyphs) draws it: scored in their pass, this scene is C2's");
        if (KilnShell.Provided(ShellSection.Mods) is not PageMods page)
        {
            r.NotImplementedAll("the Mods page (PageMods) is not in this tree");
            r.Settle();
            return;
        }
        page.MenuSource = () => [new GameMenuRow(1, MenuLocation.PauseMenu, "Open altar ledger", "Flame Altars", true, false)];
        page.HasSettings = id => id is "flame-altars" or "hearth-and-home" or "cartographers-journal";
        page.RestartSource = () => ["flame-altars"];
        page.Invalidate();
        r.Owned.Add(new Undo(() =>
        {
            var fresh = new PageMods();
            (page.MenuSource, page.HasSettings, page.RestartSource) = (fresh.MenuSource, fresh.HasSettings, fresh.RestartSource);
            page.Invalidate();
        }));
        KilnShell.Request(ShellSection.Mods, "mod:" + PlatesFixture.Id(selected));
        r.Menu = true;
        r.Settle();
        PageMods.About.WaitForReads();  // the authors and descriptions, read on a worker
        for (var i = 0; i < 4; i++) r.Frame();
        var index = page.Library.SelectedIndex;
        // the selected row `rowsAbove` rows down, 7 units under the list's top edge (the row above the first cut)
        if (rowsAbove >= 0 && index >= 0) ScrollLibrary(r, page, index * 82f - rowsAbove * 82 - 4);
        if (index >= 0) page.Library.SelectIndex(index);  // free scrolling moved the selection; the plate keeps its mod
        Plates.Mouse(-1000, -1000, 0);
        if (focused)
        {
            Plates.Key(ImGuiKeyDown, 1); r.Frame(); Plates.Key(ImGuiKeyDown, 0);  // the keyboard was used: focus is shown
            Plates.Key(ImGuiKeyUp, 1); r.Frame(); Plates.Key(ImGuiKeyUp, 0);
            page.Library.SelectIndex(index);
        }
        r.Settle(2);
        r.Notes.Add("rows: " + string.Join(", ", page.Library.Rows.Select(x => $"{x.Title} [{x.Badge}]")));
    }

    // The review profile as the files ModCatalog reads (PlatesFixture), the manifests of the mods of other engines with the
    // mock's authors and descriptions, and the reports of the engines Kiln runs them with (EML; kiln-dllmod for "other").
    private static void Catalog(PlateRun r)
    {
        var root = Path.Combine(r.Work, "session");
        var kilnMods = PlatesFixture.Write(root, r.MockDir);
        var library = Path.Combine(root, "library");
        foreach (var m in PlatesFixture.Mods)
        {
            var kind = m.Engine switch { "ShroudForge" => "shroudforge", "EML" => "eml", "XHL" => "xhl", _ => null };
            if (kind is null) continue;
            var folder = Path.Combine(library, kind, PlatesFixture.Id(m.Name), m.Version);
            var file = Path.Combine(folder, "mod.json");
            if (!Directory.Exists(folder) || File.Exists(file)) continue;
            File.WriteAllText(file, JsonSerializer.Serialize(new
            {
                id = PlatesFixture.Id(m.Name), name = m.Name, version = m.Version, authors = new[] { m.Author }, description = m.Desc,
            }));
        }
        foreach (var (engine, kind) in new[] { ("EML", "eml"), ("Other", "dllmod") })
        {
            var lines = PlatesFixture.Mods.Where(m => m.Engine == engine).Select(m => new
            {
                id = PlatesFixture.Id(m.Name), name = m.Name, version = m.Version, state = m.Status == "Off" ? "disabled" : "loaded",
                folder = Path.Combine(library, kind, PlatesFixture.Id(m.Name), m.Version), side = "client",
            }).ToArray();
            File.WriteAllText(Path.Combine(root, "kiln", "state", kind + ".json"),
                JsonSerializer.Serialize(new { format = 1, pid = Environment.ProcessId, status = "running", mods = lines }));
        }
        ModCatalog.Sources = () => new CatalogSources
        {
            KilnRoot = Path.Combine(root, "kiln"), KilnMods = () => kilnMods, Side = "client", ProcessStartUtc = DateTime.UtcNow.AddMinutes(-5),
        };
        ModCatalog.SetForTests(null);
        ModCatalog.WaitForSnapshot();
        if (r.MockDir.Length == 0) r.Notes.Add("the mock's folder is not here: the fixture mods have no icons of their own");
    }

    // Presses the library's rail and drags it until the list is at `units` (its thumb maps linearly onto the scroll range).
    private static void ScrollLibrary(PlateRun r, PageMods page, float units)
    {
        var list = page.ListRect;
        var x = list.Right - 6;
        var y = list.Y + list.Height / 2;
        Plates.Mouse(x, y, 0); r.Frame();
        Plates.Mouse(x, y, 1); r.Frame();
        var s0 = page.ScrollList.Scroll;
        Plates.Mouse(x, y + 40, 1); r.Frame();
        var s1 = page.ScrollList.Scroll;
        if (MathF.Abs(s1 - s0) < 0.01f)
        {
            r.Notes.Add($"the library's rail did not move the list (scroll {s0}, max {page.ScrollList.ScrollMax})");
            Plates.Mouse(x, y, 0); r.Frame();
            return;
        }
        var slope = (s1 - s0) / 40;
        for (var i = 0; i < 3; i++)
        {
            var now = page.ScrollList.Scroll;
            if (MathF.Abs(now - units) < 0.5f) break;
            y += (units - now) / slope;
            Plates.Mouse(x, y, 1); r.Frame();
        }
        Plates.Mouse(x, y, 0); r.Frame();
        r.Notes.Add($"the library is at {page.ScrollList.Scroll:0.#} units (asked {units}), rows {page.ScrollList.Visible.First + 1}-" +
                    $"{page.ScrollList.Visible.Last + 1} of {page.ScrollList.Count}");
    }

    // A controller in use, through the shim's input snapshot (kiln_preview_pad); nothing on a shim without it.
    private static void Pad(bool on)
    {
        if (NativeLibrary.TryGetExport(Plates.Lib, "kiln_preview_pad", out var f))
            ((delegate* unmanaged[Cdecl]<int, void>)f)(on ? 1 : 0);
    }

    private sealed class Undo(Action undo) : IDisposable
    {
        public void Dispose() => undo();
    }
}
