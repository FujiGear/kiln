// SPDX-License-Identifier: MIT
// One scene per plate (tools/ui-preview/plates.json "scene"). A scene draws the plate's state with the code that exists
// and calls run.NotImplemented(region, why) for every region whose code does not exist yet: compare.py then reports the
// region (with its score against the plate as a baseline) instead of failing it.
//
// For the lanes (PLAN.md section 3): when your page or widget lands, replace the baseline in your plate's scene with your
// code and drop its NotImplemented calls. The shell plates (01-08, 11, 12, 14-17) draw today's Kiln menu as their
// baseline until C1's shell and the C pages exist; plate 13 draws kiln.ui.widgets (B1, B2) as soon as the table has the
// member; plate 18 the modicons lane's default emblems once ModIcons is in the tree.
using System.Reflection;
using System.Runtime.InteropServices;

namespace Kiln.UiPreview;

internal static unsafe class PlateScenes
{
    public static readonly Dictionary<string, Action<PlateRun>> All = new(StringComparer.Ordinal)
    {
        ["mods"] = r => TodayMenu(r, ModManagerSection.Mods, EngineFilter.All, "Flame Altars", "C1 shell, C2 Mods page"),
        ["settings"] = r => TodayMenu(r, ModManagerSection.Mods, EngineFilter.Settings, null, "C1 shell, C3 Settings directory"),
        ["keys"] = r => TodayMenu(r, ModManagerSection.Keys, EngineFilter.All, null, "C1 shell, C4 Keys page"),
        ["server"] = r => TodayMenu(r, ModManagerSection.Server, EngineFilter.All, null, "C1 shell, C4 Server page"),
        ["conflicts"] = r => TodayMenu(r, ModManagerSection.Mods, EngineFilter.Attention, null, "C1 shell, C4 Conflicts page (no such page today)"),
        ["tools"] = r => TodayMenu(r, ModManagerSection.Overlay, EngineFilter.All, null, "C1 shell, C4 Tools page"),
        ["mods-ultrawide"] = r => TodayMenu(r, ModManagerSection.Mods, EngineFilter.All, "Flame Altars", "C1 shell (1992-unit work area), C2"),
        ["settings-4k"] = r => TodayMenu(r, ModManagerSection.Mods, EngineFilter.Settings, "Flame Altars", "C1 shell, C3 Settings form at 4K"),
        ["mod-window"] = ModWindow,
        ["notices"] = Notices,
        ["confirm"] = r => TodayMenu(r, ModManagerSection.Mods, EngineFilter.Settings, "Flame Altars", "C5 ConfirmPanel over C3's form"),
        ["controller"] = r => TodayMenu(r, ModManagerSection.Mods, EngineFilter.All, "Hearth & Home", "C1/C2 with D1's pad focus and glyphs"),
        ["components"] = Components,
        ["server-setup"] = r => TodayMenu(r, ModManagerSection.Server, EngineFilter.All, null, "C4 server window dialog"),
        ["mods-scrolled"] = r => TodayMenu(r, ModManagerSection.Mods, EngineFilter.All, "Lantern Keeper", "C2 library scrolled (B2 scroll list)"),
        ["focused-setting"] = r => TodayMenu(r, ModManagerSection.Mods, EngineFilter.Settings, "Flame Altars", "C3 Settings form and inspector"),
        ["mod-actions"] = r => TodayMenu(r, ModManagerSection.Mods, EngineFilter.Settings, "Lantern Keeper", "C3 form with a mod's action buttons"),
        ["default-icons"] = DefaultIcons,
    };

    // ---- a lane's own scenes: its own file, so no two lanes edit this one ----

    private static readonly Dictionary<string, Action<PlateRun>> Baseline = new(All, StringComparer.Ordinal);
    private static readonly Dictionary<string, string> Lanes = new(StringComparer.Ordinal);
    private static readonly Dictionary<string, string> Shells = new(StringComparer.Ordinal);
    private static readonly List<string> Clashes = [];

    /// <summary>The shell lane's scene for a plate whose page another lane draws (C1's PlatesShell.cs: the shell with today's
    /// page inside, only the shell's regions implemented). It draws the plate until the page lane gives the scene with
    /// <see cref="Use"/>, which replaces it in either order and without a clash; that scene opens the same shell with its
    /// page (PlatesShell.Open) and leaves every region implemented, the shell's and its own. Two shell scenes for one plate
    /// clash.</summary>
    public static void UseShell(string scene, string lane, Action<PlateRun> draw)
    {
        lock (Lanes)
        {
            if (Shells.TryGetValue(scene, out var other) && other != lane) Clashes.Add($"scene \"{scene}\" has two shells: {other} and {lane}");
            Shells[scene] = lane;
            if (!Lanes.ContainsKey(scene)) All[scene] = draw;  // a page lane's scene, given first, stays
        }
    }

