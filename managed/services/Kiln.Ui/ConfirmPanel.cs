// SPDX-License-Identifier: MIT
// Kiln's own confirmation (the in-game UI redesign, 0.2.0-dev.32.2; lane C5; out/ui-foundation/PLAN.md section 5.2; DESIGN.md
// "Buttons" and "Motion and sound"; plate 11): a scrim over the shell, the framed panel with Kiln's mark and a caption, the
// crest, the question's title and words, then the safe choice (focused when it appears) and the action (the red stone for a
// destructive one, the gold-trimmed stone for a main one). Drawn with the widget set inside Kiln's surfaces, where the game's
// own dialog would be hidden under the overlay: the shell (KilnShell's ShellModal hook) and a full-screen Kiln screen
// (UiEngine calls Frame after the screens). Enter / A take the focused choice, Esc / B / the close box / the Back hint the
// safe one; while it is up nothing behind it takes input (its window covers the shell and keeps the focus).
//
// For the other page lanes (C2 Mods, C3 Settings): ONE helper asks a question in the shell.
//
//     internal static ConfirmRequest? ConfirmPanel.Ask(ConfirmQuestion question, Action<bool> answered)
//
//   answered(true): the player chose the action; answered(false): the safe choice, Esc / B, the close box, or the shell closed
//   while it was up. Called exactly once, on the render thread, after the page drew (from the panel's own drawing or the
//   shell's Back, never inside the page's Draw); null when no Kiln surface is open (then nothing is asked and answered is
//   never called). Kiln's own question is shown before the mods' waiting ones (the player's own click). The returned
//   request's Withdraw() takes the question away without an answer (the page that asked went away).
//   Ready-made questions (Kiln's own words, localized): ConfirmQuestion.ResetSettings(ownerName),
//   ConfirmQuestion.DisableMod(modName), ConfirmQuestion.RemoveMod(modName); or new ConfirmQuestion(title, body, safe, act, tone).
//   Example (Settings "Reset to defaults"):
//     if (ui.ActionButton(KilnText.T(...), UiButtonKind.Secondary))
//         ConfirmPanel.Ask(ConfirmQuestion.ResetSettings(owner.Name), reset => { if (reset) ResetOwner(owner); });
//
// For Ui.Confirm (UiConfirm.cs, work-69's; its routing branch: out/ui-c5/uiconfirm-routing.patch): TryPresent(request) hands
// a mod's question to this panel when a Kiln surface is open at that moment, else returns false and the caller asks the
// game's dialog. One presenter per request, decided once; a request handed here is answered here exactly once. At most
// MaxWaiting mods' questions wait (the one shown not counted), as kiln.ui.confirm: one more throws InvalidOperationException.
// While a question is held here kiln.ui keeps building frames (Demand), so the surface closing always answers it.
// Threads: Ask, TryPresent, SurfaceOpen, Demand and ConfirmRequest.Withdraw on any thread; KeyBack on the window thread; the
// rest on the render thread.
#pragma warning disable KILNX033 // the redesign's own use of its experimental surface (widgets, tokens, art, styled text)

namespace Kiln;

/// <summary>What the action of a confirmation is (which stone it gets).</summary>
internal enum ConfirmTone
{
    /// <summary>A destructive action (Reset, Remove): the red stone, the crest above the title.</summary>
    Destructive = 0,
    /// <summary>A main, non-destructive action: the gold-trimmed stone.</summary>
    Main = 1,
    /// <summary>Neither: both choices are plain stones.</summary>
    Plain = 2,
}

/// <summary>A confirmation's words: <paramref name="Title"/> (the question), <paramref name="Body"/> (what happens),
/// <paramref name="Safe"/> (the safe choice: the answer false), <paramref name="Act"/> (the action: the answer true). Player
/// words only: no ids. <paramref name="Kicker"/>: the caption beside Kiln's mark (null: "Confirm changes").</summary>
internal sealed record ConfirmQuestion(string Title, string Body, string Safe, string Act, ConfirmTone Tone = ConfirmTone.Destructive,
    string? Kicker = null)
{
    /// <summary>Settings' "Reset to defaults" for an owner (plate 11's words).</summary>
    public static ConfirmQuestion ResetSettings(string ownerName) => new(
        KilnText.T("shell.confirm.reset.title", ("owner", ownerName)), KilnText.T("shell.confirm.reset.body", ("owner", ownerName)),
        KilnText.T("shell.confirm.reset.safe"), KilnText.T("shell.confirm.reset.act"));

    /// <summary>Mods: turning a mod off.</summary>
    public static ConfirmQuestion DisableMod(string modName) => new(
        KilnText.T("shell.confirm.disable.title", ("mod", modName)), KilnText.T("shell.confirm.disable.body", ("mod", modName)),
        KilnText.T("shell.confirm.disable.safe"), KilnText.T("shell.confirm.disable.act"));

    /// <summary>Mods: removing a mod from the profile.</summary>
    public static ConfirmQuestion RemoveMod(string modName) => new(
        KilnText.T("shell.confirm.remove.title", ("mod", modName)), KilnText.T("shell.confirm.remove.body", ("mod", modName)),
        KilnText.T("shell.confirm.remove.safe"), KilnText.T("shell.confirm.remove.act"));

    /// <summary>A mod's question from Ui.Confirm: <paramref name="yes"/> is the action, <paramref name="no"/> the safe choice;
    /// the caption names the mod when it has a display name.</summary>
    public static ConfirmQuestion FromMod(string title, string body, string yes, string no, string? modName) => new(
        title, body, no, yes, ConfirmTone.Destructive,
        string.IsNullOrWhiteSpace(modName) ? KilnText.T("shell.confirm.question") : KilnText.T("shell.confirm.question_from", ("mod", modName)));
}

