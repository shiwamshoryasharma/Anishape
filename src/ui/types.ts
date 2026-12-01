import type React from 'react';
import type {View} from 'react-native';
import type {AdapterInfo, DocNode, DocState, ExtrudeFeature, Feature, ImportReport, RecoveryItem, UpdateInfo, ViewportTelemetry} from '../native/engine';

export type WsId = 'home' | 'model' | 'mesh' | 'assembly' | 'materials' | 'simulate' | 'script' | 'robot';
export type Gizmo = 'none' | 'translate' | 'rotate' | 'scale';
export type Layout = {
  left: {w: number; open: boolean; tab: 'scene' | 'features'};
  right: {w: number; open: boolean; tab: 'inspector' | 'features' | 'joint' | 'material'};
  bottom: {h: number; open: boolean; tab: 'timeline' | 'console' | 'diagnostics' | 'jobs' | 'assets' | 'nodes'};
};
export type LogEntry = {t: number; text: string; level: 'info' | 'warn' | 'error'};
export type Job = {id: number; name: string; state: 'running' | 'done' | 'failed'; started: number; ms: number; detail?: string};
export type UpdateState = {state: 'idle' | 'checking' | 'available' | 'downloading' | 'installing' | 'uptodate' | 'error'; info?: UpdateInfo; error?: string; dismissed?: boolean};
export type Confirm = null | {kind: 'delete'; id: string; dependents: number} | {kind: 'discard'; next: 'new' | 'open'};

/** Everything the workbench shell needs from the document/engine layer (ViewportLab owns the state; the shell only renders and dispatches). */
export type Ctx = {
  ID: string;
  doc: DocState | null; sel: DocNode | null; t: ViewportTelemetry | null; adapters: AdapterInfo[]; logs: LogEntry[]; jobs: Job[]; busy: string;
  pressN: number; update: UpdateState; autoUpdate: boolean; report: ImportReport | null; contextEvent: {n: number; target: 'object' | 'background'; id: string; x: number; y: number} | null; cad: boolean; gizmo: Gizmo; local: boolean; snap: number; recovery: RecoveryItem[]; confirm: Confirm; rejected: string[];
  ws: WsId; setWs: (w: WsId) => void; layouts: Record<WsId, Layout>; setLayouts: React.Dispatch<React.SetStateAction<Record<WsId, Layout>>>;
  vpRef: React.RefObject<View | null>;
  a: {
    newProject: () => void; openProject: () => void; save: (saveAs: boolean) => void; importDialog: () => void; exportAs: (kind: 2 | 3) => void;
    addPrim: (kind: string) => void; addPart: () => void; addCadPart: () => void; addStep: (kind: 'sketch' | 'boss' | 'cut' | 'revolve' | 'fillet' | 'chamfer' | 'boolean') => void; setFeature: (f: Feature) => void; exportDrawing: () => void; duplicate: () => void; remove: () => void; deselect: () => void; undo: () => void; redo: () => void;
    checkUpdate: () => void; installUpdate: () => void; dismissUpdate: () => void; setAutoUpdate: (on: boolean) => void;
    exportScene: (kind: 4 | 5 | 6, selectionOnly: boolean) => void; about: () => void; shortcuts: () => void; importUrdf: () => void; setJoint: (id: string, value: number) => void; jointBegin: () => void; jointEnd: () => void;
    select: (id: string) => void; toggleVisible: (n: DocNode) => void; rename: (id: string, name: string) => void; transform: (patch: object) => void;
    material: (patch: object) => void; editFeature: (mut: (f: ExtrudeFeature) => void) => void;
    setTool: (m: Gizmo) => void; setLocal: (l: boolean) => void; setSnap: (i: number) => void; frame: (selected: boolean) => void; view: (p: string) => void;
    ortho: (on: boolean) => void; grid: (on: boolean) => void; restore: () => void; discardRecovery: () => void; confirmYes: () => void; confirmNo: () => void; legacy: () => void;
  };
};

export const SNAPS = [{label: 'Off', t: 0, a: 0}, {label: '0.1 m', t: 0.1, a: 5}, {label: '0.5 m', t: 0.5, a: 15}, {label: '1 m', t: 1, a: 45}];
export const REASON = {
  robot: 'Authoring new links and joints is not implemented yet. Importing a URDF and moving its joints is.',
  joint: 'Select a robot link to edit its joint.',
  sim: 'There is no physics engine yet (milestone M6).',
  script: 'Scripting is not implemented yet.',
  texture: 'Texture pixels are not loaded yet (milestone M5).',
  feature: 'Not implemented: sweep and loft are not in the CAD kernel yet.',
  featureSel: 'Select a parametric part first.',
  layers: 'The document model has no layers or collections yet.',
  select: 'Select an object first.',
  cad: 'This build has no CAD kernel.',
  wire: 'Wireframe shading is not implemented.',
  paint: 'Painting directly on a model is not implemented yet. Colour and texture are set in the Material tab.',
};