    /// <summary>A lane's scene for its plates, replacing the baseline above. Call it from a [ModuleInitializer] in the lane's
    /// own file (Plates&lt;Page&gt;.cs, e.g. <c>PlateScenes.Use("settings", "C3", r => ...)</c>). Two lanes giving the same
    /// scene, or a scene no plate of plates.json has, stop the run (<see cref="Problems"/>) instead of one quietly losing.</summary>
    public static void Use(string scene, string lane, Action<PlateRun> draw)
    {
        lock (Lanes)
        {
            if (Lanes.TryGetValue(scene, out var other) && other != lane) Clashes.Add($"scene \"{scene}\" is drawn by both {other} and {lane}");
            Lanes[scene] = lane;
            All[scene] = draw;
        }
    }

    /// <summary>Who draws <paramref name="scene"/>: the lane that gave it (<see cref="Use"/>, in the shell lane's shell when one
    /// gave the plate too: <see cref="UseShell"/>), the shell lane alone, the baseline here, or a lane file that set All[...]
    /// directly.</summary>
    public static string DrawnBy(string scene)
    {
        lock (Lanes)
        {
            if (Lanes.TryGetValue(scene, out var lane)) return Shells.TryGetValue(scene, out var shell) ? $"{lane} (in {shell}'s shell)" : lane;
            if (Shells.TryGetValue(scene, out var only)) return $"{only} (the shell; its page is today's)";
            return Baseline.TryGetValue(scene, out var first) && All.TryGetValue(scene, out var now) && ReferenceEquals(first, now)
                ? "baseline (PlatesScenes.cs)" : "a lane's file (PlateScenes.All set directly)";
        }
    }

    /// <summary>What stops the run: two lanes on one scene, a scene name no plate has (a typo would leave the plate on its
    /// baseline, every region "not implemented").</summary>
    public static List<string> Problems(IEnumerable<string> plateScenes)
    {
        var known = plateScenes.ToHashSet(StringComparer.Ordinal);
        lock (Lanes)
            return [.. Clashes, .. All.Keys.Where(k => !known.Contains(k)).Select(k => $"scene \"{k}\" ({DrawnBy(k)}) is no plate's scene in plates.json")];
    }

    // ---- the fixture catalog ----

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

    /// <summary>The baseline of a shell plate: today's Kiln menu with the plate's mods, every region not implemented.</summary>
    private static void TodayMenu(PlateRun r, ModManagerSection section, EngineFilter filter, string? selected, string lanes)
    {
        Catalog(r);
        var page = ModManagerHost.Page;
        page.Section = section;
        page.Filter = filter;
        page.Search = "";
        page.Selected = selected is null ? null : PlatesFixture.CatalogId(selected);
        ModManagerHost.ResetForTests();
        r.Menu = true;
        r.NotImplementedAll($"baseline: today's Kiln menu; needs {lanes}");
        r.Settle();
    }

    // ---- a full-screen surface for the sheets (plates 13, 18) and a mod window (plate 09) ----

    private static float LookScale(PlateRun r) =>
        r.Spec.UiScale is { } u ? u / Math.Min(r.W / 1920f, r.H / 1080f) : 1f;

    private static UiWindow Sheet(PlateRun r, string name, Action<UiDraw> draw)
    {
        var s = LookScale(r);
        var w = Ui.Window(name, draw, new UiWindowOptions
        {
            Width = r.W / s, Height = r.H / s, Position = (0.5f, 0.5f), TitleBar = false, Style = UiStyle.Game, BackgroundAlpha = 1,
            Interactive = true,
        });
        r.Owned.Add(w);
        return w;
    }

    private static Color C(uint rgb) => Color.FromRgba((rgb << 8) | 0xff);

    // ---- plate 09: a mod's window (Flame Altars' ledger) ----

