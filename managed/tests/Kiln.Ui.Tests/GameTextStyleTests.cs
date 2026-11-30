// SPDX-License-Identifier: MIT
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using Kiln.FakeUi;
using Xunit;

namespace Kiln.Ui.Tests;

// The fixture uses the native header's offsets, independently of the new managed tail's layout.
[Collection(UiSerial.Name)]
public sealed unsafe class GameTextStyleTests : IDisposable
{
    private readonly IKilnBackend _previous = Backend.Current;
    private static RenderNative.Table* _table;
    private static readonly List<(uint Style, float X, float Y, byte[] Text, float Size, uint Flags)> StyledCalls = [];
    private static readonly List<(float X, float Y, uint Color, float Size, uint Flags, string Text)> PlainCalls = [];
    private readonly RenderDraw _draw = new();

    public GameTextStyleTests() => Install();

    private void Install(uint size = 160, bool slot = true, bool present = true)
    {
        _draw.End();
        if (_table != null) NativeMemory.Free(_table);
        _table = (RenderNative.Table*)NativeMemory.AllocZeroed(size);
        _table->Header = new ServiceHeader { Size = size, Version = 4 };
        _table->GetStatus = &Status;
        _table->Text = &Plain;
        if (size >= 160 && slot)
            *(delegate* unmanaged[Cdecl]<uint, float, float, byte*, float, uint, int>*)((byte*)_table + 152) = &Styled;
        StyledCalls.Clear();
        PlainCalls.Clear();
        Backend.Current = new TextBackend(present);
        RenderNative.ResetForTests();
        UiNative.ResetForTests();
        Capabilities.Reset();
        _draw.Begin();
    }

    public void Dispose()
    {
        _draw.End();
        Backend.Current = _previous;
        RenderNative.ResetForTests();
        UiNative.ResetForTests();
        Capabilities.Reset();
        NativeMemory.Free(_table);
        _table = null;
        StyledCalls.Clear();
        PlainCalls.Clear();
    }

    private sealed class TextBackend(bool present) : IKilnBackend
    {
        public string Version => "test";
        public bool IsTickThread => true;
        public bool HasFeature(string name) => false;
        public void Log(ulong owner, LogLevel level, string text) { }
        public nint Service(string name, uint minVersion) => present && name == "kiln.render" ? (nint)_table : 0;
        public ulong OwnerCreate(string id) => 99;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Status(RenderNative.Status* status) => 3;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void Plain(float x, float y, uint color, float size, uint flags, NativeStr text) =>
        PlainCalls.Add((x, y, color, size, flags, Encoding.UTF8.GetString(text.Ptr, (int)text.Len)));

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Styled(uint style, float x, float y, byte* text, float size, uint flags)
    {
        var length = 0;
        while (length < 8192 && text[length] != 0) length++;
        StyledCalls.Add((style, x, y, new ReadOnlySpan<byte>(text, length + 1).ToArray(), size, flags));
        return 0;
    }

    // Reflection lets the red-first tests execute before the additive public API exists. It also checks the exact signature.
    private static Type StyleType => Assert.IsAssignableFrom<Type>(typeof(RenderDraw).Assembly.GetType("Kiln.GameTextStyle"));
    private static MethodInfo TextMethod => Assert.IsAssignableFrom<MethodInfo>(typeof(RenderDraw).GetMethod("GameText",
        [typeof(float), typeof(float), typeof(string), StyleType, typeof(float), typeof(TextAlign)]));
    private void Text(string text, uint style = 1, float size = 0, TextAlign align = TextAlign.Left) =>
        TextMethod.Invoke(_draw, [12f, 34f, text, Enum.ToObject(StyleType, style), size, align]);

    [Fact]
    public void Public_styles_match_native_ids_and_optional_defaults()
    {
        var type = StyleType;
        Assert.Equal(typeof(uint), Enum.GetUnderlyingType(type));
        // the game's styles 0..8, then Kiln's game-look type scale 32..44 (kiln.ui.theme, KILN_TEXT_STYLE_UI_*)
        Assert.Equal(new[] { "None", "PlayerName", "MapPlayerName", "MapLabel", "PlaceName", "BossName", "Title", "Notice", "Hint",
            "UiScreenTitle", "UiWindowTitle", "UiSubsection", "UiListName", "UiBody", "UiControl", "UiSecondary", "UiCaption", "UiMark",
            "UiTab", "UiButton", "UiKeycap", "UiPlaceholder" }, Enum.GetNames(type));
        Assert.Equal(Enumerable.Range(0, 9).Concat(Enumerable.Range(32, 13)).Select(i => (uint)i),
            Enum.GetValues(type).Cast<object>().Select(Convert.ToUInt32));
        var parameters = TextMethod.GetParameters();
        Assert.Equal(0f, parameters[4].DefaultValue);
        Assert.Equal(TextAlign.Left, parameters[5].DefaultValue);
    }

