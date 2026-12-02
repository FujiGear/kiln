// SPDX-License-Identifier: MIT
// Kiln.ActionSpeed's read of the game's own combo speed (since 0.2.0-dev.32.9, kiln#172): kiln.combat.speed's combo_speed
// for a weapon and a set of skill nodes (a player's unlocked ones through Kiln.Players' progression).
namespace Kiln;

internal static unsafe class ActionSpeedCombo
{
    // ---- seams (tests) ----
    internal static Func<EntityId, IReadOnlyList<uint>> UnlockedNodes = static p =>
        global::Kiln.Progression.UnlockedNodes(p).Select(n => n.Id).ToArray();

    public static GameComboSpeed? Of(EntityId player, ItemId weapon)
    {
        if (!player.IsPlayer) throw new ArgumentException($"ActionSpeed.GameComboSpeedOf: {player} is not a player entity", nameof(player));
        Services.RequireTickThread("ActionSpeed.GameComboSpeedOf");
        IReadOnlyList<uint> nodes;
        try
        {
            nodes = UnlockedNodes(player);
        }
        catch (KilnUnavailableException e)
        {
            SpeedLog.Debug($"GameComboSpeedOf: the player's skill nodes are not readable here: {e.Message}");
            return null;
        }
        return Read(weapon, nodes);
    }

    public static GameComboSpeed? With(ItemId weapon, IEnumerable<uint> skillNodes)
    {
        ArgumentNullException.ThrowIfNull(skillNodes);
        Services.RequireTickThread("ActionSpeed.GameComboSpeedWith");
        return Read(weapon, skillNodes.Where(n => n != 0).Distinct().Take(1024).ToArray());
    }

    private static GameComboSpeed? Read(ItemId weapon, IReadOnlyList<uint> nodes)
    {
        var t = SpeedNative.T;
        if (!SpeedNative.HasCombo(t) || t->ComboSpeed == null || weapon.Value == 0) return null;
        var arr = nodes.ToArray();
        var r = new SpeedNative.ComboSpeed { Size = (uint)sizeof(SpeedNative.ComboSpeed) };
        int rc;
        fixed (uint* p = arr) rc = t->ComboSpeed(weapon.Value, p, (uint)arr.Length, &r);
        if (rc != SpeedNative.Ok) return null;
        var skills = new uint[Math.Min(r.SkillCount, 8u)];
        for (var i = 0; i < skills.Length; i++) skills[i] = r.Skills[i];
        return new GameComboSpeed(r.Factor, (int)r.Links, (int)r.DefaultLinks, TimeSpan.FromTicks(r.DefaultNs / 100),
            TimeSpan.FromTicks(r.ChainNs / 100), skills);
    }
}
