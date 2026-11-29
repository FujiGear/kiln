// SPDX-License-Identifier: MIT
// Held taming refunds through the Gate save (owner 11-27; lane G7, docs/kiln/services/gate.md): the refunds Kiln holds for an
// owner who was away when an attempt ended live in the Gate's petState, field taming.heldRefunds, one list per taming mod
// (the mod whose definition the attempt ran), written under that mod's owner with removal Keep. The Gate saves the list with
// the world (G1b's gate/ bundles) and hands it back to kiln.pets' binder at the next load; Kiln.Taming reads it back when the
// new world session starts and goes on with each hold: the time it had left, the same owner, the same items. A restart is
// another world session and another kiln.item_costs ledger, so a restored receipt is given back as new items (Items.Give):
// stacks only; a gear durability cost has no way back after a restart (it is refused, NothingToRefund, and reported).
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace Kiln;

/// <summary>One taming mod's held refunds as the Gate keeps them (petState[pet:&lt;the mod's hold record&gt;].taming.heldRefunds).</summary>
internal sealed class TamingGateStore : ITamingHeldStore
{
    /// <summary>Writes a mod's list (list ops JSON) under the mod's owner; false: the Gate did not take it.</summary>
    internal Func<string, string, bool> Write { get; init; } = static (_, _) => false;
    /// <summary>Reads a mod's list (a JSON array), null when the Gate has none to give.</summary>
    internal Func<string, string?> Read { get; init; } = static _ => null;
    /// <summary>The engine's clock and the mods that define tamings now.</summary>
    internal Func<double> Now { get; init; } = static () => 0;
    internal Func<IEnumerable<string>> Mods { get; init; } = static () => [];

    // how long a new world session waits for the Gate's restored lists (the load hands them back at a turn after the world loads)
    internal const double RestoreWindowSeconds = 120;

    private readonly Dictionary<TameAttemptId, (string Mod, TamingHeldRefunds Hold)> _holds = new();
    private readonly HashSet<string> _restored = new(StringComparer.Ordinal);
    private ulong _epoch;
    private double _since = double.NaN;

    /// <summary>The definition's mod (definition ids are "&lt;mod&gt;:&lt;name&gt;").</summary>
    internal static string ModOf(string definition) => definition.Split(':', 2) is [var m, _] && m.Length > 0 ? m : "kiln";

    /// <summary>The 128-bit record id of a mod's holds, and the 64-bit Gate key kiln.pets folds it to.</summary>
    internal static Guid RecordOf(string mod) => new(SHA256.HashData(Encoding.UTF8.GetBytes("kiln.taming/held/" + mod.ToLowerInvariant()))[..16]);
    internal static ulong KeyOf(Guid record)
    {
        Span<byte> b = stackalloc byte[16];
        record.TryWriteBytes(b);
        var lo = BitConverter.ToUInt64(b[..8]);
        var hi = BitConverter.ToUInt64(b[8..]);
        var k = lo ^ unchecked(hi * 0x9E3779B97F4A7C15UL);
        return k == 0 ? 1 : k;
    }
    internal static string RefOf(string mod) => $"petState[pet:{RecordOf(mod):D}].taming.heldRefunds";

    public IReadOnlyList<TamingHeldRefunds> Load() => _holds.Values.Select(v => v.Hold).ToArray();

    public void Save(TamingHeldRefunds hold)
    {
        var mod = ModOf(hold.Definition);
        _holds[hold.Attempt] = (mod, hold);
        Flush(mod);
    }

    public void Remove(TameAttemptId attempt)
    {
        if (!_holds.Remove(attempt, out var was)) return;
        Flush(was.Mod);
    }