    private static void ModWindow(PlateRun r)
    {
        var t = PlatesWidgets.T;
        var place = PlatesWidgets.Has(nameof(PlatesWidgets.Table.Place));
        var rows = place && PlatesWidgets.Has(nameof(PlatesWidgets.Table.ListRow));
        var buttons = place && PlatesWidgets.Has(nameof(PlatesWidgets.Table.Button));
        var win = Ui.Window("Flame Altars", ui =>
        {
            using var look = ui.TokenLook();
            var c = ui.Cursor;
            float x = c.ScreenX, y = c.ScreenY;
            ui.StyledText(x + 70, y + 12, "FLAME ALTARS", GameTextStyle.UiScreenTitle);
            ui.StyledText(x + 70, y + 62, "Embervale · Altar ledger", GameTextStyle.UiSecondary);
            ui.StyledText(x, y + 110, "YOUR ALTARS", GameTextStyle.UiCaption);
            ui.StyledText(x + 750, y + 110, "3 of 6 built", GameTextStyle.UiSecondary, align: TextAlign.Right);
            (string Name, string Where, string Level, string Radius)[] altars =
                [("Cinderwatch", "Springlands · Pinned", "4", "160 m"), ("Wickerbank", "Revelwood", "3", "120 m"), ("Sunspire", "Nomad Highlands", "2", "80 m")];
            var ry = y + 170;
            for (var i = 0; i < altars.Length; i++, ry += 64)
            {
                var a = altars[i];
                if (rows)
                {
                    var row = new PlatesWidgets.Row
                    {
                        Size = (uint)sizeof(PlatesWidgets.Row), Title = PlatesWidgets.S(a.Name), Subtitle = PlatesWidgets.S(a.Where),
                        Trailing = PlatesWidgets.S(a.Radius), RowFlags = PlatesWidgets.RowSmallIcon,
                    };
                    t->Place(x, ry, x + 760, ry + 62);
                    t->ListRow(PlatesWidgets.S("altar" + i), &row, i == 0 ? PlatesWidgets.Selected : 0);
                }
                else
                {
                    ui.StyledText(x + 30, ry + 6, a.Name, GameTextStyle.UiListName);
                    ui.StyledText(x + 30, ry + 34, a.Where, GameTextStyle.UiSecondary);
                    ui.StyledText(x + 560, ry + 18, a.Level, GameTextStyle.UiControl);
                    ui.StyledText(x + 750, ry + 18, a.Radius, GameTextStyle.UiControl, align: TextAlign.Right);
                }
            }
            if (buttons)
            {
                t->Place(x + 520, y + 495, x + 600 + 60, y + 530);
                t->Button(PlatesWidgets.S("unpin"), PlatesWidgets.S("Unpin altar"), PlatesWidgets.ButtonPrimary, 0, 0, default);
                t->Place(x + 676, y + 495, x + 760, y + 530);
                t->Button(PlatesWidgets.S("settings"), PlatesWidgets.S("Settings"), PlatesWidgets.ButtonSecondary, 0, 0, default);
            }
            else
            {
                ui.SetCursor(c.X + 520, c.Y + 495);
                ui.Button("Unpin altar");
                ui.SameLine();
                ui.Button("Settings");
            }
        }, new UiWindowOptions { Width = 828, Height = 577, Position = (0.5f, 538.5f / 1080f), Style = UiStyle.Player });
        r.Owned.Add(win);
        r.NotImplemented("frame", "B4: the default window chrome in the game look (today's window frame drawn)");
        r.NotImplemented("header", "B4: the title row (Kiln mark, MOD WINDOW caption, close button)");
        if (!rows) r.NotImplemented("ledger", "B2: kiln.ui.widgets list_row (plain styled text drawn)");
        if (!buttons) r.NotImplemented("actions", "B1: kiln.ui.widgets button (ImGui buttons drawn)");
        r.Settle();
    }

    // ---- plate 10: toasts, the server notice, the HUD line (today's drawing until B4) ----

    private static void Notices(PlateRun r)
    {
        r.Owned.Add(Hud.Show("plates.target", "Cinderwatch · 84 m", HudAnchor.TopLeft));
        r.Owned.Add(Hud.Show("plates.notice", "Server notice: Embervale will restart in ten minutes.", HudAnchor.TopCenter));
        Hud.Toast("Server settings received. Embervale has synced its world rules.", ToastKind.Info, 60);
        Hud.Toast("Altar pinned. Cinderwatch is marked on your compass.", ToastKind.Success, 60);
        Hud.Toast("Restart needed. The new tracking radius applies next launch.", ToastKind.Warning, 60);
        Hud.Toast("Workshop Orders could not load. Install Workshop Library in the launcher.", ToastKind.Error, 60);
        r.NotImplementedAll("baseline: today's toasts and HUD lines; needs B4's toasts (left stack, tone edge), server notice and HUD line");
        r.Settle(12);
    }

    // ---- plate 13: the default components, 20 widgets in six states ----

    private static readonly float[] ColX = [346, 679, 1012, 1345, 1678, 2011, 2344];
    private static readonly string[] ColName = ["NORMAL", "HOVER", "PRESSED", "FOCUSED", "DISABLED", "ERROR"];

    private sealed record Cell(string Region, string Label, float Width, float Height, string Member, Func<int, nint> Draw)
    {
        /// <summary>The error cell's box when its content differs (a longer label); 0: Width.</summary>
        public float ErrorWidth { get; init; }
    }

    // Passive widgets show the state of their owner (the sheet's foot: "Passive components inherit their owner's state"):
    // they take no pointer or keys, so their hover, pressed and focused cells are kiln.ui.widgets' specimens.
    private static bool Passive(Cell row) => row.Region is "badge" or "progress";

