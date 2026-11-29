// SPDX-License-Identifier: MIT
// The public model of Kiln's server windows (mod API 0.2.30; docs/kiln/services/server-ui.md): a window a server mod
// offers, the viewer a page is built for, the page and its rows, and a submit's reply. ServerUi.cs registers windows;
// ServerUiHost.cs checks every message against what was sent; ServerUiSubmit.cs holds what a button sent.
namespace Kiln;

/// <summary>A window a server mod offers to the players of its server. Each player's Kiln lists it in the Kiln menu's
/// Server section and draws the pages the server builds for that player; the client keeps nothing but what is on screen.
/// Since mod API 0.2.30.</summary>
public sealed record ServerWindow
{
    /// <summary>The window's id, <c>[a-z][a-z0-9-]{0,63}</c>, unique within the mod.</summary>
    public required string Id { get; init; }

    /// <summary>The entry's and the window's title, 1 to 64 characters.</summary>
    public required string Title { get; init; }

    /// <summary>Who sees the entry and may send to it. Kiln calls it on the server, tick thread, before every page it
    /// builds and before every submit it hands on: a player it refuses gets nothing, and a submit from them is refused
    /// without calling <see cref="Submit"/>.</summary>
    public required Func<ServerUiViewer, bool> Visible { get; init; }

    /// <summary>The page for this viewer now (tick thread): when the player opens the window, after each submit, when the
    /// mod calls <see cref="ServerUi.Refresh"/>, and every <see cref="RefreshEvery"/> while it is open.</summary>
    public required Func<ServerUiViewer, ServerPage> Page { get; init; }

    /// <summary>A button was pressed (tick thread; the task may continue on the mod's scheduler). The submit holds the
    /// values of the fields the button sends; secret fields are opened only here and must be disposed after use (Kiln
    /// disposes any left when the task completes).</summary>
    public required Func<ServerUiSubmit, ValueTask<ServerUiReply>> Submit { get; init; }

    /// <summary>Rebuild the page this often while it is open (1 to 60 s), or null for only after submits and
    /// <see cref="ServerUi.Refresh"/>.</summary>
    public TimeSpan? RefreshEvery { get; init; }
}

/// <summary>The player a page is built for or a submit came from: always the sender's own player, from the connection,
/// never from a message.</summary>
/// <param name="Player">The player's entity on the server.</param>
/// <param name="Name">The player's name, as the server knows it.</param>
/// <param name="SteamId">The player's SteamID64 as the server knows it; 0 when unknown.</param>
/// <param name="AccountId">The game's account id for the player; 0 when unknown.</param>
/// <param name="Hosted">The viewer is the host's own character (a game that hosts its world), not a joined player.</param>
public sealed record ServerUiViewer(EntityId Player, string Name, ulong SteamId, ulong AccountId, bool Hosted);

/// <summary>One page: rows top to bottom, at most 200 rows and 32 KiB on the wire.</summary>
/// <param name="Rows">The rows, top to bottom.</param>
public sealed record ServerPage(IReadOnlyList<ServerRow> Rows)
{
    /// <summary>A line under the title (an answer to the last submit, a warning), or null.</summary>
    public string? Notice { get; init; }
}

/// <summary>A row of a server page. Ids are <c>[a-z][a-z0-9_-]{0,63}</c>, unique in the page.</summary>
public abstract record ServerRow
{
    /// <summary>The row's id, <c>[a-z][a-z0-9_-]{0,63}</c>, unique in the page. A button's <see cref="ServerButtonRow.Sends"/>
    /// and a submit's values name rows by it.</summary>
    public required string Id { get; init; }
}

/// <summary>How a <see cref="ServerTextRow"/> is drawn.</summary>
public enum ServerTextStyle
{
    /// <summary>Plain text.</summary>
    Normal,
    /// <summary>A section heading.</summary>
    Heading,
    /// <summary>Greyed: a hint or a detail.</summary>
    Muted,
    /// <summary>Something that worked.</summary>
    Success,
    /// <summary>Something to look at.</summary>
    Warning,
    /// <summary>Something that failed.</summary>
    Error,
}

/// <summary>Text (1 to 2048 characters, wrapped).</summary>
public sealed record ServerTextRow : ServerRow
{
    /// <summary>The text, 1 to 2048 characters, wrapped to the window.</summary>
    public required string Text { get; init; }
    /// <summary>How it is drawn.</summary>
    public ServerTextStyle Style { get; init; }
}

/// <summary>The state of one line of a <see cref="ServerChecklistRow"/>.</summary>
public enum ServerCheckState
{
    /// <summary>Done (a tick).</summary>
    Done,
    /// <summary>In progress.</summary>
    Working,
    /// <summary>Not started, or waiting for something else.</summary>
    Waiting,
    /// <summary>Failed (a cross).</summary>
    Failed,
}

/// <summary>One line of a checklist: a mark, a label and an optional detail line.</summary>
/// <param name="Label">The line's label (1 to 256 characters).</param>
/// <param name="State">Its mark.</param>
/// <param name="Detail">A grey line under it (at most 512 characters), or null.</param>
public sealed record ServerCheck(string Label, ServerCheckState State, string? Detail = null);

