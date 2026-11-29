# clientSkills (instance registry)

Generated from schema/registry/clientSkills.json by tools/registrygen/registrygen.py: edit the schema, never this page.

A joined client's read-only copy of the local player's skill tree as the game client holds it (kiln.skills.client): a view of server-owned data.

- Key: `world` (one value per world); side: client; version 0.1.0, experimental (KILNX032)
- Values are live: a write applies at the Gate's next turn (one-time, owned by the mod), a hold is re-applied at its cadence until released. Kiln.Gate: `ClientSkillCache.<Field>`; refs: `clientSkills[<key>].<field>`.

| Field | Type | Holds | Cadence | Saved | Notes |
|---|---|---|---|---|---|
| `nodes` | int 0..1000000 | - | - | session | read-only; Skill nodes in the client's copy. |
| `ready` | bool | - | - | session | read-only; The tree was read in this client session. |
