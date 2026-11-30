// SPDX-License-Identifier: MIT
// A read-only spell combat preview (GitHub issue 166, Spellbook): what a spell cast with a given owned staff would deal,
// the staff substituted into one snapshot of the caster's gear, talents and effects, without casting, equipping, paying,
// spawning an impact or advancing anything. Kiln computes what it has mapped (the hit's damage config by the game's own
// formula, docs/re/abilities.md section 2 and docs/re/creatures.md section 16) and names every other part as a structured
// gap (not mapped on this build, or not applicable), never a guess. Guide: docs/kiln/services/abilities.md "Spell combat
// preview".
using System.Buffers.Binary;

namespace Kiln;

/// <summary>How a <see cref="CombatPreview.PreviewSpell"/> ended. Since 0.2.0-dev.32.1.</summary>
public enum SpellPreviewStatus
{
    /// <summary>Evaluated against the context of the revision asked for.</summary>
    Ok = 0,
    /// <summary>The caster's context changed since the revision the caller holds (<see cref="SpellCombatPreview.ContextRevision"/>
    /// is the current one): ask again.</summary>
    StaleContext = 1,
    /// <summary>The staff ref names no item now, or another item (a stale stamp).</summary>
    StaleStaff = 2,
    /// <summary>The staff is not in the caster's own inventories or storages.</summary>
    NotOwned = 3,
    /// <summary>The staff is not a staff (an item with damage of its own that casts the spell it is given).</summary>
    NotAStaff = 4,
    /// <summary>The spell is not a spell item (an item of the spell equipment slot).</summary>
    NotASpell = 5,
    /// <summary>The caster is not a player character Kiln can read.</summary>
    NotAPlayer = 6,
}

/// <summary>Why a <see cref="PreviewValue"/> has no number. Since 0.2.0-dev.32.1.</summary>
public enum PreviewGap
{
    /// <summary>It has a number.</summary>
    None = 0,
    /// <summary>The game computes it in code Kiln has not mapped on this build: no number rather than a guess.</summary>
    NotMapped = 1,
    /// <summary>It does not apply (a healing spell has no damage; a refused preview has no values).</summary>
    NotApplicable = 2,
}

/// <summary>One number of a preview with its unit, or the reason it has none. Since 0.2.0-dev.32.1.</summary>
/// <param name="Value">The number; null when <paramref name="Gap"/> says why not.</param>
/// <param name="Unit">What it counts (<c>damage points per hit</c>, <c>probability (0-1)</c>, <c>s</c>, ...).</param>
/// <param name="Gap">None, or why there is no number.</param>
/// <param name="Why">The reason in words; null when there is a number.</param>
public readonly record struct PreviewValue(double? Value, string Unit, PreviewGap Gap, string? Why)
{
    /// <summary>True when <see cref="Value"/> is a number.</summary>
    public bool Known => Value.HasValue;

    internal static PreviewValue Of(double value, string unit) => new(value, unit, PreviewGap.None, null);
    internal static PreviewValue NotMapped(string unit, string why) => new(null, unit, PreviewGap.NotMapped, why);
    internal static PreviewValue NotApplicable(string unit, string why) => new(null, unit, PreviewGap.NotApplicable, why);
}

/// <summary>The target a preview assumes. Since 0.2.0-dev.32.1.</summary>
public enum SpellTargetKind
{
    /// <summary>One eligible, dry target with no armour and no susceptibility, hit by a new cast at the first legal step, the
    /// caster with enough resources and full charge.</summary>
    Neutral = 0,
}

/// <summary>The target of a preview (only <see cref="Neutral"/> in this release). Since 0.2.0-dev.32.1.</summary>
/// <param name="Kind">The kind of target.</param>
public sealed record SpellTargetProfile(SpellTargetKind Kind)
{
    /// <summary>One eligible, dry, neutral target (no armour, no susceptibility).</summary>
    public static SpellTargetProfile Neutral { get; } = new(SpellTargetKind.Neutral);
}

