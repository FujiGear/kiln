// SPDX-License-Identifier: MIT
// What the Kiln shell's four "system" pages share (Keys, Server, Conflicts, Tools: lane C4 of the in-game UI redesign,
// 0.2.0-dev.32.2; plates 03-06 and 14; the mock's style.css .split.system-split): the split of the work area into the list
// book on the left and the framed inspector on the right, the book's head (title, counter), the inspector's motif, and the
// small drawing pieces (styled text in another colour token, wrapped paragraphs, the game's icons, badges, a scroll rail).
// Sizes are UI units (1920x1080 = 1 unit a pixel) times the shell's scale; colours are the tokens in effect (the shell's
// open / section fade included). Without kiln.ui.widgets (an older kiln-ui.dll) each page shows today's page instead.
// Render thread only.
#pragma warning disable KILNX033 // the redesign's own use of its experimental surface

namespace Kiln;

/// <summary>The rectangles of a system page in screen pixels.</summary>
/// <param name="Book">The list book on the left (the page's records).</param>
/// <param name="Info">The framed inspector on the right.</param>
internal readonly record struct SystemSplit(PageRect Book, PageRect Info)
{
    /// <summary>style.css .system-split: two columns 1.46fr : 0.87fr with a 22-unit gap.</summary>
    internal const float BookShare = 1.46f, InfoShare = 0.87f, Gap = 22;

    /// <summary>The split of a work area <paramref name="c"/> at <paramref name="s"/> pixels per unit.</summary>
    public static SystemSplit Of(PageRect c, float s)
    {
        var gap = Gap * s;
        var w = Math.Max(0, c.Width - gap);
        var book = MathF.Round(w * BookShare / (BookShare + InfoShare));
        return new SystemSplit(new PageRect(c.X, c.Y, book, c.Height), new PageRect(c.X + book + gap, c.Y, w - book, c.Height));
    }
}

/// <summary>The drawing pieces of the system pages, for one frame (<see cref="Begin"/>).</summary>
internal sealed class SystemDraw
{
    public UiDraw Ui = null!;
    public float S = 1;
    public UiTokens T = UiGameLook.Tokens;
    public ShellPageContext Ctx = null!;

    /// <summary>Starts a frame of a page: the tokens in effect now (the shell's fade included).</summary>
    public SystemDraw Begin(UiDraw ui, ShellPageContext ctx)
    {
        Ui = ui;
        Ctx = ctx;
        S = ctx.Scale > 0 ? ctx.Scale : 1;
        T = UiGameLook.Tokens;
        return this;
    }

    /// <summary><paramref name="units"/> in pixels.</summary>
    public float U(float units) => units * S;

    public Color C(UiToken token, float alpha = 1)
    {
        var c = T[token];
        return alpha >= 0.999f ? c : c.WithAlpha((byte)Math.Clamp(MathF.Round(c.A * alpha), 0, 255));
    }

    // ---- text ----

    private static readonly Dictionary<(GameTextStyle, UiToken), UiTokenOverride> Inks = [];
    private static uint _inksRevision = uint.MaxValue;

    /// <summary>Styled text at (x, y) screen pixels; <paramref name="size"/> in units (0: the style's); <paramref
    /// name="ink"/> another colour token than the style's.</summary>
    public void Text(float x, float y, string? text, GameTextStyle style, float size = 0, UiToken? ink = null, TextAlign align = TextAlign.Left)
    {
        if (string.IsNullOrEmpty(text)) return;
        var type = T.TypeOf(style);
        if (ink is null || ink == type.Color)
        {
            Ui.StyledText(x, y, text, style, size, align);
            return;
        }
        using (Ui.TokenOverride(InkOf(style, ink.Value))) Ui.StyledText(x, y, text, style, size, align);
    }

    private UiTokenOverride InkOf(GameTextStyle style, UiToken ink) => InkOf(T, style, ink);

