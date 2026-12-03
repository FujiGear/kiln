// SPDX-License-Identifier: MIT
using System.Runtime.CompilerServices;
using Xunit;

namespace TerrainTests;

public sealed class BuildGuardMetadataTests
{
    [Theory]
    [InlineData("JobsAvailable", "build.jobs")]
    [InlineData("TransactionsAvailable", "build.transactions")]
    public void Available_guards_cover_their_own_capability_for_mod_analyzers(string property, string capability)
    {
        var root = Root();
        var lines = File.ReadAllLines(Path.Combine(root, "managed", "Kiln.Analyzers", "src", "Kiln.Analyzers", "KilnApis.g.cs"));
        var guard = Assert.Single(lines.Where(l => l.Contains($"P:Kiln.Build.{property}=")));
        var rows = guard.Split('"')[1].Split('=')[1].Split(',');
        Assert.Equal(new[] { capability, "kiln.build" }, rows);
    }

    private static string Root([CallerFilePath] string source = "")
    {
        var directory = Path.GetDirectoryName(source);
        while (directory is not null && !File.Exists(Path.Combine(directory, "VERSION"))) directory = Path.GetDirectoryName(directory);
        return directory ?? throw new InvalidOperationException("no repository above " + source);
    }
}