/// <summary>What a preview took into account, or names as left out. Since 0.2.0-dev.32.1.</summary>
public enum PreviewEffectKind
{
    /// <summary>The staff's power at its level.</summary>
    Staff,
    /// <summary>The spell's power at its level and its kinds of damage.</summary>
    Spell,
    /// <summary>A perk of the staff.</summary>
    Perk,
    /// <summary>The staff's gem.</summary>
    Gem,
    /// <summary>The caster's attributes (magic damage, the attribute the spell scales with), from gear and effects.</summary>
    CasterAttributes,
    /// <summary>The caster's talents.</summary>
    Talent,
    /// <summary>The caster's effects (buffs, food).</summary>
    Buff,
    /// <summary>The target.</summary>
    Target,
}

/// <summary>One input of a preview: included in its numbers, or named as left out with the reason. Since 0.2.0-dev.32.1.</summary>
/// <param name="Id">Kiln's id of the thing (an items or perks registry id, or a kind such as <c>caster.attributes</c>).</param>
/// <param name="DisplayName">Its name for players, never null or empty.</param>
/// <param name="DisplayNameSource">Where <paramref name="DisplayName"/> comes from.</param>
/// <param name="Kind">What kind of input it is.</param>
/// <param name="Included">True when the numbers include it.</param>
/// <param name="Detail">What it adds, or why it is left out.</param>
public sealed record PreviewEffect(string Id, string DisplayName, DisplayNameSource DisplayNameSource, PreviewEffectKind Kind, bool Included, string Detail);

/// <summary>The part of a hit of one kind of damage. Since 0.2.0-dev.32.1.</summary>
/// <param name="Kind">The kind (cut to poison).</param>
/// <param name="Damage">Damage points per hit of that kind.</param>
public readonly record struct SpellDamagePart(GearDamageKind Kind, double Damage);

/// <summary>The caster's context a preview is evaluated against: one revision of the worn gear, the held item, the talents
/// and the effects. Since 0.2.0-dev.32.1.</summary>
/// <param name="Actor">The caster.</param>
/// <param name="Revision">The revision: any change of those parts is another (a 64-bit hash of their canonical bytes).</param>
/// <param name="WornItems">How many equipment slots hold an item.</param>
/// <param name="Talents">How many talents are unlocked.</param>
/// <param name="Effects">How many effects are on the caster.</param>
public sealed record CombatPreviewContext(EntityId Actor, ulong Revision, int WornItems, int Talents, int Effects);