    /// <summary>The override that draws <paramref name="style"/> in <paramref name="ink"/> under tokens <paramref name="t"/>
    /// (made once per tokens' revision). Render thread.</summary>
    internal static UiTokenOverride InkOf(UiTokens t, GameTextStyle style, UiToken ink)
    {
        if (t.Revision != _inksRevision)
        {
            Inks.Clear();
            _inksRevision = t.Revision;
        }
        if (!Inks.TryGetValue((style, ink), out var o))
            Inks[(style, ink)] = o = new UiTokenOverride().SetType(style, t.TypeOf(style) with { Color = ink });
        return o;
    }

    /// <summary>The size of styled text in pixels.</summary>
    public (float W, float H) Measure(string? text, GameTextStyle style, float size = 0) =>
        string.IsNullOrEmpty(text) ? (0, 0) : Ui.MeasureStyledText(text, style, size);

    /// <summary>The face's line: 1.2 em, what the game's Harmonique measures (MeasureStyledText's height) at every size.</summary>
    internal const float LineEm = 1.2f;

    /// <summary>The height a line of <paramref name="style"/> at <paramref name="size"/> units (0: the style's) takes in a stack of
    /// rows, in pixels: the face's line, not the measured text, so the rows keep the plates' rhythm with any font (the
    /// preview's stand-in faces measure 1.36 em and pushed every following row down).</summary>
    public float Line(GameTextStyle style, float size = 0) => U((size > 0 ? size : T.TypeOf(style).Size) * LineEm);

    /// <summary>Text cut with "…" to fit <paramref name="width"/> pixels.</summary>
    public string Fit(string text, GameTextStyle style, float size, float width) =>
        TextFit.Ellipsize(text, width, t => Measure(t, style, size).W);

    private readonly Dictionary<(string, GameTextStyle, float, int), string[]> _wrapped = [];
    private uint _wrappedRevision = uint.MaxValue;

    /// <summary>A paragraph wrapped at <paramref name="width"/> pixels from (x, y); answers its height in pixels.
    /// <paramref name="maxLines"/> cuts it (the last line ends in "…").</summary>
    public float Paragraph(float x, float y, float width, string? text, GameTextStyle style, float size = 0, UiToken? ink = null,
        int maxLines = int.MaxValue, float lineGap = 1.3f)
    {
        if (string.IsNullOrEmpty(text) || width <= 0) return 0;
        var lines = Wrap(text, style, size, width);
        var h = Line(style, size);
        // style.css line-height: the font size times lineGap (the measured height carries the face's own leading)
        var step = (size > 0 ? U(size) : h) * lineGap;
        var n = Math.Min(lines.Length, maxLines);
        for (var i = 0; i < n; i++)
        {
            var line = i == n - 1 && n < lines.Length ? Fit(lines[i] + " …", style, size, width) : lines[i];
            Text(x, y + i * step, line, style, size, ink);
        }
        return n == 0 ? 0 : (n - 1) * step + h;
    }

    /// <summary>How many lines of a <see cref="Paragraph"/> in <paramref name="style"/> at <paramref name="size"/> units fit in
    /// <paramref name="height"/> pixels (0 when not one).</summary>
    public int LinesIn(float height, GameTextStyle style, float size = 0, float lineGap = 1.3f)
    {
        var h = Line(style, size);
        var step = (size > 0 ? U(size) : h) * lineGap;
        if (height < h || step <= 0) return 0;
        return (int)Math.Min(int.MaxValue - 1, MathF.Floor((height - h) / step)) + 1;
    }

    /// <summary>The lines of a wrapped paragraph (cached per text, style and width).</summary>
    public string[] Wrap(string text, GameTextStyle style, float size, float width)
    {
        if (T.Revision != _wrappedRevision || _wrapped.Count > 512)
        {
            _wrapped.Clear();
            _wrappedRevision = T.Revision;
        }
        var key = (text, style, size, (int)width);
        if (!_wrapped.TryGetValue(key, out var lines))
            _wrapped[key] = lines = TextFit.Wrap(text, width, t => Measure(t, style, size).W);
        return lines;
    }

