// SPDX-License-Identifier: MIT
// Lab test of template components through the registry views (dev.32 J1d, docs/kiln/modding/registries/views.md "Kinds of
// value"): on a dedicated lab server,
//   - the template view's components are a variant field with Kiln kind names, each kind with its own fields;
//   - two component types of one template (the Fireball projectile's lifeTime and staticGravityModifier) read through the view
//     and equal the impacts registry's values; a creature's level (Enemy_Vukah_Melee) equals the creatures registry's; the
//     sphere radius through a kind inside a kind equals impacts.radius; a kind whole, the list, a Snapshot, the Template link;
//   - an edit through the view (Registries.Change, stage.View("template")) is the registry edit of the covering field: the
//     lifetime (impacts.lifetime) and the level (creatures.level) read back through the view, the registries and Template, and
//     go back when the changes are reverted; read-only paths are refused with the reason;
//   - inside GameStart an edit through a view is refused with the reason (views open after the stage).
// Lines "template-kinds-test: PASS/FAIL ..." and "template-kinds-test: SUMMARY <n> PASS, <m> FAIL" in kiln.log.
using System.Diagnostics;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using Kiln;
using Kiln.Registry;

namespace TemplateKindsTest;

[RegistryEntryPoints(RegistryEntryPoint.GameStart)]
public sealed class TemplateKindsTestMod : Mod
{
    private const string Fireball = "game:projectile_player_staff_fireball_1", Vukah = "game:enemy_vukah_melee";
    private const string Life = "components[lifeTime].lifeTime", Gravity = "components[staticGravityModifier].modifier",
        Level = "components[level].dataStorage[0]",
        Radius = "components[colliderResourceComponent].colliders[0].dataArray[sphereColliderData].shape";  // SphereColliderShape {radius}: one number
    private static readonly Regex KindName = new("^[a-z][A-Za-z0-9]*(_[0-9a-f]{8}(_[0-9]+)?)?$");
    private static readonly Regex GameWords = new(@"keen::|\$type");
    private int _pass, _fail, _tick, _phase;
    private RegistryChange? _lifeChange, _levelChange;
    private double _life0, _level0;

    private void Check(bool ok, string text)
    {
        if (ok) ++_pass; else ++_fail;
        Log.Info($"template-kinds-test: {(ok ? "PASS" : "FAIL")} {text}");
    }

    public override void OnRegistry(RegistryContext context)
    {
        // inside GameStart the views are not open yet: an edit through one is refused with the reason, and nothing is recorded.
        // Kiln.Host runs GameStart on an instance of its own (a registry author), so the line is logged here, not counted below.
        Registries.For(context).Alter(stage =>
        {
            string result;
            try
            {
                stage.View("template")[Fireball].Set(Life, TimeSpan.FromSeconds(9));
                result = "accepted";
            }
            catch (InvalidOperationException e) { result = e.Message; }
            var ok = result.Contains("does not work inside GameStart") && result.Contains("views open after the registry stage");
            Log.Info($"template-kinds-test: GAMESTART {(ok ? "PASS" : "FAIL")} an edit through a view inside GameStart is refused: {result}");
        });
    }

    public override void OnLoad()
    {
        Content.OnReady(_ => _phase = Math.Max(_phase, 1));
        Context.Tick.Pre += (in TickInfo _) =>
        {
            if (_phase == 0 || _phase >= 9) return;
            _tick++;
            try { Step(); }
            catch (Exception e) { Check(false, $"the test threw: {e}"); Done(); }
        };
    }

    private void Done()
    {
        _phase = 9;
        Log.Info($"template-kinds-test: SUMMARY {_pass} PASS, {_fail} FAIL");
    }

    private void Step()
    {
        if (_phase == 1 && _tick >= 60) { Reads(); _phase = 2; _tick = 0; return; }
        if (_phase == 2 && _tick >= 30) { ReadBack(); _phase = 3; _tick = 0; return; }
        if (_phase == 3 && _tick >= 30) { Reverted(); Done(); }
    }

