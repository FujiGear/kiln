// SPDX-License-Identifier: MIT
// The game's texts in a chosen language (0.2.0-dev.31.13, mod API 0.2.22): the Gate's localTexts as GameTextStore reads it (since
// 0.2.0-dev.32 G3b: pages of a language's table, a fake of kiln.gate's read_json; the table's own rules are localtexts.h's, tested
// natively in localtexts_test), the per-language store (GameTextStore), and the public
// members built on it: Content.TextLanguages / TryGetTexts / LoadTextsAsync / TextIn, Items.TextTags / Description /
// DisplayName(item, language). Invented texts and ids.
using System.Buffers.Binary;
using System.Text;
using Xunit;

namespace Kiln;

/// <summary>Bytes with blob arrays and strings appended after a fixed head, as the game's resources and blobs are.</summary>
internal sealed class TestBlob(int head)
{
    public readonly List<byte> B = new(new byte[head]);
    public void U32(int at, uint v) { var x = new byte[4]; BinaryPrimitives.WriteUInt32LittleEndian(x, v); for (var i = 0; i < 4; i++) B[at + i] = x[i]; }
    public void I32(int at, int v) => U32(at, unchecked((uint)v));
    public void U8(int at, byte v) => B[at] = v;
    public void Bytes(int at, byte[] v) { for (var i = 0; i < v.Length; i++) B[at + i] = v[i]; }
    public int Append(int n) { var at = B.Count; B.AddRange(new byte[n]); return at; }
    /// <summary>A BlobArray field at <paramref name="field"/> pointing at <paramref name="count"/> new elements; their start.</summary>
    public int Array(int field, int count, int stride) { var at = Append(count * stride); I32(field, at - field); U32(field + 4, (uint)count); return at; }
    public void String(int field, string s) => Raw(field, Encoding.UTF8.GetBytes(s));
    public void Raw(int field, byte[] bytes) { var at = Append(bytes.Length); Bytes(at, bytes); I32(field, at - field); U32(field + 4, (uint)bytes.Length); }
    public byte[] Done => B.ToArray();
}

/// <summary>A scripted text source: the languages and tables a test gives, counting reads.</summary>
internal sealed class ScriptedTexts : IGameTextSource
{
    public string? Why;
    public readonly Dictionary<string, Dictionary<uint, string>> Tables = new(StringComparer.Ordinal);
    public int Reads;
    public Func<string, Dictionary<uint, string>?>? Read2;
    public ManualResetEventSlim? Gate;

    public string? Unavailable => Why;
    public IReadOnlyList<string> Languages => Why is null ? [.. Tables.Keys] : [];

    public Dictionary<uint, string>? Read(string language, out string reason)
    {
        Gate?.Wait(TimeSpan.FromSeconds(10));
        Interlocked.Increment(ref Reads);
        if (Tables.TryGetValue(language, out var t))
        {
            reason = "";
            return new Dictionary<uint, string>(t);
        }
        reason = GameTextStore.NotShipped(language, Languages);
        return null;
    }
}

[Collection("game names")]
public sealed class GameTextsTests : IDisposable
{
    public GameTextsTests()
    {
        GameTextStore.ResetForTests();
        GameItemTexts.ResetForTests();
        GameNames.ResetForTests();
        DefinedNames.ResetForTests();
        GameLanguageSource.Override = () => "de-de";
    }

    public void Dispose()
    {
        GameTextStore.ResetForTests();
        GameItemTexts.ResetForTests();
        GameNames.ResetForTests();
        DefinedNames.ResetForTests();
        GameLanguageSource.ResetForTests();
        Texts.Reset();
    }

    private static ScriptedTexts Client()
    {
        var s = new ScriptedTexts();
        s.Tables["en-us"] = new() { [7] = "Wood Logs", [8] = "<b>Chopped</b> wood.", [9] = "" };
        s.Tables["de-de"] = new() { [7] = "Holzscheite", [8] = "<b>Gehacktes</b> Holz." };
        s.Tables["pt-br"] = new() { [7] = "Toras" };
        GameTextStore.UseSource(s);
        return s;
    }

