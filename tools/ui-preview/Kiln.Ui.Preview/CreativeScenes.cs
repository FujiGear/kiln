// SPDX-License-Identifier: MIT
// The creative menu (Kiln.Rules' CreativeMenu: F7 and the pause menu in a world) without a server: the state and the
// catalogue a server sends, fed to the menu's real handlers (OnState, OnCatalog), and its real screen open. The catalogue is
// the item list Kiln ships (managed/services/Kiln.Items/Data/items.tsv, about 4,300 items) as a 0.2.0-dev.32.8 server sends
// it: sorted by category and name, its customization entries (VC_Beard01_full, ...) named by their debug names, as that
// server's catalog row named them. Shell scenes (preview.sh --shell-scene creative-...): Jace's report (2560x1440, creative
// mode off, the Items page), creative mode on with an item picked, the largest Kiln size and text scale, a controller, the
// Powers and World pages, a search without a match and the backpack picker. Not scored: the design has no plate for it.
using System.Globalization;
using System.Runtime.CompilerServices;

namespace Kiln.UiPreview;

internal static unsafe class CreativeScenes
{
    private const int ImGuiKeyDown = 516, ImGuiKeyRight = 514;

    /// <summary>What a scene shows.</summary>
    internal sealed record Look
    {
        public bool On { get; init; }
        public bool Admin { get; init; } = true;
        public int Tab { get; init; }                 // 0 Items, 1 Powers, 2 World
        public string? Pick { get; init; }            // the debug name of the item picked in the catalogue
        public string Search { get; init; } = "";
        public int Downs { get; init; }               // Down presses after opening (the controller's focus moves)
        public int Rights { get; init; }              // Right presses after the Downs
        public bool Placing { get; init; }            // the backpack picker open for the picked item
        public bool Effects { get; init; } = true;    // the server sends the effect list (0.2.0-dev.29 and later)
        public string? Reply { get; init; }           // the server's last answer
    }

    public static void Scene(PlateRun r, Look look)
    {
        CreativeFlame.Probe = static () => false;  // Creative Mode (a Flame mod) does not run here
        CreativeMenu.OnDisconnected();
        CreativeMenu.PreviewReset();
        CreativeMenu.OnState(State(look));
        var items = Catalog();
        for (var start = 0; start < items.Count; start += 150)
            CreativeMenu.OnCatalog(new CreativeCatalogMsg(start, items.Count, items.GetRange(start, Math.Min(150, items.Count - start))));
        CreativeMenu.OnBackpack(new CreativeBackpackMsg(Backpack(items)));
        if (look.Reply is { } reply) CreativeMenu.OnReply(new CreativeReplyMsg(true, reply));
        var screen = Ui.Screen(KilnText.T("creative.title"), CreativeMenu.Draw, CreativeMenu.ScreenOptions());
        r.Owned.Add(screen);
        screen.Open();
        Plates.Mouse(-1000, -1000, 0);
        r.Settle(2);
        var pick = look.Pick is { } name ? items.FirstOrDefault(i => i.Name == name).Id : 0u;
        CreativeMenu.PreviewShow(look.Tab, look.Search, pick, look.Placing);
        r.Settle(2);
        for (var i = 0; i < look.Downs; i++) Press(r, ImGuiKeyDown);
        for (var i = 0; i < look.Rights; i++) Press(r, ImGuiKeyRight);
        if (look.Downs + look.Rights > 0) r.Settle(2);
    }

    private static void Press(PlateRun r, int key)
    {
        Plates.Key(key, 1);
        r.Frame();
        Plates.Key(key, 0);
        r.Frame();
    }

