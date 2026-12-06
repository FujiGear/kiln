// SPDX-License-Identifier: MIT
namespace Kiln;

// Paths in blocks are portable mod-relative names. Folder mods follow deployment links, including external targets;
// package content keeps a strict no-links view of its host-owned cache.
internal static class BlockFiles
{
    internal static string InMod(BlockContext ctx, string? name, string field, string? directory = null)
    {
        var relative = name?.Replace('\\', '/');
        if (string.IsNullOrWhiteSpace(relative) || relative.Contains(':') || relative.Contains('\0') || Path.IsPathRooted(relative)
            || relative.Split('/').Any(p => p == ".." || p != "." && (p.EndsWith('.') || p.EndsWith(' '))))
            throw new BlockError(ctx.Block, field, $"\"{name}\": a file in the mod's folder, with a relative path");
        var dir = directory ?? ctx.Mod.DirectoryOf(ctx.Mod.Id);
        if (string.IsNullOrWhiteSpace(dir))
            throw new BlockError(ctx.Block, field, "the mod's folder is unknown; cannot resolve a file");
        try
        {
            var files = ModFiles.OfDirectory(dir);
            var root = Path.GetFullPath(files.PhysicalDirectory);
            var file = Path.GetFullPath(Path.Combine(root, relative));
            var comparison = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
            if (!file.StartsWith(Path.TrimEndingDirectorySeparator(root) + Path.DirectorySeparatorChar, comparison))
                throw new BlockError(ctx.Block, field, $"\"{name}\": a file in the mod's folder, with a relative path");
            if (files.IsPackage)
            {
                var slash = relative.LastIndexOf('/');
                using var parent = ModFileDirectory.Open(root, slash < 0 ? "" : relative[..slash]);
                if (parent?.Named(relative[(slash + 1)..], directory: false) != true)
                    throw new BlockError(ctx.Block, field, $"\"{name}\" is not in the package's content");
            }
            else file = Resolve(file);
            if (!File.Exists(file))
                throw new BlockError(ctx.Block, field, $"\"{name}\" is not in the mod's folder ({file}). The build copies the mod's folders (KilnModFolders)");
            return file;
        }
        catch (Exception e) when (e is not BlockError && e is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException)
        {
            throw new BlockError(ctx.Block, field, $"\"{name}\": cannot read a file in the mod's folder ({e.Message})");
        }
    }

    private static string Resolve(string path, int links = 64)
    {
        if (links == 0) throw new IOException("too many file links");
        var current = Path.GetPathRoot(path)!;
        foreach (var part in path[current.Length..].Split(Path.DirectorySeparatorChar, StringSplitOptions.RemoveEmptyEntries))
        {
            current = Path.Combine(current, part);
            FileSystemInfo info = Directory.Exists(current) ? new DirectoryInfo(current) : new FileInfo(current);
            if (info.LinkTarget != null) current = Resolve(info.ResolveLinkTarget(true)!.FullName, links - 1);
        }
        return current;
    }
}