/// <summary>One question handed to <see cref="ConfirmPanel"/>: answered once, or withdrawn.</summary>
internal sealed class ConfirmRequest
{
    private const int Waiting = 0, Answered = 1, Withdrawn = 2;
    private readonly Action<bool> _answered;
    private int _state;

    public ConfirmRequest(ConfirmQuestion question, Action<bool> answered)
    {
        ArgumentNullException.ThrowIfNull(question);
        ArgumentNullException.ThrowIfNull(answered);
        Question = question;
        _answered = answered;
    }

    /// <summary>The words.</summary>
    public ConfirmQuestion Question { get; }

    /// <summary>Answered or withdrawn.</summary>
    public bool Done => Volatile.Read(ref _state) != Waiting;

    /// <summary>Takes the question away without an answer. False when it was answered (or withdrawn) first: an answer that
    /// came first wins. Any thread.</summary>
    public bool Withdraw() => Interlocked.CompareExchange(ref _state, Withdrawn, Waiting) == Waiting;

    /// <summary>The player's answer (true: the action). Delivered once; false when it was answered or withdrawn before.</summary>
    internal bool Answer(bool act)
    {
        if (Interlocked.CompareExchange(ref _state, Answered, Waiting) != Waiting) return false;
        try { _answered(act); }
        catch (Exception e) { UiEngine.Log(LogLevel.Error, "a confirmation's answer threw: " + e); }
        return true;
    }
}

/// <summary>Which Kiln surface shows the confirmation.</summary>
internal enum ConfirmHost
{
    /// <summary>No Kiln surface: questions go to the game's dialog.</summary>
    None = 0,
    /// <summary>The Kiln menu (KilnShell): drawn by its modal layer.</summary>
    Shell = 1,
    /// <summary>A full-screen Kiln screen: drawn over the screens.</summary>
    Screens = 2,
}

/// <summary>The redesign's confirmation (plate 11) and the presenter seam of <c>Ui.Confirm</c>.</summary>
internal static class ConfirmPanel
{
    /// <summary>The most mods' questions that wait here (the one shown not counted), every mod together: kiln.ui.confirm's
    /// KILN_UI_CONFIRM_WAITING, so a question refused there is refused here too.</summary>
    internal const int MaxWaiting = 64;

    private static readonly object Lock = new();
    private static readonly Queue<ConfirmRequest> Own = new();      // Kiln's own (Ask): the player's own click, shown first
    private static readonly Queue<ConfirmRequest> Waiting = new();  // the mods' (TryPresent), in order
    private static ConfirmRequest? _current;    // written under Lock; the render thread's
    private static volatile ConfirmHost _host;  // written under Lock by the render thread
    private static volatile bool _shellOpen;    // Kiln's shell is open (maybe under a full-screen screen): its Back answers
    private static volatile bool _showing;      // a question is on screen (the window thread's view)
    private static volatile bool _demand;       // a question is held here (kiln.ui's frame demand); written under Lock
    private static int _shown;                  // questions shown: the current one's number (0: none yet); alternates the
                                                // window, so each one appears (default focus)
    private static int _backFor;                // the number of the question Escape was pressed over (window thread), 0: none
    private static bool _scrolls;               // the current question's words scroll (the Scroll hint)
    private static bool _fresh;                 // the current question's first frame (its words start at the top)

    /// <summary>A Kiln surface that shows confirmations is open: <c>Ui.Confirm</c> goes to this panel now. Any thread.</summary>
    internal static bool SurfaceOpen => _host != ConfirmHost.None;

    /// <summary>The surface showing confirmations (tests, the drawing).</summary>
    internal static ConfirmHost Host => _host;

