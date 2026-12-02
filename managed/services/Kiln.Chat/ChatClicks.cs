// SPDX-License-Identifier: MIT
// Clickable rich lines, the server's half (GitHub #44 phase 3, DESIGN 4.2; WIRE-DECISIONS.md "Phase 3"). A rich send
// remembers the run and callback actions it issued to each reader (per connection and line id); the reader's Click
// (kiln:chatlines 3) names a line id and an action index, and the server runs only what it issued itself: a run line is
// queued as typed by that player (kiln.chat's inject: Chat.Received, Kiln's commands, kiln-emf and the game see a typed
// line, permissions as typed), a callback runs in its mod's context. Tokens expire (run 10 min, callbacks their ttl),
// callbacks have uses per reader, 4 Clicks a second per connection, 512 lines per connection, gone with the connection
// and (callbacks) with their mod. Nothing a client sends is ever run as given.
namespace Kiln;

/// <summary>A player clicked a <see cref="ClickAction.Callback"/>: handed to the callback on the tick thread, in the
/// context of the mod that made it. Since 0.2.0-dev.32.12.</summary>
public sealed class ChatClick
{
    internal ChatClick(ChatPlayer player, int usesLeft)
    {
        Player = player;
        UsesLeft = usesLeft;
    }

    /// <summary>The player who clicked, as the chat sees them (entity, name, connection, rights).</summary>
    public ChatPlayer Player { get; }

    /// <summary>The player's name as the chat shows it (never null; "Player" when the game gave none).</summary>
    public string PlayerName => string.IsNullOrEmpty(Player.Name) ? "Player" : Player.Name;

    /// <summary>How many more times this player may click this button (0: this was the last).</summary>
    public int UsesLeft { get; }

    /// <summary>The player as a <see cref="Kiln.PlayerRef"/> (<see cref="PlayerRef.None"/> while still loading). Tick thread.</summary>
    /// <exception cref="KilnUnavailableException">No service supplies players (<c>identity.players</c>).</exception>
    [TickThreadOnly]
    public PlayerRef PlayerRef => (PlayerRef)Player;
}

/// <summary>What happened to one Click.</summary>
internal enum ChatClickOutcome
{
    /// <summary>The action was issued to this connection and is still clickable: run it.</summary>
    Run,
    /// <summary>Issued, but its time or uses are over (or its mod unloaded): "This button has expired."</summary>
    Expired,
    /// <summary>Never issued to this connection (another reader's id, a forgotten line, an index past the list).</summary>
    Unknown,
    /// <summary>The action runs on the client alone (suggest, copy, url, internal): a client never sends it.</summary>
    NotServerAction,
    /// <summary>More than <see cref="ChatClickTokens.PerSecond"/> Clicks in a second from this connection: dropped.</summary>
    RateLimited,
}

/// <summary>The run and callback actions issued per reader. Keys are connections (a <see cref="NetPeer"/>, or
/// <see cref="ChatClickTokens.Local"/> for the hosted player). Any thread (one lock).</summary>
internal static class ChatClickTokens
{
    internal const int PerSecond = 4, MaxLines = 512;
    internal static readonly TimeSpan RunTtl = TimeSpan.FromMinutes(10);

    /// <summary>The key of the player of a world hosted in this process (no network peer).</summary>
    internal static readonly object Local = new();

    internal static Func<long> Now = static () => Environment.TickCount64;

    private sealed class Line(ClickAction?[] actions, long issued)
    {
        public readonly ClickAction?[] Actions = actions;  // null: a client-only action (nothing to run here) or a dropped callback
        public readonly long Issued = issued;
        public readonly int[] Used = new int[actions.Length];
    }

    private sealed class Reader
    {
        public readonly Dictionary<uint, Line> Lines = new();
        public readonly Queue<uint> Order = new();
        public readonly Queue<long> Clicks = new();
    }

    private static readonly object Gate = new();
    private static readonly Dictionary<object, Reader> Readers = new(ReferenceEqualityComparer.Instance);
    private static int _retireHooked;

    internal static bool ServerAction(ClickAction a) => a.WireKind is 0 or ClickAction.WireCallback;

    /// <summary>A rich line went to <paramref name="key"/>'s reader with these actions (wire order). Lines without a run or
    /// callback are not kept.</summary>
    internal static void Issue(object key, uint id, IReadOnlyList<ClickAction> actions)
    {
        if (!actions.Any(ServerAction)) return;
        var kept = actions.Select(a => ServerAction(a) ? a : null).ToArray();
        if (kept.Any(a => a?.Owner is not null) && Interlocked.Exchange(ref _retireHooked, 1) == 0) ModCalls.OnRetire(DropMod);
        lock (Gate)
        {
            if (!Readers.TryGetValue(key, out var r)) Readers[key] = r = new Reader();
            if (r.Lines.ContainsKey(id)) return;  // ids never repeat; a repeat is not a new grant
            r.Lines[id] = new Line(kept, Now());
            r.Order.Enqueue(id);
            while (r.Order.Count > MaxLines) r.Lines.Remove(r.Order.Dequeue());
        }
    }

