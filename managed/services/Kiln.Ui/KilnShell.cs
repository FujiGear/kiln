// SPDX-License-Identifier: MIT
// The Kiln shell: the full-screen Kiln menu of the redesign (0.2.0-dev.32.2; DESIGN.md "Reading the screen", "Canvas and
// backdrop", "Motion and sound", "Controller and feedback"; plates 01, 07, 08, 12; the mock's style.css is the pixel
// reference). One model for every way in: the Insert key and the pause menu's MODS entry (kiln.ui's own menu, the stand-alone
// overlay), the main menu's MODS entry (the game page, GamePage.cs), Ui.MenuOpen and KilnShell.Request from code.
//
// What it draws, in UI units at UiGameLook.Scale (the game's pixels per unit times the player's Kiln size):
//  - the header (112, full width): Kiln's mark and KILN, a gold thread with diamonds, the connection on the right;
//  - the section rail (254 wide, 30 before the work area): Game menu / Mods, Settings, Keys, Server, Conflicts; Developer /
//    Tools; the active profile at its foot;
//  - the page's work area (IKilnPage; today's page for a section no page lane has replaced yet, ShellLegacyPages.cs);
//  - the hint bar (84, full width): Kiln's ember mark and line, the hints of the device used last, right to left.
// The bounded work area: 72-unit outer insets, centred at most 1992 units wide (ultrawide: the world shows at the sides).
// Open 220 ms rising 6 units, close 150 ms easing in, the page settling 6 units sideways on a section change, all from the
// tokens (immediate with reduced motion); the game's sounds for open, close, section change, back, hover and focus.
// Back (B / Esc / the Back hint) unwinds: the modal, the page's own layer, the page's route, the focus to the rail, then
// closes. The shell claims Back from kiln.ui every frame it is open (UiNative.ClaimBack, a 500 ms lease); on an older
// kiln-ui.dll without the claim kiln.ui closes the menu on Escape and the shell opens it again when the press only unwound.
// The world behind: kiln.screen's backdrop (lane backdrop, requested by UiEngine while the shell shows); where it does not draw
// (the player's "Off", no kiln.screen) the shell dims the world itself (FlatDim).
// Render thread, apart from Request and Key (any thread / the window thread).
using System.Diagnostics;

#pragma warning disable KILNX033 // the redesign's own use of its experimental surface (tokens, art, styled text, sounds)

namespace Kiln;

/// <summary>The shell's rectangles in screen pixels for a display and a scale (DESIGN.md "Canvas and backdrop").</summary>
/// <param name="Scale">Pixels per UI unit.</param>
/// <param name="Inset">The outer inset in pixels: 72 units, or more on a display wider than the bounded work area.</param>
/// <param name="Header">The header bar, full width.</param>
/// <param name="Footer">The hint bar, full width.</param>
/// <param name="Rail">The section rail.</param>
/// <param name="Content">The page's work area, right of the rail.</param>
internal readonly record struct ShellLayout(float Scale, float Inset, PageRect Header, PageRect Footer, PageRect Rail, PageRect Content)
{
    /// <summary>The work area's gap under the header and over the hint bar, in units (style.css .workspace margins).</summary>
    internal const float TopGap = 42, BottomGap = 38;

    /// <summary>The smallest canvas the shell lays out on, in units: a larger player size gives way to it.</summary>
    internal const float MinCanvasWidth = 1280, MinCanvasHeight = 720;

    /// <summary>The scale to use on a display: <paramref name="scale"/>, made smaller when the canvas would be narrower or
    /// shorter than the shell's minimum (a large Kiln size on a small display).</summary>
    public static float Fit(float width, float height, float scale)
    {
        var s = scale > 0 ? scale : Math.Min(width / 1920f, height / 1080f);
        if (width > 0) s = Math.Min(s, width / MinCanvasWidth);
        if (height > 0) s = Math.Min(s, height / MinCanvasHeight);
        return s > 0 ? s : 1;
    }

    /// <summary>The layout of a <paramref name="width"/> x <paramref name="height"/> pixel display at <paramref name="scale"/>
    /// pixels per unit, with the tokens' sizes.</summary>
    public static ShellLayout Compute(float width, float height, float scale, UiTokens t)
    {
        var s = Fit(width, height, scale);
        float w = width / s, h = height / s;  // the canvas in units
        var inset = Math.Max(t.Metric(UiMetric.OuterInset), (w - t.Metric(UiMetric.WorkMaxWidth)) / 2);
        float headerH = t.Metric(UiMetric.HeaderHeight), footerH = t.Metric(UiMetric.FooterHeight);
        float railW = t.Metric(UiMetric.SidebarWidth), gap = t.Metric(UiMetric.RailGap);
        var y0 = headerH + TopGap;
        var y1 = Math.Max(y0, h - footerH - BottomGap);
        var cx = inset + railW + gap;
        var cw = Math.Max(0, w - inset - cx);
        return new ShellLayout(s, inset * s, new PageRect(0, 0, width, headerH * s), new PageRect(0, height - footerH * s, width, footerH * s),
            new PageRect(inset * s, y0 * s, railW * s, (y1 - y0) * s), new PageRect(cx * s, y0 * s, cw * s, (y1 - y0) * s));
    }

    /// <summary>The rail's parts top to bottom, in units (KilnShell.Rail; style.css .nav): the caption block over the rows, a
    /// row, the Developer caption's block before Tools, the active profile's block at the foot.</summary>
    internal const float RailTop = 80, RailRow = 66, RailDeveloper = 84, RailProfile = 90;

    /// <summary>How the rail's <paramref name="rows"/> fit a rail <paramref name="height"/> units tall: the factor on their
    /// heights (1; less on a canvas shorter than about 926 units, a large Kiln size, so the last row never runs into the
    /// hint bar) and whether the active profile has room at its foot (else it is left out, never drawn over the rows).</summary>
    public static (float Rows, bool Profile) RailFit(float height, int rows, bool developer)
    {
        var need = RailTop + Math.Max(0, rows) * RailRow + (developer ? RailDeveloper : 0);
        if (!(height > 0)) return (0, false);
        return (Math.Min(1, height / need), height >= need + RailProfile);
    }
}

/// <summary>Who gets this frame's keys in the shell, without drawing (KilnShell's Body and Input; tests use it).</summary>
internal static class ShellKeys
{
    /// <summary>The letters a page may read this frame (<see cref="ShellPageContext.Letter"/>): none while the shell's modal
    /// is up (a confirmation traps the input: S behind it must not open a mod's settings).</summary>
    public static int ForPage(int letters, bool modal) => modal ? 0 : letters;

    /// <summary>The sections to step this frame: Q / E queued by the window thread, LB / RB, the Sections hint. None while the
    /// modal is up or the page holds the keys this frame (a text field, a capture, the pad's letter board).</summary>
    public static int Steps(int queued, bool lb, bool rb, bool hintClicked, bool modal, bool pageHolds) =>
        modal || pageHolds ? 0 : queued + (rb ? 1 : 0) - (lb ? 1 : 0) + (hintClicked ? 1 : 0);

    /// <summary>Back this frame: the Back hint was clicked, or Escape / B went down while the shell holds kiln.ui's Back claim
    /// (<paramref name="claimed"/>; without it kiln.ui has them) and nothing else had that press: not a page that held the
    /// keys last frame (<paramref name="pageHeld"/>: the text field Escape left, the capture Escape or B cancelled on the window
    /// thread; kiln.ui puts every Escape into ImGui's keys) or holds them now (<paramref name="pageHolds"/>), and not the game's
    /// error popup over its main-menu page last frame (<paramref name="gameDialogWas"/>: the press closed it).</summary>
    public static bool Back(bool hintClicked, bool claimed, bool pageHeld, bool pageHolds, bool gameDialogWas, bool escape, bool padB) =>
        hintClicked || (claimed && !pageHeld && !pageHolds && !gameDialogWas && (escape || padB));

    /// <summary>The frame's Back and section steps (KilnShell.Input, after the page and the confirmation drew): the page holds
    /// the keys (<see cref="ShellPageContext.HoldKeys"/>), or a game-look widget of the page or the confirmation had this
    /// press (<see cref="UiWidgets.HeldBack"/>: a drop-down open, a field or a slider's number being typed in, which Esc / B
    /// closed or cancelled), so one press has one effect and the next press is the shell's.</summary>
    public static (bool Back, int Steps) Press(ulong frame, bool pageHolds, bool pageHeld, bool modal, bool claimed, bool gameDialogWas,
        bool escape, bool padB, bool backClicked, int queued, bool lb, bool rb, bool stepClicked)
    {
        var holds = pageHolds || UiWidgets.HeldBack(frame);
        return (Back(backClicked, claimed, pageHeld, holds, gameDialogWas, escape, padB), Steps(queued, lb, rb, stepClicked, modal, holds));
    }
}

