// SPDX-License-Identifier: MIT
using System.Text.Json;
using Kiln;
using Xunit;

namespace MarkersTests;

public sealed class TextStylesTests : MarkersFixture
{
    private const string OldJson = """{"id":"name","position":{"x":1,"y":2,"z":3},"text":"Player","surfaces":["world"]}""";

    [Theory]
    [InlineData("none")]
    [InlineData("playerName")]
    [InlineData("mapPlayerName")]
    [InlineData("mapLabel")]
    [InlineData("placeName")]
    [InlineData("bossName")]
    [InlineData("title")]
    [InlineData("notice")]
    [InlineData("hint")]
    public void Named_styles_and_hidden_icon_round_trip(string style)
    {
        var spec = MarkerSpec.FromJson(OldJson[..^1] + $",\"textStyle\":\"{style}\",\"showIcon\":false}}");
        using var json = JsonDocument.Parse(spec.ToJson());
        Assert.Equal(style, json.RootElement.GetProperty("textStyle").GetString());
        Assert.False(json.RootElement.GetProperty("showIcon").GetBoolean());
        Assert.Equal(spec, MarkerSpec.FromJson(spec.ToJson()));
    }

    [Fact]
    public void Absent_options_keep_the_old_look_and_round_trip()
    {
        var spec = MarkerSpec.FromJson(OldJson);
        using var json = JsonDocument.Parse(spec.ToJson());
        Assert.Equal("none", json.RootElement.GetProperty("textStyle").GetString());
        Assert.True(json.RootElement.GetProperty("showIcon").GetBoolean());
        Assert.Equal(spec, MarkerSpec.FromJson(spec.ToJson()));
    }

    [Fact]
    public void Defaults_and_options_reach_both_native_calls()
    {
        var mod = Mod("styles.mod", 77);
        var old = MarkerSpec.FromJson(OldJson);
        Assert.Equal(MarkerTextStyle.None, old.TextStyle);
        Assert.True(old.ShowIcon);
        Assert.True(As(mod, () => Markers.Set(old)).Ok);
        Assert.Equal((104u, 0u, (byte)1), (FakeMarkers.Specs[^1].Size, FakeMarkers.Specs[^1].TextStyle, FakeMarkers.Specs[^1].ShowIcon));
        var styled = old with { TextStyle = MarkerTextStyle.PlayerName, ShowIcon = false };
        Assert.True(As(mod, () => Markers.Set(styled)).Ok);
        Assert.Equal((1u, (byte)0), (FakeMarkers.Specs[^1].TextStyle, FakeMarkers.Specs[^1].ShowIcon));
        Assert.True(As(mod, () => Markers.Send(EntityId.None, styled)).Committed);
        Assert.Equal((1u, (byte)0), (FakeMarkers.Specs[^1].TextStyle, FakeMarkers.Specs[^1].ShowIcon));
        Assert.Equal(typeof(uint), Enum.GetUnderlyingType(typeof(MarkerTextStyle)));
        Assert.Equal(Enumerable.Range(0, 9).Select(i => (uint)i), Enum.GetValues<MarkerTextStyle>().Select(v => (uint)v));
    }

    [Fact]
    public void A_table_alone_does_not_claim_the_native_style_capability()
    {
        // An older kiln.markers table has no style capability row. Only the native side knows its render tail.
        MarkersCaps.Rows.Refresh();
        Assert.False(Capabilities.Is("markers.text_styles"));
    }

    [Theory]
    [InlineData("\"textStyle\":\"unknown\"")]
    [InlineData("\"textStyle\":1")]
    [InlineData("\"showIcon\":\"false\"")]
    [InlineData("\"showIcon\":null")]
    public void Wrong_option_types_and_names_are_rejected(string field) =>
        Assert.Throws<ArgumentException>(() => MarkerSpec.FromJson(OldJson[..^1] + "," + field + "}"));
}

public sealed class TextStylesWithoutServiceTests() : MarkersFixture(table: false)
{
    [Fact]
    public void The_optional_style_row_is_native_owned_even_before_the_table_appears()
    {
        MarkersCaps.Rows.Refresh();
        Assert.False(Capabilities.Is("markers.text_styles"));
        // A managed negative claim here would mask the native positive claim if the service starts late.
        Assert.False(Capabilities.TryGetRow("markers.text_styles", out _));
    }
}
