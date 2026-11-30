// SPDX-License-Identifier: MIT
// Lane C1's pass over the shell plates (01 the Mods library, 07 at 3440x1440, 08 Settings at 4K, 12 with a controller): the
// Kiln shell (managed/services/Kiln.Ui/KilnShell.cs) open on the plate's section over the design's review profile, the
// header's world and connection as the plates show them ("Embervale", connected: KilnShell.MetaOverride), the hint bar
// of the plate's device. The shell's regions (mast, nav, hints) are scored; the page inside is today's page until the
// page lanes' land, so the regions plates.json gives another lane are left not implemented here (scored in that lane's
// pass). Replaces the baseline scenes of PlatesScenes.cs (its own file, so the lanes' files never meet).
// Integration: a page lane's scene for the same plate (C2's PlatesMods.cs sets PlateScenes.All for mods, mods-ultrawide,
// controller) draws this same shell with its page; keep one scene per plate there, with the shell's regions implemented
// and this file's MetaOverride.
using System.Runtime.CompilerServices;

#pragma warning disable CA2255 // the preview's own start: its scene table gets the shell's scenes

namespace Kiln.UiPreview;

internal static unsafe class PlatesShell
{
    [ModuleInitializer]
    internal static void Register()
    {
        PlateScenes.Use("mods", "C1", r => Scene(r, ShellSection.Mods, "Flame Altars"));
        PlateScenes.Use("mods-ultrawide", "C1", r => Scene(r, ShellSection.Mods, "Flame Altars"));
        PlateScenes.Use("settings-4k", "C1", r => Scene(r, ShellSection.Settings, "Flame Altars"));
        PlateScenes.Use("controller", "C1", r => Scene(r, ShellSection.Mods, "Hearth & Home"));
    }

    private sealed class Undo(Action undo) : IDisposable
    {
        public void Dispose() => undo();
    }

    private static void Scene(PlateRun r, ShellSection section, string selected)
    {
        Catalog(r);
        var page = ModManagerHost.Page;  // today's Mods page inside the shell, on the plate's mod
        page.Section = ModManagerSection.Mods;
        page.Filter = EngineFilter.All;
        page.Search = "";
        page.Selected = PlatesFixture.CatalogId(selected);
        KilnShell.MetaOverride = ("Embervale", KilnShell.ShellConnection.Connected);
        r.Owned.Add(new Undo(() => KilnShell.MetaOverride = null));
        foreach (var region in r.Spec.Regions)
            if (!string.Equals(region.Owner, "C1", StringComparison.OrdinalIgnoreCase))
                r.NotImplemented(region.Name, $"{region.Owner}'s page or glyphs: scored in that lane's pass (today's page is drawn here)");
        KilnShell.Request(section);
        r.Menu = true;
        r.Settle(8);  // the rail's and header's icons are asked by path: a few frames more for their reads
        Plates.Mouse(-1000, -1000, 0);
        r.Settle(2);
    }

    // The design's review profile as the files ModCatalog reads (as the baseline scenes do).
    private static void Catalog(PlateRun r)
    {
        var root = Path.Combine(r.Work, "session");
        var kilnMods = PlatesFixture.Write(root, r.MockDir);
        ModCatalog.Sources = () => new CatalogSources
        {
            KilnRoot = Path.Combine(root, "kiln"), KilnMods = () => kilnMods, Side = "client", ProcessStartUtc = DateTime.UtcNow.AddMinutes(-5),
        };
        ModCatalog.WaitForSnapshot();
        if (r.MockDir.Length == 0) r.Notes.Add("the mock's folder is not here: the fixture mods have no icons of their own");
    }
}
