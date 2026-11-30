// SPDX-License-Identifier: MIT
// Every Dear ImGui flag value Kiln.Ui hands kiln.ui (ImGuiFlags.cs) and the public flag enums that are ImGui's values
// (UiWindowFlags, UiChildFlags, UiSelectableFlags), against the imgui.h kiln.ui is built with (native/third_party/imgui):
// kiln.ui passes them straight to ImGui, and ImGui renumbered flags between versions (1.89's NoNavInputs / NoNavFocus,
// bits 18 and 19, are 16 and 17 since 1.90; 18 is UnsavedDocument). Also what a window the player only looks at gets.
using System.Runtime.CompilerServices;
using System.Text.RegularExpressions;
using Xunit;

namespace Kiln.ImGuiFlagsTests;

public sealed class ImGuiFlagsTests
{
    private static string RepoRoot([CallerFilePath] string source = "")
    {
        var d = Path.GetDirectoryName(source);
        while (d is not null && !File.Exists(Path.Combine(d, "VERSION"))) d = Path.GetDirectoryName(d);
        return d ?? throw new InvalidOperationException("no repository above " + source);
    }

    // ImGuiXxxFlags_Name = <expr>, from imgui.h: "1 << n", a number, or names of the same enum joined by '|'
    private static readonly Lazy<Dictionary<string, long>> Header = new(() =>
    {
        var path = Path.Combine(RepoRoot(), "native", "third_party", "imgui", "imgui.h");
        var values = new Dictionary<string, long>(StringComparer.Ordinal);
        var line = new Regex(@"^\s*(ImGui\w+Flags_\w+)\s*=\s*([^,/]+?)\s*,", RegexOptions.Compiled);
        foreach (var l in File.ReadLines(path))
        {
            var m = line.Match(l);
            if (!m.Success) continue;
            long v = 0;
            var ok = true;
            foreach (var part in m.Groups[2].Value.Split('|', StringSplitOptions.TrimEntries))
            {
                var shift = Regex.Match(part, @"^\(?\s*1\s*<<\s*(\d+)\s*\)?$");
                if (shift.Success) v |= 1L << int.Parse(shift.Groups[1].Value);
                else if (long.TryParse(part, out var n)) v |= n;
                else if (values.TryGetValue(part, out var named)) v |= named;
                else ok = false;
            }
            if (ok) values[m.Groups[1].Value] = v;
        }
        return values;
    });

    private static uint H(string name) =>
        Header.Value.TryGetValue(name, out var v) ? (uint)v : throw new KeyNotFoundException(name + " is not in imgui.h");

    [Fact]
    public void The_header_is_imgui_1_93_as_kiln_ui_is_built()
    {
        var path = Path.Combine(RepoRoot(), "native", "third_party", "imgui", "imgui.h");
        Assert.Contains("#define IMGUI_VERSION       \"1.93", File.ReadAllText(path));
        Assert.True(Header.Value.Count > 100);
    }

    [Fact]
    public void Kiln_uis_window_table_tree_and_input_flags_are_the_headers()
    {
        Assert.Equal(H("ImGuiWindowFlags_NoTitleBar"), ImGuiFlags.NoTitleBar);
        Assert.Equal(H("ImGuiWindowFlags_NoResize"), ImGuiFlags.NoResize);
        Assert.Equal(H("ImGuiWindowFlags_NoMove"), ImGuiFlags.NoMove);
        Assert.Equal(H("ImGuiWindowFlags_NoScrollbar"), ImGuiFlags.NoScrollbar);
        Assert.Equal(H("ImGuiWindowFlags_NoScrollWithMouse"), ImGuiFlags.NoScrollWithMouse);
        Assert.Equal(H("ImGuiWindowFlags_NoCollapse"), ImGuiFlags.NoCollapse);
        Assert.Equal(H("ImGuiWindowFlags_AlwaysAutoResize"), ImGuiFlags.AlwaysAutoResize);
        Assert.Equal(H("ImGuiWindowFlags_NoBackground"), ImGuiFlags.NoBackground);
        Assert.Equal(H("ImGuiWindowFlags_NoSavedSettings"), ImGuiFlags.NoSavedSettings);
        Assert.Equal(H("ImGuiWindowFlags_NoMouseInputs"), ImGuiFlags.NoMouseInputs);
        Assert.Equal(H("ImGuiWindowFlags_NoFocusOnAppearing"), ImGuiFlags.NoFocusOnAppearing);
        Assert.Equal(H("ImGuiWindowFlags_NoBringToFrontOnFocus"), ImGuiFlags.NoBringToFrontOnFocus);
        Assert.Equal(H("ImGuiWindowFlags_AlwaysVerticalScrollbar"), ImGuiFlags.AlwaysVerticalScrollbar);
        Assert.Equal(H("ImGuiWindowFlags_NoNavInputs"), ImGuiFlags.NoNavInputs);
        Assert.Equal(H("ImGuiWindowFlags_NoNavFocus"), ImGuiFlags.NoNavFocus);
        Assert.Equal(H("ImGuiWindowFlags_UnsavedDocument"), ImGuiFlags.UnsavedDocument);
        Assert.Equal(H("ImGuiWindowFlags_NoNav"), ImGuiFlags.NoNav);
        Assert.Equal(H("ImGuiWindowFlags_NoInputs"), ImGuiFlags.NoInputs);
        Assert.Equal(H("ImGuiTableFlags_Resizable"), ImGuiFlags.TableResizable);
        Assert.Equal(H("ImGuiTableFlags_RowBg"), ImGuiFlags.TableRowBg);
        Assert.Equal(H("ImGuiTableFlags_BordersInnerH"), ImGuiFlags.TableBordersInnerH);
        Assert.Equal(H("ImGuiTreeNodeFlags_DefaultOpen"), ImGuiFlags.TreeDefaultOpen);
        Assert.Equal(H("ImGuiInputTextFlags_ReadOnly"), ImGuiFlags.InputReadOnly);
        // the old numbers are what they are now: no Kiln window asks for the unsaved bullet or an unused bit
        Assert.Equal(0u, ImGuiFlags.NoInputs & (H("ImGuiWindowFlags_UnsavedDocument") | (1u << 19)));
        // kiln_ui.h's KILN_UI_WINDOW_NO_INPUTS (static_assert'ed against ImGui in draw_slots.h) is the same value
        var abi = File.ReadAllText(Path.Combine(RepoRoot(), "native", "core", "abi", "services", "kiln_ui.h"));
        Assert.Contains("KILN_UI_WINDOW_NO_INPUTS = (1 << 9) | (1 << 16) | (1 << 17)", abi);
        Assert.Equal((1u << 9) | (1u << 16) | (1u << 17), ImGuiFlags.NoInputs);
    }

