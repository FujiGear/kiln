// SPDX-License-Identifier: MIT
// A creature that keeps a game body's animation: NpcCompiler takes the graph's states through the registry views (the
// Gate's one reader, dev.32 round 3 G3b): the graph view's entry of the catalog's graph GUID (guid:), its usedInputIds; no
// longer from offset 0x28 of the graph resource's bytes. Old mods keep their checks: the states are the ones the byte reader gave
// over the same ids, and where the views do not read (not open yet, no entry) the states stay unknown, as they were when the
// resource was not readable.
using System.Buffers.Binary;
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Blocks.Tests;

[Collection("gate reads")]
public sealed class NpcGameGraphTests : IDisposable
{
    private readonly RegistryReadsFake _views = new();
    private readonly Func<string, CreatureTemplate?> _was = NpcCompiler.GameTemplate;
    private static readonly Guid GraphGuid = new("6f0c2a1e-9b77-4d30-8e51-2d6a0c7b1f44");
    private static readonly Guid OtherGraph = new("3c5e2b10-4f1a-4c6e-9d2b-7a1e0f9c3d21");

    public NpcGameGraphTests() => RegistryReads.Override = _views;

    public void Dispose()
    {
        RegistryReads.Override = null;
        NpcCompiler.GameTemplate = _was;
    }

    private static CreatureTemplate Template(string name, Guid? graph = null) =>
        new(Guid.NewGuid(), name, "", CreatureKind.Enemy, CreatureFlags.None, Faction.None, 1, 1, 0, Guid.Empty, Guid.Empty, 0, 0, 1, 1, Guid.Empty, graph ?? GraphGuid);

    private void Catalog(params CreatureTemplate[] ts) =>
        NpcCompiler.GameTemplate = name => ts.FirstOrDefault(t => string.Equals(t.Name, name, StringComparison.OrdinalIgnoreCase));

    private RegistryReadsFake Graph(Guid graph, string graphId, params uint[] ids) =>
        _views.Named(NpcGameGraph.GraphView, $"guid:{graph}", graphId)
              .Value(NpcGameGraph.GraphView, graphId, NpcGameGraph.InputsField, new JsonArray(ids.Select(i => (JsonNode?)JsonValue.Create(i)).ToArray()));

    // What NpcCompiler made of the bytes before G3b (its own reader at +0x28), over a resource that holds `ids` there.
    private static Dictionary<string, uint> OldReader(uint[] ids)
    {
        var raw = new byte[0x30 + 4 * ids.Length];
        BinaryPrimitives.WriteInt32LittleEndian(raw.AsSpan(0x28), 8);   // the array starts 8 bytes after the field
        BinaryPrimitives.WriteInt32LittleEndian(raw.AsSpan(0x2c), ids.Length);
        for (var i = 0; i < ids.Length; i++) BinaryPrimitives.WriteUInt32LittleEndian(raw.AsSpan(0x30 + 4 * i), ids[i]);
        var states = new Dictionary<string, uint>(StringComparer.Ordinal);
        var rel = BitConverter.ToInt32(raw, 0x28);
        var count = BitConverter.ToInt32(raw, 0x2c);
        var at = 0x28 + rel;
        for (var i = 0; i < count && at + 4 * i + 4 <= raw.Length; i++)
        {
            var h = BitConverter.ToUInt32(raw, at + 4 * i);
            var engine = AnimState.Engine.FirstOrDefault(e => e.Hash == h).Name;
            states[engine ?? $"0x{h:x8}"] = h;
        }
        return states;
    }

    [Fact]
    public void A_game_graphs_states_come_through_the_views_and_equal_what_the_byte_reader_gave()
    {
        uint[] ids = [0x1A8DBBBB, 0x28689701, 0x1490BED7, 0xdeadbeef, 0x00000007];   // Walk, Run, Idle, two of the game's own
        Catalog(Template("Enemy_Test_Melee"));
        Graph(GraphGuid, "game:anim_graph_test", ids);

        var g = NpcCompiler.GameGraph("Enemy_Test_Melee");

        Assert.NotNull(g);
        Assert.True(g!.Game);
        Assert.Equal(GraphGuid, g.Guid);
        Assert.Equal(OldReader(ids), g.States.ToDictionary(x => x.Key, x => x.Value.Hash));
        Assert.Equal("Walk", g.States["Walk"].Engine);
        Assert.Null(g.States["0xdeadbeef"].Engine);
    }

