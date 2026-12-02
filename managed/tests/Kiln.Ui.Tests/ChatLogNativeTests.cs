// SPDX-License-Identifier: MIT
// GitHub #44 phase 4 S4.1: Kiln.Ui's reader of kiln.ui's chat log (ChatLogNative) against a fake chat_lines slot that
// writes pages as native/services/ui/chat_log.h does (kiln_ui.h KilnUiChatLogPage / KilnUiChatLogRecord): lines,
// separators, names, drawn notices, RichLine bodies, paging from a sequence number, clear, and malformed pages refused.
using System.Buffers.Binary;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using Kiln.FakeUi;
using Xunit;

namespace Kiln.ChatLogNativeTests;

[Collection(UiSerial.Name)]
public sealed unsafe class ChatLogNativeTests : IDisposable
{
    private readonly IKilnBackend _previous;
    private static readonly List<Rec> Log = [];
    private static readonly List<(uint Op, uint Link)> Calls = [];
    private static uint _generation;
    private static int _answer;

    private sealed record Rec(uint Seq, byte Kind, byte Type, byte Flags, uint Tag1, uint Tag2, ulong Time, string Text, string Name,
                              string Drawn, byte[] Rich);

    public ChatLogNativeTests()
    {
        _previous = Backend.Current;
        FakeUiTable.Install();
        Backend.Current = new FakeUiTable.Backend();
        UiNative.ResetForTests();
        Log.Clear();
        Calls.Clear();
        _generation = 0;
        _answer = UiNative.Ok;
    }

    public void Dispose()
    {
        UiNativeChatLines.Override = null;
        Backend.Current = _previous;
        UiNative.ResetForTests();
        FakeUiTable.Free();
    }

    private static int Size(Rec r) =>
        (32 + Encoding.UTF8.GetByteCount(r.Text) + Encoding.UTF8.GetByteCount(r.Name) + Encoding.UTF8.GetByteCount(r.Drawn) + r.Rich.Length + 7) & ~7;

