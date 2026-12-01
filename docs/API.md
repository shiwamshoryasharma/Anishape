# Command API (v1)

One versioned service (`native/core/DocumentService`) serves the UI, native viewport input and future scripts. The UI never mutates the document any other way.

## Request / response

```json
{ "apiVersion": 1, "requestId": "req-42", "projectId": "<uuid, optional>", "expectedRevision": 12,
  "type": "scene.node.transform", "payload": { "id": "<uuid>", "translation": [0, 0, 0.5] } }
```

Response: `{ apiVersion, requestId, ok, revision, changedIds[], diagnostics[], error?: {code, message, details}, result? }`.

- `expectedRevision` is **required** for mutating commands; a mismatch returns `REVISION_CONFLICT` with `details.currentRevision` and changes nothing.
- A failing command restores the whole document (no partial edits). Error codes in use: `REVISION_CONFLICT`, `VALIDATION_ERROR`, `NOT_FOUND`, `HAS_DEPENDENTS`, `UNSUPPORTED`, `IMPORT_FAILED`, `EXPORT_FAILED`. Validation errors of geometry commands carry `error.details.diagnostics[] = {severity, message, entity}` naming the offending sketch entity (for example `sketch.profiles[1]`).
- Units: metres, radians, kilograms; Z-up, right-handed; quaternions are `[x, y, z, w]`; `rpy` is URDF roll/pitch/yaw (fixed axes). A node's `scale` applies to its own geometry only (not to children).
- Events (native module event `anishapeDocument`): `document.changed {revision, changedIds | reset}`, `selection.changed {ids}`; UI hints `deleteBlocked`, `commandRejected`, `shortcut`.

## Commands

| Type | Payload | Notes |
|---|---|---|
| `document.get` | - | read-only; returns nodes, meta, revision, dirty, undo/redo depth, selection |
| `scene.select` | `ids[]` | selection is document-service state, not part of undo |
| `scene.node.create` | `kind` (box/cylinder/sphere/frame), `name?`, `parentId?`, `translation?`, `rotation?`, `scale?`, `color?`, `id?` | selects the new node |
| `scene.node.transform` | `id`, `translation?`, `rotation?` or `rpy?`, `scale?` | no-op edits do not bump the revision |
| `scene.node.rename` / `scene.node.material` | `id`, `name` / `color?`, `roughness?`, `metallic?`, `graph?` | `graph`: a node-graph material (core/Material.h, see FORMATS.md) or `null` to remove it. A graph the renderer cannot show, or one that names a missing image, is rejected with the offending node id in `error.details.entity`. |
| `scene.node.reparent` | `id`, `parentId` (empty = root), `keepWorld?` (default true) | cycles rejected |
| `scene.node.delete` | `id`, `cascade?` | with dependents and no `cascade`: `HAS_DEPENDENTS` + `details.dependentIds` |
| `scene.node.duplicate` | `id`, `offset?` (default `[0.25, 0.25, 0]`) | copies the node and everything below it with fresh ids and unique names, selects the copy, one undo step; meshes share their asset |
| `scene.node.visibility` | `id`, `visible` (bool) | hidden nodes and their children are not drawn or picked; stored in the file only when `false` |
| `robot.import` | `path` (.urdf, .usda, .usdz), `packageRoots?` ({name: folder}), `allowAbsolute?`, `placement?` (`origin`/`beside`) | parses and validates the URDF, resolves and decodes every mesh BEFORE the document lock, then adds a root frame, one frame per link (joint metadata in `node.joint`) and the visuals in ONE undo step. `result.report` = `{status ready/partial/failed, graphValid, renderReady, dynamicsReady:false, counts, triangles, diagnostics[]}`. `failed` -> error `IMPORT_FAILED` with `details.report`, nothing created. See `urdf-import-troubleshooting.md` A USD stage is read like Isaac Sim authors it (UsdPhysics bodies and joints become link frames with joint data, see FORMATS.md); binary crate files are refused with the usdcat remedy. |
| `image.import` | `path` (PNG, JPEG, BMP, GIF, TIFF) | Decodes the picture (Windows Imaging Component) and stores its bytes content-addressed (SHA-256) in the document. Result: `id`, `name`, `width`, `height`. Not part of the undo history; the same picture twice is one asset. |
| `robot.joint.set` | `id` (the link frame), `value` (radians or metres) | revolute / continuous / prismatic only; outside the limits -> `VALIDATION_ERROR` with the limits; sets the link transform to `origin * motion(value)`; one undo step (wrap a drag in `history.begin` / `history.commit`) |
| `project.rename` | `name` | undoable |

