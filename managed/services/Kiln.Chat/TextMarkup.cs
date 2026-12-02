// SPDX-License-Identifier: MIT
// ChatText.Parse / TryParse (a MiniMessage-like subset), ChatText.Legacy (& codes) and ChatText.ToMarkup. The grammar is in ChatText.Parse's
// documentation and docs/kiln/services/chat.md "Rich text".
using System.Globalization;
using System.Text;

namespace Kiln;

internal static class TextMarkup
{
    private sealed class Frame(string name, ChatTextStyle style, ClickAction? click, ChatText? hover)
    {
        public readonly string Name = name;  // "", "color", "bold", "italic", "underlined", "strikethrough", "click", "hover"
        public readonly ChatTextStyle Style = style;
        public readonly ClickAction? Click = click;
        public readonly ChatText? Hover = hover;
        public readonly List<ChatText> Children = [];
    }

    private sealed class ParseError(string message) : Exception(message);

    internal static bool TryParse(string markup, out ChatText text, out string? error) => TryParse(markup, 0, out text, out error);

    private static bool TryParse(string markup, int nesting, out ChatText text, out string? error)
    {
        text = ChatText.Empty;
        error = null;
        try
        {
            text = ParseOrThrow(markup, nesting);
            return true;
        }
        catch (ParseError e)
        {
            error = e.Message;
            return false;
        }
        catch (ArgumentException e)
        {
            // a limit of the model (depth, pieces, bytes, actions)
            error = e.Message;
            return false;
        }
    }

    private static ChatText ParseOrThrow(string s, int nesting)
    {
        var stack = new List<Frame> { new("", default, null, null) };
        var buf = new StringBuilder();
        var bufStart = 0;
        var i = 0;

        void Flush()
        {
            if (buf.Length == 0) return;
            try { stack[^1].Children.Add(ChatText.Of(buf.ToString())); }
            catch (ArgumentException e) { throw new ParseError($"{e.Message} (text at {bufStart})"); }
            buf.Clear();
        }

        void Pop()
        {
            var f = stack[^1];
            stack.RemoveAt(stack.Count - 1);
            try { stack[^1].Children.Add(ChatText.Node(f.Style, f.Click, f.Hover, f.Children)); }
            catch (ArgumentException e) { throw new ParseError($"{e.Message} (at {i})"); }
        }

        while (i < s.Length)
        {
            var c = s[i];
            if (c == '\\' && i + 1 < s.Length && s[i + 1] is '<' or '\\')
            {
                if (buf.Length == 0) bufStart = i;
                buf.Append(s[i + 1]);
                i += 2;
                continue;
            }
            if (c == '<' && i + 1 < s.Length && (char.IsAsciiLetter(s[i + 1]) || s[i + 1] is '#' or '/'))
            {
                var end = TagEnd(s, i);
                if (end < 0) throw new ParseError($"tag at {i} has no '>'");
                Flush();
                try { Tag(s, i, end, stack, nesting, Pop); }
                catch (ArgumentException e) { throw new ParseError($"{e.Message} (tag at {i})"); }
                i = end + 1;
                continue;
            }
            if (buf.Length == 0) bufStart = i;
            buf.Append(c);
            i++;
        }
        Flush();
        while (stack.Count > 1) Pop();
        var root = stack[0].Children;
        try
        {
            return root.Count switch
            {
                0 => ChatText.Empty,
                1 => root[0],
                _ => ChatText.Node(default, null, null, root),
            };
        }
        catch (ArgumentException e) { throw new ParseError($"{e.Message} (at {i})"); }
    }

    // The '>' that ends the tag starting at `start`, skipping quoted arguments; -1 when none.
    private static int TagEnd(string s, int start)
    {
        char quote = '\0';
        for (var i = start + 1; i < s.Length; i++)
        {
            var c = s[i];
            if (quote != '\0')
            {
                if (c == '\\' && i + 1 < s.Length) i++;
                else if (c == quote) quote = '\0';
            }
            else if (c is '\'' or '"') quote = c;
            else if (c == '>') return i;
            else if (c == '<') return -1;
        }
        return -1;
    }

