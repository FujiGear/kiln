// SPDX-License-Identifier: MIT
// Arg.Suggest (0.2.0-dev.32.17, for Kiln Shaper's material, schematic and tool names): one word with a mod's live suggestions.
// Any word parses (Arg.Choice stays the fixed, strict list); the mod's callback is asked at each completion, per source, as
// that mod, and is bounded: 200 names, a time budget, names that would not read back as one word left out, an exception or
// a slow call logged once. Chat completion (kiln:chat) and the Commands page's index see it like any other word.
using System.Diagnostics;
using System.Runtime.Loader;
using Xunit;

namespace Kiln.Api.Tests;

public sealed class CommandSuggestTests : KilnTest
{
    private static readonly Player Alder = new()
    {
        Entity = new EntityId(1), Name = "Alder", SteamId = 76561190000000001, State = PlayerState.InGame,
        Permissions = PlayerPermissions.KickBan | PlayerPermissions.EditWorld, PermissionsKnown = true,
    };

    private static readonly Player Alan = new()
    {
        Entity = new EntityId(2), Name = "Alan", SteamId = 76561190000000002, State = PlayerState.InGame,
        Permissions = PlayerPermissions.EditWorld, PermissionsKnown = true,
    };

    private readonly TimeSpan _budget = SuggestArg.Budget;

    public CommandSuggestTests()
    {
        Arg.OnlinePlayers = () => [Alder, Alan];
        Permissions.FindPlayer = e => e.Value switch { 1 => Alder, 2 => Alan, _ => null };
        Permissions.FindPlayerBySteamId = id => id == Alder.SteamId ? Alder : id == Alan.SteamId ? Alan : null;
        ChatCompletionNetwork.ResetForTests();
    }

    public override void Dispose()
    {
        SuggestArg.Budget = _budget;
        ChatCompletionNetwork.ResetForTests();
        base.Dispose();
    }

    private static IReadOnlyList<string> Complete(string line, CommandSource? source = null) =>
        Commands.Complete(source ?? CommandSource.Console, line, 500).Suggestions;

    /// <summary>/shape &lt;material&gt; [count] as <paramref name="mod"/>, with <paramref name="suggest"/> for the material.</summary>
    private static void RegisterShape(ModContext mod, Func<string, CommandSource, IEnumerable<string>> suggest) =>
        As(mod, () => Commands.Register(Commands.Literal("shape")
            .Then(Commands.Argument("material", Arg.Suggest(suggest)).Executes(_ => { })
                .Then(Commands.Argument("count", Arg.Int(1, 9)).Executes(_ => { })))));

    [Fact]
    public void Suggestions_come_live_from_the_mod_and_never_limit_what_parses()
    {
        var materials = new List<string> { "stone", "stonebrick", "dirt" };
        string? got = null;
        As(NewMod("shaper"), () => Commands.Register(Commands.Literal("shape")
            .Then(Commands.Argument("material", Arg.Suggest((prefix, _) =>
                    materials.Where(m => m.StartsWith(prefix, StringComparison.OrdinalIgnoreCase))))
                .Executes(c => got = c.Get<string>("material")))));

        Assert.Equal(["stone", "stonebrick"], Complete("/shape st"));
        Assert.Equal(["stone", "stonebrick", "dirt"], Complete("/shape "));
        materials.Add("stoneMod_Marble");  // a mod's material that loaded late: the next keystroke has it
        Assert.Equal(["stone", "stonebrick", "stoneMod_Marble"], Complete("/shape st"));

        // non-strict: a word the list does not have still runs, as typed
        Assert.True(Commands.Execute(CommandSource.Console, "/shape Granite").Ok);
        Assert.Equal("Granite", got);
        Assert.True(Commands.Execute(CommandSource.Console, "/shape stone").Ok);
        Assert.Equal("stone", got);
        // one word, as Arg.Word()
        var two = Commands.Execute(CommandSource.Console, "/shape \"two words\"");
        Assert.False(two.Ok);
        Assert.Contains("must be one word", two.Error);
        // an empty list right after a space offers the argument's placeholder, as every other argument type does
        materials.Clear();
        Assert.Equal(["<material>"], Complete("/shape "));
    }

