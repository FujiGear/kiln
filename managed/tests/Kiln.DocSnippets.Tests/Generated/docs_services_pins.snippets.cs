// Made by tools/docs-site/snippets.py from docs/kiln/services/pins.md: do not edit; edit the page or
// tools/docs-site/snippets.json and run python3 -I tools/docs-site/snippets.py
#pragma warning disable CS1591

namespace DocSnippets.docs_services_pins_1
{
    using static DocSnippets.docs_services_pins_1.Stubs;
    internal static class Stubs
    {
        public static uint chestIcon => default!;
    }
    public sealed partial class Snippet : Mod
    {
        public async Task Run()
        {
#line 28 "docs/kiln/services/pins.md"
var status = Markers.Pins.Status;
if (!status.Capabilities.HasFlag(PinCapabilities.Create)) { Log.Info($"map pins: {status.Detail}"); return; }
foreach (var pin in Markers.Pins.Snapshot()) Log.Info($"{pin.DisplayName} at {pin.Position} ({pin.Id})");
var watch = Markers.Pins.Subscribe(e => Log.Info($"pin {e.Kind}: {(e.After ?? e.Before)?.DisplayName}"));  // Dispose stops it

var made = await Markers.Pins.CreateAsync(new PinSpec(new WorldPosition(3670.5, 820, 1500.25), chestIcon, PinColour.Yellow, "Boss gate"));
if (!made.Ok) { Log.Warn($"no pin: {made.Reason}"); return; }  // Invalid, QueueFull, Full, NotReady, ...
var removed = await Markers.Pins.RemoveAsync(made.Pin!.Id);
if (!removed.Ok) Log.Warn($"the pin stays: {removed.Reason}");
#line default
        }
    }
}