    /// <summary>The sheet's rows: the region (plates.json), the label, the widget's box in units, the table member it needs,
    /// and the call for a column (0..5).</summary>
    private static Cell[] Rows(PlatesWidgets.Table* t)
    {
        static PlatesWidgets.Table* T() => PlatesWidgets.T;
        static uint F(int col) => col == 4 ? PlatesWidgets.Disabled : 0;
        static NativeStr E(int col, string msg) => PlatesWidgets.S(col == 5 ? msg : "");
        static NativeStr Id(string row, int col) => PlatesWidgets.S($"{row}.{col}");
        static nint Toggle(string row, int col, bool on, string err)
        {
            var v = on ? (byte)1 : (byte)0;
            return (nint)T()->Toggle(Id(row, col), PlatesWidgets.S(""), &v, F(col), E(col, err));
        }
        static nint Check(string row, int col, bool on, string err)
        {
            var v = on ? (byte)1 : (byte)0;
            return (nint)T()->Check(Id(row, col), PlatesWidgets.S("Show pins"), &v, F(col), E(col, err));
        }
        static nint Dropdown(string row, int col)
        {
            var index = 0;
            var choices = stackalloc NativeStr[2];
            choices[0] = PlatesWidgets.S("Nearest altar");
            choices[1] = PlatesWidgets.S("Highest level");
            return (nint)T()->Dropdown(Id(row, col), PlatesWidgets.S(""), &index, choices, 2, F(col), E(col, "Choice unavailable"));
        }
        static nint Text(string row, int col, string text, bool search, string err)
        {
            var buf = stackalloc byte[64];
            var n = System.Text.Encoding.UTF8.GetBytes(text, new Span<byte>(buf, 63));
            buf[n] = 0;
            return search
                ? (nint)T()->Search(Id(row, col), buf, 64, PlatesWidgets.S("Search"), F(col) | 64u, E(col, err))
                : (nint)T()->TextField(Id(row, col), PlatesWidgets.S(""), buf, 64, PlatesWidgets.S("Name"), F(col), E(col, err));
        }
        return
        [
            new("primary-button", "Primary button", 170, 36, nameof(PlatesWidgets.Table.Button),
                c => (nint)T()->Button(Id("pb", c), PlatesWidgets.S("Open ledger"), PlatesWidgets.ButtonPrimary, 0, F(c), E(c, "Could not open"))),
            new("secondary-button", "Secondary button", 170, 36, nameof(PlatesWidgets.Table.Button),
                c => (nint)T()->Button(Id("sb", c), PlatesWidgets.S("Cancel"), PlatesWidgets.ButtonSecondary, 0, F(c), E(c, "Unavailable"))),
            new("destructive-button", "Destructive button", 170, 36, nameof(PlatesWidgets.Table.Button),
                c => (nint)T()->Button(Id("db", c), PlatesWidgets.S("Remove pin"), PlatesWidgets.ButtonDestructive, 0, F(c), E(c, "Remove failed"))),
            new("toggle-off", "Toggle · off", 94, 34, nameof(PlatesWidgets.Table.Toggle), c => Toggle("toff", c, false, "Locked by server")),
            new("toggle-on", "Toggle · on", 94, 34, nameof(PlatesWidgets.Table.Toggle), c => Toggle("ton", c, true, "Could not save")),
            new("check-clear", "Checkbox · clear", 140, 28, nameof(PlatesWidgets.Table.Check), c => Check("cc", c, false, "Required")),
            new("check-checked", "Checkbox · checked", 140, 28, nameof(PlatesWidgets.Table.Check), c => Check("ck", c, true, "Could not save")),
            new("slider", "Slider", 220, 30, nameof(PlatesWidgets.Table.Slider), c =>
            {
                var v = 160f;
                return (nint)T()->Slider(Id("sl", c), PlatesWidgets.S(""), &v, 40, 240, 10, PlatesWidgets.S("%.0f m"), F(c), E(c, "Out of range"));
            }),
            new("dropdown-closed", "Dropdown · closed", 196, 34, nameof(PlatesWidgets.Table.Dropdown), c => Dropdown("ddc", c)),
            // the open drop-down in each state as plate 13 draws it: its list in place under the box (kiln.ui.widgets'
            // specimen, which is also how a pressed, disabled or failing drop-down shows open: input cannot open those)
            new("dropdown-open", "Dropdown · open", 196, 34, nameof(PlatesWidgets.Table.Dropdown), c =>
            {
                if (Plates.Specimen != null) Plates.Specimen(c is >= 1 and <= 3 ? c : 0, 1);
                return Dropdown("ddo", c);
            }),
            new("text-field", "Text field", 198, 34, nameof(PlatesWidgets.Table.TextField), c => Text("tf", c, c == 5 ? "" : "Cinderwatch", false, "Name required")),
            new("search", "Search", 198, 34, nameof(PlatesWidgets.Table.Search), c => Text("se", c, c == 5 ? "No matches" : "Altar", true, "Try another name")),
            new("tabs", "Tabs", 146, 34, nameof(PlatesWidgets.Table.Tabs), c =>  // MODS and KEYS: 146 units (130 cut KEYS off)
            {
                var sel = 0;
                var labels = stackalloc NativeStr[2];
                labels[0] = PlatesWidgets.S("Mods");
                labels[1] = PlatesWidgets.S("Keys");
                return (nint)T()->Tabs(Id("tb", c), labels, 2, &sel, F(c), E(c, "Page unavailable"));
            }),
            new("list-row", "List row", 216, 38, nameof(PlatesWidgets.Table.ListRow), c =>
            {
                var row = new PlatesWidgets.Row
                {
                    Size = (uint)sizeof(PlatesWidgets.Row), Title = PlatesWidgets.S("Cinderwatch"),
                    RowFlags = PlatesWidgets.RowChevron | PlatesWidgets.RowSmallIcon, HeightUnits = 38, Error = E(c, "Missing altar"),
                };
                return (nint)T()->ListRow(Id("lr", c), &row, F(c) | (c == 5 ? PlatesWidgets.Error : 0));
            }),
            new("card", "Card", 214, 76, nameof(PlatesWidgets.Table.CardOne), c =>
            {
                var card = new PlatesWidgets.Card
                {
                    Size = (uint)sizeof(PlatesWidgets.Card), Caption = PlatesWidgets.S("World"), Title = PlatesWidgets.S("Embervale"),
                    Error = E(c, "World unavailable"), Image = CardImage(),
                };
                return (nint)T()->CardOne(Id("cd", c), &card, F(c) | (c == 5 ? PlatesWidgets.Error : 0));
            }),
            new("tooltip", "Tooltip", 194, 40, nameof(PlatesWidgets.Table.InfoTip),
                c => (nint)T()->InfoTip(PlatesWidgets.S(c == 5 ? "Invalid radius" : "Track this offering"), PlatesWidgets.Inline | F(c), E(c, "Check the limits"))),
            // the scroll list's rail and thumb as a component (components.css .scroll-demo, 28 x 73): drawn by the sheet
            // (ScrollbarSpecimen), not by list_begin, which needs room for rows beside its rail and takes no state flags
            new("scrollbar", "Scrollbar", 28, 73, nameof(PlatesWidgets.Table.ListBegin), _ => 0),
            new("badge", "Badge", 90, 26, nameof(PlatesWidgets.Table.Badge),
                c => (nint)T()->Badge(PlatesWidgets.S(c == 5 ? "Failed" : "Ready"), c == 5 ? PlatesWidgets.ToneBad : PlatesWidgets.ToneOk, F(c) | (c == 5 ? PlatesWidgets.Error : 0))),
            // the plate's box: the meter's own content (9 + the 118-unit track + 14 + its label + 9) and 42 units tall,
            // wider in the error cell ("Paused")
            new("progress", "Progress", 188, 42, nameof(PlatesWidgets.Table.Meter),
                c => (nint)T()->Meter(Id("pg", c), 0.5f, PlatesWidgets.S(c == 5 ? "Paused" : "3 / 6"), F(c), E(c, "Sync interrupted")))
            {
                ErrorWidth = 220,
            },
            new("item-slot", "Item slot · rare", 56, 56, nameof(PlatesWidgets.Table.ItemSlot),
                c => (nint)T()->ItemSlot(Id("is", c), 0, 0x3a7bd5ffu, F(c), E(c, "Item unavailable"))),
        ];
    }