    private static CreativeStateMsg State(Look look)
    {
        var a = look.Admin ? CreativeAccess.Admin : CreativeAccess.None;
        if (look.On) a |= CreativeAccess.On | CreativeAccess.Give | CreativeAccess.FlightAllowed | CreativeAccess.FlightUnlimited;
        if (look.Admin) a |= CreativeAccess.Time | CreativeAccess.Cycle;
        IReadOnlyList<CreativeEffectState>? effects = null;
        if (look.Effects)
        {
            // the built-in preset: everything on but no clip and character flight's own picker; one power the server's
            // policy denies, one another rule grants too
            effects = CreativeEffects.All.Select(e => new CreativeEffectState(e.Name, e.Label,
                Requested: look.On && e.Name is not ("no-clip" or "base-permissions"),
                Effective: e.Name switch
                {
                    "building-costs" => "buildCost=0, buildRefund=1",
                    "mining" => "digDamage=1000",
                    "invulnerability" => "minHealth=1",
                    "stamina" or "mana" => e.Name == "stamina" ? "minStamina=1" : "minMana=0.5",
                    "character-flight" => "characterFlight=Unlimited",
                    _ => "",
                },
                Restore: "",
                Locked: e.Name == "base-permissions" ? CreativeWhy.Policy + " base-permissions" : null,
                OtherOwners: e.Name == "no-fall")).ToArray();
        }
        return new CreativeStateMsg(a, TimeCycle.Normal, 14.33, look.On ? "free building, no damage, flight" : "",
            "Creative hooks: building, crafting, vitals, flight and the map work on this build.", effects);
    }

    private static List<CreativeItem>? _catalog;

    // items.tsv as a 0.2.0-dev.32.8 server lists it (CreativeTools.Catalog: the listed entries, by category then name)
    private static List<CreativeItem> Catalog([CallerFilePath] string source = "")
    {
        if (_catalog is { } done) return done;
        var tsv = Path.Combine(Path.GetDirectoryName(source)!, "..", "..", "..", "managed", "services", "Kiln.Items", "Data", "items.tsv");
        var list = new List<CreativeItem>();
        foreach (var line in File.ReadLines(tsv))
        {
            if (line.Length == 0 || line[0] == '#') continue;
            var f = line.Split('\t');
            if (f.Length < 4 || !uint.TryParse(f[0], NumberStyles.None, CultureInfo.InvariantCulture, out var id)) continue;
            if (!Enum.TryParse<ItemCategory>(f[3], out var cat) || !CreativeCatalog.Listed(f[1], 0)) continue;
            var gear = cat is ItemCategory.Weapons or ItemCategory.Equipment or ItemCategory.Tools or ItemCategory.Instrument or ItemCategory.FishingRod;
            var stack = gear ? 1 : cat switch
            {
                ItemCategory.Materials or ItemCategory.Ammunition or ItemCategory.BuildTools => 999,
                ItemCategory.Consumables or ItemCategory.AnimalFood => 50,
                ItemCategory.Currency => 9999,
                _ => 1,
            };
            var lo = gear ? (int)(id % 30) + 1 : 0;
            list.Add(new CreativeItem(id, f[1], f[2], cat, gear ? (ItemRarity)(id % 5) : ItemRarity.Common, gear, lo, gear ? lo + (int)(id % 4) : 0, stack));
        }
        list.Sort((a, b) => a.Category != b.Category ? a.Category.CompareTo(b.Category) : string.Compare(a.Label, b.Label, StringComparison.OrdinalIgnoreCase));
        return _catalog = list;
    }

    // a backpack of 48 slots: a few stacks, the rest empty
    private static CreativeSlot[] Backpack(List<CreativeItem> items)
    {
        var slots = new CreativeSlot[48];
        for (var i = 0; i < slots.Length; i++) slots[i] = new CreativeSlot((ulong)(i + 1), 0, 0);
        var some = items.Where(i => i.Category is ItemCategory.Materials or ItemCategory.Consumables).Take(9).ToArray();
        for (var i = 0; i < some.Length; i++) slots[i * 3] = new CreativeSlot((ulong)(i * 3 + 1), some[i].Id, Math.Min(some[i].MaxStack, 12 + i * 7));
        return slots;
    }
}
