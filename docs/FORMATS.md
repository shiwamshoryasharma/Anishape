# `.anishape` project format, schema version 1

A ZIP archive (stored entries only):

```text
manifest.json   { "format": "anishape", "schemaVersion": 1, "appVersion", "projectId", "name", "document": "document.json", "assets": [], "units": {...} }
document.json   { "meta": {projectId, name}, "nodes": [ {id, name, parent|null, kind, translation[3], rotation[4], scale[3], color[3], roughness, metallic} ] }
```

Numbers are written with the shortest representation that round-trips exactly (`std::to_chars`), keys are sorted, so a document serialises deterministically.

## Reader rules (all covered by tests)

Refused: non-zip input, truncation, CRC mismatch, compressed or encrypted entries, ZIP64, more than 256 entries, entries over 256 MiB, duplicate (case-insensitive) names, absolute / `..` / backslash / drive-letter / empty-segment names, manifest `format` other than `anishape`, `schemaVersion` newer than 1 (message: update Anishape), manifest/document project-id mismatch, non-finite numbers, non-unit quaternions, non-positive scale, colours/material values outside 0..1, missing parents, parent cycles, invalid UUIDs.

## Save rules

`SaveProject`: validate the document, write `<file>.tmp-<n>` in the same directory with write-through, flush, re-open and verify (hash equality), then `ReplaceFileW` (or `MoveFileExW` for a new file). Any failure removes the temp file and leaves the previous file untouched.

Autosave: `%LOCALAPPDATA%\Anishape\recovery\<projectId>.autosave.anishape`, every 20 s while dirty, same atomic writer; deleted after a successful explicit save; corrupt autosaves are ignored; retention is configurable (`PruneRecovery`).

Not in v1 yet: embedded assets (`assets/<sha256>.<ext>`), B-rep payloads (`geometry/<uuid>.brep`), scripts, thumbnails, robot/physics data.
