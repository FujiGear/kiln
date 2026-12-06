// SPDX-License-Identifier: MIT
using System.IO.Compression;
using System.Text;
using Kiln.Host;
using Xunit;

namespace Kiln.Host.Tests;

public sealed class PackageFilesTests : ModsFixture
{
    [Fact]
    public void Folder_view_follows_root_directory_and_file_links()
    {
        var folder = Directory.CreateDirectory(Path.Combine(Root, "files")).FullName;
        var target = Directory.CreateDirectory(Path.Combine(Root, "other")).FullName;
        File.WriteAllText(Path.Combine(target, "value"), "test");
        var files = new ModFiles(folder, "test");
        try
        {
            Directory.CreateSymbolicLink(Path.Combine(folder, "linked"), target);
            File.CreateSymbolicLink(Path.Combine(folder, "file"), Path.Combine(target, "value"));
            Directory.CreateSymbolicLink(Path.Combine(target, "loop"), target);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or PlatformNotSupportedException)
        { Assert.Skip("this platform or account cannot create links: " + e.Message); }
        Assert.Equal("test", files.ReadText("linked/value"));
        Assert.Equal("test", files.ReadText("file"));
        Assert.True(files.Exists("file"));
        Assert.Empty(files.Enumerate("missing"));
        Assert.Equal(["file", "linked/value"], files.Enumerate());
        Directory.Delete(folder, true);
        Directory.CreateSymbolicLink(folder, target);
        Assert.Equal("test", files.ReadText("value"));
        Assert.Equal(["value"], files.Enumerate());
        Assert.Throws<ArgumentException>(() => files.Open("../other/value"));
        Assert.Throws<ArgumentException>(() => files.Open(Path.Combine(target, "value")));
    }

    [Fact]
    public void Directory_lookup_pins_the_parent_until_the_file_is_open()
    {
        var sub = Directory.CreateDirectory(Path.Combine(Root, "tree")).FullName;
        File.WriteAllText(Path.Combine(sub, "value"), "original");
        using var pin = ModFileDirectory.Open(Root, "tree")!;
        if (OperatingSystem.IsWindows()) Assert.Throws<IOException>(() => Directory.Move(sub, sub + "-moved"));
        else
        {
            Directory.Move(sub, sub + "-moved");
            Directory.CreateDirectory(sub);
            File.WriteAllText(Path.Combine(sub, "value"), "replacement");
        }
        using var reader = new StreamReader(pin.Read("value")!);
        Assert.Equal("original", reader.ReadToEnd());
    }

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
        Assert.False(context.Files.Exists("BLOCKS/nested/value.json"));
        Assert.Throws<FileNotFoundException>(() => context.Files.Open("missing/child"));
        Assert.Throws<FileNotFoundException>(() => context.Files.Open("blocks"));
        Assert.Throws<ArgumentException>(() => context.Files.Open("value.json. "));
        Assert.Equal("content", Encoding.UTF8.GetString(context.Files.ReadAllBytes(@"blocks\nested\value.json")));
        Assert.Equal(["blocks/nested/value.json"], context.Files.Enumerate("blocks"));
        using var stream = context.Files.Open("blocks/nested/value.json");
        Assert.False(stream.CanWrite);
        Parallel.For(0, 8, _ => {
            Assert.Equal(["blocks/nested/value.json"], context.Files.Enumerate("blocks"));
            Assert.Equal("content", Encoding.UTF8.GetString(context.Files.ReadAllBytes("blocks/nested/value.json")));
        });
        Assert.Throws<ArgumentException>(() => context.Files.Open("../outside"));
        Assert.Throws<ArgumentException>(() => context.Files.Exists("C:/outside"));
        Assert.False(string.IsNullOrEmpty(context.Files.DisplayName));
        Assert.Equal(Path.Combine(DataDir, "files"), context.DataDirectory);
        Directory.CreateDirectory(context.DataDirectory);
        File.WriteAllText(Path.Combine(context.DataDirectory, "state"), "saved");
        Assert.False(context.Files.Exists("state"));
    }
}
