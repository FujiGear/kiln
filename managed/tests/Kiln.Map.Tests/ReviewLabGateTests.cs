// SPDX-License-Identifier: MIT
// The review of lane MAP (dev.32, issue 154): MapActionsLab only on a lab server.
using System.Collections;
using System.Numerics;
using Kiln;
using Xunit;

namespace MapTests;

/// <summary>MapActionsLab serves any mod's action as any connected player: it must stay off on a server that is not a lab
/// server (kiln.json policy "any" and kiln.net's lab port, Kiln's rule for lab-only entries: labbot.join), whatever files
/// someone put in kiln/control.</summary>
public sealed class LabEntryNeedsALabServerTests : MapTestBase
{
    [Fact]
    public void TheSwitchFileAloneDoesNotTurnItOn()
    {
        var root = Path.Combine(Path.GetTempPath(), "kiln-map-lab-" + Guid.NewGuid().ToString("N"));
        var before = KilnPaths.Root;
        try
        {
            KilnPaths.Root = root;
            Directory.CreateDirectory(KilnPaths.Control);
            File.WriteAllText(Path.Combine(KilnPaths.Control, "map.lab"), "");
            Assert.False(MapActionsLab.Enabled);
        }
        finally
        {
            KilnPaths.Root = before;
            try { Directory.Delete(root, true); } catch (IOException) { }
        }
    }
}
