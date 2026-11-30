// SPDX-License-Identifier: MIT
// A mod's own action buttons on its page in the Kiln menu's Settings (the in-game UI redesign, 0.2.0-dev.32.2; DESIGN.md
// "Settings and actions", plate 17). Settings apply as they change, so a mod's settings page has no Apply button; a mod that
// needs an action beside its settings (relight the lanterns with the light just chosen, rebuild a cache) adds a row of its
// own buttons under them: a caption, a line saying what they do, the buttons (the first in gold when it is the main action),
// and a status line under them. Ui.AddSettingsActions registers it; the row is drawn by Kiln (PageSettings.cs) in the game's
// look and works with the mouse, the keyboard and a controller.
using System.Diagnostics.CodeAnalysis;

#pragma warning disable KILNX033 // this file defines the experimental surface

namespace Kiln;

/// <summary>
/// One button of a mod's action row in Settings (<see cref="UiSettingsActions"/>). Experimental (KILNX033).
/// </summary>
/// <example><c>new UiSettingsAction("Apply to lanterns", Relight) { Kind = UiButtonKind.Primary }</c></example>
[Experimental("KILNX033", UrlFormat = "https://github.com/frostdev-ops/kiln/blob/main/docs/kiln/modding/analyzers.md#kilnx033")]
public sealed class UiSettingsAction
{
    /// <summary>A button with <paramref name="label"/> that runs <paramref name="onClick"/>.</summary>
    /// <param name="label">The button's words ("Apply to lanterns").</param>
    /// <param name="onClick">What the button does. Runs on the render thread inside Kiln's menu, in your mod's context (an
    /// <c>await</c> in it continues on your mod's scheduler); do world changes on the tick thread.</param>
    public UiSettingsAction(string label, Action onClick)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(label);
        ArgumentNullException.ThrowIfNull(onClick);
        Label = label;
        OnClick = onClick;
    }

    /// <summary>The button's words.</summary>
    public string Label { get; }

    /// <summary>What the button does (see the constructor).</summary>
    public Action OnClick { get; }

    /// <summary>Which stone: <see cref="UiButtonKind.Primary"/> (gold) for the row's main action, the plain stone
    /// (<see cref="UiButtonKind.Secondary"/>, the default) for the others, a red one for a destructive action.</summary>
    public UiButtonKind Kind { get; init; } = UiButtonKind.Secondary;

    /// <summary>Asked each frame the row is drawn: false shows the button disabled (nothing to restore yet). Null: always
    /// enabled. Render thread; keep it cheap.</summary>
    public Func<bool>? Enabled { get; init; }
}

/// <summary>
/// A mod's row of action buttons under its settings in the Kiln menu (<see cref="Ui.AddSettingsActions"/>; plate 17 of the
/// design): <c>new UiSettingsActions { Description = "Relight the nearby lanterns.", Buttons = [apply, restore] }</c>.
/// Experimental (KILNX033).
/// </summary>
[Experimental("KILNX033", UrlFormat = "https://github.com/frostdev-ops/kiln/blob/main/docs/kiln/modding/analyzers.md#kilnx033")]
public sealed class UiSettingsActions
{
    /// <summary>The row's caption; null: "&lt;mod name&gt; actions".</summary>
    public string? Caption { get; init; }

    /// <summary>One line saying what the buttons do; null: none.</summary>
    public string? Description { get; init; }

    /// <summary>The buttons, left to right.</summary>
    public IReadOnlyList<UiSettingsAction> Buttons { get; init; } = [];

    /// <summary>Asked each frame the row is drawn: a short status line under the buttons ("Nearby lanterns · Moon white");
    /// null or empty: none. Render thread; keep it cheap.</summary>
    public Func<string?>? Status { get; init; }
}

