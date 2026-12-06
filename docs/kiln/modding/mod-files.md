# Reading mod files

Use `Context.Files` for files shipped with your mod. It gives the same read-only view for a development folder and a
`.kiln` package. Paths are relative to the manifest's root, use `/`, and cannot be absolute or contain `..`.

```csharp
using var stream = Context.Files.Open("blocks/example.json");
byte[] icon = Context.Files.ReadAllBytes("icons/example.png");
bool included = Context.Files.Exists("locales/en.json");
foreach (string path in Context.Files.Enumerate("blocks"))
    Context.Log.Info(path);
```

`Enumerate` returns file paths relative to the mod root, recursively, sorted in ordinal order. An empty directory name
lists the whole mod; a missing directory returns an empty list. `Exists` tests files, not directories. `Open` and
`ReadAllBytes` throw for missing files; invalid paths throw `ArgumentException`. Dispose streams after use. Folder
views do not follow child filesystem links; package views read the immutable snapshot taken at load and change on reload.

Keep settings under `kiln/config/` through Kiln's configuration API. For writable state and your own caches, retain the
existing `Context.DataDirectory` name: it is `kiln/data/<id>/`, not the mod's install location. Create directories before
writing. Neither updates nor reloads delete your state. Never write into the `.kiln` file or Kiln's host-owned content
cache. Do not use `Context.Info.Directory` or an assembly's `Location` to construct paths into a package.

A `.kiln` is a standard zip with the unchanged `kiln.mod.json` at its root. Folder installs remain supported. When a
folder and a package declare the same id, the folder wins; the log and Mods page explain the conflict.

`reload <id>` resolves a package by its manifest id, not by its filename, and cascades to dependents. Kiln watches package
files in the mods directory and enabled profile locations. Accepted updates use a memory snapshot and release the source
file for replacement; replacing it again cannot change a reload already in progress. Invalid replacements retain the
running instance and report a reason. Boot content and side changes still obey their existing restart requirements.

Kiln prepares package content in a file-only CLR preflight before native services initialize, including on starts with
no `OnBoot` mods. This preflight does not run mod code; normal `OnBoot`/`OnLoad` timing stays intact. A package whose
manifest opts into boot participates in the same native boot decision as a folder with that manifest.