    public IReadOnlyList<TamingHeldRefunds> Restore(ulong epoch, double now)
    {
        if (epoch != _epoch)
        {
            _epoch = epoch;
            _since = now;
            _restored.Clear();
        }
        if (epoch == 0 || now - _since > RestoreWindowSeconds) return [];
        var back = new List<TamingHeldRefunds>();
        foreach (var mod in Mods().Distinct(StringComparer.Ordinal))
        {
            if (_restored.Contains(mod)) continue;
            string? json;
            try { json = Read(mod); }
            catch (Exception e) when (e is KilnUnavailableException or InvalidOperationException) { json = null; }
            if (string.IsNullOrEmpty(json) || json == "[]") continue;  // nothing (yet): asked again until the window ends
            _restored.Add(mod);
            foreach (var h in Parse(json, epoch, now))
                if (!_holds.ContainsKey(h.Attempt))
                {
                    _holds[h.Attempt] = (mod, h);
                    back.Add(h);
                }
        }
        return back;
    }

    // a mod's list as the Gate keeps it (the whole list each time; an empty list clears it)
    private void Flush(string mod)
    {
        // a list not restored yet in this session is not overwritten (its saved holds would be lost) while the window runs
        if (!_restored.Contains(mod) && !double.IsNaN(_since) && Now() - _since <= RestoreWindowSeconds && Read(mod) is { Length: > 2 })
            return;
        var now = Now();
        var mine = _holds.Values.Where(v => v.Mod == mod).SelectMany(v => Record(v.Hold, now)).ToArray();  // one element per receipt
        _restored.Add(mod);
        Write(mod, mine.Length == 0 ? """{"clear":true}""" : JsonSerializer.Serialize(new { set = mine }, Json));
    }

    // ---- the record (each element one paid receipt still held, with the hold it belongs to) ----

    private sealed record Element
    {
        [JsonPropertyName("item")] public string Item { get; init; } = "";
        [JsonPropertyName("taken")] public int Taken { get; init; }
        [JsonPropertyName("requested")] public int Requested { get; init; }
        [JsonPropertyName("kind")] public string Kind { get; init; } = "";
        [JsonPropertyName("request")] public Guid Request { get; init; }
        [JsonPropertyName("attempt")] public Guid Attempt { get; init; }
        [JsonPropertyName("steamId")] public ulong SteamId { get; init; }
        [JsonPropertyName("character")] public Guid Character { get; init; }
        [JsonPropertyName("definition")] public string Definition { get; init; } = "";
        [JsonPropertyName("secondsLeft")] public double SecondsLeft { get; init; }
    }

    private static readonly JsonSerializerOptions Json = new() { DefaultIgnoreCondition = JsonIgnoreCondition.Never };

    private static IEnumerable<Element> Record(TamingHeldRefunds h, double now) => h.Paid.Select(p => new Element
    {
        Item = "0x" + p.Item.Value.ToString("x8"), Taken = p.Taken, Requested = p.Requested, Kind = p.Kind.ToString(), Request = p.RequestId,
        Attempt = h.Attempt.Value, SteamId = h.Owner.SteamId, Character = h.Owner.CharacterId, Definition = h.Definition,
        SecondsLeft = Math.Max(0, h.Until - now),
    });

    // a saved list -> holds of this world session: the time they had left from now; receipts of no ledger of this process
    internal static IReadOnlyList<TamingHeldRefunds> Parse(string json, ulong epoch, double now)
    {
        Element[] rows;
        try { rows = JsonSerializer.Deserialize<Element[]>(json, Json) ?? []; }
        catch (JsonException) { return []; }
        var holds = new List<TamingHeldRefunds>();
        foreach (var g in rows.Where(r => r.Attempt != Guid.Empty && r.Item.StartsWith("0x", StringComparison.Ordinal)).GroupBy(r => r.Attempt))
        {
            var first = g.First();
            var paid = g.Select(r => new CostReceipt(new ItemId(Convert.ToUInt32(r.Item[2..], 16)), r.Requested, r.Taken, true)
            {
                RequestId = r.Request, Kind = Enum.TryParse<CostKind>(r.Kind, out var k) ? k : CostKind.StackTake, WorldEpoch = 0,
            }).ToArray();
            holds.Add(new TamingHeldRefunds
            {
                Attempt = new TameAttemptId(g.Key), Owner = new PlayerRef(first.SteamId, first.Character, EntityRef.None), Definition = first.Definition,
                WorldEpoch = epoch, Until = now + first.SecondsLeft, Paid = paid,
            });
        }
        return holds;
    }
}