/// <summary>
/// What <see cref="CombatPreview.PreviewSpell"/> found: the numbers Kiln has mapped, each with its unit, and the others as
/// gaps with their reason; the inputs it took into account and those it names as left out. Read-only: nothing was cast,
/// equipped, paid or spawned. Since 0.2.0-dev.32.1.
/// </summary>
/// <param name="Status">Ok, or why not.</param>
/// <param name="Reason">Why, for anything but Ok (it starts with the status: <c>StaleContext: ...</c>).</param>
/// <param name="Actor">The caster.</param>
/// <param name="ContextRevision">The context's current revision (also on a refusal: ask again with it).</param>
/// <param name="Staff">The staff.</param>
/// <param name="StaffDisplayName">The staff's name for players.</param>
/// <param name="StaffDisplayNameSource">Where it comes from.</param>
/// <param name="StaffLevel">The staff's level.</param>
/// <param name="StaffPower">The staff's power at that level (the game's formula).</param>
/// <param name="Spell">The spell item.</param>
/// <param name="SpellDisplayName">The spell's name for players.</param>
/// <param name="SpellDisplayNameSource">Where it comes from.</param>
/// <param name="SpellLevel">The spell's level used.</param>
/// <param name="SpellPower">The spell's power at that level.</param>
/// <param name="HitDamage">The hit's damage per kind (cut to poison), as the game writes the hit's damage config.</param>
/// <param name="BaseHitDamage">Their sum, damage points per hit, before the caster's attributes, critical hits and the target.</param>
/// <param name="CritProbability">The chance of a critical hit (0-1).</param>
/// <param name="CritFactor">The damage factor of a critical hit.</param>
/// <param name="CritDamage">The damage of a critical hit.</param>
/// <param name="ExpectedDamagePerCycle">The expected damage of one cast (all its hits, critical hits weighted).</param>
/// <param name="CastInterval">The time from one legal cast start to the next.</param>
/// <param name="Effects">The inputs: included, or named as left out.</param>
public sealed record SpellCombatPreview(SpellPreviewStatus Status, string? Reason, EntityId Actor, ulong ContextRevision,
    ItemInstanceRef Staff, string StaffDisplayName, DisplayNameSource StaffDisplayNameSource, int StaffLevel, int StaffPower,
    ItemId Spell, string SpellDisplayName, DisplayNameSource SpellDisplayNameSource, int SpellLevel, int SpellPower,
    IReadOnlyList<SpellDamagePart> HitDamage, PreviewValue BaseHitDamage, PreviewValue CritProbability, PreviewValue CritFactor,
    PreviewValue CritDamage, PreviewValue ExpectedDamagePerCycle, PreviewValue CastInterval,
    IReadOnlyList<PreviewEffect> Effects) : IKilnResult
{
    /// <summary>The hit's damage per kind (a copy).</summary>
    public IReadOnlyList<SpellDamagePart> HitDamage { get; init; } = Array.AsReadOnly(HitDamage.ToArray());

    /// <summary>The inputs (a copy).</summary>
    public IReadOnlyList<PreviewEffect> Effects { get; init; } = Array.AsReadOnly(Effects.ToArray());

    /// <summary>True for <see cref="SpellPreviewStatus.Ok"/>.</summary>
    public bool Ok => Status == SpellPreviewStatus.Ok;

    internal static SpellCombatPreview Refused(SpellPreviewStatus status, string why, EntityId actor, ulong revision, ItemInstanceRef staff, ItemId spell)
    {
        var none = PreviewValue.NotApplicable("", "the preview was refused");
        var (staffName, staffSource) = DisplayNames.Item(staff.Item.Value, null);
        var (spellName, spellSource) = DisplayNames.Item(spell.Value, null);
        return new SpellCombatPreview(status, $"{status}: {why}", actor, revision, staff, staffName, staffSource, 0, 0, spell, spellName, spellSource, 0, 0, [],
            none with { Unit = CombatPreview.HitUnit }, none with { Unit = "probability (0-1)" }, none with { Unit = "factor" }, none with { Unit = CombatPreview.HitUnit },
            none with { Unit = "damage points per cast" }, none with { Unit = "s" }, []);
    }
}

/// <summary>A preview's inputs as gathered (pure data; the unit tests build them by hand).</summary>
internal sealed record SpellPreviewInput(EntityId Actor, ulong Revision, ItemInstanceRef Staff, string StaffDisplayName, DisplayNameSource StaffDisplayNameSource,
    int StaffLevel, int StaffUnlocked, ItemId StaffGem, PreviewItemDamage StaffDamage, ItemId Spell, string SpellDisplayName,
    DisplayNameSource SpellDisplayNameSource, int SpellLevel, PreviewItemDamage SpellDamage, IReadOnlyList<PreviewPerk> StaffPerks,
    SpellTargetProfile Target, int WornItems, int Talents, int Effects)
{
    /// <summary>The staff's and the spell's items registry ids (<c>game:&lt;debug name&gt;</c>); null: the item ids' hex form.</summary>
    public string? StaffKilnId { get; init; }
    public string? SpellKilnId { get; init; }
    /// <summary>The staff's gem's items registry id; null: the item id's hex form.</summary>
    public string? GemKilnId { get; init; }
}

/// <summary>An item's power at the level used (Kiln.Content's damage solver, GearStats.PowerAt) and its damage shares.</summary>
internal sealed record PreviewItemDamage(int Power, IReadOnlyDictionary<GearDamageKind, double> Shares);

/// <summary>One perk of the staff, in enhancement-slot order: its damage shares when it is a simple damage perk.</summary>
internal sealed record PreviewPerk(uint Id, string KilnId, string DisplayName, DisplayNameSource DisplayNameSource, bool DamageModifier,
    IReadOnlyDictionary<GearDamageKind, double> Shares)
{
    /// <summary>Its place in the staff type's perk list (ItemInfo.perkIds): the game unlocks the first
    /// <c>unlockedPerks</c> places, empty and unknown ones included; -1: its place in the list given.</summary>
    public int Slot { get; init; } = -1;
}