Viewport commands (`AnishapeEngine.command`, not part of the document): `camera.preset` (`iso`/`front`/`right`/`top`), `viewport.frame` (`selected?`), `viewport.orthographic` (`on`), `viewport.grid` (`on`), `viewport.gizmo` (`mode`, `local?`, `snapTranslate?`, `snapAngle?`). The gizmo defaults to *translate*, so selecting an object shows it immediately.
| `history.undo` / `history.redo` | - | refused while a transaction is open |
| `history.begin` / `history.commit` / `history.rollback` | `label?` | drag preview: edits apply live, commit = ONE undo step |

| `scene.import` | `path`, `unitScale?`, `upAxis?` (`"Y"`/`"Z"`), `translation?`, `placement?` (`"origin"` default, `"beside"` = just past everything already in the scene), `name?` | STL, OBJ, glTF/GLB, DAE, STEP. The file is parsed OUTSIDE the document lock into a staged result, then merged in ONE command (one undo step): one mesh node, or a root frame with a mesh child per instance. A failed import changes nothing. Result: `rootId`, `ids`, `format`, `triangles`, `assets`, `warnings`; warnings are also returned as `diagnostics`. |
| `geometry.extrude.create` | `feature` (see FORMATS.md), `name?`, `translation?` | Builds a part on the CAD kernel (OpenCascade), tessellates it and adds a `part` node. Result: `id`, `props` {exact `volume` m^3, `area` m^2, `boundsMin/Max`}. Invalid sketches are rejected with diagnostics (self-intersection, zero area, open outline, non-positive sizes, zero depth, holes only, units mistakes); a hole outside the part is a warning. |
| `geometry.feature.update` | `id`, `feature` (the complete new feature: a bare extrude or a feature history, see FORMATS.md) | Rebuilds the part; ONE undo step; a rejected feature leaves the document and revision untouched. |
| `geometry.exportStep` | `id`, `path` | Read-only. Writes a part as STEP (millimetres). Meshes have no B-rep and are refused (`UNSUPPORTED`). |
| `geometry.exportStl` | `id`, `path`, `unit?` (`"mm"` default or `"m"`) | Read-only. Binary STL of any mesh or part. |
| `geometry.exportDrawing` | `id`, `path` (`.svg` or `.dxf`) | Read-only. Three-view (third-angle) drawing of a parametric part with hidden-line removal, overall dimensions and a title block on an A4 landscape sheet. Result: `format`, `scale`, `widthMm`, `depthMm`, `heightMm`, `lines`. Meshes are refused (`UNSUPPORTED`). |
| `scene.export` | `path`, `format?` (`usda`, `glb`, `urdf`, `obj`, `stl`; default from the extension), `id?` (export that node and its subtree), `unit?` (STL: `"mm"` default or `"m"`) | Read-only; works on a snapshot, so a large export never blocks editing. Result: `format`, `files[]` (URDF and OBJ write companion files), `nodes`, `geometries`, `triangles`, `warnings[]`. Error code `EXPORT_FAILED`. |

Project operations (new/open/save/autosave/recovery) are native module methods (`projectNew`, `projectOpen`, `projectSave`, `autosaveNow`, `recoveryList/Restore/Discard`), see `native/bridge/DocumentBridge.h`.

Native module extras: `docCommandAsync` (same API on a worker thread, used for imports), `pickMeshFile`, `pickExportFile`, `cadAvailable`.

Not yet implemented from the spec namespaces: material library, robot, simulation, USD/URDF exchange, job and engine commands (M4-M6). Sketch constraints beyond the three profile kinds, other features (revolve, fillet, boolean between parts) and assemblies are not implemented.
