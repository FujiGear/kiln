// SPDX-License-Identifier: MIT
using Kiln;

namespace ShownSelfTest;

/// <summary>
/// Lab test (no player) for item-clone-name (0.2.0-dev.32.9; Discord #bug-reports, belka_strelka's "Prop Hammer"): a kiln.content
/// copy of the Construction Hammer was named "Construction Hammer" by the game's screens, which swap every item with the
/// IsBlueprint flag to the hammer's id. kiln.content's client hooks show a new item the game would show as its root base as itself;
/// a dedicated server runs no screens, so this reads what those hooks and the screens read: the copy's ItemInfo (its flags, the
/// bit the swap tests, and its own name, caption and action text ids), the root base kiln.content recorded for it (through
/// Items.ShownAs, which reads kiln.content's "rootBase"), and a container slot holding it (InventorySlot.ShownItem / DisplayName).
/// A copy of a shape and a copy of the improved hammer keep the game's swap. Also: the copy's equipment.buildingCameraMode is
/// written (Free), which the game builds do not read (docs/re/building.md "In an inventory").
/// Every check logs one PASS or FAIL line (the container slot a SKIP line when the world has no container loaded, as a
/// player-free lab of the standard save has); the last line is "shown-self-test: done N PASS, M FAIL".
/// </summary>
public sealed class ShownSelfTestMod : Mod
{
    private static readonly Guid CopyGuid = Guid.Parse("5b0e3c7a-8f21-4d6e-9a43-2c71f08d5e19");      // belka_strelka's GUID
    private static readonly Guid CopyOfCopyGuid = Guid.Parse("8c1f5a0e-2b7d-4f3a-9c61-0d4e2f7a9b10");
    private static readonly Guid ShapeCopyGuid = Guid.Parse("e3a9c4d1-6f20-4b85-a7e2-91c0d5b4f322");
    private static readonly Guid ImprovedCopyGuid = Guid.Parse("47b2e8f6-0c19-4d73-8e5a-b6d1f0a2c433");
    private const string Hammer = "Tool_Quickbuilder_Hammer", Improved = "Tool_Quickbuilder_Hammer_Improved", Shape = "Blueprint_Terrain_05m";
    private const string Copy = "ShownSelf_PropHammer", CopyOfCopy = "ShownSelf_PropHammer_Copy", ShapeCopy = "ShownSelf_Shape",
        ImprovedCopy = "ShownSelf_ImprovedHammer";

    private int _pass, _fail;
    private bool _ran, _stop;

    public override void OnLoad()
    {
        Log.Info($"shown-self-test: OnLoad (content {(Content.Available ? "available" : "MISSING")}, new content {NewContent.Available})");
        if (!Content.Available || !Check(NewContent.Available, "kiln.content with new content on this build")) return;
        Content.Items.Register(new ItemDefinition
        {
            Guid = CopyGuid, Name = Copy, BaseOn = Hammer, DisplayName = "Prop Hammer",
            Texts = new Dictionary<string, ItemTexts> { ["en"] = new() { Name = "Prop Hammer", Caption = "Prop Hammer", TertiaryAction = "Choose Prop" } },
            Fields = new Dictionary<string, object> { ["equipment.buildingCameraMode"] = "Free" },
        });
        Content.Items.Register(new ItemDefinition { Guid = CopyOfCopyGuid, Name = CopyOfCopy, BaseOn = Copy, DisplayName = "Prop Hammer Two" });
        Content.Items.Register(new ItemDefinition { Guid = ShapeCopyGuid, Name = ShapeCopy, BaseOn = Shape, DisplayName = "Lab Shape" });
        Content.Items.Register(new ItemDefinition { Guid = ImprovedCopyGuid, Name = ImprovedCopy, BaseOn = Improved, DisplayName = "Lab Improved Hammer" });
        Content.OnReady(ev =>
        {
            if (_ran) return;
            _ran = true;
            _ = RunAsync();
        });
    }

    public override void OnUnload() => _stop = true;

    private bool Check(bool ok, string what)
    {
        if (ok) _pass++;
        else _fail++;
        Log.Info($"{(ok ? "PASS" : "FAIL")} {what}");
        return ok;
    }

    private async Task Steps(int n)
    {
        for (var i = 0; i < n && !_stop; i++) await Context.Scheduler.NextTick();
    }

    private async Task RunAsync()
    {
        try
        {
            await Run();
        }
        catch (Exception ex)
        {
            Check(false, $"test aborted: {ex}");
        }
        Log.Info($"shown-self-test: done {_pass} PASS, {_fail} FAIL");
    }

    private static ItemId Id(ContentEntry e) => new(e.Id);