    /// <summary>1 while a question waits or shows here (UiEngine.Recount: kiln.ui keeps building frames, so a surface that
    /// closes with nothing else on screen still has a frame that answers it), else 0. Any thread.</summary>
    internal static uint Demand => _demand ? 1u : 0u;

    /// <summary>Hands <paramref name="request"/> to this panel when a Kiln surface is open now; it is then answered here exactly
    /// once (the shell closing first answers it with the safe choice) unless it is withdrawn. False: no Kiln surface (or the
    /// request is already withdrawn), the caller presents it (the game's dialog); nothing of it stays here. Any thread.</summary>
    /// <exception cref="InvalidOperationException"><see cref="MaxWaiting"/> questions wait already (nothing of it stays here).</exception>
    internal static bool TryPresent(ConfirmRequest request) => Present(request, own: false) ?? throw new InvalidOperationException(
        $"Ui.Confirm refused: {MaxWaiting} questions wait already in Kiln's confirmation");

    /// <summary>Kiln's own question in the shell (the helper of the page lanes; the file's header), shown before the mods'
    /// waiting questions. Null when no Kiln surface is open (or, never in practice, MaxWaiting of Kiln's own wait): nothing
    /// is asked. Any thread.</summary>
    internal static ConfirmRequest? Ask(ConfirmQuestion question, Action<bool> answered)
    {
        var r = new ConfirmRequest(question, answered);
        return Present(r, own: true) == true ? r : null;
    }

    // true: queued here; false: no surface (or withdrawn); null: full
    private static bool? Present(ConfirmRequest request, bool own)
    {
        ArgumentNullException.ThrowIfNull(request);
        PresentingForTests?.Invoke(request);
        bool changed;
        lock (Lock)
        {
            if (_host == ConfirmHost.None || request.Done) return false;
            var q = own ? Own : Waiting;
            if (q.Count >= MaxWaiting) Compact(q);
            if (q.Count >= MaxWaiting) return null;
            q.Enqueue(request);
            changed = SetDemandLocked();
        }
        if (changed) UiEngine.Recount();
        return true;
    }

    /// <summary>Tests: runs at the start of every hand-over (a race with unload, withdrawal or the surface closing).</summary>
    internal static Action<ConfirmRequest>? PresentingForTests;

    // withdrawn questions hold no place
    private static void Compact(Queue<ConfirmRequest> q)
    {
        for (var n = q.Count; n > 0; n--)
        {
            var r = q.Dequeue();
            if (!r.Done) q.Enqueue(r);
        }
    }

    // under Lock: true when the demand changed (the caller recounts after the lock)
    private static bool SetDemandLocked()
    {
        var held = _current is not null || Own.Count > 0 || Waiting.Count > 0;
        if (held == _demand) return false;
        _demand = held;
        return true;
    }

    private static void SyncDemand()
    {
        bool changed;
        lock (Lock) changed = SetDemandLocked();
        if (changed) UiEngine.Recount();
    }

    /// <summary>The render thread's view of the Kiln surfaces this frame (<paramref name="shellOpen"/>: Kiln's shell is open,
    /// also under a full-screen screen, so its Back answers). When none is open any more, every question waiting or shown is
    /// answered with the safe choice (as the game's dialog's back / close answers).</summary>
    internal static void Observe(ConfirmHost host, bool shellOpen = false)
    {
        List<ConfirmRequest>? gone = null;
        lock (Lock)
        {
            _host = host;
            _shellOpen = host == ConfirmHost.Shell || (shellOpen && host != ConfirmHost.None);
            if (host == ConfirmHost.None)
            {
                if (_current is { } c) (gone ??= []).Add(c);
                _current = null;
                while (Own.TryDequeue(out var r)) (gone ??= []).Add(r);
                while (Waiting.TryDequeue(out var r)) (gone ??= []).Add(r);
                _showing = false;
            }
        }
        if (gone is null) return;
        foreach (var r in gone) r.Answer(false);
        SyncDemand();
    }

    /// <summary>The question shown now (render thread): the current one, else the next one not withdrawn (Kiln's own first).</summary>
    internal static ConfirmRequest? Current
    {
        get
        {
            if (_current is { Done: false } c)
            {
                _showing = true;
                return c;
            }
            ConfirmRequest? next = null;
            lock (Lock)
            {
                while (next is null && (Own.TryDequeue(out var r) || Waiting.TryDequeue(out r)))
                    if (!r.Done) next = r;
                _current = next;
                if (next is not null)
                {
                    Interlocked.Increment(ref _shown);
                    _scrolls = false;
                    _fresh = true;
                }
                _showing = next is not null;
            }
            if (next is not null) UiGameLook.PlaySound(UiSound.Pane);
            return next;
        }
    }

