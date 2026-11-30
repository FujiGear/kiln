// SPDX-License-Identifier: MIT
// The Settings form's side panel (the in-game UI redesign, 0.2.0-dev.32.2, lane C3; DESIGN.md "Settings and actions": "the
// right pane explains the focused setting"; plates 16 and 17; the mock's settings.js inspector() and style.css .panel.info):
// the framed panel with the setting's motif, "Setting details", its name and what it does; VALUE (current, default, the range
// and its increment, or the choices); SCOPE (who can change it, when it takes effect); a pending restart with the value
// running this session; why the last change was refused; for a slider whose range only ends the slider, a field to type an
// exact value past it; and "# Show raw ID" for the config key. What it says is SettingsFacts (pure, tested). Render thread.
#pragma warning disable KILNX033 // the redesign's own use of its experimental surface

namespace Kiln;

/// <summary>What the inspector says about a field, as words (no drawing).</summary>
internal static class SettingsFacts
{
    /// <summary>The VALUE pairs: Current, Default, then Range and Increment (a slider) or Choices.</summary>
    public static IReadOnlyList<(string Key, string Value)> Value(SettingField f, object? shown)
    {
        var pairs = new List<(string, string)> { (KilnText.T("settingspage.inspector.current"), SettingsText.Value(f, shown)) };
        if (f.Default is not null) pairs.Add((KilnText.T("settingspage.inspector.default"), SettingsText.Value(f, f.Default)));
        switch (f.Kind)
        {
            case SettingKind.Slider:
                pairs.Add((KilnText.T("settingspage.inspector.range"), SettingsText.Range(f)));
                if (f.Step > 0) pairs.Add((KilnText.T("settingspage.inspector.increment"), SettingsText.Number(f, f.Step)));
                break;
            case SettingKind.Choice:
            case SettingKind.Toggle:
                pairs.Add((KilnText.T("settingspage.inspector.choices"), SettingsText.ChoiceList(f)));
                break;
            default:
                if (f.Hint is { Length: > 0 } hint) pairs.Add((KilnText.T("settingspage.inspector.format"), hint));
                break;
        }
        return pairs;
    }

    /// <summary>The SCOPE pairs: who can change it, when it takes effect.</summary>
    public static IReadOnlyList<(string Key, string Value)> Scope(SettingField f) =>
    [
        (KilnText.T("settingspage.inspector.changed_by"), KilnText.T(f.Who switch
        {
            SettingWho.Host => "settingspage.who.host",
            SettingWho.Server => "settingspage.who.server",
            SettingWho.Game => "settingspage.who.game",
            _ => "settingspage.who.player",
        })),
        (KilnText.T("settingspage.inspector.takes_effect"), KilnText.T(f.RequiresRestart ? "settingspage.when.next_launch" : "settingspage.when.now")),
    ];

    /// <summary>"Active this session · 160 m" while a restart is pending; else null.</summary>
    public static string? Pending(SettingField f) =>
        f.RestartPending ? KilnText.T("settingspage.inspector.active", ("value", SettingsText.Value(f, f.Active))) : null;
}

/// <summary>The inspector panel beside an owner's form.</summary>
internal sealed class SettingsInspector
{
    private bool _raw;
    private string _exactKey = "", _exact = "";
    private string? _exactError;

    /// <summary>Draws the panel at the cursor, <paramref name="widthUnits"/> x <paramref name="heightUnits"/>, about
    /// <paramref name="f"/> (null: the owner has no fields; the panel says so). <paramref name="apply"/> applies a value
    /// typed in the exact-value field; <paramref name="typed"/> reads such a text (null: not a value the field takes).</summary>
    public void Draw(UiDraw ui, ShellPageContext ctx, UiTokens t, SettingsOwner owner, SettingField? f, object? shown,
        Action<string, object> apply, Func<string, string, object?> typed, float widthUnits, float heightUnits)
    {
        if (!ui.BeginGamePanel("kiln.settings.inspector", UiPanelStyle.Framed, widthUnits, heightUnits)) return;
        try
        {
            using var _ = ui.Id("kiln.settings.inspector");
            Body(ui, ctx, t, owner, f, shown, apply, typed);
        }
        finally
        {
            ui.EndGamePanel();
        }
    }

