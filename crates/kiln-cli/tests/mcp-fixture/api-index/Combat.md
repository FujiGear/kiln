# Combat (Kiln.Combat)

## ActionKind `0.2.28` — What an action speed applies to.
enum: Melee, Bow, Tool

## ActionSpeed `0.2.28` — Per-player speed multipliers for melee, bow and tool actions.
- `static Available { get; } -> bool` — The sequence and graph scaling work in this game (server, host or joined client).
- `static Get(EntityId player, ActionKind kind) -> double` — The effective multiplier: every mod's value multiplied, clamped to [`ActionSpeed.Min`, `ActionSpeed.Max`].
- `const Max = 10 -> double` — The largest effective multiplier.
- `static Set(EntityId player, ActionKind kind, double multiplier) -> void` — Sets this mod's multiplier for one player; it overrides this mod's default for that player.
- `static SetDefault(ActionKind kind, double multiplier) -> void` — Sets this mod's multiplier for `kind` for every player, now and later joins.

## Health — One creature's health.
- `static Heal(EntityId e, float amount) -> HealResult` `0.2.2` — Heals an entity; a refusal is a result with a reason.
