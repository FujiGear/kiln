// SPDX-License-Identifier: MIT
// kiln.ui.theme v1 (native/core/abi/services/kiln_ui_theme.h): the game-look UI's tokens, scale, type, the game's UI art and
// sounds. Layouts mirror the C header (sizes checked by Kiln.Ui.Tests' ThemeTests).
using System.Runtime.InteropServices;

namespace Kiln;

internal static unsafe class ThemeNative
{
    public const string Service = "kiln.ui.theme";
    public const int Colors = 48, TypeStyles = 16, Metrics = 32, Motions = 16;

    [StructLayout(LayoutKind.Sequential)]
    public struct TypeToken
    {
        public float Size, Tracking, LineHeight;
        public byte Face, Uppercase, Color, Reserved;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Tokens
    {
        public uint Size, Revision;
        public fixed uint Colors[48];
        public fixed byte Type[16 * 16];  // TypeToken[16]
        public fixed float Metrics[32];
        public fixed float Motion[16];
        public fixed float Easing[16];    // [4][4]
        public float TextScale;
        public uint Flags;
        public fixed uint Reserved[6];
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Override
    {
        public uint Size, TypeMask;
        public ulong ColorMask;
        public uint MetricMask, MotionMask;
        public fixed uint Colors[48];
        public fixed byte Type[16 * 16];
        public fixed float Metrics[32];
        public fixed float Motion[16];
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Player
    {
        public uint Size;
        public float TextScale;
        public uint Sounds, ReducedMotion;
        public fixed uint Reserved[4];
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Scale
    {
        public uint Size, Source;
        public float Value, PixelsPerUnit, GameScale, PlayerScale, TextScale, CanvasWidth, CanvasHeight;
        public float ViewportX, ViewportY, ViewportWidth, ViewportHeight;
        public uint Reserved;
        public ulong UiFrame;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Art
    {
        public uint Size, State;
        public ulong Image;
        public uint Width, Height;
        public fixed float Border[4];
        public fixed byte Guid[16];
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct NineSlice
    {
        public uint Size, Layer;
        public float X0, Y0, X1, Y1;
        public fixed float Border[4];
        public fixed float Edge[4];
        public float Scale;
        public uint Tint, Flags;
        public float U0, V0, U1, V1;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Status
    {
        public uint Size, DataState, ArtReady, ArtMissing, SoundsFound, SoundsPlayed, SoundsSkipped, GameFonts;
        public fixed byte Note[96];
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Table
    {
        public ServiceHeader Header;
        public delegate* unmanaged[Cdecl]<Tokens*, int> GetTokens;
        public delegate* unmanaged[Cdecl]<Override*, int> PushTokens;
        public delegate* unmanaged[Cdecl]<uint, byte> PushLook;
        public delegate* unmanaged[Cdecl]<void> Pop;
        public delegate* unmanaged[Cdecl]<Player*, int> SetPlayer;
        public delegate* unmanaged[Cdecl]<Scale*, int> GetScale;
        public delegate* unmanaged[Cdecl]<uint, float, float, NativeStr, float, uint, uint, int> Text;
        public delegate* unmanaged[Cdecl]<uint, NativeStr, float, float*, float*, void> TextSize;
        public delegate* unmanaged[Cdecl]<uint, Art*, int> GetArt;
        public delegate* unmanaged[Cdecl]<NativeStr, Art*, int> GetArtPath;
        public delegate* unmanaged[Cdecl]<ulong, NineSlice*, int> DrawNineSlice;
        public delegate* unmanaged[Cdecl]<void> Preload;
        public delegate* unmanaged[Cdecl]<uint, int> PlaySound;
        public delegate* unmanaged[Cdecl]<Status*, int> GetStatus;
        public delegate* unmanaged[Cdecl]<uint, uint, Art*, int> GetPadGlyph;
    }

    private static Lazy<nint> _table = new(() => (nint)Services.Get<Table>(Service, 1));
    public static Table* T => (Table*)Volatile.Read(ref _table).Value;
    public static bool Available => T != null;

    internal static void ResetForTests() => Volatile.Write(ref _table, new Lazy<nint>(() => (nint)Services.Get<Table>(Service, 1)));
}