    private void Body(UiDraw ui, ShellPageContext ctx, UiTokens t, SettingsOwner owner, SettingField? f, object? shown,
        Action<string, object> apply, Func<string, string, object?> typed)
    {
        var s = ctx.Scale;
        var p = ui.Cursor;
        float x0 = p.WindowX + 35 * s, x1 = p.WindowX + p.WindowWidth - 35 * s - (p.ScrollMaxY > 0 ? 14 * s : 0);
        var w = x1 - x0;
        var y = p.ScreenY + 30 * s;

        // the motif: the game's cogwheel over the panel's rings, a rule under it (style.css .motif)
        var cog = UiGameLook.ArtAt("icons.genericIcons.settings");
        if (cog is { State: UiArtState.Ready })
            ui.NineSlice(cog, x0, y + 20 * s, x0 + 61 * s, y + 81 * s, t[UiToken.CaptionGold], UiLayer.Window, Stretched);
        ui.DrawRect(UiLayer.Window, x0, y + 102 * s, x1, y + 103 * s, t[UiToken.Divider].WithAlpha(150));
        y += 120 * s;
        SettingsDraw.MoveTo(ui, x0, y);
        if (f is null)
        {
            SettingsDraw.Paragraph(ui, t, KilnText.T("settingspage.inspector.none"), GameTextStyle.UiBody, UiToken.Sub, x0, w);
            return;
        }
        SettingsDraw.Text(ui, t, x0, y, KilnText.T("settingspage.inspector.caption"), GameTextStyle.UiCaption);
        ui.Space(1, 30 * s);
        SettingsDraw.Paragraph(ui, t, f.Label, GameTextStyle.UiWindowTitle, UiToken.Ink, x0, w);
        ui.Space(1, 11 * s);
        if (f.Description is { Length: > 0 } about)
        {
            SettingsDraw.Paragraph(ui, t, about, GameTextStyle.UiBody, UiToken.Sub, x0, w);
            ui.Space(1, 24 * s);
        }

        Divider(ui, x0, x1, KilnText.T("settingspage.inspector.value"), s);
        foreach (var (k, v) in SettingsFacts.Value(f, shown)) Pair(ui, t, k, v, x0, x1, s);
        Divider(ui, x0, x1, KilnText.T("settingspage.inspector.scope"), s);
        foreach (var (k, v) in SettingsFacts.Scope(f)) Pair(ui, t, k, v, x0, x1, s);
        if (f.Locked is { } locked)
        {
            ui.Space(1, 12 * s);
            SettingsDraw.Paragraph(ui, t, locked, GameTextStyle.UiSecondary, UiToken.Sub, x0, w);
        }
        if (SettingsFacts.Pending(f) is { } active)
        {
            // style.css #fieldinfo .pending: the badge, then what runs until the next launch
            var py = ui.Cursor.ScreenY + 18 * s;
            ui.PlaceNextWidget(x0, py, x0 + 136 * s, py + 30 * s);
            ui.StateBadge(KilnText.T("settingspage.marker.restart"), UiTone.Warn);
            SettingsDraw.Text(ui, t, x0 + 150 * s, py + 4 * s, SettingsDraw.Fit(ui, active, GameTextStyle.UiSecondary, w - 150 * s),
                GameTextStyle.UiSecondary, UiToken.Sub);
            SettingsDraw.MoveTo(ui, x0, py + 48 * s);
        }
        if (f.Error is { } error)
        {
            ui.Space(1, 12 * s);
            SettingsDraw.Paragraph(ui, t, error, GameTextStyle.UiSecondary, UiToken.Bad, x0, w);
        }
        if (f.Kind == SettingKind.Slider && f.Editable && (f.SoftMin || f.SoftMax)) Exact(ui, ctx, t, owner, f, shown, apply, typed, x0, w);

        // the raw id, on demand (DESIGN.md: ids only in a raw "#" view)
        ui.Space(1, 22 * s);
        SettingsDraw.MoveTo(ui, x0, ui.Cursor.ScreenY);
        ui.CheckOption(KilnText.T("settingspage.inspector.raw") + "##raw", ref _raw, new UiWidgetOptions { Compact = true });
        if (_raw && f.RawId.Length > 0)
        {
            ui.Space(1, 6 * s);
            SettingsDraw.Paragraph(ui, t, f.RawId, GameTextStyle.UiSecondary, UiToken.Muted, x0, w);
        }
    }