    private static T Eventually<T>(Func<T?> f) where T : class
    {
        var until = DateTime.UtcNow.AddSeconds(10);
        while (DateTime.UtcNow < until)
        {
            if (f() is { } v) return v;
            Thread.Sleep(5);
        }
        throw new TimeoutException("no answer within 10 s");
    }

    private static T EventuallyValue<T>(Func<T?> f) where T : struct
    {
        var until = DateTime.UtcNow.AddSeconds(10);
        while (DateTime.UtcNow < until)
        {
            if (f() is { } v) return v;
            Thread.Sleep(5);
        }
        throw new TimeoutException("no answer within 10 s");
    }

    // ---- readers -------------------------------------------------------------------------------------------------

    // ---- the Gate's localTexts, as GameTextStore reads it (dev.32 G3b) ----------------------------------------------

    /// <summary>A fake of kiln.gate's read_json over localTexts: the binder's pages (whole rows, at most 60 KiB of JSON each, a row
    /// larger than that a page of its own), its refusals by code, and a gate a test can hold a page read on.</summary>
    private sealed class FakeGate : IGateTextReads
    {
        public readonly Dictionary<string, List<(uint Tag, string Text)>> Tables = new(StringComparer.Ordinal);
        public readonly Dictionary<string, int> Refuse = new(StringComparer.Ordinal);   // language -> rc of its count/pages/texts
        public int LanguagesRc;
        public int CountDelta;
        public ManualResetEventSlim? Hold;
        public readonly List<string> Asked = [];

        private static string Row(uint tag, string text) =>
            new System.Text.Json.Nodes.JsonObject { ["tag"] = tag, ["text"] = text }.ToJsonString();

        public static List<List<string>> Pages(List<(uint Tag, string Text)> rows)
        {
            var pages = new List<List<string>> { new() };
            var size = 2;
            foreach (var (tag, text) in rows)
            {
                var r = Row(tag, text);
                var add = Encoding.UTF8.GetByteCount(r) + (size > 2 ? 1 : 0);
                if (size > 2 && size + add > 60 * 1024)
                {
                    pages.Add([]);
                    size = 2 + Encoding.UTF8.GetByteCount(r);
                }
                else size += add;
                pages[^1].Add(r);
            }
            return pages;
        }

        public int ReadJson(string reference, out string text)
        {
            lock (Asked) Asked.Add(reference);
            text = "";
            var m = System.Text.RegularExpressions.Regex.Match(reference, @"^localTexts\[([a-z0-9-]+)(?::(\d+))?\]\.(\w+)$");
            if (!m.Success) return GateGameTextSource.RcNotFound;
            var (lang, page, field) = (m.Groups[1].Value, m.Groups[2].Success ? int.Parse(m.Groups[2].Value) : 0, m.Groups[3].Value);
            if (field == "languages")
            {
                if (LanguagesRc != 0) return LanguagesRc;
                text = new System.Text.Json.Nodes.JsonArray(Tables.Keys.Select(k => (System.Text.Json.Nodes.JsonNode?)k).ToArray()).ToJsonString();
                return GateGameTextSource.RcOk;
            }
            if (field == "shipped")
            {
                text = Tables.ContainsKey(lang) ? "true" : "false";
                return GateGameTextSource.RcOk;
            }
            if (!Tables.TryGetValue(lang, out var rows)) return GateGameTextSource.RcNotFound;
            if (Refuse.TryGetValue(lang, out var rc)) return rc;
            var pages = Pages(rows);
            switch (field)
            {
                case "count": text = (rows.Count + CountDelta).ToString(System.Globalization.CultureInfo.InvariantCulture); return GateGameTextSource.RcOk;
                case "pages": text = pages.Count.ToString(System.Globalization.CultureInfo.InvariantCulture); return GateGameTextSource.RcOk;
                case "texts":
                    Hold?.Wait(TimeSpan.FromSeconds(10));
                    if (page >= pages.Count) return GateGameTextSource.RcNotFound;
                    text = "[" + string.Join(",", pages[page]) + "]";
                    return text.Length <= 64 * 1024 - 1 ? GateGameTextSource.RcOk : 5;
            }
            return GateGameTextSource.RcNotFound;
        }
    }

