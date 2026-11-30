// SPDX-License-Identifier: MIT
namespace Kiln.Admin;

internal static partial class Ops
{
    /// <summary>The <c>combat.shelter</c> capability row calm zones need.</summary>
    internal const string ShelterCapability = "combat.shelter";

    /// <summary>Calm zones' shelter in the game: Kiln.Combat's <c>Combat.Shelter</c> behind the <c>combat.shelter</c> row.
    /// MERGE SEAM (lane dev32/sheltered): this lane was built at dev32/int3f 8c0c1bf4, which has no Combat.Shelter yet, so
    /// <see cref="Shelter"/> refuses and the row is absent (calmActive false, calmReason from the row). Once
    /// dev32/sheltered is in the tree, the body of <see cref="Shelter"/> becomes <c>Combat.Shelter(player)</c>; nothing
    /// else changes.</summary>
    private sealed class GameShelter : IShelter
    {
        public bool Available => Capabilities.Is(ShelterCapability);
        public string? Reason => Available ? null : Capabilities.Why(ShelterCapability);

        public IDisposable Shelter(EntityId player) =>
            throw new KilnUnavailableException(ShelterCapability, "this Kiln has no Combat.Shelter (lane dev32/sheltered)");
    }
}
