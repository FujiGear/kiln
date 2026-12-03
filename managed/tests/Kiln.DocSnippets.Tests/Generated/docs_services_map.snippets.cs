// Made by tools/docs-site/snippets.py from docs/kiln/services/map.md: do not edit; edit the page or
// tools/docs-site/snippets.json and run python3 -I tools/docs-site/snippets.py
#pragma warning disable CS1591

namespace DocSnippets.docs_services_map_1
{
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 56 "docs/kiln/services/map.md"
Map.Clicked += click =>
{
    if (click.Button == MapButton.Left && click.Mods.HasFlag(KeyMods.Alt) && click.View.GameMarker is { } pin)
        Log.Info($"{pin.DisplayName} at {pin.Position} (height {pin.Height?.ToString() ?? "unknown"})");
};
#line default
        }
    }
}

namespace DocSnippets.docs_services_map_2
{
    using static DocSnippets.docs_services_map_2.Stubs;
    internal static class Stubs
    {
        public static void Inspect(MapClick click) { }
    }
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 82 "docs/kiln/services/map.md"
MapMenuRegistration[] entries =
[
    MapMenu.Add(new MapMenuEntry("Teleport here") { Scope = MapScope.Ground, Action = "teleport-here" }),
    MapMenu.Add(new MapMenuEntry("Remove base") { Scope = MapScope.OwnMarkers("base:"), Action = "remove-base" }),
    MapMenu.AddProvider(MapScope.AnyMarker, click => [new MapMenuEntry($"Inspect {click.Marker!.Id}", c => Inspect(c))]),
];
foreach (var r in entries) if (!r.Ok) Log.Warn($"map menu: {r.Reason}");   // no game client here, or kiln.map is off
#line default
        }
    }
}

namespace DocSnippets.docs_services_map_3
{
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 116 "docs/kiln/services/map.md"
// the game's waypoint menu on Shift+right-click; a plain right-click opens Kiln's menu (this mod's entries)
var binding = MapGameMenu.Rebind(MapTrigger.RightClickWith(KeyMods.Shift));
if (!binding.Ok) Log.Warn($"the game's map menu stays on right-click: {binding.Reason}");
// or per press: keep the game's menu off this mod's markers only
MapGameMenu.Opening += e => { if (e.Click.Marker?.IsOwnedBy("my-mod") == true) e.Cancel(); };
#line default
        }
    }
}

namespace DocSnippets.docs_services_map_4
{
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 151 "docs/kiln/services/map.md"
// both halves in one mod (side "both")
MapActions.Handle("remove-base", MapPermission.AnyOf(MapPermission.Admin, MapPermission.Node("mymod.remove")), r =>
{
    if (r.Marker is not { } m || !m.IsOwnedBy(Context.Info.Id)) return MapActionResult.Refuse("not one of my markers");
    // ... look the base up again on the server, remove its altars ...
    return MapActionResult.Done("removed");
});
#line default
        }
    }
}

namespace DocSnippets.docs_services_map_5
{
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 229 "docs/kiln/services/map.md"
var teleport = MapMenu.AddProvider(MapScope.Ground, click =>
[
    new MapMenuEntry("Teleport here")
    {
        Action = "teleport-here",
        // on the game's main thread; the click's screen: nothing happens once the player closed or reopened that map
        OnResult = r =>
        {
            if (r.Ok) _ = Map.Close(click.View.Screen);   // a Task<MapControlResult>: Ok, or the refusal and its reason
            else Hud.Toast($"Teleport here: {r.Reason}", ToastKind.Warning);   // with OnResult, refusals are yours to show
        },
    },
]);
if (!teleport.Ok) Log.Warn($"map menu: {teleport.Reason}");   // no game client here, or kiln.map is off
#line default
        }
    }
}

namespace DocSnippets.docs_services_map_6
{
    using static DocSnippets.docs_services_map_6.Stubs;
    internal static class Stubs
    {
        public static WorldPosition home => default!;
    }
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 275 "docs/kiln/services/map.md"
var opened = await Map.Open();
if (opened.Ok)
{
    var centred = await Map.CenterOn(home, zoomStep: 1);   // on the game's main thread, as every map control
    if (!centred.Ok) Log.Info($"centre: {centred.Reason}");
}
#line default
        }
    }
}
