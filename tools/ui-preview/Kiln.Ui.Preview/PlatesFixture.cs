// SPDX-License-Identifier: MIT
// The design's review profile (the mock's ui.js and catalog.js: 46 mods over Kiln, ShroudForge, EML, XHL and other
// frameworks, in load order) as the files the real ModCatalog reads, so the plate scenes show the plates' mods. Each mod
// folder gets the mock's icon as mod-icon.png when the mock is there (its icons are private game art: copied into the
// scene's work folder under KILN_OUT, never into the tree); otherwise the mod has no icon and gets the default emblem.
using System.Text.Json;

namespace Kiln.UiPreview;

internal static class PlatesFixture
{
    public sealed record Mod(string Name, string Engine, string Author, string Version, string Status, string Side, string Desc, string? Icon);

    private static readonly string[] Engines = ["Kiln", "ShroudForge", "EML", "XHL", "Other"];
    private static readonly string[] Makers = ["Alder & Ash", "Kestrel", "Greyhaven", "Linden", "Farwatch"];

    /// <summary>The six mods the plates name, then the forty of catalog.js, in load order.</summary>
    public static readonly Mod[] Mods = Build();

    private static Mod[] Build()
    {
        var mods = new List<Mod>
        {
            new("Flame Altars", "Kiln", "Iona Vale", "1.4.2", "On", "Client & server",
                "Keep a ledger of your Flame Altars. See the reach of each base, track offerings, and pin an altar to your compass.", "flame-altars"),
            new("Dressed to Kill", "Kiln", "Ash & Iron", "2.1.0", "On", "Client",
                "Pair armour and weapons in named loadouts, then change your appearance from the wardrobe.", "dressed-to-kill"),
            new("Hearth & Home", "Kiln", "Mossworks", "1.8.3", "On", "Client & server",
                "Expand your home with settlement presets and configurable building limits.", "hearth-home"),
            new("Cartographer’s Journal", "Kiln", "Northwind", "1.2.0", "On", "Client",
                "Collect landmarks and field notes in a journal shared across your expeditions.", "cartographers-journal"),
            new("Workshop Orders", "Kiln", "Rowan", "0.9.5", "Error", "Server",
                "Queue orders at crafting stations and inspect the materials still needed.", "workshop-orders"),
            new("Wayfarer’s Satchel", "ShroudForge", "Fern & Flint", "1.0.6", "Off", "Client",
                "Group supplies for the road into compact, named inventory sets.", "wayfarers-satchel"),
        };
        (string Name, string Engine, string Desc, string? Icon)[] more =
        [
            ("Trail Rations", "Kiln", "Store your favourite camp meals in a travel menu.", null),
            ("Weather Glass", "EML", "Read the approaching weather from your compass.", null),
            ("Shroud Clock", "ShroudForge", "Display the time remaining on expeditions into the Shroud.", null),
            ("Garden Rows", "XHL", "Align seedlings with the beds around your home.", null),
            ("Cinder Salvage", "Other", "Mark unused equipment for salvage at the workbench.", null),
            ("Dye Ledger", "Kiln", "Keep a journal of dyes found across Embervale.", "dye-ledger"),
            ("Quiet Embers", "ShroudForge", "Soften the crackle of fires inside your home.", null),
            ("Lorekeepers", "Kiln", "Collect discovered verses and stories in a single journal.", "lorekeepers"),
            ("Lantern Keeper", "EML", "Set the light and reach of lanterns along the roads of Embervale. Choose when your waylights kindle at dusk.", null),
            ("Orchard Calendar", "XHL", "Record harvest days and follow the seasons of your orchard.", null),
            ("Craftsman Roster", "Kiln", "Find a craftsman and their current home at a glance.", "craftsman-roster"),
            ("Ridge Paths", "Other", "Record the mountain passes you have crossed.", null),
            ("Wellwater", "Kiln", "Show which wells are ready for another draw.", null),
            ("Ashen Routes", "EML", "Remember a safe return path through the Shroud.", null),
            ("Talent Folio", "Kiln", "Keep notes on the skills you want to learn next.", "talent-folio"),
            ("Mason’s Measure", "ShroudForge", "Measure spans and wall heights as you build.", null),
            ("Canopy Trails", "XHL", "Mark paths that follow the high branches of Revelwood.", null),
            ("Spring Almanac", "Other", "Keep a record of discovered springs and wells.", null),
            ("Wick & Wax", "Kiln", "Choose the warmth of crafted candles.", null),
            ("Copper Veins", "EML", "Pin a discovered ore vein to your mining ledger.", null),
            ("Cloth Merchant", "ShroudForge", "Group cloth and hides by material.", null),
            ("Root Cellar", "XHL", "Organise harvested crops in cellar storage.", null),
            ("Shoreline Notes", "Other", "Annotate the banks of rivers and lakes.", null),
            ("Settlers’ Almanac", "Kiln", "Find villagers and their preferred trades.", "settlers-almanac"),
            ("Fog Bell", "EML", "Ring a bell when your Shroud timer runs low.", null),
            ("Stonewright", "ShroudForge", "Save favourite masonry pieces to a quick list.", null),
            ("Wildflower Press", "XHL", "Catalogue wildflowers from your travels.", null),
            ("Campfire Tales", "Other", "Keep short notes at each of your campsites.", null),
            ("First Flame", "Kiln", "Keep a record of offerings made at each altar.", "first-flame"),
            ("Rain Gauge", "EML", "Measure rainfall around your active base.", null),
            ("Forge Ledger", "ShroudForge", "Keep track of metal orders at the forge.", null),
            ("Leaf Litter", "XHL", "Choose the density of fallen leaves around paths.", null),
            ("Waystone Index", "Other", "Index waystones by region and elevation.", null),
            ("Scribe’s Desk", "Kiln", "Organise expedition notes at your writing desk.", null),
            ("Chimekeeper", "EML", "Set a chime for dawn and dusk.", null),
            ("Tanner’s Rack", "ShroudForge", "Track the hides curing at your workshop.", null),
            ("Bee Garden", "XHL", "Record which flowers grow beside your hives.", null),
            ("North Star", "Other", "Place a north bearing on the compass.", null),
            ("Echo Stones", "Kiln", "Mark the resting places you discover in the highlands.", null),
            ("Ember Watch", "EML", "Keep a watch on the lights of your settlement.", null),
        ];
        string[] versions = ["1.2.0", "1.1.3", "2.0.1", "1.0.4", "0.9.7"];
        for (var i = 0; i < more.Length; i++)
        {
            var (name, engine, desc, icon) = more[i];
            mods.Add(new(name, engine, Makers[Array.IndexOf(Engines, engine)], versions[i % 5], i is 6 or 11 or 20 or 32 ? "Off" : "On", "Client", desc, icon));
        }
        return [.. mods];
    }