/// <summary>The full-screen Kiln menu: header, section rail, hint bar, motion, sounds, backdrop, navigation.</summary>
internal static partial class KilnShell
{
    // ---- the pages (lanes C2-C5 implement these in their own files) ----
    static partial void ModsPage(ref IKilnPage? page);
    static partial void SettingsPage(ref IKilnPage? page);
    static partial void KeysPage(ref IKilnPage? page);
    static partial void ServerPage(ref IKilnPage? page);
    static partial void ConflictsPage(ref IKilnPage? page);
    static partial void ToolsPage(ref IKilnPage? page);
    // lane C5: the confirmation drawn inside the shell (PLAN.md 5.2)
    static partial void ShellModal(ref IShellModal? modal);

    // ---- integration seams (nothing implements them on this branch) ----
    // Lane backdrop's UiBackdrop.FlatDim: true when kiln.screen draws no backdrop this frame and the shell dims the world itself.
    static partial void BackdropFlat(ref bool flat);
    // The world's name for the header (the Server page's lane may know it), or null.
    static partial void WorldName(ref string? name);
    // Ui.Confirm's game dialog (lane C5, UiConfirm.cs; PLAN.md 5.2: the shell does not open over it): hold = true while a
    // question shows or waits there; the shell stays closed, the input goes back to the game, and kiln.ui's menu opens again
    // right after the answer (the open is not dropped).
    static partial void GameDialogHolds(MenuHost host, ref bool hold);

    /// <summary>The game's confirmation dialog keeps the shell from opening this frame (<see cref="GameDialogHolds"/>).</summary>
    internal static bool HeldByGameDialog(MenuHost host)
    {
        var hold = false;
        GameDialogHolds(host, ref hold);
        return hold;
    }

    /// <summary>The navigation model (sections, routes, focus memory, back order).</summary>
    internal static readonly ShellNav Nav = new();

    private static readonly ShellMotion Motion = new();
    private static readonly ShellDeviceTracker Devices = new();
    private static readonly ShellPageContext Ctx = new(Nav);
    private static readonly ShellHintList PageHints = new();
    private static readonly Stopwatch Clock = Stopwatch.StartNew();

    private static IKilnPage?[]? _pages;
    private static readonly bool[] Faulted = new bool[ShellNav.Count];
    private static IShellModal? _modal;
    private static bool _modalAsked;

    private sealed record Want(ShellSection Section, string? Target);
    private static Want? _request;          // any thread -> render thread
    private static int _steps;              // Q / E from the window thread
    private static int _letters;            // A-Z pressed (bit per letter) for the pages, from the window thread
    private static volatile bool _holdKeys; // the page held the keys last frame (a text field, a capture)
    private static volatile bool _open;     // the model is open (the window thread's view)

    private static bool _padBack, _heldKeysBefore;  // this frame's B press; the page held the keys last frame (a text field)
    private static bool _started, _claimed, _closeAsked, _appearing, _navVisible, _disabled, _visibleWas;
    // the shell asked the game to leave its main-menu page; frames since (the page shows until the game's next UI frame)
    private static bool _leaving;
    private static int _leavingFrames;
    private const int LeaveFrames = 60;
    // the game's error popup over its main-menu page this frame; it was there last frame (this frame's Escape / B closed it)
    private static bool _gameDialog, _backMuted;
    private static bool _modalSaid;  // a throwing confirmation was logged
    private static MenuHost _lastHost = MenuHost.Standalone;
    private static string _glyphs = "xbox";
    private static uint _padHeld;
    private static (float X, float Y)? _pointerWas;
    private static int _railHover = -1, _railFocus = -1;
    private static UiTokens _t = UiGameLook.Tokens;
    private static float _alpha = 1;

    /// <summary>The shell draws now (opening, open or closing).</summary>
    internal static bool Visible => Motion.Visible;

    /// <summary>Frames the shell needs drawn (kiln.ui's demand): 1 while visible, so the closing motion and a re-open after a
    /// native close still get frames; 0 once it turned itself off.</summary>
    internal static uint Demand => !_disabled && (Motion.Visible || _open) ? 1u : 0u;

    /// <summary>The shell can draw here: kiln.ui with the layout calls and kiln.ui.theme (else UiEngine keeps the old hosts:
    /// an older kiln.ui, or the shell turned itself off after a fault).</summary>
    internal static bool Usable(UiDraw ui) => !_disabled && ui.HasLayout && UiGameLook.Available;

    /// <summary>The shell is open on a section other than <paramref name="s"/> (any thread: ShroudForge's F9 shows ShroudForge
    /// then instead of closing).</summary>
    internal static bool OpenElsewhere(ShellSection s) => _open && Nav.Section != s;

    /// <summary>This frame's tokens (today's pages inside the shell read them; one read a frame).</summary>
    internal static UiTokens TokensNow => _t;

    /// <summary>Opens the Kiln menu on <paramref name="section"/>, with <paramref name="target"/> for its page
    /// (<see cref="IKilnPage.Open"/>). Any thread.</summary>
    internal static void Request(ShellSection section, string? target = null)
    {
        Volatile.Write(ref _request, new Want(section, target));
        if (!Ui.MenuOpen) Ui.MenuOpen = true;
    }

    /// <summary>The page lanes' pages, made once; null for a section none implements yet. Any thread (ShroudForge's key asks
    /// PageMods.Shows from its own): the first caller makes them under a lock, every later read is the published array.</summary>
    internal static IKilnPage? Provided(ShellSection s) => (Volatile.Read(ref _pages) ?? MakePages())[(int)s];

    private static readonly Lock PagesLock = new();

    private static IKilnPage?[] MakePages()
    {
        lock (PagesLock)
        {
            if (_pages is { } made) return made;
            IKilnPage? mods = null, settings = null, keys = null, server = null, conflicts = null, tools = null;
            ModsPage(ref mods);
            SettingsPage(ref settings);
            KeysPage(ref keys);
            ServerPage(ref server);
            ConflictsPage(ref conflicts);
            ToolsPage(ref tools);
            IKilnPage?[] pages = [mods, settings, keys, server, conflicts, tools];
            Volatile.Write(ref _pages, pages);
            return pages;
        }
    }

    /// <summary>The page that draws a section: the page lane's, or today's (until it lands or after it faulted).</summary>
    internal static IKilnPage PageFor(ShellSection s) =>
        !Faulted[(int)s] && Provided(s) is { } p ? p : ShellLegacyPages.For(s);

    /// <summary>The shell's modal layer (lane C5), or null.</summary>
    internal static IShellModal? Modal
    {
        get
        {
            if (!_modalAsked)
            {
                ShellModal(ref _modal);
                _modalAsked = true;
            }
            return _modal;
        }
    }

    // ---- the window thread ----

    /// <summary>Kiln.Ui's key hook (UiEngine.Key, outside text fields): Q / E step the sections, letters are noted for the
    /// pages. True: the press is the shell's. (Escape and the pad's B are read from ImGui each frame: Input.)</summary>
    internal static bool Key(uint vk, KeyMods mods, bool down, bool repeat, bool pad)
    {
        if (!_open || !down || pad || repeat || mods != KeyMods.None || _holdKeys) return false;
        if (vk is < 0x41 or > 0x5A) return false;
        Interlocked.Or(ref _letters, 1 << (int)(vk - 0x41));
        if (vk == 0x51) { Interlocked.Decrement(ref _steps); return true; }  // Q
        if (vk == 0x45) { Interlocked.Increment(ref _steps); return true; }  // E
        return false;
    }

    /// <summary>Tests: the window thread's view of an open shell and of the page holding the keys; with
    /// <paramref name="section"/>, the model open there.</summary>
    internal static void SetForTests(bool open, bool holdKeys = false, ShellSection? section = null)
    {
        _open = open;
        _holdKeys = holdKeys;
        if (section is { } s) Nav.Open(s);
        else if (!open) Nav.Close();
        Interlocked.Exchange(ref _steps, 0);
        Interlocked.Exchange(ref _letters, 0);
    }

    /// <summary>Tests: the shell closed, on and back on Mods.</summary>
    internal static void ResetForTests()
    {
        _disabled = _leaving = _gameDialog = _backMuted = false;
        _shown = null;
        SetForTests(open: true, section: ShellSection.Mods);
        SetForTests(open: false);
        Motion.Stop();
    }

    /// <summary>Tests: what the window thread queued (section steps, letters) since the last call.</summary>
    internal static (int Steps, int Letters) TakeQueuedForTests() =>
        (Interlocked.Exchange(ref _steps, 0), Interlocked.Exchange(ref _letters, 0));

    // ---- the render thread ----

    /// <summary>The Kiln menu this frame: <paramref name="host"/> is MenuHosts.Choose's answer (None: closed).</summary>
    internal static void Frame(UiDraw ui, MenuHost host, in MenuPageView page)
    {
        try
        {
            FrameCore(ui, host, page);
        }
        catch (Exception e)
        {
            TurnOff(e);
        }
    }

