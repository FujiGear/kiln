// SPDX-License-Identifier: MIT
using System.Collections.Concurrent;
using System.Diagnostics;
using System.Globalization;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json.Nodes;
using Xunit;

namespace Kiln.Contract.Tests;

/// <summary>host10s (fafawanji, 2026-12-03: "the server Pre stalls about every 10 s, booked to host, and it grows with the mods"):
/// until 0.2.0-dev.32.17 the content sync's server side built its whole document again every 10 s of wall time on the world's tick
/// (ContentSync.ServerTick), changed or not: kiln-content's export, the managed passes over its text (programs, balance,
/// definitions), its hash. A hosted world does it too (the host's own game is a Ready peer). Now the build waits for kiln-content's
/// export revision (kiln.internal.registry v6) to move: an unchanged server builds nothing, a value-only change still goes out
/// within 10 s, and the step that looks costs next to nothing at the size of 18 mods. One process plays both roles over a loopback,
/// as ContentSyncDeliveryTests do.</summary>
public sealed unsafe class ContentSyncTickCostTests : FakeTableTest
{
    private const uint Peer = 0x81;

    private readonly Loop _loop = new();
    private readonly Gate _gate = new();
    private readonly bool _modsLoaded = Lifecycle.ModsLoaded;
    private DateTime _now = DateTime.UtcNow;
    private static string? _registryExport;
    private static int _exports;  // the server role's exports only (the client's apply exports its own state too)
    private static bool _serverSide;
    private static ulong _exportRevision;
    private static readonly List<string> AppliedDocuments = [];

