// SPDX-License-Identifier: MIT
// PlayerExperienceGainedEvent from kiln.progression's ring (0.2.0-dev.32.13, kf-quest-xp): the quest's entry id and a
// withheld quest reward.
using Xunit;

namespace Kiln.PlayerTests;

public sealed class ExperienceGainedEventTests
{
    [Fact]
    public void A_paid_gain_a_quest_reward_and_a_withheld_reward()
    {
        var paid = PlayerExperienceGainedEvent.From(3, 2, 300, 4, 0, 10)!;
        Assert.Equal(new EntityId(2), paid.Entity);
        Assert.Equal(300u, paid.Amount);
        Assert.Equal(0u, paid.QuestEntryId);
        Assert.False(paid.Withheld);

        var quest = PlayerExperienceGainedEvent.From(3, 1, 500, 3, 0x1234abcd, 11)!;
        Assert.Equal(0x1234abcdu, quest.QuestEntryId);
        Assert.False(quest.Withheld);
        Assert.Contains("quest 0x1234abcd", quest.ToString());

        var withheld = PlayerExperienceGainedEvent.From(4, 1, 500, 3, 0x1234abcd, 12)!;
        Assert.True(withheld.Withheld);
        Assert.Equal(500u, withheld.Amount);
        Assert.Equal(0x1234abcdu, withheld.QuestEntryId);
        Assert.StartsWith("XP withheld 500", withheld.ToString());

        Assert.Null(PlayerExperienceGainedEvent.From(1, 1, 2, 3, 0, 13));   // a level change is not an XP gain
    }
}