    /// <summary>The shell failed: off for this session, so the old hosts draw the menu from the next frame (UiEngine asks
    /// <see cref="Usable"/>), with the menu still open as it was. Nothing of the shell's stays: no frames asked (Demand), no
    /// keys taken (Key), the model closed (the confirmation goes back to its own host); its Back claim lapses by itself
    /// (500 ms). Logged once: the shell is never asked again.</summary>
    internal static void TurnOff(Exception e)
    {
        _disabled = true;
        Showing(null);
        _open = false;
        _holdKeys = false;
        _leaving = false;
        Nav.Close();
        Motion.Stop();
        Interlocked.Exchange(ref _steps, 0);
        Interlocked.Exchange(ref _letters, 0);
        UiEngine.Log(LogLevel.Error, "the Kiln menu's shell failed and is off for this session (the previous menu takes over): " + e);
        UiEngine.Recount();
    }

    private static void FrameCore(UiDraw ui, MenuHost host, in MenuPageView page)
    {
        var now = Clock.Elapsed.TotalMilliseconds;
        _t = UiGameLook.Tokens;
        if (!_started)
        {
            _started = true;
            UiGameLook.Preload();  // the game's art and sounds read now (the main menu), not at the first open
        }
        var input = UiWidgets.Input;
        if (host != MenuHost.GamePage) GamePageHost.NotShown();
        // after the shell asked the game to leave its main-menu page, the page shows until the game's next UI frame: that is
        // no reason to open the shell again (a give-up after LeaveFrames, should the game not leave)
        if (_leaving && (host != MenuHost.GamePage || ++_leavingFrames > LeaveFrames)) _leaving = false;
        var nativeOpen = host != MenuHost.None;
        if (nativeOpen) _lastHost = host;
        var padBack = _padBack = PadBackPressed(ui, input);
        _heldKeysBefore = _holdKeys;
        // the game's error popup over its page last frame: this frame's Escape / B closed it (the game had them), not Back
        _backMuted = _gameDialog;
        _gameDialog = host == MenuHost.GamePage && page.ErrorPopup;
        if (nativeOpen && !Nav.IsOpen)
        {
            if (_leaving) GamePageHost.ShellFrame(page, out _);  // the page's watchdog: a host is here while it leaves
            else if (!HeldByGameDialog(host)) OpenNow(now, host);
        }
        else if (!nativeOpen && Nav.IsOpen)
        {
            // kiln.ui closed the menu: its key, code, the game page left; or, on a kiln-ui.dll without the Back claim (or
            // after a hitch longer than its lease), Escape / B. A press that only unwound a level (a modal, the page's own
            // layer, a route, focus to the rail), or that a game-look widget had (a drop-down it closed), opens it again there.
            if (!_closeAsked && !_claimed && _lastHost == MenuHost.Standalone && (ui.KeyPressed(UiKey.Escape) || padBack) &&
                (UiWidgets.HeldBack(ui.FrameNumber) || ShellNav.Unwound(DoBack(now))))
            {
                Ui.MenuOpen = true;
                host = MenuHost.Standalone;
            }
            else CloseNow(now, asked: false);
        }
        // Back is the shell's while it is open (the lease lapses 500 ms after the last claim)
        _claimed = Nav.IsOpen && UiNative.ClaimBack();
        if (Nav.IsOpen) TakeRequests(now);
        var visible = Motion.Visible;
        if (visible != _visibleWas)
        {
            _visibleWas = visible;
            UiEngine.Recount();
        }
        var (alpha, drop) = Motion.Pose(now, _t);
        if (!Motion.Visible)
        {
            _closeAsked = false;
            return;
        }
        if (host == MenuHost.GamePage && !GamePageHost.ShellFrame(page, out var first))
        {
            if (first) _appearing = true;
            return;  // the game's error popup is on top: the player uses it
        }
        Observe(ui, input, padBack);
        Draw(ui, now, alpha, drop);
    }

    private static void OpenNow(double now, MenuHost host)
    {
        var want = Volatile.Read(ref _request);
        Nav.Open(want?.Section);
        Motion.Open(now, _t);
        _open = true;
        _closeAsked = _leaving = false;
        _holdKeys = _heldKeysBefore = false;  // what a page held when the shell last closed is gone
        _appearing = true;
        _railHover = _railFocus = -1;
        if (host != MenuHost.GamePage) UiGameLook.PlaySound(UiSound.Open);  // the game plays its own for its page
        UiEngine.Recount();
    }

    /// <summary>Closes the shell: the model, the motion and the sound; <paramref name="asked"/>: the shell decided it (Back, a
    /// page), so kiln.ui's menu is closed (or the game page left) too.</summary>
    private static void CloseNow(double now, bool asked)
    {
        Showing(null);
        Nav.Close();
        Motion.Close(now, _t);
        _open = false;
        _holdKeys = false;
        Volatile.Write(ref _request, null);
        Interlocked.Exchange(ref _steps, 0);
        if (_lastHost != MenuHost.GamePage) UiGameLook.PlaySound(UiSound.Close);
        if (asked)
        {
            _closeAsked = true;
            if (_lastHost == MenuHost.GamePage)
            {
                GamePageHost.Leave();
                _leaving = true;
                _leavingFrames = 0;
            }
            else Ui.MenuOpen = false;
        }
        UiEngine.Recount();
    }

    // B / Esc / the Back hint: the modal, the page, the route, the rail, then close (the caller closes on Close).
    private static ShellBackStep DoBack(double now)
    {
        var modal = ActiveModal();
        var modalTook = false;
        if (modal is not null)
        {
            try { modalTook = modal.Back(); }
            catch (Exception e) { ModalFault(null, "Back", e); }  // never a Back that is stuck behind it
        }
        var section = Nav.Section;
        var page = PageFor(section);
        var pageTook = false;
        if (!modalTook)
        {
            try { pageTook = page.Back(Ctx); }
            catch (Exception e) { PageFault(section, page, "Back", e); }
        }
        var step = Nav.Back(modalTook, pageTook, _navVisible);
        if (ShellNav.Unwound(step)) UiGameLook.PlaySound(UiSound.Back);
        return step;
    }

    // The shell's modal when it shows something now (a modal whose state throws counts as none).
    private static IShellModal? ActiveModal()
    {
        var m = Modal;
        if (m is null) return null;
        try { return m.Active ? m : null; }
        catch (Exception e)
        {
            ModalFault(null, "Active", e);
            return null;
        }
    }

    // A confirmation that throws: logged once for the session, and the question it shows answered with its safe choice
    // (cancel), so none waits for an answer nobody can give.
    private static void ModalFault(IShellModal? cancel, string what, Exception e)
    {
        if (!_modalSaid)
        {
            _modalSaid = true;
            UiEngine.Log(LogLevel.Error, $"the Kiln menu's confirmation threw ({what}; said once): {e}");
        }
        if (cancel is null) return;
        try { cancel.Back(); }
        catch (Exception) { }  // said above
    }

    // A page lane's page that throws (in any member): today's page takes its section over for the session, at its root
    // (the routes were the faulted page's), logged once. Today's own pages do not throw here (ShellLegacyPage).
    private static void PageFault(ShellSection section, IKilnPage page, string what, Exception e)
    {
        if (page is ShellLegacyPage || Faulted[(int)section]) return;
        Faulted[(int)section] = true;
        if (Nav.Section == section) Nav.PopToRoot();
        UiEngine.Log(LogLevel.Error, $"the Kiln menu's {section} page threw ({what}) and is replaced by the previous one for this session: {e}");
    }

    // A request from code (Request) or the old Mods request (ShroudForge's F9: ModManagerHost.Page.Request).
    private static void TakeRequests(double now)
    {
        if (Interlocked.Exchange(ref _request, null) is { } w)
        {
            Navigate(w.Section, w.Target, now);
            return;
        }
        if (ModManagerHost.Page.PendingRequest is null) return;
        if (Provided(ShellSection.Mods) is not null && !Faulted[(int)ShellSection.Mods])
        {
            if (ModManagerHost.Page.TakeRequestTarget() is { } r)
                Navigate(ShellSection.Mods, "engine:" + r.Engine + (r.Mod is { } m ? ";mod:" + m : ""), now);
        }
        else Navigate(ShellSection.Mods, null, now);  // today's Mods page takes the request itself when it draws
    }

    private static void Navigate(ShellSection section, string? target, double now)
    {
        if (section != Nav.Section && Nav.Go(section, ShellEntry.Requested)) SectionChanged(now);
        if (target is null) return;
        var page = PageFor(section);
        var known = false;
        try { known = page.Open(target, Ctx); }
        catch (Exception e) { PageFault(section, page, "Open", e); }
        if (!known) UiEngine.Log(LogLevel.Debug, $"the {section} page does not know '{target}'");
    }

    private static void Go(ShellSection section, double now)
    {
        if (Nav.Go(section)) SectionChanged(now);
    }

    private static void SectionChanged(double now)
    {
        Motion.SectionChanged(now);
        UiGameLook.PlaySound(UiSound.Tab);
    }

