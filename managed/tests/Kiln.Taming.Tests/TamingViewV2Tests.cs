// SPDX-License-Identifier: MIT
// dev.32 displayname-reg (owner 11-29: "add it as v2"): kiln:taming v2 carries the target's name and its source in each
// attempt's entry. A v1 reader (0.2.0-dev.32 beta 2) refuses any first byte but 1, so the server writes v2 only to a game
// whose hello says it reads it (handshake property kiln.taming.view), v1 to every other; a v2 reader reads both, and a v1
// view names its target by its entity id.
using System.Buffers.Binary;
using Kiln;
using Xunit;
using static Kiln.TamingTests.TamingFixture;

namespace Kiln.TamingTests;

public sealed class TamingViewV2Tests
{
    private static TamingAttemptView Sample(string? name = "Wolf", DisplayNameSource source = DisplayNameSource.Catalog) => new()
    {
        Attempt = new TameAttemptId(Guid.NewGuid()), Definition = "mod-a:wolf", State = TamingState.Active, CompletedSteps = 1, TotalSteps = 3, NextStep = "feed",
        Revision = 4, StepChallenge = Guid.NewGuid(), TimeLeft = TimeSpan.FromSeconds(12.5), Target = 500, HeldRefunds = 2,
        Spent = [new TamingCostView(new ItemId(0xb59dfc2c), 2, CostState.Committed)], DisplayName = name, DisplayNameSource = source,
    };

    // the first entry's length (after the 26-byte header: protocol, epoch, session, sequence, count)
    private static int EntryLength(byte[] view) => BinaryPrimitives.ReadUInt16LittleEndian(view.AsSpan(26));

    [Fact]
    public void A_v2_view_carries_the_target_s_name_and_its_source()
    {
        var a = Sample();
        var bytes = TamingViewCodec.Write(new TamingOwnerView(7, 0x1234, 9, [a]), TamingViewCodec.Protocol2);
        Assert.Equal(2, bytes[0]);
        var b = Assert.Single(TamingViewCodec.Read(bytes, out var error)!.Attempts);
        Assert.Null(error);
        Assert.Equal(("Wolf", DisplayNameSource.Catalog), (b.DisplayName, b.DisplayNameSource));
        Assert.Equal(a with { Spent = [] }, b with { Spent = [] });
    }

    [Fact]
    public void A_v1_view_is_beta_2_s_bytes_and_names_its_target_by_its_entity()
    {
        var v = new TamingOwnerView(7, 0x1234, 9, [Sample()]);
        var v1 = TamingViewCodec.Write(v);
        Assert.Equal(v1, TamingViewCodec.Write(v, TamingViewCodec.Protocol1));
        Assert.Equal(1, v1[0]);
        var v2 = TamingViewCodec.Write(v, TamingViewCodec.Protocol2);
        // v2 is v1's header and entry, then the name and its source (v1 is the betas' layout: no byte of the name in it)
        Assert.Equal(EntryLength(v1) + 1 + "Wolf".Length + 1, EntryLength(v2));
        Assert.Equal(v1.AsSpan(1, 25).ToArray(), v2.AsSpan(1, 25).ToArray());
        Assert.Equal(v1.AsSpan(28).ToArray(), v2.AsSpan(28, EntryLength(v1)).ToArray());
        Assert.Equal(28 + EntryLength(v1), v1.Length);
        var b = Assert.Single(TamingViewCodec.Read(v1, out var error)!.Attempts);
        Assert.Null(error);
        Assert.Equal(("Entity 000001f4", DisplayNameSource.Derived), (b.DisplayName, b.DisplayNameSource));
    }