    private void Reads()
    {
        var clock = Stopwatch.StartNew();
        var templates = RegistryViews.Find("template");
        Check(templates is not null, "the template view is served");
        if (templates is null) return;
        var comps = templates.Field("components");
        var fieldsMs = clock.Elapsed.TotalMilliseconds;
        // review of J1d: this mod reads views, so the stage's end built the catalog on Kiln's worker: the first call above found it
        Check(fieldsMs < 50, $"the first view call, on the tick, found the catalog built at the stage's end ({fieldsMs:F1} ms)");
        Check(comps is { Type: RegistryViewFieldType.List, Element: RegistryViewFieldType.Variant, Readable: true },
            $"template.components is a list of kinds of value: {comps?.Type}/{comps?.Element}, {comps?.State} ({fieldsMs:F0} ms with the catalog)");
        var kinds = comps?.Kinds ?? [];
        var bad = kinds.Where(k => !KindName.IsMatch(k)).Take(5).ToList();
        Check(kinds.Count > 100 && bad.Count == 0 && new[] { "lifeTime", "staticGravityModifier", "level", "colliderResourceComponent" }.All(kinds.Contains),
            $"{kinds.Count} kinds, Kiln names ({string.Join(", ", bad)}), refused {comps?.KindsRefused.Count}: {string.Join("; ", comps?.KindsRefused.Take(3).Select(x => x.Key) ?? [])}");
        clock.Restart();
        var life = templates.Kind("components[lifeTime]");
        var kindMs = clock.Elapsed.TotalMilliseconds;
        var lifeRow = templates.Field(Life);
        Check(lifeRow is { Type: RegistryViewFieldType.Time, CoveredBy: "impacts.lifetime", Exact: true, Entry: true, ReadOnly: false },
            $"{Life}: {lifeRow?.Type}, covered by {lifeRow?.CoveredBy} (exact {lifeRow?.Exact}, entry {lifeRow?.Entry}, read-only {lifeRow?.ReadOnly}); kind lifeTime has {life?.Fields.Count} fields ({kindMs:F1} ms)");
        var levelRow = templates.Field(Level);
        Check(levelRow?.Covers.Any(c => c is { At: Level, By: "creatures.level", Writable: true }) == true &&
              levelRow.Covers.Any(c => c.By == "creatures.levelMax"),
            $"{Level}: covers {string.Join(", ", levelRow?.Covers.Select(c => $"{c.At}={c.By}{(c.Writable ? " (writable)" : "")}") ?? [])}");
        var radiusRow = templates.Field(Radius);
        Check(radiusRow?.Covers.Any(c => c is { At: Radius, By: "impacts.radius" }) == true, $"{Radius}: covers {string.Join(", ", radiusRow?.Covers.Select(c => c.By) ?? [])}");

        // two component types of one template, through the view, against the registry
        var fb = templates[Fireball];
        clock.Restart();
        var lt = fb.Get<TimeSpan>(Life);
        var firstMs = clock.Elapsed.TotalMilliseconds;
        var g = fb.Get<double>(Gravity);
        var impacts = RegistryViews.Find("impacts")!;
        var ltReg = impacts[Fireball].Get<TimeSpan>("lifetime");
        var gReg = impacts[Fireball].Get<double>("gravity");
        _life0 = lt.TotalSeconds;
        Check(lt == ltReg && lt > TimeSpan.Zero, $"{Fireball} {Life} = {lt.TotalSeconds} s, impacts.lifetime {ltReg.TotalSeconds} s (first read with the listing {firstMs:F0} ms)");
        Check(Math.Abs(g - gReg) < 1e-6 && g > 0, $"{Fireball} {Gravity} = {g}, impacts.gravity {gReg}");
        var r = fb.Get<double>(Radius);
        var rReg = impacts[Fireball].Get<double>("radius");
        Check(Math.Abs(r - rReg) < 1e-6 && r > 0, $"{Fireball} {Radius} = {r}, impacts.radius {rReg}");
        var whole = fb.Get<JsonNode>("components[lifeTime]");
        Check(whole?["$kind"]?.GetValue<string>() == "lifeTime" && Math.Abs(whole["lifeTime"]!.GetValue<double>() - lt.TotalSeconds) < 1e-6,
            $"components[lifeTime] whole: {whole?.ToJsonString()}");
        var list = fb.Get<JsonNode>("components")?.AsArray();
        var named = list?.Count(c => c?["$kind"]?.GetValue<string>() is { } k && KindName.IsMatch(k)) ?? 0;
        Check(list is { Count: > 3 } && named == list.Count && !GameWords.IsMatch(list.ToJsonString()),
            $"components: {list?.Count} components, {named} named by kind: {string.Join(", ", list?.Select(c => c?["$kind"]?.GetValue<string>()).Take(12) ?? [])}");
        var first = fb.Get<JsonNode>("components[0]");
        Check(first?["$kind"]?.GetValue<string>() == list?[0]?["$kind"]?.GetValue<string>(), $"components[0] is the first component: {first?["$kind"]}");
        clock.Restart();
        var snap = fb.Snapshot();
        Check(snap.Fields.TryGetValue("components", out var sc) && sc?.AsArray().Count == list?.Count,
            $"Snapshot has the components ({clock.Elapsed.TotalMilliseconds:F0} ms), refused: {string.Join("; ", snap.Refused.Select(x => x.Key).Take(5))}");
        // a creature's level
        var v = templates[Vukah].Get<int>(Level);
        var vReg = RegistryViews.Find("creatures")![Vukah].Get<int>("level");
        _level0 = v;
        Check(v == vReg && v > 0, $"{Vukah} {Level} = {v}, creatures.level {vReg}");
        // the Template link of the registries' entries, and refusals per entry
        TimeSpan viaTemplate = default;
        Registries.Read(stage => viaTemplate = stage.Impacts[Fireball].Template.Get<TimeSpan>(Life));
        Check(viaTemplate == lt, $"stage.Impacts[fireball].Template reads {Life} = {viaTemplate.TotalSeconds} s");
        Check(!templates[Vukah].TryGet<double>(Gravity, out _, out var why) && why.Contains("has no value of it"), $"a template without the kind: {why}");
        Check(!templates[Fireball].TryGet<double>("components[lifeTime#5].lifeTime", out _, out var why5), $"the sixth lifeTime: {why5}");
        Check(templates.Kind("components[nope]") is null, "components[nope] is no kind");

        Review(templates);

        // edits through the view: the registry edits of the covering fields
        string? enumWhy = null, plainWhy = null;
        _lifeChange = Registries.Change(stage =>
        {
            var e = stage.View("template")[Fireball];
            Log.Info($"template-kinds-test: {Life} edits {e.Target(Life)}");
            e.Set(Life, TimeSpan.FromSeconds(2.5));
            try { stage.View("template")[Vukah].Set("components[faction].faction", "fogger"); } catch (ArgumentException x) { enumWhy = x.Message; }
            try { e.Set("name", "x"); } catch (ArgumentException x) { plainWhy = x.Message; }
        });
        Check(_lifeChange.Result.Ok, $"Registries.Change through the view, {Life} 2.5 s: {_lifeChange.Result.Outcome} {_lifeChange.Result.Reason}");
        Check(enumWhy?.Contains("edit creatures.faction") == true, $"an enum through the view is read-only: {enumWhy}");
        Check(plainWhy?.Contains("no registry field covers it") == true, $"an uncovered member is read-only: {plainWhy}");
        _levelChange = Registries.Change(stage => stage.View("template")[Vukah].Set(Level, 33));
        Check(_levelChange.Result.Ok, $"Registries.Change through the view, {Vukah} {Level} 33: {_levelChange.Result.Outcome} {_levelChange.Result.Reason}");
    }

