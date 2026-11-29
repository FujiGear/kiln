// SPDX-License-Identifier: MIT
// The game's formulas behind the numbers a gear tooltip shows, shared by Kiln.Content's gear values (GearStats, Content.Gear) and
// Kiln.Blocks' item blocks (Compiler.DmgModFor, ArmorShare), so that "power 30" means the same everywhere. kiln.content's native
// "gear" pack section has the same numbers (native/services/content/gear.h); both are tested against the same round trips.
//
// The four constants are the game's, read through the balance registry (balance.gear: seed, creep, armorOffset,
// armorGradient; read-only fields, the game's own values; the Gate's one reader, dev.32 round 3 G3) once the registry's values
// are there (Follow, from Kiln.Blocks' check when content is ready). Before that (a mod's lowering at load) they are the
// numbers Kiln ships, which are the game's on every build Kiln knows (10, 0.15, 23, 15): a build that changes them is
// reported, and later computations follow the game.
//
// One damage solver (G6b): this is the only C# one (Kiln.Blocks' item blocks and Content.Gear call it; Compiler's and
// ItemCompiler's names forward to it), and native/services/content/gear.cpp is its C++ twin, the one the registry's
// items.power and items.armor.* formulas and the "gear" pack section solve with. Change both: GearAgreementTests and
// native registry_formulas_test pin the same hash of 10,000 vectors, and GearValuesTests.OldModsGearNumbersAreUnchanged
// pins what older mods write, bit for bit.
namespace Kiln;

internal static class GearMath
{
    /// <summary>The numbers Kiln ships: the game's on every build Kiln knows.</summary>
    internal const uint ShippedSeed = 10;
    internal const float ShippedCreep = 0.15f, ShippedArmorOffset = 23, ShippedArmorGradient = 15;

    // Fields, not constants: the float math runs as the game's does, not folded at compile time.
    private static uint _seed = ShippedSeed;
    private static float _creep = ShippedCreep, _armorOffset = ShippedArmorOffset, _armorGradient = ShippedArmorGradient;

    // The game's damage power: int(int(seed * creep * level + seed) * dmgMod * speedMod) (balance.gear.seed and .creep).
    internal static uint Seed => Volatile.Read(ref _seed);
    internal static float Creep => Volatile.Read(ref _creep);

    // The game's armour: round((gradient * level + offset) * distribution[kind]) (balance.gear.armorOffset and .armorGradient).
    internal static float ArmorOffset => Volatile.Read(ref _armorOffset);
    internal static float ArmorGradient => Volatile.Read(ref _armorGradient);

    /// <summary>The game's item levels (Kiln.Blocks' CheckLevel).</summary>
    internal const int MinLevel = 1, MaxLevel = 55;

    /// <summary>The game's four numbers as the balance registry resolves them.</summary>
    internal readonly record struct Curve(float Seed, float Creep, float ArmorOffset, float ArmorGradient)
    {
        /// <summary>The numbers Kiln ships.</summary>
        public static Curve Shipped => new(ShippedSeed, ShippedCreep, ShippedArmorOffset, ShippedArmorGradient);
        /// <summary>The damage numbers are the shipped ones.</summary>
        public bool DamageAsShipped => Seed == ShippedSeed && Math.Abs(Creep - ShippedCreep) <= 1e-6;
        /// <summary>The armour numbers are the shipped ones.</summary>
        public bool ArmorAsShipped => Math.Abs(ArmorOffset - ShippedArmorOffset) <= 1e-3 && Math.Abs(ArmorGradient - ShippedArmorGradient) <= 1e-3;
    }

    /// <summary>balance.gear's four numbers through the registry (the resolved view), or null with the reason
    /// (<paramref name="preparing"/>: the registry's values are being prepared; ask again off the tick thread).</summary>
    internal static Curve? FromRegistry(out string why, out bool preparing)
    {
        preparing = false;
        var v = new float[4];
        string[] fields = ["gear.seed", "gear.creep", "gear.armorOffset", "gear.armorGradient"];
        for (var i = 0; i < fields.Length; i++)
        {
            var rc = RegistryReads.Stable("balance", "game:balance", fields[i], out var node, out why);
            if (rc != RegistryReads.Ok)
            {
                preparing = why == "preparing";
                why = $"balance.{fields[i]}: {why}";
                return null;
            }
            if (RegistryReads.Number(node) is not { } d || !double.IsFinite(d))
            {
                why = $"balance.{fields[i]} is not a number: {node?.ToJsonString() ?? "null"}";
                return null;
            }
            v[i] = (float)d;
        }
        why = "";
        return new Curve(v[0], v[1], v[2], v[3]);
    }

    /// <summary>Later computations use the game's numbers. A seed that is not a whole number stays the shipped one (the
    /// formula's seed is whole); false then.</summary>
    internal static bool Follow(Curve c)
    {
        var whole = c.Seed >= 0 && c.Seed <= uint.MaxValue && c.Seed == MathF.Floor(c.Seed);
        if (whole) Volatile.Write(ref _seed, (uint)c.Seed);
        Volatile.Write(ref _creep, c.Creep);
        Volatile.Write(ref _armorOffset, c.ArmorOffset);
        Volatile.Write(ref _armorGradient, c.ArmorGradient);
        return whole;
    }

    /// <summary>The shipped numbers again (tests).</summary>
    internal static void Reset() => Follow(Curve.Shipped);

    /// <summary>The base of the damage power at a level (float, as the game).</summary>
    public static int BasePower(int level) => (int)(long)(Seed * Creep * level + Seed);

    /// <summary>The tooltip's damage: int(BasePower(level) * dmgMod * speedMod).</summary>
    public static int PowerOf(double dmgMod, double speedMod, int level)
    {
        var x = BasePower(level) * (float)dmgMod * (float)speedMod;
        return x <= 0 ? 0 : (int)x;
    }

    /// <summary>The dmgMod that makes a level's power (with speedMod 1) this number, as the tooltip shows it.</summary>
    public static double DmgModFor(int power, int level) => (power + 0.5) / BasePower(level);

    /// <summary>The dmgMod that makes the tooltip show this power at this level and speed.</summary>
    public static double DmgModFor(int power, int level, double speedMod) => (power + 0.5) / (BasePower(level) * speedMod);

    /// <summary>The tooltip's armour of one kind at a level.</summary>
    public static int ArmorOf(double share, int level) =>
        (int)MathF.Round((ArmorGradient * level + ArmorOffset) * (float)share, MidpointRounding.AwayFromZero);

    /// <summary>The share of one armour kind that makes the tooltip show this armour at this level.</summary>
    public static double ArmorShare(int armor, int level) => armor / (ArmorGradient * level + ArmorOffset);
}
