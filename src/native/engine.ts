// Typed wrapper over the native "AnishapeEngine" module (C++/WinRT, native/bridge/ViewportComponent.cpp).
import {DeviceEventEmitter, NativeModules} from 'react-native';

type Raw = {
  getAdapters(): Promise<string>;
  telemetry(viewportId: string): Promise<string>;
  command(viewportId: string, json: string): Promise<string>;
  docCommand(json: string): Promise<string>;
  docCommandAsync(json: string): Promise<string>;
  docState(): Promise<string>;
  projectNew(): Promise<string>;
  projectOpen(path: string): Promise<string>;
  projectSave(path: string, saveAs: boolean): Promise<string>;
  pickMeshFile(): Promise<string>;
  pickImageFile(): Promise<string>;
  pickExportFile(kind: number, suggested: string): Promise<string>;
  cadAvailable(): Promise<boolean>;
  autosaveNow(): Promise<string>;
  recoveryList(): Promise<string>;
  recoveryRestore(file: string): Promise<string>;
  recoveryDiscard(file: string): Promise<string>;
  tempDir(): Promise<string>;
  testMinimizeRestore(): Promise<string>;
  launchArgs(): Promise<string>;
  writeReport(json: string): Promise<string>;
  windowGeometry(): Promise<string>;
  viewportProbe(viewportId: string): Promise<string>;
  launchLegacy(): Promise<string>;
  settingsGet(): Promise<string>;
  settingsSet(json: string): Promise<string>;
  updateCheck(version: string, prerelease: boolean): Promise<string>;
  updateDownload(url: string, hashUrl: string, name: string): Promise<string>;
  updateInstall(path: string): Promise<string>;
  quit(): void;
};
const raw = NativeModules.AnishapeEngine as Raw | undefined;
export const nativeAvailable = !!raw;

// ---------------------------------------------------------------- viewport
export type AdapterInfo = {
  name: string; vendorId: number; deviceId: number; luid: string; dedicatedVramMB: number; sharedMemMB: number;
  driver: string; software: boolean; d3d12: boolean; resourceBindingTier: number; maxShaderModel: string; selected: boolean;
};
export type ViewportTelemetry = {
  adapter: string; width: number; height: number; fps: number; cpuFrameMs: number; gpuFrameMs: number;
  vramUsedMB: number; vramBudgetMB: number; frames: number; deviceRecreations: number; selected: number; ortho: boolean;
  objects: number; docRevision: number; gizmo: number; gizmoLocal?: boolean; grid?: boolean; ramMB?: number; error?: string;
};
export type ViewportEvent =
  | {type: 'ready'; adapter: string}
  | {type: 'selection'; viewportId: string; id: number}
  | {type: 'deviceRecreated'}
  | {type: 'error'; message: string};

export const getAdapters = async (): Promise<AdapterInfo[]> => (raw ? JSON.parse(await raw.getAdapters()) : []);
export const getTelemetry = async (id: string): Promise<ViewportTelemetry | null> => {
  if (!raw) { return null; }
  const t = JSON.parse(await raw.telemetry(id));
  return t.adapter || t.error ? t : null;
};
export const command = (id: string, cmd: object) => raw?.command(id, JSON.stringify(cmd));
export const onViewportEvent = (cb: (e: ViewportEvent) => void) => {
  const sub = DeviceEventEmitter.addListener('anishapeViewport', (s: string) => {
    try { cb(JSON.parse(s)); } catch {}
  });
  return () => sub.remove();
};