    // The device used last (kiln.ui's input snapshot when it is live, else what this frame saw), the controller glyph family,
    // and whether keyboard / controller navigation shows (a mouse player's moves hide it).
    private static void Observe(UiDraw ui, in UiWidgetInput input, bool padBack)
    {
        var pad = padBack || _padHeld != 0;
        var keys = ui.KeyPressed(UiKey.Up, true) || ui.KeyPressed(UiKey.Down, true) || ui.KeyPressed(UiKey.Left, true) ||
                   ui.KeyPressed(UiKey.Right, true) || ui.KeyPressed(UiKey.Tab) || ui.KeyPressed(UiKey.Enter) ||
                   Volatile.Read(ref _letters) != 0;
        var mouse = input.Live && input.PointerMoved;
        if (ui.Pointer is { } p)
        {
            if (_pointerWas is { } was && (MathF.Abs(p.X - was.X) > 3 || MathF.Abs(p.Y - was.Y) > 3)) mouse = true;
            _pointerWas = (p.X, p.Y);
        }
        if (ui.ButtonHeld(UiMouseButton.Left) || ui.ButtonHeld(UiMouseButton.Right)) mouse = true;
        ShellDevice? reported = input.Live ? input.Device == UiInputDevice.Gamepad ? ShellDevice.Gamepad : ShellDevice.Keyboard : null;
        Devices.Observe(pad, keys || mouse, reported);
        _glyphs = GlyphField(input.Glyphs);
        if (pad || keys) _navVisible = true;
        else if (mouse) _navVisible = false;
    }

    /// <summary>The game's input art folder of a glyph family ("inputAssets.gamepadButtons.&lt;this&gt;.faceBottom").</summary>
    internal static string GlyphField(UiGlyphFamily f) => f switch
    {
        UiGlyphFamily.PlayStation => "playstation",
        UiGlyphFamily.Switch => "nintendoSwitch",
        _ => "xbox",
    };

    // The B button went down this frame, from one source only (two would see one press on different frames): ImGui's
    // GamepadB on a kiln.ui with the Back claim (it has that key), else kiln.ui.input's view of the game's poll. Also which
    // controller buttons are held now (the input snapshot's when live, else the poll's), for the device in use.
    private static bool PadBackPressed(UiDraw ui, in UiWidgetInput input)
    {
        bool imgui;
        unsafe { imgui = UiNative.ClaimBackSlot != null; }
        uint held = 0;
        var polled = false;
        if (input.Live) held = (uint)input.PadHeld | (input.RightStick.Length() > 0.5f ? 1u << 31 : 0);
        else if (PadInput.Available)
            for (var i = 0; i < 4; i++)
            {
                var st = PadInput.Read(i);
                if (!st.Connected) continue;
                held |= (uint)st.Buttons | (st.LeftStick.Length() > 0.5f || st.RightStick.Length() > 0.5f ? 1u << 31 : 0);
            }
        polled = (held & (uint)PadButtons.B) != 0 && (_padHeld & (uint)PadButtons.B) == 0;
        _padHeld = held;
        return imgui ? ui.KeyPressed(UiKey.GamepadB) : polled;
    }

    // ---- drawing ----

    private static void Draw(UiDraw ui, double now, float alpha, float drop)
    {
        var interactive = Nav.IsOpen;
        var L = ShellLayout.Compute(ui.Width, ui.Height, UiGameLook.Scale.Scale, _t);
        var s = L.Scale;
        var dy = drop * s;
        _alpha = alpha;
        var flat = true;
        BackdropFlat(ref flat);
        ui.PushStyleRaw(UiStyle.Player);  // today's pages inside draw in the player's look, as they did
        try
        {
            if (flat) FlatDim(ui, alpha);
            ui.NextWindowPos(0, 0, 1);
            ui.NextWindowSize(ui.Width, ui.Height, 1);
            var appearing = _appearing;
            _appearing = false;
            if (appearing && interactive) ui.FocusNextWindow();  // keyboard and controller go to the shell when it appears
            using var pad = ui.PushVar(UiStyleVar.WindowPadding, 0, 0);
            using var border = ui.PushVar(UiStyleVar.WindowBorderSize, 0);
            // closing: no mouse, no keyboard / controller navigation nor focus (ImGuiFlags.NoInputs)
            var flags = ModManagerChrome.PageFlags(appearing) | (interactive ? 0u : ImGuiFlags.NoInputs);
            var began = ui.BeginWindowNoClose("Kiln###kiln.shell", flags);
            try
            {
                if (began) Body(ui, now, alpha, dy, L, interactive);
            }
            finally
            {
                ui.EndWindow();  // ImGui needs it whatever Begin answered, and after a throw too
            }
        }
        finally
        {
            ui.PopStyleRaw();
        }
    }

    private static void Body(UiDraw ui, double now, float alpha, float dy, in ShellLayout L, bool interactive)
    {
        var s = L.Scale;
        var section = Nav.Section;
        var page = PageFor(section);
        Drawing(page, interactive);  // the page shown last frame is not this one: it is told first
        // a confirmation up as the frame starts traps the keys: the page behind it reads no letters (and no section keys or
        // Back: Input), and is told so for the controller buttons it reads itself
        var trapped = ActiveModal() is not null;
        using (Fade(ui, alpha))
        {
            Header(ui, L, dy);
            Rail(ui, L, dy, interactive, now);
        }
        // the page: its work area moved by the open / close rise and the section change's settle
        var (sa, sx) = Motion.SectionPose(now, _t);
        var c = L.Content;
        Ctx.Content = new PageRect(c.X + sx * s, c.Y + dy, c.Width, c.Height);
        Ctx.Scale = s;
        Ctx.Device = Devices.Device;
        Ctx.NavVisible = _navVisible;
        Ctx.NowMs = now;
        Ctx.BeginFrame(Nav.TakeEntry());
        Ctx.ModalUp = trapped;
        Ctx.SetLetters(ShellKeys.ForPage(Interlocked.Exchange(ref _letters, 0), trapped));
        using (Fade(ui, alpha * sa)) DrawPage(ui, page, section);
        Nav.EndFrame();
        page = PageFor(section);  // today's page, when the page lane's faulted while drawing
        // the confirmation over everything (lane C5), with its own hints
        var modal = ActiveModal();
        if (modal is not null)
        {
            try { modal.Draw(ui, Ctx); }
            catch (Exception e) { ModalFault(modal, "Draw", e); }
        }
        PageHints.Clear();
        if (modal is not null)
        {
            try { modal.Hints(PageHints); }
            catch (Exception e)
            {
                PageHints.Clear();
                ModalFault(null, "Hints", e);
            }
        }
        else
        {
            try { page.Hints(PageHints, Ctx); }
            catch (Exception e)
            {
                PageHints.Clear();
                PageFault(section, page, "Hints", e);
            }
        }
        bool back, step;
        using (Fade(ui, alpha)) (back, step) = Footer(ui, L, dy, modal is not null, interactive);
        _holdKeys = Ctx.HoldsKeys;
        if (interactive) Input(ui, now, modal is not null, back, step);
    }

    // the page drawn last (null: none since the shell opened); told IKilnPage.Hidden when another takes its place or the shell
    // closes or turns off
    private static IKilnPage? _shown;

    /// <summary>The page shown this frame (null: none, the shell closed or turned off): the one shown before is told
    /// <see cref="IKilnPage.Hidden"/> when it is another. Render thread.</summary>
    internal static void Showing(IKilnPage? page)
    {
        if (!ReferenceEquals(page, _shown)) HideShown(page);
    }

    /// <summary>Body draws <paramref name="page"/> this frame: it is the page shown while the shell is open
    /// (<paramref name="interactive"/>). The closing motion draws it once more after CloseNow told it Hidden: those frames
    /// do not show it again, or it would be told a second time when the shell next opens on another section, or turns off,
    /// without having been shown in between.</summary>
    internal static void Drawing(IKilnPage page, bool interactive)
    {
        if (interactive) Showing(page);
    }

    private static void HideShown(IKilnPage? next)
    {
        var was = _shown;
        _shown = next;
        if (was is null) return;
        try
        {
            was.Hidden();
        }
        catch (Exception e)
        {
            UiEngine.Log(LogLevel.Warn, $"the Kiln menu's {was.Section} page failed as it was left: {e.Message}");
        }
    }

    private static void DrawPage(UiDraw ui, IKilnPage page, ShellSection section)
    {
        var c = ui.Cursor;
        ui.SetCursor(Ctx.Content.X - c.WindowX, Ctx.Content.Y - c.WindowY);
        try
        {
            page.Draw(ui, Ctx);
        }
        catch (Exception e)
        {
            if (page is ShellLegacyPage) throw;  // today's page: the shell as a whole steps aside (Frame)
            PageFault(section, page, "Draw", e);  // the redesign's page: today's page takes the section over
        }
    }

