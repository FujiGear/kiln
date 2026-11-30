// SPDX-License-Identifier: MIT
using Xunit;

namespace Kiln.QuestTests;

/// <summary>Living Legends #42 (since 0.2.0-dev.31.35): XP a quest pays at a line of the game's NPC dialogue shows no +XP
/// line (the HUD's window is not built while the dialogue is open). Kiln.Quests pays it at once as before and, for the
/// player at the dialogue, adds a line in the game's +XP column (Notices, NoticePlace.GameLine), which a Kiln client draws
/// when the dialogue closes. Nothing here grants anything: the XP total is the grant's.</summary>
public sealed class DialogueXpTests
{
    private sealed class Lines : IDisposable
    {
        public readonly List<(EntityId Player, uint Xp)> Sent = [];
        private readonly Action<EntityId, uint>? _was = QuestDialogueXp.Line;

        public Lines() => QuestDialogueXp.Line = (p, xp) =>
        {
            lock (Sent) Sent.Add((p, xp));
        };

        public void Dispose() => QuestDialogueXp.Line = _was;
    }

    private static readonly EntityId Talker = new(7), Other = new(8);

    [Fact]
    public void XpPaidForTheDialoguesPlayerAddsOneLineAndNothingElseDoes()
    {
        using var lines = new Lines();
        using (QuestDialogueXp.Enter(Talker))
        {
            Assert.True(QuestDialogueXp.Granted(Talker, 50));
            Assert.False(QuestDialogueXp.Granted(Other, 50));  // a world quest pays everyone: only the talker is in the menu
            Assert.False(QuestDialogueXp.Granted(Talker, 0));
        }
        Assert.False(QuestDialogueXp.Granted(Talker, 50));  // outside the dialogue the game shows its own line
        Assert.Equal([(Talker, 50u)], lines.Sent);
    }

    [Fact]
    public async Task TheDialogueReachesTheRewardsThatRunLater()
    {
        using var lines = new Lines();
        Task reward;
        using (QuestDialogueXp.Enter(Talker))
            reward = Later();  // the quest's rewards run as a task started by the line's handler (QuestActions.RunAll)
        Assert.Null(QuestDialogueXp.Player);  // the handler itself is out of the dialogue again
        await reward;
        Assert.Equal([(Talker, 30u)], lines.Sent);
        await Task.Run(() => QuestDialogueXp.Granted(Talker, 5));  // a task started outside it is not in it
        Assert.Single(lines.Sent);

        static async Task Later()
        {
            await Task.Yield();
            await Task.Delay(1);
            QuestDialogueXp.Granted(Talker, 30);
        }
    }

    [Fact]
    public void TheLineReadsLikeTheGamesOwn()
    {
        Assert.Equal("Quest\nXP +50", QuestDialogueXp.Text(50, "en"));
        Assert.Equal("Quest\nXP +1200", QuestDialogueXp.Text(1200, "zz"));  // a language without its own text: English
    }

    [Fact]
    public void WithoutNoticesNothingIsSentAndNothingThrows()
    {
        var was = QuestDialogueXp.Line;
        QuestDialogueXp.Line = null;
        try
        {
            using (QuestDialogueXp.Enter(Talker)) Assert.False(QuestDialogueXp.Granted(Talker, 50));
        }
        finally
        {
            QuestDialogueXp.Line = was;
        }
    }

    [Fact]
    public void OnlyAPickedLineOfTheGamesMenuIsTheDialogue()
    {
        Assert.True(QuestDialogueXp.UnderMenu(DialogueAction.Start, 0x1234));
        Assert.False(QuestDialogueXp.UnderMenu(DialogueAction.Stop, 0x1234));
        Assert.False(QuestDialogueXp.UnderMenu(DialogueAction.Start, 0));  // a farewell: the menu closes
    }
}