    /// <summary>A tip with <paramref name="text"/> whole over everything, at (x, y) (its top left; kept left of <paramref
    /// name="right"/>): a name a row had to cut, shown while the pointer is on it or it has the focus.</summary>
    public void Tip(float x, float y, string text, float right)
    {
        var (tw, th) = Measure(text, GameTextStyle.UiControl, 21);
        float pad = U(10), w = tw + 2 * pad, h = th + U(12);
        x = Math.Max(U(4), Math.Min(x - pad, right - w));
        y -= U(6);
        Ui.DrawRect(UiLayer.Foreground, x, y, x + w, y + h, C(UiToken.Tooltip));
        Ui.DrawRect(UiLayer.Foreground, x, y, x + w, y + h, C(UiToken.TooltipEdge), 0, Math.Max(1, U(1)));
        using (Ui.TokenOverride(InkOf(GameTextStyle.UiControl, UiToken.Ink)))
            Ui.StyledText(x + pad, y + U(6), text, GameTextStyle.UiControl, 21, TextAlign.Left, UiLayer.Foreground);
    }

    // ---- shapes and art ----

    public void Rect(float x0, float y0, float x1, float y1, Color c, float thickness = 0) =>
        Ui.DrawRect(UiLayer.Window, x0, y0, x1, y1, c, 0, thickness);

    /// <summary>A hairline across (x0, x1) at y.</summary>
    public void Rule(float x0, float x1, float y, UiToken token = UiToken.Rule, float alpha = 1) =>
        Rect(x0, y, x1, y + Math.Max(1, U(1)), C(token, alpha));

    private static readonly UiNineSliceOptions Stretched = new() { Stretch = true };

    /// <summary>A white-mask icon of the game's UI art (its configuration's field path), tinted. False when it is not ready.</summary>
    public bool Icon(string path, float x, float y, float size, Color tint)
    {
        var art = UiGameLook.ArtAt(path);
        return art is { State: UiArtState.Ready } && Ui.NineSlice(art, x, y, x + size, y + size, tint, UiLayer.Window, Stretched);
    }

    /// <summary><see cref="Icon"/>, or Kiln's own emblem in its place (a diamond in a diamond, tinted) when this game build
    /// has no such art or it is not read yet: never a blank.</summary>
    public void IconOr(string path, float x, float y, float size, Color tint)
    {
        if (Icon(path, x, y, size, tint)) return;
        float cx = x + size / 2, cy = y + size / 2;
        Diamond(cx, cy, size * 0.62f, tint);
        Diamond(cx, cy, size * 0.62f - U(4), C(UiToken.Panel));
        Diamond(cx, cy, size * 0.26f, tint);
    }

    /// <summary>The design's small diamond (the game's art, or a square).</summary>
    public void Diamond(float cx, float cy, float size, Color fill)
    {
        var art = UiGameLook.Art(UiArt.Diamond);
        var h = size / 2;
        if (art is { State: UiArtState.Ready } && Ui.NineSlice(art, cx - h, cy - h, cx + h, cy + h, fill, UiLayer.Window, Stretched)) return;
        var q = h * 0.72f;
        Ui.DrawRect(UiLayer.Window, cx - q, cy - q, cx + q, cy + q, fill);
    }

    // ---- placing widgets ----

    /// <summary>The cursor at (x, y) screen pixels in the current window or child region (its scroll included).</summary>
    public void At(float x, float y)
    {
        var c = Ui.Cursor;
        Ui.SetCursor(x - c.WindowX, y - c.WindowY + c.ScrollY);
    }

    /// <summary>A state badge (kiln.ui.widgets) whose right edge is at <paramref name="right"/>, centred on <paramref
    /// name="cy"/>; answers its left edge.</summary>
    public float Badge(float right, float cy, string text, UiTone tone)
    {
        // kiln.ui.widgets' badge: 9-unit padding, an 11-unit glyph, a 7-unit gap, the words at 17 units (widgets_state.h)
        var (tw, th) = Measure(text, GameTextStyle.UiSecondary, 17);
        var w = U(2 * 9 + 11 + 7) + tw;
        var h = U(8) + Math.Max(th * 1.12f, U(11));
        Ui.PlaceNextWidget(right - w, cy - h / 2, right, cy + h / 2);
        Ui.StateBadge(text, tone);
        return right - w;
    }