    // chat_log.h Store::read: as many whole records from `from` as fit after the 32-byte page
    private static void Write(Span<byte> out_, uint from)
    {
        var at = 32;
        var count = 0u;
        foreach (var r in Log.Where(r => r.Seq >= from))
        {
            var n = Size(r);
            if (n > out_.Length - at) break;
            var p = out_.Slice(at, n);
            p.Clear();
            BinaryPrimitives.WriteUInt32LittleEndian(p, r.Seq);
            p[4] = r.Kind;
            p[5] = r.Type;
            p[6] = r.Flags;
            BinaryPrimitives.WriteUInt32LittleEndian(p[8..], r.Tag1);
            BinaryPrimitives.WriteUInt32LittleEndian(p[12..], r.Tag2);
            BinaryPrimitives.WriteUInt64LittleEndian(p[16..], r.Time);
            var parts = new[] { Encoding.UTF8.GetBytes(r.Text), Encoding.UTF8.GetBytes(r.Name), Encoding.UTF8.GetBytes(r.Drawn), r.Rich };
            var q = 32;
            for (var k = 0; k < 4; k++)
            {
                BinaryPrimitives.WriteUInt16LittleEndian(p[(24 + 2 * k)..], (ushort)parts[k].Length);
                parts[k].CopyTo(p[q..]);
                q += parts[k].Length;
            }
            at += n;
            count++;
        }
        BinaryPrimitives.WriteUInt32LittleEndian(out_, 32);
        BinaryPrimitives.WriteUInt32LittleEndian(out_[4..], count);
        BinaryPrimitives.WriteUInt32LittleEndian(out_[8..], Log.Count > 0 ? Log[0].Seq : 1);
        BinaryPrimitives.WriteUInt32LittleEndian(out_[12..], Log.Count > 0 ? Log[^1].Seq + 1 : 1);
        BinaryPrimitives.WriteUInt32LittleEndian(out_[16..], _generation);
        BinaryPrimitives.WriteUInt32LittleEndian(out_[20..], 2000);
        BinaryPrimitives.WriteUInt32LittleEndian(out_[24..], (uint)(at - 32));
        BinaryPrimitives.WriteUInt32LittleEndian(out_[28..], 0);
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Slot(UiNativeChatLines.ChatLines* io)
    {
        Calls.Add((io->Operation, io->Link));
        if (_answer != UiNative.Ok) return _answer;
        if (io->Operation == ChatLogNative.OpClear)
        {
            Log.Clear();
            _generation++;
            return UiNative.Ok;
        }
        if (io->Operation != ChatLogNative.OpRead || io->Data == null || io->DataLen < 32) return UiNativeChatLines.Refused;
        Write(new Span<byte>(io->Data, (int)io->DataLen), io->Link);
        return UiNative.Ok;
    }

    private static void Fill()
    {
        Log.Add(new Rec(10, 0, 0, 2 | 1, 0, 0, 1_764_700_000_000, "hello", "Me", "", []));
        Log.Add(new Rec(11, 0, 4, 4, 0x2fec0cdf, 0, 1_764_700_001_000, "", "", " Bob joined", []));
        Log.Add(new Rec(12, 1, 0, 0, 0, 0, 0, "", "", "", []));
        Log.Add(new Rec(13, 0, 4, 16, 0, 0x80000001u, 1_764_700_002_000, "[Server] Welcome", "", "", [1, 0, 0, 0x80, 7]));
        Log.Add(new Rec(14, 0, 1, 2, 0, 0, 1_764_700_003_000, "waves", "Ünïcødé", "", []));
    }

    [Fact]
    public void A_page_reads_back_every_field()
    {
        UiNativeChatLines.Override = &Slot;
        Fill();
        var page = ChatLogNative.Read(0);
        Assert.NotNull(page);
        Assert.Equal((10u, 15u, 0u, 2000u), (page!.First, page.Next, page.Generation, page.Capacity));
        Assert.Equal((6u, 0u), Calls[0]);
        var r = page.Records;
        Assert.Equal(5, r.Count);
        Assert.True(r[0].IsOwn && r[0].HasName && r[0].Spoken && r[0].Name == "Me" && r[0].Text == "hello");
        Assert.Equal(DateTimeOffset.FromUnixTimeMilliseconds(1_764_700_000_000), r[0].Time);
        Assert.True(r[1].HasDrawn && r[1].Drawn == " Bob joined" && r[1].Tag1 == 0x2fec0cdf && !r[1].Spoken);
        Assert.True(r[2].Separator && r[2].Text == "" && !r[2].Spoken);
        Assert.Equal(new byte[] { 1, 0, 0, 0x80, 7 }, r[3].Rich);
        Assert.Equal(0x80000001u, r[3].Tag2);
        Assert.Equal("Ünïcødé", r[4].Name);
        // from a sequence number: what came since
        var since = ChatLogNative.Read(13);
        Assert.Equal(new uint[] { 13, 14 }, since!.Records.Select(x => x.Seq));
        Assert.Equal((6u, 13u), Calls[^1]);
    }

    [Fact]
    public void Read_all_pages_through_a_long_log()
    {
        UiNativeChatLines.Override = &Slot;
        for (var i = 1u; i <= 300; i++) Log.Add(new Rec(i, 0, 4, 0, 0, 0, 0, new string('x', 900), "", "", []));
        var one = ChatLogNative.Read(0);
        Assert.True(one!.Records.Count < 300);  // one 64 KiB buffer holds about 70 of these
        var all = ChatLogNative.ReadAll();
        Assert.Equal(300, all!.Records.Count);
        Assert.Equal(Enumerable.Range(1, 300).Select(i => (uint)i), all.Records.Select(x => x.Seq));
        Assert.Equal(1u, all.First);
    }

    [Fact]
    public void Clear_and_off()
    {
        UiNativeChatLines.Override = &Slot;
        Fill();
        Assert.True(ChatLogNative.Clear());
        Assert.Equal((7u, 0u), Calls[^1]);
        var page = ChatLogNative.Read(0);
        Assert.Empty(page!.Records);
        Assert.Equal(1u, page.Generation);
        _answer = UiNativeChatLines.Unavailable;  // the chat log is off
        Assert.Null(ChatLogNative.Read(0));
        Assert.False(ChatLogNative.Clear());
        UiNativeChatLines.Override = null;        // no slot
        Assert.Null(ChatLogNative.Read(0));
    }

    [Fact]
    public void Malformed_pages_are_refused()
    {
        Fill();
        var buf = new byte[4096];
        Write(buf, 0);
        Assert.NotNull(ChatLogNative.Parse(buf));
        var bad = (byte[])buf.Clone();
        BinaryPrimitives.WriteUInt32LittleEndian(bad, 40);  // another page size
        Assert.Null(ChatLogNative.Parse(bad));
        bad = (byte[])buf.Clone();
        BinaryPrimitives.WriteUInt32LittleEndian(bad.AsSpan(24), 1 << 20);  // bytes past the buffer
        Assert.Null(ChatLogNative.Parse(bad));
        bad = (byte[])buf.Clone();
        BinaryPrimitives.WriteUInt32LittleEndian(bad.AsSpan(4), 50);  // more records than the bytes hold
        Assert.Null(ChatLogNative.Parse(bad));
        bad = (byte[])buf.Clone();
        BinaryPrimitives.WriteUInt16LittleEndian(bad.AsSpan(32 + 24), 4000);  // a text past the page
        Assert.Null(ChatLogNative.Parse(bad));
        Assert.Null(ChatLogNative.Parse(new byte[10]));
    }
}