    /// <summary>The shown question's answer from the panel (a choice, Back, the close box). Render thread.</summary>
    internal static void Choose(bool act)
    {
        ConfirmRequest? c;
        lock (Lock)
        {
            c = _current;
            _current = null;
        }
        if (c is null) return;
        _showing = false;
        c.Answer(act);
    }

    /// <summary>Escape on the window thread: true when it is the confirmation's (shown over a full-screen Kiln screen); the
    /// render thread answers that question (and only that one) with the safe choice. (In the shell Esc / B reach the panel
    /// through the shell's Back.)</summary>
    internal static bool KeyBack()
    {
        if (_host != ConfirmHost.Screens || !_showing) return false;
        Volatile.Write(ref _backFor, Volatile.Read(ref _shown));
        return true;
    }

    /// <summary>True once when <see cref="KeyBack"/> took an Escape over the question shown now (render thread): a press over
    /// a question since answered or withdrawn never answers the next one.</summary>
    internal static bool TakeBack()
    {
        var b = Interlocked.Exchange(ref _backFor, 0);
        return b != 0 && b == Volatile.Read(ref _shown) && _current is not null;
    }

    /// <summary>Back over a full-screen screen this frame: an Escape <see cref="KeyBack"/> took, or the pad's B unless the
    /// shell is open (then the shell's Back has B and gives it to <see cref="ShellLayer.Back"/>: one press, one answer).</summary>
    internal static bool ScreenBack(bool padB) => TakeBack() | (padB && !_shellOpen);

    /// <summary>The buttons of a question, left to right: the safe choice first, focused when it appears; the action in its
    /// tone's stone.</summary>
    internal static (string Label, UiButtonKind Kind, bool Act, bool DefaultFocus)[] Buttons(ConfirmQuestion q) =>
    [
        (q.Safe, UiButtonKind.Secondary, false, true),
        (q.Act, q.Tone switch { ConfirmTone.Destructive => UiButtonKind.Destructive, ConfirmTone.Main => UiButtonKind.Primary, _ => UiButtonKind.Secondary },
            true, false),
    ];

    /// <summary>The height of the words' view (units) for words <paramref name="wordsH"/> tall in a panel that would be
    /// <paramref name="panelH"/> tall with <paramref name="maxH"/> room: the whole words, or less (they scroll; at least
    /// <paramref name="minView"/>).</summary>
    internal static (float View, bool Scrolls) WordsView(float wordsH, float panelH, float maxH, float minView = 80)
    {
        if (panelH <= maxH) return (wordsH, false);
        var view = Math.Max(Math.Min(minView, wordsH), wordsH - (panelH - maxH));
        return (view, view < wordsH);
    }

    /// <summary>Tests: nothing waiting or shown, no surface.</summary>
    internal static void ResetForTests()
    {
        lock (Lock)
        {
            Own.Clear();
            Waiting.Clear();
            _current = null;
            _host = ConfirmHost.None;
            _shellOpen = _demand = false;
        }
        _showing = _scrolls = _fresh = false;
        _shown = _backFor = 0;
        _laid = null;
        PresentingForTests = null;
    }

    /// <summary>Tests: the number of questions waiting (not yet shown).</summary>
    internal static int WaitingForTests { get { lock (Lock) return Own.Count + Waiting.Count; } }

    // ---- the render thread: the hosts ----

    /// <summary>UiEngine, every frame after the screens: which surface is open (answers what waits when none is), and the
    /// panel over a full-screen Kiln screen.</summary>
    internal static void Frame(UiDraw ui)
    {
        try
        {
            var screens = false;
            foreach (var s in UiEngine.OpenScreens()) screens |= s.Options.FullScreen;
            var shell = KilnShell.Usable(ui) && KilnShell.Nav.IsOpen;
            Observe(screens ? ConfirmHost.Screens : shell ? ConfirmHost.Shell : ConfirmHost.None, shell);
            if (!screens || Current is not { } r) return;
            var s0 = ShellLayout.Fit(ui.Width, ui.Height, UiGameLook.Scale.Scale);
            ui.PushStyleRaw(UiStyle.Player);
            try
            {
                using var pad = ui.PushVar(UiStyleVar.WindowPadding, 0, 0);
                using var border = ui.PushVar(UiStyleVar.WindowBorderSize, 0);
                if (ScreenBack(ui.KeyPressed(UiKey.GamepadB)))
                {
                    UiGameLook.PlaySound(UiSound.Back);
                    Choose(false);
                    return;
                }
                Draw(ui, r, s0, ui.Height, hintBar: true);
            }
            finally { ui.PopStyleRaw(); }
        }
        catch (Exception e)
        {
            UiEngine.Log(LogLevel.Error, "the confirmation failed: " + e.Message);
            Choose(false);  // never a question nobody can answer
        }
        finally
        {
            SyncDemand();  // nothing held any more: kiln.ui may stop building frames
        }
    }

