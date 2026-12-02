// SPDX-License-Identifier: MIT
// The game's own chat in an offline world (lane chat-offline, 0.2.0-dev.32.11): the lines the player sends there. The
// game sends nothing offline (docs/re/chat-input.md "Offline worlds"); kiln.ui takes the line from the HUD chat and
// Kiln.Ui hands it here on the world's tick. Internal: no mod API.
using System.Text;

namespace Kiln;

/// <summary>
/// What a line sent in the game's chat of an offline world does. A command (it starts with
/// <see cref="Commands.Prefix"/>) is queued in the world's chat as if the local player had typed it
/// (<see cref="Chat.Diagnostics.Inject"/>): <see cref="Chat.Received"/> handlers, Kiln's commands and every other
/// subscriber of kiln.chat (kiln-emf's EMF commands) see it exactly as on a server; replies come back as server lines.
/// Any other text is shown to the local player only, as a notice "Name: text": the world has no one else, and the game
/// shows typed lines only when its text chat is on (it is off offline), while it shows notices. A slash line naming no
/// Kiln command goes on as typed (another loader's command, kiln-emf's, may take it); when no one took it, the player
/// gets Kiln's "Unknown command" notice instead (<see cref="Pump"/>), never their line echoed. Nothing goes over a
/// network and nothing calls Steam: the world's server runs in this process.
/// </summary>
internal static class OfflineChat
{
    /// <summary>The longest line the chat takes (kiln.chat's limit, the game's field).</summary>
    internal const int MaxBytes = Chat.MaxBytes;

    internal enum Outcome
    {
        /// <summary>A command line, queued in the world's chat as typed by the local player.</summary>
        Command,
        /// <summary>Text, shown to the local player.</summary>
        Shown,
        /// <summary>Kiln.Chat cannot take a line now (no kiln.chat, no hosted local player in the world's chat).</summary>
        NotReady,
        /// <summary>Not a chat line: empty, only spaces, control characters or longer than <see cref="MaxBytes"/>.</summary>
        Refused,
    }

    /// <summary>The local player of a game that hosts the world running here, as the world's chat knows them; null when
    /// there is none (the main menu, a joined game, a dedicated server, a player still loading, no kiln.chat). Tests
    /// replace <see cref="ConsoleControl.LocalHost"/>.</summary>
    internal static ChatPlayer? LocalPlayer()
    {
        if (!Chat.Available) return null;
        var local = ConsoleControl.LocalHost();
        if (local.IsNone) return null;
        var player = Chat.FindPlayer(local);
        return player is { Connection: not 0 } ? player : null;
    }

    /// <summary>Kiln.Chat can take a line now. kiln.ui opens the game's chat offline only while this holds.</summary>
    internal static bool Ready => LocalPlayer() is not null;

    /// <summary>A line the player sent in the game's chat of an offline world. Tick thread.</summary>
    internal static Outcome Submit(string text)
    {
        if (!ValidLine(text)) return Outcome.Refused;
        if (LocalPlayer() is not { } player) return Outcome.NotReady;
        try
        {
            if (Commands.IsCommandLine(text))
            {
                if (Commands.PassesThrough(text)) Watch(player, text);
                Chat.Diagnostics.Inject(player.Connection, text);
                return Outcome.Command;
            }
            return Chat.Notice(player.Entity, string.IsNullOrEmpty(player.Name) ? text : player.Name + ": " + text)
                ? Outcome.Shown : Outcome.NotReady;
        }
        catch (Exception e) when (e is InvalidOperationException or NotSupportedException)
        {
            // the world's chat went away between the check and the call (the world closes)
            Backend.Current.Log(0, LogLevel.Warn, "kiln.chat: offline chat: a line could not be handled: " + e.GetType().Name);
            return Outcome.NotReady;
        }
    }

