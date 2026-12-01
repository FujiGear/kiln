// SPDX-License-Identifier: MIT
using System.Runtime.CompilerServices;

namespace Kiln;

/// <summary>Read-only whole health points per damage type, after mitigation and handler edits. Since
/// 0.2.0-dev.32.9.</summary>
/// <remarks>The engine's post-armour vector supplies the proportions, not another damage calculation. Scale its positive,
/// finite entries to the current amount, floor each share, then give the remaining points to the largest fractional
/// remainders (ties use <see cref="DamageType"/> order). <see cref="Total"/> equals the hit's amount exactly, including
/// <see cref="Unattributed"/> when no type proportions exist. Integer storage keeps that guarantee even above float's
/// exact-integer range. These are the hit's requested points, not health lost after overkill or later cancellation.</remarks>
public readonly struct DamageAmounts
{
    [InlineArray(DamageTypes.Count)]
    private struct Values
    {
        private int _first;
    }

    private readonly Values _v;

    /// <summary>Points of one type; 0 for a value outside the enum.</summary>
    public int this[DamageType type] => (uint)type < DamageTypes.Count ? _v[(int)type] : 0;

    /// <summary>Points without known type proportions (Kiln true damage, an older runtime, or a zero engine vector
    /// changed to a nonzero amount). Never invented from a weapon's ratio.</summary>
    public int Unattributed { get; }

    /// <summary>The sum of all types and <see cref="Unattributed"/>; exactly the current amount, or 0 when canceled.</summary>
    public int Total
    {
        get
        {
            var total = Unattributed;
            for (var i = 0; i < DamageTypes.Count; i++) total += _v[i];
            return total;
        }
    }

    private DamageAmounts(DamageVector weights, int amount, bool healing)
    {
        if (amount <= 0) return;
        if (healing)
        {
            _v[(int)DamageType.Healing] = amount;
            return;
        }
        var sum = 0d;
        for (var i = 0; i < DamageTypes.Count; i++)
        {
            var w = weights[(DamageType)i];
            if (i != (int)DamageType.Healing && float.IsFinite(w) && w > 0) sum += w;
        }
        if (sum == 0)
        {
            Unattributed = amount;
            return;
        }
        Span<double> remainders = stackalloc double[DamageTypes.Count];
        var left = amount;
        for (var i = 0; i < DamageTypes.Count; i++)
        {
            var w = weights[(DamageType)i];
            var share = i != (int)DamageType.Healing && float.IsFinite(w) && w > 0 ? amount * (double)w / sum : 0;
            _v[i] = (int)Math.Floor(share);
            left -= _v[i];
            remainders[i] = share - _v[i];
        }
        while (left > 0)
        {
            var best = 0;
            for (var i = 1; i < DamageTypes.Count; i++)
                if (remainders[i] > remainders[best]) best = i;
            _v[best]++;
            remainders[best] = -1;
            left--;
        }
    }

    internal static DamageAmounts Scale(DamageVector weights, int amount, bool healing = false) => new(weights, amount, healing);

    /// <summary>The nonzero type names and whole points, plus unattributed points when present.</summary>
    public override string ToString()
    {
        var parts = new List<string>();
        for (var i = 0; i < DamageTypes.Count; i++)
            if (_v[i] != 0) parts.Add($"{DamageTypes.DisplayNameOf((DamageType)i)} {_v[i]}");
        if (Unattributed != 0) parts.Add($"Unattributed {Unattributed}");
        return parts.Count == 0 ? "none" : string.Join(", ", parts);
    }
}
