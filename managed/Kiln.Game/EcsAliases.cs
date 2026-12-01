// SPDX-License-Identifier: MIT
// Hand-written. The fallback reads of a build's aliases (docs/kiln/typegen.md §7): the generated part (written by
// tools/typegen/typegen.py into Kiln.Game.Ecs.g.cs only when the build's alias table has one) fills the list; without one
// the partial method has no body and the list stays empty.
namespace Kiln;

/// <summary>Where an alias reads the entity's template value instead of its own component, as the game does: on
/// server 27054986 the pickup helper takes the template's <c>RuntimePickupItem</c> when the pickup's own
/// <c>DynamicRuntimePickupItem</c> holds item id 0 (a pickup placed from a template), so <c>Ecs.PickupItem</c> does too.</summary>
internal static partial class EcsAliases
{
    /// <summary>An alias's fallback: the template component (short name, qualified name) and the bytes of the struct
    /// whose zero sends the read there.</summary>
    internal sealed record Fallback(string Template, string TemplateQn, int When, int WhenSize);

    static partial void Fallbacks(Dictionary<Type, Fallback> into);

    private static readonly Dictionary<Type, Fallback> _all = Make();

    private static Dictionary<Type, Fallback> Make()
    {
        var d = new Dictionary<Type, Fallback>();
        Fallbacks(d);
        return d;
    }

    /// <summary>The fallback of a generated type, or null (every type of a Kiln.Game without one).</summary>
    internal static Fallback? Of(Type type) => _all.Count == 0 ? null : _all.GetValueOrDefault(type);

    /// <summary>Tests: the fallbacks of this assembly.</summary>
    internal static IReadOnlyDictionary<Type, Fallback> All => _all;

    /// <summary>After a typed read of <typeparamref name="T"/>: where its alias falls back and the value read holds zero
    /// in the fallback's bytes, the entity's template value of the fallback's component instead (the first-use check
    /// compared that type with the game's too). Tick thread, as the read.</summary>
    internal static unsafe bool Apply<T>(global::Kiln.EntityId entity, ref T value) where T : unmanaged
    {
        if (Of(typeof(T)) is not { } f) return true;
        if (f.When < 0 || f.WhenSize <= 0 || f.When > sizeof(T) - f.WhenSize) return false;
        fixed (T* p = &value)
            if (new ReadOnlySpan<byte>((byte*)p + f.When, f.WhenSize).ContainsAnyExcept((byte)0)) return true;
        if (!global::Kiln.World.TryReadTemplate(entity, f.Template, out T template)) return false;
        value = template;
        return true;
    }

    /// <summary>Why World.Update cannot change <paramref name="type"/> on this build, or null. Update edits the entity's
    /// own component in place, inside the game's step; where an alias falls back to the template, that component holds
    /// zero and the game reads the template, so the change would not do what it did before.</summary>
    internal static string? UpdateWhyNot(Type type) => Of(type) is { } f
        ? $"{type.FullName} falls back to the entity's template value of {f.TemplateQn} on this game build where its own " +
          $"component holds zero, which World.Update cannot see: read it with Ecs.TryGet and write it whole with World.Write"
        : null;
}