    /// <summary>The shell's modal layer (KilnShell's ShellModal hook). Active whenever the shell is open and a question is
    /// shown, also while a full-screen screen over the shell draws it (then this layer draws nothing but still takes the
    /// shell's Back, so one Esc / B answers the question and never also unwinds or closes the shell).</summary>
    internal sealed class ShellLayer : IShellModal
    {
        public bool Active => _shellOpen && _host != ConfirmHost.None && Current is not null;

        public void Draw(UiDraw ui, ShellPageContext ctx)
        {
            if (_host != ConfirmHost.Shell || Current is not { } r) return;  // over a full-screen screen: Frame draws it
            // the scrim and the panel cover everything but the hint bar (its Back hint answers through the shell's Back)
            var footer = ShellLayout.Compute(ui.Width, ui.Height, UiGameLook.Scale.Scale, UiGameLook.Tokens).Footer;
            ConfirmPanel.Draw(ui, r, ctx.Scale, footer.Y, hintBar: false);
        }

        public bool Back()
        {
            if (Current is null) return false;
            Choose(false);
            return true;
        }

        public void Hints(ShellHintList hints)
        {
            // the shell adds Choose and Back after these (ShellHints.Compose)
            if (_scrolls) hints.Add(ShellHintAction.Scroll, KilnText.T("shell.hints.scroll"));
        }
    }

    // ---- drawing (UI units at s pixels each; DESIGN.md / the mock's .dialog: 635 wide, 24 / 38 / 32 padding) ----

    private const float PanelW = 635, PadX = 38, PadTop = 24, PadBottom = 32, HeadH = 34, CrestGap = 14, CrestH = 64, CrestIcon = 53;
    private const float TitleGap = 22, TitleSize = 38, BodyGap = 12, BodySize = 23, ActionsGap = 24, ActionsPad = 19, ButtonH = 52;
    private const float ButtonMinW = 170, ButtonPadX = 30, ButtonGap = 12, Margin = 40;

    private const uint WindowFlags = ImGuiFlags.NoTitleBar | ImGuiFlags.NoResize | ImGuiFlags.NoMove | ImGuiFlags.NoScrollbar |
        ImGuiFlags.NoScrollWithMouse | ImGuiFlags.NoCollapse | ImGuiFlags.NoBackground | ImGuiFlags.NoSavedSettings;
    private static readonly UiNineSliceOptions Stretched = new() { Stretch = true };
    private static readonly List<UiHint> HintsBuffer = [];

    private static void Draw(UiDraw ui, ConfirmRequest r, float s, float areaH, bool hintBar)
    {
        var t = UiGameLook.Tokens;
        float w = ui.Width;
        ui.NextWindowPos(0, 0, 1);
        ui.NextWindowSize(w, areaH, 1);
        ui.FocusNextWindow();  // the page behind takes no input while the question is up
        var began = ui.BeginWindowNoClose((_shown & 1) == 0 ? "###kiln.confirm.a" : "###kiln.confirm.b", WindowFlags);
        try
        {
            if (!began) return;
            ui.DrawRect(UiLayer.Window, 0, 0, w, areaH, t[UiToken.Scrim]);
            Panel(ui, r.Question, s, w, areaH, t);
            if (hintBar) HintBar(ui, s, areaH);
        }
        finally
        {
            ui.EndWindow();
        }
    }

