// SPDX-License-Identifier: MIT
// The Gate (0.2.0-dev.32 round 3, DESIGN 3.3): a mod's generation from its kiln.mod.json. 0 = built before the Gate: its
// relative ops keep a game-value base, so its numbers stay what they were (owner decision D5: BigStacks x4 on 250 = 1000);
// 1 = built for the Gate: its ops stack on the value beneath (8000 over a pack of 2000). Kiln.Host writes it into the stage's
// order rows ("gate": 1), so kiln.content's stage, its packs and the Gate's owner table agree.
//
// The first signal that answers decides:
//   1. "gate": 0 | 1 as written (Kiln.Sdk writes 1 for every build with the Gate's SDK; an author may write it by hand);
//   2. "kilnBuild": {"api"} >= SwitchApi;
//   3. a mod of data only (no entryAssembly) whose apiVersion's lower bound >= SwitchApi;
//   4. else 0.
// The same rules: kiln.content's native/services/content/registry/stage_generation.h (the folder-order fallback) and
// kiln-manage's manifest.rs (gate_generation); all three run native/services/content/tests/gate_generation_cases.json.
namespace Kiln.Host;

internal static class GateGeneration
{
    /// <summary>The mod API version of the release that ships the Gate (work-f4 sets it at release: this,
    /// stage_generation.h kSwitchApi, manifest.rs GATE_SWITCH_API and gate_generation_cases.json in one change).</summary>
    public const string SwitchApi = "0.2.33";

    /// <summary>The mod's generation: 0 or 1.</summary>
    public static int Of(Manifest m)
    {
        if (m.Gate is { } g) return g;
        if (m.BuiltWith?.Api is { } api && Parse(api) is { } v && AtLeastSwitch(v)) return 1;
        if (!m.HasCode && Floor(m.ApiVersion) is { } f && AtLeastSwitch(f)) return 1;
        return 0;
    }

    /// <summary>A version as the rules compare it: major.minor.patch, a pre-release below its release; wildcards read 0.</summary>
    internal readonly record struct Ver(ulong Major, ulong Minor, ulong Patch, bool Pre) : IComparable<Ver>
    {
        public int CompareTo(Ver o)
        {
            if (Major != o.Major) return Major.CompareTo(o.Major);
            if (Minor != o.Minor) return Minor.CompareTo(o.Minor);
            if (Patch != o.Patch) return Patch.CompareTo(o.Patch);
            return Pre == o.Pre ? 0 : Pre ? -1 : 1;
        }
    }

    internal static bool AtLeastSwitch(Ver v) => v.CompareTo(Parse(SwitchApi)!.Value) >= 0;

    /// <summary>stage_generation.h parse_ver: <c>1</c>, <c>1.2</c>, <c>1.2.3</c>, wildcard parts, <c>-pre</c>, <c>+build</c>; null when
    /// it is not one. The text is trimmed first (string.Trim), as SemVersion.TryParse trims it (Codex R4-08: <c>&gt;=\u00a00.2.33</c>).</summary>
    internal static Ver? Parse(string text)
    {
        var s = text.Trim();
        var plus = s.IndexOf('+');
        if (plus >= 0) s = s[..plus];
        var pre = false;
        var dash = s.IndexOf('-');
        if (dash >= 0)
        {
            if (dash + 1 >= s.Length) return null;
            pre = true;
            s = s[..dash];
        }
        var parts = new ulong[3];
        var at = 0;
        for (var i = 0; i < 3; i++)
        {
            var dot = s.IndexOf('.', at);
            var p = dot < 0 ? s[at..] : s[at..dot];
            if (p is "x" or "X" or "*") return new Ver(parts[0], parts[1], parts[2], pre);
            if (p.Length == 0 || p.Length > 9 || !p.All(char.IsAsciiDigit)) return null;
            parts[i] = ulong.Parse(p, System.Globalization.CultureInfo.InvariantCulture);
            if (dot < 0) return new Ver(parts[0], parts[1], parts[2], pre);
            at = dot + 1;
            if (i == 2) return null;
        }
        return new Ver(parts[0], parts[1], parts[2], pre);
    }

    private static readonly string[] Ops = [">=", "<=", ">", "<", "=", "^", "~"];

    /// <summary>stage_generation.h range_floor: the lowest version a range admits, by its text (bare versions, comparators,
    /// ^ ~ =, hyphen ranges, wildcards, Maven intervals, || alternatives): the smallest over the alternatives of the largest
    /// lower bound in each; an exclusive lower bound counts as its version. Each alternative and each version is trimmed as
    /// VersionRange.TryParse trims it (string.Trim: Unicode whitespace too). Null: not a range these rules read.</summary>
    internal static Ver? Floor(string text)
    {
        Ver? floor = null;
        foreach (var raw in text.Split("||"))
        {
            var alt = raw.Trim();
            if (alt.Length == 0) return null;
            var lo = new Ver(0, 0, 0, false);
            if (alt[0] is '[' or '(')
            {
                Ver? low = null;
                var at = 0;
                while (at < alt.Length)
                {
                    if (alt[at] is ' ' or ',') { at++; continue; }
                    if (alt[at] is not ('[' or '(')) return null;
                    var close = alt.IndexOfAny([']', ')'], at);
                    if (close < 0) return null;
                    var inner = alt[(at + 1)..close];
                    var comma = inner.IndexOf(',');
                    var a = (comma < 0 ? inner : inner[..comma]).Trim();
                    var v = new Ver(0, 0, 0, false);
                    if (a.Length > 0)
                    {
                        if (Parse(a) is not { } p) return null;
                        v = p;
                    }
                    if (low is null || v.CompareTo(low.Value) < 0) low = v;
                    at = close + 1;
                }
                if (low is null) return null;
                lo = low.Value;
            }
            else if (alt != "*")
            {
                var tokens = alt.Split([' ', ',', '\t'], StringSplitOptions.RemoveEmptyEntries).ToList();
                for (var i = 0; i + 1 < tokens.Count; i++)
                    if (Ops.Contains(tokens[i]))
                    {
                        tokens[i] += tokens[i + 1];
                        tokens.RemoveAt(i + 1);
                    }
                for (var i = 0; i < tokens.Count; i++)
                {
                    var t = tokens[i];
                    if (i + 2 < tokens.Count && tokens[i + 1] == "-")
                    {
                        if (Parse(t) is not { } h || Parse(tokens[i + 2]) is null) return null;
                        if (lo.CompareTo(h) < 0) lo = h;
                        i += 2;
                        continue;
                    }
                    var op = Ops.FirstOrDefault(o => t.StartsWith(o, StringComparison.Ordinal)) ?? "";
                    var ver = t[op.Length..];
                    if (ver == "*" && op.Length == 0) continue;
                    if (Parse(ver) is not { } p) return null;
                    if (op is "<" or "<=") continue;
                    if (lo.CompareTo(p) < 0) lo = p;
                }
            }
            if (floor is null || lo.CompareTo(floor.Value) < 0) floor = lo;
        }
        return floor;
    }
}
