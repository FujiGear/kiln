// SPDX-License-Identifier: MIT
using Xunit;

namespace Kiln.Network.Tests;

public sealed class PackageHashTests
{
    [Fact]
    public void Package_and_folder_advertise_the_same_logical_mod_identity()
    {
        var root = Path.Combine(Path.GetTempPath(), "kiln-package-hash-" + Guid.NewGuid());
        Directory.CreateDirectory(root);
        try
        {
            File.WriteAllText(Path.Combine(root, "kiln.mod.json"), """{"id":"same"}""");
            File.WriteAllText(Path.Combine(root, "content.txt"), "same bytes");
            var source = root + ".kiln";
            var files = new ModFiles(source, "Package", _ => throw new NotSupportedException(), _ => false, () => [])
                { PhysicalDirectory = root };
            files.Register();
            Assert.Equal(DirHash.ModIdentity(root), DirHash.ModIdentity(source));
            GC.KeepAlive(files);
        }
        finally { Directory.Delete(root, true); }
    }
}
