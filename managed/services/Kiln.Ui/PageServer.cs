// SPDX-License-Identifier: MIT
// The Kiln shell's Server page (lane C4, plates 04 and 14): the world this game is in (who hosts it, its name, Kiln's
// handshake state), the players of a hosted world, the round trip, the mod sync (content and synced configs), the server's
// warnings and mods; on the right the server windows: the player's switches (every server, this server), the windows the
// server offers, and the chosen one opened in a dialog over the shell (Kiln.Blocks draws its rows, ServerSection). The
// network's counters, channels, admission and the replication inspector moved to Tools > Status; a shroudlink server's own
// menus ("Server menus") open in the same dialog. Without kiln.ui.widgets
// today's Server section shows instead. Render thread only.
#pragma warning disable KILNX033 // the redesign's own use of its experimental surface

namespace Kiln;

internal static partial class KilnShell
{
    static partial void ServerPage(ref IKilnPage? page) => page = new PageServer();

    // the header's world name: the server this game joined, or the one it hosts
    static partial void WorldName(ref string? name) => name = PageServer.WorldNameNow();
}

/// <summary>The Server page.</summary>
internal sealed class PageServer : IKilnPage
{
    private readonly SystemDraw _d = new();
    private ServerView _view = new();
    private long _readAt = long.MinValue;
    private string? _choice;          // the offered window the inspector shows
    private bool _dialog, _dialogAppearing;
    private bool _menus;              // the dialog shows the shroudlink server's own menus, not a server window
    private float _dialogRows, _titleH; // the open window's rows' and title's heights last frame (the dialog's size)
    private const float TopUnits = 30 + 42;  // the dialog's kicker line over its title (plate 14)
    private const float FootUnits = 24 + 49;  // its foot: the rule and the server's buttons
    private bool _hasFoot;                     // the open window's page had buttons last frame
    private ulong _lastFrame;

    public ShellSection Section => ShellSection.Server;

    public int Badge => 0;

    /// <summary>Tests and the preview: these facts instead of Kiln's network.</summary>
    internal static Func<ServerFacts>? FactsForTests;

    /// <summary>Tests and the preview: the dialog of window <paramref name="key"/> shown, as the button opens it.</summary>
    internal void ShowDialog(string key) => OpenDialog(UiEngine.DrawContext, key);

    // ---- the facts ----

    /// <summary>What Kiln's network says now (the server link, the hosted world's connections, the sync).</summary>
    internal static ServerFacts ReadFacts()
    {
        var st = Network.Status;
        var srv = Network.Server;
        var advert = Network.ServerAdvert;
        var peers = new List<ServerPeerFact>();
        string? name = advert?.ServerName;
        if (st.ServerRole)
        {
            foreach (var p in Network.Peers)
                if (!p.IsLab) peers.Add(new ServerPeerFact(p.Name, p.State, (p.Id & 0x7F) == 0, p.RoundTrip, p.KilnVersion, p.Mods.Count));
            name = Network.ServerName ?? name;
        }
        var f = new ServerFacts
        {
            NetworkOn = st.Available, ServerRole = st.ServerRole, ClientRole = st.ClientRole, Link = srv?.State, ServerName = name,
            ServerKiln = advert?.Kiln ?? srv?.KilnVersion, RoundTrip = srv?.RoundTrip, Warnings = srv?.Warnings ?? [],
            ServerMods = srv?.Mods.Select(m => (m.Id, m.Version)).ToArray() ?? [], Peers = peers,
        };
        return WithSync(f);
    }

    // Kiln.Content (content sync) may be absent: the page goes without its line
    private static ServerFacts WithSync(ServerFacts f)
    {
        try
        {
            return Sync(f);
        }
        catch (Exception e) when (e is FileNotFoundException or FileLoadException or TypeLoadException or MissingMethodException)
        {
            return f;
        }
    }

