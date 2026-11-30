// SPDX-License-Identifier: MIT
// Ui.Confirm (0.2.0-dev.32.2, EMBER #14c step 3): a mod's yes/no question in the game's own confirmation dialog, over
// kiln-core's kiln.ui.confirm v1 (native/core/abi/services/kiln_ui_confirm.h, ui_native_confirm.cpp). kiln-core draws
// one question at a time inside the game's UI frame and calls back once per question on the game's UI thread after the
// frame; this file turns that into a Task<bool> completed from there: through Client.Post in a world (before the client
// world's next step), through Kiln.Ui's UI dispatcher (after the next UI frame) in the main menu.
using System.Collections.Concurrent;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;

namespace Kiln;

public static partial class Ui
{
    /// <summary>The game's own confirmation dialog for a mod's question (<see cref="Confirm"/>). Since 0.2.0-dev.32.2.</summary>
    public const string ConfirmCapability = "ui.confirm";

    /// <summary>The game's own confirmation dialog can ask the player now (capability <c>ui.confirm</c>): a game client
    /// on the build Kiln measured the dialog on, every signature resolved, kiln.ui's game-UI integration on, Kiln's two
    /// hooks installed or queued for the next post-frame UI tick, and no fault since. The first read only schedules
    /// installation; it never patches on the caller's thread. <see cref="ConfirmUnavailableReason"/> says why not.
    /// Any thread. Since 0.2.0-dev.32.2.</summary>
    // its true answer is kiln-core's: the native status needs the row ui.confirm available (the analyzers' guard table)
    [AnyThread, CapabilityGuard(ConfirmCapability)]
    public static bool CanConfirm => UiConfirm.Status(out _);

    /// <summary>Why <see cref="CanConfirm"/> is false, in plain words; empty when it is true. Any thread.
    /// Since 0.2.0-dev.32.2.</summary>
    [AnyThread]
    public static string ConfirmUnavailableReason => UiConfirm.Status(out var why) ? "" : why;

    /// <summary>Asks the player a yes/no question in the game's own confirmation dialog (the window the game uses for
    /// its destructive questions), drawn by the game: its look, mouse, keyboard and controller input. The texts are
    /// literal (not localization keys); localize them yourself. Completes with <c>true</c> for the first button
    /// (<paramref name="yes"/>) and <c>false</c> for the second (<paramref name="no"/>) or the game's back/close.
    /// <para>One question shows at a time; the others wait in order (at most 64 waiting, every mod together). A question
    /// waits while the game shows a confirmation of its own. It stays across a world change (the main menu draws it
    /// too): cancel it when it no longer applies. Canceling <paramref name="cancellationToken"/> takes the question off
    /// the screen and cancels the task (<see cref="TaskCanceledException"/>); an answer that came first wins. Unloading
    /// the mod cancels its questions.</para>
    /// <para>Completion: the task completes on the game's main thread, never inside the game's drawing: in a world
    /// through <c>Client.Post</c> (before the client world's next step), in the main menu after the next UI frame. Its
    /// continuations run asynchronously: an <c>await</c> resumes on the caller's synchronization context (the client
    /// thread's after <c>Client.Post</c> or <c>Client.Tick</c>, the mod's scheduler in a server tick); without one, or
    /// with <c>ConfigureAwait(false)</c>, it resumes on a thread-pool thread, which is no tick thread: hop back with
    /// <c>Client.Post</c> before touching the game.</para>
    /// <para>The question is a wish of this client, never authority: a server half checks whatever the answer
    /// triggers.</para>
    /// <para>Since 0.2.0-dev.32.2.</para></summary>
    /// <param name="title">The dialog's title; may be empty. UTF-8, at most 4096 bytes, no NUL.</param>
    /// <param name="body">The question's text; may be empty. UTF-8, at most 4096 bytes, no NUL.</param>
    /// <param name="yes">The first button's caption (the answer true); not empty. At most 4096 UTF-8 bytes, no NUL.</param>
    /// <param name="no">The second button's caption (the answer false); not empty. At most 4096 UTF-8 bytes, no NUL.</param>
    /// <param name="cancellationToken">Takes the question away and cancels the task.</param>
    /// <returns>The player's answer: true = <paramref name="yes"/>, false = <paramref name="no"/> or back/close.</returns>
    /// <exception cref="ArgumentNullException">A text is null.</exception>
    /// <exception cref="ArgumentException"><paramref name="yes"/> or <paramref name="no"/> is empty, or a text holds a
    /// NUL or is over 4096 UTF-8 bytes.</exception>
    /// <exception cref="KilnUnavailableException">The dialog is not available here (<see cref="ConfirmUnavailableReason"/>:
    /// a dedicated server, another game build, a hook refused). The task faults with it too when the game's renderer
    /// faulted while the question was open (the dialog is then off for the session).</exception>
    /// <exception cref="InvalidOperationException">64 questions wait already, the mod's text budget refused a text, or
    /// the mod is unloading.</exception>
    [ClientOnly, AnyThread, RequiresCapability(ConfirmCapability)]
    public static Task<bool> Confirm(string title, string body, string yes, string no,
        CancellationToken cancellationToken = default) =>
        UiConfirm.Ask(title, body, yes, no, cancellationToken);
}

