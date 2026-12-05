// SPDX-License-Identifier: MIT
// Protected objects (Ops.Protect.cs): a lock by entity or by template and position, what it refuses and for whom, slot
// locks, the team's members kept current, rebinding after a restart (a prop comes back with a new entity id), an object
// that leaves the level, and the requests' rules.
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Admin.Tests;

public sealed class ObjectTests : AdminTest
{
    private const ulong Ann = 76561198000000001, Bo = 76561198000000002;
    private static readonly Guid Chest = Guid.Parse("aaaaaaaa-0000-0000-0000-000000000001"), Door = Guid.Parse("bbbbbbbb-0000-0000-0000-000000000002");
    private readonly ObjectWorldFake _world = new();
    private readonly TeamStore _teams;
    private ObjectLocks _locks;
    private long _now = 1_700_000_000_000;
    private string File => Path.Combine(Dir, "objects.json");

    public ObjectTests()
    {
        _teams = new TeamStore(Path.Combine(Dir, "teams.json"));
        _locks = new ObjectLocks(File, _world, _teams, () => _now, Log);
        _world.Entities[new EntityId(5000)] = (Chest, "Prop_Chest", new WorldPosition(10, 2, 10));
        _world.Entities[new EntityId(5001)] = (Chest, "Prop_Chest", new WorldPosition(11, 2, 10));  // its neighbour, 1 m away
        _world.Entities[new EntityId(5002)] = (Door, "Prop_Door", new WorldPosition(20, 2, 10));
    }

    [Fact]
    public void More_than_256_objects_can_be_protected_and_reloaded()
    {
        for (uint i = 0; i < 257; i++)
        {
            var entity = new EntityId(10_000 + i);
            _world.Entities[entity] = (Chest, "Prop_Chest", new WorldPosition(i, 0, 0));
            _locks.Protect(J.O($$"""{"entity":{{entity.Value}}}"""));
        }
        Assert.Equal(257, _locks.All.Count);
        var loaded = new ObjectLocks(File, _world, _teams, () => _now, Log);
        loaded.Load();
        Assert.Equal(257, loaded.All.Count);
    }

    [Fact]
    public void A_lock_by_entity_refuses_by_default_interact_loot_transfer_and_break_for_strangers()
    {
        var r = _locks.Protect(J.O($$"""{"entity":5000,"players":["{{Ann}}"],"label":"Ann's chest"}"""));
        var o = Assert.Single(_world.Made).Object;
        Assert.Equal(new EntityId(5000), o.Entity);
        Assert.Equal(GameplayActions.Interact | GameplayActions.Loot | GameplayActions.Transfer | GameplayActions.Break, o.Deny);
        Assert.Equal([Ann], o.AllowedSteamIds);
        Assert.True(o.AllowAdmins);
        Assert.Null(o.Slots);
        Assert.Equal("Ann's chest", o.Name);
        Assert.Equal((Chest, "Prop_Chest"), (r.Template, r.TemplateName));
        // the same entity again: the record is replaced, not doubled
        _locks.Protect(J.O("""{"entity":5000,"deny":["transfer"],"slots":[3,1,1],"allowAdmins":false}"""));
        Assert.Single(_locks.All);
        var o2 = _world.Live.Single().Object;
        Assert.Equal((GameplayActions.Transfer, false), (o2.Deny, o2.AllowAdmins));
        Assert.Equal([1, 3], o2.Slots);
        Assert.Empty(o2.AllowedSteamIds);
    }

    [Fact]
    public void A_lock_by_template_and_position_takes_the_nearest_such_entity()
    {
        _locks.Protect(J.O($$"""{"template":"{{Chest}}","x":10.9,"y":2,"z":10}"""));
        Assert.Equal(new EntityId(5001), _world.Made[0].Object.Entity);
        Assert.Contains("no entity of template", Assert.Throws<AdminError>(() => _locks.Protect(J.O($$"""{"template":"{{Chest}}","x":50,"y":2,"z":10}"""))).Message);
        Assert.Contains("protected already", Assert.Throws<AdminError>(() => _locks.Protect(J.O($$"""{"id":"{{_locks.Protect(J.O("""{"entity":5002}""")).Id}}","entity":5001}"""))).Message);
    }