/// <summary>One worn item as the context revision reads it.</summary>
internal sealed record PreviewWorn(EquipmentSlot Slot, ItemInstanceRef Item, int Level, int Unlocked, ItemId Gem);

/// <summary>What a context revision covers (pure data).</summary>
internal sealed record CombatPreviewContextParts(EntityId Actor, IReadOnlyList<PreviewWorn> Worn, ItemInstanceRef Held,
    IReadOnlyList<(uint Node, int Level)> Talents, IReadOnlyList<(uint Buff, int Level)> Effects);

/// <summary>
/// Read-only previews of combat: <see cref="PreviewSpell"/> (GitHub issue 166). Server side, tick thread, host first
/// (the server's own world; a joined client has no route yet). Since 0.2.0-dev.32.1.
/// </summary>
public static class CombatPreview
{
    internal const string HitUnit = "damage points per hit";

    // the hit kinds the game's damage writer adds (docs/re/creatures.md section 16): healing and the whole-number kinds
    // (wood, stone, metal, explosion) are not hit damage
    private static readonly GearDamageKind[] HitKinds =
        [GearDamageKind.Cut, GearDamageKind.Pierce, GearDamageKind.Blunt, GearDamageKind.Fire, GearDamageKind.Ice, GearDamageKind.Shroud, GearDamageKind.Lightning,
         GearDamageKind.Poison];

    /// <summary>
    /// The context of <paramref name="actor"/> now: the revision of the worn gear (each item, its level, unlocked
    /// enhancements and gem), the held item, the unlocked talents and the effects on the caster. Pass the revision to
    /// <see cref="PreviewSpell"/>: a preview of another revision is refused, so a stale preview is never shown as current.
    /// </summary>
    /// <param name="actor">The caster (a player character).</param>
    /// <returns>The context; null when the actor is not a player character Kiln can read.</returns>
    /// <exception cref="InvalidOperationException">Not on the tick thread.</exception>
    /// <exception cref="KilnUnavailableException">Item instances are off (<c>items.instances</c>).</exception>
    [ServerOnly]
    [TickThreadOnly]
    public static CombatPreviewContext? Context(EntityId actor)
    {
        Services.RequireTickThread("CombatPreview.Context");
        if (actor.IsNone) return null;
        var parts = PartsOf(actor);
        return parts is null ? null : new CombatPreviewContext(actor, RevisionOf(parts), parts.Worn.Count, parts.Talents.Count, parts.Effects.Count);
    }

