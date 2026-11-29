# localUi (instance registry)

Generated from schema/registry/localUi.json by tools/registrygen/registrygen.py: edit the schema, never this page.

The game's own UI on this client as Kiln's mods change it (kiln.ui.values and its siblings: item detail values and lines, slot tints and bars, the native chest row, the Gem Forge's grid; Kiln's details window). Client-owned (owner decision 12): it lives only in the game client's own Gate, a write or action applies there and is never sent; a server refuses it (gate:client_owned).

- Key: `world` (one value per world); side: client; version 0.1.0, experimental (KILNX032)
- Values are live: a write applies at the Gate's next turn (one-time, owned by the mod), a hold is re-applied at its cadence until released. Kiln.Gate: `LocalUi.<Field>`; refs: `localUi[<key>].<field>`.

| Field | Type | Holds | Cadence | Saved | Notes |
|---|---|---|---|---|---|
| `providers` | int 0..1000000 | - | - | session | read-only; Live providers of mods (values, scales, lines, tints, chest buttons, slot and change observers). |
| `detailsOpen` | bool | - | - | session | read-only; Kiln's tooltip details window is open. |

| Action | Arguments | What it does |
|---|---|---|
| `provider` | - | A mod's provider of the game's UI (a value, a scale, tooltip lines, a tint, a chest button): code, registered through Kiln.Ui. Old calls are recorded here with their mod. Unproven: refused (performed through Kiln.Ui (its calls are recorded here with their mod); not a Gate action yet). |
| `gemForge` | - | The Gem Forge's grid as a mod sets it (sockets, sources). Old calls are recorded here with their mod. Unproven: refused (performed through Kiln.Ui's GemForge (its calls are recorded here with their mod); not a Gate action yet). |
| `closeDetails` | - | Closes Kiln's tooltip details window (kiln.ui.values close_tooltip_details). Receipt: `closed` (bool). |
