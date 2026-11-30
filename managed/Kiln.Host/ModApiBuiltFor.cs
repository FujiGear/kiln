// SPDX-License-Identifier: MIT
// The mod API version a mod was made for (ModContext.BuiltForApi): what a service compares with the release that changed a default, so
// that a mod published before keeps the behaviour it was made with (Kiln.Ui's backdrop behind windows, 0.2.0-dev.32.2). The same
// signals and parsing as the Gate's generation (GateGeneration.cs), without the "gate" flag.
namespace Kiln.Host;

internal static class ModApiBuiltFor
{
    /// <summary><c>kilnBuild.api</c> (the Kiln.Api the mod compiled against), else the lowest version <c>apiVersion</c> admits;
    /// null when neither reads. A pre-release counts as its release (major.minor.patch only).</summary>
    public static Version? Of(Manifest m)
    {
        var v = m.BuiltWith?.Api is { } api && GateGeneration.Parse(api) is { } built ? built : GateGeneration.Floor(m.ApiVersion);
        if (v is not { } x || x.Major > int.MaxValue || x.Minor > int.MaxValue || x.Patch > int.MaxValue) return null;
        return new Version((int)x.Major, (int)x.Minor, (int)x.Patch);
    }
}
