// SPDX-License-Identifier: MIT
using System.Runtime.CompilerServices;

namespace Kiln;

// Public JumpType ids stay stable. Only this map supplies bytes to and interprets bytes from kiln.jump.
internal sealed class JumpTypes
{
    internal const string Type = "keen::actor::JumpType";
    private static readonly JumpType[] Public = Enum.GetValues<JumpType>();
    private static readonly ConditionalWeakTable<GameType, JumpTypes> Maps = new();
    private readonly byte[] _native = new byte[Public.Length];
    private readonly Dictionary<byte, JumpType> _public = new();
    private readonly string _reason;

    private JumpTypes(GameType type)
    {
        _reason = "";
        if (type.Kind != GameTypeKind.Enum || type.Size != sizeof(byte) || type.EnumValues.Count != type.FieldCount)
        {
            _reason = $"kiln.types has an incomplete or invalid {Type} on this build";
            return;
        }
        foreach (var id in Public)
        {
            var name = id.ToString();
            var values = type.EnumValues.Where(v => v.Name == name).ToArray();
            if (values.Length != 1)
            {
                _reason = $"kiln.types has {(values.Length == 0 ? "no" : "an ambiguous")} {Type}.{name} on this build";
                return;
            }
            var value = values[0].Value;
            // kiln.jump v1 accepts only the original candidate range (native jump_logic.h). Do not admit a map
            // the native listener would refuse. Widening that contract belongs to the native hook's lane.
            if (value < 0 || value >= Public.Length || !_public.TryAdd((byte)value, id))
            {
                _reason = $"kiln.types has an ambiguous or out-of-contract {Type}.{name} on this build";
                return;
            }
            _native[(byte)id] = (byte)value;
        }
    }

    internal static bool TryGet(out JumpTypes? map, out string why)
    {
        map = null;
        var type = GameTypes.Find(Type);
        if (type is null)
        {
            why = $"kiln.types has no {Type} on this build";
            return false;
        }
        var found = Maps.GetValue(type, t => new JumpTypes(t));
        why = found._reason;
        if (why.Length != 0) return false;
        map = found;
        return true;
    }

    internal bool TryPublic(byte value, out JumpType id) => _public.TryGetValue(value, out id);
    internal byte Native(JumpType id) => _native[(byte)id];
}
