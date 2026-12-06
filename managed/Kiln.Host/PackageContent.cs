// SPDX-License-Identifier: MIT
using System.Text.Json;

namespace Kiln.Host;

internal sealed partial class ModManager
{
    internal void PreparePackageFiles() => PublishContentSources();

    private readonly Dictionary<string, ModFiles> _contentFiles = new(StringComparer.Ordinal);
    private readonly Dictionary<string, ModCandidate> _cacheSources = new(StringComparer.Ordinal);

    private ModFiles ContentFiles(ModCandidate candidate)
    {
        if (candidate.Package is not { } package) return new ModFiles(candidate.Directory, candidate.Manifest!.Name);
        var root = ModPackageCache.Materialize(package, Path.Combine(_dataDirectory, candidate.Id));
        _cacheSources[root] = candidate;
        if (!_contentFiles.TryGetValue(root, out var files))
        {
            files = package.CreateFiles(candidate.Directory, candidate.Manifest!.Name);
            files.PhysicalDirectory = root;
            _contentFiles[root] = files;
        }
        // Reading a replacement for admission checks must not switch the running mod's service readers to it.
        if (Find(candidate.Id) is null) files.Register();
        return files;
    }

    private string CurrentContentDirectory(string directory)
    {
        if (_cacheSources.ContainsKey(directory)) return directory;
        var candidate = ModCandidate.Read(directory);
        return candidate.Manifest is not null ? ContentFiles(candidate).PhysicalDirectory : directory;
    }

    private void RetireContent(string root)
    {
        try
        {
            ModPackageCache.RetireOtherHashes(root);
            foreach (var old in _contentFiles.Keys.Where(k => Path.GetDirectoryName(k) == Path.GetDirectoryName(root) && k != root).ToArray())
            { _contentFiles.Remove(old); _cacheSources.Remove(old); }
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        { _host.Log(LogLevel.Warn, $"package cache: old content could not be removed: {e.Message}"); }
    }

    /// <summary>One process-bound source list for native readers that otherwise scan folders independently. Publish before
    /// HostReady (the native program reservation pass), before boot collectors, and after source changes. No stale-process fallback.</summary>
    private sealed record NativeContentRow(string Id, string Directory, string Source);

    private void PublishContentSources(IEnumerable<ModCandidate>? replacements = null)
    {
        var candidates = BootCandidates();
        var file = Path.Combine(Path.GetDirectoryName(_modsDirectory)!, "state", "mod-files.json");
        if (_cacheSources.Count == 0 && !File.Exists(file)) return; // folder-only installations keep their discovery unchanged
        var rows = new List<NativeContentRow>();
        foreach (var c in candidates)
            if (rows.All(r => r.Id != c.Manifest.Id)) rows.Add(new(c.Manifest.Id, c.Directory,
                _cacheSources.TryGetValue(c.Directory, out var source) ? source.Directory : c.Directory));
        void Set(NativeContentRow row)
        {
            var at = rows.FindIndex(r => r.Id == row.Id);
            if (at < 0) rows.Add(row); else rows[at] = row;
        }
        // Disk can already contain a later update. Active instances keep their snapshot until the accepted reload replaces them.
        foreach (var mod in _mods) Set(new(mod.Id, mod.ModContext.Files.PhysicalDirectory, mod.Directory));
        if (replacements is not null)
            foreach (var c in replacements.Where(c => c.Manifest is not null))
            {
                try { Set(new(c.Id, ContentFiles(c).PhysicalDirectory, c.Directory)); }
                catch (Exception e) when (e is IOException or UnauthorizedAccessException)
                { _host.Log(LogLevel.Error, $"mod {c.Id}: package cache: {e.Message}"); }
            }
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(file)!);
            var json = JsonSerializer.Serialize(new {
                format = 1, pid = Environment.ProcessId,
                mods = rows.Select(r => new { id = r.Id, directory = r.Directory, source = r.Source }),
            });
            File.WriteAllText(file + ".tmp", json);
            File.Move(file + ".tmp", file, true);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            // Never let native readers silently omit admitted package content.
            throw new IOException("the native mod file index could not be published: " + e.Message, e);
        }
    }

}
