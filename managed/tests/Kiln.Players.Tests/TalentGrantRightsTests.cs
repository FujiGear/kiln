// SPDX-License-Identifier: MIT
using Xunit;

namespace Kiln.PlayerTests;

/// <summary>(0.2.0-dev.32.9) /talents grant: the game's admin bit lets a player give talent points only while kiln.players'
/// row players.admin_rights is on (players.admin, the read, still reports the bit while it is off; the grant is a write the
/// bit chooses, class 3 in sigdb/capabilities/players.json). The console and remote tools go by their own admin rights.</summary>
public sealed class TalentGrantRightsTests
{
    [Fact]
    public void A_player_grants_by_the_admin_bit_only_while_players_admin_rights_is_on()
    {
        var player = CommandSource.ForPlayer(new EntityId(7), "Alder");
        Capabilities.Report(TalentCommands.AdminRights, CapabilityState.Available);
        Assert.True(TalentCommands.MayGrant(player, gameAdmin: true));
        Assert.False(TalentCommands.MayGrant(player, gameAdmin: false));
        // an unknown game build, or a hold of the row in the build record: the bit is still read, it decides no write
        Capabilities.Report(TalentCommands.AdminRights, CapabilityState.Unavailable, CapabilityReason.Policy, "held on this game build");
        Assert.False(TalentCommands.MayGrant(player, gameAdmin: true));
        // the console and an admin tool as before; a tool without admin rights no longer grants
        Assert.True(TalentCommands.MayGrant(CommandSource.Console, gameAdmin: false));
        Assert.True(TalentCommands.MayGrant(CommandSource.Remote("dashboard"), gameAdmin: false));
        Assert.False(TalentCommands.MayGrant(CommandSource.Remote("dashboard", admin: false), gameAdmin: false));
    }
}
