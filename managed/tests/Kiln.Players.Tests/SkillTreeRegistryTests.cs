// SPDX-License-Identifier: MIT
// Progression.Tree on Kiln's one reader (dev.32 round 3 G3): a node's cost is the skills registry's result where a writer
// changed it (registry.json's row of game:skill_<node id>), the game's cost otherwise.
using Xunit;

namespace Kiln.PlayerTests;

public sealed class SkillTreeRegistryTests
{
    private static readonly SkillNode Node = new(0x4475e8dd, default, 2, 0, 1, 3, 0, 1, 2, 7, 10f, 20f);

    [Fact]
    public void A_nodes_cost_is_the_registrys_result_of_a_changed_cost()
    {
        var rows = RegistryRows.Parse("""{"generation":3,"fields":[{"registry":"skills","id":"game:skill_4475e8dd","field":"cost","result":4}]}""", 3)!;
        Assert.Equal(Node with { Cost = 4 }, Progression.WithRegistry(Node, rows));
    }

    [Fact]
    public void Without_a_row_or_with_a_value_the_game_cannot_hold_the_node_is_the_games()
    {
        Assert.Equal(Node, Progression.WithRegistry(Node, null));
        Assert.Equal(Node, Progression.WithRegistry(Node, RegistryRows.Parse("""{"generation":1,"fields":[{"registry":"skills","id":"game:skill_00000001","field":"cost","result":9}]}""", 1)));
        Assert.Equal(Node, Progression.WithRegistry(Node, RegistryRows.Parse("""{"generation":1,"fields":[{"registry":"skills","id":"game:skill_4475e8dd","field":"cost","result":2.5}]}""", 1)));
        Assert.Equal(Node, Progression.WithRegistry(Node, RegistryRows.Parse("""{"generation":1,"fields":[{"registry":"skills","id":"game:skill_4475e8dd","field":"cost","result":70000}]}""", 1)));
    }
}