    // A slider whose range only ends the slider: a value past it is typed here (ConfigScreens.TryNumber decides).
    private void Exact(UiDraw ui, ShellPageContext ctx, UiTokens t, SettingsOwner owner, SettingField f, object? shown,
        Action<string, object> apply, Func<string, string, object?> typed, float x0, float w)
    {
        var s = ctx.Scale;
        if (_exactKey != owner.Id + "/" + f.Key)
        {
            _exactKey = owner.Id + "/" + f.Key;
            _exact = SettingsText.Value(f, shown).Replace(f.Unit, "", StringComparison.Ordinal);
            _exactError = null;
        }
        ui.Space(1, 18 * s);
        SettingsDraw.Text(ui, t, x0, ui.Cursor.ScreenY, KilnText.T("settingspage.inspector.exact"), GameTextStyle.UiSecondary, UiToken.Sub);
        ui.Space(1, 28 * s);
        var y = ui.Cursor.ScreenY;
        ui.PlaceNextWidget(x0, y, x0 + Math.Min(w, 220 * s), y + 47 * s);
        ui.TextBox("##exact", ref _exact, "", 32, new UiWidgetOptions { Error = _exactError });
        var st = ui.LastWidget;
        if (st.Active) ctx.HoldKeys();
        if (st.Submitted)
        {
            if (typed(f.Key, _exact) is { } v)
            {
                apply(f.Key, v);
                _exactError = null;
            }
            else _exactError = KilnText.T("settingspage.inspector.exact_refused");
        }
        SettingsDraw.MoveTo(ui, x0, y + (_exactError is null ? 52 : 74) * s);
    }

    private static readonly UiNineSliceOptions Stretched = new() { Stretch = true };

    private static void Divider(UiDraw ui, float x0, float x1, string caption, float s)
    {
        ui.Space(1, 6 * s);
        var y = ui.Cursor.ScreenY;
        ui.PlaceNextWidget(x0, y, x1, y + 24 * s);
        ui.SectionDivider(caption);
        SettingsDraw.MoveTo(ui, x0, y + 30 * s);
    }

    // a key / value pair over a hairline (the value right-aligned, wrapped to two thirds of the width when long)
    private static void Pair(UiDraw ui, UiTokens t, string key, string value, float x0, float x1, float s)
    {
        var y = ui.Cursor.ScreenY;
        var maxW = (x1 - x0) * 0.7f;
        var lines = SettingsText.Wrap(value, maxW, l => ui.MeasureStyledText(l, GameTextStyle.UiBody).Width);
        var lh = ui.MeasureStyledText("Ag", GameTextStyle.UiBody).Height;
        var h = Math.Max(42 * s, lines.Count * lh + 16 * s);
        if (lines.Count <= 1)
        {
            ui.PlaceNextWidget(x0, y, x1, y + h);
            ui.ValueRow(key, value);
            SettingsDraw.MoveTo(ui, x0, y + h);
            return;
        }
        SettingsDraw.Text(ui, t, x0, y + 8 * s, key, GameTextStyle.UiBody, UiToken.Sub);
        for (var i = 0; i < lines.Count; i++)
            SettingsDraw.Text(ui, t, x1, y + 8 * s + i * lh, lines[i], GameTextStyle.UiBody, UiToken.Ink, TextAlign.Right);
        ui.DrawRect(UiLayer.Window, x0, y + h - 1, x1, y + h, t[UiToken.Rule]);
        SettingsDraw.MoveTo(ui, x0, y + h);
    }
}
