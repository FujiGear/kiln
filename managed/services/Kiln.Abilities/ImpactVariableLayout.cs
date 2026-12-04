// SPDX-License-Identifier: MIT
namespace Kiln;

internal static class ImpactVariableLayout
{
    // Independent readers: a lost data offset must not hold VariableType.
    internal static readonly ReflectedShape Data = new("keen::ImpactVariable", ("size", sizeof(ushort)), ("offsetInBytes", sizeof(ushort)));
    internal static readonly ReflectedShape Type = new("keen::ImpactVariable", ("type.value", sizeof(uint)));
    private static int _warned;
    internal static void Warn(string why)
    {
        if (Interlocked.Exchange(ref _warned, 1) == 0) Backend.Current.Log(0, LogLevel.Warn, why);
    }
}
