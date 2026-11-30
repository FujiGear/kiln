// SPDX-License-Identifier: MIT
using System.Xml.Linq;
using Xunit;

namespace Kiln.Contract.Tests;

public sealed class GameDataSectionTests
{
    [Fact]
    public void Section_8_is_balance_and_routes_to_its_game_data_registry()
    {
        var section = (GameDataSection)8;
        Assert.Equal("balance", section.ToString().ToLowerInvariant());
        Assert.Equal(section, Content.GameData(section).Section);
        Assert.Same(Content.GameData(section), Content.GameData(section));
    }

    [Fact]
    public void Balance_section_documents_its_first_release()
    {
        var docs = XDocument.Load(Path.ChangeExtension(typeof(Content).Assembly.Location, ".xml"));
        var member = Assert.Single(docs.Descendants("member"),
            element => (string?)element.Attribute("name") == "F:Kiln.GameDataSection.Balance");
        Assert.Contains("Since 0.2.0-dev.32.2", member.Value);
    }
}