    [Fact]
    public void The_ids_are_read_from_the_view_field_the_games_reflection_gives_the_old_offset()
    {
        // review of G3b: the old read at +0x28 is AnimationGraphResource2_0.usedInputIds, a
        // keen::anim_graph::runtime_graph::ParameterList {parameterIds: BlobArray<keen::HashKey32>} (the game's reflection, client
        // and server; tools/kfc/kfc/animgraph.py's plist, playeranim's merge.cpp). A struct is no field of a view: the views derive
        // its list, "usedInputIds.parameterIds" (a HashKey32 reads as its value), and refuse "usedInputIds" as no field, as here.
        uint[] ids = [0x1490BED7, 0x1A8DBBBB, 0xdeadbeef];   // Idle, Walk, one of the game's own
        Catalog(Template("Enemy_Real_Shape"));
        _views.Named(NpcGameGraph.GraphView, $"guid:{GraphGuid}", "game:anim_graph_real")
              .Value(NpcGameGraph.GraphView, "game:anim_graph_real", "usedInputIds.parameterIds", new JsonArray(ids.Select(i => (JsonNode?)JsonValue.Create(i)).ToArray()))
              .Refuse(NpcGameGraph.GraphView, "game:anim_graph_real", "usedInputIds", RegistryReads.NotFound,
                      "animationGraphResource20 has no field usedInputIds on this game build");

        var g = NpcCompiler.GameGraph("Enemy_Real_Shape")!;

        Assert.Equal(OldReader(ids), g.States.ToDictionary(x => x.Key, x => x.Value.Hash));
        Assert.Equal("Idle", g.States["Idle"].Engine);
    }

    [Fact]
    public void Each_template_reads_the_graph_of_its_own_graph_guid_never_by_a_name()
    {
        // the views' guid: selector (review of J1d) on the graph view: two templates named alike read their own graphs; two that
        // share a graph read the same states
        var a = Template("Enemy_Twin");
        var b = Template("Enemy_Twin", OtherGraph);
        Graph(GraphGuid, "game:graph_a", 0x1A8DBBBB);
        Graph(OtherGraph, "game:graph_b", 0x28689701);
        Catalog(a);
        Assert.Equal(["Walk"], NpcCompiler.GameGraph("Enemy_Twin")!.States.Keys);
        Catalog(b);
        Assert.Equal(["Run"], NpcCompiler.GameGraph("Enemy_Twin")!.States.Keys);
        Assert.Equal(OtherGraph, NpcCompiler.GameGraph("Enemy_Twin")!.Guid);
        Assert.All(_views.AskedSelects, x => Assert.StartsWith("guid:", x));   // by GUID, never by a debug name
    }

    [Fact]
    public void Where_the_views_do_not_read_the_states_stay_unknown_as_for_an_unreadable_resource()
    {
        Catalog(Template("Enemy_Early"), Template("Enemy_Unnamed"), Template("Enemy_Odd"));
        // before the registry stage: the views are not open yet
        _views.RefuseSelect(NpcGameGraph.GraphView, RegistryReads.Unavailable, "the game's resources are not loaded yet (views open once Kiln's registry stage has run)");
        var early = NpcCompiler.GameGraph("Enemy_Early");
        Assert.NotNull(early);
        Assert.Equal(GraphGuid, early!.Guid);
        Assert.Empty(early.States);

        var views = new RegistryReadsFake();
        RegistryReads.Override = views;
        // no graph entry has its GUID; an entry whose ids do not read
        Catalog(Template("Enemy_Unnamed", OtherGraph), Template("Enemy_Odd"));
        views.Entries(NpcGameGraph.GraphView).Named(NpcGameGraph.GraphView, $"guid:{GraphGuid}", "game:graph_odd")
             .Refuse(NpcGameGraph.GraphView, "game:graph_odd", NpcGameGraph.InputsField, RegistryReads.Unavailable, "animationGraphResource20.usedInputIds: not on this build");
        Assert.Empty(NpcCompiler.GameGraph("Enemy_Unnamed")!.States);
        Assert.Empty(NpcCompiler.GameGraph("Enemy_Odd")!.States);
        Assert.Null(NpcCompiler.GameGraph("Enemy_Not_In_The_Catalog"));
    }
}