    /// <summary>
    /// What a cast of <paramref name="spell"/> with the owned <paramref name="staff"/> would deal, the staff substituted
    /// into the caster's context of <paramref name="expectedContextRevision"/> (equipped or not), on
    /// <paramref name="target"/>. Read-only: no cast, no equip, no payment, no impact, no simulation step, no event.
    /// Numbers Kiln has mapped come with their unit; the rest are gaps with their reason (<see cref="PreviewGap"/>):
    /// in this release the hit's damage per kind (the game's damage config: the staff's and the spell's power at their
    /// levels, times the spell's kinds of damage plus the shares of the staff's unlocked simple damage perks); the caster's
    /// attributes, critical hits, the cast cycle and the interval between casts are not mapped yet.
    /// </summary>
    /// <param name="actor">The caster (a player character).</param>
    /// <param name="staff">An owned staff (in the caster's backpack, worn or held, or in one of the caster's storages), with its kiln.items stamp.</param>
    /// <param name="spell">The spell item.</param>
    /// <param name="spellRank">The spell's level to evaluate at; 0: the spell item's own (its level range's lowest).</param>
    /// <param name="target">The target (<see cref="SpellTargetProfile.Neutral"/>).</param>
    /// <param name="expectedContextRevision">The revision of <see cref="Context"/> the caller shows.</param>
    /// <returns>The preview; a refusal is a result (<see cref="SpellPreviewStatus"/>), with the current revision.</returns>
    /// <exception cref="ArgumentException">A none actor, staff or spell, a negative rank, or a null target.</exception>
    /// <exception cref="InvalidOperationException">Not on the tick thread.</exception>
    /// <exception cref="KilnUnavailableException">Item instances (<c>items.instances</c>) or the content registries are off.</exception>
    /// <example><code>
    /// var ctx = CombatPreview.Context(player)!;
    /// var p = CombatPreview.PreviewSpell(player, staffRef, fireball, 0, SpellTargetProfile.Neutral, ctx.Revision);
    /// if (p.Ok) label.Text = $"{p.BaseHitDamage.Value:0} per hit (crit: {(p.CritProbability.Known ? p.CritProbability.Value : "n/a")})";
    /// </code></example>
    [ServerOnly]
    [TickThreadOnly]
    public static SpellCombatPreview PreviewSpell(EntityId actor, ItemInstanceRef staff, ItemId spell, int spellRank, SpellTargetProfile target,
        ulong expectedContextRevision)
    {
        Services.RequireTickThread("CombatPreview.PreviewSpell");
        if (actor.IsNone) throw new ArgumentException("no actor", nameof(actor));
        if (staff.IsNone) throw new ArgumentException("no staff", nameof(staff));
        if (spell.IsNone) throw new ArgumentException("no spell", nameof(spell));
        ArgumentOutOfRangeException.ThrowIfNegative(spellRank);
        ArgumentNullException.ThrowIfNull(target);
        var parts = PartsOf(actor);
        if (parts is null) return SpellCombatPreview.Refused(SpellPreviewStatus.NotAPlayer, $"{actor} is not a player character Kiln can read", actor, 0, staff, spell);
        var revision = RevisionOf(parts);
        if (revision != expectedContextRevision)
            return SpellCombatPreview.Refused(SpellPreviewStatus.StaleContext, $"the caster's context is revision {revision:x16}, not {expectedContextRevision:x16}",
                actor, revision, staff, spell);
        var info = ItemInstances.Read(staff);
        if (info is not { } at) return SpellCombatPreview.Refused(SpellPreviewStatus.StaleStaff, $"{staff.Entity.Id} is not that staff now (gone, or a stale stamp)", actor, revision, staff, spell);
        if (!Owned(actor, at.Location.Holder))
            return SpellCombatPreview.Refused(SpellPreviewStatus.NotOwned, $"the staff lies in {at.Location.Holder}, not in the caster's inventories or storages", actor, revision, staff, spell);
        var staffEntry = Content.Items.Get(staff.Item);
        var staffGear = staffEntry is null ? null : Content.Gear(staffEntry);
        if (staffEntry is null || staffGear is not { HasDamage: true } || !IsStaff(staffEntry))
            return SpellCombatPreview.Refused(SpellPreviewStatus.NotAStaff, $"{staff.Item} is not a staff (an item with damage of its own that casts the spell it is given)", actor, revision, staff, spell);
        var spellInfo = Items.Get(spell);
        var spellEntry = Content.Items.Get(spell);
        var spellGear = spellEntry is null ? null : Content.Gear(spellEntry);
        if (spellInfo is null || spellInfo.EquipSlot != 7 || spellGear is not { HasDamage: true })
            return SpellCombatPreview.Refused(SpellPreviewStatus.NotASpell, $"{spell} is not a spell item (the spell equipment slot, with damage of its own)", actor, revision, staff, spell);
        var staffLevel = Math.Max(1, at.Record.Level);
        var spellLevel = spellRank > 0 ? spellRank : spellGear.Level;
        var (staffName, staffSource) = (staffEntry.DisplayName, staffEntry.DisplayNameSource);
        var input = new SpellPreviewInput(actor, revision, staff, staffName, staffSource, staffLevel, at.Record.PerksUnlocked, at.Record.Gem,
            new PreviewItemDamage(staffGear.PowerAt(staffLevel), SharesOf(staffGear)), spell, spellInfo.DisplayName, spellInfo.DisplayNameSource, spellLevel,
            new PreviewItemDamage(spellGear.PowerAt(spellLevel), SharesOf(spellGear)), PerksOf(staffEntry), target,
            parts.Worn.Count, parts.Talents.Count, parts.Effects.Count)
        {
            StaffKilnId = KilnIdOf(staffEntry.Name), SpellKilnId = KilnIdOf(spellEntry!.Name),
            GemKilnId = at.Record.Gem.IsNone || Content.Items.Get(at.Record.Gem) is not { } gemEntry ? null : KilnIdOf(gemEntry.Name),
        };
        return Evaluate(input);
    }