// ---------------------------------------------------------------- document (versioned command API, see docs/api)
export type V3 = [number, number, number];
export type DocNode = {
  id: string; name: string; parent: string | null; kind: 'box' | 'cylinder' | 'sphere' | 'frame' | 'mesh' | 'part'; asset?: string; feature?: Feature;
  translation: V3; rotation: [number, number, number, number]; scale: V3; color: V3; roughness: number; metallic: number;
  visible?: boolean;  // absent = visible
  material?: MaterialGraph;  // node-graph material (native/core/Material.h); absent = plain colour / authored mesh colours
  joint?: Joint;      // robot link frames: the joint that attaches the link to its parent
};
/** Parametric part (see native/cad/Cad.h). Lengths in metres, angles in degrees. A bare extrude is the one-feature special case of a part. */
export type Profile =
  | {kind: 'rect'; x: number; y: number; w: number; h: number; hole?: boolean}
  | {kind: 'circle'; cx: number; cy: number; r: number; hole?: boolean}
  | {kind: 'ellipse'; cx: number; cy: number; rx: number; ry: number; rot?: number; hole?: boolean}
  | {kind: 'slot'; x1: number; y1: number; x2: number; y2: number; w: number; hole?: boolean}
  | {kind: 'ngon'; cx: number; cy: number; r: number; n: number; rot?: number; hole?: boolean}
  | {kind: 'polygon'; points: [number, number][]; hole?: boolean};
export type Sketch = {plane: 'XY' | 'XZ' | 'YZ'; offset?: number; profiles: Profile[]};
export type ExtrudeFeature = {type: 'extrude'; sketch: Sketch; depth: number; symmetric?: boolean};
type StepCommon = {suppressed?: boolean};
export type Step =
  | ({type: 'sketch'; id: string} & Sketch & StepCommon)
  | ({type: 'extrude'; sketch?: string; depth?: number; through?: boolean; symmetric?: boolean; mode?: 'add' | 'cut' | 'intersect'} & StepCommon)
  | ({type: 'revolve'; sketch?: string; angle?: number; axis?: 'u' | 'v'; axisOffset?: number; mode?: 'add' | 'cut' | 'intersect'} & StepCommon)
  | ({type: 'fillet'; radius: number; edges?: string | string[]} & StepCommon)
  | ({type: 'chamfer'; distance: number; edges?: string | string[]} & StepCommon)
  | ({type: 'primitive'; shape: 'box' | 'cylinder' | 'sphere'; mode?: 'add' | 'cut' | 'intersect'; axis?: 'X' | 'Y' | 'Z'; [k: string]: any} & StepCommon);
export type PartFeature = {type: 'part'; features: Step[]; rollback?: number};
export type Feature = ExtrudeFeature | PartFeature;

/** Joint metadata stored on a robot link frame (native/io/UrdfImport.cpp). Angles in radians, lengths in metres. */
export type Joint = {type: 'fixed' | 'revolute' | 'continuous' | 'prismatic'; name: string; axis: V3; limited: boolean; lower: number; upper: number; effort: number; velocity: number; q: number};
export type ImportDiagnostic = {severity: 'info' | 'warning' | 'error'; code: string; stage: string; message: string; entity?: string; uri?: string; remedy?: string};
export type ImportReport = {
  status: 'ready' | 'partial' | 'failed'; graphValid: boolean; renderReady: boolean; dynamicsReady: boolean; source: string; robot: string; triangles: number;
  counts: {links: number; joints: number; visuals: number; collisions: number; decodedMeshes: number; missingMeshes: number}; diagnostics: ImportDiagnostic[];
};

/** Material graph: inputs are node ids (edges); scalar inputs may also be plain numbers. x / y are the editor positions. */
export type GraphNode =
  | {id: string; type: 'color'; rgb: [number, number, number]; x: number; y: number}
  | {id: string; type: 'image'; image: string; tiling: [number, number]; x: number; y: number}
  | {id: string; type: 'value'; v: number; x: number; y: number}
  | {id: string; type: 'multiply'; a: string | null; b: string | null; x: number; y: number}
  | {id: string; type: 'mix'; a: string | null; b: string | null; factor: string | number | null; x: number; y: number}
  | {id: string; type: 'output'; baseColor: string | null; roughness: string | number | null; metallic: string | number | null; x: number; y: number};
export type MaterialGraph = {nodes: GraphNode[]};
export type ImageInfo = {id: string; name: string; width: number; height: number};