    // name and arguments of a tag body: `click:run:'/tp 1 2'` -> ["click", "run", "/tp 1 2"]
    private static List<string> Split(string body, int at)
    {
        var parts = new List<string>();
        var sb = new StringBuilder();
        for (var i = 0; i < body.Length; i++)
        {
            var c = body[i];
            if (c is '\'' or '"' && sb.Length == 0)
            {
                var q = c;
                var closed = false;
                for (i++; i < body.Length; i++)
                {
                    if (body[i] == '\\' && i + 1 < body.Length) { sb.Append(body[++i]); continue; }
                    if (body[i] == q) { closed = true; break; }
                    sb.Append(body[i]);
                }
                if (!closed) throw new ParseError($"unclosed quote in the tag at {at}");
                if (i + 1 < body.Length && body[i + 1] != ':') throw new ParseError($"text after a quoted argument in the tag at {at}");
                continue;
            }
            if (c == ':')
            {
                parts.Add(sb.ToString());
                sb.Clear();
                continue;
            }
            sb.Append(c);
        }
        parts.Add(sb.ToString());
        return parts;
    }

    private static void Tag(string s, int start, int end, List<Frame> stack, int nesting, Action pop)
    {
        var body = s[(start + 1)..end];
        var closing = body.StartsWith('/');
        if (closing) body = body[1..];
        var selfClosing = !closing && body.EndsWith('/');
        if (selfClosing) body = body[..^1];
        var parts = Split(body, start);
        var name = parts[0].Trim().ToLowerInvariant();
        var args = parts.Skip(1).ToList();
        var top = stack[^1];

        if (closing)
        {
            var want = Canonical(name);
            if (want is null) throw new ParseError($"unknown closing tag </{name}> at {start}");
            if (want == "reset") throw new ParseError($"</reset> at {start}: reset has no closing tag");
            var k = stack.FindLastIndex(f => f.Name == want);
            if (k <= 0) throw new ParseError($"</{name}> at {start} closes no open tag");
            while (stack.Count > k) pop();
            return;
        }

        switch (Canonical(name))
        {
            case "reset":
                while (stack.Count > 1) pop();
                return;
            case "bold": Open(stack, "bold", StyleOf(stack) with { Bold = true }, selfClosing); return;
            case "italic": Open(stack, "italic", StyleOf(stack) with { Italic = true }, selfClosing); return;
            case "underlined": Open(stack, "underlined", StyleOf(stack) with { Underline = true }, selfClosing); return;
            case "strikethrough": Open(stack, "strikethrough", StyleOf(stack) with { Strikethrough = true }, selfClosing); return;
            case "color":
            {
                var value = name is "color" or "colour" or "c" ? (args.Count == 1 ? args[0] : null) : name;
                if (value is null || !TextColor.TryParse(value, out var color))
                    throw new ParseError($"<{body}> at {start}: not a colour (a name such as red, or #rrggbb)");
                Open(stack, "color", StyleOf(stack) with { Color = color }, selfClosing);
                return;
            }
            case "click":
            {
                if (args.Count < 2) throw new ParseError($"<{body}> at {start}: click:<run|suggest|copy|url>:'value'");
                var value = string.Join(':', args.Skip(1));
                ClickAction action;
                try
                {
                    action = args[0].ToLowerInvariant() switch
                    {
                        "run" or "run_command" => ClickAction.Run(value),
                        "suggest" or "suggest_command" => ClickAction.Suggest(value),
                        "copy" or "copy_to_clipboard" => ClickAction.Copy(value),
                        "url" or "open_url" => ClickAction.OpenUrl(value),
                        _ => throw new ParseError($"<click:{args[0]}> at {start}: the kinds are run, suggest, copy and url"),
                    };
                }
                catch (ArgumentException e)
                {
                    throw new ParseError($"<click:{args[0]}> at {start}: {e.Message}");
                }
                stack.Add(new Frame("click", default, action, null));
                if (selfClosing) throw new ParseError($"<click/> at {start} has no text");
                return;
            }
            case "hover":
            {
                var rest = args.Count > 0 && args[0].Equals("show_text", StringComparison.OrdinalIgnoreCase) ? args.Skip(1) : args;
                var value = string.Join(':', rest);
                if (value.Length == 0) throw new ParseError($"<hover> at {start}: hover:'text'");
                if (nesting > 0) throw new ParseError($"<hover> at {start}: no hover inside hover text");
                if (!TryParse(value, nesting + 1, out var hover, out var why)) throw new ParseError($"<hover> at {start}: {why}");
                if (TextLimits.Utf8Length(hover.Plain) > TextLimits.HoverBytes)
                    throw new ParseError($"<hover> at {start}: hover text is at most {TextLimits.HoverBytes} UTF-8 bytes");
                stack.Add(new Frame("hover", default, null, hover));
                if (selfClosing) throw new ParseError($"<hover/> at {start} has no text");
                return;
            }
            case "item":
            {
                if (args.Count != 1 || !TryItem(args[0], out var item)) throw new ParseError($"<{body}> at {start}: item:<id> (a number or 0x hex)");
                top.Children.Add(ChatText.Item(item));
                return;
            }
            case "key":
            {
                if (args.Count != 1 || !ChatText.IsName(args[0], 64, "._-")) throw new ParseError($"<{body}> at {start}: key:<binding id>");
                top.Children.Add(ChatText.Key(args[0]));
                return;
            }
            case "img":
            {
                if (args.Count != 1 || !ChatText.IsName(args[0], 48, "_") || args[0].Any(char.IsUpper))
                    throw new ParseError($"<{body}> at {start}: img:<name> (lower-case letters, digits, _)");
                top.Children.Add(ChatText.Image(args[0]));
                return;
            }
            default:
                throw new ParseError($"unknown tag <{name}> at {start} (write \\< for a literal '<')");
        }
    }

