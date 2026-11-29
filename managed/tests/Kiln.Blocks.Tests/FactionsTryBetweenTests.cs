// SPDX-License-Identifier: MIT
using System.Reflection;
using System.Runtime.InteropServices;
using Xunit;

namespace Kiln.Blocks.Tests;

/// <summary>Factions.TryBetween (since 0.2.0-dev.31.35, Living Legends): what Factions.Between answers, null where Between
/// throws (a factionless target such as a pot or a crate, kiln.npcai off or refusing). Over a fake kiln.npcai table; the
/// native query itself is kiln.npcai's host tests.</summary>
public sealed unsafe class FactionsTryBetweenTests : IDisposable
{
    private static readonly FieldInfo TableField = typeof(AiNative).GetField("_t", BindingFlags.Static | BindingFlags.NonPublic)!;
    private static readonly FieldInfo LookedField = typeof(AiNative).GetField("_looked", BindingFlags.Static | BindingFlags.NonPublic)!;
    private readonly object? _table = TableField.GetValue(null), _looked = LookedField.GetValue(null);
    private AiNative.Table* _fake;

    // entity 10 fights 20 and is friends with 30; 40 is factionless (a pot); 50 makes the table answer "unavailable"
    [UnmanagedCallersOnly]
    private static int Query(uint a, uint b, uint* hostile, uint* friendly)
    {
        if (a == 40 || b == 40) return AiNative.NotFound;
        if (a == 50 || b == 50) return AiNative.Unavailable;
        if (a == 0 || b == 0) return AiNative.InvalidArgument;
        *hostile = a == 10 && b == 20 ? 1u : 0u;
        *friendly = a == 10 && b == 30 ? 1u : 0u;
        return AiNative.Ok;
    }

    private void Install()
    {
        _fake = (AiNative.Table*)NativeMemory.AllocZeroed((nuint)sizeof(AiNative.Table));
        _fake->HeaderSize = (uint)sizeof(AiNative.Table);
        _fake->HeaderVersion = AiNative.Version;
        _fake->Query = &Query;
        TableField.SetValue(null, Pointer.Box(_fake, typeof(AiNative.Table*)));
        LookedField.SetValue(null, true);
    }

    public void Dispose()
    {
        TableField.SetValue(null, _table);
        LookedField.SetValue(null, _looked);
        if (_fake != null) NativeMemory.Free(_fake);
    }

    [Fact]
    public void TryBetweenAnswersAsBetweenAndNullWhereBetweenThrows()
    {
        Install();
        Assert.Equal((true, false), Factions.Between(new EntityId(10), new EntityId(20)));
        Assert.Equal((true, false), Factions.TryBetween(new EntityId(10), new EntityId(20)));
        Assert.Equal((false, true), Factions.TryBetween(new EntityId(10), new EntityId(30)));
        // a factionless target (a pot, a crate): Between throws, TryBetween answers null
        Assert.Throws<KeyNotFoundException>(() => Factions.Between(new EntityId(10), new EntityId(40)));
        Assert.Null(Factions.TryBetween(new EntityId(10), new EntityId(40)));
        Assert.Throws<NotSupportedException>(() => Factions.Between(new EntityId(50), new EntityId(10)));
        Assert.Null(Factions.TryBetween(new EntityId(50), new EntityId(10)));
        Assert.Throws<ArgumentException>(() => Factions.Between(EntityId.None, new EntityId(10)));
        Assert.Null(Factions.TryBetween(EntityId.None, new EntityId(10)));
    }

    [Fact]
    public void TryBetweenWithoutKilnNpcaiIsNull()
    {
        TableField.SetValue(null, Pointer.Box(null, typeof(AiNative.Table*)));
        LookedField.SetValue(null, true);
        Assert.ThrowsAny<NotSupportedException>(() => Factions.Between(new EntityId(10), new EntityId(20)));
        Assert.Null(Factions.TryBetween(new EntityId(10), new EntityId(20)));
    }
}
