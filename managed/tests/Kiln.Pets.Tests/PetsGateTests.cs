// SPDX-License-Identifier: MIT
// The Gate's petState (lane G7): what Kiln.Pets publishes to kiln.pets for each pet (summoned, order, downed, level, health),
// a released pet as gone, and which requests are counted as petState's actions.
using System.Text.Json;
using Kiln;
using Xunit;

namespace Kiln.PetsTests;

public sealed class PetsGateTests
{
    private static PetSnapshot Pet(PetLife life = PetLife.Ready) => new()
    {
        Id = new PetId(new Guid("0f8e1c2a-3b4d-4e5f-8a9b-0c1d2e3f4a5b")), Definition = "kennel:hound", Life = life, WantsSummoned = true,
        RequestedOrder = PetOrder.Stay, Level = 7, Health = 90, HealthMax = 120,
    };

    [Fact]
    public void A_pet_is_published_with_its_state()
    {
        using var j = JsonDocument.Parse(PetsGate.Document(Pet()));
        var p = Assert.Single(j.RootElement.GetProperty("pets").EnumerateArray().ToArray());
        Assert.Equal("0f8e1c2a-3b4d-4e5f-8a9b-0c1d2e3f4a5b", p.GetProperty("id").GetString());
        Assert.True(p.GetProperty("summoned").GetBoolean());
        Assert.Equal(1, p.GetProperty("order").GetInt32());  // stay
        Assert.False(p.GetProperty("downed").GetBoolean());
        Assert.Equal((7, 90, 120), (p.GetProperty("level").GetInt32(), p.GetProperty("health").GetInt32(), p.GetProperty("healthMax").GetInt32()));
        using var d = JsonDocument.Parse(PetsGate.Document(Pet(PetLife.Downed)));
        Assert.True(d.RootElement.GetProperty("pets")[0].GetProperty("downed").GetBoolean());
    }

    [Fact]
    public void A_released_pet_is_gone_and_requests_map_to_actions()
    {
        using var j = JsonDocument.Parse(PetsGate.Document(Pet(PetLife.Released)));
        Assert.Equal("0f8e1c2a-3b4d-4e5f-8a9b-0c1d2e3f4a5b", j.RootElement.GetProperty("gone")[0].GetString());
        Assert.Equal("summon", PetsGate.ActionOf(PetRoster.Kind.Summon));
        Assert.Equal("summon", PetsGate.ActionOf(PetRoster.Kind.LoginSummon));
        Assert.Equal("command", PetsGate.ActionOf(PetRoster.Kind.Command));
        Assert.Null(PetsGate.ActionOf(PetRoster.Kind.Grant));  // not one of petState's actions
    }

    [Fact]
    public void A_tame_attempt_is_published_with_its_steps_and_leaves_when_it_ends()
    {
        var id = new Guid("6f0e2c1a-0000-4000-8000-0000000000a1");
        using var j = JsonDocument.Parse(PetsGate.AttemptDocument(id, 1, 3, ended: false));
        var a = Assert.Single(j.RootElement.GetProperty("attempts").EnumerateArray().ToArray());
        Assert.Equal((id.ToString("D"), 1, 3), (a.GetProperty("id").GetString(), a.GetProperty("progress").GetInt32(), a.GetProperty("steps").GetInt32()));
        using var big = JsonDocument.Parse(PetsGate.AttemptDocument(id, 300, 999, ended: false));
        Assert.Equal(255, big.RootElement.GetProperty("attempts")[0].GetProperty("steps").GetInt32());  // the field's range
        using var gone = JsonDocument.Parse(PetsGate.AttemptDocument(id, 3, 3, ended: true));
        Assert.Equal(id.ToString("D"), gone.RootElement.GetProperty("gone")[0].GetString());
    }
}