    private static GateGameTextSource Source(FakeGate gate, ModSide side = ModSide.Client) => new(() => gate) { Side = () => side };

    [Fact]
    public void A_language_is_read_through_the_Gates_pages_whole_with_a_row_at_the_60_KiB_split()
    {
        var gate = new FakeGate();
        // rows of 1 KiB, then one whose row ends exactly at 60 KiB of its page, then the next page's rows
        var rows = new List<(uint, string)>();
        var size = 2;
        uint tag = 1;
        while (size + 1100 < 60 * 1024 - 2000)
        {
            var t = new string((char)('a' + tag % 26), 1000);
            rows.Add((tag, t));
            size += Encoding.UTF8.GetByteCount(new System.Text.Json.Nodes.JsonObject { ["tag"] = tag, ["text"] = t }.ToJsonString()) + (rows.Count > 1 ? 1 : 0);
            tag++;
        }
        var empty = Encoding.UTF8.GetByteCount(new System.Text.Json.Nodes.JsonObject { ["tag"] = tag, ["text"] = "" }.ToJsonString()) + 1;
        rows.Add((tag++, new string('q', 60 * 1024 - size - empty)));
        rows.Add((tag++, "<b>Gehacktes</b> Holz."));
        rows.Add((tag++, "Zeile mit \"Anführungszeichen\" und ünïcödé"));
        gate.Tables["de-de"] = rows;
        gate.Tables["en-us"] = [(7, "Wood Logs")];
        var pages = FakeGate.Pages(rows);
        Assert.Equal(2, pages.Count);
        Assert.Equal(60 * 1024, Encoding.UTF8.GetByteCount("[" + string.Join(",", pages[0]) + "]"));   // the row at the split stays on page 0

        var table = Source(gate).Read("de-de", out var why);

        Assert.Equal("", why);
        Assert.NotNull(table);
        Assert.Equal(rows.Count, table!.Count);
        foreach (var (t, text) in rows) Assert.Equal(text, table[t]);
        Assert.Contains("localTexts[de-de:1].texts", gate.Asked);
        Assert.DoesNotContain("localTexts[de-de:2].texts", gate.Asked);
        Assert.Equal(["de-de", "en-us"], Source(gate).Languages);
    }

    [Fact]
    public void The_Gates_refusals_are_the_stores_reasons_and_a_server_never_asks()
    {
        var gate = new FakeGate();
        gate.Tables["en-us"] = [(1, "One")];
        gate.Tables["de-de"] = [(1, "Eins")];
        gate.Tables["fr-fr"] = [(1, "Un")];
        gate.Refuse["de-de"] = GateGameTextSource.RcUnavailable;
        gate.Refuse["fr-fr"] = GateGameTextSource.RcInternal;

        Assert.Null(Source(gate).Read("pt-br", out var why));
        Assert.Equal(GameTextStore.NotShipped("pt-br", ["en-us", "de-de", "fr-fr"]), why);
        Assert.Null(Source(gate).Read("de-de", out why));
        Assert.Contains("not readable yet", why);
        Assert.Null(Source(gate).Read("fr-fr", out why));
        Assert.Contains("does not read as a text table", why);
        gate.CountDelta = 1;   // a page changed under the reader
        Assert.Null(Source(gate).Read("en-us", out why));
        Assert.Contains("changed while they were read", why);

        // a dedicated server: the store's reason, and the Gate is not asked at all
        var asked = gate.Asked.Count;
        var server = Source(gate, ModSide.Server);
        Assert.Equal(GameTextStore.ServerReason, server.Unavailable);
        Assert.Empty(server.Languages);
        Assert.Null(server.Read("en-us", out why));
        Assert.Equal(GameTextStore.ServerReason, why);
        Assert.Equal(asked, gate.Asked.Count);

        // no kiln.gate; no localTexts on the Gate (the binder did not attach)
        Assert.NotNull(new GateGameTextSource(() => null) { Side = () => ModSide.Client }.Unavailable);
        var none = new FakeGate { LanguagesRc = GateGameTextSource.RcNotFound };
        var src = Source(none);
        Assert.Empty(src.Languages);
        Assert.Contains("localTexts is not on this game's Gate", src.Unavailable);
    }

