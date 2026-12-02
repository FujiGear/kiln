// Made by tools/docs-site/snippets.py from docs/kiln/modding/ui-kit.md: do not edit; edit the page or
// tools/docs-site/snippets.json and run python3 -I tools/docs-site/snippets.py
#pragma warning disable CS1591

namespace DocSnippets.docs_modding_ui_kit_1
{
    public sealed partial class Snippet : Mod
    {
#line 47 "docs/kiln/modding/ui-kit.md"
private readonly UiKit _kit = new();

void Draw(UiDraw ui)
{
    var k = _kit.Begin(ui);              // the window's scale, the tokens now, controller navigation
    var (book, info) = k.Split(k.ContentArea);
    // ... the book on the left, the inspector on the right
}
#line default
    }
}

namespace DocSnippets.docs_modding_ui_kit_2
{
    using static DocSnippets.docs_modding_ui_kit_2.Stubs;
    internal static class Stubs
    {
        public static UiDraw ui => default!;
        public static UiKit k => default!;
        public static UiRect book => default!;
        public static UiScrollList _rows => default!;
        public static List<Stack> shown => default!;
    }
    public sealed record Stack(ItemId Item, long Count);
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
            string _term = "";
#line 96 "docs/kiln/modding/ui-kit.md"
var (search, list, foot) = k.BookLayout(book);
ui.PlaceNextWidget(search.X, search.Y, search.X + search.Width, search.Y + search.Height);
if (ui.SearchField("##ledger.search", ref _term, "Search your stock")) _rows.ScrollToTop();
k.At(list.X, list.Y);
if (ui.BeginChild("##ledger.rows", list.Width, list.Height, UiChildFlags.NavFlattened,
        UiWindowFlags.NoBackground | UiWindowFlags.NoScrollbar | UiWindowFlags.NoScrollWithMouse))
{
    if (shown.Count == 0)
    {
        if (k.EmptyState(list, "Nothing matches.", "Try another word.", "Clear search##ledger.clear")) _term = "";
    }
    else if (_rows.Begin(ui, "ledger.rows", shown.Count, k.Tokens.Metric(UiMetric.LibraryRow)))
    {
        foreach (var i in _rows.Visible)
        {
            var s = shown[i];
            var row = new UiRowContent { Title = Items.DisplayName(s.Item), Trailing = s.Count.ToString("N0"), Icon = Ui.ItemImage(s.Item) };
            if (ui.ListRow("##ledger.row" + i, row, new UiWidgetOptions { Selected = i == _rows.Selected })) _rows.Selected = i;
        }
        _rows.End();
    }
}
ui.EndChild();
k.BookFoot(foot, k.RangeText(_rows));
#line default
        }
    }
}

namespace DocSnippets.docs_modding_ui_kit_3
{
    using static DocSnippets.docs_modding_ui_kit_3.Stubs;
    internal static class Stubs
    {
        public static UiKit k => default!;
        public static int i => default!;
        public static float x0 => default!;
        public static float x1 => default!;
        public static float y => default!;
        public static float h => default!;
        public static Chest chest => default!;
    }
    public sealed record Chest(string Name);
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
            int _chosen = -1;
#line 138 "docs/kiln/modding/ui-kit.md"
var (clicked, item) = k.Hit("##chest" + i, x0, y, x1, y + h);
var fill = k.Tile(x0, y, x1, y + h, i == _chosen, item);   // ground, hover, selection bar, cream fill, focus outline
k.Text(x0 + k.U(20), y + k.U(14), chest.Name, GameTextStyle.UiSubsection, 28, fill ? UiToken.FocusInk : UiToken.Ink);
if (clicked) _chosen = i;
#line default
        }
    }
}

namespace DocSnippets.docs_modding_ui_kit_4
{
    using static DocSnippets.docs_modding_ui_kit_4.Stubs;
    internal static class Stubs
    {
        public static UiKit k => default!;
        public static float x0 => default!;
        public static float y => default!;
        public static float side => default!;
        public static List<Slot> slots => default!;
        public static bool _dragging => default!;
        public static bool PointerOver(float x, float y, float side) => false;
    }
    public sealed record Slot(ItemId Item, long Count);
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
            int _chosen = -1;
#line 157 "docs/kiln/modding/ui-kit.md"
for (var i = 0; i < slots.Count; i++)
{
    var x = x0 + i * (side + k.U(10));
    var (clicked, item) = k.Hit("##bag" + i, x, y, x + side, y + side);
    if (clicked) _chosen = i;
    if (_dragging && PointerOver(x, y, side)) item = item with { Hovered = true };   // the slot a drag is over looks hovered
    var corner = slots[i].Count > 1 ? UiKit.CountText(slots[i].Count) : null;
    k.ItemSlot(x, y, x + side, y + side, Ui.ItemImage(slots[i].Item), i == _chosen, item, corner: corner);
}
#line default
        }
    }
}

namespace DocSnippets.docs_modding_ui_kit_5
{
    using static DocSnippets.docs_modding_ui_kit_5.Stubs;
    internal static class Stubs
    {
        public static UiDraw ui => default!;
        public static UiKit k => default!;
        public static UiRect foot => default!;
        public static UiHint[] Foot => default!;
        public static string _message => default!;
    }
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 181 "docs/kiln/modding/ui-kit.md"
var (barW, _) = ui.MeasureHintBar(Foot);
float right = foot.X + foot.Width, cy = foot.Y + foot.Height / 2, x = foot.X + k.U(10);
var barX = Math.Max(foot.X, right - barW);
var badgeW = k.BadgeWidth("Synced");
k.Badge(x + badgeW, cy, "Synced", UiTone.Ok);
x += badgeW + k.U(12);
var shown = k.Fit(_message, GameTextStyle.UiControl, 21, Math.Max(0, barX - k.U(24) - x));
k.Text(x, cy - k.Measure(shown, GameTextStyle.UiControl, 21).Height / 2, shown, GameTextStyle.UiControl, 21, UiToken.Sub);
ui.PlaceNextWidget(barX, foot.Y, right, foot.Y + foot.Height);
ui.HintBar(Foot);
#line default
        }
    }
}