    /// <summary>A thin scroll rail with the game's thumb at the right edge of a scrolled region (x is the rail's left).</summary>
    public void ScrollRail(float x, float y0, float y1, float scroll, float scrollMax)
    {
        if (scrollMax <= 0.5f || y1 <= y0) return;
        var w = U(4);
        Rect(x, y0, x + w, y1, C(UiToken.Field));
        var view = y1 - y0;
        var thumb = Math.Max(U(36), view * view / (view + scrollMax));
        var t = y0 + (view - thumb) * Math.Clamp(scroll / scrollMax, 0, 1);
        var art = UiGameLook.Art(UiArt.ScrollThumb);
        if (!(art is { State: UiArtState.Ready } && Ui.NineSlice(art, x - U(2), t, x + w + U(2), t + thumb, C(UiToken.ScrollThumb))))
            Rect(x, t, x + w, t + thumb, C(UiToken.ScrollThumb));
    }

    /// <summary>A clickable area (an ImGui selectable without its own drawing) over (x0, y0)-(x1, y1) screen pixels; the page
    /// draws it. Answers the click and its hover and focus.</summary>
    public (bool Clicked, UiItem Item) Hit(string id, float x0, float y0, float x1, float y1, bool focusNow = false, bool disabled = false)
    {
        At(x0, y0);
        var clear = Color.Black.WithAlpha(0);
        bool clicked;
        using (Ui.PushColor(UiColorSlot.Header, clear))
        using (Ui.PushColor(UiColorSlot.HeaderHovered, clear))
        using (Ui.PushColor(UiColorSlot.HeaderActive, clear))
        using (Ui.PushColor(UiColorSlot.NavCursor, clear))  // the page draws the focus outline (FocusRing)
        {
            if (focusNow) Ui.FocusKeyboardHere();
            clicked = Ui.Selectable(id, false, Math.Max(1, x1 - x0), Math.Max(1, y1 - y0),
                UiSelectableFlags.AllowOverlap | (disabled ? UiSelectableFlags.Disabled : 0));
        }
        return (clicked && !disabled, Ui.LastItem);
    }

    /// <summary>The focus outline around a hand-drawn control, when keyboard or controller navigation shows.</summary>
    public void Focus(float x0, float y0, float x1, float y1)
    {
        if (!Ctx.NavVisible) return;
        Ui.FocusRing(x0, y0, x1, y1);
    }

    // ---- the split's parts ----

    /// <summary>The book's head: the screen title in capitals and a counter on the right. Answers the head's bottom.</summary>
    public float Head(PageRect book, string title, string? counter, UiTone? counterTone = null)
    {
        float x = book.X + U(33), y = book.Y + U(26);
        Text(x, y, title.ToUpper(System.Globalization.CultureInfo.CurrentCulture), GameTextStyle.UiScreenTitle, 46);
        var th = Line(GameTextStyle.UiScreenTitle, 46);
        if (!string.IsNullOrEmpty(counter))
        {
            var right = book.Right - U(33);
            var cy = y + th / 2 + U(4);
            if (counterTone is { } tone) Badge(right, cy, counter, tone);
            else
            {
                // style.css .counter: 19 units, #d3c7a9 (the warm caption's colour, not the frames' gold)
                var (_, ch) = Measure(counter, GameTextStyle.UiSecondary, 19);
                Text(right, cy - ch / 2, counter, GameTextStyle.UiSecondary, 19, UiToken.CaptionGold, TextAlign.Right);
            }
        }
        return y + th + U(30);
    }

    /// <summary>Units from the inspector's bottom edge to its foot's buttons' bottom: more than the framed panel's padding
    /// (32), or the panel (an ImGui child without NoScrollbar) scrolls by the difference: a scrollbar shows and the focus
    /// scrolls its items away from what the page draws at fixed places.</summary>
    internal const float InfoFoot = 34;