    [Fact]
    public void A_table_being_read_never_holds_up_the_menus_questions()
    {
        // GameTextStore reads a table on its worker; the main menu's thread asks Unavailable, Languages and Text meanwhile
        var gate = new FakeGate { Hold = new ManualResetEventSlim(false) };
        gate.Tables["en-us"] = [(7, "Wood Logs")];
        gate.Tables["de-de"] = [(7, "Holzscheite")];
        var source = Source(gate);
        Assert.Equal(["en-us", "de-de"], source.Languages);   // read once, before any table
        GameTextStore.UseSource(source);
        Assert.Null(GameTextStore.TryGet("de-de"));              // starts the read; it waits in the page read
        var sw = System.Diagnostics.Stopwatch.StartNew();
        Assert.Null(GameTextStore.Unavailable);
        Assert.Equal(["en-us", "de-de"], GameTextStore.Languages);
        Assert.Null(GameTextStore.Text(7, "de-de"));
        Assert.Equal("de-de", GameTextStore.Resolve("de"));
        Assert.True(sw.ElapsedMilliseconds < 1000, $"the menu's questions took {sw.ElapsedMilliseconds} ms");
        gate.Hold.Set();
        Assert.Equal("Holzscheite", Eventually(() => GameTextStore.Text(7, "de-de")));
    }

    [Fact]
    public void The_lookup_rows_are_unavailable_with_the_reason_when_a_client_has_no_source()
    {
        // review 31.13: LookupCaps reported a source's "no texts here" (kiln.types or kiln.assets off on a client) as
        // ServiceCaps.Static(..., CapabilityReason.Unknown, ...), which ServiceCaps refuses ("Unknown is never reported")
        // whenever neither needed row is off with a reason of its own (kiln.types' row on while its types are not, no row
        // at all): the rows were left out, and Capabilities.Get answered "unknown, no row" instead of unavailable and why
        const string why = "kiln.types has no game types here";
        GameTextStore.UseSource(new ScriptedTexts { Why = why });
        VoxelMaterialData.UseSource(new ScriptedMaterials(() => null, why));
        try
        {
            LookupCaps.Rows.Ensure();
            ServiceCapRows.RefreshStarted();
            // the source's own reason, or (when another test left a needed row off in this process) that row's
            foreach (var name in new[] { Content.GameTextsCapability, Content.VoxelMaterialsCapability })
            {
                var row = Capabilities.Get(name);
                Assert.Equal(CapabilityState.Unavailable, row.State);
                Assert.NotEqual(CapabilityReason.Unknown, row.Reason);
                Assert.True(row.ReasonText == why && row.Reason == CapabilityReason.ServiceMissing || row.ReasonText.StartsWith("needs ", StringComparison.Ordinal),
                    $"{name}: {row.Reason} {row.ReasonText}");
            }
        }
        finally
        {
            VoxelMaterialData.ResetForTests();
        }
    }

    // ---- the store -------------------------------------------------------------------------------------------------

    [Fact]
    public void A_language_resolves_from_any_spelling_and_null_is_the_players()
    {
        Client();
        Assert.Equal("de-de", GameTextStore.Resolve(null));                  // GameLanguage.Current
        Assert.Equal("de-de", GameTextStore.Resolve(""));
        Assert.Equal("de-de", GameTextStore.Resolve("De_De"));
        Assert.Equal("de-de", GameTextStore.Resolve("de"));
        Assert.Equal("pt-br", GameTextStore.Resolve("pt"));                  // the first shipped language with that primary
        Assert.Equal("xx", GameTextStore.Resolve("xx"));
    }

