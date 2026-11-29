// SPDX-License-Identifier: MIT
// PetsSample's revive cooldown is the sample's rule for its own pets: another mod's pets are never refused by it, and
// their revives do not start the sample's cooldown (coordinator work-69, 11-27, from the pets e2e question).
using Kiln;
using PetsSample;
using Xunit;

namespace Kiln.PetsTests;

public sealed class ReviveCooldownTests
{
    private static readonly CharacterKey Owner = new(0xA, new Guid("aaaaaaaa-0000-0000-0000-00000000000a"));
    private DateTime _now = new(2026, 11, 27, 12, 0, 0, DateTimeKind.Utc);

    [Fact]
    public void The_samples_cooldown_refuses_only_its_own_pets_within_30_s()
    {
        var c = new ReviveCooldown(TimeSpan.FromSeconds(30), () => _now);
        Assert.False(c.Refuses(Owner, "pets-sample:hound"));
        c.Revived(Owner, "pets-sample:hound");
        _now = _now.AddSeconds(10);
        Assert.True(c.Refuses(Owner, "pets-sample:duelist"));   // the owner's last revive of the sample's pets
        Assert.False(c.Refuses(Owner, "other-mod:cat"));         // another mod's pet: its own rules, never the sample's
        _now = _now.AddSeconds(21);
        Assert.False(c.Refuses(Owner, "pets-sample:hound"));
    }

    [Fact]
    public void Another_mods_revive_does_not_start_the_samples_cooldown()
    {
        var c = new ReviveCooldown(TimeSpan.FromSeconds(30), () => _now);
        c.Revived(Owner, "other-mod:cat");
        _now = _now.AddSeconds(1);
        Assert.False(c.Refuses(Owner, "pets-sample:hound"));
    }
}
