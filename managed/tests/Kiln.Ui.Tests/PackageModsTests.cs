// SPDX-License-Identifier: MIT
using Kiln.PageModsTests;
using Xunit;

namespace Kiln.PackageModsTests;

public sealed class PackageModsTests
{
    [Fact]
    public void Package_icons_and_about_use_the_host_content_view()
    {
        var root = Path.Combine(Path.GetTempPath(), "kiln-package-ui-" + Guid.NewGuid());
        Directory.CreateDirectory(root);
        try
        {
            File.WriteAllText(Path.Combine(root, "kiln.mod.json"), """{"id":"packed","authors":["Maker"],"description":"Package description","icon":"mod-icon.png"}""");
            File.WriteAllBytes(Path.Combine(root, "mod-icon.png"), Kiln.ModIconsTests.ModIconsTests.Png(256, 256));
            var source = root + ".kiln";
            var files = new ModFiles(source, "Package", _ => throw new NotSupportedException(), _ => false, () => [])
                { PhysicalDirectory = root };
            files.Register();
#pragma warning disable KILNX033
            Assert.False(ModIcons.For("kiln", source).IsDefault);
#pragma warning restore KILNX033
            var about = ModAboutCache.Read("kiln", source);
            Assert.Equal("Maker", about.Authors);
            Assert.Equal("Package description", about.Description);
            GC.KeepAlive(files);
        }
        finally { Directory.Delete(root, true); }
    }

    [Fact]
    public void Mods_page_keeps_the_folder_and_conflicting_package_and_shows_the_reason()
    {
        var snapshot = ModCatalog.Read(new CatalogSources
        {
            KilnRoot = Path.Combine(Path.GetTempPath(), "absent-kiln-" + Guid.NewGuid()),
            KilnMods = () => [
                new("packed", "Packed", "1.0.0", "/mods/dev", ModSide.Both, ModState.Loaded, null, [], 0),
                new("packed", "Packed", "1.0.0", "/mods/packed.kiln", ModSide.Both, ModState.Skipped,
                    "a folder also provides mod 'packed' (the folder wins over the .kiln package)", [], -1)],
        });
        var library = new ModsLibrary();
        library.Update(snapshot, new FakeFacts());
        Assert.Equal(2, library.Rows.Count);
        Assert.Equal(2, library.Rows.Select(r => r.Key).Distinct().Count());
        var package = Assert.Single(library.Rows, r => r.Mod.Folder!.EndsWith(".kiln"));
        Assert.Equal(ModPackageState.NotLoaded, package.State);
        var detail = ModDetail.For(package, null, new("client", snapshot, [], false, null, false));
        Assert.Contains("folder wins", detail.Problem);
    }

    [Fact]
    public void Every_refused_package_gets_its_reason_even_after_the_three_name_summary()
    {
        var rows = Enumerable.Range(0, 5).Select(i => new CatalogMod { Engine = "kiln", Id = "broken" + i, Name = "broken" + i,
            Folder = "/mods/broken" + i + ".kiln", State = ModRunState.Failed, Reason = "invalid zip " + i }).ToArray();
        var notices = ModStartNotice.Texts(rows);
        Assert.Equal(5, notices.Count);
        for (var i = 0; i < 5; i++) Assert.Contains("invalid zip " + i, notices[i]);
    }

    [Fact]
    public void Refused_package_toast_contains_the_archive_reason()
    {
        var row = new CatalogMod { Engine = "kiln", Id = "broken", Name = "broken.kiln", Folder = "/mods/broken.kiln",
            State = ModRunState.Failed, Reason = "Invalid .kiln zip: encrypted entry" };
        var toast = ModStartNotice.Text(ModStartNotice.Names([row]));
        Assert.Contains("encrypted entry", toast);
    }
}
