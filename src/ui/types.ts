import type React from 'react';
import type {View} from 'react-native';
import type {AdapterInfo, DocNode, DocState, Feature, RecoveryItem, ViewportTelemetry} from '../native/engine';

export type WsId = 'home' | 'model' | 'mesh' | 'assembly' | 'materials' | 'simulate' | 'script' | 'files';
export type Gizmo = 'none' | 'translate' | 'rotate' | 'scale';
export type Layout = {
  left: {w: number; open: boolean; tab: 'scene' | 'features'};
  right: {w: number; open: boolean; tab: 'inspector' | 'material'};
  bottom: {h: number; open: boolean; tab: 'timeline' | 'console' | 'diagnostics' | 'jobs' | 'assets'};
};
export type LogEntry = {t: number; text: string; level: 'info' | 'warn' | 'error'};
export type Job = {id: number; name: string; state: 'running' | 'done' | 'failed'; started: number; ms: number; detail?: string};
export type Confirm = null | {kind: 'delete'; id: string; dependents: number} | {kind: 'discard'; next: 'new' | 'open'};

/** Everything the workbench shell needs from the document/engine layer (ViewportLab owns the state; the shell only renders and dispatches). */
export type Ctx = {
  ID: string;
  doc: DocState | null; sel: DocNode | null; t: ViewportTelemetry | null; adapters: AdapterInfo[]; logs: LogEntry[]; jobs: Job[]; busy: string;
  cad: boolean; gizmo: Gizmo; local: boolean; snap: number; recovery: RecoveryItem[]; confirm: Confirm; rejected: string[];
  ws: WsId; setWs: (w: WsId) => void; layouts: Record<WsId, Layout>; setLayouts: React.Dispatch<React.SetStateAction<Record<WsId, Layout>>>;
  vpRef: React.RefObject<View | null>;
  a: {
    newProject: () => void; openProject: () => void; save: (saveAs: boolean) => void; importDialog: () => void; exportAs: (kind: 2 | 3) => void;
    addPrim: (kind: string) => void; addPart: () => void; duplicate: () => void; remove: () => void; deselect: () => void; undo: () => void; redo: () => void;
    select: (id: string) => void; toggleVisible: (n: DocNode) => void; rename: (id: string, name: string) => void; transform: (patch: object) => void;
    material: (patch: object) => void; editFeature: (mut: (f: Feature) => void) => void;
    setTool: (m: Gizmo) => void; setLocal: (l: boolean) => void; setSnap: (i: number) => void; frame: (selected: boolean) => void; view: (p: string) => void;
    ortho: (on: boolean) => void; grid: (on: boolean) => void; restore: () => void; discardRecovery: () => void; confirmYes: () => void; confirmNo: () => void; legacy: () => void;
  };
};

export const SNAPS = [{label: 'Off', t: 0, a: 0}, {label: '0.1 m', t: 0.1, a: 5}, {label: '0.5 m', t: 0.5, a: 15}, {label: '1 m', t: 1, a: 45}];
export const REASON = {
  robot: 'Robot links and joints are not in this build (milestone M4).',
  sim: 'There is no physics engine yet (milestone M6).',
  script: 'Scripting is not implemented yet.',
  texture: 'Texture pixels are not loaded yet (milestone M5).',
  feature: 'Not implemented: the CAD kernel supports sketch + extrude only.',
  layers: 'The document model has no layers or collections yet.',
  select: 'Select an object first.',
  cad: 'This build has no CAD kernel.',
  wire: 'Wireframe shading is not implemented.',
};