    [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.NoInlining)]
    private static ServerFacts Sync(ServerFacts f)
    {
        var cs = ContentSync.Status;
        return f with
        {
            Content = cs.State, ContentApplied = cs.Applied, ContentErrors = cs.Errors, ContentDetail = cs.Detail ?? "",
            ConfigsReceived = ConfigSync.LastReceived is { } r ? r.Configs : null, ConfigsUsed = ConfigSync.ServerConfigs,
        };
    }

    private static long _worldAt = long.MinValue;
    private static string? _world;

    /// <summary>The world's name for the shell's header (read at most twice a second), or null.</summary>
    internal static string? WorldNameNow()
    {
        var now = Environment.TickCount64;
        if (_worldAt != long.MinValue && now - _worldAt < 500) return _world;
        _worldAt = now;
        if (FactsForTests?.Invoke() is { } f) return _world = f.ServerName;
        try
        {
            var st = Network.Status;
            _world = st.ServerRole ? Network.ServerName : Network.Server is { State: not NetPeerState.Closed } ? Network.ServerAdvert?.ServerName : null;
            if (string.IsNullOrWhiteSpace(_world)) _world = null;
        }
        catch (Exception)
        {
            _world = null;  // Kiln.Network not started (the main menu of an early start)
        }
        return _world;
    }

    private static string? ModName(string id)
    {
        foreach (var m in ModCatalog.Snapshot(TimeSpan.FromSeconds(2)).Mods)
            if (string.Equals(m.Id, id, StringComparison.OrdinalIgnoreCase)) return m.Name;
        return null;
    }

    // ---- the shell's calls ----

    public void Draw(UiDraw ui, ShellPageContext ctx)
    {
        if (!UiWidgets.Available)
        {
            ShellLegacyPages.For(Section).Draw(ui, ctx);
            return;
        }
        var d = _d.Begin(ui, ctx);
        // a frame without this page (another section, the menu closed) closes the dialog and the server's window
        if (ui.FrameNumber > _lastFrame + 1 && _dialog) CloseDialog(ui);
        _lastFrame = ui.FrameNumber;
        var now = Environment.TickCount64;
        if (_readAt == long.MinValue || now - _readAt > 400)
        {
            _readAt = now;
            try { _view = ServerModel.Build(FactsForTests?.Invoke() ?? ReadFacts(), ModName); }
            catch (Exception e) when (e is FileNotFoundException or FileLoadException or TypeLoadException or MissingMethodException)
            {
                _view = ServerModel.Build(new ServerFacts(), ModName);  // no Kiln.Network here
            }
        }
        var windows = ServerSection.State?.Invoke();
        var split = SystemSplit.Of(ctx.Content, d.S);
        DrawBook(d, split.Book);
        DrawInfo(d, split.Info, windows);
        if (_dialog) DrawDialog(d, windows);
        // a field of the server's window or menus has the keyboard: Escape, Q / E are the field's, not the shell's
        if (ServerSection.Typing?.Invoke(ui.FrameNumber) == true || (_dialog && UiWidgets.Input.TextActive)) ctx.HoldKeys();
    }

    public bool Back(ShellPageContext ctx)
    {
        if (!UiWidgets.Available || !_dialog) return false;
        CloseDialog(_d.Ui);
        return true;
    }

    public void Hints(ShellHintList hints, ShellPageContext ctx)
    {
        if (!UiWidgets.Available) return;
        if (_dialog)
        {
            hints.Add(ShellHintAction.Back, KilnText.T("serverpage.hint.close"));
            return;
        }
        hints.Add(ShellHintAction.Scroll, KilnText.T("shell.hints.scroll"));
    }

    public bool Open(string target, ShellPageContext ctx)
    {
        // "window:<key>": that server window chosen (the player opens it)
        if (!target.StartsWith("window:", StringComparison.Ordinal)) return false;
        _choice = target["window:".Length..];
        return true;
    }

    // ---- the book ----

    private void DrawBook(SystemDraw d, PageRect b)
    {
        var ui = d.Ui;
        var v = _view;
        ui.PlaceNextWidget(b.X, b.Y, b.Right, b.Bottom);
        if (!ui.BeginGamePanel("##kiln.server.book", UiPanelStyle.Book)) return;
        try
        {
            var top = d.Head(b, KilnText.T("serverpage.title"), v.Counter);
            d.At(b.X + d.U(1), top);
            var open = ui.BeginChild("##kiln.server.body", b.Width - d.U(2), Math.Max(d.U(40), b.Bottom - top - d.U(24)), UiChildFlags.NavFlattened,
                UiWindowFlags.NoScrollbar | UiWindowFlags.NoBackground);
            try
            {
                if (open) Body(d, v);
            }
            finally
            {
                ui.EndChild();
            }
        }
        finally
        {
            ui.EndGamePanel();
        }
    }

    private void Body(SystemDraw d, ServerView v)
    {
        var ui = d.Ui;
        var c = ui.Cursor;
        var top = c.WindowY - c.ScrollY;
        float x0 = c.WindowX + d.U(31), x1 = c.WindowX + c.WindowWidth - d.U(31);
        var y = d.Divider(x0, x1, top, KilnText.T("serverpage.connected"));
        y = Hero(d, v, x0, x1, y + d.U(22)) + d.U(25);
        y = Stats(d, v, x0, x1, y) + d.U(38);
        if (v.Warnings.Count > 0)
        {
            y = d.Divider(x0, x1, y, KilnText.T("serverpage.warnings")) + d.U(4);
            foreach (var w in v.Warnings.Take(8))
                y += d.Paragraph(x0, y, x1 - x0, w, GameTextStyle.UiControl, 20, UiToken.Warn, maxLines: 3) + d.U(10);
        }
        if (v.PlayersKnown)
        {
            y = d.Divider(x0, x1, y, KilnText.T("serverpage.players"), KilnText.Plural("serverpage.online", v.Players.Count));
            foreach (var p in v.Players) y = PlayerRow(d, p, x0, x1, y);
        }
        if (v.Mods.Count > 0)
        {
            y = d.Divider(x0, x1, y + d.U(14), KilnText.T("serverpage.mods"), v.Mods.Count.ToString(System.Globalization.CultureInfo.CurrentCulture));
            foreach (var (name, version) in v.Mods) y = d.Pair(x0, x1, y, name, version, UiToken.Sub);
        }
        if (v.Sync.Count > 0)
        {
            y = d.Divider(x0, x1, y + d.U(14), KilnText.T("serverpage.sync_caption"));
            foreach (var (k, val, tone) in v.Sync) y = d.Pair(x0, x1, y, k, val, Ink(tone));
        }
        // the shroudlink server's own menus (its addon's cooperative ABI): their entries and windows in the dialog, as the old
        // Mods page's "shroudlink menus" showed them
        if (ShroudlinkMenu.Available || ShroudlinkMenu.Open)
        {
            y = d.Divider(x0, x1, y + d.U(14), KilnText.T("serverpage.menus.caption"));
            y += d.Paragraph(x0, y + d.U(6), x1 - x0, KilnText.T("serverpage.menus.text"), GameTextStyle.UiBody, 22, UiToken.Sub, maxLines: 3,
                lineGap: 1.36f) + d.U(18);
            d.At(x0, y);
            if (ui.ActionButton(KilnText.T("serverpage.menus.open") + "##kiln.server.menus", UiButtonKind.Secondary)) OpenMenus();
            y += d.U(49);
        }
        d.At(x0, y + d.U(24));
        ui.Selectable("##kiln.server.end", false, 1, 1, UiSelectableFlags.Disabled);
        var after = ui.Cursor;
        d.ScrollRail(c.WindowX + c.WindowWidth - d.U(12), c.WindowY + d.U(6), c.WindowY + c.WindowHeight - d.U(6), after.ScrollY, after.ScrollMaxY);
    }

    private static UiToken Ink(UiTone t) => t switch
    {
        UiTone.Ok => UiToken.Ok, UiTone.Info => UiToken.Info, UiTone.Warn => UiToken.Warn, UiTone.Bad => UiToken.Bad, _ => UiToken.Sub,
    };

    // style.css .serverhero: a 154x116 picture, the caption, the name, the line under it, the state badge on the right
    private static float Hero(SystemDraw d, ServerView v, float x0, float x1, float y)
    {
        float pw = d.U(154), ph = d.U(116);
        // the game's own picture of a base (its main menu's tile), else the server's icon
        if (!d.Icon("menu.menuTiles.bases.texture", x0 + (pw - ph) / 2, y, ph, Color.White))
        {
            var icon = d.U(84);
            d.IconOr(v.Kind == ServerKind.Hosting ? "icons.genericIcons.privateGame" : "icons.genericIcons.dedicatedServer",
                x0 + (pw - icon) / 2, y + (ph - icon) / 2, icon, d.C(UiToken.Trim, 0.9f));
        }
        var tx = x0 + pw + d.U(13);
        var badgeLeft = d.Badge(x1, y + ph / 2, v.State, v.StateTone);
        var room = badgeLeft - d.U(16) - tx;
        var (_, ch) = d.Measure("A", GameTextStyle.UiCaption, 16);
        var (_, th) = d.Measure("Ag", GameTextStyle.UiWindowTitle, 43);
        var (_, sh) = d.Measure("Ag", GameTextStyle.UiBody, 24);
        var block = ch + d.U(5) + th + (v.Sub is null ? 0 : d.U(5) + sh);
        var ty = y + (ph - block) / 2;
        d.Text(tx, ty, v.Caption.ToUpper(System.Globalization.CultureInfo.CurrentCulture), GameTextStyle.UiCaption, 16, UiToken.CaptionGold);
        ty += ch + d.U(5);
        d.Text(tx, ty, d.Fit(v.Title, GameTextStyle.UiWindowTitle, 43, room), GameTextStyle.UiWindowTitle, 43);
        ty += th + d.U(5);
        if (v.Sub is not null) d.Text(tx, ty, d.Fit(v.Sub, GameTextStyle.UiBody, 24, room), GameTextStyle.UiBody, 24, UiToken.Sub);
        return y + ph;
    }

    // style.css .stats: three columns on the sunken strip, each a caption over a value
    private static float Stats(SystemDraw d, ServerView v, float x0, float x1, float y)
    {
        var h = d.U(104);
        d.Rect(x0, y, x1, y + h, d.C(UiToken.PanelDark));
        d.Rule(x0, x1, y, UiToken.Rule, 0.9f);
        d.Rule(x0, x1, y + h - d.U(1), UiToken.Rule, 0.9f);
        var n = Math.Max(1, v.Stats.Count);
        var w = (x1 - x0) / n;
        for (var i = 0; i < v.Stats.Count; i++)
        {
            var (cap, value) = v.Stats[i];
            var cx = x0 + i * w + d.U(12);
            d.Text(cx, y + d.U(28), cap.ToUpper(System.Globalization.CultureInfo.CurrentCulture), GameTextStyle.UiCaption, 14, UiToken.Ink);
            d.Text(cx, y + d.U(55), d.Fit(value, GameTextStyle.UiListName, 26, w - d.U(24)), GameTextStyle.UiListName, 26);
        }
        return y + h;
    }

    // style.css .player: 72 units, the shield, the name, the role, the round trip on the right
    private static float PlayerRow(SystemDraw d, ServerPlayerRow p, float x0, float x1, float y)
    {
        var h = d.U(72);
        var cy = y + h / 2;
        d.IconOr("icons.genericIcons.protectionShield", x0, cy - d.U(12.5f), d.U(25), d.C(UiToken.Trim, 0.85f));
        var (lw, lh) = d.Measure(p.Latency, GameTextStyle.UiControl, 20);
        d.Text(x1, cy - lh / 2, p.Latency, GameTextStyle.UiControl, 20, UiToken.Sub, TextAlign.Right);
        var nx = x0 + d.U(40);
        var (_, nh) = d.Measure("Ag", GameTextStyle.UiListName, 24);
        var name = d.Fit(p.Name, GameTextStyle.UiListName, 24, (x1 - lw - nx) * 0.55f);
        var (nw, _) = d.Measure(name, GameTextStyle.UiListName, 24);
        d.Text(nx, cy - nh / 2, name, GameTextStyle.UiListName, 24);
        var rx = nx + Math.Max(d.U(100), nw) + d.U(15);
        d.Text(rx, cy - lh / 2, d.Fit(p.Role, GameTextStyle.UiControl, 20, x1 - lw - rx - d.U(16)), GameTextStyle.UiControl, 20, UiToken.Sub);
        d.Rule(x0, x1, y + h - d.U(1), UiToken.Rule, 0.6f);
        return y + h;
    }

    // ---- the inspector: the server windows ----

    private void DrawInfo(SystemDraw d, PageRect r, ServerWindowsState? state)
    {
        var ui = d.Ui;
        ui.PlaceNextWidget(r.X, r.Y, r.Right, r.Bottom);
        if (!ui.BeginGamePanel("##kiln.server.info", UiPanelStyle.Framed)) return;
        try
        {
            InfoBody(d, r, state);
        }
        finally
        {
            ui.EndGamePanel();
        }
    }

    private void InfoBody(SystemDraw d, PageRect r, ServerWindowsState? state)
    {
        var ui = d.Ui;
        float x0 = r.X + d.U(35), x1 = r.Right - d.U(35);
        var windows = state?.Windows ?? [];
        if (_choice is null || windows.All(w => w.Key != _choice)) _choice = windows.Count > 0 ? windows[0].Key : null;
        var chosen = windows.FirstOrDefault(w => w.Key == _choice);
        var server = _view.Kind == ServerKind.None ? null : _view.Title;
        string heading, text;
        if (state is null)
        {
            heading = KilnText.T("serverpage.windows.title");
            text = KilnText.T("server_windows.none_server");
        }
        else if (chosen.Key is not null)
        {
            heading = chosen.Title;
            text = KilnText.T("serverpage.windows.offers", ("server", server ?? KilnText.T("serverpage.unnamed")));
        }
        else
        {
            heading = KilnText.T("serverpage.windows.title");
            text = KilnText.T(state.Value.Blocked ?? "server_windows.none_offered");
        }
        var y = d.InfoTop(r, "icons.genericIcons.dedicatedServer", KilnText.T("serverpage.windows.caption"), heading);
        y += d.Paragraph(x0, y, x1 - x0, text, GameTextStyle.UiBody, 24, UiToken.Sub, maxLines: 4, lineGap: 1.36f) + d.U(12);
        if (state is { } s)
        {
            y = d.Divider(x0, x1, y, KilnText.T("serverpage.windows.permissions"));
            var all = s.AllOn;
            y = Switch(d, x0, x1, y, "##kiln.server.all", KilnText.T("server_windows.switch_all"), KilnText.T("serverpage.windows.all_worlds"),
                ref all, out var allChanged);
            if (allChanged) ServerSection.SetAll?.Invoke(all);
            if (s.HereKnown)
            {
                var here = s.HereOn;
                y = Switch(d, x0, x1, y, "##kiln.server.here", KilnText.T("server_windows.switch_here"), server ?? KilnText.T("serverpage.unnamed"),
                    ref here, out var hereChanged, disabled: !s.AllOn);
                if (hereChanged) ServerSection.SetHere?.Invoke(here);
            }
            // more than one window: the player picks which one the button opens
            if (windows.Count > 1)
            {
                y = d.Divider(x0, x1, y + d.U(6), KilnText.T("serverpage.windows.offered"));
                var bottom = r.Bottom - d.U(30) - d.U(49 + 15);
                foreach (var w in windows)
                {
                    if (y + d.U(52) > bottom) break;
                    y = WindowRow(d, x0, x1, y, w.Key, w.Title);
                }
            }
        }
        // the main action: open the chosen window in the dialog
        var can = state is { Blocked: null } && chosen.Key is not null;
        d.At(x0, r.Bottom - d.U(30) - d.U(49));
        var label = (chosen.Key is not null ? KilnText.T("serverpage.windows.open_named", ("window", chosen.Title)) : KilnText.T("serverpage.windows.open")) +
                    "##kiln.server.open";
        if (ui.ActionButton(label, UiButtonKind.Primary, new UiWidgetOptions { Disabled = !can }) && can && chosen.Key is { } key)
            OpenDialog(ui, key);
    }

    // style.css .settingrow: the name and its second line on the left, the switch on the right
    private static float Switch(SystemDraw d, float x0, float x1, float y, string id, string name, string sub, ref bool value, out bool changed,
        bool disabled = false)
    {
        var h = d.U(78);
        var cy = y + h / 2;
        var (_, nh) = d.Measure("Ag", GameTextStyle.UiBody, 24);
        var (_, sh) = d.Measure("Ag", GameTextStyle.UiSecondary, 18);
        var room = x1 - x0 - d.U(96);
        var ty = cy - (nh + d.U(4) + sh) / 2;
        d.Text(x0, ty, d.Fit(name, GameTextStyle.UiBody, 24, room), GameTextStyle.UiBody, 24, disabled ? UiToken.Muted : UiToken.Ink);
        d.Text(x0, ty + nh + d.U(4), d.Fit(sub, GameTextStyle.UiSecondary, 18, room), GameTextStyle.UiSecondary, 18, UiToken.Sub);
        d.Ui.PlaceNextWidget(x1 - d.U(92), cy - d.U(20), x1 - d.U(8), cy + d.U(20));
        changed = d.Ui.Toggle(id, ref value, new UiWidgetOptions { Disabled = disabled });
        d.Rule(x0, x1, y + h - d.U(1), UiToken.Rule, 0.5f);
        return y + h;
    }

    private float WindowRow(SystemDraw d, float x0, float x1, float y, string key, string title)
    {
        var h = d.U(52);
        var (clicked, item) = d.Hit("##kiln.server.w." + key, x0, y, x1, y + h);
        var chosen = key == _choice;
        if (chosen) d.Rect(x0, y, x1, y + h, d.C(UiToken.Selected));
        else if (item.Hovered) d.Rect(x0, y, x1, y + h, d.C(UiToken.Hover));
        if (chosen) d.Rect(x0, y, x0 + d.U(3), y + h, d.C(UiToken.SelectedBar));
        if (item.Focused)
        {
            d.Focus(x0, y, x1, y + h);
            if (_choice != key)
            {
                _choice = key;
                UiGameLook.PlaySound(UiSound.Focus);
            }
        }
        var (_, th) = d.Measure("Ag", GameTextStyle.UiControl, 22);
        d.Text(x0 + d.U(14), y + (h - th) / 2, d.Fit(title, GameTextStyle.UiControl, 22, x1 - x0 - d.U(28)), GameTextStyle.UiControl, 22,
            chosen ? UiToken.Ink : UiToken.Sub);
        if (clicked)
        {
            if (_choice == key) OpenDialog(d.Ui, key);
            _choice = key;
        }
        return y + h;
    }

    private static UiImage? _mark;
    private static bool _markTried;

    // Kiln's launcher mark (Kiln's own art, the shell's header uses it too) at (x, y); false when it cannot load.
    private static bool KilnMark(UiDraw ui, float x, float y, float size)
    {
        if (!_markTried)
        {
            _markTried = true;
            try
            {
                using var st = typeof(PageServer).Assembly.GetManifestResourceStream("Kiln.shell.kiln-mark.png");
                if (st is not null)
                {
                    using var ms = new MemoryStream();
                    st.CopyTo(ms);
                    _mark = Ui.LoadImage(ms.ToArray());
                }
            }
            catch (Exception e) { UiEngine.Log(LogLevel.Debug, "the server dialog's Kiln mark did not load: " + e.Message); }
        }
        return _mark is { } m && ui.NineSliceImage(m, x, y, x + size, y + size, new UiNineSliceOptions { Stretch = true });
    }

    // ---- the dialog (plate 14): the server's window over the shell ----

    private void OpenMenus()
    {
        if (_dialog) CloseDialog(_d.Ui);
        ShroudlinkMenu.Open = true;
        _menus = true;
        _dialog = true;
        _dialogAppearing = true;
        UiGameLook.PlaySound(UiSound.Open);
    }

    private void OpenDialog(UiDraw ui, string key)
    {
        _menus = false;
        _hasFoot = false;
        _dialogRows = 0;
        ServerSection.Pick?.Invoke(ui, key);
        _dialog = true;
        _dialogAppearing = true;
        UiGameLook.PlaySound(UiSound.Open);
    }

    private void CloseDialog(UiDraw ui)
    {
        if (!_dialog) return;
        _dialog = false;
        if (_menus) ShroudlinkMenu.Open = false;
        else ServerSection.Pick?.Invoke(ui, null);
        _menus = false;
        UiGameLook.PlaySound(UiSound.Close);
    }

    private void DrawDialog(SystemDraw d, ServerWindowsState? state)
    {
        var ui = d.Ui;
        if (!_menus && (ServerSection.DrawPicked is null || state is null))
        {
            CloseDialog(ui);
            return;
        }
        float w = ui.Width, h = ui.Height;
        ui.NextWindowPos(0, 0, 1);
        ui.NextWindowSize(w, h, 1);
        if (_dialogAppearing) ui.FocusNextWindow();
        var appearing = _dialogAppearing;
        _dialogAppearing = false;
        bool began;
        using (ui.PushVar(UiStyleVar.WindowPadding, 0, 0))
        using (ui.PushVar(UiStyleVar.WindowBorderSize, 0))
            began = ui.BeginWindowNoClose("###kiln.shell.serverwindow", ModManagerChrome.PageFlags(true));
        var keep = true;
        try
        {
            if (began) keep = DialogBody(d, state ?? default, w, h, appearing);
        }
        finally
        {
            ui.EndWindow();
        }
        if (!keep) CloseDialog(ui);
    }

    private bool DialogBody(SystemDraw d, ServerWindowsState state, float w, float h, bool appearing)
    {
        var ui = d.Ui;
        d.Rect(0, 0, w, h, d.C(UiToken.Scrim));
        d.Rect(0, 0, w, h, d.C(UiToken.Scrim, 0.6f));
        // plate 14: 627 units wide, as tall as the window's rows (last frame's), at most the screen less 160 units
        var rows = _dialogRows > 0 ? _dialogRows : d.U(160);
        var foot = _hasFoot ? d.U(FootUnits) : 0;
        float pw = Math.Min(w - d.U(80), d.U(640)), ph = Math.Clamp(d.U(TopUnits + 30) + _titleH + rows + foot, d.U(240), h - d.U(160));
        float x0 = (w - pw) / 2, y0 = (h - ph) / 2, x1 = x0 + pw, y1 = y0 + ph;
        ui.PlaceNextWidget(x0, y0, x1, y1);
        if (!ui.BeginGamePanel("##kiln.server.dialog", UiPanelStyle.Framed)) return true;
        var keep = true;
        try
        {
            float ix0 = x0 + d.U(36), ix1 = x1 - d.U(36);
            var y = y0 + d.U(30);
            var title = _menus ? KilnText.T("serverpage.menus.caption") : (state.Windows ?? []).FirstOrDefault(x => x.Key == state.Picked).Title ?? "";
            var server = _view.Kind == ServerKind.None ? "" : _view.Title;
            var kicker = string.IsNullOrEmpty(server) ? KilnText.T("serverpage.dialog.kicker_plain")
                : KilnText.T("serverpage.dialog.kicker", ("server", server));
            if (!KilnMark(ui, ix0, y - d.U(4), d.U(26))) d.Diamond(ix0 + d.U(6), y + d.U(10), d.U(9), d.C(UiToken.Ember));
            d.Text(ix0 + d.U(37), y + d.U(2), d.Fit(kicker.ToUpper(System.Globalization.CultureInfo.CurrentCulture), GameTextStyle.UiCaption, 15,
                ix1 - ix0 - d.U(80)), GameTextStyle.UiCaption, 15, UiToken.CaptionGold);
            // the close button (style.css .close: a 34-unit square with its ×)
            var (closed, ci) = d.Hit("##kiln.server.dialog.close", ix1 - d.U(34), y - d.U(6), ix1, y + d.U(28));
            d.Rect(ix1 - d.U(34), y - d.U(6), ix1, y + d.U(28), d.C(ci.Hovered ? UiToken.HoverControl : UiToken.Field));
            d.Rect(ix1 - d.U(34), y - d.U(6), ix1, y + d.U(28), d.C(UiToken.FieldEdge), d.U(1));
            if (ci.Focused) d.Focus(ix1 - d.U(34), y - d.U(6), ix1, y + d.U(28));
            var (_, xh) = d.Measure("×", GameTextStyle.UiControl, 24);
            d.Text(ix1 - d.U(17), y + d.U(11) - xh / 2, "×", GameTextStyle.UiControl, 24, UiToken.Ink, TextAlign.Center);
            if (closed) keep = false;
            y += d.U(TopUnits - 30);  // the title under the kicker line: the dialog's top is TopUnits
            var titleH = d.Paragraph(ix0, y, ix1 - ix0, title, GameTextStyle.UiWindowTitle, 36, maxLines: 2, lineGap: 1.1f) + d.U(14);
            _titleH = titleH;
            y += titleH;
            // Kiln.Blocks' rows (the notice, fields, the server's buttons, links) in the game's look; the X, Esc and B close
            d.At(ix0, y);
            var open = ui.BeginChild("##kiln.server.dialog.rows", ix1 - ix0, Math.Max(d.U(60), y1 - d.U(30) - foot - y), UiChildFlags.NavFlattened,
                UiWindowFlags.NoBackground);
            try
            {
                if (open)
                {
                    if (appearing) ui.DefaultFocus();
                    var top = ui.Cursor.Y;
                    using (ui.TokenLook())
                    {
                        if (_menus)
                        {
                            ShroudlinkMenu.Draw(ui);
                            if (!ShroudlinkMenu.Open) keep = false;
                        }
                        else if (ServerSection.DrawPicked?.Invoke(ui) != true) keep = false;
                    }
                    _dialogRows = Math.Max(d.U(40), ui.Cursor.Y - top);
                }
            }
            finally
            {
                ui.EndChild();
            }
            // the foot (plate 14): a rule and the server's own buttons, right-aligned, the main one in gold
            if (!_menus && keep && ServerSection.DrawPickedFoot is { } drawFoot)
            {
                var fy = y1 - d.U(30) - foot;
                if (_hasFoot) d.Rule(ix0, ix1, fy + d.U(8), UiToken.Rule, 0.8f);
                _hasFoot = drawFoot(ui, ix1, y1 - d.U(30) - d.U(49) / 2, appearing);
            }
            else _hasFoot = false;
        }
        finally
        {
            ui.EndGamePanel();
        }
        return keep;
    }
}