    private sealed class SheetState
    {
        public (int Row, int Col)? Focus;
    }

    private static void Components(PlateRun r)
    {
        var t = PlatesWidgets.T;
        var rows = t == null ? [] : Rows(t);
        var region = r.Spec.Regions.ToDictionary(x => x.Name);
        var have = new bool[rows.Length];
        var place = PlatesWidgets.Has(nameof(PlatesWidgets.Table.Place));
        for (var i = 0; i < rows.Length; i++)
            have[i] = place && PlatesWidgets.Has(rows[i].Member)
                && (rows[i].Member != nameof(PlatesWidgets.Table.ListBegin) || PlatesWidgets.Has(nameof(PlatesWidgets.Table.ListEnd)));
        var labels = new[]
        {
            "Primary button", "Secondary button", "Destructive button", "Toggle · off", "Toggle · on", "Checkbox · clear", "Checkbox · checked",
            "Slider", "Dropdown · closed", "Dropdown · open", "Text field", "Search", "Tabs", "List row", "Card", "Tooltip", "Scrollbar", "Badge",
            "Progress", "Item slot · rare",
        };
        var state = new SheetState();
        Sheet(r, "plates.components", ui =>
        {
            // the sheet itself (components.css): the page, the table's bands and rules; the plate's own colours, not product UI
            ui.DrawRect(UiLayer.Window, 0, 0, r.W, r.H, C(0x1b202d));
            ui.StyledText(110, 32, "DEFAULT COMPONENTS", GameTextStyle.UiScreenTitle);
            ui.StyledText(2344, 46, "Enshrouded · Game look", GameTextStyle.UiSecondary, align: TextAlign.Right);
            ui.DrawRect(UiLayer.Window, 56, 108, 2344, 109, C(0x9f8a69));
            ui.DrawRect(UiLayer.Window, 56, 121, 2344, 176, C(0x202431));
            ui.StyledText(78, 140, "WIDGET", GameTextStyle.UiMark);
            for (var c = 0; c < 6; c++) ui.StyledText((ColX[c] + ColX[c + 1]) / 2, 140, ColName[c], GameTextStyle.UiMark, align: TextAlign.Center);
            for (var i = 0; i < labels.Length; i++)
            {
                var rect = region.Values.ElementAt(i).Rect;
                ui.DrawRect(UiLayer.Window, 56, rect[1], 2344, rect[3], C(i % 2 == 0 ? 0x292d3du : 0x272b39u));
                ui.DrawRect(UiLayer.Window, 56, rect[1], 2344, rect[1] + 1, C(0x525460));
                for (var c = 1; c < 6; c++) ui.DrawRect(UiLayer.Window, ColX[c], rect[1], ColX[c] + 1, rect[3], C(0x323643));
                ui.StyledText(78, (rect[1] + rect[3]) / 2 - 12, labels[i], GameTextStyle.UiControl);
            }
            ui.DrawRect(UiLayer.Window, 56, 2394, 2344, 2395, C(0x525460));
            ui.StyledText(56, 2425, "Gold marks focus. A red edge and a message mark validation errors. Passive components inherit their owner’s state.",
                GameTextStyle.UiSecondary);
            if (t == null) return;
            for (var i = 0; i < rows.Length; i++)
            {
                if (!have[i]) continue;
                var row = rows[i];
                var rect = region[row.Region].Rect;
                for (var c = 0; c < 6; c++)
                {
                    var (x0, y0, x1, y1) = Box(row, rect, c);
                    if (row.Region == "scrollbar")
                    {
                        ScrollbarSpecimen(ui, t, x0, y0, x1, y1, c);
                        continue;
                    }
                    if (state.Focus == (i, c))
                    {
                        ui.FocusKeyboardHere();  // once: the request is taken at the next frame's start
                        state.Focus = null;
                    }
                    t->Place(x0, y0, x1, y1);
                    if (Passive(row) && c is >= 1 and <= 3 && Plates.Specimen != null) Plates.Specimen(c, 0);
                    row.Draw(c);
                }
            }
        });
        for (var i = 0; i < rows.Length; i++)
            if (!have[i]) r.NotImplemented(rows[i].Region, $"kiln.ui.widgets has no {rows[i].Member} yet ({region[rows[i].Region].Owner})");
        foreach (var name in region.Keys.Except(rows.Select(x => x.Region)))
            r.NotImplemented(name, t == null ? "kiln.ui.widgets is not linked into the preview (widgets: false)" : "no widget call for this row");
        if (t == null) r.Notes.Add("kiln.ui.widgets is not in this tree (no widgets table): every row is not implemented");
        r.Settle();
        if (!have.Any(h => h)) return;

        // hover, pressed and focused: one cell at a time (one pointer), each copied from its own frame into the sheet
        var sheet = GC.AllocateArray<byte>(r.W * r.H * 4, pinned: true);
        new ReadOnlySpan<byte>(r.Pixels, sheet.Length).CopyTo(sheet);
        UiGameLook.SetPlayer(1, false, true);  // reduced motion: a state shows at once, no transition to wait out
        for (var i = 0; i < rows.Length; i++)
        {
            if (!have[i]) continue;
            var rect = region[rows[i].Region].Rect;
            // drawn by column in the sheet's own frame: the scrollbar, the open drop-down's and the passive rows' specimens
            if (rows[i].Region == "scrollbar" || ((rows[i].Region == "dropdown-open" || Passive(rows[i])) && Plates.Specimen != null)) continue;
            var open = rows[i].Region == "dropdown-open";
            foreach (var c in open ? new[] { 0, 1, 2, 3, 5 } : [1, 2, 3])
            {
                var (x0, y0, x1, y1) = Box(rows[i], rect, c);
                float mx = (x0 + x1) / 2, my = (y0 + y1) / 2;
                if (open)  // open the list first: a click on the box
                {
                    Plates.Mouse(mx, my, 0); r.Frame();
                    Plates.Mouse(mx, my, 1); r.Frame();
                    Plates.Mouse(mx, my, 0); r.Frame();
                }
                if (c == 1 || c == 2) Plates.Mouse(mx, my, 0);
                if (c == 2) { r.Frame(); Plates.Mouse(mx, my, 1); }
                if (c == 3)
                {
                    Plates.Mouse(-1000, -1000, 0);
                    Plates.Key(ImGuiKeyDown, 1); r.Frame(); Plates.Key(ImGuiKeyDown, 0);  // the keyboard was used: focus is shown
                    state.Focus = (i, c);
                }
                if (c is 0 or 5) Plates.Mouse(-1000, -1000, 0);
                for (var f = 0; f < 3; f++) r.Frame();
                CopyCell(r, sheet, ColX[c] + 1, rect[1] + 1, ColX[c + 1], rect[3]);
                state.Focus = null;
                Plates.Mouse(-1000, -1000, 0);  // released away from the widget: no click
                if (open) { Plates.Key(ImGuiKeyEscape, 1); r.Frame(); Plates.Key(ImGuiKeyEscape, 0); }
                r.Frame();
            }
            if (open) r.Notes.Add("dropdown-open: no specimens in this shim; opened by clicks (the pressed and disabled cells draw closed)");
        }
        UiGameLook.SetPlayer(1, false, false);
        r.Pixels = (byte*)Marshal.UnsafeAddrOfPinnedArrayElement(sheet, 0);
        r.Owned.Add(new Keep(sheet));
    }