public static unsafe partial class Ui
{
    /// <summary>
    /// Adds a row of action buttons under <paramref name="modId"/>'s settings in the Kiln menu (Settings, then the mod): for
    /// actions that belong beside the settings, since each setting applies as it changes and the page has no Apply button.
    /// The mod is listed in Settings even with no config. Several rows are drawn in the order they were added. Owned by the
    /// calling mod: Dispose removes the row, and so does the mod unloading. Experimental (KILNX033).
    /// </summary>
    /// <example><code>
    /// Ui.AddSettingsActions("lantern-keeper", new UiSettingsActions
    /// {
    ///     Description = "Relight the nearby lanterns with your chosen light.",
    ///     Buttons = [new("Apply to lanterns", Relight) { Kind = UiButtonKind.Primary }, new("Restore lanterns", Restore)],
    ///     Status = () => $"Nearby lanterns · {Light}",
    /// });
    /// </code></example>
    [ClientOnly]
    [Experimental("KILNX033", UrlFormat = "https://github.com/frostdev-ops/kiln/blob/main/docs/kiln/modding/analyzers.md#kilnx033")]
    public static IDisposable AddSettingsActions(string modId, UiSettingsActions actions)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(modId);
        ArgumentNullException.ThrowIfNull(actions);
        return SettingsActions.Add(modId, actions, UiModCalls.Caller);
    }
}

/// <summary>The action rows mods added (Ui.AddSettingsActions), for the Settings page. Any thread.</summary>
internal static class SettingsActions
{
    internal sealed record Row(string ModId, UiSettingsActions Actions, ModContext? Owner, Handle H);

    internal sealed class Handle(Action dispose) : IDisposable
    {
        private int _done;

        public void Dispose()
        {
            if (Interlocked.Exchange(ref _done, 1) == 0) dispose();
        }
    }

    private static readonly object Lock = new();
    private static Row[] _rows = [];

    internal static IDisposable Add(string modId, UiSettingsActions actions, ModContext? owner)
    {
        Handle? h = null;
        h = new Handle(() =>
        {
            lock (Lock) _rows = _rows.Where(r => !ReferenceEquals(r.H, h)).ToArray();
        });
        lock (Lock)
        {
            UiModCalls.RequireAlive(owner);
            _rows = [.. _rows, new Row(modId, actions, owner, h)];
        }
        if (owner is not null)
            owner.Retiring += () =>
            {
                lock (Lock) _rows = _rows.Where(r => !ReferenceEquals(r.Owner, owner)).ToArray();
            };
        return h;
    }

    /// <summary>Every row, in the order added.</summary>
    internal static IReadOnlyList<Row> All
    {
        get
        {
            lock (Lock) return _rows;
        }
    }

    /// <summary>A mod's rows, in the order added.</summary>
    internal static IReadOnlyList<Row> Of(string modId)
    {
        lock (Lock) return _rows.Where(r => r.ModId == modId).ToArray();
    }

    /// <summary>Runs a button's action as its mod; false when it threw (logged to the mod's log).</summary>
    internal static bool Run(Row row, UiSettingsAction action) =>
        UiModCalls.Invoke(row.Owner, static (Action a) => a(), action.OnClick, $"settings action '{action.Label}' of {row.ModId}");

    /// <summary>A button is enabled now (its Enabled callback, as its mod; a callback that throws disables it).</summary>
    internal static bool Enabled(Row row, UiSettingsAction action)
    {
        if (action.Enabled is not { } f) return true;
        var on = false;
        return UiModCalls.Invoke(row.Owner, (Func<bool> g) => on = g(), f, $"settings action '{action.Label}' Enabled") && on;
    }

    /// <summary>The row's status line now (its Status callback, as its mod), or null.</summary>
    internal static string? Status(Row row)
    {
        if (row.Actions.Status is not { } f) return null;
        string? text = null;
        return UiModCalls.Invoke(row.Owner, (Func<string?> g) => text = g(), f, $"settings actions of {row.ModId}: Status") ? text : null;
    }

    internal static void ResetForTests()
    {
        lock (Lock) _rows = [];
    }
}