    [Fact]
    public void The_list_is_made_for_the_source_and_reaches_the_arguments_after_it()
    {
        var mod = NewMod("shaper");
        RegisterShape(mod, (prefix, source) => source.Player.Value switch
        {
            1 => ["alder_house", "alder_tower"],
            2 => ["alan_bridge"],
            _ => ["console_only"],
        });
        Assert.Equal(["alder_house", "alder_tower"], Complete("/shape a", CommandSource.ForPlayer(Alder.Entity, Alder.Name)));
        Assert.Equal(["alan_bridge"], Complete("/shape a", CommandSource.ForPlayer(Alan.Entity, Alan.Name)));
        Assert.Equal(["console_only"], Complete("/shape a"));
        // the word typed before parses whatever it is, so completion goes on to the next argument
        Assert.Equal(["<count>"], Complete("/shape anything "));
        Assert.True(Commands.Execute(CommandSource.Console, "/shape anything 3").Ok);
    }

    [Fact]
    public void It_runs_as_its_mod_and_never_after_the_mod_unloads()
    {
        var mod = NewMod("shaper");
        ModContext? during = null;
        var calls = 0;
        var type = As(mod, () => Arg.Suggest((_, _) =>
        {
            calls++;
            during = ModContext.CurrentMod;
            return ["stone"];
        }));
        As(mod, () => Commands.Register(Commands.Literal("shape").Then(Commands.Argument("material", type).Executes(_ => { }))));
        var outside = ModContext.CurrentMod;
        Assert.Equal(["stone"], Complete("/shape s"));
        Assert.Same(mod, during);
        Assert.Same(outside, ModContext.CurrentMod);  // put back after the call
        mod.Retire();
        Assert.Empty(type.Suggest("s", CommandSource.Console));
        Assert.Equal(1, calls);
    }

    [Fact]
    public void A_callback_created_outside_mod_context_keeps_its_loaded_generation_as_owner()
    {
        var previous = ModContext.CurrentMod;
        var oldMod = NewMod("shaper");
        var nextMod = NewMod("shaper");
        var oldLoad = new AssemblyLoadContext("suggest-old", isCollectible: true);
        var nextLoad = new AssemblyLoadContext("suggest-next", isCollectible: true);
        try
        {
            ModContext.CurrentMod = null;  // e.g. a mod constructs its argument on its worker thread
            var old = Load(oldLoad, oldMod);
            Assert.Equal(["shaper"], old.Suggest("", CommandSource.Console));
            oldMod.Retire();
            var next = Load(nextLoad, nextMod);
            Assert.Empty(old.Suggest("", CommandSource.Console));  // reload must not revive the old delegate
            Assert.Equal(["shaper"], next.Suggest("", CommandSource.Console));
            nextMod.Retire();
            Assert.Empty(next.Suggest("", CommandSource.Console));
        }
        finally
        {
            ModContext.CurrentMod = previous;
            oldLoad.Unload();
            nextLoad.Unload();
        }

        static ArgumentType Load(AssemblyLoadContext load, ModContext mod)
        {
            var assembly = load.LoadFromAssemblyPath(typeof(SuggestOwnerWork).Assembly.Location);
            ModContext.Remember(assembly, mod);
            var callback = (Func<string, CommandSource, IEnumerable<string>>)assembly
                .GetType(typeof(SuggestOwnerWork).FullName!)!.GetMethod(nameof(SuggestOwnerWork.Create))!.Invoke(null, null)!;
            return Arg.Suggest(callback);
        }
    }

    [Fact]
    public void A_callback_that_throws_gives_no_suggestions_and_is_logged_once()
    {
        var mod = NewMod("shaper");
        var calls = 0;
        RegisterShape(mod, (_, _) =>
        {
            calls++;
            throw new InvalidOperationException("the catalogue is not loaded");
        });
        Assert.Empty(Complete("/shape st"));
        Assert.Empty(Complete("/shape sto"));
        Assert.Equal(2, calls);
        var lines = Backend.Lines.Where(l => l.Contains("command suggestions", StringComparison.Ordinal)).ToList();
        Assert.Single(lines);
        Assert.StartsWith("Error:", lines[0]);
        Assert.Contains("the catalogue is not loaded", lines[0]);
        // a lazy sequence that throws while Kiln reads it counts the same
        var lazy = As(mod, () => Arg.Suggest((_, _) => Throws()));
        Assert.Empty(lazy.Suggest("", CommandSource.Console));
        Assert.Equal(2, Backend.Lines.Count(l => l.Contains("command suggestions", StringComparison.Ordinal)));

        static IEnumerable<string> Throws()
        {
            yield return "stone";
            throw new IndexOutOfRangeException("changed while read");
        }
    }