    /// <summary>One Click from <paramref name="key"/>: the action to run (a use is spent), or why not.</summary>
    internal static ChatClickOutcome Take(object key, uint id, int index, out ClickAction? action, out int usesLeft)
    {
        action = null;
        usesLeft = 0;
        var now = Now();
        lock (Gate)
        {
            if (!Readers.TryGetValue(key, out var r)) r = Readers[key] = new Reader();
            while (r.Clicks.Count > 0 && now - r.Clicks.Peek() >= 1000) r.Clicks.Dequeue();
            if (r.Clicks.Count >= PerSecond) return ChatClickOutcome.RateLimited;
            r.Clicks.Enqueue(now);
            if (!r.Lines.TryGetValue(id, out var line) || index < 0 || index >= line.Actions.Length) return ChatClickOutcome.Unknown;
            var a = line.Actions[index];
            if (a is null)
                return line.Used[index] < 0 ? ChatClickOutcome.Expired : ChatClickOutcome.NotServerAction;
            var ttlMs = a.WireKind == ClickAction.WireCallback ? a.TtlSeconds * 1000L : (long)RunTtl.TotalMilliseconds;
            if (now - line.Issued >= ttlMs) return ChatClickOutcome.Expired;
            if (a.WireKind == ClickAction.WireCallback)
            {
                if (a.Owner is { Alive: false } || line.Used[index] >= a.Uses) return ChatClickOutcome.Expired;
                line.Used[index]++;
                usesLeft = a.Uses - line.Used[index];
            }
            action = a;
            return ChatClickOutcome.Run;
        }
    }

    /// <summary>The connection left: its lines go.</summary>
    internal static void Forget(object key)
    {
        lock (Gate) Readers.Remove(key);
    }

    /// <summary>A mod unloads: its callbacks go (a later click on one: expired).</summary>
    internal static void DropMod(ModContext mod)
    {
        lock (Gate)
            foreach (var r in Readers.Values)
                foreach (var line in r.Lines.Values)
                    for (var i = 0; i < line.Actions.Length; i++)
                        if (line.Actions[i] is { } a && ReferenceEquals(a.Owner, mod))
                        {
                            line.Actions[i] = null;
                            line.Used[i] = -1;  // was a callback: "expired", not "client-only"
                        }
    }

    internal static int CountForTests(object key)
    {
        lock (Gate) return Readers.TryGetValue(key, out var r) ? r.Lines.Count : 0;
    }

    internal static void ResetForTests()
    {
        lock (Gate) Readers.Clear();
        Now = static () => Environment.TickCount64;
    }
}

/// <summary>What the server does with a Click (tick thread).</summary>
internal static class ChatClickServer
{
    /// <summary>The player's answer to a button whose time or uses are over.</summary>
    internal const string ExpiredText = "This button has expired.";

    /// <summary>The calls a Click makes (kiln.chat; a fake in tests).</summary>
    internal interface IActions
    {
        ChatPlayer? Find(EntityId player);
        void RunAsTyped(ChatPlayer player, string line);
        void Tell(ChatPlayer player, string text);
    }

    private sealed class Native : IActions
    {
        public ChatPlayer? Find(EntityId player) => Chat.FindPlayer(player);
        public void RunAsTyped(ChatPlayer player, string line) => Chat.Diagnostics.Inject(player.Connection, line);
        public void Tell(ChatPlayer player, string text) => Chat.Notice(player.Entity, text);
    }

    internal static IActions Actions = new Native();

    private static readonly HashSet<object> Warned = new(ReferenceEqualityComparer.Instance);

    /// <summary>One Click from <paramref name="key"/>'s connection, whose player is <paramref name="player"/> (the
    /// connection's, never anything in the message).</summary>
    internal static ChatClickOutcome OnClick(object key, EntityId player, ChatLinesClick click)
    {
        var outcome = ChatClickTokens.Take(key, click.Id, click.Index, out var action, out var usesLeft);
        switch (outcome)
        {
            case ChatClickOutcome.Run:
                if (player.IsNone || Actions.Find(player) is not { } who) return ChatClickOutcome.Unknown;
                try
                {
                    if (action!.WireKind == 0) Actions.RunAsTyped(who, action.Value);
                    else if (action.OnClick is { } onClick)
                        ModCalls.Invoke(action.Owner, () => onClick(new ChatClick(who, usesLeft)), "a chat click callback", asKiln: action.Owner is null);
                }
                catch (Exception e) when (e is InvalidOperationException or NotSupportedException or KilnUnavailableException)
                {
                    Backend.Current.Log(0, LogLevel.Warn, "kiln:chatlines: a click could not run: " + e.GetType().Name);
                }
                break;
            case ChatClickOutcome.Expired:
                if (!player.IsNone && Actions.Find(player) is { } p)
                {
                    try { Actions.Tell(p, ExpiredText); }
                    catch (Exception e) when (e is InvalidOperationException or NotSupportedException or KilnUnavailableException) { }
                }
                break;
            case ChatClickOutcome.Unknown or ChatClickOutcome.NotServerAction:
                bool first;
                lock (Warned) first = Warned.Add(key);
                if (first)
                    Backend.Current.Log(0, LogLevel.Warn, $"kiln:chatlines: a click on a line this connection was not given was dropped ({outcome}; once per connection)");
                break;
        }
        return outcome;
    }

    internal static void Forget(object key)
    {
        ChatClickTokens.Forget(key);
        lock (Warned) Warned.Remove(key);
    }

    internal static void ResetForTests()
    {
        Actions = new Native();
        lock (Warned) Warned.Clear();
        ChatClickTokens.ResetForTests();
    }
}