    /// <summary>Units between the inspector's paragraph and its first divider (style.css .info p's margin and the section
    /// head's).</summary>
    internal const float InfoSectionGap = 13;

    /// <summary>Where the inspector's foot buttons end (screen pixels).</summary>
    public float FootBottom(PageRect info) => info.Bottom - U(InfoFoot);

    /// <summary>The inspector's motif (the section's icon over the rule) and its caption and heading; answers where the body
    /// starts.</summary>
    public float InfoTop(PageRect info, string icon, string caption, string heading)
    {
        float x0 = info.X + U(35), x1 = info.Right - U(35), y = info.Y + U(30);
        var motif = U(102);
        IconOr(icon, x0 + U(2), y - U(4) + (motif - U(61)) / 2, U(61), C(UiToken.Trim));
        Rule(x0, x1, y - U(4) + motif, UiToken.Divider, 0.8f);
        y += motif + U(12);
        Text(x0, y, caption.ToUpper(System.Globalization.CultureInfo.CurrentCulture), GameTextStyle.UiCaption, 16, UiToken.CaptionGold);
        y += Line(GameTextStyle.UiCaption, 16) + U(9);
        y += Paragraph(x0, y, x1 - x0, heading, GameTextStyle.UiWindowTitle, 43, maxLines: 2, lineGap: 1.1f) + U(12);
        return y;
    }

    /// <summary>A caption with the diamond-tipped rule across (x0, x1) at y (style.css .divider), and a trailing note; answers
    /// the bottom.</summary>
    public float Divider(float x0, float x1, float y, string caption, string? trailing = null)
    {
        y += U(16);
        var cap = caption.ToUpper(System.Globalization.CultureInfo.CurrentCulture);
        var cw = Measure(cap, GameTextStyle.UiCaption, 16).W;
        var ch = Line(GameTextStyle.UiCaption, 16);
        Text(x0, y, cap, GameTextStyle.UiCaption, 16, UiToken.CaptionGold);
        var cy = y + ch / 2;
        var lx = x0 + cw + U(12);
        var rx = x1;
        if (!string.IsNullOrEmpty(trailing))
        {
            var (tw, th) = Measure(trailing, GameTextStyle.UiSecondary, 17);
            Text(x1, cy - th / 2, trailing, GameTextStyle.UiSecondary, 17, UiToken.Muted, TextAlign.Right);
            rx = x1 - tw - U(12);
        }
        if (rx - lx > U(8))
        {
            Rule(lx, rx, cy, UiToken.Divider, 0.6f);
            Diamond(lx + U(2), cy, U(5), C(UiToken.Trim, 0.8f));
        }
        return y + ch + U(10);
    }

    /// <summary>A key on the left and a value on the right over a hairline (style.css .pair, 42 units); answers the bottom.</summary>
    public float Pair(float x0, float x1, float y, string key, string value, UiToken valueInk = UiToken.Ink, float height = 42)
    {
        var h = U(height);
        var (_, kh) = Measure(key, GameTextStyle.UiControl, 21);
        var (vw, _) = Measure(value, GameTextStyle.UiControl, 21);
        var cy = y + h / 2;
        var keyRoom = Math.Max(U(40), x1 - x0 - vw - U(18));
        Text(x0, cy - kh / 2, Fit(key, GameTextStyle.UiControl, 21, keyRoom), GameTextStyle.UiControl, 21, UiToken.Sub);
        Text(x1, cy - kh / 2, Fit(value, GameTextStyle.UiControl, 21, x1 - x0 - U(60)), GameTextStyle.UiControl, 21, valueInk, TextAlign.Right);
        Rule(x0, x1, y + h - U(1), UiToken.Rule, 0.4f);
        return y + h;
    }
}

