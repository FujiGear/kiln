// Made by tools/docs-site/snippets.py from docs/kiln/modding/game-look-ui.md: do not edit; edit the page or
// tools/docs-site/snippets.json and run python3 -I tools/docs-site/snippets.py
#pragma warning disable CS1591

namespace DocSnippets.docs_modding_game_look_ui_2
{
    using static DocSnippets.docs_modding_game_look_ui_2.Stubs;
    internal static class Stubs
    {
        public static UiDraw ui => default!;
    }
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 93 "docs/kiln/modding/game-look-ui.md"
var s = UiGameLook.Scale.Scale;                               // pixels per UI unit
var pad = UiGameLook.Tokens.Metric(UiMetric.PanelPadding) * s; // 32 units in pixels
var (x, y) = (ui.Cursor.ScreenX, ui.Cursor.ScreenY);            // drawing calls take screen pixels
ui.DrawRect(UiLayer.Window, x, y, x + 300 * s, y + 49 * s, UiGameLook.Tokens[UiToken.Panel]);
#line default
        }
    }
}

namespace DocSnippets.docs_modding_game_look_ui_3
{
    using static DocSnippets.docs_modding_game_look_ui_3.Stubs;
    internal static class Stubs
    {
        public static UiDraw ui => default!;
    }
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
            bool _plain = false;
#line 136 "docs/kiln/modding/game-look-ui.md"
var frost = new UiTokenOverride()
    .SetColor(UiToken.Gold, Color.FromRgba(0x93cddbff))   // a frost-blue focus outline
    .SetMetric(UiMetric.ButtonHeight, 40);
using (ui.TokenOverride(frost))
{
    ui.Text("Frost tools");
}
using (ui.TokenLook())
{
    ui.Checkbox("Plain ImGui, game look", ref _plain);
}
#line default
        }
    }
}

namespace DocSnippets.docs_modding_game_look_ui_4
{
    using static DocSnippets.docs_modding_game_look_ui_4.Stubs;
    internal static class Stubs
    {
        public static UiDraw ui => default!;
    }
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 177 "docs/kiln/modding/game-look-ui.md"
var c = ui.Cursor;
ui.StyledText(c.ScreenX, c.ScreenY, "LANTERNS", GameTextStyle.UiCaption);
var (w, h) = ui.MeasureStyledText("LANTERNS", GameTextStyle.UiCaption);
ui.StyledText(c.ScreenX, c.ScreenY + h + 4 * ui.Scale, "Moon white", GameTextStyle.UiBody);
#line default
        }
    }
}

namespace DocSnippets.docs_modding_game_look_ui_5
{
    using static DocSnippets.docs_modding_game_look_ui_5.Stubs;
    internal static class Stubs
    {
        public static UiDraw ui => default!;
        public static float x0 => default!;
        public static float y0 => default!;
        public static float x1 => default!;
        public static float y1 => default!;
    }
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 204 "docs/kiln/modding/game-look-ui.md"
var frame = UiGameLook.Art(UiArt.FrameFull);
var t = UiGameLook.Tokens;
ui.DrawRect(UiLayer.Window, x0, y0, x1, y1, t[UiToken.Panel]);                    // the surface, always
if (frame is null || !ui.NineSlice(frame, x0, y0, x1, y1, t[UiToken.Trim]))
    ui.DrawRect(UiLayer.Window, x0, y0, x1, y1, t[UiToken.Edge], 0, 2 * ui.Scale);  // the flat fallback: an outline
#line default
        }
    }
}
