# clientStations (instance registry)

Generated from schema/registry/clientStations.json by tools/registrygen/registrygen.py: edit the schema, never this page.

A joined client's read-only copy of the game client's own station cache (kiln.stations.client): a view of server-owned data.

- Key: `world` (one value per world); side: client; version 0.1.0, experimental (KILNX032)
- Values are live: a write applies at the Gate's next turn (one-time, owned by the mod), a hold is re-applied at its cadence until released. Kiln.Gate: `ClientStationCache.<Field>`; refs: `clientStations[<key>].<field>`.

| Field | Type | Holds | Cadence | Saved | Notes |
|---|---|---|---|---|---|
| `count` | int 0..1000000 | - | - | session | read-only; Stations the client's cache holds. |
| `ready` | bool | - | - | session | read-only; The cache was read in this client session. |