    [Fact]
    public async Task A_table_is_read_once_in_the_background_and_the_least_used_goes_past_four()
    {
        var s = Client();
        s.Tables["fr-fr"] = new() { [7] = "Bûches" };
        s.Tables["ja-jp"] = new() { [7] = "丸太" };
        Assert.Null(GameTextStore.TryGet("de-de"));                          // not read yet: the read starts
        var de = EventuallyValue(() => GameTextStore.TryGet("de-de"));
        Assert.Equal("Holzscheite", de.Texts![7]);
        Assert.Equal(1, s.Reads);
        Assert.Equal("Holzscheite", GameTextStore.Text(7, "de-de"));
        Assert.Null(GameTextStore.Text(9, "en-us"));                         // not read yet
        Assert.Equal("<b>Chopped</b> wood.", (await GameTextStore.LoadAsync("en-us", default)).Texts![8]);
        Assert.Null(GameTextStore.Text(9, "en-us"));                         // an empty text is no text
        Assert.Equal(2, s.Reads);
        foreach (var l in new[] { "pt-br", "fr-fr", "ja-jp" }) await GameTextStore.LoadAsync(l, default);
        Assert.Equal(5, s.Reads);
        Assert.NotNull(GameTextStore.TryGet("ja-jp"));                        // kept
        Assert.Null(GameTextStore.TryGet("de-de"));                          // the least recently used of five: read again
        EventuallyValue(() => GameTextStore.TryGet("de-de"));
        Assert.Equal(6, s.Reads);
    }

    [Fact]
    public async Task A_failed_read_says_why_and_waits_before_it_is_tried_again()
    {
        var s = Client();
        Assert.Null(GameTextStore.TryGet("xx-yy"));
        var failed = EventuallyValue(() => GameTextStore.TryGet("xx-yy"));
        Assert.Null(failed.Texts);
        Assert.Equal("the game ships no texts in \"xx-yy\" (it has en-us, de-de, pt-br)", failed.Reason);
        Assert.NotNull(GameTextStore.TryGet("xx-yy"));                        // the back-off: answered, not read again
        Assert.Equal(1, s.Reads);
        var again = await GameTextStore.LoadAsync("xx-yy", default);          // an explicit load asks again
        Assert.Null(again.Texts);
        Assert.Equal(2, s.Reads);
        // a server: no read at all, the one reason
        GameTextStore.UseSource(new ScriptedTexts { Why = GameTextStore.ServerReason });
        var server = GameTextStore.TryGet("de-de")!.Value;
        Assert.Null(server.Texts);
        Assert.Equal(GameTextStore.ServerReason, server.Reason);
        Assert.Empty(GameTextStore.Languages);
    }

    [Fact]
    public async Task A_load_that_is_cancelled_throws_and_the_read_goes_on()
    {
        var s = Client();
        s.Gate = new ManualResetEventSlim(false);
        using var cts = new CancellationTokenSource();
        var load = GameTextStore.LoadAsync("de-de", cts.Token);
        cts.Cancel();
        await Assert.ThrowsAnyAsync<OperationCanceledException>(() => load);
        s.Gate.Set();
        Assert.Equal("Holzscheite", (await GameTextStore.LoadAsync("de-de", default)).Texts![7]);
        Assert.Equal(1, s.Reads);
    }

    // ---- Content ---------------------------------------------------------------------------------------------------

