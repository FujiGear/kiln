// SPDX-License-Identifier: MIT
namespace Kiln;

/// <summary>An explicit group of Build calls (cells, shapes, props and pastes) recorded as one edit. Pass
/// <see cref="Options"/> to each call, or set its Transaction option. Dispose commits even a partially executed scope;
/// this is not an automatic rollback on exception. Since 0.2.0-dev.32.16.</summary>
public sealed class BuildTransaction : IDisposable
{
    private readonly JournalEntry _entry;
    private readonly string _caller;
    private readonly ModContext? _mod;
    private bool _closed, _sealed;
    private readonly bool _jobOwned;
    private int _pendingWater;
    private bool _retiring;
    internal bool PendingWater => _pendingWater != 0;
    internal IDisposable HoldWater()
    {
        _pendingWater++;
        return new WaterLease(this);
    }
    private sealed class WaterLease(BuildTransaction transaction) : IDisposable
    {
        private bool _disposed;
        public void Dispose()
        {
            if (_disposed) return;
            _disposed = true;
            if (--transaction._pendingWater == 0 && transaction._retiring) transaction.Close();
        }
    }
    internal BuildTransaction(BuildOptions options, bool jobOwned = false)
    {
        if (options.Transaction is not null) throw new ArgumentException("a transaction cannot contain another transaction", nameof(options));
        if (!options.Journal) throw new ArgumentException("transactions require journaling", nameof(options));
        _caller = Build.Caller;
        _jobOwned = jobOwned;
        _mod = ModContext.CurrentMod;
        _entry = new(BuildEditKind.Transaction, Journal.OwnerOf(options)) { Label = options.Label ?? "transaction" };
        Options = new BuildOptions { Actor = options.Actor, Flags = options.Flags, Label = options.Label,
            LoadTimeout = options.LoadTimeout, KeepFilledContainers = options.KeepFilledContainers, Transaction = this };
        if (!jobOwned && _mod is not null) _mod.Retiring += Retire;
        JournalStates.Opened(this);
    }
    /// <summary>Options carrying this transaction and the original actor, flags, label, timeout and
    /// <see cref="BuildOptions.KeepFilledContainers"/> (since 0.2.0-dev.32.18).</summary>
    public BuildOptions Options { get; }
    /// <summary>The journal owner.</summary>
    public string Owner => _entry.Owner;
    /// <summary>Never-null label for a UI.</summary>
    public string DisplayName => _entry.Label;
    /// <summary>The journal id after commit (0 for an empty/uncommitted transaction).</summary>
    public long JournalId => _entry.Id;
    internal JournalEntry Entry => _entry;
    internal void Validate(BuildOptions options)
    {
        if (_closed) throw new InvalidOperationException("the build transaction has already committed");
        if (_sealed) throw new InvalidOperationException("the build job is canceling or rolling back; no more edits can join it");
        if (_caller != Build.Caller || Journal.OwnerOf(options) != Owner)
            throw new InvalidOperationException("the build transaction belongs to another caller or actor");
        if (!options.Journal) throw new ArgumentException("a transaction requires Journal=true", nameof(options));
    }
    internal void Append(JournalEntry entry)
    {
        if (_closed) throw new InvalidOperationException("the build transaction has already committed");
        _entry.Append(entry);
    }
    /// <summary>Closes the group and records one history entry; idempotent. Tick thread.</summary>
    [TickThreadOnly]
    public long Commit()
    {
        Services.RequireTickThread("BuildTransaction.Commit");
        if (_closed) return JournalId;
        if (_jobOwned) throw new InvalidOperationException("the build job controls this transaction; await its Completed task instead");
        if (PendingWater) throw new InvalidOperationException("await the transaction's water edits before committing it");
        Validate(Options);
        return Close();
    }
    private long Close()
    {
        _closed = true;
        JournalStates.Closed(this);
        if (_mod is not null) _mod.Retiring -= Retire;
        return _entry.HasContent ? Journal.Commit(_entry, _entry.Label) : 0;
    }
    private void Retire()
    {
        if (_closed) return;
        _retiring = true; _sealed = true;
        if (!PendingWater) Close();
    }
    internal void Seal() => _sealed = true;
    internal long FinishJob(bool retain)
    {
        if (_closed) return JournalId;
        if (retain) return Close();
        Abandon();
        return 0;
    }
    internal void Abandon()
    {
        _closed = true;
        JournalStates.Closed(this);
        if (_mod is not null) _mod.Retiring -= Retire;
    }
    /// <summary>Commits the group. Tick thread.</summary>
    [TickThreadOnly]
    public void Dispose() => Commit();
}

public static partial class Build
{
    /// <summary>Whether the managed transaction/redo API is present (kiln.build must also support the underlying edits).
    /// Since 0.2.0-dev.32.16.</summary>
    [AnyThread]
    [CapabilityGuard("build.transactions")]
    public static bool TransactionsAvailable { get { Rows.Ensure(); return Available; } }
    /// <summary>Opens an explicit transaction. Existing calls with no Transaction option remain independent edits.
    /// Since 0.2.0-dev.32.16.</summary>
    [TickThreadOnly, RequiresCapability("build.transactions")]
    public static BuildTransaction BeginTransaction(BuildOptions? options = null)
    {
        Ensure("Build.BeginTransaction");
        return new(options ?? BuildOptions.Default);
    }
}
