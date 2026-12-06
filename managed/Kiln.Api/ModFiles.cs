// SPDX-License-Identifier: MIT
using System.Collections.Concurrent;

namespace Kiln;

/// <summary>A mod's read-only content, whether installed as a folder or a <c>.kiln</c> package.
/// Paths are relative to the mod root and use <c>/</c>; lexical traversal is refused. Folder mods follow
/// links made by the user or mod manager, including targets outside the folder. Write persistent files to
/// <see cref="ModContext.DataDirectory"/> instead. A package view is an immutable snapshot until reload.</summary>
public sealed class ModFiles
{
    private readonly string _directory;
    private readonly Func<string, Stream>? _open;
    private readonly Func<string, bool>? _exists;
    private readonly Func<IEnumerable<string>>? _names;
    private static readonly ConcurrentDictionary<string, WeakReference<ModFiles>> Views = new(
        OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);

    internal ModFiles(string directory, string name, Func<string, Stream>? open = null,
        Func<string, bool>? exists = null, Func<IEnumerable<string>>? names = null)
    {
        _directory = directory;
        DisplayName = name.Length > 0 ? name + " files" : "Mod files";
        _open = open; _exists = exists; _names = names;
        PhysicalDirectory = directory;

    }

    /// <summary>A never-null name for this mod's content, suitable for diagnostics.</summary>
    public string DisplayName { get; }

    /// <summary>Opens a readable, non-writable stream. Dispose it after reading. Missing files throw
    /// <see cref="FileNotFoundException"/>; absolute paths and traversal throw <see cref="ArgumentException"/>.</summary>
    public Stream Open(string path)
    {
        path = Relative(path);
        if (_open is null && _directory.Length == 0) throw new FileNotFoundException("the mod has no install directory", path);
        if (_open is not null) return _open(path);
        var slash = path.LastIndexOf('/');
        using var parent = ModFileDirectory.Open(_directory, slash < 0 ? "" : path[..slash], followLinks: true);
        return parent?.Read(path[(slash + 1)..]) ?? throw new FileNotFoundException("no mod file", path);
    }

    /// <summary>Reads a file into a new byte array. The same path rules as <see cref="Open"/> apply.</summary>
    public byte[] ReadAllBytes(string path)
    {
        using var stream = Open(path);
        using var output = new MemoryStream();
        stream.CopyTo(output);
        return output.ToArray();
    }

    /// <summary>Whether a file exists (not a directory). Invalid paths throw <see cref="ArgumentException"/>.</summary>
    public bool Exists(string path)
    {
        path = Relative(path);
        if (_exists is not null) return _exists(path);
        if (_directory.Length == 0) return false;
        var slash = path.LastIndexOf('/');
        using var parent = ModFileDirectory.Open(_directory, slash < 0 ? "" : path[..slash], followLinks: true);
        return parent?.Named(path[(slash + 1)..], directory: false) == true;
    }

    /// <summary>Lists files recursively beneath a relative directory (empty means the mod root). Results are
    /// root-relative <c>/</c>-separated paths in ordinal order; a missing directory gives an empty list.</summary>
    public IReadOnlyList<string> Enumerate(string directory = "")
    {
        var prefix = Relative(directory, allowEmpty: true);
        if (_names is null && _directory.Length == 0) return [];
        if (_names is not null)
        {
            if (prefix.Length > 0) prefix += "/";
            return _names().Where(p => !p.EndsWith('/') && p.StartsWith(prefix, StringComparison.Ordinal)).Order(StringComparer.Ordinal).ToArray();
        }
        var paths = new List<string>();
        var comparer = OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;
        var pending = new Stack<(string Path, HashSet<string> Ancestors)>();
        pending.Push((prefix, new(comparer)));
        while (pending.TryPop(out var next))
        {
            var current = next.Path;
            var info = new DirectoryInfo(Path.Combine(_directory, current));
            if (!info.Exists) continue;
            var target = info.ResolveLinkTarget(true)?.FullName ?? info.FullName;
            if (!next.Ancestors.Add(target)) continue; // follow directory links without walking a cycle forever
            using var dir = ModFileDirectory.Open(_directory, current, followLinks: true);
            if (dir is null) continue;
            foreach (var (name, attributes) in dir.Entries())
            {
                if (!PortablePart(name)) continue;
                var child = current.Length == 0 ? name : current + "/" + name;
                if ((attributes & FileAttributes.Directory) != 0) pending.Push((child, new(next.Ancestors, comparer))); else paths.Add(child);
            }
        }
        paths.Sort(StringComparer.Ordinal);
        return paths;
    }

    internal void Register()
    {
        if (_directory.Length > 0 && IsPackage)
        {
            var view = new WeakReference<ModFiles>(this);
            Views[Path.GetFullPath(_directory)] = view;
            Views[Path.GetFullPath(PhysicalDirectory)] = view; // native readers may already have the cache path
        }
    }

    internal bool IsPackage => _open is not null;
    // Only the host sets this: native APIs need real files, never a fictitious path inside a zip.
    internal string PhysicalDirectory { get; set; }
    internal string ReadText(string path) { using var reader = new StreamReader(Open(path)); return reader.ReadToEnd(); }
    internal static ModFiles OfDirectory(string directory) => Views.TryGetValue(Path.GetFullPath(directory), out var weak) &&
        weak.TryGetTarget(out var files) ? files : new ModFiles(directory, Path.GetFileName(directory));
    internal static string ContentDirectory(string directory)
    {
        if (directory.Length == 0) return directory;
        try { return OfDirectory(directory).PhysicalDirectory; }
        catch (Exception e) when (e is ArgumentException or NotSupportedException or PathTooLongException)
        { return directory; } // preserve the caller's normal file/path error handling for malformed metadata
    }

    private static string Relative(string path, bool allowEmpty = false)
    {
        ArgumentNullException.ThrowIfNull(path);
        path = path.Replace('\\', '/');
        if (allowEmpty && path.Length == 0) return path;
        if (!path.Split('/').All(PortablePart))
            throw new ArgumentException("expected a mod-relative file path", nameof(path));
        return path;
    }

    internal static bool PortablePart(string part)
    {
        if (part.Length == 0 || part.EndsWith('.') || part.EndsWith(' ') ||
            part.Any(c => c < ' ' || c is ':' or '\\' or '"' or '<' or '>' or '|' or '*' or '?')) return false;
        var stem = part.Split('.', 2)[0].TrimEnd(' ').ToUpperInvariant();
        return stem is not ("CON" or "PRN" or "AUX" or "NUL" or "CONIN$" or "CONOUT$") &&
            !(stem.Length == 4 && (stem[..3] is "COM" or "LPT") && "123456789¹²³".Contains(stem[3]));
    }

}