    public static string Id(string name) =>
        new string(name.ToLowerInvariant().Replace("’", "").Replace("&", "and").Select(c => char.IsLetterOrDigit(c) ? c : '-').ToArray())
            .Replace("--", "-").Trim('-');

    /// <summary>The catalog id the Mods page selects a fixture mod by ("kiln/flame-altars").</summary>
    public static string CatalogId(string name)
    {
        var m = Mods.First(x => x.Name == name);
        return $"{Kind(m.Engine)}/{Id(m.Name)}";
    }

    private static string Kind(string engine) => engine switch
    {
        "Kiln" => "kiln", "ShroudForge" => "shroudforge", "EML" => "eml", "XHL" => "xhl", _ => "dllmod",
    };

    /// <summary>Writes the profile, boot and engine state files under root/kiln and the mod folders under root/library;
    /// returns Kiln's own mods for <see cref="CatalogSources.KilnMods"/>.</summary>
    public static IReadOnlyList<KilnModInput> Write(string root, string mockDir)
    {
        var kiln = Directory.CreateDirectory(Path.Combine(root, "kiln")).FullName;
        var kilnMods = new List<KilnModInput>();
        var profile = new Dictionary<string, List<object>>();
        var index = 0;
        foreach (var m in Mods)
        {
            var id = Id(m.Name);
            var kind = Kind(m.Engine);
            var folder = Directory.CreateDirectory(Path.Combine(root, "library", kind, id, m.Version)).FullName;
            if (m.Icon is not null && mockDir.Length > 0 && File.Exists(Path.Combine(mockDir, "icons", m.Icon + ".png")))
                File.Copy(Path.Combine(mockDir, "icons", m.Icon + ".png"), Path.Combine(folder, "mod-icon.png"), true);
            var side = m.Side switch { "Server" => ModSide.Server, "Client" => ModSide.Client, _ => ModSide.Both };
            if (kind == "kiln")
            {
                var failed = m.Status == "Error";
                kilnMods.Add(new KilnModInput(id, m.Name, m.Version, folder, side, failed ? ModState.Failed : ModState.Loaded,
                    failed ? "Needs Workshop Library 1.0 or newer, which is not installed." : null, [], failed ? -1 : index++));
                File.WriteAllText(Path.Combine(folder, "kiln.mod.json"), JsonSerializer.Serialize(new
                {
                    id, name = m.Name, version = m.Version, authors = new[] { m.Author }, description = m.Desc,
                }));
            }
            (profile.TryGetValue(kind, out var list) ? list : profile[kind] = []).Add(new { id, version = m.Version, path = folder, enabled = m.Status != "Off" });
        }
        var profileFile = Path.Combine(kiln, "profile.json");
        File.WriteAllText(profileFile, JsonSerializer.Serialize(new { format = 1, id = "springlands", name = "Springlands", generation = 3, mods = profile }));
        Directory.CreateDirectory(Path.Combine(kiln, "state"));
        File.WriteAllText(Path.Combine(kiln, "state", "boot.json"), JsonSerializer.Serialize(new
        {
            format = 1, pid = Environment.ProcessId, side = "client", kiln = "0.2.0-dev",
            profile = new { mode = "active", id = "springlands", name = "Springlands", file = profileFile, missing = Array.Empty<object>() },
            chain = Array.Empty<object>(), plugins = Array.Empty<object>(),
        }));
        File.WriteAllText(Path.Combine(kiln, "state", "native.json"), JsonSerializer.Serialize(new { format = 1, pid = Environment.ProcessId, phase = "boot", mods = Array.Empty<object>() }));
        return kilnMods;
    }
}