    [Fact]
    public void The_requests_rules()
    {
        Assert.Throws<AdminError>(() => _locks.Protect(J.O("""{"entity":5000,"deny":["build"]}""")));
        Assert.Throws<AdminError>(() => _locks.Protect(J.O("""{"entity":5000,"deny":[]}""")));
        Assert.Throws<AdminError>(() => _locks.Protect(J.O("""{"entity":5000,"team":"t-nope"}""")));
        var red = _teams.Set(J.O($$"""{"name":"Red","members":["{{Ann}}"]}"""));
        Assert.Contains("not both", Assert.Throws<AdminError>(() => _locks.Protect(J.O($$"""{"entity":5000,"team":"{{red.Id}}","players":["{{Bo}}"]}"""))).Message);
        Assert.Throws<AdminError>(() => _locks.Protect(J.O("""{"entity":5000,"slots":[-1]}""")));
        Assert.Throws<AdminError>(() => _locks.Protect(J.O("""{"entity":7}""")));  // a player
        Assert.Throws<AdminError>(() => _locks.Protect(J.O("""{"entity":9999}""")));
        Assert.Throws<AdminError>(() => _locks.Protect(J.O("""{"id":"o-none","entity":5000}""")));
        // Kiln.Gameplay refuses it: nothing kept, an earlier lock on the entity stays as it was
        _world.Refuse = true;
        Assert.Contains("could not be protected", Assert.Throws<AdminError>(() => _locks.Protect(J.O("""{"entity":5000}"""))).Message);
        Assert.Empty(_locks.All);
        Assert.False(System.IO.File.Exists(File));
        _world.Refuse = false;
        var first = _locks.Protect(J.O("""{"entity":5000,"deny":["loot"]}"""));
        _world.Refuse = true;
        Assert.Throws<AdminError>(() => _locks.Protect(J.O("""{"entity":5000,"deny":["break"]}""")));
        Assert.Equal(["loot"], Assert.Single(_locks.All).Deny);
        Assert.False(_world.Made[0].Disposed);
        Assert.Equal(first.Id, _locks.All[0].Id);
    }

    [Fact]
    public void A_team_lock_allows_the_team_s_members_now()
    {
        var red = _teams.Set(J.O($$"""{"name":"Red","members":["{{Ann}}"]}"""));
        _locks.Protect(J.O($$"""{"entity":5000,"team":"{{red.Id}}"}"""));
        _teams.Member(J.O($$"""{"team":"Red","steamId":"{{Bo}}","action":"add"}"""));
        _locks.Refresh();
        Assert.Equal([Ann, Bo], _world.Made[0].Object.AllowedSteamIds);
        _locks.TeamGone(red.Id);
        Assert.Empty(_world.Made[0].Object.AllowedSteamIds);
        Assert.Null(_locks.All[0].Team);
    }

    [Fact]
    public void After_a_restart_the_object_is_found_again_by_template_at_its_spot_with_a_new_entity_id()
    {
        var r = _locks.Protect(J.O($$"""{"entity":5000,"players":["{{Ann}}"],"slots":[0,1]}"""));
        // the restart: the same chests come back with other ids; the world is not there at first
        _world.Entities.Clear();
        _world.Made.Clear();
        _world.Down = true;
        _locks = new ObjectLocks(File, _world, _teams, () => _now, Log);
        _locks.Load();
        Assert.Equal(0, _locks.Rebind());
        _world.Down = false;
        _world.Entities[new EntityId(7100)] = (Chest, "Prop_Chest", new WorldPosition(11, 2, 10));  // the neighbour first
        _world.Entities[new EntityId(7101)] = (Chest, "Prop_Chest", new WorldPosition(10, 2, 10));
        _world.Entities[new EntityId(7102)] = (Door, "Prop_Door", new WorldPosition(10, 2, 10));  // another template on the spot
        Assert.Equal(1, _locks.Rebind());
        var o = Assert.Single(_world.Made).Object;
        Assert.Equal(new EntityId(7101), o.Entity);
        Assert.Equal([Ann], o.AllowedSteamIds);
        Assert.Equal([0, 1], o.Slots);
        Assert.Equal(r.Id, _locks.All[0].Id);
        Assert.Equal(0, _locks.Rebind());  // bound: nothing more
        Assert.True(Backend.Logged($"kiln-admin: protected object {r.Id} (Prop_Chest) is entity 7101"));
    }