    private static void Open(List<Frame> stack, string name, ChatTextStyle style, bool selfClosing)
    {
        if (selfClosing) return;  // <b/>: nothing to style
        // the frame's own style holds what it sets; the parent's is inherited when the line is drawn
        stack.Add(new Frame(name, Diff(StyleOf(stack), style), null, null));
    }

    // the style in effect at the top of the stack (what the open tags set, outer to inner)
    private static ChatTextStyle StyleOf(List<Frame> stack)
    {
        var s = default(ChatTextStyle);
        foreach (var f in stack)
        {
            s = new ChatTextStyle(f.Style.Color.IsInherit ? s.Color : f.Style.Color, s.Bold || f.Style.Bold, s.Italic || f.Style.Italic,
                s.Underline || f.Style.Underline, s.Strikethrough || f.Style.Strikethrough);
        }
        return s;
    }

    private static ChatTextStyle Diff(ChatTextStyle inherited, ChatTextStyle wanted) =>
        new(wanted.Color == inherited.Color ? TextColor.Inherit : wanted.Color, wanted.Bold && !inherited.Bold,
            wanted.Italic && !inherited.Italic, wanted.Underline && !inherited.Underline, wanted.Strikethrough && !inherited.Strikethrough);

    private static string? Canonical(string name) => name switch
    {
        "b" or "bold" => "bold",
        "i" or "em" or "italic" => "italic",
        "u" or "underlined" or "underline" => "underlined",
        "s" or "st" or "strikethrough" => "strikethrough",
        "reset" => "reset",
        "click" => "click",
        "hover" => "hover",
        "item" => "item",
        "key" => "key",
        "img" => "img",
        "color" or "colour" or "c" => "color",
        _ when TextColor.TryParse(name, out _) => "color",
        _ => null,
    };

