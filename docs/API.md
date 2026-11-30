# Command API (v1)

One versioned service (`native/core/DocumentService`) serves the UI, native viewport input and future scripts. The UI never mutates the document any other way.

## Request / response

```json
{ "apiVersion": 1, "requestId": "req-42", "projectId": "<uuid, optional>", "expectedRevision": 12,
  "type": "scene.node.transform", "payload": { "id": "<uuid>", "translation": [0, 0, 0.5] } }
```

Response: `{ apiVersion, requestId, ok, revision, changedIds[], diagnostics[], error?: {code, message, details}, result? }`.

- `expectedRevision` is **required** for mutating commands; a mismatch returns `REVISION_CONFLICT` with `details.currentRevision` and changes nothing.
- A failing command restores the whole document (no partial edits). Error codes in use: `REVISION_CONFLICT`, `VALIDATION_ERROR`, `NOT_FOUND`, `HAS_DEPENDENTS`, `UNSUPPORTED`.
- Units: metres, radians, kilograms; Z-up, right-handed; quaternions are `[x, y, z, w]`; `rpy` is URDF roll/pitch/yaw (fixed axes). A node's `scale` applies to its own geometry only (not to children).
- Events (native module event `anishapeDocument`): `document.changed {revision, changedIds | reset}`, `selection.changed {ids}`; UI hints `deleteBlocked`, `commandRejected`, `shortcut`.

## Commands

| Type | Payload | Notes |
|---|---|---|
| `document.get` | - | read-only; returns nodes, meta, revision, dirty, undo/redo depth, selection |
| `scene.select` | `ids[]` | selection is document-service state, not part of undo |
| `scene.node.create` | `kind` (box/cylinder/sphere/frame), `name?`, `parentId?`, `translation?`, `rotation?`, `scale?`, `color?`, `id?` | selects the new node |
| `scene.node.transform` | `id`, `translation?`, `rotation?` or `rpy?`, `scale?` | no-op edits do not bump the revision |
| `scene.node.rename` / `scene.node.material` | `id`, `name` / `color?`, `roughness?`, `metallic?` | |
| `scene.node.reparent` | `id`, `parentId` (empty = root), `keepWorld?` (default true) | cycles rejected |
| `scene.node.delete` | `id`, `cascade?` | with dependents and no `cascade`: `HAS_DEPENDENTS` + `details.dependentIds` |
| `project.rename` | `name` | undoable |
| `history.undo` / `history.redo` | - | refused while a transaction is open |
| `history.begin` / `history.commit` / `history.rollback` | `label?` | drag preview: edits apply live, commit = ONE undo step |

Project operations (new/open/save/autosave/recovery) are native module methods (`projectNew`, `projectOpen`, `projectSave`, `autosaveNow`, `recoveryList/Restore/Discard`), see `native/bridge/DocumentBridge.h`.

Not yet implemented from the spec namespaces: geometry, material library, robot, simulation, asset import/export, job and engine commands (M3-M6).
