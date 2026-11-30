// SPDX-License-Identifier: MIT
namespace Kiln.Admin;

internal static partial class Ops
{
    /// <summary>The <c>combat.shelter</c> capability row calm zones need.</summary>
    internal const string ShelterCapability = "combat.shelter";

    /// <summary>Calm zones' shelter in the game: Kiln.Combat's <c>Combat.Shelter</c> behind the <c>combat.shelter</c> row.
    /// Without the row (a Kiln or game build where the shelter is off) <see cref="Available"/> is false and
    /// <see cref="Reason"/> says why (calmActive false, calmReason from the row).</summary>
    private sealed class GameShelter : IShelter
    {
        public bool Available => Capabilities.Is(ShelterCapability);
        public string? Reason => Available ? null : Capabilities.Why(ShelterCapability);

        public IDisposable Shelter(EntityId player) => Combat.Shelter(player);

        public bool IsSheltered(EntityId player) => Combat.IsSheltered(player);
    }
}
