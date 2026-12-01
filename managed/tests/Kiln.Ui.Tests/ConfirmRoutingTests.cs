// SPDX-License-Identifier: MIT
// Ui.Confirm's routing (lane C5, PLAN.md 5.2): while a Kiln surface is open the question goes to Kiln's ConfirmPanel and the
// game's dialog is never requested; otherwise the game's dialog as before. The panel's answer completes the task like a
// native one (the UI dispatcher in the menu, Client.Post in a world), exactly once; the shell closing answers false; token
// cancellation withdraws it unless the answer came first; unload cancels and withdraws it.
using Xunit;
using Kiln;
using FakeUi = Kiln.FakeUi;

namespace ConfirmTestSuite;

[Collection(FakeUi.UiSerial.Name)]
public sealed class ConfirmRoutingTests : IDisposable
{
    private readonly IKilnBackend _previous = Backend.Current;
    private static CancellationToken Ct => TestContext.Current.CancellationToken;

    public ConfirmRoutingTests()
    {
        FakeUi.FakeUiTable.Install();
        Backend.Current = new FakeUi.FakeUiTable.Backend();
        UiNative.ResetForTests();  // kiln.ui's menu and frame demand through this class's fake table
        FakeConfirm.Install();
        UiConfirm.ResetForTests();
        UiKeyDispatch.ResetForTests();
        ConfirmPanel.ResetForTests();
    }

    public void Dispose()
    {
        ConfirmPanel.ResetForTests();
        UiConfirm.ResetForTests();
        UiKeyDispatch.ResetForTests();
        Backend.Current = _previous;
        UiNative.ResetForTests();
        FakeConfirm.Free();
        FakeUi.FakeUiTable.Free();
    }

    private static ModContext Mod(string id, string name, ulong owner) =>
        HostAccess.CreateContext(new ModInfo(id, name, "1.0.0", Path.GetTempPath()), owner, Path.GetTempPath());

    private static T As<T>(ModContext mod, Func<T> f)
    {
        var previous = HostAccess.Current;
        HostAccess.Current = mod;
        try { return f(); }
        finally { HostAccess.Current = previous; }
    }

    [Fact]
    public async Task InTheShellThePanelAsksAndTheGamesDialogIsNeverRequested()
    {
        ConfirmPanel.Observe(ConfirmHost.Shell);
        var task = Ui.Confirm("Burn it?", "The letter is gone for good.", "Burn", "Keep", Ct);
        Assert.Empty(FakeConfirm.Requests);
        var shown = ConfirmPanel.Current;
        Assert.NotNull(shown);
        Assert.Equal(("Burn it?", "Burn", "Keep"), (shown!.Question.Title, shown.Question.Act, shown.Question.Safe));
        Assert.True(ConfirmPanel.Buttons(shown.Question)[0].DefaultFocus);  // "Keep" focused
        ConfirmPanel.Choose(true);
        Assert.False(task.IsCompleted);  // completed from the UI dispatcher, not inside the panel's frame
        UiKeyDispatch.Drain();
        Assert.True(await task);
        Assert.Equal(0, UiConfirm.Open);
        Assert.Empty(FakeConfirm.Requests);
    }

    [Fact]
    public async Task WithoutAKilnSurfaceTheGamesDialogAsks()
    {
        var task = Ui.Confirm("t", "b", "y", "n", Ct);
        Assert.Single(FakeConfirm.Requests);
        Assert.Null(ConfirmPanel.Current);
        FakeConfirm.Deliver(UiConfirm.No);
        UiKeyDispatch.Drain();
        Assert.False(await task);
    }

    [Fact]
    public async Task TheShellClosingAnswersFalseOnce()
    {
        ConfirmPanel.Observe(ConfirmHost.Shell);
        var shown = Ui.Confirm("a", "b", "y", "n", Ct);
        var waiting = Ui.Confirm("c", "d", "y", "n", Ct);
        Assert.NotNull(ConfirmPanel.Current);
        ConfirmPanel.Observe(ConfirmHost.None);
        UiKeyDispatch.Drain();
        Assert.False(await shown);
        Assert.False(await waiting);
        Assert.Empty(FakeConfirm.Requests);  // never handed on to the game's dialog
        Assert.Equal(0, UiConfirm.Open);
    }

