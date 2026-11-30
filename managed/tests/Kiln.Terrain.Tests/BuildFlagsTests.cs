// SPDX-License-Identifier: MIT
// BuildFlags against kiln.build's native flag bits (kiln_build.h KILN_BUILD_F_*): every native write/shape/prop flag has a
// managed member of the same name and bit, and a member reaches the native writer as its bit. EMBER #20: native
// KILN_BUILD_F_GAME_SAVE (1u << 6, since 0.2.0-dev.31.18) had no member, so a mod passed (BuildFlags)64.
using System.Runtime.CompilerServices;
using System.Text.RegularExpressions;
using Kiln;
using Kiln.TestKit;
using Xunit;

namespace TerrainTests;

[Collection(nameof(BuildGuardTests))]
public sealed class BuildFlagsTests
{
    private static string RepoRoot([CallerFilePath] string source = "")
    {
        var d = Path.GetDirectoryName(source);
        while (d is not null && !File.Exists(Path.Combine(d, "VERSION"))) d = Path.GetDirectoryName(d);
        return d ?? throw new InvalidOperationException("no repository above " + source);
    }

    private static string Pascal(string native) =>
        string.Concat(native.Split('_').Select(w => w[..1] + w[1..].ToLowerInvariant()));

    [Fact]
    public void Every_native_build_flag_has_a_BuildFlags_member_with_its_bit()
    {
        var header = File.ReadAllText(Path.Combine(RepoRoot(), "native", "core", "abi", "services", "kiln_build.h"));
        var flags = Regex.Matches(header, @"KILN_BUILD_F_([A-Z_]+)\s*=\s*1u\s*<<\s*(\d+)")
            .Select(m => (Name: Pascal(m.Groups[1].Value), Bit: 1u << int.Parse(m.Groups[2].Value))).ToArray();
        Assert.Contains(flags, f => f.Name == "GameSave");
        foreach (var (name, bit) in flags)
        {
            Assert.True(Enum.TryParse<BuildFlags>(name, out var member), $"BuildFlags has no {name} (native bit 0x{bit:x})");
            Assert.Equal(bit, (uint)member);
        }
    }

    [Fact]
    public void GameSave_reaches_the_native_writer_as_its_bit()
    {
        FakeBuildTable.Use();
        using var kiln = new KilnHarness();
        kiln.Step(2);
        FakeBuildTable.Reset();
        var box = new CellBox(64, 104, 64, 1, 1, 1);
        var r = kiln.Run(() => Build.Write(box, [Voxel.Of(12)], new BuildOptions { Flags = BuildFlags.GameSave, Journal = false, Label = "game save" }));
        Assert.True(r.Ok);
        Assert.Equal(1u << 6, FakeBuildTable.LastWriteFlags);
    }
}