    [Fact]
    public void A_view_with_no_target_name_sends_none_and_a_bad_one_is_refused()
    {
        var none = TamingViewCodec.Write(new TamingOwnerView(1, 5, 1, [Sample(name: null)]), TamingViewCodec.Protocol2);
        var b = Assert.Single(TamingViewCodec.Read(none, out _)!.Attempts);
        Assert.Equal(("Entity 000001f4", DisplayNameSource.Derived), (b.DisplayName, b.DisplayNameSource));
        Assert.Equal("Entity 000001f4", new TamingAttemptView { Target = 500, DisplayName = "   " }.DisplayName);
        Assert.Equal("Unnamed", new TamingAttemptView().DisplayName);
        // a source no Kiln has
        var bad = TamingViewCodec.Write(new TamingOwnerView(1, 5, 1, [Sample()]), TamingViewCodec.Protocol2);
        bad[^1] = 9;
        Assert.Null(TamingViewCodec.Read(bad, out var error));
        Assert.Equal("value out of range", error);
        // a name is cut at 128 bytes, never inside a character
        var longName = new string('é', 100);
        var cut = Assert.Single(TamingViewCodec.Read(TamingViewCodec.Write(new TamingOwnerView(1, 5, 1, [Sample(longName)]), TamingViewCodec.Protocol2), out _)!.Attempts);
        Assert.Equal(new string('é', 64), cut.DisplayName);
        Assert.Throws<ArgumentOutOfRangeException>(() => TamingViewCodec.Write(new TamingOwnerView(1, 5, 1, []), 3));
    }

    [Theory]
    [InlineData(null, 1)]
    [InlineData("1", 1)]
    [InlineData("2", 2)]
    [InlineData("7", 2)]
    [InlineData("two", 1)]
    [InlineData("-2", 1)]
    public void A_game_s_hello_says_which_view_it_reads(string? property, byte expected)
    {
        var properties = new Dictionary<string, string>();
        if (property is not null) properties[TamingViewCodec.ViewProperty] = property;
        Assert.Equal(expected, TamingViewCodec.ProtocolOf(properties));
    }

    [Fact]
    public void The_server_names_the_target_in_v2_only_to_a_game_that_reads_it()
    {
        var f = new TamingFixture().With(Def(new FeedStep(Bait, 1), new FeedStep(Bait, 1)));
        f.World.Targets[f.Wolf.Id] = f.World.Targets[f.Wolf.Id] with { DisplayName = "Wolf", DisplayNameSource = DisplayNameSource.Catalog };
        Assert.True(f.Begin().Ok);
        var mine = Assert.Single(f.Engine.ViewsOf(f.A));
        Assert.Equal(("Wolf", DisplayNameSource.Catalog), (mine.DisplayName, mine.DisplayNameSource));
        var sent = new List<byte[]>();
        new TamingViewPublisher { NewToken = () => 1 }.Step([(f.A, 5)], f.Engine.ViewsOf, 1, 100, (_, b) => { sent.Add(b); return true; },
            protocolOf: _ => TamingViewCodec.Protocol2);
        new TamingViewPublisher { NewToken = () => 1 }.Step([(f.A, 5)], f.Engine.ViewsOf, 1, 100, (_, b) => { sent.Add(b); return true; });
        Assert.Equal([2, 1], sent.Select(b => (int)b[0]));
        Assert.Equal("Wolf", TamingViewCodec.Read(sent[0], out _)!.Attempts[0].DisplayName);
        Assert.Equal("Entity " + f.Wolf.Id.Value.ToString("x8"), TamingViewCodec.Read(sent[1], out _)!.Attempts[0].DisplayName);
    }

    [Fact]
    public void A_target_the_world_names_nothing_of_is_named_by_its_entity()
    {
        var f = new TamingFixture().With(Def(new FeedStep(Bait, 1)));
        Assert.True(f.Begin().Ok);
        var mine = Assert.Single(f.Engine.ViewsOf(f.A));
        Assert.Equal(DisplayNameSource.Derived, mine.DisplayNameSource);
        Assert.False(string.IsNullOrWhiteSpace(mine.DisplayName));
    }
}