    [Fact]
    public void An_object_that_leaves_the_level_loses_its_protection_at_once_and_gets_it_back_at_the_same_spot()
    {
        var r = _locks.Protect(J.O("""{"entity":5000}"""));
        var first = _world.Made[0];
        _locks.Left(new EntityId(5000));
        Assert.True(first.Disposed);
        Assert.Null(_locks.ToJson()[0]!["entity"]);
        Assert.Equal(_now, _locks.ToJson()[0]!["missingSince"]!.GetValue<long>());
        Assert.True(_locks.BoundChanged);
        // id 5000 is another template now; the chest is not there: nothing bound
        _world.Entities[new EntityId(5000)] = (Door, "Prop_Door", new WorldPosition(10, 2, 10));
        _locks.Rebind();
        Assert.Single(_world.Made);
        // the chest stands there again (rebuilt, or the same one back): protected again
        _world.Entities[new EntityId(5100)] = (Chest, "Prop_Chest", new WorldPosition(10.2, 2, 10));
        Assert.Equal(1, _locks.Rebind());
        Assert.Equal(new EntityId(5100), _world.Made[1].Object.Entity);
        // a protection whose check says the entity is gone is dropped and looked for again
        _world.Made[1].Gone = true;
        _world.Entities.Remove(new EntityId(5100));
        Assert.Equal(0, _locks.Rebind());
        Assert.True(_world.Made[1].Disposed);
        Assert.True(Backend.Logged($"kiln-admin: protected object {r.Id} (entity 5000) left the world"));
    }

    [Fact]
    public void Picking_a_locked_object_up_ends_its_lock_so_a_chest_put_on_the_spot_later_is_not_locked()
    {
        var r = _locks.Protect(J.O($$"""{"entity":5000,"players":["{{Ann}}"]}"""));
        _locks.BoundChanged = false;
        Assert.True(_locks.PickedUp(new EntityId(5000), Ann));
        Assert.Empty(_locks.All);
        Assert.True(_world.Made[0].Disposed);
        Assert.True(_locks.BoundChanged);
        Assert.True(Backend.Logged($"kiln-admin: protected object {r.Id} (Prop_Chest, entity 5000) was picked up by"));
        // a stranger's chest of the same template put on the same spot stays theirs
        _world.Entities.Remove(new EntityId(5000));
        _world.Entities[new EntityId(5200)] = (Chest, "Prop_Chest", new WorldPosition(10, 2, 10));
        Assert.Equal(0, _locks.Rebind());
        Assert.Single(_world.Made);
        // the leave-level event may come first in the step: the pick-up still ends the lock
        _locks.Protect(J.O("""{"entity":5001}"""));
        _locks.Left(new EntityId(5001));
        Assert.True(_locks.PickedUp(new EntityId(5001), Bo));
        Assert.Empty(_locks.All);
        // but not long after: by then the id may be another entity's
        _locks.Protect(J.O("""{"entity":5002}"""));
        _locks.Left(new EntityId(5002));
        _now += ObjectLocks.PickUpMs + 1;
        Assert.False(_locks.PickedUp(new EntityId(5002), Bo));
        Assert.Single(_locks.All);
        // an entity that is no lock's
        Assert.False(_locks.PickedUp(new EntityId(4242), Bo));
        // the file keeps only the lock still waiting
        var back = new ObjectLocks(File, _world, _teams, () => _now, Log);
        back.Load();
        Assert.Equal(Door, Assert.Single(back.All).Template);
    }

    [Fact]
    public void The_file_keeps_locks_and_the_ops_answer_the_list()
    {
        Ops.DataDirectory = Dir;
        using var bridge = new Bridge(Path.Combine(Dir, "bridge"), Log);
        var locks = Ops.RegisterObjects(bridge, Log, _teams, _world, () => _now);
        JsonObject? res = null;
        bridge.Execute(J.O($$"""{"op":"objects_protect","entity":5002,"deny":["interact"],"players":["{{Bo}}"],"label":"Gate"}"""), x => res = x);
        Assert.True(res!["ok"]!.GetValue<bool>(), res.ToJsonString());
        var item = Assert.Single(res["data"]!.AsArray())!;
        Assert.Equal(("Gate", 5002u, Door.ToString()), (item["label"]!.GetValue<string>(), item["entity"]!.GetValue<uint>(), item["template"]!.GetValue<string>()));
        var back = new ObjectLocks(File, _world, _teams, () => _now, Log);
        back.Load();
        Assert.Equal(("Gate", new WorldPosition(20, 2, 10)), (back.All[0].Label, back.All[0].Position));
        bridge.Execute(J.O($$"""{"op":"objects_remove","id":"{{item["id"]!.GetValue<string>()}}"}"""), x => res = x);
        Assert.Empty(res!["data"]!.AsArray());
        Assert.True(_world.Made[0].Disposed);
        Assert.Empty(locks.All);
        Assert.True(Backend.Logged("no longer protected"));
    }
}
