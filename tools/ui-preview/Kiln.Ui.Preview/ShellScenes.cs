// SPDX-License-Identifier: MIT
// Scenes of the redesign's Kiln shell that are no plate of the design (preview.sh --shell-scene NAME|all): drawn exactly as
// the plates are (kiln.ui.theme, kiln.ui.widgets, the render harness's game data or placeholders, the design's review
// profile) but not scored, for what came after the plates. Today: a mod's own sections in the rail (Ui.AddMenuSection,
// 0.2.0-dev.32.3): Flame Altars' two and Hearth & Home's one under the Mods caption between Conflicts and Developer, the
// rail full (16, it scrolls), a large Kiln size (the rows give way), a controller. The plates themselves have no mod section
// (gate.sh proves they did not move). Output: $KILN_OUT/preview/shell/<scene>.png.
using System.Runtime.CompilerServices;
using System.Text.Json;

namespace Kiln.UiPreview;

internal static unsafe class ShellScenes
{
    private sealed record ShellScene(int W, int H, Action<PlateRun> Draw)
    {
        public float? UiScale { get; init; }
        public string? Input { get; init; }
    }

    private static readonly Dictionary<string, ShellScene> All = new(StringComparer.Ordinal)
    {
        ["menu-sections"] = new(1920, 1080, r => Sections(r, 3, "flame-altars", "altars")),
        ["menu-sections-list"] = new(1920, 1080, r => Sections(r, 3, "flame-altars", "map")) { Input = "xbox" },
        ["menu-sections-many"] = new(1920, 1080, r => Sections(r, 16, "hearth-and-home", null)),
        // the player's Kiln size at 150 %: the canvas is 720 units tall, the rows give way and then the rail scrolls
        ["menu-sections-large"] = new(1920, 1080, r => Sections(r, 3, "flame-altars", "altars")) { UiScale = 1.5f },
        ["menu-sections-none"] = new(1920, 1080, r => Sections(r, 0, null, null)),
        // a mod's Settings form of 13 rows (the row density, 0.2.0-dev.32.3), at 100 % and at the player's Kiln size 150 %
        ["settings-many"] = new(1920, 1080, r => PlatesSettings.ManyScene(r)),
        ["settings-many-large"] = new(1920, 1080, r => PlatesSettings.ManyScene(r)) { UiScale = 1.5f },
        // the smallest canvas (1280 x 720 units) with the Needs restart badge's row in view: the badge beside the name never
        // runs into the slider
        ["settings-restart-large"] = new(1920, 1080, r => PlatesSettings.ManyScene(r, "inventoryAndCrafting.chestRange")) { UiScale = 1.5f },
    };

    /// <summary>Renders the scenes named (<paramref name="which"/>: a name or "all") that have this window size into
    /// <paramref name="outDir"/>. 0: at least one rendered.</summary>
    public static int Run(string which, string outDir, int w, int h, string? glyphs)
    {
        var mock = MockDir();
        var rendered = 0;
        foreach (var (name, scene) in All)
        {
            if (which != "all" && which != name) continue;
            if (scene.W != w || scene.H != h)
            {
                if (which == name) Console.Error.WriteLine($"shell: {name} is drawn at {scene.W}x{scene.H} (--size {scene.W}x{scene.H})");
                continue;
            }
            var work = Path.Combine(outDir, "work", name);
            if (Directory.Exists(work)) Directory.Delete(work, true);
            Directory.CreateDirectory(work);
            var spec = new PlateSpec(name, name, [w, h], []) { UiScale = scene.UiScale, Input = scene.Input };
            var sw = System.Diagnostics.Stopwatch.StartNew();
            using (var run = new PlateRun(spec, work, w, h, mock))
            {
                Plates.Reset(spec);
                Plates.SetInput(Plates.Lib, glyphs ?? scene.Input ?? "keyboard");
                scene.Draw(run);
                var png = Path.Combine(outDir, name + ".png");
                Program.WritePng(png, run.Pixels, w, h);
                Console.WriteLine($"{png}  ({sw.Elapsed.TotalSeconds:0.0} s{(run.Notes.Count > 0 ? "; " + string.Join("; ", run.Notes) : "")})");
            }
            rendered++;
        }
        if (rendered == 0) Console.Error.WriteLine($"shell: no scene {which} at {w}x{h} (scenes: {string.Join(", ", All.Keys)})");
        return rendered > 0 ? 0 : 1;
    }

    // plates.json's mock_dir (the design's mock, outside the tree: the review profile's icons), or KILN_UI_MOCK
    private static string MockDir([CallerFilePath] string source = "")
    {
        if (Environment.GetEnvironmentVariable("KILN_UI_MOCK") is { Length: > 0 } m) return m;
        try
        {
            var plates = Path.Combine(Path.GetDirectoryName(source)!, "..", "plates.json");
            using var doc = JsonDocument.Parse(File.ReadAllText(plates));
            return doc.RootElement.TryGetProperty("mock_dir", out var d) ? d.GetString() ?? "" : "";
        }
        catch (Exception) { return ""; }
    }

