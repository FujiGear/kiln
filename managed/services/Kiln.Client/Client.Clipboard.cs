// SPDX-License-Identifier: MIT
// Client.CopyToClipboard (0.2.0-dev.32.12, docs/kiln/client.md "The clipboard"): text onto the player's system clipboard
// from a mod on a game client, the same Windows call Kiln's own Copy buttons make (ClipboardText, Client.OpenUrl.cs; under
// Proton, Wine hands it to the desktop's clipboard). Rules: a game client only (a dedicated server answers Unavailable),
// only while the game window has the focus (a mod cannot fill the clipboard while the player works in another program),
// text of 1 to 4096 UTF-8 bytes, well-formed UTF-16 (no lone surrogate), no control characters but tab, line feed and
// carriage return. A refusal is a result, never an exception (a null text is a bad argument: ArgumentNullException); the
// log line says why once per reason and never quotes the text. Any thread: the clipboard is opened and closed inside the
// call, on the calling thread, using the foreground game window as the Win32 clipboard owner (no new window).
// Capability client.clipboard (Kiln.Blocks reports it
// with client.open_url).
using System.Text;

namespace Kiln;

/// <summary>What <see cref="Client.CopyToClipboard"/> did. Since 0.2.0-dev.32.12.</summary>
public enum ClipboardResult
{
    /// <summary>The text is on the system clipboard.</summary>
    Copied,

    /// <summary>Not copied: text that breaks the rules (empty, longer than 4096 UTF-8 bytes, a control character or a
    /// lone surrogate), or the game window does not have the focus. A warn-once log line says why, never the text.</summary>
    Refused,

    /// <summary>Not copied: another program holds the clipboard open right now, or the system refused the copy. Trying
    /// again a moment later can work.</summary>
    Busy,

    /// <summary>Not copied: no game client here (a dedicated server), or a system without a clipboard Kiln can write
    /// (<see cref="Client.ClipboardAvailable"/> false).</summary>
    Unavailable,
}

public static partial class Client
{
    /// <summary>The capability row of <see cref="CopyToClipboard"/>.</summary>
    internal const string ClipboardCapability = "client.clipboard";

    /// <summary>The most UTF-8 bytes <see cref="CopyToClipboard"/> takes (the limit of a chat line's Copy action).</summary>
    public const int ClipboardMaxBytes = ClipboardWriter.MaxBytes;

    /// <summary><see cref="CopyToClipboard"/> can copy here: a game client on a system with a clipboard Kiln writes
    /// (Windows, and Proton or Wine). False on a dedicated server. Capability <c>client.clipboard</c>. Since
    /// 0.2.0-dev.32.12.</summary>
    [AnyThread]
    public static bool ClipboardAvailable => ClipboardWriter.Available();

    /// <summary>Puts <paramref name="text"/> on the player's system clipboard, as Kiln's own Copy buttons do. Only while the
    /// game window has the focus, so a mod copies in answer to the player (a key, a click, a menu entry), not behind their
    /// back. Text: 1 to <see cref="ClipboardMaxBytes"/> UTF-8 bytes, no control characters but tab, line feed and carriage
    /// return. Game client only; any thread (the call opens and closes the clipboard itself and returns at once). Since
    /// 0.2.0-dev.32.12.</summary>
    /// <returns><see cref="ClipboardResult.Copied"/>; <see cref="ClipboardResult.Refused"/> (the text breaks the rules or the
    /// game has no focus: a warn-once log line says why, never the text); <see cref="ClipboardResult.Busy"/> (another program
    /// holds the clipboard: try again later); <see cref="ClipboardResult.Unavailable"/> (a dedicated server, or no clipboard
    /// Kiln can write).</returns>
    /// <exception cref="ArgumentNullException"><paramref name="text"/> is null.</exception>
    [ClientOnly, AnyThread]
    public static ClipboardResult CopyToClipboard(string text) => ClipboardWriter.Copy(text);
}

/// <summary>Client.CopyToClipboard's steps, with seams for tests: the side, the focus, the system call.</summary>
internal static class ClipboardWriter
{
    internal const int MaxBytes = 4096;

    internal static Func<bool> IsGameClient = static () =>
    {
        try { return Client.Available && Client.IsClient; }
        catch (Exception e) when (e is InvalidOperationException or TypeLoadException) { return false; }
    };
    internal static Func<bool> SystemClipboard = static () => OperatingSystem.IsWindows();
    internal static Func<bool> HasFocus = UrlOpener.GameHasFocus;
    internal static Func<string, bool> Write = ClipboardText.Set;
    internal static Action<string> Warn = static text =>
    {
        try { Backend.Current.Log(0, LogLevel.Warn, text); }
        catch (Exception) { }
    };

    private static readonly HashSet<string> Warned = new(StringComparer.Ordinal);

    internal static bool Available() => IsGameClient() && SystemClipboard();

    /// <summary>Null when <paramref name="text"/> may go on the clipboard, else why not (never quoting it).</summary>
    internal static string? Problem(string text)
    {
        if (text.Length == 0) return "empty text";
        for (var i = 0; i < text.Length; i++)
        {
            var c = text[i];
            if (char.IsHighSurrogate(c))
            {
                if (i + 1 < text.Length && char.IsLowSurrogate(text[i + 1])) { i++; continue; }
                return "a lone surrogate (not well-formed UTF-16)";
            }
            if (char.IsLowSurrogate(c)) return "a lone surrogate (not well-formed UTF-16)";
            if (c is '\t' or '\n' or '\r') continue;
            if (c < 0x20 || c is >= '\u007f' and <= '\u009f') return "a control character (only tab, line feed and carriage return are taken)";
        }
        return Encoding.UTF8.GetByteCount(text) > MaxBytes ? $"more than {MaxBytes} UTF-8 bytes" : null;
    }

    public static ClipboardResult Copy(string text)
    {
        ArgumentNullException.ThrowIfNull(text);
        if (!Available()) return ClipboardResult.Unavailable;
        if (Problem(text) is { } problem)
        {
            WarnOnce(problem);
            return ClipboardResult.Refused;
        }
        if (!HasFocus())
        {
            WarnOnce("the game window does not have the focus");
            return ClipboardResult.Refused;
        }
        return Write(text) ? ClipboardResult.Copied : ClipboardResult.Busy;
    }

    private static void WarnOnce(string reason)
    {
        lock (Warned)
            if (!Warned.Add(reason)) return;
        Warn($"Client.CopyToClipboard: a copy was refused: {reason} (the text itself is not logged)");
    }

    internal static void ResetForTests()
    {
        lock (Warned) Warned.Clear();
        IsGameClient = static () =>
        {
            try { return Client.Available && Client.IsClient; }
            catch (Exception e) when (e is InvalidOperationException or TypeLoadException) { return false; }
        };
        SystemClipboard = static () => OperatingSystem.IsWindows();
        HasFocus = UrlOpener.GameHasFocus;
        Write = ClipboardText.Set;
    }
}