internal static unsafe class UiConfirm
{
    internal const string Service = "kiln.ui.confirm";
    internal const uint Version = 1;
    internal const int TextMax = 4096, ReasonBytes = 192;
    internal const uint Yes = 1, No = 2, Cancelled = 3, Unavailable = 4, Failed = 5;
    internal const int Ok = 0, InvalidArgument = 1, NotFound = 2, ErrUnavailable = 3, BufferTooSmall = 5, Revoked = 6;

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeStatus
    {
        public uint Size, Available, Waiting, Showing;
        public fixed byte Reason[ReasonBytes];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct Result
    {
        public uint Size, Status;
        public ulong Id;
        public fixed byte Reason[ReasonBytes];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct Table
    {
        public ServiceHeader Header;
        public delegate* unmanaged[Cdecl]<NativeStatus*, int> GetStatus;
        public delegate* unmanaged[Cdecl]<ulong, NativeStr, NativeStr, NativeStr, NativeStr,
            delegate* unmanaged[Cdecl]<Result*, void*, void>, void*, ulong*, int> Request;
        public delegate* unmanaged[Cdecl]<ulong, ulong, int> Cancel;
    }

    private static Lazy<nint> _address = new(Find);
    private static nint Find()
    {
        try { return (nint)Services.Get<Table>(Service, Version); }
        catch (Exception e) when (e is InvalidOperationException or TypeLoadException or DllNotFoundException) { return 0; }
    }

    internal static Table* T
    {
        get
        {
            var t = (Table*)Volatile.Read(ref _address).Value;
            return t != null && t->Header.Version >= Version && t->Header.Size >= sizeof(Table) && t->GetStatus != null &&
                t->Request != null && t->Cancel != null ? t : null;
        }
    }

    internal const string NoService = "kiln.ui.confirm is not here: a dedicated server, or a kiln-core older than 0.2.0-dev.32.2";

    /// <summary>The native status (schedules hooks on the next post-frame UI tick): available, else why not.</summary>
    internal static bool Status(out string why)
    {
        var t = T;
        if (t == null) { why = NoService; return false; }
        NativeStatus s = default;
        s.Size = (uint)sizeof(NativeStatus);
        if (t->GetStatus(&s) != Ok) { why = "kiln.ui.confirm did not answer its status"; return false; }
        why = s.Available != 0 ? "" : Text(s.Reason);
        if (s.Available == 0 && why.Length == 0) why = "kiln.ui.confirm is not available";
        return s.Available != 0;
    }

    private static string Text(byte* p)
    {
        var n = 0;
        while (n < ReasonBytes && p[n] != 0) n++;
        return Encoding.UTF8.GetString(p, n);
    }

    // ---- questions ----

    private sealed class Pending(ModContext? mod, ulong owner)
    {
        public readonly ModContext? Mod = mod;
        public readonly ulong Owner = owner;
        public readonly TaskCompletionSource<bool> Tcs = new(TaskCreationOptions.RunContinuationsAsynchronously);
        public ulong NativeId;
        public bool Answered;  // native answer claimed; keep tracking until the dispatcher completes or the mod unloads
        public CancellationTokenRegistration Registration;
    }

    private static readonly object Lock = new();
    private static readonly Dictionary<long, Pending> Pendings = new();
    private static long _next;

    /// <summary>Questions this process has open (tests).</summary>
    internal static int Open { get { lock (Lock) return Pendings.Count; } }

    /// <summary>Where a native answer completes its task (seams for tests): in a world, before the client world's next
    /// step (Client.Post); else after the next UI frame (Kiln.Ui's UI dispatcher).</summary>
    internal static Func<bool> InWorld = static () => Client.InGame;
    internal static Action<Action> PostToClient = static work => Client.Post(work);
    internal static Action<Action> PostToUi = static work => UiKeyDispatch.Post(work, release: true);

    private static void CheckText(string text, string name, bool mayBeEmpty)
    {
        ArgumentNullException.ThrowIfNull(text, name);
        if (!mayBeEmpty && text.Length == 0) throw new ArgumentException($"{name} must not be empty", name);
        if (text.Contains('\0')) throw new ArgumentException($"{name} must not contain NUL", name);
        if (Encoding.UTF8.GetByteCount(text) > TextMax) throw new ArgumentException($"{name} is over {TextMax} UTF-8 bytes", name);
    }

    internal static Task<bool> Ask(string title, string body, string yes, string no, CancellationToken ct)
    {
        CheckText(title, nameof(title), true);
        CheckText(body, nameof(body), true);
        CheckText(yes, nameof(yes), false);
        CheckText(no, nameof(no), false);
        if (ct.IsCancellationRequested) return Task.FromCanceled<bool>(ct);
        var mod = UiModCalls.Caller;
        UiModCalls.RequireAlive(mod);
        var t = T;
        if (t == null) throw new KilnUnavailableException(Ui.ConfirmCapability, NoService);
        UiModCalls.Watch(mod);  // unload cancels its questions (UiEngine.Retire -> RemoveOwnedBy)
        var owner = UiValueBridge.OwnerOf(mod);
        var key = Interlocked.Increment(ref _next);
        var p = new Pending(mod, owner);
        lock (Lock)
        {
            UiModCalls.RequireAlive(mod);
            Pendings[key] = p;  // before the native call: its done() may come at the next UI frame
        }
        ulong id = 0;
        int rc;
        try
        {
            rc = t->Request(owner, Utf8.Of(title), Utf8.Of(body), Utf8.Of(yes), Utf8.Of(no), &OnDone, (void*)key, &id);
        }
        catch
        {
            lock (Lock) Pendings.Remove(key);
            throw;
        }
        if (rc != Ok || id == 0)
        {
            lock (Lock) Pendings.Remove(key);
            switch (rc)
            {
                case ErrUnavailable:
                    Status(out var why);
                    throw new KilnUnavailableException(Ui.ConfirmCapability, why.Length > 0 ? why : "kiln.ui.confirm is not available");
                case InvalidArgument:
                    throw new ArgumentException("kiln.ui.confirm refused the question's texts (UTF-8, at most 4096 bytes each, no NUL; yes and no not empty)");
                case BufferTooSmall:
                    throw new InvalidOperationException("Ui.Confirm refused: 64 questions wait already, or the mod's text budget or rate refused a text (kiln.log names a refused text)");
                case Revoked:
                    throw new InvalidOperationException("the mod is unloading");
                default:
                    throw new InvalidOperationException($"Ui.Confirm: kiln.ui.confirm refused the question ({rc})");
            }
        }
        bool retired;
        lock (Lock)
        {
            p.NativeId = id;
            retired = !Pendings.ContainsKey(key);
        }
        if (retired)
        {
            // Unload can remove the pending while Request is still returning its id. Retire could not cancel id 0;
            // now that the id exists, close the native question as well (an already delivered answer is NOT_FOUND).
            t->Cancel(owner, id);
            return p.Tcs.Task;
        }
        if (ct.CanBeCanceled)
        {
            var registration = ct.Register(static state =>
            {
                var (k, token) = ((long, CancellationToken))state!;
                Cancel(k, token);
            }, (key, ct));
            bool finished;
            lock (Lock)
            {
                finished = !Pendings.ContainsKey(key) || p.Answered;
                if (!finished) p.Registration = registration;
            }
            // done(), cancellation or unload may have won before Register returned. Do not leave its registration
            // attached to the caller's token after the pending has stopped observing cancellation.
            if (finished) registration.Dispose();
        }
        if (mod is { Alive: false }) RemoveOwnedBy(mod);  // unload raced the question: never an orphan
        return p.Tcs.Task;
    }

    /// <summary>The token was canceled: the question comes off the screen and the task is canceled now.</summary>
    private static void Cancel(long key, CancellationToken ct)
    {
        Pending? p;
        lock (Lock)
        {
            if (!Pendings.TryGetValue(key, out p) || p.Answered) return;  // answered first
        }
        var t = T;
        // NOT_FOUND also means the native answer has arrived and done() is queued for the post-frame tick. Do not
        // turn that answer into cancellation just because its managed callback has not run yet.
        if (t != null && p.NativeId != 0 && t->Cancel(p.Owner, p.NativeId) == NotFound) return;
        lock (Lock)
        {
            if (p.Answered || !Pendings.Remove(key)) return;  // done() won while native cancel was running
        }
        p.Tcs.TrySetCanceled(ct);
    }

    /// <summary>Unload: the mod's questions come off the screen and their tasks are canceled.</summary>
    internal static void RemoveOwnedBy(ModContext mod)
    {
        List<Pending> gone = [];
        lock (Lock)
        {
            foreach (var (k, p) in Pendings.ToArray())
                if (ReferenceEquals(p.Mod, mod)) { Pendings.Remove(k); gone.Add(p); }
        }
        var t = T;
        foreach (var p in gone)
        {
            if (t != null && p.NativeId != 0) t->Cancel(p.Owner, p.NativeId);
            p.Registration.Dispose();
            p.Tcs.TrySetCanceled();
        }
    }

    /// <summary>kiln-core's end of a question: on the game's UI thread after a UI frame, once.</summary>
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void OnDone(Result* r, void* user)
    {
        try
        {
            if (r == null || r->Size < sizeof(Result)) return;
            var key = (long)user;
            Pending? p;
            lock (Lock)
            {
                if (!Pendings.TryGetValue(key, out p) || p.Answered) return;  // canceled, unloaded or answered first
                p.Answered = true;  // token cancellation loses now, but unload still owns this task until completion
            }
            var status = r->Status;
            var why = Text(r->Reason);
            p.Registration.Dispose();
            Complete(key, p, status, why);
        }
        catch (Exception e)
        {
            UiEngine.Log(LogLevel.Error, $"Ui.Confirm: an answer could not be delivered: {e}");
        }
    }

    private static void Complete(long key, Pending p, uint status, string why)
    {
        Action work = () =>
        {
            lock (Lock)
            {
                if (!Pendings.Remove(key)) return;  // unloaded, or the other dispatcher completed first
                if (p.Mod is { Alive: false } || status == Cancelled) p.Tcs.TrySetCanceled();
                else if (status == Yes) p.Tcs.TrySetResult(true);
                else if (status == No) p.Tcs.TrySetResult(false);
                else p.Tcs.TrySetException(new KilnUnavailableException(Ui.ConfirmCapability,
                    why.Length > 0 ? why : status == Failed ? "the game's confirmation dialog faulted" : "kiln.ui.confirm went unavailable"));
            }
        };
        if (InWorld())
        {
            PostToClient(work);
            // a world that ends before its next step keeps Client.Post's work waiting for the next world: out of the
            // world, a UI frame completes it instead (each completion is a TrySet: the first one wins)
            PostToUi(() => WhenOutOfWorld(p, work));
        }
        else PostToUi(work);
    }

    private static void WhenOutOfWorld(Pending p, Action work)
    {
        if (p.Tcs.Task.IsCompleted) return;
        if (!InWorld()) work();
        else PostToUi(() => WhenOutOfWorld(p, work));
    }

    internal static void ResetForTests()
    {
        lock (Lock) Pendings.Clear();
        Volatile.Write(ref _address, new Lazy<nint>(Find));
        InWorld = static () => Client.InGame;
        PostToClient = static work => Client.Post(work);
        PostToUi = static work => UiKeyDispatch.Post(work, release: true);
    }
}