    private async Task Run()
    {
        for (var i = 0; i < 25 * 120 && !_stop && Items.Status() is not { Transactions: true, Catalog: true }; i++) await Steps(1);
        var hammer = Content.Items.Get(Hammer)!;
        var improved = Content.Items.Get(Improved)!;
        var shape = Content.Items.Get(Shape)!;
        var copy = Content.Items.Get(Copy);
        var copy2 = Content.Items.Get(CopyOfCopy);
        var shapeCopy = Content.Items.Get(ShapeCopy);
        var improvedCopy = Content.Items.Get(ImprovedCopy);
        if (!Check(copy != null && copy2 != null && shapeCopy != null && improvedCopy != null,
                $"the four copies are in Content.Items: {copy?.Id:x8} {copy2?.Id:x8} {shapeCopy?.Id:x8} {improvedCopy?.Id:x8}"))
            return;

        // what the game's swap reads: the flags (the copy keeps the hammer's IsBlueprint) ...
        var flags = copy!.Get("flags");
        Check(flags.Integer == hammer.Get("flags").Integer && (Items.Get(Id(copy))?.Flags & 0x8) != 0,
            $"{Copy}.flags {flags} = {Hammer}.flags {hammer.Get("flags")} (IsBlueprint: the game's screens swap it to the hammer's id)");
        // ... and what the screens name when they do not swap: the copy's own text ids
        foreach (var path in new[] { "name", "caption", "description", "uiActionHints.tertiaryAction" })
            Check(copy.Get(path).Guid != hammer.Get(path).Guid && copy.Get(path).Guid != Guid.Empty || path == "description" && copy.Get(path).Guid == hammer.Get(path).Guid,
                $"{Copy}.{path} {copy.Get(path).Guid} (hammer {hammer.Get(path).Guid}): {(path == "description" ? "the hammer's when the definition gives none" : "its own")}");
        Check(copy.Get("equipment.buildingCameraMode").Name == "Free" && hammer.Get("equipment.buildingCameraMode").Name == "Orbit",
            $"{Copy}.equipment.buildingCameraMode {copy.Get("equipment.buildingCameraMode")} (hammer {hammer.Get("equipment.buildingCameraMode")}): written; the game builds do not read it");

        // the root base kiln.content recorded and the rule its hooks apply (Items.ShownAs reads the record)
        for (var i = 0; i < 25 * 30 && !_stop && Items.ShownAs(Id(copy)) != Id(copy); i++) await Steps(1);  // kiln.content's listing is read in the background
        Check(Items.ShownAs(Id(copy)) == Id(copy), $"Items.ShownAs({Copy}) = {Items.ShownAs(Id(copy))}: itself (its root base is the hammer, which the game would show it as)");
        Check(Items.ShownAs(Id(copy2!)) == Id(copy2!), $"Items.ShownAs({CopyOfCopy}) = {Items.ShownAs(Id(copy2!))}: itself (a copy of the copy: the same root)");
        Check(Items.ShownAs(Id(shapeCopy!)) == Id(hammer), $"Items.ShownAs({ShapeCopy}) = {Items.ShownAs(Id(shapeCopy!))}: the hammer (a copy of a shape keeps the game's swap)");
        Check(Items.ShownAs(Id(improvedCopy!)) == Id(hammer), $"Items.ShownAs({ImprovedCopy}) = {Items.ShownAs(Id(improvedCopy!))}: the hammer, as the game shows {Improved}");
        Check(Items.ShownAs(Id(shape)) == Id(hammer) && Items.ShownAs(Id(improved)) == Id(hammer) && Items.ShownAs(Id(hammer)) == Id(hammer),
            "the game's own items keep the game's swap");
        Check(Items.DisplayName(Items.ShownAs(Id(copy))) == "Prop Hammer", $"the name shown for {Copy}: {Items.DisplayName(Items.ShownAs(Id(copy)))}");

        // a container slot holding the copy, as a mod's inventory window reads it
        EntityId chest = EntityId.None;
        var seen = 0;
        for (var tries = 0; tries < 60 && chest.IsNone && !_stop; tries++)
        {
            foreach (var e in Items.FindInventories(InventoryKinds.Containers))
            {
                seen++;
                if (Items.Read(e) is { Initialized: true } c && c.FreeSlots() >= 2 && (!EntityData.Available || EntityData.IsPersistent(e)))
                {
                    chest = e;
                    break;
                }
            }
            if (chest.IsNone) await Steps(25);
        }
        if (chest.IsNone)
        {
            // the lab save has no container loaded while no player is in the world (seen on servers 26430253 and 27054986):
            // the slot's names are host-tested (Kiln.Items.Tests ShownAsTests)
            Log.Info($"SKIP a container slot holding {Copy}: no container is loaded in this world ({seen} looked at)");
            return;
        }
        var g1 = await Items.Give(chest, Id(copy), 1);
        var g2 = await Items.Give(chest, Id(shapeCopy!), 1);
        Check(g1.Status == ItemsStatus.Done && g2.Status == ItemsStatus.Done, $"give {Copy} and {ShapeCopy} into {chest}: {g1}; {g2}");
        await Steps(5);
        var inv = Items.Read(chest)!;
        var s1 = inv.Slots.FirstOrDefault(s => s.Item == Id(copy));
        var s2 = inv.Slots.FirstOrDefault(s => s.Item == Id(shapeCopy!));
        Check(s1 is not null && s1.ShownItem == Id(copy) && s1.DisplayName == "Prop Hammer",
            $"the slot holding {Copy}: shown item {s1?.ShownItem}, name \"{s1?.DisplayName}\"");
        Check(s2 is not null && s2.ShownItem == Id(hammer) && s2.DisplayName == Items.DisplayName(Id(hammer)),
            $"the slot holding {ShapeCopy}: shown item {s2?.ShownItem}, name \"{s2?.DisplayName}\" (the hammer's)");
        var t1 = await Items.Take(chest, Id(copy), 1);
        var t2 = await Items.Take(chest, Id(shapeCopy!), 1);
        Check(t1.Status == ItemsStatus.Done && t2.Status == ItemsStatus.Done, $"taken out again: {t1}; {t2}");
    }
}