    // ---- a slash line naming no Kiln command: did anyone take it? ----
    // kiln.chat hands an injected line to every subscriber (Kiln.Chat, kiln-emf, native plugins) at the next step, and
    // passes it to the game when none consumed it; the game does not show typed lines offline, so the player would see
    // nothing. Only kiln.chat knows whether a subscriber consumed it: its Consumed counter. When the line arrives
    // (Seen, before any subscriber has decided) the counter is read; once kiln.chat is done with it (the next service
    // tick, Pump) an unchanged counter means no one took it, and the player gets Kiln's "Unknown command" notice. A
    // changed counter (this line or one after it was consumed) stays silent: never a wrong notice.

    private sealed class Watched(EntityId player, uint connection, string text, long since)
    {
        public readonly EntityId Player = player;
        public readonly uint Connection = connection;
        public readonly string Text = text;
        public readonly long Since = since;
        public ulong? ConsumedBefore;
    }

    /// <summary>How long a watched line may take to arrive (a world that closed meanwhile never delivers it).</summary>
    internal const long WatchMs = 10_000;
    internal const int MaxWatched = 16;
    internal static Func<long> Now = static () => Environment.TickCount64;
    private static readonly object WatchLock = new();
    private static readonly List<Watched> Watching = new();
    private static int _pumpStarted;

    private static void Watch(ChatPlayer player, string text)
    {
        if (Interlocked.Exchange(ref _pumpStarted, 1) == 0) ServiceTick.Add("kiln offline chat checks", static (in TickInfo _) => Pump());
        lock (WatchLock)
        {
            if (Watching.Count >= MaxWatched) Watching.RemoveAt(0);
            Watching.Add(new Watched(player.Entity, player.Connection, text, Now()));
        }
    }

    /// <summary>kiln.chat hands a line to Kiln.Chat (before any subscriber decided): a watched one notes the consumed
    /// counter now. Tick thread.</summary>
    internal static void Seen(ChatMessage message)
    {
        lock (WatchLock)
        {
            if (Watching.Count == 0) return;
            var w = Watching.Find(x => x.ConsumedBefore is null && x.Connection == message.Connection && x.Text == message.Text);
            if (w is null) return;
            w.ConsumedBefore = Chat.Status.Consumed;
        }
    }

    /// <summary>Watched lines kiln.chat is done with: unchanged consumed counter, the "Unknown command" notice to the
    /// player who typed it. Runs on the service tick (after kiln.chat's delivery of that step). Tick thread.</summary>
    internal static void Pump()
    {
        List<Watched> done;
        lock (WatchLock)
        {
            if (Watching.Count == 0) return;
            var now = Now();
            done = Watching.Where(w => w.ConsumedBefore is not null).ToList();
            Watching.RemoveAll(w => w.ConsumedBefore is not null || now - w.Since > WatchMs);
        }
        if (done.Count == 0) return;
        var consumed = Chat.Status.Consumed;
        foreach (var w in done)
        {
            if (consumed != w.ConsumedBefore) continue;  // taken by a subscriber (or a later line was): say nothing
            try { Chat.Notice(w.Player, Commands.UnknownText(Commands.LineName(w.Text))); }
            catch (Exception e) when (e is InvalidOperationException or NotSupportedException) { }  // the world closed
        }
    }

    internal static void ResetForTests()
    {
        lock (WatchLock) Watching.Clear();
        Now = static () => Environment.TickCount64;
    }

    private static readonly UTF8Encoding StrictUtf8 = new(false, true);

    /// <summary>What the game's chat field sends: 1..<see cref="MaxBytes"/> UTF-8 bytes, no control characters, not
    /// only spaces. kiln.ui checks the same before it queues a line.</summary>
    internal static bool ValidLine(string? text)
    {
        if (string.IsNullOrWhiteSpace(text)) return false;
        foreach (var c in text)
            if (char.IsControl(c)) return false;
        try { return StrictUtf8.GetByteCount(text) <= MaxBytes; }
        catch (EncoderFallbackException) { return false; }  // an unpaired surrogate
    }
}