    [Fact]
    public async Task CancellationWithdrawsThePanelsQuestionUnlessItsAnswerCameFirst()
    {
        ConfirmPanel.Observe(ConfirmHost.Shell);
        using var cts = new CancellationTokenSource();
        var task = Ui.Confirm("t", "b", "y", "n", cts.Token);
        Assert.NotNull(ConfirmPanel.Current);
        await cts.CancelAsync();
        Assert.True(task.IsCanceled);
        Assert.Null(ConfirmPanel.Current);  // off the screen
        Assert.Empty(FakeConfirm.Cancels);  // nothing native to cancel
        Assert.Equal(0, UiConfirm.Open);

        using var late = new CancellationTokenSource();
        var answered = Ui.Confirm("t", "b", "y", "n", late.Token);
        Assert.NotNull(ConfirmPanel.Current);
        ConfirmPanel.Choose(true);
        await late.CancelAsync();  // the answer came first: it wins
        Assert.False(answered.IsCompleted);
        UiKeyDispatch.Drain();
        Assert.True(await answered);
    }

    [Fact]
    public async Task UnloadCancelsAndWithdrawsTheModsPanelQuestions()
    {
        var leaving = Mod("confirm-route-leaving", "Leaving Mod", 601);
        var staying = Mod("confirm-route-staying", "confirm-route-staying", 602);
        try
        {
            ConfirmPanel.Observe(ConfirmHost.Shell);
            var a = As(leaving, () => Ui.Confirm("A", "b", "y", "n", Ct));
            var c = As(staying, () => Ui.Confirm("C", "b", "y", "n", Ct));
            Assert.Contains("Leaving Mod", ConfirmPanel.Current!.Question.Kicker, StringComparison.Ordinal);  // its display name
            leaving.Retire();
            Assert.True(a.IsCanceled);
            var next = ConfirmPanel.Current;  // the withdrawn one is skipped
            Assert.Equal("C", next!.Question.Title);
            Assert.DoesNotContain("confirm-route-staying", next.Question.Kicker, StringComparison.Ordinal);  // never an id
            ConfirmPanel.Choose(false);
            UiKeyDispatch.Drain();
            Assert.False(await c);
            Assert.Equal(0, UiConfirm.Open);
        }
        finally { leaving.Retire(); staying.Retire(); }
    }

    [Fact]
    public async Task InAWorldThePanelsAnswerCompletesThroughClientPost()
    {
        var client = new List<Action>();
        UiConfirm.InWorld = () => true;
        UiConfirm.PostToClient = client.Add;
        ConfirmPanel.Observe(ConfirmHost.Screens);
        var task = Ui.Confirm("t", "b", "y", "n", Ct);
        Assert.NotNull(ConfirmPanel.Current);
        ConfirmPanel.Choose(false);
        UiKeyDispatch.Drain();
        Assert.False(task.IsCompleted);
        Assert.Single(client);
        client[0]();
        Assert.False(await task);
        Assert.Empty(FakeConfirm.Requests);
    }

    [Fact]
    public async Task AFullPanelRefusesAsTheGamesDialogDoesAndKeepsNothing()
    {
        ConfirmPanel.Observe(ConfirmHost.Shell);
        var tasks = Enumerable.Range(0, ConfirmPanel.MaxWaiting).Select(i => Ui.Confirm("q" + i, "b", "y", "n", Ct)).ToList();
        Assert.Equal(ConfirmPanel.MaxWaiting, UiConfirm.Open);
        Assert.Throws<InvalidOperationException>(() => { _ = Ui.Confirm("over", "b", "y", "n", Ct); });  // thrown by the call, as the game's dialog's refusal
        Assert.Equal(ConfirmPanel.MaxWaiting, UiConfirm.Open);  // the refused question is not tracked
        Assert.Empty(FakeConfirm.Requests);                    // and never handed to the game's dialog instead
        ConfirmPanel.Observe(ConfirmHost.None);
        UiKeyDispatch.Drain();
        foreach (var t in tasks) Assert.False(await t);
        Assert.Equal(0, UiConfirm.Open);
    }

    [Fact]
    public void UnloadWhileThePanelTakesTheQuestionNeverAsksTheGamesDialog()
    {
        var racing = Mod("confirm-route-racing", "Racing Mod", 603);
        try
        {
            ConfirmPanel.Observe(ConfirmHost.Shell);
            ConfirmPanel.PresentingForTests = _ => racing.Retire();  // unload between the pending's start and the panel taking it
            var task = As(racing, () => Ui.Confirm("A", "b", "y", "n", Ct));
            ConfirmPanel.PresentingForTests = null;
            Assert.True(task.IsCanceled);
            Assert.Empty(FakeConfirm.Requests);  // the withdrawn request is not "no Kiln surface": no game dialog, not even for a frame
            Assert.Empty(FakeConfirm.Cancels);
            Assert.Null(ConfirmPanel.Current);
            Assert.Equal(0, UiConfirm.Open);
        }
        finally
        {
            ConfirmPanel.PresentingForTests = null;
            racing.Retire();
        }
    }

