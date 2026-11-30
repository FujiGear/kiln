// SPDX-License-Identifier: MIT
using System.Text;

namespace Kiln;

internal sealed record CommandIndexRequest(uint Id)
{
    internal static void Encode(CommandIndexRequest m, NetWriter w) => w.UInt32(m.Id);
    internal static CommandIndexRequest Decode(ref NetReader r)
    {
        var value = new CommandIndexRequest(r.UInt32());
        if (!r.End) throw new NetFormatException("command request trailing bytes");
        return value;
    }
}

internal sealed record CommandIndexArgument(string Name, string Kind, string Description, byte Flags, string Default, string[] Options);
internal sealed record CommandIndexEntry(string Name, string[] Aliases, string Description, string ModId, string ModName,
    string[] Usage, CommandIndexArgument[] Arguments);
internal sealed record CommandIndexReply(uint Id, bool Truncated, string Prefix, CommandIndexEntry[] Commands)
{
    internal static void Encode(CommandIndexReply m, NetWriter w)
    {
        // Validate and measure before writing anything, including an oversized but otherwise valid index.
        if (CommandIndexProtocol.Size(m) > CommandIndexProtocol.MaxBytes) throw new NetFormatException("command index budget");
        w.UInt32(m.Id).Byte(m.Truncated ? (byte)1 : (byte)0).String(m.Prefix).UInt16((ushort)m.Commands.Length);
        foreach (var c in m.Commands) CommandIndexProtocol.Write(c, w);
    }

    internal static CommandIndexReply Decode(ref NetReader r)
    {
        if (r.Remaining > CommandIndexProtocol.MaxBytes) throw new NetFormatException("command index budget");
        var id = r.UInt32();
        var flags = r.Byte();
        if (flags > 1) throw new NetFormatException("command index flags");
        var prefix = CommandIndexProtocol.ReadText(ref r, 8);
        var count = CommandIndexProtocol.Count(r.UInt16(), 512);
        var entries = new CommandIndexEntry[count];
        for (var i = 0; i < count; i++) entries[i] = CommandIndexProtocol.Read(ref r);
        if (!r.End) throw new NetFormatException("command index trailing bytes");
        return new(id, flags != 0, prefix, entries);
    }
}

internal static class CommandIndexProtocol
{
    internal const int MaxBytes = 64 * 1024;
    private static readonly UTF8Encoding Utf8 = new(false, true);
    internal static int Count(int count, int cap) => count <= cap ? count : throw new NetFormatException("command index count");
    internal static int TextSize(string text, int cap)
    {
        int n;
        try { n = Utf8.GetByteCount(text); }
        catch (EncoderFallbackException) { throw new NetFormatException("command index UTF-16"); }
        if (n > cap || text.Any(char.IsControl)) throw new NetFormatException("command index text");
        return n + (n < 128 ? 1 : 2);
    }
    internal static string ReadText(ref NetReader r, int cap)
    {
        // Read the byte length ourselves: NetReader.String uses replacement UTF-8 decoding.
        // Every string cap fits in two LEB128 bytes. Refuse overlong/noncanonical lengths as well as overflow.
        var first = r.Byte();
        var n = first & 0x7F;
        if ((first & 0x80) != 0)
        {
            var second = r.Byte();
            if (second is 0 or > 2) throw new NetFormatException("command index text length");
            n |= second << 7;
        }
        if (n > cap) throw new NetFormatException("command index text length");
        string text;
        try { text = Utf8.GetString(r.Raw((int)n)); }
        catch (DecoderFallbackException) { throw new NetFormatException("command index UTF-8"); }
        TextSize(text, cap);
        return text;
    }
    private static int StringsSize(string[] values, int count, int cap)
    {
        Count(values.Length, count);
        return 1 + values.Sum(s => TextSize(s, cap));
    }
    internal static int Size(CommandIndexEntry c)
    {
        Count(c.Arguments.Length, 16);
        var n = TextSize(c.Name, 48) + StringsSize(c.Aliases, 8, 48) + TextSize(c.Description, 256)
            + TextSize(c.ModId, 64) + TextSize(c.ModName, 64) + StringsSize(c.Usage, 12, 256) + 1;
        foreach (var a in c.Arguments)
        {
            if (a.Flags > 3) throw new NetFormatException("command argument flags");
            n += TextSize(a.Name, 48) + TextSize(a.Kind, 128) + TextSize(a.Description, 256) + 1
                + TextSize(a.Default, 64) + StringsSize(a.Options, 32, 48);
        }
        return n;
    }
    internal static int Size(CommandIndexReply r)
    {
        Count(r.Commands.Length, 512);
        return 7 + TextSize(r.Prefix, 8) + r.Commands.Sum(Size);
    }
    private static void Strings(string[] values, NetWriter w)
    {
        w.Byte((byte)values.Length);
        foreach (var text in values) w.String(text);
    }
    internal static void Write(CommandIndexEntry c, NetWriter w)
    {
        w.String(c.Name); Strings(c.Aliases, w);
        w.String(c.Description).String(c.ModId).String(c.ModName); Strings(c.Usage, w);
        w.Byte((byte)c.Arguments.Length);
        foreach (var a in c.Arguments)
        {
            w.String(a.Name).String(a.Kind).String(a.Description).Byte(a.Flags).String(a.Default);
            Strings(a.Options, w);
        }
    }
    private static string[] Strings(ref NetReader r, int count, int cap)
    {
        var values = new string[Count(r.Byte(), count)];
        for (var i = 0; i < values.Length; i++) values[i] = ReadText(ref r, cap);
        return values;
    }
    internal static CommandIndexEntry Read(ref NetReader r)
    {
        var name = ReadText(ref r, 48); var aliases = Strings(ref r, 8, 48);
        var description = ReadText(ref r, 256); var mod = ReadText(ref r, 64); var modName = ReadText(ref r, 64);
        var usage = Strings(ref r, 12, 256);
        var args = new CommandIndexArgument[Count(r.Byte(), 16)];
        for (var i = 0; i < args.Length; i++)
        {
            var arg = ReadText(ref r, 48); var kind = ReadText(ref r, 128); var desc = ReadText(ref r, 256);
            var flags = r.Byte();
            if (flags > 3) throw new NetFormatException("command argument flags");
            args[i] = new(arg, kind, desc, flags, ReadText(ref r, 64), Strings(ref r, 32, 48));
        }
        return new(name, aliases, description, mod, modName, usage, args);
    }

    // Mod text is untrusted. Replace controls/invalid surrogates and shorten only at scalar boundaries.
    internal static string Shorten(string? text, int cap, ref bool truncated)
    {
        text ??= "";
        var result = new StringBuilder();
        var bytes = 0;
        foreach (var rune in text.EnumerateRunes())
        {
            var safe = Rune.IsControl(rune) ? new Rune(' ') : rune;
            if (bytes + safe.Utf8SequenceLength > cap) break;
            result.Append(safe); bytes += safe.Utf8SequenceLength;
        }
        var value = result.ToString();
        truncated |= value != text;
        return value;
    }
}
