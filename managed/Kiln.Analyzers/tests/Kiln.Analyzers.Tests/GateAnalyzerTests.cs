// SPDX-License-Identifier: MIT
using System.Collections.Immutable;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.Diagnostics;
using Microsoft.CodeAnalysis.Text;
using Xunit;

namespace Kiln.Analyzers.Tests;

// The Gate's hints (0.2.0-dev.32 round 3): KILN140 (game data outside the Gate) and KILN141 (a relative op of a mod built for the
// Gate stacks on the value beneath). Info level, never an error.
public sealed class GateAnalyzerTests
{
    private sealed class File(string path, string text) : AdditionalText
    {
        public override string Path => path;
        public override SourceText GetText(CancellationToken cancellationToken = default) => SourceText.From(text);
    }

    private sealed class Opts(Dictionary<string, string> global) : AnalyzerConfigOptionsProvider
    {
        private sealed class D(Dictionary<string, string> d) : AnalyzerConfigOptions
        {
            public override bool TryGetValue(string key, out string value) => d.TryGetValue(key, out value!);
        }
        public override AnalyzerConfigOptions GlobalOptions => new D(global);
        public override AnalyzerConfigOptions GetOptions(SyntaxTree tree) => new D([]);
        public override AnalyzerConfigOptions GetOptions(AdditionalText textFile) => new D([]);
    }

    // every diagnostic of the analyzer, in source files and additional files
    private static async Task<ImmutableArray<Diagnostic>> Run(string source, string? gate, params (string Path, string Text)[] files)
    {
        var comp = Harness.Compile(source);
        var global = new Dictionary<string, string>();
        if (gate is not null) global["build_property.KilnGate"] = gate;
        var options = new AnalyzerOptions(files.Select(f => (AdditionalText)new File(f.Path, f.Text)).ToImmutableArray(), new Opts(global));
        var diags = await comp.WithAnalyzers(ImmutableArray.Create<DiagnosticAnalyzer>(new GateAnalyzer()), options).GetAnalyzerDiagnosticsAsync();
        Assert.DoesNotContain(diags, d => d.Id == "AD0001");
        return diags.OrderBy(d => d.Location.SourceTree?.FilePath ?? d.Location.GetLineSpan().Path).ThenBy(d => d.Location.SourceSpan.Start).ToImmutableArray();
    }

    [Fact]
    public async Task MemoryReadsWritesAndPatchesAreNamedWithTheirGateForm()
    {
        var src = """
        public sealed class M : Mod
        {
            public override void OnLoad()
            {
                nuint a = 0x1000;
                var v = Memory.Read<int>(a);
                Memory.TryRead<int>(a, out var w);
                Memory.Write<int>(a, v + w);
                Memory.Patch(a, 0x90, 0x90);
            }
        }
        """;
        var d = (await Run(src, null)).Where(x => x.Id == "KILN140").ToList();
        Assert.Equal(4, d.Count);
        Assert.All(d, x => Assert.Equal(DiagnosticSeverity.Info, x.Severity));
        Assert.Contains("Memory.Read reads game memory outside the Gate's fields: GateRaw.Read", d[0].GetMessage());
        Assert.Contains("Memory.Write writes", d[2].GetMessage());
        Assert.Contains("GateRaw.Write owns the write", d[2].GetMessage());
        Assert.Contains("GateRaw.Patch", d[3].GetMessage());
    }

    [Fact]
    public async Task APointerWriteIntoAGameComponentOutsideADeclaredProgram()
    {
        var src = """
        namespace Kiln.GameTypes { public struct Fuel { public float Amount; } }
        public sealed unsafe class M : Mod
        {
            private static Kiln.GameTypes.Fuel* _p;
            public override void OnLoad()
            {
                _p->Amount = 5;              // outside a program: KILN140
                (*_p).Amount += 1;           // the same
                var local = new Kiln.GameTypes.Fuel();
                local.Amount = 3;            // a copy of its own: nothing
            }
            private static void Program(EcsProgramContext context) { _p->Amount = 9; }  // its own write slot: nothing
            private static readonly EcsProgramCallback Lambda = ctx => { _p->Amount = 1; };  // the same
        }
        """;
        var d = (await Run(src, null)).Where(x => x.Id == "KILN140").ToList();
        Assert.Equal(2, d.Count);
        Assert.Contains("Fuel is a live game component", d[0].GetMessage());
    }

    [Fact]
    public async Task ARelativeContentOpOfAGenerationOneBuildIsNamed()
    {
        var src = """
        public sealed class M : Mod
        {
            public override void OnLoad()
            {
                Content.Apply("{\"items\": {\"Material_*\": {\"maxStackSize\": {\"mul\": 4, \"max\": 9999, \"raiseOnly\": true}}}}");
                Content.Apply("{\"items\": {\"Material_T1_Wood_Logs\": {\"maxStackSize\": 500}}}");  // absolute: nothing
                Content.Apply("{\"registry\": {\"alter\": [{\"registry\": \"items\", \"field\": \"maxStack\", \"op\": {\"mul\": 2}}]}}");  // a registry edit: its own rules
            }
        }
        """;
        var gen1 = (await Run(src, "")).Where(x => x.Id == "KILN141").ToList();
        var one = Assert.Single(gen1);
        Assert.Equal(DiagnosticSeverity.Info, one.Severity);
        Assert.Contains("Content.Apply: a relative op (mul, raiseOnly) of a mod built for the Gate stacks on the value beneath", one.GetMessage());
        Assert.Contains("\"base\": \"game\"", one.GetMessage());
        Assert.Empty((await Run(src, "0")).Where(x => x.Id == "KILN141"));   // KilnGate=0: the old base
        Assert.Empty((await Run(src, null)).Where(x => x.Id == "KILN141"));  // not the SDK's build: nothing said
        Assert.Empty((await Run(src, "1", ("/mod/kiln.mod.json", "{\"id\": \"m\", \"gate\": 0}"))).Where(x => x.Id == "KILN141"));  // the manifest says 0
    }

    [Fact]
    public async Task ADataPacksRelativeOpsAreNamedPerSection()
    {
        const string pack = """
        {
          // BigStacks
          "items": { "Material_*": { "maxStackSize": { "mul": 4, "max": 9999 } } },
          "recipes": { "Plank": { "craftTime": 2 } },
          "drops": { "DT_Wolf": { "stacks": [ { "countMax": { "add": 1 } } ] } },
          "registry": { "alter": [ { "registry": "items", "field": "maxStack", "op": { "mul": 2 } } ] }
        }
        """;
        var d = (await Run("public sealed class M : Mod { }", "1", ("/mod/content/stacks.json", pack))).Where(x => x.Id == "KILN141").ToList();
        Assert.Equal(2, d.Count);
        Assert.Contains("the \"items\" section of stacks.json: a relative op (mul)", d[0].GetMessage());
        Assert.Contains("the \"drops\" section of stacks.json: a relative op (add)", d[1].GetMessage());
        Assert.Equal("/mod/content/stacks.json", d[0].Location.GetLineSpan().Path);
        Assert.Empty((await Run("public sealed class M : Mod { }", "1", ("/mod/blocks/stacks.json", pack))).Where(x => x.Id == "KILN141"));  // a blocks file: not a pack
    }
}
