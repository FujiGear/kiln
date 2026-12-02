// SPDX-License-Identifier: MIT
// Game.IsHost and Game.IsHostPlayer (respec-apis): answered from kiln.client's state in Kiln.Api itself, so a server mod
// needs no Kiln.Client and no peer-id bits. A fake kiln.client table serves each case's state.
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Kiln.TestKit;
using Xunit;

namespace Kiln.Api.Tests;

public sealed unsafe class GameHostTests : IDisposable
{
    [StructLayout(LayoutKind.Sequential)]
    private struct Table
    {
        public uint Size, Version;
        public delegate* unmanaged[Cdecl]<uint*, int> State;
    }

    // side, session, local player, flags: what State answers (kiln_client.h KilnClientState)
    private static uint s_side, s_session, s_local, s_flags;
    private static int s_calls;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int State(uint* s)
    {
        s_calls++;
        // { size, side, session, generation, local_player, flags, ... }
        s[1] = s_side;
        s[2] = s_session;
        s[4] = s_local;
        s[5] = s_flags;
        return 0;
    }

    private readonly IKilnBackend _previous = Backend.Current;
    private readonly RecordingBackend _backend = new();
    private readonly Table* _table;

    public GameHostTests()
    {
        _table = (Table*)NativeMemory.AllocZeroed((nuint)sizeof(Table));
        _table->Size = (uint)sizeof(Table);
        _table->Version = 1;
        _table->State = &State;
        _backend.Tables["kiln.client"] = (nint)_table;
        Backend.Current = _backend;
        s_calls = 0;
    }

    public void Dispose()
    {
        Backend.Current = _previous;
        NativeMemory.Free(_table);
    }

    private static void Serve(uint side, uint session, uint local, bool localKnown = true)
    {
        s_side = side;
        s_session = session;
        s_local = local;
        s_flags = localKnown ? 1u : 0u;
    }

    private const uint Server = 0, ClientSide = 1, Menu = 0, Dedicated = 1, Hosting = 2, Remote = 3;

    [Fact]
    public void A_single_player_or_co_op_host_is_the_host_and_its_own_character_is_the_host_player()
    {
        Serve(ClientSide, Hosting, 3);
        Assert.True(Game.IsHost);
        Assert.True(Game.IsHostPlayer(new EntityId(3)));
        Assert.False(Game.IsHostPlayer(new EntityId(4)));  // a joined friend
        Assert.False(Game.IsHostPlayer(EntityId.None));
        Assert.True(s_calls > 0);  // from kiln.client's own state
    }

    [Fact]
    public void A_dedicated_server_is_no_host_and_no_player_hosts_it()
    {
        Serve(Server, Dedicated, 0);
        Assert.False(Game.IsHost);
        Assert.False(Game.IsHostPlayer(new EntityId(1)));
        Assert.False(Game.IsHostPlayer(new EntityId(2)));
    }

    [Fact]
    public void A_joined_client_and_the_menu_are_no_host()
    {
        Serve(ClientSide, Remote, 2);
        Assert.False(Game.IsHost);
        Assert.False(Game.IsHostPlayer(new EntityId(2)));  // its own player on someone else's world
        Serve(ClientSide, Menu, 0);
        Assert.False(Game.IsHost);
        Assert.False(Game.IsHostPlayer(new EntityId(1)));
    }

    [Fact]
    public void A_host_whose_character_is_not_known_yet_names_no_host_player()
    {
        Serve(ClientSide, Hosting, 0, localKnown: false);
        Assert.True(Game.IsHost);
        Assert.False(Game.IsHostPlayer(new EntityId(1)));
        Serve(ClientSide, Hosting, 5, localKnown: false);  // a build that cannot tell the local player
        Assert.False(Game.IsHostPlayer(new EntityId(5)));
    }

    [Fact]
    public void Without_kiln_client_nothing_is_a_host()
    {
        _backend.Tables.Remove("kiln.client");
        Assert.False(Game.IsHost);
        Assert.False(Game.IsHostPlayer(new EntityId(1)));
    }

    [Fact]
    public void Both_answer_on_any_thread()
    {
        Serve(ClientSide, Hosting, 3);
        _backend.TickThread = false;
        var answers = Task.Run(() => (Game.IsHost, Game.IsHostPlayer(new EntityId(3)))).GetAwaiter().GetResult();
        Assert.Equal((true, true), answers);
        Assert.NotNull(typeof(Game).GetProperty(nameof(Game.IsHost))!.GetCustomAttributes(typeof(AnyThreadAttribute), false).SingleOrDefault());
        Assert.NotNull(typeof(Game).GetMethod(nameof(Game.IsHostPlayer))!.GetCustomAttributes(typeof(AnyThreadAttribute), false).SingleOrDefault());
    }
}