    /// <summary>The preview of gathered inputs (pure).</summary>
    internal static SpellCombatPreview Evaluate(SpellPreviewInput x)
    {
        var effects = new List<PreviewEffect>
        {
            new(x.StaffKilnId ?? x.Staff.Item.ToString(), x.StaffDisplayName, x.StaffDisplayNameSource, PreviewEffectKind.Staff, true,
                $"power {x.StaffDamage.Power} at level {x.StaffLevel} (substituted for the held weapon)"),
            new(x.SpellKilnId ?? x.Spell.ToString(), x.SpellDisplayName, x.SpellDisplayNameSource, PreviewEffectKind.Spell, true,
                $"power {x.SpellDamage.Power} at level {x.SpellLevel}, its kinds of damage"),
        };
        // the shares a hit is dealt in: the spell's, the staff's, and those of the staff's unlocked simple damage perks
        var shares = HitKinds.ToDictionary(k => k, k => x.SpellDamage.Shares.GetValueOrDefault(k) + x.StaffDamage.Shares.GetValueOrDefault(k));
        for (var i = 0; i < x.StaffPerks.Count; i++)
        {
            var perk = x.StaffPerks[i];
            var unlocked = (perk.Slot >= 0 ? perk.Slot : i) < x.StaffUnlocked;
            if (!perk.DamageModifier)
            {
                effects.Add(new PreviewEffect(perk.KilnId, perk.DisplayName, perk.DisplayNameSource, PreviewEffectKind.Perk, false,
                    unlocked ? "its effect is not a damage share (an attribute or an impact program): Kiln does not evaluate it" : "locked"));
                continue;
            }
            if (unlocked)
                foreach (var k in HitKinds)
                    shares[k] += perk.Shares.GetValueOrDefault(k);
            var adds = string.Join(", ", HitKinds.Where(k => perk.Shares.GetValueOrDefault(k) != 0).Select(k => $"{perk.Shares[k]:0.###} {k}"));
            effects.Add(new PreviewEffect(perk.KilnId, perk.DisplayName, perk.DisplayNameSource, PreviewEffectKind.Perk, unlocked,
                unlocked ? $"adds {adds} to the hit's shares" : "locked"));
        }
        if (!x.StaffGem.IsNone)
        {
            var (gem, gemSource) = DisplayNames.Item(x.StaffGem.Value, null);
            effects.Add(new PreviewEffect(x.GemKilnId ?? x.StaffGem.ToString(), gem, gemSource, PreviewEffectKind.Gem, false, "a gem's effect is its own program: not evaluated"));
        }
        effects.Add(new PreviewEffect("caster.attributes", "Caster attributes", DisplayNameSource.Derived, PreviewEffectKind.CasterAttributes, false,
            $"the caster's attributes from {x.WornItems} worn item(s) and the effects (magic damage, the attribute the spell scales with) act in the game's damage code, not mapped"));
        effects.Add(new PreviewEffect("caster.talents", "Talents", DisplayNameSource.Derived, PreviewEffectKind.Talent, false,
            $"{x.Talents} unlocked talent(s): their effects are attributes and programs, not mapped"));
        effects.Add(new PreviewEffect("caster.effects", "Effects", DisplayNameSource.Derived, PreviewEffectKind.Buff, false,
            $"{x.Effects} effect(s) on the caster: not mapped"));
        effects.Add(new PreviewEffect("target.neutral", "Neutral target", DisplayNameSource.Derived, PreviewEffectKind.Target, true,
            "one eligible, dry target with no armour and no susceptibility, a new cast at the first legal step, enough resources, full charge"));

        const string notMapped = "the game computes it in its damage code (ApplyDamage: the caster's attributes, critical hits, armour and susceptibility), which Kiln has not mapped on this build";
        var healing = x.SpellDamage.Shares.GetValueOrDefault(GearDamageKind.Healing) > 0 && HitKinds.All(k => x.SpellDamage.Shares.GetValueOrDefault(k) == 0);
        var interval = PreviewValue.NotMapped("s", "when the next cast can start is decided by the spell's sequence and the staff's charge, which Kiln has not mapped (a sequence's length is not the interval)");
        if (healing)
        {
            const string heals = "the spell heals: it deals no damage";
            return new SpellCombatPreview(SpellPreviewStatus.Ok, null, x.Actor, x.Revision, x.Staff, x.StaffDisplayName, x.StaffDisplayNameSource, x.StaffLevel,
                x.StaffDamage.Power, x.Spell, x.SpellDisplayName, x.SpellDisplayNameSource, x.SpellLevel, x.SpellDamage.Power, [],
                PreviewValue.NotApplicable(HitUnit, heals), PreviewValue.NotApplicable("probability (0-1)", heals), PreviewValue.NotApplicable("factor", heals),
                PreviewValue.NotApplicable(HitUnit, heals), PreviewValue.NotApplicable("damage points per cast", heals), interval, effects);
        }
        var power = x.StaffDamage.Power + x.SpellDamage.Power;
        var parts = HitKinds.Where(k => shares[k] != 0).Select(k => new SpellDamagePart(k, (float)(power * shares[k]))).ToArray();
        var total = parts.Sum(p => p.Damage);
        return new SpellCombatPreview(SpellPreviewStatus.Ok, null, x.Actor, x.Revision, x.Staff, x.StaffDisplayName, x.StaffDisplayNameSource, x.StaffLevel,
            x.StaffDamage.Power, x.Spell, x.SpellDisplayName, x.SpellDisplayNameSource, x.SpellLevel, x.SpellDamage.Power, parts,
            PreviewValue.Of(total, HitUnit), PreviewValue.NotMapped("probability (0-1)", notMapped), PreviewValue.NotMapped("factor", notMapped),
            PreviewValue.NotMapped(HitUnit, notMapped),
            PreviewValue.NotMapped("damage points per cast", "the hits of one cast (projectiles, areas, periodic and summoned damage) and the critical hits are not mapped"),
            interval, effects);
    }

