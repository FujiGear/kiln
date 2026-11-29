// SPDX-License-Identifier: MIT
// Review of TAME-2: the round-2 members follow the shape API-SHAPE-2 gives Pets and Taming before 0.2.27 freezes (briefs
// api-shape-2.md C2 and A4): a duration is a TimeSpan (never a double ...Seconds), and an event's cause is a value a mod
// compares with a constant, never free text. Reflection, so the test reads the same before and after the change.
using System.Reflection;
using Kiln;
using Xunit;

namespace Kiln.TamingTests;

public sealed class TamingRound2ShapeTests
{
    private static Type? TypeOf(Type t, string property) => t.GetProperty(property, BindingFlags.Public | BindingFlags.Instance)?.PropertyType;

    [Fact]
    public void A_held_refund_s_hold_is_a_TimeSpan()
    {
        Assert.Equal(typeof(TimeSpan), TypeOf(typeof(TamingDefinition), "HoldRefunds"));
        Assert.Null(TypeOf(typeof(TamingDefinition), "HoldRefundsSeconds"));
    }

    [Fact]
    public void An_owner_view_s_time_left_is_a_TimeSpan()
    {
        Assert.Equal(typeof(TimeSpan), TypeOf(typeof(TamingAttemptView), "TimeLeft"));
        Assert.Null(TypeOf(typeof(TamingAttemptView), "SecondsLeft"));
    }

    [Fact]
    public void A_forfeit_s_causes_are_constants()
    {
        string? Const(string name) => typeof(TamingRefundsForfeitedEvent).GetField(name, BindingFlags.Public | BindingFlags.Static) is { IsLiteral: true } f
            ? (string?)f.GetRawConstantValue() : null;
        Assert.Equal("Expired", Const("Expired"));
        Assert.Equal("WorldEnded", Const("WorldEnded"));
    }

    // a server's time left as a TimeSpan: a value no attempt has (an attempt lasts at most 3600 s) is a malformed view, refused
    // before anything is made of it (TimeSpan.FromSeconds of 1e300 would throw inside the client's channel handler)
    [Fact]
    public void A_view_with_a_time_left_no_attempt_has_is_refused()
    {
        var bytes = TamingViewCodec.Write(new TamingOwnerView(1, 7, 1, [new TamingAttemptView { Attempt = new TameAttemptId(Guid.NewGuid()), Definition = "a:b" }]));
        const int left = 26 + 2 + 16 + 1 + 3 + 1 + 2 + 2 + 1 + 8 + 16;   // header, entry length, then the entry's fields up to the time left
        System.Buffers.Binary.BinaryPrimitives.WriteDoubleLittleEndian(bytes.AsSpan(left), 1e300);
        Assert.Null(TamingViewCodec.Read(bytes, out var error));
        Assert.Equal("time out of range", error);
        System.Buffers.Binary.BinaryPrimitives.WriteDoubleLittleEndian(bytes.AsSpan(left), 12.5);
        Assert.NotNull(TamingViewCodec.Read(bytes, out _));
    }
}