    [Fact]
    public async Task Content_reads_any_shipped_language_on_any_thread()
    {
        Client();
        Assert.Equal(["en-us", "de-de", "pt-br"], Content.TextLanguages);
        var de = await Content.LoadTextsAsync("de");
        Assert.True(de.Available);
        Assert.Equal(GameTextSource.Game, de.Source);
        Assert.Equal("de-de", de.Language);
        Assert.Equal(2, de.Count);
        Assert.Equal("<b>Gehacktes</b> Holz.", de.Get(8));
        Assert.Equal("Gehacktes Holz.", de.GetPlain(8));
        Assert.Null(de.Get(1234));
        Assert.Equal([7u, 8u], de.Keys.Order());
        Assert.Equal("Holzscheite", Content.TextIn(7, "de-de"));
        Assert.Equal("Holzscheite", Content.TextIn(7, null));                // the player's language
        Assert.Null(Content.TextIn(7, "en-us"));                              // not read yet: the read starts
        Assert.Equal("Wood Logs", Eventually(() => Content.TextIn(7, "en-us")));
        Assert.Equal("Wood Logs", await Task.Run(() => Content.TryGetTexts("EN_us")!.Get(7)));   // a worker thread
        var guid = Guid.Parse("4d8d0e3a-1b0f-4783-808c-1203bdd118ca");
        Assert.Null(Content.TextIn(guid, "de-de"));                          // a GUID is hashed; this one has no text
        Assert.Null(Content.TextIn(Guid.Empty, "de-de"));
        var none = await Content.LoadTextsAsync("xx-yy");
        Assert.False(none.Available);
        Assert.Equal(GameTextSource.None, none.Source);
        Assert.Empty(none);
        Assert.Contains("ships no texts in \"xx-yy\"", none.Reason);
    }

