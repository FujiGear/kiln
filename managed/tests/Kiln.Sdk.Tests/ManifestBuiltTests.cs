// SPDX-License-Identifier: MIT
// "built" (0.2.0-dev.32.17): the SDK writes when it built the mod into kiln.mod.json, the newest of the built assembly and the
// project's own sigdb/client.json and sigdb/server.json (so a build that changes nothing writes the same file, and a build
// that only updates the signatures still counts). The launcher compares it with the game's exe: a mod with its own
// signatures built before the current game update gets a note. A project's own kiln.mod.json gets "built" unless it says it;
// one that says another time is KILN003. The KilnManifest task runs on a stub project out of process, as in repository mode.
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.SdkTests;

public sealed class ManifestBuiltTests
{
    private static readonly DateTime Assembly = new(2026, 11, 30, 10, 0, 0, DateTimeKind.Utc);

    private static (int Code, string Output, JsonObject? Manifest, string Text) Generate(bool assembly, DateTime? fragment = null, string? own = null)
    {
        var dir = Directory.CreateTempSubdirectory("kiln-manifest-built-").FullName;
        try
        {
            var output = Path.Combine(dir, "obj", "kiln.mod.json");
            var source = Path.Combine(dir, "kiln.mod.json");
            if (own != null) File.WriteAllText(source, own);
            var dll = Path.Combine(dir, "bin", "AltarSigs.dll");
            if (assembly)
            {
                Directory.CreateDirectory(Path.GetDirectoryName(dll)!);
                File.WriteAllBytes(dll, [0x4D, 0x5A]);  // not read as a PE here: only its time counts
                File.SetLastWriteTimeUtc(dll, Assembly);
            }
            if (fragment is { } t)
            {
                Directory.CreateDirectory(Path.Combine(dir, "sigdb"));
                File.WriteAllText(Path.Combine(dir, "sigdb", "client.json"), "{}");
                File.SetLastWriteTimeUtc(Path.Combine(dir, "sigdb", "client.json"), t);
            }
            File.WriteAllText(Path.Combine(dir, "stub.proj"), $"""
                <Project>
                  <UsingTask TaskName="Kiln.Sdk.KilnManifest" AssemblyFile="{AppContext.BaseDirectory}Kiln.Sdk.Tasks.dll" TaskFactory="TaskHostFactory" />
                  <Target Name="Manifest">
                    <KilnManifest Output="{output}" Source="{(own != null ? source : "")}" Id="altar-sigs" Name="Altar Sigs" Version="1.0.0" ApiVersion="0.2"
                                  Side="both" EntryAssembly="AltarSigs.dll" AssemblyPath="{(assembly ? dll : "")}" ProjectDirectory="{dir}" />
                  </Target>
                </Project>
                """);
            var (code, text) = StubMsBuild.Run(Path.Combine(dir, "stub.proj"), "-t:Manifest");
            var raw = File.Exists(output) ? File.ReadAllText(output) : "";
            var options = new System.Text.Json.JsonDocumentOptions { CommentHandling = System.Text.Json.JsonCommentHandling.Skip, AllowTrailingCommas = true };
            return (code, text, raw.Length > 0 ? JsonNode.Parse(raw, documentOptions: options) as JsonObject : null, raw);
        }
        finally
        {
            Directory.Delete(dir, true);
        }
    }

    [Fact]
    public void A_generated_manifest_says_when_the_assembly_was_built()
    {
        var (code, output, manifest, _) = Generate(assembly: true);
        Assert.True(code == 0, output);
        Assert.Equal("2026-11-30T10:00:00Z", (string?)manifest?["built"]);
    }

    [Fact]
    public void A_newer_signature_fragment_is_the_build_time()
    {
        var (code, output, manifest, _) = Generate(assembly: true, fragment: new DateTime(2026, 12, 2, 9, 30, 15, DateTimeKind.Utc));
        Assert.True(code == 0, output);
        Assert.Equal("2026-12-02T09:30:15Z", (string?)manifest?["built"]);
        // an older fragment does not move it back
        var (code2, output2, manifest2, _) = Generate(assembly: true, fragment: new DateTime(2026, 11, 1, 0, 0, 0, DateTimeKind.Utc));
        Assert.True(code2 == 0, output2);
        Assert.Equal("2026-11-30T10:00:00Z", (string?)manifest2?["built"]);
    }

    [Fact]
    public void Without_files_to_date_it_is_the_time_of_the_build()
    {
        var before = DateTime.UtcNow.AddSeconds(-2);
        var (code, output, manifest, _) = Generate(assembly: false);
        Assert.True(code == 0, output);
        var built = DateTime.Parse((string)manifest!["built"]!, System.Globalization.CultureInfo.InvariantCulture,
            System.Globalization.DateTimeStyles.AdjustToUniversal | System.Globalization.DateTimeStyles.AssumeUniversal);
        Assert.InRange(built, before, DateTime.UtcNow.AddSeconds(2));
    }

    [Fact]
    public void A_projects_own_manifest_gets_built_unless_it_says_it()
    {
        const string own = "{\n  // the author's own\n  \"id\": \"altar-sigs\", \"version\": \"1.0.0\", \"apiVersion\": \"0.2\", \"entryAssembly\": \"AltarSigs.dll\"\n}\n";
        var (code, output, manifest, text) = Generate(assembly: true, own: own);
        Assert.True(code == 0, output);
        Assert.Equal("2026-11-30T10:00:00Z", (string?)manifest?["built"]);
        Assert.Contains("// the author's own", text);
        Assert.DoesNotContain("KILN003", output);
        // the same time: kept, nothing said
        var (same, sameOutput, sameManifest, _) = Generate(assembly: true, own: own.Replace("\"id\"", "\"built\": \"2026-11-30T10:00:00Z\", \"id\""));
        Assert.True(same == 0, sameOutput);
        Assert.Equal("2026-11-30T10:00:00Z", (string?)sameManifest?["built"]);
        Assert.DoesNotContain("KILN003", sameOutput);
        // another time: the author's is kept, with KILN003 (leave it out, the build writes it)
        var (other, otherOutput, otherManifest, _) = Generate(assembly: true, own: own.Replace("\"id\"", "\"built\": \"2025-01-01T00:00:00Z\", \"id\""));
        Assert.True(other == 0, otherOutput);
        Assert.Equal("2025-01-01T00:00:00Z", (string?)otherManifest?["built"]);
        Assert.Contains("KILN003", otherOutput);
        Assert.Contains("leave built out", otherOutput);
        // not a time: ignored with the loader's own warning (KILN003), never an error
        var (bad, badOutput, _, _) = Generate(assembly: true, own: own.Replace("\"id\"", "\"built\": \"yesterday\", \"id\""));
        Assert.True(bad == 0, badOutput);
        Assert.Contains("built must be the UTC time", badOutput);
    }
}