    // review of J1d: a GUID a live API gave (Kiln.Spawn's template catalog) selects the template's Kiln id (the views write the game's
    // GUID text); a component's id field names the view's entry; the world scene's chunks are entries of their own, the global chunk
    // part 1600; a registry with ids of its own (items over itemInfo) is read-only through its view
    private void Review(RegistryView templates)
    {
        var guid = Spawn.Lookup("Projectile_Player_Staff_Fireball_1")?.Id;
        var byGuid = guid is { } g ? templates.Select("guid:" + g) : [];
        Check(byGuid.Count == 1 && byGuid[0].Value == Fireball, $"guid:{guid} (Kiln.Spawn) selects {string.Join(", ", byGuid.Select(x => x.Value))}");
        string? animal = null, bait = null;
        Registries.Read(stage =>
        {
            foreach (var c in stage.Creatures.Select("*"))
                if (c.FavoriteBait is { } b) { (animal, bait) = (c.Id.Value, b.Value); break; }
        });
        var food = animal is null ? null : templates[animal].TryGet<string>("components[wildlife].tamingSetup.favoriteFood", out var f, out var whyFood) ? f : whyFood;
        // a component's id field is the game's GUID text (views.md): the bait's Kiln id is the entry that GUID selects (INT3b's lab:
        // the check compared the GUID text with the Kiln id and failed on the right value)
        var foodId = food is not null && Guid.TryParse(food, out _) ? templates.Select("guid:" + food) is [var fid, ..] ? fid.Value : null : food;
        Check(animal is not null && foodId == bait, $"{animal}: components[wildlife].tamingSetup.favoriteFood = {food} ({foodId}), creatures.favoriteBait {bait}");
        var chunks = RegistryViews.Find("sceneEntityChunk");
        var global = chunks?.Select("*.p1600") ?? [];
        var entities = global.Count > 0 ? chunks![global[0]].Get<JsonNode>("entities")?.AsArray().Count ?? 0 : 0;
        var scene = global.Count > 0 ? global[0].Value![..global[0].Value!.LastIndexOf(".p", StringComparison.Ordinal)] : "";
        var parts = scene.Length > 0 ? chunks!.Select(scene + ".p*").Count : 0;
        Check(global.Count >= 1 && entities > 0 && parts >= 1600,
            $"sceneEntityChunk: the global chunk {string.Join(", ", global.Select(x => x.Value).Take(2))} has {entities} entities; {scene} has {parts} more parts");
        var stack = RegistryViews.Find("itemInfo")?.Field("maxStackSize");
        string? why = null;
        Registries.Change(stage =>
        {
            try { stage.View("itemInfo")["game:material_t1_wood_logs"].Set("maxStackSize", 5); } catch (ArgumentException x) { why = x.Message; }
        });
        Check(stack is { CoveredBy: "items.maxStack", Entry: false, ReadOnly: true } && why?.Contains("over entries of its own") == true,
            $"itemInfo.maxStackSize is items.maxStack's member, read-only through the view: {why}");
    }

