// SPDX-License-Identifier: MIT
// Kiln's own confirmation without a game (ConfirmPanel.cs, lane C5; PLAN.md 5.2): the routing decision (a Kiln surface open
// now: the panel; else the caller's presenter, nothing kept), exactly one answer per request (also when the shell closes,
// which answers the safe choice, and when a withdrawal races an answer), the safe choice first and focused, the action's
// stone per tone, the shell's modal hook and its Back, Escape over a full-screen screen, and the words' scrolling view.
using Xunit;

#pragma warning disable KILNX033 // the redesign's experimental surface (UiButtonKind)

namespace Kiln.ConfirmPanelTests;

public sealed class ConfirmPanelTests : IDisposable
{
    public ConfirmPanelTests() => ConfirmPanel.ResetForTests();

    public void Dispose() => ConfirmPanel.ResetForTests();

    private static ConfirmQuestion Q(string title = "Reset Flame Altars settings?", ConfirmTone tone = ConfirmTone.Destructive) =>
        new(title, "Restore the editable settings?", "Keep settings", "Reset to defaults", tone);

    private static (ConfirmRequest Request, List<bool> Answers) Req(ConfirmQuestion? q = null)
    {
        var answers = new List<bool>();
        return (new ConfirmRequest(q ?? Q(), a => { lock (answers) answers.Add(a); }), answers);
    }

    [Fact]
    public void WithNoKilnSurfaceTheRequestGoesToTheOtherPresenterAndNothingStays()
    {
        var (r, answers) = Req();
        Assert.False(ConfirmPanel.SurfaceOpen);
        Assert.False(ConfirmPanel.TryPresent(r));
        Assert.Equal(0, ConfirmPanel.WaitingForTests);
        Assert.Null(ConfirmPanel.Current);
        ConfirmPanel.Observe(ConfirmHost.None);
        Assert.Empty(answers);
        Assert.False(r.Done);  // still the caller's to present
        Assert.Null(ConfirmPanel.Ask(Q(), _ => throw new InvalidOperationException("never answered")));
    }

    [Theory]
    [InlineData((int)ConfirmHost.Shell)]
    [InlineData((int)ConfirmHost.Screens)]
    public void WhileAKilnSurfaceIsOpenThePanelTakesIt(int host)
    {
        ConfirmPanel.Observe((ConfirmHost)host);
        Assert.True(ConfirmPanel.SurfaceOpen);
        var (r, answers) = Req();
        Assert.True(ConfirmPanel.TryPresent(r));
        Assert.Same(r, ConfirmPanel.Current);
        Assert.Same(r, ConfirmPanel.Current);  // the same one until it is answered
        Assert.Empty(answers);
    }

    [Fact]
    public void AnAnswerIsDeliveredExactlyOnce()
    {
        ConfirmPanel.Observe(ConfirmHost.Shell);
        var (r, answers) = Req();
        ConfirmPanel.TryPresent(r);
        Assert.Same(r, ConfirmPanel.Current);
        ConfirmPanel.Choose(true);
        ConfirmPanel.Choose(false);  // nothing shown any more
        Assert.False(r.Answer(false));
        Assert.False(r.Withdraw());  // the answer came first
        ConfirmPanel.Observe(ConfirmHost.None);
        Assert.Equal([true], answers);
        Assert.True(r.Done);
        Assert.Null(ConfirmPanel.Current);
    }

    [Fact]
    public void TheShellClosingAnswersTheShownAndTheWaitingQuestionsWithTheSafeChoice()
    {
        ConfirmPanel.Observe(ConfirmHost.Shell);
        var (a, answersA) = Req();
        var (b, answersB) = Req();
        ConfirmPanel.TryPresent(a);
        ConfirmPanel.TryPresent(b);
        Assert.Same(a, ConfirmPanel.Current);
        ConfirmPanel.Observe(ConfirmHost.None);
        Assert.Equal([false], answersA);
        Assert.Equal([false], answersB);
        Assert.Equal(0, ConfirmPanel.WaitingForTests);
        Assert.Null(ConfirmPanel.Current);
        ConfirmPanel.Observe(ConfirmHost.None);  // once only
        Assert.Single(answersA);
        Assert.Single(answersB);
    }