export type DocState = {
  meta: {projectId: string; name: string}; nodes: DocNode[]; revision: number; dirty: boolean;
  undoDepth: number; redoDepth: number; selection: string[]; path: string;
  images?: ImageInfo[];
  assets?: {id: string; name: string; format: string; file: string; triangles: number; vertices: number; materials: number; boundsMin: V3; boundsMax: V3}[];
};
export type DocResponse = {
  ok: boolean; requestId: string; revision: number; changedIds: string[]; diagnostics: unknown[];
  error?: {code: string; message: string; details: any}; result?: any;
};
export type DocumentEvent =
  | {type: 'document.changed'; data: {revision: number; changedIds?: string[]; reset?: boolean}}
  | {type: 'selection.changed'; data: {ids: string[]}}
  | {type: 'deleteBlocked'; id: string; dependents: number}
  | {type: 'commandRejected'; code: string; message: string}
  | {type: 'viewportPress'}
  | {type: 'contextMenu'; target: 'object' | 'background'; id: string; x: number; y: number}
  | {type: 'shortcut'; name: 'save' | 'saveAs' | 'new' | 'open' | 'import'};

let knownRevision = 0;
export const docState = async (): Promise<DocState> => {
  const s: DocState = JSON.parse(await raw!.docState());
  knownRevision = s.revision;
  return s;
};
export const onDocumentEvent = (cb: (e: DocumentEvent) => void) => {
  const sub = DeviceEventEmitter.addListener('anishapeDocument', (s: string) => {
    try {
      const e = JSON.parse(s);
      if (e.type === 'document.changed') { knownRevision = e.data.revision; }
      cb(e);
    } catch {}
  });
  return () => sub.remove();
};
/** Sends a typed command. Mutating commands carry the last revision this client saw (stale => REVISION_CONFLICT). */
export const docCommand = async (type: string, payload: object = {}, expectedRevision?: number): Promise<DocResponse> => {
  // Events can lag behind a command that just ran, so re-read the authoritative revision unless the caller pins one.
  if (expectedRevision === undefined) { await docState(); }
  return JSON.parse(await raw!.docCommand(JSON.stringify({apiVersion: 1, requestId: `ui-${Date.now()}`, type, payload, expectedRevision: expectedRevision ?? knownRevision})));
};

/** scene.import: parsed off the UI thread; resolves when the document has merged the staged file in one transaction. */
export const importMesh = async (path: string, opts: {unitScale?: number; upAxis?: 'Y' | 'Z'; translation?: V3; placement?: 'origin' | 'beside'} = {}): Promise<DocResponse> => {
  await docState();
  return JSON.parse(await raw!.docCommandAsync(JSON.stringify({apiVersion: 1, requestId: `import-${Date.now()}`, type: 'scene.import', payload: {path, ...opts}, expectedRevision: knownRevision})));
};

/** robot.import: parses a URDF, resolves and decodes its meshes off the UI thread, then adds the robot in ONE undoable command. */
export const importRobot = async (path: string, opts: {packageRoots?: Record<string, string>; allowAbsolute?: boolean; placement?: 'origin' | 'beside'} = {}): Promise<DocResponse> => {
  await docState();
  return JSON.parse(await raw!.docCommandAsync(JSON.stringify({apiVersion: 1, requestId: `urdf-${Date.now()}`, type: 'robot.import', payload: {path, ...opts}, expectedRevision: knownRevision})));
};

export type ExportResult = {format: string; files: string[]; nodes: number; geometries: number; triangles: number; warnings: string[]};
/** scene.export: USD (.usda), glTF (.glb), OBJ, STL or URDF (+ STL meshes), written from a snapshot off the UI thread; read-only. */
export const exportScene = async (path: string, opts: {id?: string; unit?: 'mm' | 'm'} = {}): Promise<DocResponse> => {
  await docState();
  return JSON.parse(await raw!.docCommandAsync(JSON.stringify({apiVersion: 1, requestId: `export-${Date.now()}`, type: 'scene.export', payload: {path, ...opts}, expectedRevision: knownRevision})));
};

