// SPDX-License-Identifier: MIT
using System.Collections.Immutable;
using System.Runtime.CompilerServices;

namespace Kiln;

/// <summary>Only a reader's named fields: a failed probe cannot hold unrelated readers of the same type.</summary>
internal sealed class ReflectedShape(string typeName, params (string Path, int Size)[] fields)
{
    // Immutable: one resolved layout is shared by every reader of the backend.
    internal sealed record Layout(int Size, ImmutableArray<int> Offsets, string? Why = null);
    private readonly ConditionalWeakTable<IKilnBackend, Lazy<Layout>> _layouts = new();
    // Kept: a lambda over Load captures this, so writing it inline would allocate a delegate at every read.
    private ConditionalWeakTable<IKilnBackend, Lazy<Layout>>.CreateValueCallback? _create;
    internal Layout Get() => _layouts.GetValue(Backend.Current, _create ??= _ => new Lazy<Layout>(Load)).Value;

    private Layout Load()
    {
        try
        {
            var root = GameTypes.Find(typeName);
            if (root is null || root.QualifiedName != typeName || root.Kind != GameTypeKind.Struct || root.Size <= 0)
                return new(0, [], $"kiln.types has no readable {typeName} struct on this build");
            var offsets = new int[fields.Length];
            for (var i = 0; i < fields.Length; i++)
            {
                var probe = fields[i];
                var type = root;
                var offset = 0;
                foreach (var name in probe.Path.Split('.'))
                {
                    if (type.Kind != GameTypeKind.Struct || type.Fields.Count != type.FieldCount)
                        return new(0, [], $"kiln.types cannot read {typeName}.{probe.Path}: incomplete struct {type.QualifiedName}");
                    var matches = type.AllFields.Where(f => f.Name == name).ToArray();
                    if (matches.Length != 1)
                        return new(0, [], $"kiln.types has no unique {typeName}.{probe.Path} on this build");
                    var field = matches[0];
                    if (field.Offset < 0 || field.Offset > type.Size || field.Type.Size > type.Size - field.Offset)
                        return new(0, [], $"kiln.types has an out-of-bounds {typeName}.{probe.Path} on this build");
                    offset = checked(offset + field.Offset);
                    type = field.Type.Resolved;
                }
                if (type.Size != probe.Size || offset < 0 || offset > root.Size || type.Size > root.Size - offset ||
                    type.Kind is not (>= GameTypeKind.Bool and <= GameTypeKind.S64 or GameTypeKind.Enum or >= GameTypeKind.Bitmask8 and <= GameTypeKind.Bitmask64))
                    return new(0, [], $"kiln.types cannot read {typeName}.{probe.Path} as an integer of {probe.Size} bytes on this build");
                offsets[i] = offset;
            }
            return new(root.Size, ImmutableArray.Create(offsets));
        }
        catch (Exception e) when (e is NotSupportedException or ArgumentException or OverflowException)
        {
            return new(0, [], $"kiln.types cannot read {typeName}: {e.Message}");
        }
    }
}
