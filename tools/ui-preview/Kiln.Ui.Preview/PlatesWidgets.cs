// SPDX-License-Identifier: MIT
// The preview's own view of kiln.ui.widgets v1 (native/core/abi/services/kiln_ui_widgets.h), served by the shim from the
// real native widget set (theme_shim.cpp): the plate scenes draw plate 13's sheet and the shell's controls with it, so a
// widget renders the same native code whether or not the managed wrappers (UiDraw.ActionButton, ...) exist yet. A null
// table or a null member is a widget that does not exist yet: the scene marks its region "not implemented".
using System.Runtime.InteropServices;

namespace Kiln.UiPreview;

internal static unsafe class PlatesWidgets
{
    public const uint Disabled = 1, Error = 2, DefaultFocus = 4, Selected = 8, Compact = 16, Inline = 32;
    public const uint ButtonPrimary = 0, ButtonSecondary = 1, ButtonDestructive = 2;
    public const uint ToneNeutral = 0, ToneOk = 1, ToneInfo = 2, ToneWarn = 3, ToneBad = 4;
    public const uint RowChevron = 1, RowSmallIcon = 2;

    [StructLayout(LayoutKind.Sequential)]
    public struct Row
    {
        public uint Size, Tone;
        public ulong Icon;
        public NativeStr Title, Subtitle, Trailing, Badge, Error;
        public uint RowFlags;
        public float HeightUnits;
        public fixed uint Reserved[4];
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Card
    {
        public uint Size, CardFlags;
        public ulong Image;
        public NativeStr Caption, Title, Subtitle, Error;
        public float WidthUnits, HeightUnits;
        public fixed uint Reserved[4];
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct ListState
    {
        public uint Size, Request;
        public int Selected, First, Last, FirstFull, LastFull;
        public uint Count, Flags;
        public float Scroll, ScrollMax, RowHeight;
        public fixed uint Reserved[6];
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Hint
    {
        public uint Action, Flags;
        public NativeStr Label, Key;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct WidgetState
    {
        public uint Size, Result;
        public float X0, Y0, X1, Y1;
        public uint Id, Flags;
        public fixed uint Reserved[4];
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Table
    {
        public ServiceHeader Header;
        public delegate* unmanaged[Cdecl]<float, float, float, float, void> Place;
        public delegate* unmanaged[Cdecl]<WidgetState*, int> State;
        public delegate* unmanaged[Cdecl]<void*, int> Input;
        public delegate* unmanaged[Cdecl]<uint, int> SetGlyphs;
        public delegate* unmanaged[Cdecl]<NativeStr, NativeStr, uint, float, uint, NativeStr, uint> Button;
        public delegate* unmanaged[Cdecl]<NativeStr, NativeStr, byte*, uint, NativeStr, uint> Toggle;
        public delegate* unmanaged[Cdecl]<NativeStr, NativeStr, byte*, uint, NativeStr, uint> Check;
        public delegate* unmanaged[Cdecl]<NativeStr, NativeStr, float*, float, float, float, NativeStr, uint, NativeStr, uint> Slider;
        public delegate* unmanaged[Cdecl]<NativeStr, NativeStr, int*, NativeStr*, uint, uint, NativeStr, uint> Dropdown;
        public delegate* unmanaged[Cdecl]<NativeStr, NativeStr, byte*, nuint, NativeStr, uint, NativeStr, uint> TextField;
        public delegate* unmanaged[Cdecl]<NativeStr, byte*, nuint, NativeStr, uint, NativeStr, uint> Search;
        public delegate* unmanaged[Cdecl]<NativeStr, NativeStr*, uint, int*, uint, NativeStr, uint> Tabs;
        public delegate* unmanaged[Cdecl]<NativeStr, NativeStr, void> Divider;
        public delegate* unmanaged[Cdecl]<NativeStr, NativeStr, uint, uint> ValueRow;
        public delegate* unmanaged[Cdecl]<NativeStr, uint, uint, uint> Badge;
        public delegate* unmanaged[Cdecl]<uint, NativeStr, uint> HintOne;
        public delegate* unmanaged[Cdecl]<NativeStr, uint, NativeStr, uint> InfoTip;
        public delegate* unmanaged[Cdecl]<float, float, float, float, void> FocusRing;
        public delegate* unmanaged[Cdecl]<NativeStr, uint, float, float, byte> PanelBegin;
        public delegate* unmanaged[Cdecl]<void> PanelEnd;
        public delegate* unmanaged[Cdecl]<NativeStr, uint, float, ListState*, byte> ListBegin;
        public delegate* unmanaged[Cdecl]<ListState*, void> ListEnd;
        public delegate* unmanaged[Cdecl]<NativeStr, Row*, uint, uint> ListRow;
        public delegate* unmanaged[Cdecl]<NativeStr, Card*, uint, uint> CardOne;
        public delegate* unmanaged[Cdecl]<NativeStr, ulong, uint, uint, NativeStr, uint> ItemSlot;
        public delegate* unmanaged[Cdecl]<NativeStr, float, NativeStr, uint, NativeStr, uint> Meter;
        public delegate* unmanaged[Cdecl]<Hint*, uint, int> HintBar;
    }

    /// <summary>The table the shim serves (null: the tree has no widget set yet).</summary>
    public static Table* T
    {
        get
        {
            var p = (Table*)Plates.Service("kiln.ui.widgets", 1);
            return p != null && p->Header.Size >= (uint)sizeof(ServiceHeader) + (uint)sizeof(nint) ? p : null;
        }
    }

    /// <summary>Whether member <paramref name="offset"/> (Marshal.OffsetOf of a Table field) is inside the table's size
    /// and set.</summary>
    public static bool Has(string member)
    {
        var t = T;
        if (t == null) return false;
        var off = (uint)Marshal.OffsetOf<Table>(member);
        if (t->Header.Size < off + (uint)sizeof(nint)) return false;
        return *(nint*)((byte*)t + off) != 0;
    }

    public static NativeStr S(string? s) => Utf8.Of(s ?? "");
}
