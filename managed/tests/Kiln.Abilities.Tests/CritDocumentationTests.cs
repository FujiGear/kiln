// SPDX-License-Identifier: MIT
using System.Runtime.CompilerServices;
using System.Xml.Linq;
using Kiln;
using Xunit;

namespace Kiln.AbilitiesTests;

public sealed class CritDocumentationTests
{
    private static XElement Member(string id) => XDocument.Load(
        Path.ChangeExtension(typeof(CritStats).Assembly.Location, ".xml"))
        .Descendants("member").Single(member => (string?)member.Attribute("name") == id);

    [Fact]
    public void ChanceXmlDoesNotExcludeTheGamesEqualZeroRoll()
    {
        var summary = Member("M:Kiln.CritStats.ChanceFor(System.Boolean,System.Boolean,System.Boolean,System.Boolean)").Value;
        Assert.DoesNotContain("0 or less never", summary);
        Assert.Contains("zero roll", summary);
    }

    [Fact]
    public void ChanceGuideDoesNotExcludeTheGamesEqualZeroRoll()
    {
        var guide = File.ReadAllText(GuidePath());
        Assert.DoesNotContain("0 or less never", guide);
        Assert.Contains("zero roll", guide);
    }

    private static string GuidePath([CallerFilePath] string self = "") =>
        Path.GetFullPath(Path.Combine(Path.GetDirectoryName(self)!, "../../../docs/kiln/services/abilities.md"));
}
