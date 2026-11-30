// SPDX-License-Identifier: MIT
// The world behind Kiln's menu and windows (0.2.0-dev.32.2): kiln.screen's backdrop (native/core/abi/services/kiln_screen.h "the backdrop",
// docs/kiln/services/screen.md "The backdrop"), blurred and dimmed like the game's tabbed menus or only dimmed, asked for while Kiln's menu
// over the game, a Kiln screen that dims its background or a Kiln window that takes input is open, as the player's setting says (Kiln's
// config "backdrop", kiln/config/backdrop-client.json). Where kiln.screen cannot draw it (switched off, failed, an older Kiln), and with the
// setting Off, Kiln's own pages draw their plain dim as before (FlatDim).
using System.Runtime.InteropServices;

namespace Kiln;

/// <summary>Kiln's setting <c>blurBehindMenus</c>.</summary>
internal enum BlurBehindMenus
{
    /// <summary>Blurred and dimmed, like behind the game's own tabbed menus (only dimmed where the blur costs too much).</summary>
    On = 0,
    /// <summary>Dimmed, the world stays sharp.</summary>
    DimOnly = 1,
    /// <summary>No backdrop: Kiln's menu and screens darken the world with a plain layer, as before 0.2.0-dev.32.2.</summary>
    Off = 2,
}

/// <summary>Kiln's config "backdrop" (client): kiln/config/backdrop-client.json.</summary>
[Comment("The world behind Kiln's menu and its windows.")]
internal sealed class BackdropSettings
{
    [Comment("Behind Kiln's menu, Kiln screens and the Kiln windows that take the mouse and keys: On blurs and dims the world like the " +
             "game's own menus do (dimmed only where the blur would cost too much), DimOnly dims it and keeps it sharp, Off leaves it to a " +
             "plain dark layer as before.")]
    public BlurBehindMenus BlurBehindMenus { get; set; } = BlurBehindMenus.On;
}

internal static unsafe class UiBackdrop
{
    internal const string ConfigName = "backdrop";
    internal const string Service = "kiln.screen";
    internal const uint None = 0, Blur = 1, Dim = 2;

    /// <summary>kiln_screen.h's KilnScreenBackdrop, 80 bytes.</summary>
    [StructLayout(LayoutKind.Sequential)]
    internal struct Request
    {
        public uint Size, Mode;
        public float Strength, FadeIn, FadeOut, Saturation;
        public fixed float Tint[4];
        public fixed float Darken[4];
        public fixed float Vignette[4];
        public float VignetteRadius, VignetteSoftness;
    }

    /// <summary>kiln_screen.h's KilnScreenBackdropStatus, 176 bytes.</summary>
    [StructLayout(LayoutKind.Sequential)]
    internal struct Status
    {
        public uint Size, Asked, Shown, Owners;
        public byte Available, Blur, R0, R1;
        public float Level;
        public ulong Frames;
        public uint Width, Height;
        public float GpuMs;
        public uint R2;
        public fixed byte Reason[128];
    }

    /// <summary>kiln_screen.h's KilnScreenApi through the backdrop's slots, 72 bytes (Kiln.Vfx's ScreenNative has the rest).</summary>
    [StructLayout(LayoutKind.Sequential)]
    internal struct Table
    {
        public ServiceHeader Header;
        public void* GetStatus, Play, Stop, SetStrength, IsPlaying, StopOwner;
        public delegate* unmanaged[Cdecl]<ulong, Request*, int> Backdrop;
        public delegate* unmanaged[Cdecl]<Status*, int> BackdropStatus;
    }

    public static (int Request, int Status, int Table) Sizes => (sizeof(Request), sizeof(Status), sizeof(Table));

    /// <summary>Tests: a table in place of kiln.screen's (null: the real one).</summary>
    internal static Table* TableOverride;
    /// <summary>Tests: the setting in place of the config's.</summary>
    internal static BlurBehindMenus? SettingOverride;

    private static Table* _table;
    private static int _looked, _started, _faulted;
    private static ModConfig<BackdropSettings>? _config;
    private static ulong _owner;
    private static uint _asked;

    /// <summary>kiln.screen's table with the backdrop's slots, or null (a dedicated server, kiln.screen off by its config, an older
    /// Kiln).</summary>
    internal static Table* T
    {
        get
        {
            if (TableOverride != null) return TableOverride;
            if (_table != null) return _table;
            if (Volatile.Read(ref _looked) != 0) return null;
            var t = Services.Get<Table>(Service, 1);
            if (t != null && (t->Header.Size < (uint)sizeof(Table) || t->Backdrop == null || t->BackdropStatus == null)) t = null;
            _table = t;
            Volatile.Write(ref _looked, 1);
            return _table;
        }
    }

    /// <summary>The player's setting (On until the config is registered).</summary>
    internal static BlurBehindMenus Setting => SettingOverride ?? _config?.Value.BlurBehindMenus ?? BlurBehindMenus.On;

    /// <summary>The mode kiln.screen is asked for (None: not asked).</summary>
    internal static uint ModeFor(BlurBehindMenus s) => s switch { BlurBehindMenus.On => Blur, BlurBehindMenus.DimOnly => Dim, _ => None };

    /// <summary>Kiln's own pages draw their plain dim this frame (the stand-alone menu's background, the layer behind screens that dim):
    /// the world is to be calmed and kiln.screen does not do it (the setting Off, kiln.screen absent, refused or unable here).</summary>
    internal static bool FlatDim { get; private set; }