    [Fact]
    public async Task A_dedicated_server_answers_english_from_a_kiln_catalog_and_says_why_for_the_rest()
    {
        GameTextStore.UseSource(new ScriptedTexts { Why = GameTextStore.ServerReason });
        var dir = Path.Combine(Path.GetTempPath(), "kiln-gametexts-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(dir);
        // Every other place Texts looks for a catalog points into the empty folder too (the PC's own ~/.local/share/kiln/catalog
        // is not this test's); the assembly runs its tests one at a time, so the process environment is this test's meanwhile.
        string[] places = ["KILN_CATALOG", "KILN_DATA_DIR", "XDG_DATA_HOME", "HOME", "WINE_HOST_XDG_DATA_HOME", "WINE_HOST_HOME", "WINEHOMEDIR", "LOCALAPPDATA"];
        var saved = places.ToDictionary(p => p, Environment.GetEnvironmentVariable);
        foreach (var p in places) Environment.SetEnvironmentVariable(p, p == "WINEHOMEDIR" ? null : dir);
        try
        {
            var file = Path.Combine(dir, "client.json");
            File.WriteAllText(file, """{"format":1,"game":{"steamBuild":"26430625","svn":"1287369","side":"client"},"sections":{"loca":[{"id":"0x00000007","text":"Wood Logs"}]}}""");
            Environment.SetEnvironmentVariable("KILN_CATALOG", file);
            Texts.Reset();
            var de = await Content.LoadTextsAsync("de-de");
            Assert.False(de.Available);
            Assert.Equal(GameTextStore.ServerReason, de.Reason);
            Assert.Null(Content.TextIn(7, "de-de"));
            var en = await Content.LoadTextsAsync("en-us");
            Assert.Equal(GameTextSource.KilnCatalog, en.Source);
            Assert.Equal("Wood Logs", en.Get(7));
            Assert.Equal("Wood Logs", Content.TextIn(7, "en"));
            Assert.Equal(["en-us"], Content.TextLanguages);
            // no catalog: English says why too
            Environment.SetEnvironmentVariable("KILN_CATALOG", Path.Combine(dir, "none.json"));
            Texts.Reset();
            var missing = await Content.LoadTextsAsync("en-us");
            Assert.False(missing.Available);
            Assert.StartsWith(GameTextStore.ServerReason + "; no Kiln catalog English either:", missing.Reason);
        }
        finally
        {
            foreach (var (p, v) in saved) Environment.SetEnvironmentVariable(p, v);
            Texts.Reset();
            Directory.Delete(dir, true);
        }
    }

    // ---- Items -----------------------------------------------------------------------------------------------------

    [Fact]
    public void An_item_infos_text_tags_are_the_fnv_of_its_four_loca_guids()
    {
        Assert.Equal((0x48, 0x58, 0x68, 0x78), GameItemTexts.Measured);      // tools/kfc types, client 26430625
        var name = Guid.NewGuid();
        var description = Guid.NewGuid();
        var info = new byte[0x90];
        name.ToByteArray().CopyTo(info, 0x48);
        description.ToByteArray().CopyTo(info, 0x68);
        var tags = GameItemTexts.Parse(info, GameItemTexts.Measured);
        Assert.Equal(new ItemTextTags(Texts.TagOf(name), 0, Texts.TagOf(description), 0), tags);
        Assert.Equal(new ItemTextTags(Texts.TagOf(name), 0, 0, 0), GameItemTexts.Parse(info.AsSpan(0, 0x70), GameItemTexts.Measured));
    }

    [Fact]
    public async Task Items_answer_descriptions_and_names_in_a_chosen_language()
    {
        Client();
        var logs = new ItemId(722268629);                                     // "Wood Logs" in Kiln's shipped items.tsv
        GameNames.UseForTests(GameNameLayout.Measured, new() { [logs.Value] = Guid.NewGuid() }, new(), new(), "de-de", texts: null);
        GameItemTexts.Override = i => i == logs ? new ItemTextTags(7, 0, 8, 0) : null;
        Assert.Equal(new ItemTextTags(7, 0, 8, 0), Items.TextTags(logs));
        Assert.Null(Items.TextTags(new ItemId(5)));
        Assert.Null(Items.Description(logs));                                // de-de not read yet
        Assert.Null(Items.DisplayNameIn(logs, "pt-br"));                       // nor pt-br: no English stand-in for another language
        Assert.Equal("Wood Logs", Items.DisplayNameIn(logs, "en-us"));          // English: the shipped name meanwhile
        await Content.LoadTextsAsync("de-de");
        await Content.LoadTextsAsync("pt-br");
        Assert.Equal("Gehacktes Holz.", Items.Description(logs));            // plain: markup out
        Assert.Equal("Gehacktes Holz.", Items.DescriptionIn(logs, "de"));
        Assert.Equal("Holzscheite", Items.DisplayNameIn(logs, null));
        Assert.Equal("Toras", Items.DisplayNameIn(logs, "pt-br"));
        Assert.Null(Items.DescriptionIn(logs, "pt-br"));                        // pt-br has no text for the description tag
        Assert.Null(Items.Description(new ItemId(0)));
    }

    [Fact]
    public void A_new_items_description_is_its_definitions()
    {
        Client();
        GameNames.UseForTests(GameNameLayout.Measured, new(), new(), new(), "de-de", texts: null);
        var mine = new ItemId(0xdeadbeef);
        DefinedNames.DescriptionOverride = (id, lang) => id == mine.Value ? $"Mein Ding ({lang})" : null;
        Assert.Equal("Mein Ding (de-de)", Items.Description(mine));
        Assert.Equal("Mein Ding (fr-fr)", Items.DescriptionIn(mine, "fr-fr"));
        Assert.Null(Items.Description(new ItemId(1)));
        // a definition's descriptions: that language, its primary, "*", English; "" is no description
        var def = new ContentNames.Def(1, Guid.NewGuid(), null, null, "Glacier", new Dictionary<string, string>(), false)
        {
            Descriptions = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase) { ["de"] = "Gletscher", ["*"] = "Old ice", ["fr-fr"] = "" },
        };
        Assert.Equal("Gletscher", ContentNames.DescriptionFor(def, "de-de"));
        Assert.Equal("Old ice", ContentNames.DescriptionFor(def, "ja-jp"));
        Assert.Equal("", ContentNames.DescriptionFor(def, "fr-fr"));
        var parsed = ContentNames.Parse("""
            [{"kind":"item","guid":"7e57a11b-0000-4000-8000-000000000001","definition":{"displayName":"Glacier","description":"Old ice",
              "texts":{"de":{"name":"Gletscher","description":"Altes Eis"},"fr":{"name":"Glacier"}}}}]
            """).Values.Single();
        Assert.Equal("Altes Eis", ContentNames.DescriptionFor(parsed, "de-de"));
        Assert.Equal("Old ice", ContentNames.DescriptionFor(parsed, "fr-fr"));
        Assert.Equal("Gletscher", ContentNames.NameFor(parsed, "de-de"));
    }
}
