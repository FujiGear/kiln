---
title: "Hot reload"
description: "Change a mod while the server runs."
status: "works"
updated: "2026-11-28"
---

Change your code, then `kiln deploy --reload`: the server reloads your mod within a second, without a restart.

## What comes off

Every change a mod made is a layer: it comes off when the mod unloads.