/// <summary>A checklist (1 to 16 lines).</summary>
public sealed record ServerChecklistRow : ServerRow
{
    /// <summary>The lines, 1 to 16.</summary>
    public required IReadOnlyList<ServerCheck> Items { get; init; }
}

/// <summary>What a <see cref="ServerFieldRow"/> takes.</summary>
public enum ServerFieldKind
{
    /// <summary>One line of text.</summary>
    Text,
    /// <summary>A masked field: shown masked, no copy or cut, never kept by the client after the window closes or the
    /// submit is sent, never written to any log on either side, sealed to the server's key on the wire.</summary>
    Secret,
    /// <summary>A whole number.</summary>
    Number,
}

/// <summary>An input field.</summary>
public sealed record ServerFieldRow : ServerRow
{
    /// <summary>The label beside the field (1 to 128 characters).</summary>
    public required string Label { get; init; }
    /// <summary>What it takes.</summary>
    public ServerFieldKind Kind { get; init; }
    /// <summary>The text the field starts with; must be null for <see cref="ServerFieldKind.Secret"/> (a page that sets it
    /// throws <see cref="ArgumentException"/>: a server never sends a secret back).</summary>
    public string? Value { get; init; }
    /// <summary>At most this many UTF-8 bytes (2 to 1024, default 128).</summary>
    public int MaxBytes { get; init; } = 128;
    /// <summary>A grey hint inside the empty field, or null.</summary>
    public string? Hint { get; init; }
}

/// <summary>One option of a <see cref="ServerChoiceRow"/>.</summary>
/// <param name="Value">What a submit carries when it is chosen (1 to 128 characters, unique in the row).</param>
/// <param name="Label">What the player sees (1 to 128 characters).</param>
public sealed record ServerChoice(string Value, string Label);

/// <summary>A drop-down (1 to 64 options).</summary>
public sealed record ServerChoiceRow : ServerRow
{
    /// <summary>The label beside it (1 to 128 characters).</summary>
    public required string Label { get; init; }
    /// <summary>The options, 1 to 64.</summary>
    public required IReadOnlyList<ServerChoice> Options { get; init; }
    /// <summary>The option chosen at first (one of the options' values), or null for the first.</summary>
    public string? Value { get; init; }
}

/// <summary>A switch.</summary>
public sealed record ServerToggleRow : ServerRow
{
    /// <summary>The label beside it (1 to 128 characters).</summary>
    public required string Label { get; init; }
    /// <summary>Whether it starts on.</summary>
    public bool Value { get; init; }
}

/// <summary>A button. It sends the fields named in <see cref="Sends"/> (field, choice and toggle row ids).</summary>
public sealed record ServerButtonRow : ServerRow
{
    /// <summary>The button's text (1 to 64 characters).</summary>
    public required string Label { get; init; }
    /// <summary>The ids of the field, choice and toggle rows of this page whose values the button sends (at most 32).</summary>
    public IReadOnlyList<string> Sends { get; init; } = [];
    /// <summary>Drawn as a dangerous action.</summary>
    public bool Danger { get; init; }
    /// <summary>A question the player confirms before anything is sent, or null.</summary>
    public string? Confirm { get; init; }
}

/// <summary>A link: "Open in browser" (Kiln asks the player first, showing the host) and "Copy".</summary>
public sealed record ServerLinkRow : ServerRow
{
    /// <summary>The link's text (1 to 128 characters).</summary>
    public required string Label { get; init; }
    /// <summary>An absolute https URL (http only for 127.0.0.1, ::1 or localhost), at most 2048 characters, no user info.</summary>
    public required string Url { get; init; }
    /// <summary>The URL is a credential (a one-time link): sealed to the client's per-connection key on the wire, never
    /// logged, never kept after the window closes, shown as its host plus "…" until the player presses Show.</summary>
    public bool Sensitive { get; init; }
}

/// <summary>A read-only table (1 to 8 columns, up to 256 rows of text cells).</summary>
public sealed record ServerTableRow : ServerRow
{
    /// <summary>The column headings, 1 to 8 (each 1 to 64 characters).</summary>
    public required IReadOnlyList<string> Columns { get; init; }
    /// <summary>The rows, at most 256, each with one cell per column (at most 256 characters each).</summary>
    public required IReadOnlyList<IReadOnlyList<string>> Rows { get; init; }
}

/// <summary>A submit's answer: shown as the page's notice; the page is rebuilt after it unless <see cref="Page"/> is set.</summary>
/// <param name="Ok">The action worked.</param>
/// <param name="Message">What to tell the player (at most 512 characters), or null.</param>
public sealed record ServerUiReply(bool Ok, string? Message)
{
    /// <summary>The page to show now instead of a rebuilt one, or null.</summary>
    public ServerPage? Page { get; init; }

    /// <summary>It worked; <paramref name="message"/> is shown, if any.</summary>
    public static ServerUiReply Done(string? message = null) => new(true, message);

    /// <summary>It was refused, for the reason in <paramref name="message"/>.</summary>
    public static ServerUiReply Refuse(string message) => new(false, message);
}
