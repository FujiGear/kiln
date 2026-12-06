// SPDX-License-Identifier: MIT
using System.IO.Compression;
using Kiln.Host;
using Xunit;

namespace Kiln.Host.Tests;

public sealed class PackageLoaderTests : ModsFixture
{
    private string Pack(string project, string id)
    {
        var folder = Install(project, id);
        var path = Path.Combine(ModsDir, id + ".kiln");
        ZipFile.CreateFromDirectory(folder, path);
        Directory.Delete(folder, true);
        return path;
    }

    [Fact]
    public void Package_code_pdb_and_exported_siblings_load_in_collectible_contexts()
    {
        Pack("SampleLib", "sample-lib");
        Pack("SampleConsumer", "sample-consumer");
        var host = new FakeHost();
        using var mods = NewManager(host);
        mods.LoadAll();
        Assert.Equal(["sample-lib", "sample-consumer"], mods.Mods.Select(m => m.Id));
        Assert.True(host.Has("same type: True") || host.Has("IGreeter type from kiln-mod:sample-lib"), host.Dump());
        var lib = mods.Find("sample-lib")!;
        Assert.True(lib.Context.IsCollectible);
        Assert.NotNull(lib.Context.LoadOwn("SampleLib.Api"));
        Assert.True(mods.Unload("sample-lib", out _));
        Assert.Empty(mods.Mods);
    }

    [Fact]
    public void Assembly_resolution_uses_the_snapshot_after_the_package_is_deleted()
    {
        var path = Pack("SampleLib", "sample-lib");
        var candidate = ModCandidate.Read(path);
        var context = new ModLoadContext("snapshot", path, package: candidate.Package);
        File.Delete(path);
        Assert.NotNull(context.LoadOwn("SampleLib.Api"));
        context.Unload();
    }
}