    // Shell keys after the page drew (it may hold them): Q / E, LB / RB, Back from the window thread or the Back hint.
    private static void Input(UiDraw ui, double now, bool modal, bool backClicked, bool stepClicked)
    {
        var queued = Interlocked.Exchange(ref _steps, 0);
        var lb = ui.KeyPressed(UiKey.GamepadLB, claim: true);
        var rb = ui.KeyPressed(UiKey.GamepadRB, claim: true);
        var escape = ui.KeyPressed(UiKey.Escape);
        var (back, steps) = ShellKeys.Press(ui.FrameNumber, Ctx.HoldsKeys, _heldKeysBefore, modal, _claimed, _backMuted, escape, _padBack,
            backClicked, queued, lb, rb, stepClicked);
        if (steps != 0 && Nav.Step(steps)) SectionChanged(now);
        if (back && DoBack(now) == ShellBackStep.Close) CloseNow(now, asked: true);
        if (Ctx.Requested is { } go) Navigate(go.Section, go.Target, now);
        if (Ctx.CloseRequested && Nav.IsOpen) CloseNow(now, asked: true);
    }

    // ---- the pieces ----

    private static Color C(UiToken token, float alpha = 1)
    {
        var c = _t[token];
        var a = c.A * alpha * _alpha;
        return c.WithAlpha((byte)Math.Clamp(MathF.Round(a), 0, 255));
    }

    private static readonly UiToken[] AllTokens = Enum.GetValues<UiToken>();
    private static readonly UiTokenOverride FadeOverride = new();

    // Every colour token at alpha a for what is drawn in the scope (Kiln's widgets and styled text): the open / close fade.
    private static UiTokenScope Fade(UiDraw ui, float a)
    {
        if (a >= 0.999f) return default;
        foreach (var k in AllTokens)
        {
            var c = _t[k];
            FadeOverride.SetColor(k, c.WithAlpha((byte)Math.Clamp(MathF.Round(c.A * a), 0, 255)));
        }
        return ui.TokenOverride(FadeOverride);
    }

    private static readonly Dictionary<(GameTextStyle, UiToken, float), UiTokenOverride> Inks = [];
    private static uint _inksRevision = uint.MaxValue;

    // Styled text in another colour token (and tracking) than its style's: a cached token override for that pair.
    private static void Text(UiDraw ui, float x, float y, string text, GameTextStyle style, float size = 0, UiToken? ink = null,
        TextAlign align = TextAlign.Left, float? tracking = null)
    {
        if (string.IsNullOrEmpty(text)) return;
        var type = _t.TypeOf(style);
        if ((ink is null || ink == type.Color) && tracking is null)
        {
            ui.StyledText(x, y, text, style, size, align);
            return;
        }
        using (ui.TokenOverride(InkOf(style, ink ?? type.Color, tracking ?? type.Tracking)))
            ui.StyledText(x, y, text, style, size, align);
    }

    private static (float W, float H) Measure(UiDraw ui, string text, GameTextStyle style, float size = 0, float? tracking = null)
    {
        if (tracking is null) return ui.MeasureStyledText(text, style, size);
        using (ui.TokenOverride(InkOf(style, _t.TypeOf(style).Color, tracking.Value)))
            return ui.MeasureStyledText(text, style, size);
    }

    private static UiTokenOverride InkOf(GameTextStyle style, UiToken ink, float tracking)
    {
        if (_t.Revision != _inksRevision)
        {
            Inks.Clear();
            _inksRevision = _t.Revision;
        }
        if (!Inks.TryGetValue((style, ink, tracking), out var o))
            Inks[(style, ink, tracking)] = o = new UiTokenOverride().SetType(style, _t.TypeOf(style) with { Color = ink, Tracking = tracking });
        return o;
    }

    // The world dimmed by the shell itself (no kiln.screen backdrop): the scrim, a little darker at the top and the bottom.
    private static void FlatDim(UiDraw ui, float alpha)
    {
        float w = ui.Width, h = ui.Height;
        var scrim = _t[UiToken.Scrim];
        ui.DrawRect(UiLayer.Background, 0, 0, w, h, scrim.WithAlpha((byte)(scrim.A * 0.62f * alpha)));
        const int bands = 8;
        for (var i = 0; i < bands; i++)
        {
            var a = (byte)(scrim.A * 0.05f * (bands - i) * alpha);
            float y0 = MathF.Floor(h * 0.16f * i / bands), y1 = MathF.Floor(h * 0.16f * (i + 1) / bands);
            ui.DrawRect(UiLayer.Background, 0, y0, w, y1, scrim.WithAlpha(a));
            ui.DrawRect(UiLayer.Background, 0, h - y1, w, h - y0, scrim.WithAlpha(a));
        }
    }

    private static readonly UiNineSliceOptions Stretched = new() { Stretch = true };

    // The game's icons the shell draws (its configuration's fields: the reference pack's INDEX.md, the mock's ui.js): the
    // rail's six in ShellSection order, then the header's connection and world, the profile's.
    private static readonly string[] IconPaths =
    [
        "icons.crafting.essentials", "icons.genericIcons.settings", "icons.genericIcons.edit", "icons.genericIcons.dedicatedServer",
        "icons.genericIcons.protectionShield", "icons.journal.questIconBlacksmith",
        "icons.genericIcons.networkGood", "icons.baseInfo.iconFlameAltar", "icons.genericIcons.privateGame",
    ];

    private const int IconNetwork = 6, IconWorld = 7, IconProfile = 8;
    private static readonly bool[] IconSaid = new bool[9];

    /// <summary>The game's icon <paramref name="icon"/> (<see cref="IconPaths"/>), a white mask tinted. Where this game build
    /// has no such field or it does not load, a glyph Kiln draws stands in (never a blank), and kiln.log names the field once.
    /// Nothing while it loads (the first frames). Returns how it was drawn.</summary>
    private static UiArtState Icon(UiDraw ui, int icon, float x, float y, float size, Color tint)
    {
        var art = UiGameLook.ArtAt(IconPaths[icon]);
        if (art is { State: UiArtState.Ready } && ui.NineSlice(art, x, y, x + size, y + size, tint, UiLayer.Window, Stretched))
            return UiArtState.Ready;
        if (art is { State: UiArtState.Loading }) return UiArtState.Loading;
        if (!IconSaid[icon])
        {
            IconSaid[icon] = true;
            UiEngine.Log(LogLevel.Info, $"the game's icon {IconPaths[icon]} is {(art is null ? "not available" : art.State == UiArtState.Missing ? "not in this game build" : "not readable")}: the Kiln menu draws its own glyph there");
        }
        Glyph(ui, icon, x, y, size, tint);
        return art?.State ?? UiArtState.Missing;
    }

    // Kiln's own stand-in for a game icon, in the icon's tint: simple strokes that read at 23-30 units.
    private static void Glyph(UiDraw ui, int icon, float x, float y, float size, Color tint)
    {
        float u = size / 26f, cx = x + size / 2, cy = y + size / 2, t = Math.Max(1, 2 * u);
        switch (icon)
        {
            case IconNetwork:  // four rising bars
                for (var i = 0; i < 4; i++)
                {
                    var bx = x + (3 + i * 5.5f) * u;
                    ui.DrawRect(UiLayer.Window, bx, y + (20 - i * 5) * u, bx + 4 * u, y + 23 * u, tint);
                }
                return;
            case IconWorld:  // the ember diamond over a base
                Diamond(ui, cx, cy - 2 * u, 14 * u, tint);
                ui.DrawRect(UiLayer.Window, x + 5 * u, y + 20 * u, x + 21 * u, y + 22 * u, tint);
                return;
            case (int)ShellSection.Mods:  // a stack of three plates
                for (var i = 0; i < 3; i++) ui.DrawRect(UiLayer.Window, x + 4 * u, y + (5 + i * 7) * u, x + 22 * u, y + (5 + i * 7) * u + t, tint);
                return;
            case (int)ShellSection.Settings:  // a cog: a ring and its hub
                ui.DrawRect(UiLayer.Window, x + 5 * u, y + 5 * u, x + 21 * u, y + 21 * u, tint, 8 * u, t);
                ui.DrawRect(UiLayer.Window, cx - 3 * u, cy - 3 * u, cx + 3 * u, cy + 3 * u, tint, 3 * u);
                return;
            case (int)ShellSection.Keys:  // a key cap
                ui.DrawRect(UiLayer.Window, x + 4 * u, y + 6 * u, x + 22 * u, y + 20 * u, tint, 3 * u, t);
                ui.DrawRect(UiLayer.Window, x + 9 * u, y + 15 * u, x + 17 * u, y + 15 * u + t, tint);
                return;
            case (int)ShellSection.Server:  // two stacked server boxes
                ui.DrawRect(UiLayer.Window, x + 4 * u, y + 4 * u, x + 22 * u, y + 12 * u, tint, 2 * u, t);
                ui.DrawRect(UiLayer.Window, x + 4 * u, y + 14 * u, x + 22 * u, y + 22 * u, tint, 2 * u, t);
                return;
            case (int)ShellSection.Conflicts:  // a shield-like square with its rim
                ui.DrawRect(UiLayer.Window, x + 5 * u, y + 4 * u, x + 21 * u, y + 20 * u, tint, 4 * u, t);
                Diamond(ui, cx, y + 20 * u, 8 * u, tint);
                return;
            default:  // Tools, the profile: a square with a diamond inside
                ui.DrawRect(UiLayer.Window, x + 4 * u, y + 4 * u, x + 22 * u, y + 22 * u, tint, 2 * u, t);
                Diamond(ui, cx, cy, 8 * u, tint);
                return;
        }
    }