    [Fact]
    public void QuestionsShowOneAtATimeInOrder()
    {
        ConfirmPanel.Observe(ConfirmHost.Shell);
        var (a, answersA) = Req();
        var (b, answersB) = Req();
        ConfirmPanel.TryPresent(a);
        ConfirmPanel.TryPresent(b);
        Assert.Same(a, ConfirmPanel.Current);
        ConfirmPanel.Choose(false);
        Assert.Same(b, ConfirmPanel.Current);
        ConfirmPanel.Choose(true);
        Assert.Equal([false], answersA);
        Assert.Equal([true], answersB);
    }

    [Fact]
    public void AWithdrawnQuestionIsNeverAnsweredAndIsSkipped()
    {
        ConfirmPanel.Observe(ConfirmHost.Shell);
        var (a, answersA) = Req();
        var (b, _) = Req();
        ConfirmPanel.TryPresent(a);
        ConfirmPanel.TryPresent(b);
        Assert.Same(a, ConfirmPanel.Current);
        Assert.True(a.Withdraw());   // shown, then taken away (a token, an unload)
        Assert.Same(b, ConfirmPanel.Current);
        ConfirmPanel.Observe(ConfirmHost.None);
        Assert.Empty(answersA);
        Assert.False(a.Answer(true));
        var (c, _) = Req();
        c.Withdraw();
        ConfirmPanel.Observe(ConfirmHost.Shell);
        Assert.False(ConfirmPanel.TryPresent(c));  // a finished request is not taken
    }

    [Fact]
    public void TheSafeChoiceComesFirstAndHasTheFocus()
    {
        var buttons = ConfirmPanel.Buttons(Q());
        Assert.Equal(2, buttons.Length);
        Assert.Equal(("Keep settings", UiButtonKind.Secondary, false, true), buttons[0]);
        Assert.Equal(("Reset to defaults", UiButtonKind.Destructive, true, false), buttons[1]);
        Assert.Single(buttons, b => b.DefaultFocus);
    }

    [Theory]
    [InlineData((int)ConfirmTone.Destructive, UiButtonKind.Destructive)]
    [InlineData((int)ConfirmTone.Main, UiButtonKind.Primary)]  // gold trim only for a main non-destructive action
    [InlineData((int)ConfirmTone.Plain, UiButtonKind.Secondary)]
    public void TheActionGetsItsTonesStone(int tone, UiButtonKind kind)
    {
        var buttons = ConfirmPanel.Buttons(Q(tone: (ConfirmTone)tone));
        Assert.Equal(kind, buttons[1].Kind);
        Assert.Equal(UiButtonKind.Secondary, buttons[0].Kind);
        Assert.True(buttons[0].DefaultFocus);
    }

    [Fact]
    public void AModsQuestionMapsYesToTheActionAndNoToTheSafeChoice()
    {
        var q = ConfirmQuestion.FromMod("Burn it?", "The letter is gone.", "Burn", "Keep", "Letters");
        Assert.Equal(("Burn", "Keep", ConfirmTone.Destructive), (q.Act, q.Safe, q.Tone));
        Assert.Contains("Letters", q.Kicker, StringComparison.Ordinal);
        Assert.DoesNotContain("{mod}", ConfirmQuestion.FromMod("t", "b", "y", "n", null).Kicker, StringComparison.Ordinal);
    }

    [Fact]
    public void KilnsOwnQuestionsHaveTheirWords()
    {
        var q = ConfirmQuestion.ResetSettings("Flame Altars");
        Assert.Equal("Reset Flame Altars settings?", q.Title);
        Assert.Equal(("Keep settings", "Reset to defaults", ConfirmTone.Destructive), (q.Safe, q.Act, q.Tone));
        foreach (var x in new[] { ConfirmQuestion.DisableMod("Busy Hands"), ConfirmQuestion.RemoveMod("Busy Hands") })
        {
            Assert.Contains("Busy Hands", x.Title, StringComparison.Ordinal);
            Assert.DoesNotContain("shell.confirm", x.Title + x.Body + x.Safe + x.Act, StringComparison.Ordinal);  // no raw keys
        }
    }

