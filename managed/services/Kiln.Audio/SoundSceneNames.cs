// SPDX-License-Identifier: MIT
namespace Kiln;

internal static class SoundSceneNames
{
    internal static readonly ReflectedEnum<SoundScene> Map = new("keen::SoundSceneType", sizeof(byte));
    // Listed once: a status read does not scan the enum again.
    internal static readonly SoundScene[] Public = Enum.GetValues<SoundScene>();
    private static int _warned;

    internal static void Warn(string why)
    {
        if (Interlocked.Exchange(ref _warned, 1) == 0) AudioLog.Warn(why);
    }
}
