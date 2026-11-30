// Made by tools/docs-site/snippets.py from docs/kiln/ui.md: do not edit; edit the page or
// tools/docs-site/snippets.json and run python3 -I tools/docs-site/snippets.py
#pragma warning disable CS1591

namespace DocSnippets.docs_ui_28
{
    using static DocSnippets.docs_ui_28.Stubs;
    internal static class Stubs
    {
        public static void BurnLetter() { }
        public static void AskInKilnsOwnWindow(string? why) { }
    }
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 2184 "docs/kiln/ui.md"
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

namespace DocSnippets.docs_ui_29
{
    using static DocSnippets.docs_ui_29.Stubs;
    internal static class Stubs
    {
        public static EntityId villager => default!;
        public static void TellPlayer(string? text) { }
    }
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 2243 "docs/kiln/ui.md"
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