    [Fact]
    public void Names_are_capped_cleaned_and_keep_the_mods_order()
    {
        var mod = NewMod("shaper");
        var type = As(mod, () => Arg.Suggest((_, _) => Endless()));
        var names = type.Suggest("", CommandSource.Console).ToList();
        Assert.Equal(SuggestArg.MaxSuggestions, names.Count);  // an endless sequence ends at 200
        Assert.Equal("m0", names[0]);
        Assert.Equal("m199", names[^1]);

        string[] messy = ["zeta", null!, "", "two words", "tab\tbed", "quo\"te", "it's", "back\\slash", "ctl\u0001", "Zeta", "alpha",
            new string('x', 129), "zeta", "ünïcødé"];
        var cleaned = As(mod, () => Arg.Suggest((_, _) => messy)).Suggest("", CommandSource.Console);
        Assert.Equal(["zeta", "alpha", "ünïcødé"], cleaned);  // order kept, repeats (any case) and unusable names left out
        Assert.Empty(As(mod, () => Arg.Suggest((_, _) => null!)).Suggest("", CommandSource.Console));
        Assert.Throws<ArgumentNullException>(() => Arg.Suggest(null!));

        static IEnumerable<string> Endless()
        {
            for (var i = 0; ; i++) yield return "m" + i;
        }
    }

    [Fact]
    public void A_slow_callback_is_cut_at_the_budget_and_logged_once()
    {
        SuggestArg.Budget = TimeSpan.FromMilliseconds(20);
        var mod = NewMod("shaper");
        var type = As(mod, () => Arg.Suggest((_, _) => Slow()));
        var sw = Stopwatch.StartNew();
        var first = type.Suggest("", CommandSource.Console).ToList();
        Assert.True(sw.Elapsed < TimeSpan.FromSeconds(5), $"took {sw.Elapsed}");  // stopped reading, not 200 x 10 ms
        Assert.InRange(first.Count, 1, 50);
        type.Suggest("", CommandSource.Console).ToList();
        var lines = Backend.Lines.Where(l => l.Contains("command suggestions", StringComparison.Ordinal)).ToList();
        Assert.Single(lines);
        Assert.StartsWith("Warn:", lines[0]);
        Assert.Contains("Kiln stopped reading", lines[0]);

        static IEnumerable<string> Slow()
        {
            for (var i = 0; ; i++)
            {
                Thread.Sleep(10);
                yield return "slow" + i;
            }
        }
    }

    [Fact]
    public void Chat_completion_and_the_commands_index_see_a_word_with_live_suggestions()
    {
        var mod = NewMod("shaper");
        RegisterShape(mod, (prefix, source) => source.Player == Alan.Entity ? ["alan_bridge", "alan_barn"] : ["stone"]);

        // kiln:chat's server side: the requesting player's own list
        var reply = ChatCompletionNetwork.Complete(Alan.Entity, new ChatCompletionRequest(1, "/shape a"), 7, 0);
        Assert.NotNull(reply);
        Assert.Equal(["alan_bridge", "alan_barn"], reply!.Suggestions);

        // the Commands page's index: a word, no fixed options (they change while typing)
        var truncated = false;
        var entry = CommandIndexNetwork.Entry(Commands.Find("shape")!, CommandSource.ForPlayer(Alan.Entity), ref truncated);
        var material = entry.Arguments.Single(a => a.Name == "material");
        Assert.Equal("one word (Tab suggests)", material.Kind);  // the page's line: <material> one word (Tab suggests)
        Assert.Empty(material.Options);
        var json = Commands.Find("shape")!.ToJson();
        var node = json["tree"]!["children"]![0]!;
        Assert.Equal("word", node["type"]!.GetValue<string>());
        Assert.True(node["suggested"]!.GetValue<bool>());
        Assert.Null(node["options"]);
    }
}

/// <summary>Loaded in a collectible context to stand in for a mod's completion delegate.</summary>
public static class SuggestOwnerWork
{
    public static Func<string, CommandSource, IEnumerable<string>> Create() =>
        (_, _) => [ModContext.CurrentMod?.Info.Id ?? "unowned"];
}