    private static void Panel(UiDraw ui, ConfirmQuestion q, float s, float w, float areaH, UiTokens t)
    {
        var pw = Math.Min(PanelW, w / s - 2 * Margin);
        var innerW = (pw - 2 * PadX) * s;
        var crest = q.Tone == ConfirmTone.Destructive;
        // the words, wrapped to the panel (once per question and size: a 4096-byte text is hundreds of measurements)
        var titleLh = LineHeight(ui, GameTextStyle.UiWindowTitle, TitleSize, 1.1f);
        var bodyLh = LineHeight(ui, GameTextStyle.UiBody, BodySize, 1.39f);
        var laid = LayOut(ui, q, innerW, s, titleLh, bodyLh);
        var (titleLines, bodyLines) = (laid.Title, laid.Body);
        var titleH = titleLines.Count * titleLh;
        var bodyH = bodyLines.Count * bodyLh;
        var wordsH = titleH + (bodyLines.Count > 0 ? BodyGap * s + bodyH : 0);
        // the buttons: side by side when they fit, else one under the other
        var buttons = Buttons(q);
        var bw = laid.ButtonWidths;
        var rowW = bw.Sum() + ButtonGap * s * (bw.Length - 1);
        var stacked = rowW > innerW;
        var buttonsH = stacked ? buttons.Length * ButtonH * s + (buttons.Length - 1) * ButtonGap * s : ButtonH * s;
        var fixedH = (PadTop + HeadH + (crest ? CrestGap + CrestH : 0) + TitleGap + ActionsGap + 1 + ActionsPad + PadBottom) * s + buttonsH;
        var maxH = areaH - 2 * Margin * s;
        var (view, scrolls) = WordsView(wordsH, fixedH + wordsH, maxH, 80 * s);
        _scrolls = scrolls;
        var ph = fixedH + view;
        float x0 = MathF.Round((w - pw * s) / 2), y0 = MathF.Round(Math.Max(Margin * s, (areaH - ph) / 2));
        float x1 = x0 + pw * s, y1 = y0 + ph;
        PanelBack(ui, x0, y0, x1, y1, s, t);
        var lx = x0 + PadX * s;
        var y = y0 + PadTop * s;
        // the head: Kiln's mark, the caption (cut to the room before the close box), the close box
        Mark(ui, lx, y + 4 * s, 26 * s);
        var kicker = laid.Kicker;
        var (_, kh) = ui.MeasureStyledText(kicker, GameTextStyle.UiCaption, 14);
        ui.StyledText(lx + 37 * s, y + (HeadH * s - kh) / 2, kicker, GameTextStyle.UiCaption, 14);
        if (CloseBox(ui, x1 - PadX * s - HeadH * s, y, HeadH * s, s, t))
        {
            UiGameLook.PlaySound(UiSound.Back);
            Choose(false);
            return;
        }
        y += HeadH * s;
        if (crest)
        {
            y += CrestGap * s;
            Crest(ui, lx, y, x1 - PadX * s, CrestH * s, s, t);
            y += CrestH * s;
        }
        y += TitleGap * s;
        // the words: in a scrolling region when they do not fit
        if (scrolls)
        {
            var c = ui.Cursor;
            ui.SetCursor(lx - c.WindowX, y - c.WindowY);
            if (ui.BeginChild("##kiln.confirm.words", innerW, view, UiChildFlags.None, UiWindowFlags.NoBackground))
            {
                if (_fresh) ui.ScrollHere(0);  // a new question's words start at the top (the window may be reused)
                var cc = ui.Cursor;
                Words(ui, cc.ScreenX, cc.ScreenY, titleLines, titleLh, bodyLines, bodyLh, s);
                ui.Space(innerW, wordsH);
            }
            ui.EndChild();
        }
        else Words(ui, lx, y, titleLines, titleLh, bodyLines, bodyLh, s);
        _fresh = false;
        y += view + ActionsGap * s;
        ui.DrawRect(UiLayer.Window, lx, y, x1 - PadX * s, y + 1 * s, t[UiToken.Rule]);
        y += (1 + ActionsPad) * s;
        // the choices, right-aligned (the safe one first, focused when the question appears)
        var bx = x1 - PadX * s - (stacked ? innerW : rowW);
        for (var i = 0; i < buttons.Length; i++)
        {
            var (label, kind, act, focus) = buttons[i];
            var width = stacked ? innerW : bw[i];
            if (Button(ui, act ? "kiln.confirm.act" : "kiln.confirm.safe", label, kind, focus, bx, y, width, ButtonH * s, s))
            {
                Choose(act);
                return;
            }
            if (stacked) y += (ButtonH + ButtonGap) * s;
            else bx += width + ButtonGap * s;
        }
    }

    private static void Words(UiDraw ui, float x, float y, List<string> title, float titleLh, List<string> body, float bodyLh, float s)
    {
        foreach (var line in title)
        {
            ui.StyledText(x, y, line, GameTextStyle.UiWindowTitle, TitleSize);
            y += titleLh;
        }
        if (body.Count == 0) return;
        y += BodyGap * s;
        foreach (var line in body)
        {
            ui.StyledText(x, y, line, GameTextStyle.UiBody, BodySize);
            y += bodyLh;
        }
    }

    private static List<string> Wrap(UiDraw ui, string text, GameTextStyle style, float size, float width)
    {
        if (string.IsNullOrEmpty(text)) return [];
        var lines = text.Replace("\r\n", "\n", StringComparison.Ordinal).Split('\n');
        return UiTooltipWrap.Wrap(lines, width, x => ui.MeasureStyledText(x, style, size).Width);
    }

    private sealed record Laid(ConfirmQuestion Question, float Width, float Scale, float TitleLh, float BodyLh, List<string> Title,
        List<string> Body, string Kicker, float[] ButtonWidths);

    private static Laid? _laid;  // render thread

