// Made by tools/docs-site/snippets.py from docs/kiln/ui.md: do not edit; edit the page or
// tools/docs-site/snippets.json and run python3 -I tools/docs-site/snippets.py
#pragma warning disable CS1591

namespace DocSnippets.docs_ui_26
{
    using static DocSnippets.docs_ui_26.Stubs;
    internal static class Stubs
    {
        public static void OnWandKey(KeyPress p) { }
        public static void Resize(int by) { }
        public static void PutAway(ToolInputEnd why) { }
        public static void Warn(string? why) { }
    }
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 1576 "docs/kiln/ui.md"
if (!ToolInput.Available) return;
var session = ToolInput.Begin(new ToolInputOptions
{
    Keys = [0x52, 0x09, 0x0D, 0x2E, 0x51],               // R, Tab, Enter, Delete, Q: with any modifiers
    Chords = [new KeyChord(0x5A, KeyMods.Ctrl)],          // Ctrl+Z only (Z alone stays the game's)
    Wheel = true,                                         // the wheel's notches: OnWheel
    Hotbar = ToolInput.HotbarAvailable,                   // the hotbar keeps its slot, whatever the binding
    Pointer = true,                                       // left and right buttons over the game's view: OnKey
    HoldActions = [GameAction.PrimaryAttack, GameAction.SecondaryAttack],  // no swing, no bow draw
    OnKey = p => OnWandKey(p),                            // press, repeats, release (p.Owned), p.Position for buttons
    OnWheel = w => Resize(w.Delta * (w.Mods.HasFlag(KeyMods.Shift) ? 10 : 1)),
    OnEnd = why => PutAway(why),                          // Closed, GameMenu, Death, World (not at an unload)
});
if (!session.Ok) Warn(session.Reason);
// ... session.Dispose() when the tool is put away
#line default
        }
    }
}

namespace DocSnippets.docs_ui_30
{
    using static DocSnippets.docs_ui_30.Stubs;
    internal static class Stubs
    {
        public static void BurnLetter() { }
        public static void AskInKilnsOwnWindow(string? why) { }
    }
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 2472 "docs/kiln/ui.md"
using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(30));
try
{
    if (await Ui.Confirm("Burn the letter?", "It is gone for good.", "Burn", "Keep", timeout.Token))
        Client.Post(BurnLetter);
}
catch (OperationCanceledException)
{
    // no answer in 30 seconds: the question is off the screen
}
catch (KilnUnavailableException e)
{
    AskInKilnsOwnWindow(e.Reason);  // another game build, a dedicated server, ...
}
#line default
        }
    }
}

namespace DocSnippets.docs_ui_31
{
    using static DocSnippets.docs_ui_31.Stubs;
    internal static class Stubs
    {
        public static EntityId villager => default!;
        public static void TellPlayer(string? text) { }
    }
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 2537 "docs/kiln/ui.md"
try
{
    var result = await Ui.OpenEntityScreen(villager, EntityScreenKind.NpcCrafting);
    if (!result.Opened)
        TellPlayer(result.Reason);  // TargetGone: not in this client's world; NoWorkshop: not a crafter; ...
}
catch (KilnUnavailableException e)
{
    TellPlayer(e.Reason);  // a dedicated server, another game build, ...
}
#line default
        }
    }
}