    private sealed class Several(List<IDisposable> all) : IDisposable
    {
        public void Dispose()
        {
            foreach (var d in all) d.Dispose();
        }
    }

    // The review profile, `count` mods' sections (Flame Altars' Altars and Altar map, Hearth & Home's Hearth, then other
    // fixture mods' pages), the shell open on `modId`'s `sectionId` (none: Mods, as plate 01).
    private static void Sections(PlateRun r, int count, string? modId, string? sectionId)
    {
        var root = Path.Combine(r.Work, "session");
        var kilnMods = PlatesFixture.Write(root, r.MockDir);
        ModCatalog.Sources = () => new CatalogSources
        {
            KilnRoot = Path.Combine(root, "kiln"), KilnMods = () => kilnMods, Side = "client", ProcessStartUtc = DateTime.UtcNow.AddMinutes(-5),
        };
        ModCatalog.WaitForSnapshot();
        var page = ModManagerHost.Page;
        page.Section = ModManagerSection.Mods;
        page.Filter = EngineFilter.All;
        page.Search = "";
        page.Selected = PlatesFixture.CatalogId("Flame Altars");
        var added = new List<IDisposable>();
        ModIcon IconOf(string id) =>
            Directory.Exists(Path.Combine(root, "library", "kiln", id)) && Directory.GetDirectories(Path.Combine(root, "library", "kiln", id)) is [var folder, ..]
                ? ModIcons.For("kiln", folder) : ModIcons.Default("kiln");
        if (count > 0)
            added.Add(Ui.AddMenuSection("flame-altars", new UiMenuSection { Id = "altars", Title = "Altars", Icon = IconOf("flame-altars"), Draw = AltarsPage }));
        if (count > 1)
            added.Add(Ui.AddMenuSection("flame-altars", new UiMenuSection
            {
                Id = "map", Title = "Altar map", Order = 1, Icon = IconOf("flame-altars"), Draw = MapPage, Badge = () => 3,
                Hints = () => [new(UiHintAction.Alt, "Mark", "M")],
            }));
        if (count > 2)
            added.Add(Ui.AddMenuSection("hearth-and-home", new UiMenuSection { Title = "Hearth", Order = 2, Icon = IconOf("hearth-and-home"), Draw = MapPage }));
        string[] more = ["Storage", "Farming", "Bestiary", "Quests", "Trader", "Smithing", "Fishing", "Recipes", "Pets", "Journal", "Bounties",
            "Weather", "Guilds"];
        for (var i = 3; i < count; i++)
            added.Add(Ui.AddMenuSection($"sample-mod-{i}", new UiMenuSection { Title = more[(i - 3) % more.Length], Order = 3, Draw = MapPage }));
        r.Owned.Add(new Several(added));
        foreach (var d in added)
            if (d is UiMenuSectionHandle { Added: false } h) r.Notes.Add("refused: " + h.RefusedReason);
        r.Owned.Add(new Undo(() => KilnShell.Request(ShellSection.Mods)));  // the next scene starts where plate 01 does
        var slot = modId is null ? null : MenuSections.Find(modId, sectionId);
        PlatesShell.Open(r, slot ?? ShellSection.Mods);
        Plates.Mouse(-1000, -1000, 0);
        r.Settle(2);
    }

    private sealed class Undo(Action undo) : IDisposable
    {
        public void Dispose() => undo();
    }

    private static bool _glow = true;
    private static float _opacity = 0.6f;
    private static readonly UiScrollList Places = new();

    // Flame Altars' overview: the widget set as a mod uses it (a divider, values, a toggle, a slider, a note, buttons).
    private static void AltarsPage(UiDraw ui, UiMenuPageContext page)
    {
        ui.SectionDivider("Flame Altars", "Overview");
        ui.ValueRow("Altars placed", "4 of 32");
        ui.ValueRow("Build radius", "32 m");
        ui.Toggle("Show the build area", ref _glow);
        ui.ValueSlider("Preview opacity", ref _opacity, 0.1f, 1f, 0.05f, "%.2f");
        ui.InfoLine("Each altar widens the area you may build in. Relight them after a world update.");
        ui.ActionButton("Relight altars", UiButtonKind.Primary);
        ui.SameLine();
        ui.ActionButton("Reset", UiButtonKind.Secondary);
    }

    // A list page (Altar map, the other samples): rows with a state.
    private static void MapPage(UiDraw ui, UiMenuPageContext page)
    {
        ui.SectionDivider("Marked places", "6");
        string[] places = ["Springlands shrine", "Ancient Spire", "Kindlewastes cave", "Revelwood camp", "Nomad Highlands tower", "Blackmire ruin"];
        if (Places.Begin(ui, "##altars.places", places.Length, 64))
        {
            foreach (var i in Places.Visible)
                ui.ListRow("##altars.place." + i, new UiRowContent
                {
                    Title = places[i], Subtitle = i % 2 == 0 ? "Lit" : "Waiting for fuel", Tone = i % 2 == 0 ? UiTone.Ok : UiTone.Warn, Chevron = true,
                });
            Places.End();
        }
    }
}