export type ProjectResult = {ok: boolean; error?: string; cancelled?: boolean; path?: string};
export const projectNew = async (): Promise<ProjectResult> => JSON.parse(await raw!.projectNew());
export const projectOpen = async (path = ''): Promise<ProjectResult> => JSON.parse(await raw!.projectOpen(path));
export const projectSave = async (path = '', saveAs = false): Promise<ProjectResult> => JSON.parse(await raw!.projectSave(path, saveAs));
export const cadAvailable = async (): Promise<boolean> => (raw ? raw.cadAvailable() : false);
export const pickExportFile = async (kind: 2 | 3 | 7, suggested: string): Promise<ProjectResult> => JSON.parse(await raw!.pickExportFile(kind, suggested));
export const pickMeshFile = async (): Promise<ProjectResult> => JSON.parse(await raw!.pickMeshFile());
export const pickImageFile = async (): Promise<ProjectResult> => JSON.parse(await raw!.pickImageFile());
export const autosaveNow = async (): Promise<ProjectResult> => JSON.parse(await raw!.autosaveNow());
export type RecoveryItem = {file: string; projectId: string; name: string};
export const recoveryList = async (): Promise<RecoveryItem[]> => JSON.parse(await raw!.recoveryList()).items ?? [];
export const recoveryRestore = async (file: string): Promise<ProjectResult> => JSON.parse(await raw!.recoveryRestore(file));
export const recoveryDiscard = async (file: string): Promise<ProjectResult> => JSON.parse(await raw!.recoveryDiscard(file));
export const tempDir = async (): Promise<string> => raw!.tempDir();

// ---------------------------------------------------------------- self-test plumbing
export const launchArgs = async (): Promise<string> => (raw ? raw.launchArgs() : '');
export const writeReport = (json: string) => raw?.writeReport(json);
export const testMinimizeRestore = async (): Promise<string> => (raw ? raw.testMinimizeRestore() : 'unavailable');
export const quitApp = () => raw?.quit();
export type Settings = {autoUpdateCheck?: boolean};
export const settingsGet = async (): Promise<Settings> => { try { return raw ? JSON.parse(await raw.settingsGet()) : {}; } catch { return {}; } };
export const settingsSet = async (s: Settings): Promise<boolean> => (raw ? JSON.parse(await raw.settingsSet(JSON.stringify(s))).ok : false);
export type UpdateInfo = {ok: boolean; error?: string; current?: string; available?: boolean; version?: string; tag?: string; name?: string; notes?: string; installerName?: string; installerUrl?: string; hashUrl?: string; prerelease?: boolean};
/** Looks at the GitHub releases of the project for a newer installable build (alpha builds are pre-releases, so they are included). */
export const updateCheck = async (current: string): Promise<UpdateInfo> => (raw ? JSON.parse(await raw.updateCheck(current, true)) : {ok: false, error: 'native module unavailable'});
export const updateDownload = async (u: UpdateInfo): Promise<{ok: boolean; error?: string; path?: string; sha256?: string}> => JSON.parse(await raw!.updateDownload(u.installerUrl!, u.hashUrl!, u.installerName!));
/** Starts the verified installer silently and exits the app. */
export const updateInstall = async (path: string): Promise<{ok: boolean; error?: string}> => JSON.parse(await raw!.updateInstall(path));
/** Starts the alpha-1 studio (its own engine) as a separate process. */
export const launchLegacy = async (): Promise<ProjectResult> => (raw ? JSON.parse(await raw.launchLegacy()) : {ok: false, error: 'native module unavailable'});
/** --inputtest only: client-area origin on screen + DPI, and the viewport's on-screen anchors (see tools/test-input.ps1). */
export const windowGeometry = async (): Promise<any> => JSON.parse(await raw!.windowGeometry());
export const viewportProbe = async (id: string): Promise<any> => JSON.parse(await raw!.viewportProbe(id));