    private static bool TryItem(string s, out ItemId item)
    {
        item = default;
        s = s.Trim();
        uint v;
        var ok = s.StartsWith("0x", StringComparison.OrdinalIgnoreCase)
            ? uint.TryParse(s.AsSpan(2), NumberStyles.HexNumber, CultureInfo.InvariantCulture, out v)
            : uint.TryParse(s, NumberStyles.None, CultureInfo.InvariantCulture, out v);
        if (!ok || v == 0) return false;
        item = new ItemId(v);
        return true;
    }

    // ---- & codes ----

    internal static ChatText Legacy(string s)
    {
        var pieces = new List<ChatText>();
        var style = default(ChatTextStyle);
        var buf = new StringBuilder();

        void Flush()
        {
            if (buf.Length == 0) return;
            pieces.Add(ChatText.Of(buf.ToString()).With(style));
            buf.Clear();
        }

        for (var i = 0; i < s.Length; i++)
        {
            var c = s[i];
            if (c != '&' || i + 1 >= s.Length)
            {
                buf.Append(c);
                continue;
            }
            var code = char.ToLowerInvariant(s[i + 1]);
            if (code == '&')
            {
                buf.Append('&');
                i++;
                continue;
            }
            var color = code is >= '0' and <= '9' ? code - '0' : code is >= 'a' and <= 'f' ? code - 'a' + 10 : -1;
            ChatTextStyle? next = null;
            if (color >= 0) next = new ChatTextStyle(TextColor.Named(color), false, false, false, false);
            else if (code == 'l') next = style with { Bold = true };
            else if (code == 'o') next = style with { Italic = true };
            else if (code == 'n') next = style with { Underline = true };
            else if (code == 'm') next = style with { Strikethrough = true };
            else if (code == 'r') next = default(ChatTextStyle);
            if (next is null)
            {
                buf.Append(c);
                continue;
            }
            Flush();
            style = next.Value;
            i++;
        }
        Flush();
        return pieces.Count switch
        {
            0 => ChatText.Empty,
            1 => pieces[0],
            _ => ChatText.Node(default, null, null, pieces),
        };
    }

    // ---- writing ----

    internal static string Write(ChatText t)
    {
        var sb = new StringBuilder();
        Write(t, sb);
        return sb.ToString();
    }

    private static void Write(ChatText t, StringBuilder sb)
    {
        var closes = new Stack<string>();
        void Push(string tag, string close)
        {
            sb.Append('<').Append(tag).Append('>');
            closes.Push(close);
        }

        if (t.Hover is { } hover) Push($"hover:{Quote(Write(hover))}", "hover");
        if (t.Click is { } click) Push($"click:{ClickName(click)}:{Quote(click.Value)}", "click");
        if (!t.Style.Color.IsInherit) Push(t.Style.Color.ToString(), "color");
        if (t.Style.Bold) Push("b", "b");
        if (t.Style.Italic) Push("i", "i");
        if (t.Style.Underline) Push("u", "u");
        if (t.Style.Strikethrough) Push("s", "s");
        switch (t.Kind)
        {
            case TextKind.Item: sb.Append(Escape(t.Content)); break;  // the resolved name (the id is not kept)
            case TextKind.Player: sb.Append(Escape(t.Content)); break;
            case TextKind.Key: sb.Append("<key:").Append(t.Content).Append('>'); break;
            case TextKind.Image: sb.Append("<img:").Append(t.Content).Append('>'); break;
            default: sb.Append(Escape(t.Content)); break;
        }
        foreach (var c in t.Children) Write(c, sb);
        while (closes.Count > 0) sb.Append("</").Append(closes.Pop()).Append('>');
    }

    private static string ClickName(ClickAction a) => a.WireKind switch
    {
        0 => "run",
        1 => "suggest",
        2 => "copy",
        3 => "url",
        _ => "run",
    };

    private static string Quote(string v) => "'" + v.Replace("\\", "\\\\").Replace("'", "\\'") + "'";

    internal static string Escape(string text) => text.Replace("\\", "\\\\").Replace("<", "\\<");
}
