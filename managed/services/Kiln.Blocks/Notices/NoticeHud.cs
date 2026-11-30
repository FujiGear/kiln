// SPDX-License-Identifier: MIT
// Notices in the game's own HUD on this game's screen (NoticePlace.GameLine and NoticePlace.Banner, since 0.2.0-dev.31.35;
// Living Legends #41): kiln-core's kiln.ui.hudline (native/core/abi/services/kiln_ui_hudline.h) draws a line in the column
// of the game's +XP line, or pushes a banner into the game's centre messages (the ring LEVEL UP! goes through). Where this
// game cannot (another game build, a hook refused or faulted: kiln.log says why, and the rows ui.hud.lines / ui.hud.banner
// say so), the notice is Kiln's toast at the top of the screen instead.
using System.Runtime.InteropServices;
using System.Text;

namespace Kiln;

/// <summary>kiln.ui.hudline v1 (kiln-core, client only).</summary>
internal static unsafe class NoticeHud
{
    public const string Service = "kiln.ui.hudline";
    public const uint Version = 1;
    /// <summary>KILN_UI_HUDLINE_LINES / _BANNER.</summary>
    public const uint Lines = 1, Banner = 2;
    /// <summary>The capability rows (the sigdb features the hooks rest on).</summary>
    public const string LinesRow = "ui.hud.lines", BannerRow = "ui.hud.banner";

    [StructLayout(LayoutKind.Sequential)]
    internal struct State
    {
        public uint Size, Ready, Waiting, Shown, Banners, Reserved;
        public ulong Drawn, Pushed;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct Table
    {
        public ServiceHeader Header;
        public delegate* unmanaged[Cdecl]<uint, State*, int> Prepare;
        public delegate* unmanaged[Cdecl]<NativeStr, uint, int> PostLine;
        public delegate* unmanaged[Cdecl]<NativeStr, int> PostBanner;
    }

    private static Table* _t;
    private static int _tried;
    private static uint _ready;

    internal static Table* T
    {
        get
        {
            if (_t == null && Interlocked.Exchange(ref _tried, 1) == 0)
            {
                Table* t = null;
                try { t = Services.Get<Table>(Service, Version); }
                catch (Exception e) when (e is InvalidOperationException or TypeLoadException or DllNotFoundException) { }
                if (t != null && t->Header.Size >= sizeof(Table) && t->Prepare != null && t->PostLine != null && t->PostBanner != null) _t = t;
            }
            return _t;
        }
    }

    /// <summary>Installs kiln-core's hooks once (Kiln.Blocks' start on a game client: the first service tick) and answers
    /// what this game draws now (Lines | Banner). 0 without kiln.ui.hudline (a server, an older kiln-core).</summary>
    internal static uint Prepare()
    {
        var t = T;
        if (t == null) return 0;
        State s = default;
        s.Size = (uint)sizeof(State);
        var rc = t->Prepare(Lines | Banner, &s);
        var ready = rc == 0 ? s.Ready : 0u;
        Volatile.Write(ref _ready, ready);
        return ready;
    }

    /// <summary>What this game draws now (a kind that faulted since goes out of it); without a Prepare, 0.</summary>
    internal static uint Ready()
    {
        var t = T;
        if (t == null || Volatile.Read(ref _ready) == 0) return 0;
        State s = default;
        s.Size = (uint)sizeof(State);
        return t->Prepare(0, &s) == 0 ? s.Ready : 0u;
    }

    internal static bool PostLine(string text, uint tenths) => Post(text, tenths, banner: false);

    internal static bool PostBanner(string text) => Post(text, 0, banner: true);

    private static bool Post(string text, uint tenths, bool banner)
    {
        var t = T;
        if (t == null) return false;
        var bytes = Encoding.UTF8.GetBytes(text);
        fixed (byte* p = bytes)
        {
            var s = new NativeStr { Ptr = p, Len = (nuint)bytes.Length };
            return (banner ? t->PostBanner(s) : t->PostLine(s, tenths)) == 0;
        }
    }

    /// <summary>The rows when kiln-core has no kiln.ui.hudline (sigdb's features alone would say available).</summary>
    internal static void ReportRows()
    {
        if (NoticeChannel.IsClient() && T == null) ServiceCaps.LowerFeatures(Service, LinesRow, BannerRow);
    }
}

/// <summary>A notice on this game's screen (the host's own player, or a joined player's game drawing its server's notice):
/// the game's own HUD for GameLine and Banner when this game can draw them, else Kiln's toast (TopCenter for those two).
/// Seams for tests.</summary>
internal sealed class NoticeLocal
{
    internal Func<uint> Ready = static () => NoticeHud.Ready();
    internal Func<string, uint, bool> PostLine = static (t, tenths) => NoticeHud.PostLine(t, tenths);
    internal Func<string, bool> PostBanner = static t => NoticeHud.PostBanner(t);
    internal Action<string, ToastKind, double, NoticePlace> Toast = static (t, k, s, at) => NoticeChannel.Toast(t, k, s, at);

    /// <summary>Shows the notice and answers where it went (the toast's place when it is Kiln's toast). The game's HUD
    /// draws in its own style (the kind's colour does not apply); a line shows <paramref name="seconds"/> from its first
    /// draw, a banner as long as the game shows its messages.</summary>
    public NoticePlace Show(string text, ToastKind kind, double seconds, NoticePlace place)
    {
        switch (place)
        {
            case NoticePlace.GameLine when (Ready() & NoticeHud.Lines) != 0 &&
                                          PostLine(text, (uint)Math.Clamp(Math.Round(seconds * 10), 10, 300)):
                return NoticePlace.GameLine;
            case NoticePlace.Banner when (Ready() & NoticeHud.Banner) != 0 && PostBanner(text):
                return NoticePlace.Banner;
        }
        var at = NoticeWire.Fallback(place);
        Toast(text, kind, seconds, at);
        return at;
    }
}
