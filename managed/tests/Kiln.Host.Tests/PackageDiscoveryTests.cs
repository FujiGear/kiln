// SPDX-License-Identifier: MIT
using System.Buffers.Binary;
using System.IO.Compression;
using Kiln.Host;
using Xunit;

namespace Kiln.Host.Tests;

public sealed class PackageDiscoveryTests : ModsFixture
{
    private const string Json = """{"id":"packed","version":"1.0.0","apiVersion":"0.2","side":"both"}""";

    private string Package(params (string Path, string Text)[] extra)
    {
        var path = Path.Combine(ModsDir, "packed.kiln");
        using var zip = ZipFile.Open(path, ZipArchiveMode.Create);
        foreach (var (name, text) in new[] { (Manifest.FileName, Json) }.Concat(extra))
        {
            using var writer = new StreamWriter(zip.CreateEntry(name).Open());
            writer.Write(text);
        }
        return path;
    }

    [Theory]
    [InlineData(unchecked((int)0xa1ff0000))]
    [InlineData((int)FileAttributes.ReparsePoint)]
    public void Package_entries_that_are_links_are_still_rejected(int attributes)
    {
        var path = Package(("linked", "../outside"));
        using (var zip = ZipFile.Open(path, ZipArchiveMode.Update))
            zip.GetEntry("linked")!.ExternalAttributes = attributes;
        Assert.Contains("symlink entry path", Assert.Throws<InvalidDataException>(() => ModPackage.Read(path)).Message);
    }

    [Fact]
    public void Discovers_only_kiln_packages_and_reads_the_root_manifest_without_locking_the_file()
    {
        var path = Package(("icons/icon.txt", "icon"));
        File.Copy(path, Path.Combine(ModsDir, "modpack.kilnpack"));
        File.Copy(path, Path.Combine(ModsDir, "ordinary.zip"));
        var host = new FakeHost();
        using var mods = NewManager(host);
        Assert.Equal([path], mods.Discover());
        mods.LoadAll();
        Assert.Equal("packed", Assert.Single(mods.Mods).Id);
        using var replacement = new FileStream(path, FileMode.Open, FileAccess.ReadWrite, FileShare.None);
        Assert.Equal(ModState.Loaded, Assert.Single(mods.Records).State);
    }

    [Fact]
    public void Folder_wins_even_when_it_does_not_load_and_both_sources_keep_their_records()
    {
        var package = Package();
        var folder = WriteManifest("dev", Json.Replace("\"both\"", "\"client\""));
        var host = new FakeHost();
        using var mods = NewManager(host);
        mods.LoadAll();
        Assert.Empty(mods.Mods);
        Assert.Equal(2, mods.Records.Count);
        Assert.Contains(mods.Records, r => r.Directory == folder && r.Error!.Contains("side"));
        Assert.Contains(mods.Records, r => r.Directory == package && r.State == ModState.Skipped && r.Error!.Contains("folder wins"));
        Assert.True(host.Has("folder wins"), host.Dump());
        Assert.Equal(2, Kiln.Mods.All.Count);
    }

    [Theory]
    [InlineData(false)]
    [InlineData(true)]
    public void Dropin_folder_wins_over_a_profile_package_even_when_disabled(bool disabled)
    {
        var package = Package();
        File.Move(package, Path.Combine(Root, "profile.kiln"));
        package = Path.Combine(Root, "profile.kiln");
        var folder = WriteManifest("development.kiln", Json); // a folder may itself have a .kiln suffix
        if (disabled) File.WriteAllText(Path.Combine(folder, ".disabled"), "");
        using var mods = NewManager(new FakeHost(), new ModManagerOptions
        {
            Profile = new HostProfile { Mode = ProfileMode.Active, Dropins = true,
                Folders = [new("packed", null, package, true)] },
        });
        mods.LoadAll();
        Assert.Equal(2, mods.Records.Count);
        Assert.Contains(mods.Records, r => r.Directory == package && r.Error!.Contains("folder wins"));
        var record = Assert.Single(mods.Records, r => r.Directory == folder);
        Assert.Equal(disabled ? ModState.Skipped : ModState.Loaded, record.State);
        using var index = System.Text.Json.JsonDocument.Parse(File.ReadAllText(Path.Combine(Root, "state", $"mod-files-{Environment.ProcessId}.json")));
        var rows = index.RootElement.GetProperty("mods").EnumerateArray().ToArray();
        if (disabled) Assert.Empty(rows); else Assert.Equal(folder, Assert.Single(rows).GetProperty("directory").GetString());
    }

