// SPDX-License-Identifier: MIT
// kiln#93 (Spanish review): a ShroudForge mod that runs only on the other side says where, with the side's own words
// (catalog.sf.side_client / side_server): a language gives the article there ("solo en el cliente"), English stays as
// it was ("It runs on the client only."), and a target Kiln does not know is shown as ShroudForge wrote it.
using System.Runtime.CompilerServices;
using Xunit;

namespace Kiln.ShroudForgeSidesTests;

[Collection(Kiln.FakeUi.UiSerial.Name)]
public sealed class ShroudForgeSidesTests : IDisposable
{
    private readonly string _dir = Path.Combine(Path.GetTempPath(), "kiln-sf-sides-" + Guid.NewGuid().ToString("N"));

    public ShroudForgeSidesTests()
    {
        Directory.CreateDirectory(_dir);
        File.Copy(Path.Combine(RepoRoot(), "runtime", "locales", "es.json"), Path.Combine(_dir, "es.json"));
        KilnText.ResetForTests();
        KilnText.Directory = _dir;
    }

    public void Dispose()
    {
        KilnText.ResetForTests();
        try { Directory.Delete(_dir, true); }
        catch (IOException) { }
    }

    private static string RepoRoot([CallerFilePath] string source = "")
    {
        var d = Path.GetDirectoryName(source);
        while (d is not null && !File.Exists(Path.Combine(d, "VERSION"))) d = Path.GetDirectoryName(d);
        return d ?? throw new InvalidOperationException("no repository above " + source);
    }

    private static string OtherSide(params string[] targets) => KilnText.T("catalog.sf.other_side", ("sides", ModCatalog.SideNames(targets)));
    private static string EmlOtherSide(params string[] targets) => KilnText.T("catalog.sf.eml_other_side", ("sides", ModCatalog.SideNames(targets)));

    [Fact]
    public void English_reads_as_before()
    {
        KilnText.Configure("en");
        Assert.Equal("It runs on the client only.", OtherSide("client"));
        Assert.Equal("It runs on the server only.", OtherSide("server"));
        Assert.Equal("ShroudForge runs it on the client and server only.", EmlOtherSide("client", "server"));
        Assert.Equal("It runs on the dedicated only.", OtherSide("dedicated"));
    }

    [Fact]
    public void Spanish_names_each_side_with_its_article()
    {
        KilnText.Configure("es");
        Assert.Equal("Solo se ejecuta en el cliente.", OtherSide("client"));
        Assert.Equal("Solo se ejecuta en el servidor.", OtherSide("server"));
        Assert.Equal("ShroudForge solo lo ejecuta en el cliente y el servidor.", EmlOtherSide("client", "server"));
        Assert.Equal("Solo se ejecuta en dedicated.", OtherSide("dedicated"));
    }
}