    private const int ImGuiKeyDown = 516, ImGuiKeyEscape = 526;

    /// <summary>Keeps a pinned buffer alive until the plate's PNG is written.</summary>
    private sealed class Keep(byte[] buffer) : IDisposable
    {
        private byte[]? _b = buffer;
        public void Dispose() => _b = null;
    }

    /// <summary>The widget's box in a cell: centred, a little higher in the error column (its message goes under it).</summary>
    /// <summary>The card's picture as plate 13 has it (the mock's tile_bases: the game's menu tile of the bases), a kiln.ui
    /// image from the game's art (a placeholder without the game); 0 while it loads.</summary>
    private static ulong CardImage()
    {
        var art = UiGameLook.ArtAt("menu.menuTiles.bases.texture");
        return art is { State: UiArtState.Ready } ? art.Handle : 0;
    }

    /// <summary>
    /// Plate 13's scrollbar: the scroll list's rail and gold thumb as a component of their own (components.css
    /// .scroll-demo: 28 x 73, the thumb from 10 % to 54 %, 1 unit in), in the six states of the sheet. The list widget
    /// draws this rail beside its rows (plates 01 and 15 score it); it has no call for the rail alone, and list_begin takes
    /// no flags or error, so the states a scrollbar shows for its owner (disabled, an error) are drawn here as the widgets
    /// draw theirs: the toolkit's focus ring (focus_ring), the pressed line, the grey disabled art at 0.48, the red edge
    /// 2 units out with its message.
    /// </summary>
    private static void ScrollbarSpecimen(UiDraw ui, PlatesWidgets.Table* t, float x0, float y0, float x1, float y1, int col)
    {
        var tokens = UiGameLook.Tokens;
        var track = UiGameLook.Art(UiArt.ScrollTrack);
        // disabled: the thumb's grey variant (a tint cannot take its colour out), as the secondary stone's
        var thumb = col == 4 ? UiGameLook.ArtAt("menu.scrollbar.slider#grey") : UiGameLook.Art(UiArt.ScrollThumb);
        var stretch = new UiNineSliceOptions { Stretch = true };
        var alpha = col == 4 ? 0.48f : 1f;
        Color Tint(float shade) => Color.FromRgba(((uint)(shade * 255) << 24) | ((uint)(shade * 255) << 16) | ((uint)(shade * 255) << 8) | (uint)(alpha * 255));
        var h = y1 - y0;
        if (track is null || !ui.NineSlice(track, x0, y0, x1, y1, Tint(1), UiLayer.Window, stretch))
            ui.DrawRect(UiLayer.Window, x0 + 4, y0, x1 - 4, y1, tokens[UiToken.Rail]);
        if (thumb is null || !ui.NineSlice(thumb, x0 + 1, y0 + h * 0.1f, x1 - 1, y0 + h * 0.54f, Tint(col == 2 ? 0.85f : 1), UiLayer.Window, stretch))
            ui.DrawRect(UiLayer.Window, x0 + 6, y0 + h * 0.1f, x1 - 6, y0 + h * 0.54f, tokens[UiToken.ScrollThumb]);
        var s = UiGameLook.Scale.Scale;
        if (col == 2)  // pressed: the toolkit's line along the bottom
            ui.DrawRect(UiLayer.Window, x0, y1 - 2 * s, x1, y1, tokens[UiToken.SelectedBar].WithAlpha((byte)(tokens[UiToken.SelectedBar].A * 0.67f)));
        if (col == 3 && t->FocusRing != null) t->FocusRing(x0, y0, x1, y1);
        if (col == 5)
        {
            var o = 2 * s;
            var bad = tokens[UiToken.Bad];
            ui.DrawRect(UiLayer.Window, x0 - o, y0 - o, x1 + o, y1 + o, bad, 0, tokens.Metric(UiMetric.Hairline) * s);
            const string msg = "! List unavailable";
            var (mw, _) = ui.MeasureStyledText(msg, GameTextStyle.UiSecondary, 16);
            ui.DrawText(UiLayer.Window, (x0 + x1 - mw) / 2, y1 + o + 5 * s, msg, bad, 16 * s * 1.2f);
        }
    }