    [Fact]
    public void Switching_off_a_package_does_not_switch_off_an_independent_dropin_folder()
    {
        var path = Path.Combine(Root, "selected.kiln");
        File.Move(Package(), path);
        var folder = WriteManifest("dev", Json);
        using var mods = NewManager(new FakeHost(), new ModManagerOptions { Profile = new HostProfile {
            Mode = ProfileMode.Active, Dropins = true, Folders = [new("packed", null, path, false)] } });
        Assert.Equal(folder, Assert.Single(mods.BootCandidates()).Directory);
        mods.LoadAll();
        Assert.Equal(folder, Assert.Single(mods.Mods).Directory);
        Assert.Contains(mods.Records, r => r.Directory == path && r.Error!.Contains("folder wins"));
    }

    [Fact]
    public void Explicit_load_does_not_bypass_a_folder_conflict()
    {
        var package = Package();
        WriteManifest("dev", Json);
        using var mods = NewManager(new FakeHost());
        Assert.False(mods.TryLoad(package, out var error));
        Assert.Contains("folder wins", error);
        Assert.Contains(mods.Records, r => r.Directory == package && r.State == ModState.Skipped);
        mods.LoadAll();
        Assert.Contains(mods.Records, r => r.Directory == package && r.State == ModState.Skipped);
        Assert.Equal(Path.Combine(ModsDir, "dev"), mods.Find("packed")!.Directory);
        Assert.Equal(Path.Combine(ModsDir, "dev"), Kiln.Mods.Get("packed")!.Directory);
    }

    [Theory]
    [InlineData("pictures/AUX.txt")]
    [InlineData("image:stream")]
    [InlineData("bad\0name")]
    [InlineData("empty//")]
    [InlineData("../outside")]
    [InlineData("/absolute")]
    [InlineData("C:/absolute")]
    [InlineData("a/../../outside")]
    [InlineData("a\\..\\outside")]
    [InlineData("a/./alias")]
    public void Rejects_unsafe_entry_paths(string name)
    {
        var c = ModCandidate.Read(Package((name, "bad")));
        Assert.Null(c.Manifest);
        Assert.Contains("path", c.Error);
    }

    [Theory]
    [InlineData("same", "same")]
    [InlineData("same", "SAME")]
    [InlineData("same", "same/child")]
    public void Rejects_duplicate_or_conflicting_entry_names(string first, string second)
    {
        var c = ModCandidate.Read(Package((first, "one"), (second, "two")));
        Assert.Null(c.Manifest);
        Assert.Contains("duplicate", c.Error);
    }

    [Theory]
    [InlineData(0, 6)] // local header's encryption flag
    [InlineData(0x02014b50, 8)] // central header's encryption flag
    public void Rejects_encryption_in_either_header(uint signature, int flags)
    {
        var path = Package();
        var bytes = File.ReadAllBytes(path);
        var at = signature == 0 ? 0 : Find(bytes, signature);
        bytes[at + flags] |= 1;
        File.WriteAllBytes(path, bytes);
        var c = ModCandidate.Read(path);
        Assert.Null(c.Manifest);
        Assert.Contains("encrypted", c.Error);
    }

