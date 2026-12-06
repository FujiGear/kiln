// SPDX-License-Identifier: MIT
namespace Kiln.Host;

/// <summary>Host-owned native file view. Only this subtree is replaced; never the mod's other data or config.</summary>
internal static class ModPackageCache
{
    internal const string Folder = ".kiln-content";

    public static string Materialize(ModPackage package, string dataDirectory)
    {
        var parent = Path.Combine(dataDirectory, Folder);
        NoLinks(dataDirectory);
        NoLinks(parent);
        Directory.CreateDirectory(parent);
        var root = Path.Combine(parent, package.Hash);
        NoLinks(root);
        NoLinks(root + ".ready");
        if (Directory.Exists(root) && File.Exists(root + ".ready")) return root;
        if (Directory.Exists(root)) Delete(root);
        var staging = Path.Combine(parent, ".tmp-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(staging);
        try
        {
            foreach (var name in package.Names)
            {
                var path = Path.Combine(staging, name.Replace('/', Path.DirectorySeparatorChar));
                if (name.EndsWith('/')) { Directory.CreateDirectory(path); continue; }
                Directory.CreateDirectory(Path.GetDirectoryName(path)!);
                using (var source = package.Open(name))
                using (var target = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None)) source.CopyTo(target);
                File.SetAttributes(path, File.GetAttributes(path) | FileAttributes.ReadOnly);
            }
            Directory.Move(staging, root);
            File.WriteAllText(root + ".ready", package.Hash);
            return root;
        }
        finally { if (Directory.Exists(staging)) Delete(staging); }
    }

    public static void RetireOtherHashes(string root)
    {
        var parent = Path.GetDirectoryName(root)!;
        NoLinks(parent);
        foreach (var old in Directory.EnumerateDirectories(parent))
        {
            var name = Path.GetFileName(old);
            if (old == root || name.Length != 64 || !name.All(Uri.IsHexDigit)) continue;
            Delete(old);
            File.Delete(old + ".ready");
        }
    }

    private static void NoLinks(string path)
    {
        for (var at = Path.GetFullPath(path); at is not null; at = Path.GetDirectoryName(at))
        {
            FileSystemInfo info = Directory.Exists(at) ? new DirectoryInfo(at) : new FileInfo(at);
            if (info.LinkTarget is not null || (info.Exists && (info.Attributes & FileAttributes.ReparsePoint) != 0))
                throw new IOException("the host's package cache crosses a link: " + at);
        }
    }

    internal static void Delete(string path)
    {
        var info = new DirectoryInfo(path);
        if ((info.Attributes & FileAttributes.ReparsePoint) != 0) { info.Delete(); return; }
        foreach (var entry in info.EnumerateFileSystemInfos())
        {
            if ((entry.Attributes & FileAttributes.Directory) != 0) Delete(entry.FullName);
            else
            {
                if ((entry.Attributes & FileAttributes.ReparsePoint) == 0) entry.Attributes &= ~FileAttributes.ReadOnly;
                entry.Delete();
            }
        }
        info.Delete();
    }
}