    private static (float X0, float Y0, float X1, float Y1) Box(Cell row, float[] rect, int col)
    {
        float cx = (ColX[col] + ColX[col + 1]) / 2, cy = (rect[1] + rect[3]) / 2 - (col == 5 ? 10 : 0);
        // the open drop-down: its list's bottom where the plate's is (rect + 138; in error + 126): the box and its two
        // choices then sit on the plate's rows (the mock's box is taller than the widget's control height)
        if (row.Region == "dropdown-open") cy = rect[1] + (col == 5 ? 45 : 57);
        var w = col == 5 && row.ErrorWidth > 0 ? row.ErrorWidth : row.Width;
        return (cx - w / 2, cy - row.Height / 2, cx + w / 2, cy + row.Height / 2);
    }

    private static void CopyCell(PlateRun r, byte[] sheet, float fx0, float fy0, float fx1, float fy1)
    {
        int x0 = (int)fx0, y0 = (int)fy0, x1 = Math.Min(r.W, (int)fx1), y1 = Math.Min(r.H, (int)fy1);
        for (var y = y0; y < y1; y++)
            new ReadOnlySpan<byte>(r.Pixels + ((long)y * r.W + x0) * 4, (x1 - x0) * 4).CopyTo(sheet.AsSpan((y * r.W + x0) * 4, (x1 - x0) * 4));
    }