    // The question's measured words for a panel innerW pixels wide at s pixels per unit (the line heights stand for the
    // player's text scale): made again only when one of them changes.
    private static Laid LayOut(UiDraw ui, ConfirmQuestion q, float innerW, float s, float titleLh, float bodyLh)
    {
        if (_laid is { } l && ReferenceEquals(l.Question, q) && l.Width == innerW && l.Scale == s && l.TitleLh == titleLh && l.BodyLh == bodyLh)
            return l;
        var buttons = Buttons(q);
        var bw = new float[buttons.Length];
        for (var i = 0; i < buttons.Length; i++)
            bw[i] = Math.Max(ButtonMinW * s, ui.MeasureStyledText(buttons[i].Label, GameTextStyle.UiButton).Width + 2 * ButtonPadX * s);
        // the caption: right of the mark (37 units), left of the close box with a gap
        var kicker = Fit(q.Kicker ?? KilnText.T("shell.confirm.kicker"), innerW - (37 + HeadH + 12) * s,
            x => ui.MeasureStyledText(x, GameTextStyle.UiCaption, 14).Width);
        return _laid = new Laid(q, innerW, s, titleLh, bodyLh, Wrap(ui, q.Title, GameTextStyle.UiWindowTitle, TitleSize, innerW),
            Wrap(ui, q.Body, GameTextStyle.UiBody, BodySize, innerW), kicker, bw);
    }

    /// <summary><paramref name="text"/> as it fits in <paramref name="width"/> by <paramref name="measure"/>: whole, or cut
    /// between text elements with "..." after it (one line: the caption naming a mod).</summary>
    internal static string Fit(string text, float width, Func<string, float> measure)
    {
        if (text.Length == 0 || measure(text) <= width) return text;
        const string More = "...";
        var starts = System.Globalization.StringInfo.ParseCombiningCharacters(text);
        int lo = 0, hi = starts.Length - 1;  // text elements kept
        while (lo < hi)
        {
            var mid = (lo + hi + 1) / 2;
            if (measure(text[..starts[mid]].TrimEnd() + More) <= width) lo = mid;
            else hi = mid - 1;
        }
        return text[..starts[lo]].TrimEnd() + More;
    }

    private static float LineHeight(UiDraw ui, GameTextStyle style, float size, float leading)
    {
        var (_, h) = ui.MeasureStyledText("Ag", style, size);
        return h > 0 ? h * leading : size * leading * UiGameLook.Scale.Scale;
    }

    /// <summary>A label for Dear ImGui's own button (an older kiln.ui without the widget set), whose "##" starts the hidden id
    /// part: every "##" in the question's own words gets a zero-width space between the two marks (odd runs too).</summary>
    internal static string VisibleText(string label)
    {
        while (label.Contains("##", StringComparison.Ordinal)) label = label.Replace("##", "#\u200B#", StringComparison.Ordinal);
        return label;
    }

    // One choice: `id` names it (stable for focus), `label` is the question's own words, shown exactly as written.
    private static bool Button(UiDraw ui, string id, string label, UiButtonKind kind, bool focus, float x, float y, float w, float h, float s)
    {
        if (UiWidgets.Available)
        {
            ui.PlaceNextWidget(x, y, x + w, y + h);
            return ActionButton(id, label, kind, new UiWidgetOptions { DefaultFocus = focus, Width = w / s });
        }
        // an older kiln.ui without the widget set: Dear ImGui's button
        var c = ui.Cursor;
        ui.SetCursor(x - c.WindowX, y - c.WindowY);
        var clicked = ui.Button(VisibleText(label) + "###" + id, w, h);
        if (focus) ui.DefaultFocus();
        return clicked;
    }

    /// <summary>The widget set's button with its id and its words apart (UiDraw.ActionButton takes both from one label, where a
    /// mod's "##" would cut the words): true when clicked.</summary>
    internal static unsafe bool ActionButton(string id, string label, UiButtonKind kind, in UiWidgetOptions options)
    {
        var w = WidgetsNative.T;
        if (w == null) return false;
        var r = w->Button(Utf8.Of(id), Utf8.Of(label), (uint)kind, options.Width, options.Flags, Utf8.Of(options.Error));
        return (r & WidgetsNative.Clicked) != 0;
    }

    private static bool CloseBox(UiDraw ui, float x, float y, float size, float s, UiTokens t)
    {
        var c = ui.Cursor;
        ui.SetCursor(x - c.WindowX, y - c.WindowY);
        var clear = Color.Black.WithAlpha(0);
        bool clicked;
        UiItem it;
        using (ui.PushColor(UiColorSlot.Header, clear))
        using (ui.PushColor(UiColorSlot.HeaderHovered, clear))
        using (ui.PushColor(UiColorSlot.HeaderActive, clear))
        {
            clicked = ui.Selectable("##kiln.confirm.close", false, size, size);
            it = ui.LastItem;
        }
        if (it.Hovered) ui.DrawRect(UiLayer.Window, x, y, x + size, y + size, t[UiToken.HoverControl]);
        ui.DrawRect(UiLayer.Window, x, y, x + size, y + size, t[UiToken.Edge], 0, 1 * s);
        var (gw, gh) = ui.MeasureStyledText("×", GameTextStyle.UiControl, 26);
        ui.StyledText(x + (size - gw) / 2, y + (size - gh) / 2, "×", GameTextStyle.UiControl, 26);
        return clicked;
    }