    [Fact]
    public void Rejects_expansion_beyond_declared_size_before_accepting_the_manifest()
    {
        var path = Package(("bomb", new string('x', 1024 * 1024)));
        var bytes = File.ReadAllBytes(path);
        var at = Find(bytes, 0x02014b50);
        at = Find(bytes, 0x02014b50, at + 4);
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(at + 24), 1);
        var local = (int)BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(at + 42));
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(local + 22), 1);
        File.WriteAllBytes(path, bytes);
        var c = ModCandidate.Read(path);
        Assert.Null(c.Manifest);
        Assert.Contains("size", c.Error);
    }

    [Fact]
    public void Rejects_crc_corruption_and_declared_entry_count_mismatch()
    {
        var path = Package();
        var bytes = File.ReadAllBytes(path);
        var at = Find(bytes, 0x02014b50);
        bytes[at + 16] ^= 1;
        File.WriteAllBytes(path, bytes);
        Assert.Null(ModCandidate.Read(path).Manifest);
        File.Delete(path);
        path = Package();
        bytes = File.ReadAllBytes(path);
        at = Find(bytes, 0x06054b50);
        BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(at + 10), 2);
        File.WriteAllBytes(path, bytes);
        Assert.Null(ModCandidate.Read(path).Manifest);
    }

    [Theory]
    [InlineData(CompressionLevel.NoCompression)]
    [InlineData(CompressionLevel.Optimal)]
    public void Accepts_stored_or_deflated_entries_with_a_data_descriptor(CompressionLevel compression)
    {
        var path = DescriptorPackage(compression);
        Assert.Equal("packed", ModCandidate.Read(path).Manifest?.Id);
    }

    [Fact]
    public void Refuses_mismatched_sizes_in_the_data_descriptor()
    {
        var path = DescriptorPackage(CompressionLevel.Optimal);
        var bytes = File.ReadAllBytes(path);
        var descriptor = Find(bytes, 0x08074b50);
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(descriptor + 12), 1);
        File.WriteAllBytes(path, bytes);
        var c = ModCandidate.Read(path);
        Assert.Null(c.Manifest);
        Assert.Contains("size", c.Error);
    }

    private string DescriptorPackage(CompressionLevel compression)
    {
        var path = Path.Combine(ModsDir, "descriptor.kiln");
        using var stream = new NonSeekable();
        using (var zip = new ZipArchive(stream, ZipArchiveMode.Create, leaveOpen: true))
        using (var writer = new StreamWriter(zip.CreateEntry(Manifest.FileName, compression).Open())) writer.Write(Json);
        File.WriteAllBytes(path, stream.ToArray());
        return path;
    }

    private sealed class NonSeekable : MemoryStream { public override bool CanSeek => false; }

    [Fact]
    public void Accepts_zip64_end_records_without_an_arbitrary_entry_count_cap()
    {
        var path = Package();
        var bytes = File.ReadAllBytes(path);
        var end = Find(bytes, 0x06054b50);
        var directory = Find(bytes, 0x02014b50);
        using var output = new MemoryStream();
        using var writer = new BinaryWriter(output);
        writer.Write(bytes, 0, end);
        writer.Write(0x06064b50u); writer.Write(44L); writer.Write((ushort)45); writer.Write((ushort)45);
        writer.Write(0u); writer.Write(0u); writer.Write(1L); writer.Write(1L);
        writer.Write((long)(end - directory)); writer.Write((long)directory);
        writer.Write(0x07064b50u); writer.Write(0u); writer.Write((long)end); writer.Write(1u);
        var eocd = bytes[end..];
        BinaryPrimitives.WriteUInt16LittleEndian(eocd.AsSpan(8), ushort.MaxValue);
        BinaryPrimitives.WriteUInt16LittleEndian(eocd.AsSpan(10), ushort.MaxValue);
        BinaryPrimitives.WriteUInt32LittleEndian(eocd.AsSpan(12), uint.MaxValue);
        BinaryPrimitives.WriteUInt32LittleEndian(eocd.AsSpan(16), uint.MaxValue);
        writer.Write(eocd);
        File.WriteAllBytes(path, output.ToArray());
        Assert.Equal("packed", ModCandidate.Read(path).Manifest?.Id);
    }

    [Fact]
    public void Bad_package_is_a_logged_failure_not_the_end_of_discovery()
    {
        File.WriteAllText(Path.Combine(ModsDir, "broken.kiln"), "not a zip");
        WriteManifest("ok", Json.Replace("packed", "ok"));
        var host = new FakeHost();
        using var mods = NewManager(host);
        mods.LoadAll();
        Assert.Equal("ok", Assert.Single(mods.Mods).Id);
        Assert.Contains(mods.Records, r => r.State == ModState.Failed && r.Error!.Contains("zip"));
        Assert.True(host.Has("broken.kiln"), host.Dump());
    }

    private static int Find(byte[] bytes, uint signature, int start = 0)
    {
        for (var i = start; i <= bytes.Length - 4; i++)
            if (BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(i)) == signature) return i;
        throw new InvalidDataException("test zip header missing");
    }
}