    private void ReadBack()
    {
        var templates = RegistryViews.Find("template")!;
        var lt = templates[Fireball].Get<TimeSpan>(Life);
        var ltReg = RegistryViews.Find("impacts")![Fireball].Get<TimeSpan>("lifetime");
        TimeSpan viaStage = default, viaTemplate = default;
        Registries.Read(stage => { viaStage = stage.Impacts[Fireball].Lifetime; viaTemplate = stage.Impacts[Fireball].Template.Get<TimeSpan>(Life); });
        Check(lt.TotalSeconds == 2.5 && ltReg.TotalSeconds == 2.5 && viaStage.TotalSeconds == 2.5 && viaTemplate.TotalSeconds == 2.5,
            $"read back: the view {lt.TotalSeconds} s, the impacts view {ltReg.TotalSeconds} s, the registry {viaStage.TotalSeconds} s, Template {viaTemplate.TotalSeconds} s");
        Check(Math.Abs(templates[Fireball].Get<double>(Gravity) - RegistryViews.Find("impacts")![Fireball].Get<double>("gravity")) < 1e-6,
            "the other component of the template is unchanged");
        var v = templates[Vukah].Get<int>(Level);
        var vReg = RegistryViews.Find("creatures")![Vukah].Get<int>("level");
        Check(v == 33 && vReg == 33, $"read back: {Vukah} level through the view {v}, creatures.level {vReg}");
        _lifeChange?.Revert();
        _levelChange?.Revert();
    }

    private void Reverted()
    {
        var templates = RegistryViews.Find("template")!;
        var lt = templates[Fireball].Get<TimeSpan>(Life).TotalSeconds;
        var v = templates[Vukah].Get<int>(Level);
        Check(Math.Abs(lt - _life0) < 1e-6 && v == (int)_level0, $"reverted: lifetime {lt} s (was {_life0}), level {v} (was {_level0})");
    }
}