    [Fact]
    public void TheShellsModalHookIsThePanelAndItsBackIsTheSafeChoice()
    {
        var modal = KilnShell.Modal;
        Assert.IsType<ConfirmPanel.ShellLayer>(modal);
        Assert.False(modal!.Active);
        Assert.False(modal.Back());
        ConfirmPanel.Observe(ConfirmHost.Shell);
        var (r, answers) = Req();
        ConfirmPanel.Ask(r.Question, a => answers.Add(a));
        Assert.True(modal.Active);
        Assert.True(modal.Back());
        Assert.False(modal.Active);
        Assert.Equal([false], answers);
        ConfirmPanel.TryPresent(Req().Request);
        ConfirmPanel.Observe(ConfirmHost.Screens);  // a full-screen screen over the shell draws it instead
        Assert.False(modal.Active);
    }

    [Fact]
    public void EscapeBelongsToTheConfirmationOnlyOverAScreenWithAQuestionShown()
    {
        Assert.False(ConfirmPanel.KeyBack());
        ConfirmPanel.Observe(ConfirmHost.Screens);
        Assert.False(ConfirmPanel.KeyBack());  // nothing shown: the screen's own Escape
        ConfirmPanel.TryPresent(Req().Request);
        Assert.NotNull(ConfirmPanel.Current);
        Assert.True(ConfirmPanel.KeyBack());
        ConfirmPanel.Observe(ConfirmHost.Screens);  // the next frame: the press survives the frame's surface check
        Assert.True(ConfirmPanel.TakeBack());
        Assert.False(ConfirmPanel.TakeBack());     // once
        Assert.NotNull(ConfirmPanel.Current);
        ConfirmPanel.Observe(ConfirmHost.Screens);
        Assert.True(ConfirmPanel.KeyBack());       // still shown frames later: Escape is still the confirmation's
        ConfirmPanel.ResetForTests();
        ConfirmPanel.Observe(ConfirmHost.Shell);
        ConfirmPanel.TryPresent(Req().Request);
        Assert.NotNull(ConfirmPanel.Current);
        Assert.False(ConfirmPanel.KeyBack());  // in the shell Esc / B come through the shell's Back
    }

    [Fact]
    public async Task RequestsRacingTheShellClosingAreEachAnsweredOnceOrLeftToTheOtherPresenter()
    {
        for (var round = 0; round < 50; round++)
        {
            ConfirmPanel.ResetForTests();
            ConfirmPanel.Observe(ConfirmHost.Shell);
            var made = new List<(ConfirmRequest R, List<bool> A, bool Taken)>();
            using var gate = new ManualResetEventSlim();
            var askers = Enumerable.Range(0, 4).Select(_ => Task.Run(() =>
            {
                gate.Wait(TestContext.Current.CancellationToken);
                for (var i = 0; i < 25; i++)
                {
                    var (r, a) = Req();
                    var taken = ConfirmPanel.TryPresent(r);
                    lock (made) made.Add((r, a, taken));
                }
            }, TestContext.Current.CancellationToken)).ToArray();
            gate.Set();
            ConfirmPanel.Observe(ConfirmHost.None);  // the shell closes meanwhile
            await Task.WhenAll(askers);
            ConfirmPanel.Observe(ConfirmHost.None);
            foreach (var (r, a, taken) in made)
            {
                if (taken) Assert.Equal([false], a);  // the panel's: the safe answer, once
                else
                {
                    Assert.Empty(a);       // the other presenter's: nothing here
                    Assert.False(r.Done);
                }
            }
        }
    }

    [Theory]
    [InlineData(200, 500, 800, 200, false)]   // fits
    [InlineData(600, 900, 800, 500, true)]    // 100 too tall: the words' view gives it up and scrolls
    [InlineData(600, 2000, 800, 80, true)]    // never under the minimum view
    [InlineData(50, 2000, 800, 50, false)]    // short words in a too-small display: no scrolling for nothing
    public void LongWordsScrollInsideThePanel(float words, float panel, float max, float view, bool scrolls)
    {
        Assert.Equal((view, scrolls), ConfirmPanel.WordsView(words, panel, max));
    }
}