    [Fact]
    public async Task TheShellClosingWhileTheQuestionIsHandedOverAnswersItOnce()
    {
        ConfirmPanel.Observe(ConfirmHost.Shell);
        ConfirmPanel.PresentingForTests = _ => ConfirmPanel.Observe(ConfirmHost.None);  // the render thread's close wins the race
        var task = Ui.Confirm("t", "b", "y", "n", Ct);
        ConfirmPanel.PresentingForTests = null;
        // the panel did not take it (no surface any more): the game's dialog asks, exactly one presenter
        Assert.Single(FakeConfirm.Requests);
        Assert.Null(ConfirmPanel.Current);
        FakeConfirm.Deliver(UiConfirm.Yes);
        UiKeyDispatch.Drain();
        Assert.True(await task);
        Assert.Equal(0, UiConfirm.Open);
    }

    [Fact]
    public async Task TheShellWaitsForTheGamesDialogAndOpensRightAfterItsAnswer()
    {
        var first = Ui.Confirm("a", "b", "y", "n", Ct);  // no Kiln surface: the game's dialog
        using var cts = new CancellationTokenSource();
        var second = Ui.Confirm("c", "d", "y", "n", cts.Token);  // waits its turn there
        Assert.Equal(2, FakeConfirm.Requests.Count);
        Assert.True(UiConfirm.GameDialogUp);
        FakeUi.FakeUiTable.MenuOpen = true;  // Insert (or KilnShell.Request, F9, Ui.MenuOpen = true)
        Assert.True(KilnShell.HeldByGameDialog(MenuHost.Standalone));  // the shell stays closed ...
        Assert.False(FakeUi.FakeUiTable.MenuOpen);                     // ... and the input goes back to the game
        FakeUi.FakeUiTable.MenuOpen = true;  // Insert again while it waits
        Assert.True(KilnShell.HeldByGameDialog(MenuHost.Standalone));
        Assert.False(FakeUi.FakeUiTable.MenuOpen);
        FakeConfirm.Deliver(UiConfirm.No, index: 0);
        Assert.True(UiConfirm.GameDialogUp);         // the second question shows now
        Assert.False(FakeUi.FakeUiTable.MenuOpen);
        await cts.CancelAsync();                     // its mod takes it away
        Assert.False(UiConfirm.GameDialogUp);
        Assert.True(FakeUi.FakeUiTable.MenuOpen);    // the menu opens right after: the player's open is not dropped
        Assert.False(KilnShell.HeldByGameDialog(MenuHost.Standalone));
        UiKeyDispatch.Drain();
        Assert.False(await first);
        Assert.True(second.IsCanceled);

        // a question in Kiln's own panel never holds the shell, and nothing reopens the menu without a wait
        FakeUi.FakeUiTable.MenuOpen = false;
        ConfirmPanel.Observe(ConfirmHost.Shell);
        var inPanel = Ui.Confirm("e", "f", "y", "n", Ct);
        Assert.False(UiConfirm.GameDialogUp);
        Assert.False(KilnShell.HeldByGameDialog(MenuHost.Standalone));
        ConfirmPanel.Choose(true);  // nothing shown yet: no answer
        Assert.NotNull(ConfirmPanel.Current);
        ConfirmPanel.Choose(true);
        UiKeyDispatch.Drain();
        Assert.True(await inPanel);
        Assert.False(FakeUi.FakeUiTable.MenuOpen);
    }

    [Fact]
    public void AnUnloadOrARefusalEndsTheWaitToo()
    {
        var leaving = Mod("confirm-route-dialog", "Dialog Mod", 604);
        try
        {
            var task = As(leaving, () => Ui.Confirm("a", "b", "y", "n", Ct));
            Assert.True(KilnShell.HeldByGameDialog(MenuHost.Standalone));
            leaving.Retire();
            Assert.True(task.IsCanceled);
            Assert.True(FakeUi.FakeUiTable.MenuOpen);
        }
        finally { leaving.Retire(); }

        FakeUi.FakeUiTable.MenuOpen = false;
        FakeConfirm.RequestRc = UiConfirm.BufferTooSmall;  // the game's dialog refuses: never up, nothing waits for it
        Assert.Throws<InvalidOperationException>(() => { _ = Ui.Confirm("a", "b", "y", "n", Ct); });
        Assert.False(UiConfirm.GameDialogUp);
        Assert.False(KilnShell.HeldByGameDialog(MenuHost.Standalone));
        Assert.False(FakeUi.FakeUiTable.MenuOpen);
    }
}