    // The framed reading surface (the game's dialog body and its ornamented frame), or a flat one while the art loads.
    private static void PanelBack(UiDraw ui, float x0, float y0, float x1, float y1, float s, UiTokens t)
    {
        var body = UiGameLook.Art(UiArt.PanelShapeFull);
        if (body is not { State: UiArtState.Ready } || !ui.NineSlice(body, x0, y0, x1, y1, t[UiToken.Panel]))
            ui.DrawRect(UiLayer.Window, x0, y0, x1, y1, t[UiToken.Panel]);
        var frame = UiGameLook.Art(UiArt.FrameFull);
        if (frame is not { State: UiArtState.Ready } || !ui.NineSlice(frame, x0 - 4 * s, y0 - 4 * s, x1 + 4 * s, y1 + 4 * s))
            ui.DrawRect(UiLayer.Window, x0, y0, x1, y1, t[UiToken.Gold], 0, 2 * s);
    }

    // The crest: the panels' ring pattern faintly behind the game's flame altar emblem in the trim colour.
    private static void Crest(UiDraw ui, float x0, float y, float x1, float h, float s, UiTokens t)
    {
        var pattern = UiGameLook.Art(UiArt.PanelPattern);
        if (pattern is { State: UiArtState.Ready })
            ui.NineSlice(pattern, x0, y, x1, y + h, t[UiToken.Pattern], UiLayer.Window, Stretched);
        var size = CrestIcon * s;
        float cx = (x0 + x1) / 2, cy = y + h / 2;
        var art = UiGameLook.ArtAt("icons.baseInfo.iconFlameAltar");
        if (art is { State: UiArtState.Ready } &&
            ui.NineSlice(art, cx - size / 2, cy - size / 2, cx + size / 2, cy + size / 2, t[UiToken.Trim], UiLayer.Window, Stretched)) return;
        var q = size * 0.18f;  // flat fallback: a small diamond-ish square
        ui.DrawRect(UiLayer.Window, cx - q, cy - q, cx + q, cy + q, t[UiToken.Trim]);
    }

    private static UiImage? _mark;
    private static bool _markTried;

    // Kiln's mark (Kiln's own art, shipped in Kiln.Ui as the shell's), or an ember square.
    private static void Mark(UiDraw ui, float x, float y, float size)
    {
        if (!_markTried)
        {
            _markTried = true;
            try
            {
                using var st = typeof(ConfirmPanel).Assembly.GetManifestResourceStream("Kiln.shell.kiln-mark.png");
                if (st is not null)
                {
                    using var ms = new MemoryStream();
                    st.CopyTo(ms);
                    _mark = Ui.LoadImage(ms.ToArray());
                }
            }
            catch (Exception e) { UiEngine.Log(LogLevel.Warn, "Kiln's mark did not load: " + e.Message); }
        }
        if (_mark is { } m && ui.NineSliceImage(m, x, y, x + size, y + size, Stretched)) return;
        ui.DrawRect(UiLayer.Window, x, y, x + size, y + size, UiGameLook.Tokens[UiToken.Ember], 6 * size / 43);
    }

    // Over a full-screen Kiln screen (no shell hint bar there): Choose and Back at the foot of the display.
    private static void HintBar(UiDraw ui, float s, float areaH)
    {
        if (!UiWidgets.Available) return;
        HintsBuffer.Clear();
        if (_scrolls) HintsBuffer.Add(new UiHint(UiHintAction.Scroll, KilnText.T("shell.hints.scroll")));
        HintsBuffer.Add(new UiHint(UiHintAction.Confirm, KilnText.T("shell.hints.choose")));
        HintsBuffer.Add(new UiHint(UiHintAction.Back, KilnText.T("shell.hints.back")));
        var h = UiGameLook.Tokens.Metric(UiMetric.FooterHeight) * s;
        ui.PlaceNextWidget(Margin * s, areaH - h, ui.Width - Margin * s, areaH);
        var k = ui.HintBar(HintsBuffer);
        if (k >= 0 && HintsBuffer[k].Action == UiHintAction.Back)
        {
            UiGameLook.PlaySound(UiSound.Back);
            Choose(false);
        }
    }
}

internal static partial class KilnShell
{
    private static readonly ConfirmPanel.ShellLayer ConfirmLayer = new();

    static partial void ShellModal(ref IShellModal? modal) => modal = ConfirmLayer;
}
