// Made by tools/docs-site/snippets.py from docs/kiln/ui.md: do not edit; edit the page or
// tools/docs-site/snippets.json and run python3 -I tools/docs-site/snippets.py
#pragma warning disable CS1591

namespace DocSnippets.docs_ui_29
{
    using static DocSnippets.docs_ui_29.Stubs;
    internal static class Stubs
    {
        public static void BurnLetter() { }
        public static void AskInKilnsOwnWindow(string? why) { }
    }
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 2418 "docs/kiln/ui.md"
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

namespace DocSnippets.docs_ui_30
{
    using static DocSnippets.docs_ui_30.Stubs;
    internal static class Stubs
    {
        public static EntityId villager => default!;
        public static void TellPlayer(string? text) { }
    }
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 2483 "docs/kiln/ui.md"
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

namespace DocSnippets.docs_ui_31
{
    using static DocSnippets.docs_ui_31.Stubs;
    internal static class Stubs
    {
        public static EntityId[] CraftingSurvivors() => System.Array.Empty<EntityId>();
        public static string SurvivorName(EntityId survivor) => "";
        public static void TellPlayer(string? text) { }
    }
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 2652 "docs/kiln/ui.md"
// One entry per survivor; picking one shows that survivor's crafting screen, in the same session.
EntityId[] survivors = CraftingSurvivors();   // the mod's own list: 1 to 16
var entries = survivors.Select(s => new EntityScreenNavEntry(SurvivorName(s))).ToArray();  // a string or a UiText.Of(...)

if (!Ui.EntityScreenNavAvailable)
{
    TellPlayer(Ui.EntityScreenNavUnavailableReason);  // a dedicated server, another game build, ...
    return;
}
var result = await Ui.OpenEntityScreenSession(survivors[0], EntityScreenKind.NpcCrafting, entries, selected: 0);
if (!result.Ok)
{
    TellPlayer(result.Reason);  // TargetGone, NoWorkshop, Busy (another session is open), ...
    return;
}
var session = result.Session!;
session.SelectionChanged += s => _ = ShowSurvivor(s, survivors[s.Selected]);
session.Ended += s => Log.Info($"{s.DisplayName}: {s.EndReason}");  // Closed: the player's back, death, a teleport, ...

async Task ShowSurvivor(EntityScreenSession s, EntityId survivor)
{
    try
    {
        var open = await s.SwitchTo(survivor, EntityScreenKind.NpcCrafting);
        if (!open.Opened)
            TellPlayer(open.Reason);  // the session stays on the screen the game shows
    }
    catch (InvalidOperationException)
    {
        // the session ended meanwhile
    }
}
#line default
        }
    }
}