    /// <summary>The revision of a context (pure): FNV-1a 64 over the canonical little-endian bytes of the parts, every list
    /// sorted, so the order the game lists them in does not matter. A collision would only let a stale preview through
    /// (nothing is written), and 64 bits make it practically impossible.</summary>
    internal static ulong RevisionOf(CombatPreviewContextParts p)
    {
        var b = new List<byte>(256);
        void U32(uint v) { Span<byte> s = stackalloc byte[4]; BinaryPrimitives.WriteUInt32LittleEndian(s, v); b.AddRange(s.ToArray()); }
        void U64(ulong v) { Span<byte> s = stackalloc byte[8]; BinaryPrimitives.WriteUInt64LittleEndian(s, v); b.AddRange(s.ToArray()); }
        void Ref(ItemInstanceRef r) { U32(r.Entity.Id.Value); U64(r.Entity.Serial); U32(r.Item.Value); }
        U32(1);  // the form of these bytes
        U32(p.Actor.Value);
        var worn = p.Worn.OrderBy(w => (int)w.Slot).ToArray();
        U32((uint)worn.Length);
        foreach (var w in worn)
        {
            U32((uint)w.Slot);
            Ref(w.Item);
            U32((uint)w.Level);
            U32((uint)w.Unlocked);
            U32(w.Gem.Value);
        }
        Ref(p.Held);
        var talents = p.Talents.OrderBy(t => t.Node).ToArray();
        U32((uint)talents.Length);
        foreach (var (node, level) in talents) { U32(node); U32((uint)level); }
        var effects = p.Effects.OrderBy(e => e.Buff).ThenBy(e => e.Level).ToArray();
        U32((uint)effects.Length);
        foreach (var (buff, level) in effects) { U32(buff); U32((uint)level); }
        var h = 0xcbf29ce484222325ul;
        foreach (var x in b) h = (h ^ x) * 0x100000001b3ul;
        return h == 0 ? 1 : h;
    }

    // ---- reading the live context (tick thread) ----

