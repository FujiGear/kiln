// SPDX-License-Identifier: MIT
// typed-compat refusal lab test: uses Ecs.PickupItem.item (no equivalent on server 27054986).
using Kiln;

namespace TypedCompatRefused;

public sealed class TypedCompatRefusedMod : Mod
{
    public override void OnLoad()
    {
        var p = default(Ecs.PickupItem);
        Log.Info($"typed-compat-refused: done (PickupItem.item empty: {p.item.IsEmpty})");
    }
}