    private static void Diamond(UiDraw ui, float cx, float cy, float size, Color fill, Color? edge = null)
    {
        var art = UiGameLook.Art(UiArt.Diamond);
        var h = size / 2;
        if (art is { State: UiArtState.Ready })
        {
            if (edge is { } e)
            {
                ui.NineSlice(art, cx - h - 1, cy - h - 1, cx + h + 1, cy + h + 1, e, UiLayer.Window, Stretched);
                ui.NineSlice(art, cx - h + 1, cy - h + 1, cx + h - 1, cy + h - 1, fill, UiLayer.Window, Stretched);
            }
            else ui.NineSlice(art, cx - h, cy - h, cx + h, cy + h, fill, UiLayer.Window, Stretched);
            return;
        }
        var q = h * 0.72f;  // flat fallback: a small square
        ui.DrawRect(UiLayer.Window, cx - q, cy - q, cx + q, cy + q, edge ?? fill);
        if (edge is not null) ui.DrawRect(UiLayer.Window, cx - q + 1, cy - q + 1, cx + q - 1, cy + q - 1, fill);
    }

    private static UiImage? _mark;
    private static bool _markTried;

    // Kiln's launcher mark (Kiln's own art, shipped in Kiln.Ui), or an ember square when it cannot load.
    private static void Mark(UiDraw ui, float x, float y, float size)
    {
        if (!_markTried)
        {
            _markTried = true;
            try
            {
                using var st = typeof(KilnShell).Assembly.GetManifestResourceStream("Kiln.shell.kiln-mark.png");
                if (st is not null)
                {
                    using var ms = new MemoryStream();
                    st.CopyTo(ms);
                    _mark = Ui.LoadImage(ms.ToArray());
                }
            }
            catch (Exception e) { UiEngine.Log(LogLevel.Warn, "Kiln's mark did not load: " + e.Message); }
        }
        if (_mark is { } m && ui.NineSliceImage(m, x, y, x + size, y + size, Stretched, Color.White.WithAlpha((byte)(255 * _alpha)))) return;
        ui.DrawRect(UiLayer.Window, x, y, x + size, y + size, C(UiToken.Ember), 6 * size / 43);
    }

    // ---- header ----

    private static void Header(UiDraw ui, in ShellLayout L, float dy)
    {
        var s = L.Scale;
        var r = L.Header;
        float y0 = r.Y + dy, y1 = r.Bottom + dy, w = ui.Width;
        ui.DrawRect(UiLayer.Window, 0, y0, w, y1, C(UiToken.Bar));
        ui.DrawRect(UiLayer.Window, 0, y1 - 1 * s, w, y1, C(UiToken.Divider, 0.37f));
        var cy = y0 + r.Height / 2;
        var x = L.Inset;
        Mark(ui, x, cy - 21.5f * s, 43 * s);
        x += (43 + 19) * s;
        var brand = KilnText.T("shell.brand");
        var (bw, bh) = Measure(ui, brand, GameTextStyle.UiScreenTitle, 42, 0.12f);
        Text(ui, x, cy - bh / 2, brand, GameTextStyle.UiScreenTitle, 42, UiToken.Ink, tracking: 0.12f);
        var threadX0 = x + bw + 38 * s;
        var metaX0 = Meta(ui, w - L.Inset, cy, s);
        var threadX1 = metaX0 < w - L.Inset ? metaX0 - 38 * s : w - L.Inset;
        if (threadX1 - threadX0 > 40 * s)
        {
            ui.DrawRect(UiLayer.Window, threadX0, cy - 0.5f * s, threadX1, cy + 0.5f * s, C(UiToken.Divider, 0.6f));
            Diamond(ui, threadX0, cy, 6 * s, C(UiToken.Divider));
            Diamond(ui, threadX1, cy, 6 * s, C(UiToken.Divider));
            Diamond(ui, (threadX0 + threadX1) / 2, cy, 11 * s, C(UiToken.Bar), C(UiToken.Divider));
        }
    }

    // The world and the connection, right-aligned to `right`; returns where they start (right: nothing to show).
    private static float Meta(UiDraw ui, float right, float cy, float s)
    {
        var (state, ink, known) = Connection();
        string? world = null;
        WorldName(ref world);
        world ??= known;
        var x = right;
        if (state is not null)
        {
            var (tw, th) = Measure(ui, state, GameTextStyle.UiSecondary, 20);
            x -= tw;
            Text(ui, x, cy - th / 2, state, GameTextStyle.UiSecondary, 20, UiToken.Sub);
            x -= (13 + 23) * s;
            Icon(ui, IconNetwork, x, cy - 11.5f * s, 23 * s, C(ink));
        }
        if (world is { Length: > 0 })
        {
            if (state is not null)
            {
                x -= 18 * s;
                ui.DrawRect(UiLayer.Window, x, cy - 12 * s, x + 1 * s, cy + 12 * s, C(UiToken.Rule));
                x -= 18 * s;
            }
            var (tw, th) = Measure(ui, world, GameTextStyle.UiControl, 23);
            x -= tw;
            Text(ui, x, cy - th / 2, world, GameTextStyle.UiControl, 23, UiToken.Ink);
            x -= (13 + 29) * s;
            Icon(ui, IconWorld, x, cy - 14.5f * s, 29 * s, C(UiToken.Trim));
        }
        return x;
    }

    /// <summary>The header's connection, in the shell's terms.</summary>
    internal enum ShellConnection
    {
        /// <summary>Nothing to say: the main menu, a game of one's own without Kiln's network.</summary>
        None = 0,
        Connected = 1,
        Vanilla = 2,
        Refused = 3,
        Joining = 4,
        Hosting = 5,
    }

    /// <summary>Tests and the preview's plates: the header's world name and connection in place of what Kiln.Network knows
    /// (null: Kiln.Network's).</summary>
    internal static (string? World, ShellConnection Connection)? MetaOverride;

    private static (string? Words, UiToken Ink, string? World) _connection;
    private static double _connectionAt = double.NegativeInfinity;

    // The connection in a player's words and the world's name Kiln knows, read twice a second (Network.Status builds its
    // peer lists, the host's name may read a file's time each time they are asked).
    private static (string? Words, UiToken Ink, string? World) Connection()
    {
        if (MetaOverride is { } o) return (Words(o.Connection).Words, Words(o.Connection).Ink, o.World);
        var now = Clock.Elapsed.TotalMilliseconds;
        if (now - _connectionAt < 500) return _connection;
        _connectionAt = now;
        var (state, world) = ConnectionNow();
        var (words, ink) = Words(state);
        return _connection = (words, ink, world);
    }

    /// <summary>The words and colour of a connection.</summary>
    internal static (string? Words, UiToken Ink) Words(ShellConnection c) => c switch
    {
        ShellConnection.Connected => (KilnText.T("shell.meta.connected"), UiToken.Ok),
        ShellConnection.Vanilla => (KilnText.T("shell.meta.vanilla"), UiToken.Warn),
        ShellConnection.Refused => (KilnText.T("shell.meta.refused"), UiToken.Bad),
        ShellConnection.Joining => (KilnText.T("shell.meta.joining"), UiToken.Sub),
        ShellConnection.Hosting => (KilnText.T("shell.meta.hosting"), UiToken.Ok),
        _ => (null, UiToken.Sub),
    };

    // The connection: a server Kiln speaks with (the name it advertised), a vanilla one, a refusal, joining; hosting (the
    // name this server gives itself: network.json serverName, else enshrouded_server.json). A game of one's own has no name
    // Kiln knows yet (the WorldName hook can give one).
    private static (ShellConnection State, string? World) ConnectionNow()
    {
        try
        {
            if (Network.Server is { } srv)
            {
                var named = Network.ServerAdvert?.ServerName;
                return (srv.State switch
                {
                    NetPeerState.Ready => ShellConnection.Connected,
                    NetPeerState.Vanilla => ShellConnection.Vanilla,
                    NetPeerState.Rejected => ShellConnection.Refused,
                    _ => ShellConnection.Joining,
                }, string.IsNullOrWhiteSpace(named) ? null : named);
            }
            if (Network.Status is { ServerRole: true } st && st.Available) return (ShellConnection.Hosting, Network.ServerName);
        }
        catch (Exception) { }  // Kiln.Network not started (the main menu of an early start)
        return (ShellConnection.None, null);
    }

    // ---- rail ----

    private static readonly string[] RailIds =
        ["##kiln.shell.mods", "##kiln.shell.settings", "##kiln.shell.keys", "##kiln.shell.server", "##kiln.shell.conflicts", "##kiln.shell.tools"];

