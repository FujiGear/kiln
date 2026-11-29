// SPDX-License-Identifier: MIT
using System.Text.Json.Nodes;

namespace Kiln.Admin;

internal static partial class Ops
{
    static partial void RegisterSaves(Bridge bridge, Logger log)
    {
        if (!Saves.Available) return;
        bridge.Register("save_status", _ => SaveState());
        // The game's own world save now; answers once the file is written.
        bridge.RegisterAsync("save_now", async _ =>
        {
            var r = await Saves.Request();
            if (!r.Success) throw new AdminError(r.Error ?? "not saved");
            return new JsonObject { ["revision"] = r.Revision, ["ms"] = Math.Round(r.Duration.TotalMilliseconds, 1) };
        });
        bridge.Register("backup_list", _ => new JsonArray([.. Saves.Backups.Select(b => (JsonNode)Backup(b))]));
        // {name} -> the backup (world file + matching mod data), made right after a fresh save.
        bridge.RegisterAsync("backup_create", async req =>
        {
            var name = req["name"]?.GetValue<string>() ?? throw new AdminError("name required");
            try
            {
                return Backup(await Saves.Backup(name));
            }
            catch (ArgumentException e)
            {
                throw new AdminError(e.Message);
            }
        });
        // {name} -> staged; applied at the next server start (restart the server to restore).
        bridge.Register("backup_restore", req =>
        {
            var name = req["name"]?.GetValue<string>() ?? throw new AdminError("name required");
            try
            {
                var b = Saves.RestoreOnNextStart(name);
                return new JsonObject { ["staged"] = Backup(b), ["note"] = "restart the server to restore" };
            }
            catch (ArgumentException e)
            {
                throw new AdminError(e.Message);
            }
        });
        bridge.Register("backup_cancel_restore", _ => new JsonObject { ["canceled"] = Saves.CancelRestore() });
        // (0.2.0-dev.31.31) {name: a backup's folder (backup_list's "folder")} -> {deleted, bytes}: only a backup in
        // kiln/backups that backup_list lists, never one staged for restore, never through a link; logged with who asked.
        // Kilnwarden's schedules use it for their own backups only (their keep-K), and gate it to owners and admins.
        bridge.Register("backup_delete", req =>
        {
            var name = req["name"] is JsonValue v && v.TryGetValue<string>(out var n) ? n : throw new AdminError("name required");
            var dir = Saves.BackupDirectory ?? throw new AdminError("Kiln.Saves has no backup folder on this server");
            var known = Saves.Backups.Select(b => Path.GetFileName(b.Directory)).ToList();
            var path = BackupDelete.Check(dir, name, known, Saves.PendingRestore);
            var bytes = BackupDelete.Delete(path);
            log.Info($"backup {name} deleted by {By(req)} ({bytes} bytes)");
            return new JsonObject { ["deleted"] = name, ["bytes"] = bytes };
        });
    }

    private static JsonObject SaveState()
    {
        var s = Saves.Status;
        return new JsonObject
        {
            ["state"] = s?.State,
            ["world"] = s?.WorldId,
            ["revision"] = s?.Revision,
            ["lastSaved"] = s?.LastSaved?.ToString("O"),
            ["autosaveSeconds"] = s?.AutosaveInterval?.TotalSeconds,
            ["lastReason"] = s?.LastReason.ToString(),
            ["written"] = s?.Written,
            ["failed"] = s?.Failed,
            ["dataGeneration"] = s?.DataGeneration,
            ["dataMatch"] = s?.DataMatch.ToString(),
            ["pendingRestore"] = Saves.PendingRestore,
        };
    }

    private static JsonObject Backup(BackupInfo b) => new()
    {
        ["name"] = b.Name,
        ["folder"] = Path.GetFileName(b.Directory),
        ["created"] = b.Created.ToString("O"),
        ["world"] = b.WorldId,
        ["revision"] = b.Revision,
        ["bytes"] = b.Bytes,
        ["files"] = b.Files,
        ["dataBundles"] = b.DataBundles,
        ["reason"] = b.Reason.ToString(),
    };
}

/// <summary>backup_delete's checks, apart from Kiln.Saves (tests): a folder name (no separator, no "..", nothing absolute),
/// one backup_list lists, directly in the backup folder, not staged for restore, and no link anywhere in it.</summary>
internal static class BackupDelete
{
    public const int MaxName = 128;

    /// <summary>The folder to delete, or why not.</summary>
    public static string Check(string backupDir, string name, IReadOnlyCollection<string> known, string? pendingRestore)
    {
        if (string.IsNullOrWhiteSpace(name) || name.Length > MaxName || name.StartsWith('.') || name.Contains("..")
            || name.Any(c => !(char.IsAsciiLetterOrDigit(c) || c is '-' or '_' or '.')) || Path.IsPathRooted(name))
            throw new AdminError($"{name}: a backup's folder name (backup_list's folder), 1 to {MaxName} of A-Z a-z 0-9 - _ .");
        if (!known.Contains(name)) throw new AdminError($"no backup {name} (backup_list)");
        if (string.Equals(pendingRestore, name, StringComparison.Ordinal))
            throw new AdminError($"{name} is staged for restore at the next start: cancel the restore first (backup_cancel_restore)");
        var root = Path.GetFullPath(backupDir).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        var path = Path.GetFullPath(Path.Combine(root, name));
        var cmp = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
        if (!string.Equals(Path.GetDirectoryName(path), root, cmp)) throw new AdminError($"{name} is not in {root}");
        var d = new DirectoryInfo(path);
        if (!d.Exists) throw new AdminError($"no backup folder {path}");
        if (IsLink(d)) throw new AdminError($"{path} is a link: not deleted (delete it by hand)");
        foreach (var e in d.EnumerateFileSystemInfos("*", new EnumerationOptions { RecurseSubdirectories = true, AttributesToSkip = 0, ReturnSpecialDirectories = false }))
            if (IsLink(e)) throw new AdminError($"{name} holds a link ({e.FullName}): not deleted (delete it by hand)");
        return path;
    }

    private static bool IsLink(FileSystemInfo f) => f.LinkTarget is not null || f.Attributes.HasFlag(FileAttributes.ReparsePoint);

    /// <summary>Deletes the folder Check returned; its size before.</summary>
    public static long Delete(string path)
    {
        var bytes = new DirectoryInfo(path).EnumerateFiles("*", SearchOption.AllDirectories).Sum(f => f.Length);
        Directory.Delete(path, recursive: true);
        return bytes;
    }
}