    [Fact]
    public void Managed_tail_has_the_native_size_and_offset()
    {
        var type = Assert.IsAssignableFrom<Type>(typeof(RenderDraw).Assembly.GetType("Kiln.RenderNative+TableV4"));
        Assert.Equal(160, Marshal.SizeOf(type));
        Assert.Equal((nint)152, Marshal.OffsetOf(type, "TextStyled"));
    }

    [Theory]
    [InlineData(1u)]
    [InlineData(2u)]
    [InlineData(3u)]
    [InlineData(4u)]
    [InlineData(5u)]
    [InlineData(6u)]
    [InlineData(7u)]
    [InlineData(8u)]
    public void Each_style_calls_the_native_tail(uint style)
    {
        Text("Jäger 火 🔥", style, 27.5f);
        var call = Assert.Single(StyledCalls);
        Assert.Equal(style, call.Style);
        Assert.Equal(12f, call.X);
        Assert.Equal(34f, call.Y);
        Assert.Equal(27.5f, call.Size); // UI units are forwarded unchanged, not multiplied by DPI.
        Assert.Equal(0u, call.Flags);
        Assert.Equal(Encoding.UTF8.GetBytes("Jäger 火 🔥\0"), call.Text);
        Assert.Empty(PlainCalls);
    }

    [Theory]
    [InlineData(TextAlign.Left, 0u)]
    [InlineData(TextAlign.Center, 4u)]
    [InlineData(TextAlign.Right, 16u)]
    public void Alignment_uses_only_the_native_alignment_bits(TextAlign align, uint flags)
    {
        Text("Title", 6, align: align);
        var call = Assert.Single(StyledCalls);
        Assert.Equal(flags, call.Flags);
        Assert.Equal(0f, call.Size);
    }

    [Fact]
    public void Reused_utf8_buffers_do_not_leak_a_previous_suffix()
    {
        Text(new string('é', 1000));
        for (var i = 0; i < 16; i++) Text("短");
        Assert.Equal(17, StyledCalls.Count);
        Assert.All(StyledCalls.Skip(1), call => Assert.Equal(Encoding.UTF8.GetBytes("短\0"), call.Text));
    }

    [Theory]
    [InlineData(112u)]
    [InlineData(152u)]
    [InlineData(159u)]
    public void An_older_or_partial_table_falls_back_to_existing_text(uint size)
    {
        Install(size);
        Text("Fallback", 6, 24, TextAlign.Right);
        Assert.Equal((12f, 34f, Color.White.Rgba, 24f, 17u, "Fallback"), Assert.Single(PlainCalls));
        Assert.Empty(StyledCalls);
    }

    [Fact]
    public void Header_size_guards_a_nonnull_pointer_beyond_the_advertised_table()
    {
        _table->Header.Size = 152;
        Text("Old header", 6);
        Assert.Single(PlainCalls);
        Assert.Empty(StyledCalls);
    }

    [Fact]
    public void None_uses_existing_text_even_with_the_new_tail()
    {
        Text("Plain", 0, 19, TextAlign.Center);
        Assert.Equal((12f, 34f, Color.White.Rgba, 19f, 5u, "Plain"), Assert.Single(PlainCalls));
        Assert.Empty(StyledCalls);
    }

    [Fact]
    public void A_null_tail_falls_back_to_existing_text()
    {
        Install(slot: false);
        Text("No slot");
        Assert.Single(PlainCalls);
        Assert.Empty(StyledCalls);
    }

    [Theory]
    [InlineData(152u, true, true, false)]
    [InlineData(159u, true, true, false)]
    [InlineData(160u, false, true, false)]
    [InlineData(160u, true, false, false)]
    [InlineData(160u, true, true, true)]
    public void Capability_is_available_only_with_the_tail(uint size, bool slot, bool present, bool expected)
    {
        Install(size, slot, present);
        UiCaps.Rows.Refresh();
        Assert.Equal(expected, Capabilities.Is("ui.text_styles"));
        Assert.Equal(expected ? CapabilityReason.None : present ? CapabilityReason.ServiceOlder : CapabilityReason.ServiceMissing,
            Capabilities.Get("ui.text_styles").Reason);
    }

    [Fact]
    public void Empty_text_and_calls_outside_the_frame_or_on_another_thread_do_nothing()
    {
        Text("");
        Text(null!);
        var worker = new Thread(() => Text("Wrong thread"));
        worker.Start();
        worker.Join();
        _draw.End();
        Text("After frame");
        Assert.Empty(StyledCalls);
        Assert.Empty(PlainCalls);
    }
}
