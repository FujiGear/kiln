// SPDX-License-Identifier: MIT
using System.IO.Compression;
using System.Text;
using Kiln.Host;
using Xunit;

namespace Kiln.Host.Tests;

public sealed class PackageFilesTests : ModsFixture
{
    [Theory]
    [InlineData(false)]
    [InlineData(true)]
    public void Folder_and_package_files_have_the_same_read_only_relative_view(bool package)
    {
        var folder = WriteManifest("files", """{"id":"files","version":"1.0.0","apiVersion":"0.2"}""");
        Directory.CreateDirectory(Path.Combine(folder, "blocks", "nested"));
        File.WriteAllText(Path.Combine(folder, "blocks", "nested", "value.json"), "content");
        if (package) { ZipFile.CreateFromDirectory(folder, folder + ".kiln"); Directory.Delete(folder, true); }
        using var mods = NewManager(new FakeHost());
        mods.LoadAll();
        var context = Assert.Single(mods.Mods).ModContext;
        Assert.Equal("content", Encoding.UTF8.GetString(context.Files.ReadAllBytes("blocks/nested/value.json")));
        Assert.True(context.Files.Exists("blocks/nested/value.json"));
        Assert.False(context.Files.Exists("missing"));
        Assert.Equal(["blocks/nested/value.json"], context.Files.Enumerate("blocks"));
        using var stream = context.Files.Open("blocks/nested/value.json");
        Assert.False(stream.CanWrite);
        Assert.Throws<ArgumentException>(() => context.Files.Open("../outside"));
        Assert.Throws<ArgumentException>(() => context.Files.Exists("C:/outside"));
        Assert.False(string.IsNullOrEmpty(context.Files.DisplayName));
        Assert.Equal(Path.Combine(DataDir, "files"), context.DataDirectory);
        Directory.CreateDirectory(context.DataDirectory);
        File.WriteAllText(Path.Combine(context.DataDirectory, "state"), "saved");
        Assert.False(context.Files.Exists("state"));
    }
}
