// SPDX-License-Identifier: MIT
using Xunit;

namespace Kiln.Contract.Tests;

public sealed class GameDataSectionTests
{
    [Fact]
    public void Section_8_is_balance_and_routes_to_its_game_data_registry()
    {
        var section = (GameDataSection)8;
        Assert.Equal("balance", section.ToString().ToLowerInvariant());
        Assert.Equal(section, Content.GameData(section).Section);
        Assert.Same(Content.GameData(section), Content.GameData(section));
    }
}
