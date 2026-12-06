// SPDX-License-Identifier: MIT
// The one way Kiln's managed side reads a file Kiln.Sdk's bake wrote into a mod (docs/kiln/modding/baked.md). A mod's folder is
// input from the internet, so the read is bounded before anything is allocated: a lexical mod-relative path and at most
// 4 MiB. Folder mods may use deployment links; package content refuses links and reparse points below its root.
// Null for anything else. Kiln.Sdk's build task and bake compile this file too (internal there).
namespace Kiln;

internal static class BakedFiles
{
    public const int MaxBytes = 4 << 20;

    /// <summary>The text of <paramref name="relative"/> under <paramref name="modDirectory"/>, or null: missing, outside the
    /// folder lexically, a link when <paramref name="followLinks"/> is false, more than <paramref name="maxBytes"/> (<see cref="MaxBytes"/> for a baked
    /// file; a mod's own data files have a limit of their own), or changed while it was read.</summary>
    public static string? Read(string modDirectory, string relative, int maxBytes = MaxBytes, bool followLinks = true)
    {
        try
        {
            relative = relative.Replace('\\', '/');
            if (Path.IsPathRooted(relative) || relative.Contains(':') || relative.Split('/').Contains("..")) return null;
            var root = Path.GetFullPath(modDirectory);
            var full = Path.GetFullPath(Path.Combine(root, relative));
            var cmp = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
            if (!full.StartsWith(Path.EndsInDirectorySeparator(root) ? root : root + Path.DirectorySeparatorChar, cmp)) return null;
            var slash = relative.LastIndexOf('/');
            using var parent = followLinks ? null : ModFileDirectory.OpenPackage(root, slash < 0 ? "" : relative[..slash]);
            using var f = followLinks ? new FileStream(full, FileMode.Open, FileAccess.Read, FileShare.Read, 1) : parent?.Read(relative[(slash + 1)..]);
            if (f is null) return null;
            if (f.Length > maxBytes) return null;
            var buf = new byte[f.Length];
            var n = 0;
            while (n < buf.Length)
            {
                var r = f.Read(buf, n, buf.Length - n);
                if (r <= 0) break;
                n += r;
            }
            if (n != buf.Length || f.ReadByte() != -1) return null;
            return System.Text.Encoding.UTF8.GetString(buf);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException or System.Security.SecurityException)
        {
            return null;
        }
    }
}