    internal static string SectionName(ShellSection s) => s switch
    {
        ShellSection.Mods => KilnText.T("shell.sections.mods"),
        ShellSection.Settings => KilnText.T("shell.sections.settings"),
        ShellSection.Keys => KilnText.T("shell.sections.keys"),
        ShellSection.Server => KilnText.T("shell.sections.server"),
        ShellSection.Conflicts => KilnText.T("shell.sections.conflicts"),
        _ => KilnText.T("shell.sections.tools"),
    };

    private static void Rail(UiDraw ui, in ShellLayout L, float dy, bool interactive, double now)
    {
        var s = L.Scale;
        var r = L.Rail;
        float x0 = r.X, y0 = r.Y + dy, x1 = r.Right, y1 = r.Bottom + dy;
        ui.DrawRect(UiLayer.Window, x0, y0, x1, y1, C(UiToken.Rail));
        ui.DrawRect(UiLayer.Window, x0, y0, x1, y0 + 1 * s, C(UiToken.Divider));
        // the rows' heights give way on a short canvas (a large Kiln size), the profile only shows with room for it
        var rows = 0;
        for (var i = 0; i < ShellNav.Count; i++)
            if (Nav.IsListed((ShellSection)i)) rows++;
        var (fit, profile) = ShellLayout.RailFit((y1 - y0) / s, rows, Nav.IsListed(ShellSection.Tools));
        var v = fit * s;  // pixels per unit down the rail
        Text(ui, x0 + 24 * s, y0 + 31 * v, KilnText.T("shell.rail.game_menu"), GameTextStyle.UiCaption, 15);
        var y = y0 + ShellLayout.RailTop * v;
        var hover = -1;
        var focus = -1;
        for (var i = 0; i < ShellNav.Count; i++)
        {
            var sec = (ShellSection)i;
            if (!Nav.IsListed(sec)) continue;
            if (sec == ShellSection.Tools)
            {
                var ly = y + 22 * v;
                ui.DrawRect(UiLayer.Window, x0 + 24 * s, ly, x1 - 24 * s, ly + 1 * s, C(UiToken.Rule));
                Text(ui, x0 + 24 * s, ly + 22 * v, KilnText.T("shell.rail.developer"), GameTextStyle.UiCaption, 15);
                y = ly + (ShellLayout.RailDeveloper - 22) * v;
            }
            var (hovered, focused) = RailRow(ui, sec, x0, y, x1 - x0, ShellLayout.RailRow * v, s, interactive, now);
            if (hovered) hover = i;
            if (focused) focus = i;
            y += ShellLayout.RailRow * v;
        }
        if (interactive)
        {
            if (hover >= 0 && hover != _railHover) UiGameLook.PlaySound(UiSound.Hover);
            if (focus >= 0 && focus != _railFocus && _navVisible) UiGameLook.PlaySound(UiSound.Focus);
            // the focus left the rail (into a page that does not report its focus, or a click there): Back steps to the rail again
            if (focus < 0 && _railFocus >= 0) Nav.LeftRail();
        }
        _railHover = hover;
        _railFocus = focus;
        if (profile) Profile(ui, x0, x1, y1, s);
    }

    private static (bool Hovered, bool Focused) RailRow(UiDraw ui, ShellSection sec, float x, float y, float w, float h, float s,
        bool interactive, double now)
    {
        var selected = Nav.Section == sec;
        var c = ui.Cursor;
        ui.SetCursor(x - c.WindowX, y - c.WindowY);
        var clear = Color.Black.WithAlpha(0);
        bool clicked;
        UiItem it;
        using (ui.PushColor(UiColorSlot.Header, clear))
        using (ui.PushColor(UiColorSlot.HeaderHovered, clear))
        using (ui.PushColor(UiColorSlot.HeaderActive, clear))
        using (ui.PushColor(UiColorSlot.NavCursor, clear))  // the shell draws its own focus outline
        {
            if (selected && Nav.TakeRailFocus()) ui.FocusKeyboardHere();
            clicked = ui.Selectable(RailIds[(int)sec], selected, w, h);
            it = ui.LastItem;
        }
        var hovered = interactive && it.Hovered;
        var focused = interactive && it.Focused;
        if (focused) Nav.RailFocused(sec);
        if (selected)
        {
            ui.DrawRect(UiLayer.Window, x, y, x + w, y + h, C(UiToken.Selected));
            // the mock's band: the selected bar's gold at a third, fading out to the right (style.css .navrow.selected:before)
            var band = UiGameLook.Art(UiArt.GradientRight);
            if (band is { State: UiArtState.Ready }) ui.NineSlice(band, x, y, x + w, y + h, C(UiToken.SelectedBar, 0.33f), UiLayer.Window, Stretched);
            ui.DrawRect(UiLayer.Window, x, y, x + 3 * s, y + h, C(UiToken.SelectedBar));
        }
        else if (hovered) ui.DrawRect(UiLayer.Window, x, y, x + w, y + h, C(UiToken.Hover));
        if (focused && _navVisible)
        {
            if (UiWidgets.Available) ui.FocusRing(x, y, x + w, y + h);  // the widget set's outline
            else
            {
                var o = (_t.Metric(UiMetric.FocusOffset) + _t.Metric(UiMetric.FocusWidth) / 2) * s;
                ui.DrawRect(UiLayer.Window, x - o, y - o, x + w + o, y + h + o, C(UiToken.Gold), 0, _t.Metric(UiMetric.FocusWidth) * s);
            }
        }
        var ink = selected || hovered ? UiToken.Ink : UiToken.Sub;
        var cy = y + h / 2;
        Icon(ui, (int)sec, x + 24 * s, cy - 13 * s, 26 * s, selected ? C(UiToken.Trim) : C(ink, 0.8f));
        var name = SectionName(sec);
        var (_, th) = ui.MeasureStyledText(name, GameTextStyle.UiBody, 26);
        Text(ui, x + 67 * s, cy - th / 2, name, GameTextStyle.UiBody, 26, ink);
        var badge = 0;
        var page = PageFor(sec);
        try { badge = page.Badge; }
        catch (Exception e) { PageFault(sec, page, "Badge", e); }
        if (badge > 0)
        {
            var t = BadgeText(sec, badge);
            var (_, bh) = ui.MeasureStyledText(t, GameTextStyle.UiSecondary, 18);
            Text(ui, x + w - 24 * s, cy - bh / 2, t, GameTextStyle.UiSecondary, 18, UiToken.Warn, TextAlign.Right);
        }
        if (clicked && interactive)
        {
            if (sec == Nav.Section)
            {
                Nav.Go(sec);  // chosen again: the page may go back to its root (Settings' directory)
                UiGameLook.PlaySound(UiSound.Confirm);
            }
            else Go(sec, now);
        }
        return (hovered, focused);
    }

    private static readonly int[] BadgeShown = new int[ShellNav.Count];
    private static readonly string?[] BadgeTexts = new string?[ShellNav.Count];

    // A rail entry's number as text, made again only when it changes (not a string a frame).
    private static string BadgeText(ShellSection sec, int n)
    {
        var i = (int)sec;
        if (BadgeTexts[i] is not { } text || BadgeShown[i] != n)
        {
            BadgeShown[i] = n;
            BadgeTexts[i] = text = n > 99 ? "99+" : n.ToString(System.Globalization.CultureInfo.CurrentCulture);
        }
        return text;
    }

    private static string? _profileLine;
    private static string _profileShown = "";

    // The active profile at the rail's foot (the catalog's profile line, its "Profile: " words taken off).
    private static void Profile(UiDraw ui, float x0, float x1, float bottom, float s)
    {
        var line = ModCatalog.Snapshot(TimeSpan.FromSeconds(2)).Profile;
        if (string.IsNullOrEmpty(line)) return;
        if (!ReferenceEquals(line, _profileLine))
        {
            _profileLine = line;
            var template = KilnText.T("catalog.profile.name", ("name", "\u0001"));  // the words around the name
            var cut = template.IndexOf('\u0001');
            _profileShown = cut > 0 && line.StartsWith(template[..cut], StringComparison.Ordinal) ? line[cut..] : line;
        }
        var ly = bottom - 90 * s;
        ui.DrawRect(UiLayer.Window, x0 + 22 * s, ly, x1 - 22 * s, ly + 1 * s, C(UiToken.Rule));
        Icon(ui, IconProfile, x0 + 22 * s, ly + 33 * s, 30 * s, C(UiToken.Sub));
        Text(ui, x0 + 66 * s, ly + 18 * s, KilnText.T("shell.rail.profile"), GameTextStyle.UiCaption, 13);
        Text(ui, x0 + 66 * s, ly + 39 * s, _profileShown, GameTextStyle.UiListName, 21, UiToken.Ink);
    }

    // ---- hint bar ----

    private static readonly ShellHintList NoHints = new();