    [Fact]
    public void The_public_flag_enums_are_imguis_values()
    {
        Assert.Equal(H("ImGuiChildFlags_Borders"), (uint)UiChildFlags.Border);
        Assert.Equal(H("ImGuiChildFlags_AlwaysUseWindowPadding"), (uint)UiChildFlags.Padding);
        Assert.Equal(H("ImGuiChildFlags_AutoResizeY"), (uint)UiChildFlags.AutoHeight);
        Assert.Equal(H("ImGuiChildFlags_FrameStyle"), (uint)UiChildFlags.FrameStyle);
        Assert.Equal(H("ImGuiChildFlags_NavFlattened"), (uint)UiChildFlags.NavFlattened);
        Assert.Equal(H("ImGuiWindowFlags_NoScrollbar"), (uint)UiWindowFlags.NoScrollbar);
        Assert.Equal(H("ImGuiWindowFlags_NoScrollWithMouse"), (uint)UiWindowFlags.NoScrollWithMouse);
        Assert.Equal(H("ImGuiWindowFlags_NoBackground"), (uint)UiWindowFlags.NoBackground);
        Assert.Equal(H("ImGuiWindowFlags_AlwaysVerticalScrollbar"), (uint)UiWindowFlags.AlwaysVerticalScrollbar);
        Assert.Equal(H("ImGuiSelectableFlags_SpanAllColumns"), (uint)UiSelectableFlags.SpanAllColumns);
        Assert.Equal(H("ImGuiSelectableFlags_AllowDoubleClick"), (uint)UiSelectableFlags.AllowDoubleClick);
        Assert.Equal(H("ImGuiSelectableFlags_Disabled"), (uint)UiSelectableFlags.Disabled);
        Assert.Equal(H("ImGuiSelectableFlags_AllowOverlap"), (uint)UiSelectableFlags.AllowOverlap);
        Assert.Equal(H("ImGuiSelectableFlags_Highlight"), (uint)UiSelectableFlags.Highlight);
        // every member is covered above (a new one needs its line here)
        Assert.Equal(6, Enum.GetValues<UiChildFlags>().Length);
        Assert.Equal(5, Enum.GetValues<UiWindowFlags>().Length);
        Assert.Equal(6, Enum.GetValues<UiSelectableFlags>().Length);
    }

    [Fact]
    public void No_ui_source_writes_an_imgui_window_flag_bit_number_of_its_own()
    {
        // the call sites name ImGuiFlags' constants; a bare "(1u << 18)" or "(1u << 19)" in a window flag is the 1.89 numbering
        var dir = Path.Combine(RepoRoot(), "managed", "services", "Kiln.Ui");
        var bad = new List<string>();
        foreach (var f in Directory.EnumerateFiles(dir, "*.cs"))
        {
            if (Path.GetFileName(f) == "ImGuiFlags.cs") continue;
            var n = 0;
            foreach (var l in File.ReadLines(f))
            {
                n++;
                if (Regex.IsMatch(l, @"\(1u << 1[89]\)") || Regex.IsMatch(l, @"[Ff]lags\s*\|?=.*\(1u << \d+\)")) bad.Add($"{Path.GetFileName(f)}:{n}: {l.Trim()}");
            }
        }
        Assert.Empty(bad);
    }
}