    /// <summary>kiln.screen is asked for the backdrop: Kiln.Ui keeps the overlay's frames coming (UiEngine.Recount counts it), so
    /// that the frame after the last window or the menu closes lets go of it. Any thread.</summary>
    internal static bool Holding => Volatile.Read(ref _asked) != None;

    /// <summary>Whether Kiln's windows and screens want the world calmed: a window that takes input, or a screen that dims its
    /// background, is open.</summary>
    internal static bool Wanted(IReadOnlyList<UiWindow> windows, IReadOnlyList<UiScreen> screens)
    {
        for (var i = 0; i < windows.Count; i++)
            if (windows[i] is { Open: true, Disposed: false, Options.Interactive: true }) return true;
        for (var i = 0; i < screens.Count; i++)
            if (screens[i] is { IsOpen: true, Disposed: false, Options.DimBackground: true }) return true;
        return false;
    }

    /// <summary>kiln_screen_backdrop_defaults with <paramref name="mode"/>: the game's frosted glass and the approved design's
    /// saturation, edges and timing.</summary>
    internal static Request Defaults(uint mode)
    {
        var r = new Request
        {
            Size = (uint)sizeof(Request),
            Mode = mode,
            Strength = 1,
            FadeIn = 0.22f,
            FadeOut = 0.15f,
            Saturation = 0.72f,
            VignetteRadius = 0.3f,
            VignetteSoftness = 0.9f,
        };
        r.Tint[0] = r.Tint[1] = r.Tint[2] = 192 / 255f;
        r.Tint[3] = 1;
        r.Darken[0] = r.Darken[1] = r.Darken[2] = 144 / 255f;
        r.Darken[3] = 112 / 255f;
        r.Vignette[0] = 16 / 255f;
        r.Vignette[1] = 20 / 255f;
        r.Vignette[2] = 30 / 255f;
        r.Vignette[3] = 0.53f;
        return r;
    }

    /// <summary>Render thread, once a Kiln.Ui frame before anything is drawn. <paramref name="wanted"/>: Kiln's menu over the game, or
    /// what <see cref="Wanted"/> says. Asks kiln.screen for the backdrop (again when the setting changes) or lets go of it, and sets
    /// <see cref="FlatDim"/>.</summary>
    internal static void Frame(bool wanted)
    {
        try
        {
            Ask(wanted);
        }
        catch (Exception e)
        {
            // never the overlay's frame: Kiln dims itself
            FlatDim = wanted;
            if (Interlocked.Exchange(ref _faulted, 1) == 0) UiEngine.Log(LogLevel.Warn, $"backdrop: {e.Message}: Kiln's menus dim the game themselves");
        }
    }

    private static void Ask(bool wanted)
    {
        Start();
        var mode = wanted ? ModeFor(Setting) : None;
        if (mode == None && _asked == None)
        {
            // nothing asked, nothing to let go: no call at all
            FlatDim = wanted;
            return;
        }
        var t = T;
        if (t == null)
        {
            FlatDim = wanted;
            return;
        }
        if (mode != _asked)
        {
            var was = _asked;
            int rc;
            if (mode == None)
            {
                rc = t->Backdrop(Owner, null);
            }
            else
            {
                var r = Defaults(mode);
                rc = t->Backdrop(Owner, &r);
            }
            // refused (kiln.screen off or unable here): Kiln dims itself, and asks again next frame. Let go: nothing is asked any
            // more, whatever it answered
            Volatile.Write(ref _asked, mode != None && rc == 0 ? mode : None);
            if ((was == None) != (_asked == None)) UiEngine.Recount();  // the overlay's demand: Holding
        }
        var s = new Status { Size = (uint)sizeof(Status) };
        var available = t->BackdropStatus(&s) == 0 && s.Available != 0;
        FlatDim = wanted && (_asked == None || !available);
    }

    private static ulong Owner => _owner != 0 ? _owner : _owner = TableOverride != null ? 1 : Backend.Current.OwnerCreate("kiln.ui.backdrop");

    /// <summary>Registers Kiln's config "backdrop" on the tick thread (once; a game client).</summary>
    private static void Start()
    {
        if (TableOverride != null || Interlocked.Exchange(ref _started, 1) != 0) return;
        IDisposable? once = null;
        once = ServiceTick.Add("kiln backdrop setting", (in TickInfo _) =>
        {
            once?.Dispose();
            Register();
        });
    }

    private static void Register()
    {
        if (_config is not null) return;
        var outer = ModContext.CurrentMod;
        ModContext.CurrentMod = null;  // Kiln's own config, not the mod whose tick happened to start it
        try
        {
            _config = Config.Find(ConfigName + "-client") as ModConfig<BackdropSettings> ??
                      Config.Register<BackdropSettings>(ConfigKind.Client, ConfigName);
        }
        catch (Exception e)
        {
            UiEngine.Log(LogLevel.Warn, $"backdrop-client.json unavailable ({e.Message}): the world behind Kiln's menus is blurred (the default)");
        }
        finally
        {
            ModContext.CurrentMod = outer;
        }
    }

    /// <summary>Tests: forget the table, the ask and the setting.</summary>
    internal static void ResetForTests()
    {
        _table = null;
        _looked = 0;
        _asked = None;
        _owner = 0;
        FlatDim = false;
    }
}