    // Returns whether the Back hint or the Sections hint was clicked.
    private static (bool Back, bool Step) Footer(UiDraw ui, in ShellLayout L, float dy, bool modal, bool interactive)
    {
        var s = L.Scale;
        var r = L.Footer;
        float y0 = r.Y + dy, y1 = r.Bottom + dy, w = ui.Width;
        ui.DrawRect(UiLayer.Window, 0, y0, w, y1, C(UiToken.Bar));
        ui.DrawRect(UiLayer.Window, 0, y0, w, y0 + 1 * s, C(UiToken.Divider, 0.85f));
        var cy = y0 + r.Height / 2;
        Diamond(ui, L.Inset + 3 * s, cy, 6 * s, C(UiToken.Ember));
        var line = KilnText.T("shell.footer");
        var (_, lh) = ui.MeasureStyledText(line, GameTextStyle.UiSecondary, 18);
        Text(ui, L.Inset + 18 * s, cy - lh / 2, line, GameTextStyle.UiSecondary, 18, UiToken.Sub);
        var words = new ShellHintWords(KilnText.T("shell.hints.sections"), KilnText.T("shell.hints.move"), KilnText.T("shell.hints.choose"),
            KilnText.T("shell.hints.back"));
        var bar = Bar;
        ShellHints.ComposeInto(bar, Devices.Device, PageHints, words, modal);  // the same lists every frame
        bool back = false, step = false;
        if (UiWidgets.Available)
        {
            // kiln.ui.widgets' hint bar, right-aligned in the bar's free part: the last device's key caps or glyphs
            ShellHints.ToWidgetsInto(bar, WidgetHints, WidgetOwners);
            ui.PlaceNextWidget(L.Inset + 360 * s, y0, w - L.Inset, y1);
            var hit = ui.HintBar(WidgetHints);
            if (interactive && hit >= 0 && hit < WidgetOwners.Count && WidgetOwners[hit] is var k && k >= 0)
            {
                back = bar[k].Action == ShellHintAction.Back;
                step = bar[k].With == ShellHintAction.Next;
            }
            return (back, step);
        }
        // until kiln.ui.widgets is here: the same bar drawn by the shell.
        // TODO(integration): lane B2's hint_bar (dev32/ui-b2 04f32511) does this layout, the Sections pair, the "+" caps and
        // the arrow caps itself; once it is in the tree this fallback (Hint, HintWidth, Keycap, Glyph) is a duplicate and goes.
        var x = w - L.Inset;
        for (var i = bar.Count - 1; i >= 0; i--)
        {
            var h = bar[i];
            var width = HintWidth(ui, h, s);
            x -= width;
            var clicked = Hint(ui, h, x, cy, s, interactive && (h.Action == ShellHintAction.Back || h.With == ShellHintAction.Next));
            if (clicked && h.Action == ShellHintAction.Back) back = true;
            if (clicked && h.With == ShellHintAction.Next) step = true;
            x -= 26 * s;
        }
        return (back, step);
    }

    private static readonly List<ShellHint> Bar = [];
    private static readonly List<UiHint> WidgetHints = [];
    private static readonly List<int> WidgetOwners = [];

    private static bool Pad => Devices.Device == ShellDevice.Gamepad;

    private static float HintWidth(UiDraw ui, in ShellHint h, float s)
    {
        float glyphs;
        if (Pad) glyphs = (h.With is null ? 38 : 38 * 2 + 3) * s;
        else
        {
            glyphs = 0;
            var caps = h.Caps;
            foreach (var cap in caps) glyphs += CapWidth(ui, cap, s);
            glyphs += Math.Max(0, caps.Length - 1) * 3 * s;
        }
        return glyphs + 8 * s + ui.MeasureStyledText(h.Label, GameTextStyle.UiControl, 21).Width;
    }

    private static float CapWidth(UiDraw ui, string cap, float s) =>
        Math.Max(27 * s, ui.MeasureStyledText(cap, GameTextStyle.UiKeycap).Width + 12 * s);

    // One hint at x (its left edge), centred on cy; a click target when `clickable`. True when clicked.
    private static bool Hint(UiDraw ui, in ShellHint h, float x, float cy, float s, bool clickable)
    {
        var x0 = x;
        var ink = h.Disabled ? 0.48f : 1f;
        if (Pad)
        {
            Glyph(ui, h.Action, x, cy, s, ink);
            x += 38 * s;
            if (h.With is { } with)
            {
                x += 3 * s;
                Glyph(ui, with, x, cy, s, ink);
                x += 38 * s;
            }
        }
        else
        {
            var caps = h.Caps;
            for (var i = 0; i < caps.Length; i++)
            {
                if (i > 0) x += 3 * s;
                x += Keycap(ui, caps[i], x, cy, s, ink);
            }
        }
        x += 8 * s;
        var (lw, lh) = ui.MeasureStyledText(h.Label, GameTextStyle.UiControl, 21);
        Text(ui, x, cy - lh / 2, h.Label, GameTextStyle.UiControl, 21, h.Disabled ? UiToken.Muted : UiToken.Ink);
        if (!clickable) return false;
        var c = ui.Cursor;
        ui.SetCursor(x0 - 6 * s - c.WindowX, cy - 22 * s - c.WindowY);
        var clear = Color.Black.WithAlpha(0);
        using (ui.PushColor(UiColorSlot.Header, clear))
        using (ui.PushColor(UiColorSlot.HeaderHovered, C(UiToken.Hover, 0.6f)))
        using (ui.PushColor(UiColorSlot.HeaderActive, C(UiToken.Selected, 0.6f)))
            return ui.Selectable("##kiln.shell.hint." + (uint)h.Action, false, x + lw - x0 + 12 * s, 44 * s, UiSelectableFlags.AllowOverlap);
    }

    // A keyboard key cap: the cream cap with its darker lower edge (style.css kbd). Returns its width.
    private static float Keycap(UiDraw ui, string cap, float x, float cy, float s, float ink)
    {
        var w = CapWidth(ui, cap, s);
        float h = 23 * s, y = cy - h / 2, rad = _t.Metric(UiMetric.KeycapRadius) * s;
        ui.DrawRect(UiLayer.Window, x, y, x + w, y + h, C(UiToken.KeycapShade, ink), rad);
        ui.DrawRect(UiLayer.Window, x, y, x + w, y + h - 2 * s, C(UiToken.Keycap, ink), rad);
        if (cap is "\u2191" or "\u2193")
        {
            // the game's font has no arrows: the game's triangle mask, pointing up or down, in the legend's ink
            var tri = UiGameLook.Art(UiArt.Triangle);
            float a = 9 * s, ax = x + (w - a) / 2, ay = y + (h - 2 * s - a) / 2;
            if (tri is { State: UiArtState.Ready } &&
                ui.NineSlice(tri, ax, ay, ax + a, ay + a, C(UiToken.KeycapInk, ink), UiLayer.Window, cap == "\u2193" ? FlippedY : Stretched))
                return w;
            var up = cap == "\u2191";  // flat: a stepped triangle of three bars
            for (var i = 0; i < 3; i++)
            {
                var row = up ? i : 2 - i;
                float half = (1 + row) * 1.5f * s, by = ay + i * 3 * s;
                ui.DrawRect(UiLayer.Window, x + w / 2 - half, by, x + w / 2 + half, by + 3 * s, C(UiToken.KeycapInk, ink));
            }
            return w;
        }
        var (tw, th) = ui.MeasureStyledText(cap, GameTextStyle.UiKeycap);
        Text(ui, x + (w - tw) / 2, y + (h - 2 * s - th) / 2, cap, GameTextStyle.UiKeycap);
        return w;
    }

    private static readonly UiNineSliceOptions FlippedY = new() { Stretch = true, FlipY = true };

    // A controller glyph from the game's own input art for the family in use; a key cap with its letters where it is missing.
    private static void Glyph(UiDraw ui, ShellHintAction a, float x, float cy, float s, float ink)
    {
        var field = a switch
        {
            ShellHintAction.Confirm => "faceBottom",
            ShellHintAction.Back => "faceRight",
            ShellHintAction.Alt => "faceLeft",
            ShellHintAction.Search => "faceTop",
            ShellHintAction.Prev => "shoulderLeftUpper",
            ShellHintAction.Next => "shoulderRightUpper",
            ShellHintAction.Move => "dpad",
            ShellHintAction.Scroll => "rightStick",
            _ => null,
        };
        var size = 38 * s;
        if (field is not null && UiGameLook.ArtAt("inputAssets.gamepadButtons." + _glyphs + "." + field) is { State: UiArtState.Ready } art &&
            ui.NineSlice(art, x, cy - size / 2, x + size, cy + size / 2, Color.White.WithAlpha((byte)(255 * ink * _alpha)), UiLayer.Window, Stretched))
            return;
        var legend = a switch
        {
            ShellHintAction.Confirm => "A", ShellHintAction.Back => "B", ShellHintAction.Alt => "X", ShellHintAction.Search => "Y",
            ShellHintAction.Prev => "LB", ShellHintAction.Next => "RB", ShellHintAction.Lt => "LT", ShellHintAction.Rt => "RT",
            ShellHintAction.Move => "+", ShellHintAction.Scroll => "R", ShellHintAction.Menu => "≡", _ => "□",
        };
        var w = CapWidth(ui, legend, s);
        Keycap(ui, legend, x + (size - w) / 2, cy, s, ink);
    }
}
