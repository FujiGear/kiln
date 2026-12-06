// SPDX-License-Identifier: MIT
using System.IO.Compression;
using System.Text.Json;
using Kiln.Host;
using Xunit;

namespace Kiln.Host.Tests;

public sealed class PackageCacheTests : ModsFixture
{
    private string Package(string version = "1.0.0", string value = "one", System.Text.Encoding? encoding = null)
    {
        var source = WriteManifest("stage", $$"""{"id":"cache-test","version":"{{version}}","apiVersion":"0.2","side":"both"}""");
        Directory.CreateDirectory(Path.Combine(source, "locales"));
        File.WriteAllText(Path.Combine(source, "locales", "en.json"), $$"""{"greeting":"{{value}}"}""", encoding ?? new System.Text.UTF8Encoding(false));
        Directory.CreateDirectory(Path.Combine(source, "assets", "cooked"));
        File.WriteAllText(Path.Combine(source, "assets", "assets.json"), "{}");
        File.WriteAllText(Path.Combine(source, "assets", "cooked", "model.bin"), value);
        var path = Path.Combine(ModsDir, "cache-test.kiln");
        if (File.Exists(path)) File.Delete(path);
        ZipFile.CreateFromDirectory(source, path);
        Directory.Delete(source, true);
        return path;
    }

    [Fact]
    public void Preflight_prepares_native_files_without_loading_any_mod_code()
    {
        var folder = InstallHello();
        ZipFile.CreateFromDirectory(folder, folder + ".kiln");
        Directory.Delete(folder, true);
        var host = new FakeHost();
        PackageContentBootstrap.Prepare(host, ModsDir, DataDir, HostProfile.Legacy);
        Assert.Empty(host.OwnerIds);
        Assert.False(host.Has("Hello"));
        using var index = JsonDocument.Parse(File.ReadAllText(Path.Combine(Root, "state", $"mod-files-{Environment.ProcessId}.json")));
        var row = Assert.Single(index.RootElement.GetProperty("mods").EnumerateArray());
        Assert.True(File.Exists(Path.Combine(row.GetProperty("directory").GetString()!, "Hello.dll")));
    }

    [Fact]
    public void Warm_cache_checks_contents_and_unexpected_files()
    {
        Package();
        string root;
        using (var first = NewManager(new FakeHost())) root = Assert.Single(first.BootCandidates()).Directory;
        var file = Path.Combine(root, "assets", "cooked", "model.bin");
        File.SetAttributes(file, FileAttributes.Normal);
        File.WriteAllText(file, "two"); // same size and original attributes
        File.SetAttributes(file, FileAttributes.ReadOnly);
        File.WriteAllText(Path.Combine(root, "extra"), "not in the archive");
        using var next = NewManager(new FakeHost());
        Assert.Equal(root, Assert.Single(next.BootCandidates()).Directory);
        Assert.Equal("one", File.ReadAllText(file));
        Assert.False(File.Exists(Path.Combine(root, "extra")));
    }

    [Fact]
    public void Update_does_not_retire_a_hash_in_use_by_another_host()
    {
        Package();
        using var other = NewManager(new FakeHost());
        var root = Assert.Single(other.BootCandidates()).Directory;
        Package("1.1.0", "two");
        using var current = NewManager(new FakeHost());
        current.LoadAll();
        Assert.True(File.Exists(Path.Combine(root, Manifest.FileName)));
    }

    [Fact]
    public void Folder_locales_keep_existing_linked_file_support()
    {
        if (OperatingSystem.IsWindows()) return; // making a link requires a privilege on Windows
        var folder = WriteManifest("linked", """{"id":"linked","version":"1.0.0","apiVersion":"0.2"}""");
        Directory.CreateDirectory(Path.Combine(folder, "locales"));
        var target = Path.Combine(Root, "shared-locale.json");
        File.WriteAllText(target, """{"greeting":"linked text"}""");
        File.CreateSymbolicLink(Path.Combine(folder, "locales", "en.json"), target);
        using var mods = NewManager(new FakeHost());
        mods.LoadAll();
        Assert.Equal("linked text", Assert.Single(mods.Mods).ModContext.Locale.GetIn("en", "greeting"));
    }

    [Theory]
    [InlineData(false)]
    [InlineData(true)]
    public void Package_locale_preserves_BOM_encoding_support(bool utf16)
    {
        Package(encoding: utf16 ? System.Text.Encoding.Unicode : new System.Text.UTF8Encoding(true));
        using var mods = NewManager(new FakeHost());
        mods.LoadAll();
        Assert.Equal("one", Assert.Single(mods.Mods).ModContext.Locale.GetIn("en", "greeting"));
    }

    [Fact]
    public void Native_cache_is_hash_keyed_read_only_and_published_before_boot_readers()
    {
        var path = Package();
        using var mods = NewManager(new FakeHost());
        mods.PrepareGameplayHooks();
        var boot = Assert.Single(mods.BootCandidates());
        Assert.True(Directory.Exists(boot.Directory));
        Assert.StartsWith(Path.Combine(DataDir, "cache-test", ".kiln-content"), boot.Directory);
        Assert.Equal(64, Path.GetFileName(boot.Directory).Length);
        Assert.Equal(FileAttributes.ReadOnly, File.GetAttributes(Path.Combine(boot.Directory, "assets", "assets.json")) & FileAttributes.ReadOnly);
        using var index = JsonDocument.Parse(File.ReadAllText(Path.Combine(Root, "state", $"mod-files-{Environment.ProcessId}.json")));
        Assert.Equal(Environment.ProcessId, index.RootElement.GetProperty("pid").GetInt32());
        var row = Assert.Single(index.RootElement.GetProperty("mods").EnumerateArray());
        Assert.Equal(path, row.GetProperty("source").GetString());
        Assert.Equal(boot.Directory, row.GetProperty("directory").GetString());
        mods.LoadAll();
        var context = Assert.Single(mods.Mods).ModContext;
        Assert.Equal("one", context.Locale.GetIn("en", "greeting"));
        Assert.Equal(boot.Directory, ModFiles.ContentDirectory(path));
        Assert.Equal(path, context.Info.Directory);
    }

    [Fact]
    public void Updated_cache_replaces_old_hash_without_touching_mod_state()
    {
        Package();
        using var mods = NewManager(new FakeHost());
        mods.LoadAll();
        var first = Assert.Single(mods.Mods).ModContext;
        var old = first.Files.PhysicalDirectory;
        Directory.CreateDirectory(first.DataDirectory);
        var state = Path.Combine(first.DataDirectory, "state.json");
        File.WriteAllText(state, "saved");
        Package("1.1.0", "two");
        Assert.True(mods.Reload("cache-test", out var error), error);
        var next = Assert.Single(mods.Mods).ModContext;
        Assert.NotEqual(old, next.Files.PhysicalDirectory);
        Assert.False(Directory.Exists(old));
        Assert.Equal("saved", File.ReadAllText(state));
        Assert.Equal("two", next.Locale.GetIn("en", "greeting"));
        Assert.Contains("one", first.Files.ReadText("locales/en.json"));
    }
}