/// <summary>Word wrapping and cutting by a measure (pure: the tests give a measure of their own).</summary>
internal static class TextFit
{
    /// <summary>The lines of <paramref name="text"/> no wider than <paramref name="width"/> (a word wider than that alone on
    /// its line, cut); new lines in the text are kept.</summary>
    public static string[] Wrap(string text, float width, Func<string, float> measure)
    {
        var lines = new List<string>();
        foreach (var para in text.Replace("\r", "").Split('\n'))
        {
            var words = para.Split(' ', StringSplitOptions.RemoveEmptyEntries);
            if (words.Length == 0)
            {
                lines.Add("");
                continue;
            }
            var line = "";
            foreach (var word in words)
            {
                var next = line.Length == 0 ? word : line + " " + word;
                if (line.Length > 0 && measure(next) > width)
                {
                    lines.Add(line);
                    line = word;
                }
                else line = next;
                if (measure(line) > width) line = Ellipsize(line, width, measure);
            }
            lines.Add(line);
        }
        return [.. lines];
    }

    /// <summary>Text for a widget's label that carries words from elsewhere (a mod's name, a server's window title): its
    /// "##" broken up, as ImGui shows a label only up to its first "##" and takes what follows as the widget's id.</summary>
    public static string NoId(string text) => text.Contains("##", StringComparison.Ordinal) ? text.Replace("##", "# #", StringComparison.Ordinal) : text;

    /// <summary><paramref name="text"/>, or its start and "…" when it is wider than <paramref name="width"/>.</summary>
    public static string Ellipsize(string text, float width, Func<string, float> measure)
    {
        if (measure(text) <= width) return text;
        int lo = 0, hi = text.Length;
        while (lo < hi)
        {
            var mid = (lo + hi + 1) / 2;
            if (measure(text[..mid].TrimEnd() + "…") <= width) lo = mid;
            else hi = mid - 1;
        }
        // never split a surrogate pair
        if (lo > 0 && lo < text.Length && char.IsHighSurrogate(text[lo - 1])) lo--;
        return lo == 0 ? "…" : text[..lo].TrimEnd() + "…";
    }

    /// <summary>A code name in words: "maxStack" -> "Max stack", "build_radius" -> "Build radius", "game:wood_logs" -> "Wood
    /// logs", "kiln.devtools.status" -> "Status" (the last part). For records Kiln has no name of; the raw form stays behind
    /// the raw-ID view.</summary>
    public static string Humanize(string? code)
    {
        if (string.IsNullOrWhiteSpace(code)) return "";
        var s = code.Trim();
        var colon = s.LastIndexOf(':');
        if (colon >= 0 && colon < s.Length - 1) s = s[(colon + 1)..];
        var dot = s.LastIndexOf('.');
        if (dot >= 0 && dot < s.Length - 1) s = s[(dot + 1)..];
        var sb = new System.Text.StringBuilder(s.Length + 8);
        for (var i = 0; i < s.Length; i++)
        {
            var ch = s[i];
            if (ch is '_' or '-' or '/')
            {
                if (sb.Length > 0 && sb[^1] != ' ') sb.Append(' ');
                continue;
            }
            // a capital after a small letter or a digit starts a word ("maxStack", "tier2Cap"); a run of capitals stays ("UIScale" -> "UI scale")
            if (char.IsUpper(ch) && i > 0 && (char.IsLower(s[i - 1]) || char.IsDigit(s[i - 1]) ||
                                              (char.IsUpper(s[i - 1]) && i + 1 < s.Length && char.IsLower(s[i + 1]))))
                if (sb.Length > 0 && sb[^1] != ' ') sb.Append(' ');
            sb.Append(ch);
        }
        var words = sb.ToString().Split(' ', StringSplitOptions.RemoveEmptyEntries);
        for (var i = 0; i < words.Length; i++)
        {
            var w = words[i];
            var acronym = w.Length > 1 && w.All(c => !char.IsLetter(c) || char.IsUpper(c));
            words[i] = i == 0 ? char.ToUpperInvariant(w[0]) + (acronym ? w[1..] : w[1..].ToLowerInvariant())
                              : acronym ? w : w.ToLowerInvariant();
        }
        return string.Join(' ', words);
    }
}