    // ---- kiln.content, kiln.gamedata, kiln.assets and kiln.internal.registry, faked as in ContentSyncDeliveryTests ----

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeStatus(ContentNative.Status* s)
    {
        s->Ready = 1;
        s->Generation = 1;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeExport(uint kinds, byte* buf, nuint cap, nuint* len)
    {
        if (_registryExport is null) { *len = 0; return 3; }
        if (_serverSide) _exports++;
        return CopyJson(_registryExport, buf, cap, len);
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeApply(ulong owner, NativeStr document, NativeStr source, byte* report, nuint cap, nuint* len)
    {
        AppliedDocuments.Add(document.ToString());
        return CopyJson("{\"applied\":1,\"errors\":[]}", report, cap, len);
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeFind(uint kind, NativeStr key, ContentNative.Entry* entry) => ContentNative.NotFound;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static uint FakeRevert(ulong owner) => 0;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static uint FakeUndefine(ulong owner) => 0;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeLabel(ulong owner, NativeStr label) => 0;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeDefine(ulong owner, uint kind, NativeStr json, byte* report, nuint cap, nuint* len) => 3;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeDefinitions(byte* buffer, nuint cap, nuint* length) => CopyJson("[]", buffer, cap, length);

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeGameDataStatus(byte* buffer, nuint cap, nuint* length) =>
        CopyJson("{\"ready\":true,\"sections\":{\"balance\":{\"available\":true,\"count\":1}}}", buffer, cap, length);

    // kiln.assets: no program of the document is a new one (a server whose mods made none), so the programs pass reads the whole
    // document and adds nothing, as on fafawanji's server
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int FakeIsNew(SyncPrograms.Key* k) => 0;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static ulong FakeBalanceRevision() => 0;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static ulong FakeExportRevision() => _exportRevision;

    private static int CopyJson(string json, byte* buffer, nuint cap, nuint* length)
    {
        var bytes = Encoding.UTF8.GetBytes(json);
        *length = (nuint)bytes.Length;
        if (cap <= *length) return ContentNative.BufferTooSmall;
        bytes.CopyTo(new Span<byte>(buffer, (int)cap));
        buffer[bytes.Length] = 0;
        return 0;
    }

    [StructLayout(LayoutKind.Sequential, Size = 104)]
    private struct RegistryHostV6 { private readonly byte _first; }

    private sealed class Gate : NetAdmission.IGate
    {
        public uint Mode = uint.MaxValue;
        public int Set(uint mode) { Mode = mode; return NetNative.Ok; }
        public int Release(uint peer) => NetNative.Ok;
        public NetNative.GateInfo Read() => new() { Caps = NetNative.GateCanHold | NetAdmission.GateCanHoldAll, Mode = Mode };
        public int Kick(uint peer, uint reason) => NetNative.Ok;
    }

    private sealed class Loop : INetTransport
    {
        public readonly ConcurrentQueue<(uint From, byte[] Frame)> Inbox = new();

        public int Send(uint peer, byte[] frame)
        {
            if (peer == NetNative.PeerServer) Inbox.Enqueue((Peer, frame));
            else if (peer == Peer) Inbox.Enqueue((NetNative.PeerServer, frame));
            return NetNative.Ok;
        }

        public NetNative.Status Status() => new() { Roles = NetNative.RoleServer | NetNative.RoleClient, MaxFrame = 60000 };
        public NetNative.PeerInfo? Info(uint peer) => new NetNative.PeerInfo { Peer = peer, Flags = peer == Peer ? NetNative.PeerProved : 0 };
        public int Kick(uint peer, uint reason) => NetNative.Ok;

        public void Pump()
        {
            for (var i = 0; i < 64 && !Inbox.IsEmpty; i++)
                while (Inbox.TryDequeue(out var f))
                    NetEngine.OnFrame(f.From, f.Frame);
        }
    }

    /// <summary><paramref name="version"/> 6 publishes the export revision (104 bytes); 5 is a kiln-content.dll without it.</summary>
    private void Setup(uint version)
    {
        _registryExport = null; _exports = 0; _exportRevision = 1; AppliedDocuments.Clear();
        NetNative.TestTransport = _loop;
        NetEngine.TestServerRole = true;
        NetAdmission.TestGate = _gate;
        Lifecycle.ModsLoaded = true;

        var content = Alloc<ContentNative.Table>();
        content->Header = new ServiceHeader { Size = (uint)sizeof(ContentNative.Table), Version = 4 };
        content->GetStatus = &FakeStatus;
        content->ExportChanges = &FakeExport;
        content->ApplyJson = &FakeApply;
        content->Find = &FakeFind;
        content->RevertOwner = &FakeRevert;
        content->UndefineOwner = &FakeUndefine;
        content->LabelOwner = &FakeLabel;
        content->Define = &FakeDefine;
        content->Definitions = &FakeDefinitions;
        Swap(typeof(Content), "_table", Box(content));

        var gameData = Alloc<GameDataNative.Table>();
        gameData->Header = new ServiceHeader { Size = (uint)sizeof(GameDataNative.Table), Version = GameDataNative.Version };
        gameData->Status = &FakeGameDataStatus;
        gameData->Definitions = &FakeDefinitions;
        Serve(GameDataNative.Service, gameData, typeof(Content), "_gd");
        Swap(typeof(Content), "_gdTried", false);

        var assets = Alloc<SyncPrograms.AssetsTable>();
        assets->Header = new ServiceHeader { Size = (uint)sizeof(SyncPrograms.AssetsTable), Version = 1 };
        assets->ResourceIsNew = &FakeIsNew;
        Serve("kiln.assets", assets, typeof(SyncPrograms), "_assets");
        Swap(typeof(SyncPrograms), "_looked", false);

        // kiln.internal.registry as kiln-content.dll publishes it, by offset: balance_revision at 88, export_revision at 96 (v6)
        var registryHost = (byte*)Alloc<RegistryHostV6>();
        *(uint*)registryHost = version >= 6 ? 104u : 96u;
        *(uint*)(registryHost + 4) = version;
        *(delegate* unmanaged[Cdecl]<ulong>*)(registryHost + 88) = &FakeBalanceRevision;
        if (version >= 6) *(delegate* unmanaged[Cdecl]<ulong>*)(registryHost + 96) = &FakeExportRevision;
        Backend.Tables["kiln.internal.registry"] = (nint)registryHost;
        Swap(typeof(ContentSync), "_balanceTable", Box((ContentSync.BalanceRevisionTable*)null));

        ContentSync.Start();
        NetAdmission.ResetForTests();
        Swap(typeof(ContentSync), "_owner", 77UL);
        Swap(typeof(ContentSync), "_appliedState", 0u);
        Swap(typeof(ContentSync), "_contentAdmission", null);
        typeof(ContentSync).GetField("Clock", BindingFlags.Static | BindingFlags.NonPublic)!.SetValue(null, (Func<DateTime>)(() => _now));
        // the periodic export's own clock (wall time before host10s; the test's clock where ContentSync reads Clock)
        _now = DateTime.UtcNow;
    }

    public override void Dispose()
    {
        NetEngine.OnPeer(NetNative.PeerServer, false);
        NetEngine.OnPeer(Peer, false);
        typeof(ContentSync).GetMethod("ResetServer", BindingFlags.Static | BindingFlags.NonPublic)!.Invoke(null, ["tick cost test ended"]);
        typeof(ContentSync).GetField("Clock", BindingFlags.Static | BindingFlags.NonPublic)!.SetValue(null, (Func<DateTime>)(static () => DateTime.UtcNow));
        _registryExport = null;
        NetAdmission.ResetForTests();
        NetAdmission.TestGate = null;
        NetEngine.UseConfigForTests(new NetworkConfig());
        NetNative.TestTransport = null;
        NetEngine.TestServerRole = null;
        Lifecycle.ModsLoaded = _modsLoaded;
        HostAccess.Current = null;
        base.Dispose();
    }

    private NetPeer Join()
    {
        NetEngine.OnPeer(Peer, true);
        var p = NetEngine.ServerPeers().Single(x => x.Id == Peer);
        NetEngine.RefreshInfo(p);
        NetEngine.OnPeer(NetNative.PeerServer, true);
        NetEngine.ServerLink!.NextHelloAt = DateTime.UtcNow.AddSeconds(-1);
        for (var frame = 0; frame < 3; frame++)
        {
            NetEngine.ClientUiFrame();
            _loop.Pump();
        }
        Assert.Equal(NetPeerState.Ready, p.State);
        return p;
    }

    private static void Tick(ulong step)
    {
        _serverSide = true;
        try { typeof(ContentSync).GetMethod("Tick", BindingFlags.Static | BindingFlags.NonPublic)!.Invoke(null, [new TickInfo(step, 0, 0, 0, 0)]); }
        finally { _serverSide = false; }
    }

    private static void ClientTick() =>
        typeof(ContentSync).GetMethod("ClientTick", BindingFlags.Static | BindingFlags.NonPublic)!.Invoke(null, null);

    /// <summary>One look of the server role (every 25th step), the frames both ways and the client's apply.</summary>
    private void Look(ulong step)
    {
        Tick(step);
        _loop.Pump();
        ClientTick();
        _loop.Pump();
    }

    // Before host10s the periodic export timed itself by the wall clock (DateTime.UtcNow - _exportAt), not by ContentSync.Clock: on
    // such code (these tests' red run on 0.2.0-dev.32.16) the time of the last export moves back as far as the test's clock goes on.
    private static readonly bool ClockTimesTheExport = typeof(ContentSync).GetField("ExportGap", BindingFlags.Static | BindingFlags.NonPublic) is not null;

    private void Later(double seconds)
    {
        _now = _now.AddSeconds(seconds);
        if (!ClockTimesTheExport && typeof(ContentSync).GetField("_exportAt", BindingFlags.Static | BindingFlags.NonPublic) is { } f &&
            f.GetValue(null) is DateTime at && at != default)
            f.SetValue(null, at.AddSeconds(-seconds));
    }

    /// <summary>The server's export as many mods make it, about 78 bytes a field as the players' kiln.logs show (HTR's 3 mods:
    /// 3,252 fields in 248 KiB): per mod 300 items (3 fields), 60 recipes (an input list and a duration), 40 item references
    /// (GUIDs) and 50 gamedata values (templates, buffs): 1,110 fields. No balance section, no definitions, no new program.</summary>
    internal static string ModsDocument(int mods, int version = 0)
    {
        var sb = new StringBuilder(mods * 90_000 + 64);
        var fields = mods * 1110;
        sb.Append("{\"@fields\":").Append(fields).Append(",\"format\":1");
        if (mods == 0)
            return sb.Append('}').ToString();
        sb.Append(",\"itemdata\":{");
        for (var m = 0; m < mods; m++)
            for (var i = 0; i < 40; i++)
            {
                if (m + i > 0) sb.Append(',');
                sb.Append("\"0x").Append((0x30000000 + m * 1000 + i).ToString("x8")).Append("\":{\"@name\":\"Mod").Append(m).Append("_Weapon_Sword_Tier3_Variant_")
                    .Append(i).Append("\",\"@refs\":true,\"equipment.visualEntity\":\"").Append(Guid(m, i)).Append("\"}");
            }
        sb.Append("},\"items\":{");
        for (var m = 0; m < mods; m++)
            for (var i = 0; i < 300; i++)
            {
                if (m + i > 0) sb.Append(',');
                sb.Append("\"0x").Append((0x10000000 + m * 1000 + i).ToString("x8")).Append("\":{\"@name\":\"Furniture_Decoration_Mod").Append(m).Append("_Item_")
                    .Append(i).Append("\",\"durability.maxDurability\":").Append(250 + version).Append(",\"maxStackSize\":").Append(999 + i % 7)
                    .Append(",\"weight\":0.").Append(i % 9 + 1).Append('}');
            }
        sb.Append("},\"recipes\":{");
        for (var m = 0; m < mods; m++)
            for (var i = 0; i < 60; i++)
            {
                if (m + i > 0) sb.Append(',');
                sb.Append("\"0x").Append((0x20000000 + m * 1000 + i).ToString("x8")).Append("\":{\"@name\":\"Recipe_Furniture_Mod").Append(m).Append('_').Append(i)
                    .Append("\",\"craftingDuration\":").Append(1 + i % 5).Append(",\"inputs\":[{\"count\":").Append(2 + i % 4).Append(",\"item\":\"0x")
                    .Append((0x10000000 + m * 1000 + i).ToString("x8")).Append("\"},{\"count\":1,\"item\":\"0x2b0cf1d5\"}]}");
            }
        sb.Append("},\"templates\":{");
        for (var m = 0; m < mods; m++)
            for (var i = 0; i < 30; i++)
            {
                if (m + i > 0) sb.Append(',');
                sb.Append('"').Append(Guid(m + 100, i)).Append("\":{\"@name\":\"Prop_Furniture_Mod").Append(m).Append('_').Append(i)
                    .Append("\",\"Health.maxHealth\":").Append(100 + i).Append('}');
            }
        sb.Append("},\"buffs\":{");
        for (var m = 0; m < mods; m++)
            for (var i = 0; i < 20; i++)
            {
                if (m + i > 0) sb.Append(',');
                sb.Append("\"0x").Append((0x40000000 + m * 1000 + i).ToString("x8")).Append("\":{\"@name\":\"buff_mod").Append(m).Append('_').Append(i)
                    .Append("\",\"defaultLifeTime\":").Append(9 + i).Append('}');
            }
        return sb.Append("}}").ToString();
    }

    private static string Guid(int a, int b) => new Guid(0x0713a111 + a, (short)b, 0x5bea, 0x8e, 0x13, 0xd7, 0x5d, 0x5e, 0x72, 0xac, 0xd1).ToString();

    /// <summary>The time of one call of the server role's tick at a step that looks (a multiple of 25), in ms.</summary>
    private static double TimedTick(ulong step)
    {
        var t0 = Stopwatch.GetTimestamp();
        Tick(step);
        return Stopwatch.GetElapsedTime(t0).TotalMilliseconds;
    }

    // ---- the tests ----

    [Fact]
    public void An_unchanged_server_builds_its_document_once()
    {
        Setup(6);
        Join();
        _registryExport = ModsDocument(2);
        Look(25);
        Assert.Equal(1, _exports);
        var applied = AppliedDocuments.Count;  // the client applies a document in parts (its references after the rest)
        Assert.NotEqual(0, applied);
        for (ulong step = 50; step <= 300; step += 25)
        {
            Later(10.5);  // past the 10 s the periodic export waited for
            Look(step);
        }
        Assert.Equal(1, _exports);  // before host10s: one more export at every 10 s, 12 in all
        Assert.Equal(applied, AppliedDocuments.Count);
    }

    [Fact]
    public void A_value_only_change_still_reaches_the_client_within_ten_seconds()
    {
        Setup(6);
        Join();
        _registryExport = ModsDocument(1);
        Look(25);
        Later(30);
        _registryExport = ModsDocument(1, version: 1);  // a value of an existing field: same generation, same field count
        _exportRevision++;
        var applied = AppliedDocuments.Count;
        Look(50);  // the first change after a quiet while goes at the next look
        Assert.Equal(2, _exports);
        Assert.Contains(AppliedDocuments.Skip(applied), d => d.Contains("\"durability.maxDurability\":251", StringComparison.Ordinal));
        Later(2);
        _registryExport = ModsDocument(1, version: 2);
        _exportRevision++;
        Look(75);  // within 10 s of the last export: waits, as the periodic export did
        Assert.Equal(2, _exports);
        applied = AppliedDocuments.Count;
        Later(8.1);
        Look(100);  // 10 s after the last export
        Assert.Equal(3, _exports);
        Assert.Contains(AppliedDocuments.Skip(applied), d => d.Contains("\"durability.maxDurability\":252", StringComparison.Ordinal));
    }

    [Fact]
    public void Without_the_export_revision_the_server_still_exports_every_ten_seconds()
    {
        Setup(5);  // a kiln-content.dll without v6: nothing says when the export changed
        Join();
        _registryExport = ModsDocument(1);
        Look(25);
        Later(10.5);
        Look(50);
        Assert.Equal(2, _exports);
    }

    /// <summary>fafawanji's 18 mods: every look at the 10-second mark cost the whole build on the world tick (here the managed half
    /// alone, kiln-content's export being a fake that copies the text; sync_export_cost_test.sh times the native half). Now a look
    /// with nothing changed reads the revision and stops.</summary>
    [Fact]
    public void A_look_at_the_ten_second_mark_costs_under_5_ms_with_18_mods()
    {
        Setup(6);
        Join();
        _registryExport = ModsDocument(18);
        Look(25);  // the first build (a world start or a join), not a periodic one
        var times = new List<double>();
        for (ulong step = 50; step <= 225; step += 25)
        {
            Later(10.5);
            times.Add(TimedTick(step));
            _loop.Pump();
            ClientTick();
            _loop.Pump();
        }
        var worst = times.Skip(1).Max();  // the first timed look also pays its JIT
        Assert.True(worst < 5.0, $"host10s: the 10-second look cost {string.Join(", ", times.Select(t => t.ToString("F1", CultureInfo.InvariantCulture)))} ms " +
                                 $"with 18 mods ({_registryExport.Length / 1024} KiB)");
    }

    /// <summary>The managed half of one periodic export at each size of fafawanji's runs, with the old timing (a kiln-content.dll
    /// without the revision keeps it), against the look that replaces it: the export grows with the mods, the look does not.</summary>
    [Fact]
    public void The_export_grows_with_the_mods_and_the_look_does_not()
    {
        var report = new StringBuilder();
        double export18 = 0, look18 = 0;
        foreach (var mods in new[] { 0, 2, 3, 18, 36 })
        {
            var export = Median(5, mods, revision: false);
            var look = Median(5, mods, revision: true);
            report.Append(CultureInfo.InvariantCulture, $"{mods} mods ({ModsDocument(mods).Length / 1024} KiB): export {export:F2} ms, look {look:F3} ms; ");
            if (mods == 18) (export18, look18) = (export, look);
        }
        Assert.True(look18 < export18 / 10 && look18 < 5, "host10s: " + report);
    }

    private double Median(int periods, int mods, bool revision)
    {
        Dispose2();
        Setup(revision ? 6u : 5u);
        Join();
        _registryExport = ModsDocument(mods);
        Look(25);
        var times = new List<double>();
        for (var i = 0; i <= periods; i++)
        {
            Later(10.5);
            var step = 50 + (ulong)i * 25;
            times.Add(TimedTick(step));
            _loop.Pump();
            ClientTick();
            _loop.Pump();
        }
        times.RemoveAt(0);  // JIT
        times.Sort();
        return times[times.Count / 2];
    }

    /// <summary>Ends one sub-run of a test that sets up several (the peer leaves, the server forgets its state).</summary>
    private void Dispose2()
    {
        NetEngine.OnPeer(NetNative.PeerServer, false);
        NetEngine.OnPeer(Peer, false);
        typeof(ContentSync).GetMethod("ResetServer", BindingFlags.Static | BindingFlags.NonPublic)!.Invoke(null, ["tick cost sub-run ended"]);
        _loop.Pump();
    }
}
