// SPDX-License-Identifier: MIT
using System.Runtime.CompilerServices;
using System.Text.Json;
using Xunit;

namespace Kiln.Network.Tests;

public sealed class PackageHashTests
{
    private static string Fixture([CallerFilePath] string self = "") =>
        Path.GetFullPath(Path.Combine(Path.GetDirectoryName(self)!, "../../../schema/fixtures/mod-package/logical-hash.json"));

    [Fact]
    public void Package_and_folder_advertise_the_shared_logical_mod_identity()
    {
        var root = Path.Combine(Path.GetTempPath(), "kiln-package-hash-" + Guid.NewGuid());
        Directory.CreateDirectory(root);
        try
        {
            var fixture = Fixture();
            using var vector = JsonDocument.Parse(File.ReadAllText(fixture));
            foreach (var file in vector.RootElement.GetProperty("files").EnumerateObject())
            {
                var path = Path.Combine(root, file.Name);
                Directory.CreateDirectory(Path.GetDirectoryName(path)!);
                File.WriteAllText(path, file.Value.GetString());
            }
            var source = root + ".kiln";
            var files = new ModFiles(source, "Package", _ => throw new NotSupportedException(), _ => false, () => [])
                { PhysicalDirectory = root };
            files.Register();
            Assert.Equal(vector.RootElement.GetProperty("hash").GetString(), DirHash.ModIdentity(root));
            Assert.Equal(vector.RootElement.GetProperty("hash").GetString(), DirHash.ModIdentity(source));
            GC.KeepAlive(files);
        }
        finally { Directory.Delete(root, true); }
    }
}