    // ---- plate 18: the default emblems (the modicons lane's ModIcons, found by reflection until every tree has it) ----

    private static void DefaultIcons(PlateRun r)
    {
        var icons = typeof(Ui).Assembly.GetType("Kiln.ModIcons");
        var def = icons?.GetMethod("Default", BindingFlags.Public | BindingFlags.Static, [typeof(string)]);
        var tex = icons?.GetMethod("Texture", BindingFlags.NonPublic | BindingFlags.Public | BindingFlags.Static);
        (string Engine, string Name, string Glyph, float X0, float X1)[] cols =
            [("kiln", "Kiln", "Flame", 187, 522), ("shroudforge", "ShroudForge", "Smith’s tools", 522, 857), ("eml", "EML", "Crystal", 857, 1192),
             ("xhl", "XHL", "Bough", 1192, 1529), ("other", "Other", "Compass rose", 1529, 1864)];
        (int Px, float Y0, float Y1)[] sizes = [(32, 236, 305), (56, 305, 398), (128, 398, 562), (256, 562, 854)];
        Sheet(r, "plates.icons", ui =>
        {
            ui.DrawRect(UiLayer.Window, 0, 0, r.W, r.H, C(0x1b202d));
            ui.StyledText(120, 36, "DEFAULT MOD ICONS", GameTextStyle.UiScreenTitle);
            ui.StyledText(1864, 48, "Enshrouded · Game look", GameTextStyle.UiSecondary, align: TextAlign.Right);
            ui.DrawRect(UiLayer.Window, 56, 108, 1864, 109, C(0x9f8a69));
            ui.DrawRect(UiLayer.Window, 56, 134, 1864, 854, C(0x262a3a));
            ui.StyledText(120, 172, "Size", GameTextStyle.UiControl, align: TextAlign.Center);
            foreach (var col in cols)
            {
                ui.StyledText((col.X0 + col.X1) / 2, 152, col.Name, GameTextStyle.UiSubsection, align: TextAlign.Center);
                ui.StyledText((col.X0 + col.X1) / 2, 196, col.Glyph, GameTextStyle.UiSecondary, align: TextAlign.Center);
            }
            foreach (var s in sizes)
            {
                ui.DrawRect(UiLayer.Window, 56, s.Y0, 1864, s.Y0 + 1, C(0x3d4152));
                ui.StyledText(120, (s.Y0 + s.Y1) / 2 - 12, $"{s.Px} px", GameTextStyle.UiControl, align: TextAlign.Center);
                if (def is null || tex is null) continue;
                foreach (var col in cols)
                {
                    if (tex.Invoke(null, [def.Invoke(null, [col.Engine])]) is not UiImage image) continue;
                    ui.SetCursor((col.X0 + col.X1) / 2 - s.Px / 2f, (s.Y0 + s.Y1) / 2 - s.Px / 2f);
                    ui.Image(image, s.Px, s.Px);
                }
            }
            ui.StyledText(56, 900, "256 × 256 px master · sRGB · Transparent corners", GameTextStyle.UiSecondary);
        });
        if (def is null || tex is null)
            r.NotImplementedAll("the modicons lane's ModIcons (Default, Texture) is not in this tree");
        r.Settle(8);
    }
}
