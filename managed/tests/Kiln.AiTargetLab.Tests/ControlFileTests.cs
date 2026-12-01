// SPDX-License-Identifier: MIT
using AiTargetLab;
using Kiln.TestKit;
using Xunit;

namespace Kiln.AiTargetLab.Tests;

public sealed class ControlFileTests
{
    [Fact]
    public void NoControlFileRegistersNoCommand()
    {
        using var kiln = new KilnHarness();
        kiln.Load<AiTargetLabMod>(new ModManifest("aitarget-lab").Set("gate", 1));
        kiln.Step();
        Assert.Null(kiln.Run(() => Commands.Find("ait")));
    }

    [Fact]
    public void RemovingTheControlFileStopsTheRegisteredCommand()
    {
        using var kiln = new KilnHarness();
        var dir = Path.Combine(kiln.DataDirectory, "aitarget-lab");
        Directory.CreateDirectory(dir);
        var enable = Path.Combine(dir, "enable");
        File.WriteAllText(enable, "lab");
        kiln.Load<AiTargetLabMod>(new ModManifest("aitarget-lab").Set("gate", 1));
        kiln.Step();
        Assert.NotNull(kiln.Run(() => Commands.Find("ait")));
        File.Delete(enable);
        var result = kiln.RunCommand("ait run");
        Assert.Contains(result.Output, line => line.Contains("control file is absent", StringComparison.Ordinal));
        Assert.DoesNotContain("aitarget-lab: summary:", kiln.ReadLogFile());
    }
}
