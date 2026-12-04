// SPDX-License-Identifier: MIT
// kiln.ui's draw scopes (kiln_ui.h draw_scope_begin / draw_scope_end, 0.2.0-dev.32.17). UiModCalls.Invoke begins one
// around each call into a mod with the mod's owner: a Dear ImGui error in that mod's drawing (a Begin with no End, a
// SetCursorPos with no item after it) is one kiln.log line naming the mod, never a box over the game, and what its drawing
// left open is ended before Kiln draws on (native/services/ui/imgui_errors.h).
using System.Runtime.InteropServices;

namespace Kiln;

internal static unsafe class UiNativeDrawScope
{
    /// <summary>The tail after chat_lines: draw_scope_begin at 1112, draw_scope_end at 1120 (the table is 1128 bytes).</summary>
    [StructLayout(LayoutKind.Sequential)]
    internal struct TableDrawScope
    {
        public UiNativeChatLines.TableChatLines Base;
        public delegate* unmanaged[Cdecl]<ulong, ulong> BeginFn;
        public delegate* unmanaged[Cdecl]<ulong, void> EndFn;
    }

    /// <summary>Tests: draw_scope_begin and draw_scope_end slots in place of kiln.ui's.</summary>
    internal static delegate* unmanaged[Cdecl]<ulong, ulong> BeginOverride;
    internal static delegate* unmanaged[Cdecl]<ulong, void> EndOverride;

    private static TableDrawScope* Table
    {
        get
        {
            var t = UiNative.T;
            return t != null && t->Header.Size >= (uint)sizeof(TableDrawScope) ? (TableDrawScope*)t : null;
        }
    }

    /// <summary>Begins <paramref name="owner"/>'s draw scope: its token, 0 for none (owner 0, outside kiln.ui's frame
    /// callback, a kiln.ui older than 0.2.0-dev.32.17).</summary>
    internal static ulong Begin(ulong owner)
    {
        if (owner == 0) return 0;
        if (BeginOverride != null) return BeginOverride(owner);
        var t = Table;
        return t != null && t->BeginFn != null && t->EndFn != null ? t->BeginFn(owner) : 0;
    }

    /// <summary>Ends scope <paramref name="token"/> and what its drawing left open (0: nothing).</summary>
    internal static void End(ulong token)
    {
        if (token == 0) return;
        if (EndOverride != null)
        {
            EndOverride(token);
            return;
        }
        var t = Table;
        if (t != null && t->EndFn != null) t->EndFn(token);
    }

    /// <summary>Tests: kiln.ui's slots again.</summary>
    internal static void ResetForTests()
    {
        BeginOverride = null;
        EndOverride = null;
    }
}