    private static CombatPreviewContextParts? PartsOf(EntityId actor)
    {
        if (PlayerSlots.Selection(actor) is null) return null;
        var worn = new List<PreviewWorn>();
        foreach (var slot in Enum.GetValues<EquipmentSlot>())
        {
            var item = Items.Equipped(actor, slot);
            if (item.IsNone) continue;
            var r = ItemInstances.Read(item)?.Record;
            worn.Add(new PreviewWorn(slot, item, r?.Level ?? 0, r?.PerksUnlocked ?? 0, r?.Gem ?? ItemId.None));
        }
        var held = Items.Held(actor);
        IReadOnlyList<(uint, int)> talents;
        try
        {
            talents = Progression.UnlockedNodes(actor).Select(n => (n.Id, n.Level)).ToArray();
        }
        catch (KilnUnavailableException)
        {
            talents = [(uint.MaxValue, -1)];  // not readable: a stable marker (a change while unreadable is not seen)
        }
        IReadOnlyList<(uint, int)> effects;
        try
        {
            effects = Abilities.BuffsOf(actor).Select(b => (b.Id, b.Level)).ToArray();
        }
        catch (KilnUnavailableException)
        {
            effects = [(uint.MaxValue, -1)];
        }
        return new CombatPreviewContextParts(actor, worn, held, talents, effects);
    }

    // The staff lies in the caster's own inventories, or in one of the caster's storages.
    private static bool Owned(EntityId actor, EntityId holder)
    {
        if (holder == actor) return true;
        try
        {
            foreach (var s in Items.PlayerStorages.Of(actor))
                if (s.Holder == holder) return true;
        }
        catch (KilnUnavailableException)
        {
        }
        return false;
    }

    // A staff casts the spell it is given (equipment.primaryAnimationSet Staff); a build without the field: any item with
    // damage of its own is taken as one (named in the effects by its power).
    private static bool IsStaff(ContentEntry staff)
    {
        if (Content.Items.Field("equipment.primaryAnimationSet") is null) return true;
        var v = staff.Get("equipment.primaryAnimationSet");
        return v.Name is { } name ? name.Equals("Staff", StringComparison.OrdinalIgnoreCase) : v.Integer == 6;
    }

    private static IReadOnlyDictionary<GearDamageKind, double> SharesOf(GearStats g)
    {
        var d = new Dictionary<GearDamageKind, double>();
        foreach (var k in HitKinds.Append(GearDamageKind.Healing))
            if (g.Damage(k) is var v and not 0) d[k] = v;
        return d;
    }

    // The staff type's perks in enhancement-slot order (ItemInfo.perkIds); a simple damage perk's shares
    // (Perk.damageModifier: isSet and its distribution, docs/re/creatures.md section 16).
    private static IReadOnlyList<PreviewPerk> PerksOf(ContentEntry staff)
    {
        var list = new List<PreviewPerk>();
        for (var i = 0; i < 5; i++)
        {
            var path = $"perkIds[{i}]";
            if (Content.Items.Field(path) is null) break;
            var id = (uint)staff.Get(path).Integer;
            if (id == 0) continue;
            var perk = Content.Perks.Get(id);
            if (perk is null) continue;
            var isSet = perk.Get("damageModifier.isSet").Bool;
            var shares = new Dictionary<GearDamageKind, double>();
            if (isSet)
                foreach (var k in HitKinds)
                    if (perk.Get("damageModifier.distribution." + Member(k)).AsDouble is var v and not 0) shares[k] = v;
            list.Add(new PreviewPerk(id, KilnIdOf(perk.Name), perk.DisplayName, perk.DisplayNameSource, isSet, shares) { Slot = i });
        }
        return list;
    }

    // A game entry's Kiln id, as the items and perks registries name it (game:<debug name in lower case>).
    private static string KilnIdOf(string debugName) => "game:" + debugName.ToLowerInvariant();

    private static string Member(GearDamageKind k) => k switch
    {
        GearDamageKind.Cut => "physicalCutDamage",
        GearDamageKind.Pierce => "physicalPierceDamage",
        GearDamageKind.Blunt => "physicalBluntDamage",
        GearDamageKind.Fire => "magicalFireDamage",
        GearDamageKind.Ice => "magicalIceDamage",
        GearDamageKind.Shroud => "magicalFogDamage",
        GearDamageKind.Lightning => "magicalLightningDamage",
        _ => "poisonDamage",
    };
}
