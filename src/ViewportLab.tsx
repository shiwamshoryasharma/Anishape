// M2 workbench lab: native D3D12 viewport + document-driven outliner/inspector, undo/redo, save/open/recovery.
// Launch:  AnishapeStudio.exe --viewport-lab               (interactive)
//          AnishapeStudio.exe --viewport-lab --selftest     (drives the real commands, writes %TEMP%\anishape-m1-selftest.json, exits)
import React, {useCallback, useEffect, useRef, useState} from 'react';
import {Text, View} from 'react-native';
import AnishapeViewport from './native/AnishapeViewportNativeComponent';
import {
  AdapterInfo, DocNode, DocState, DocumentEvent, RecoveryItem, ViewportEvent, ViewportTelemetry, autosaveNow, command, docCommand, docState, getAdapters,
  getTelemetry, launchArgs, nativeAvailable, onDocumentEvent, onViewportEvent, projectNew, projectOpen, projectSave, quitApp, recoveryDiscard, recoveryList,
  recoveryRestore, launchLegacy, importMesh, importRobot, exportScene, UpdateInfo, settingsGet, settingsSet, updateCheck, updateDownload, updateInstall, ImportReport, pickMeshFile, pickExportFile, cadAvailable, Feature, ExtrudeFeature, tempDir, testMinimizeRestore, viewportProbe, windowGeometry, writeReport,
} from './native/engine';
import {C} from './theme';
import Workbench, {defaultLayouts} from './ui/workbench';
import {focusViewport} from './ui/kit';
import {Ctx, Job, LogEntry, SNAPS, UpdateState, WsId} from './ui/types';
import {makeSteps, toPart} from './ui/cadSteps';

// eslint-disable-next-line @typescript-eslint/no-var-requires
const APP_VERSION: string = require('../package.json').version;

const ID = 'main';
const sleep = (ms: number) => new Promise<void>(r => setTimeout(r, ms));
const rad2deg = (r: number) => (r * 180) / Math.PI;
const deg2rad = (d: number) => (d * Math.PI) / 180;
const swatches: [number, number, number][] = [[0.62, 0.7, 0.86], [0.3, 0.65, 0.95], [0.95, 0.55, 0.3], [0.35, 0.88, 0.62], [0.9, 0.35, 0.45], [0.75, 0.55, 0.95], [0.92, 0.92, 0.94], [0.98, 0.82, 0.3]];
const hex = (c: number[]) => '#' + c.map(v => Math.round(Math.min(1, Math.max(0, v)) * 255).toString(16).padStart(2, '0')).join('');

/** Quaternion (x,y,z,w) -> URDF roll/pitch/yaw in degrees. */
function quatToRpyDeg(q: number[]): [number, number, number] {
  const [x, y, z, w] = q;
  const roll = Math.atan2(2 * (w * x + y * z), 1 - 2 * (x * x + y * y));
  const pitch = Math.asin(Math.max(-1, Math.min(1, 2 * (w * y - z * x))));
  const yaw = Math.atan2(2 * (w * z + x * y), 1 - 2 * (y * y + z * z));
  return [rad2deg(roll), rad2deg(pitch), rad2deg(yaw)];
}

export default function ViewportLab() {
  const [doc, setDoc] = useState<DocState | null>(null);
  const [adapters, setAdapters] = useState<AdapterInfo[]>([]);
  const [t, setT] = useState<ViewportTelemetry | null>(null);
  const [log, setLog] = useState<string[]>([]);
  const [gizmo, setGizmo] = useState<'none' | 'translate' | 'rotate' | 'scale'>('translate');  // matches the native default: selecting shows the move gizmo
  const [local, setLocal] = useState(false);
  const [snap, setSnap] = useState(0);  // index into SNAPS
  const [ws, setWs] = useState<WsId>('model');
  const [layouts, setLayouts] = useState(defaultLayouts);
  const [logs, setLogs] = useState<LogEntry[]>([]);
  const [jobs, setJobs] = useState<Job[]>([]);
  const [report, setReport] = useState<ImportReport | null>(null);
  const [upd, setUpd] = useState<UpdateState>({state: 'idle'});
  const [pressN, setPressN] = useState(0);
  const [autoUpdate, setAutoUpdateState] = useState(true);
  const [contextEvent, setContextEvent] = useState<Ctx['contextEvent']>(null);
  const ctxSeq = useRef(0);
  const jobSeq = useRef(0);
  const docRef = useRef<DocState | null>(null);
  const [recovery, setRecovery] = useState<RecoveryItem[]>([]);
  const [busy, setBusy] = useState('');
  const [cad, setCad] = useState(false);
  const [rejected, setRejected] = useState<string[]>([]);
  const [confirm, setConfirm] = useState<null | {kind: 'delete'; id: string; dependents: number} | {kind: 'discard'; next: 'new' | 'open'}>(null);
  const waiters = useRef<((e: ViewportEvent) => void)[]>([]);
  const vpRef = useRef<View>(null);
  const logRef = useRef<string[]>([]);
  logRef.current = log;
  const push = (s: string) => {
    setLog(l => [s, ...l].slice(0, 7));  // short list read by the input-test harness
    const level = /fail|rejected|error|UNSUPPORTED|REVISION_CONFLICT/i.test(s) ? 'error' : /warning/i.test(s) ? 'warn' : 'info';
    setLogs(l => [{t: Date.now(), text: s, level} as LogEntry, ...l].slice(0, 300));
  };
  const startJob = (name: string) => { const id = ++jobSeq.current; setJobs(j => [...j, {id, name, state: 'running', started: Date.now(), ms: 0} as Job].slice(-40)); return id; };
  const endJob = (id: number, ok: boolean, detail?: string) => setJobs(j => j.map(x => (x.id === id ? {...x, state: ok ? 'done' : 'failed', ms: Date.now() - x.started, detail} : x)));

  /** Native dialogs hand focus back to the button that opened them; give it to the viewport so Ctrl+Z, W/E/R, Del keep working. */
  const refocus = () => { setTimeout(() => focusViewport.fn(), 150); };
  const refresh = useCallback(async () => { try { const s = await docState(); docRef.current = s; setDoc(s); } catch {} }, []);
  // keyboard shortcuts change the native tool / space; mirror them so the buttons never disagree with the viewport
  useEffect(() => {
    if (!t) { return; }
    const m = (['none', 'translate', 'rotate', 'scale'] as const)[t.gizmo];
    if (m) { setGizmo(m); }
    setLocal(!!t.gizmoLocal);
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [t?.gizmo, t?.gizmoLocal]);

  useEffect(() => {
    getAdapters().then(setAdapters);
    cadAvailable().then(setCad).catch(() => {});
    refresh();
    recoveryList().then(setRecovery).catch(() => {});
    const offV = onViewportEvent((e: ViewportEvent) => {
      if (e.type === 'ready') { push(`viewport ready on ${e.adapter}`); }
      else if (e.type === 'deviceRecreated') { push('device recreated (recovered from device loss)'); }
      else if (e.type === 'error') { push(`error: ${e.message}`); }
      const w = waiters.current;
      waiters.current = [];
      w.forEach(f => f(e));
    });
    const offD = onDocumentEvent((e: DocumentEvent) => {
      if (e.type === 'document.changed' || e.type === 'selection.changed') { refresh(); }
      else if (e.type === 'deleteBlocked') { setConfirm({kind: 'delete', id: e.id, dependents: e.dependents}); }
      else if (e.type === 'viewportPress') { setPressN(n => n + 1); }
      else if (e.type === 'contextMenu') { setContextEvent({n: ++ctxSeq.current, target: e.target, id: e.id, x: e.x, y: e.y}); }
      else if (e.type === 'commandRejected') { push(`rejected: ${e.code} - ${e.message}`); refresh(); }
      else if (e.type === 'shortcut') {
        if (e.name === 'save' || e.name === 'saveAs') { save(e.name === 'saveAs'); }
        else if (e.name === 'new') { withDiscardCheck('new', doNew); }
        else if (e.name === 'open') { withDiscardCheck('open', doOpen); }
        else if (e.name === 'import') { doImport(); }
      }
    });
    const i = setInterval(() => getTelemetry(ID).then(setT), 500);
    launchArgs().then(a => {
      if (a.includes('--selftest')) { runSelfTest(); } else if (a.includes('--inputtest')) { runInputTestHost(a.includes('--resume')); }
      else {  // normal start: quiet update check a few seconds after launch (never in the test modes, never blocks the UI)
        settingsGet().then(s => { setAutoUpdateState(s.autoUpdateCheck !== false); if (s.autoUpdateCheck !== false) { setTimeout(() => checkUpdate(false), 6000); } });
      }
    });
    return () => { offV(); offD(); clearInterval(i); };
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, []);

  const checkUpdate = async (manual: boolean) => {
    setUpd({state: 'checking'});
    const r: UpdateInfo = await updateCheck(APP_VERSION).catch(e => ({ok: false, error: String(e?.message ?? e)}));
    if (!r.ok) { setUpd({state: 'error', error: r.error}); if (manual) { push(`update check failed: ${r.error}`); } }
    else if (r.available) { setUpd({state: 'available', info: r}); push(`update available: ${r.version}`); }
    else { setUpd({state: 'uptodate'}); if (manual) { push(`Anishape ${APP_VERSION} is up to date`); } }
  };
  const installUpdate = async () => {
    const info = upd.info;
    if (!info) { return; }
    setUpd({state: 'downloading', info});
    const d: {ok: boolean; error?: string; path?: string} = await updateDownload(info).catch(e => ({ok: false, error: String(e?.message ?? e)}));
    if (!d.ok || !d.path) { setUpd({state: 'error', info, error: d.error}); push(`update failed: ${d.error}`); return; }
    push(`update ${info.version} downloaded and verified (SHA-256); starting the installer`);
    setUpd({state: 'installing', info});
    const r = await updateInstall(d.path);
    if (!r.ok) { setUpd({state: 'error', info, error: r.error}); push(`update failed: ${r.error}`); }
  };
  const cmd = async (type: string, payload: object = {}) => {
    const r = await docCommand(type, payload);
    if (!r.ok) { push(`${type}: ${r.error?.code} - ${r.error?.message}`); }
    return r;
  };
  const save = async (saveAs: boolean) => {
    const r = await projectSave('', saveAs);
    refocus();
    if (r.ok) { push(`saved ${r.path}`); } else if (!r.cancelled) { push(`save failed: ${r.error}`); }
    refresh();
  };
  /** Asks before discarding unsaved work. Reads the authoritative state (not a cached copy) so a just-made edit can never be missed. */
  const withDiscardCheck = async (next: 'new' | 'open', action: () => Promise<unknown>) => {
    const d = await docState().catch(() => docRef.current);
    if (d?.dirty) { setConfirm({kind: 'discard', next}); } else { await action(); refresh(); }
  };
  const doImportPath = async (path: string) => {
    const name = path.split(/[\\/]/).pop() ?? path;
    setBusy(`Importing ${name}…`);
    const job = startJob(`Import ${name}`);
    let jobOk = false, jobDetail = '';
    try {
      if (/\.(urdf|usd|usda|usdc|usdz)$/i.test(path)) {  // robot or USD stage: parse, validate, resolve, decode off the UI thread; one undoable command; a failed import creates nothing
        const rr = await importRobot(path, {placement: 'beside'});
        const rep: ImportReport | undefined = rr.ok ? rr.result.report : rr.error?.details?.report;
        if (rep) { setReport(rep); }
        if (rr.ok && rep) {
          const c = rep.counts;
          push(`imported robot ${rep.robot}: ${c.links} links, ${c.joints} joints, ${c.decodedMeshes} meshes decoded${c.missingMeshes ? `, ${c.missingMeshes} missing` : ''} (${rep.status})`);
          if (rep.status !== 'ready') { push(`warning: ${rep.status} import, see Diagnostics`); setLayouts(ls => ({...ls, [ws]: {...ls[ws], bottom: {...ls[ws].bottom, open: true, tab: 'diagnostics'}}})); }
          command(ID, {type: 'viewport.frame', selected: false});  // the whole scene: the selected root is only a small frame
          jobOk = true; jobDetail = `${rep.status}, ${c.links} links`;
        } else {
          push(`import failed: ${rr.error?.message}`);
          setLayouts(ls => ({...ls, [ws]: {...ls[ws], bottom: {...ls[ws].bottom, open: true, tab: 'diagnostics'}}}));
          jobDetail = rr.error?.message ?? '';
        }
        return;
      }
      const r = await importMesh(path, {placement: 'beside'});  // never lands inside what is already in the scene
      if (r.ok) {
        const w = (r.diagnostics as {message: string}[]).length;
        push(`imported ${r.result.format.toUpperCase()}: ${r.result.triangles.toLocaleString()} triangles${w ? `, ${w} warning(s)` : ''}`);
        (r.diagnostics as {message: string}[]).slice(0, 3).forEach(d => push(`warning: ${d.message}`));
        command(ID, {type: 'viewport.frame'});
        jobOk = true; jobDetail = `${r.result.triangles.toLocaleString()} triangles`;
      } else { push(`import failed: ${r.error?.message}`); jobDetail = r.error?.message ?? ''; }
    } finally { endJob(job, jobOk, jobDetail); setBusy(''); refresh(); }
  };
  const doImport = async () => { const p = await pickMeshFile(); refocus(); if (p.ok && p.path) { await doImportPath(p.path); refocus(); } };
  const defaultPlate: Feature = {
    type: 'extrude', depth: 0.01,
    sketch: {plane: 'XY', profiles: [{kind: 'rect', x: 0, y: 0, w: 0.04, h: 0.02}, {kind: 'circle', cx: 0.02, cy: 0.01, r: 0.004, hole: true}]},
  };
  const addPart = async () => {
    const r = await docCommand('geometry.extrude.create', {name: 'Plate', feature: defaultPlate, translation: [doc && doc.nodes.length ? Math.max(...doc.nodes.map(n => n.translation[0])) + 0.6 : 0, 0, 0]});  // beside what is already there
    if (r.ok) { setRejected([]); command(ID, {type: 'viewport.frame', selected: true}); } else { reject(r); }
  };
  const blankPart: Feature = {
    type: 'part',
    features: [{type: 'sketch', id: 'sketch1', plane: 'XY', profiles: [{kind: 'rect', x: 0, y: 0, w: 0.04, h: 0.02}]}, {type: 'extrude', sketch: 'sketch1', depth: 0.01}],
  };
  const addCadPart = async () => {
    const r = await docCommand('geometry.extrude.create', {name: 'Part', feature: blankPart, translation: [doc && doc.nodes.length ? Math.max(...doc.nodes.map(n => n.translation[0])) + 0.6 : 0, 0, 0]});
    if (r.ok) { setRejected([]); command(ID, {type: 'viewport.frame', selected: true}); } else { reject(r); }
  };
  /** Replaces the whole feature of the selected part: rebuilt natively as one undo step, or rejected with diagnostics that name the feature. */
  const setFeature = async (f: Feature) => {
    if (!sel?.feature) { return; }
    const r = await docCommand('geometry.feature.update', {id: sel.id, feature: f});
    if (r.ok) { setRejected([]); } else { reject(r); }
  };
  /** Appends a sketch / extrude / revolve / fillet / chamfer / boolean placed from the part's real bounds. */
  const addStep = async (kind: Parameters<typeof makeSteps>[0]) => {
    if (!sel?.feature) { return; }
    const asset = doc?.assets?.find(x => x.id === sel.asset);
    const f = toPart(sel.feature);
    f.features.push(...makeSteps(kind, f, asset?.boundsMin ?? [0, 0, 0], asset?.boundsMax ?? [0.04, 0.02, 0.01]));
    delete f.rollback;  // a new feature always applies
    await setFeature(f);
  };
  const exportDrawing = async () => {
    if (!sel) { return; }
    const p = await pickExportFile(7, `${sel.name.replace(/[^A-Za-z0-9_-]+/g, '_')}.svg`);
    refocus();
    if (!p.ok || !p.path) { return; }
    const job = startJob(`Drawing ${p.path.split(/[\\/]/).pop()}`);
    const r = await docCommand('geometry.exportDrawing', {id: sel.id, path: p.path});
    endJob(job, r.ok, r.ok ? `${r.result?.lines} lines, scale ${r.result?.scale >= 1 ? `${r.result.scale}:1` : `1:${Math.round(1 / r.result.scale)}`}` : r.error?.message);
    push(r.ok ? `drawing written: ${p.path}` : `drawing failed: ${r.error?.message}`);
  };
  const reject = (r: {error?: {message: string; details?: any}}) => {
    const diags: {message: string; entity: string}[] = r.error?.details?.diagnostics ?? [];
    setRejected(diags.length ? diags.map(d => `${d.entity}: ${d.message}`) : [r.error?.message ?? 'rejected']);
  };
  /** Edits one parameter of the selected part: the whole feature is rebuilt natively, or rejected with exact diagnostics. */
  const editFeature = async (mut: (f: ExtrudeFeature) => void) => {
    if (sel?.feature?.type !== 'extrude') { return; }
    const f: ExtrudeFeature = JSON.parse(JSON.stringify(sel.feature));
    mut(f);
    const r = await docCommand('geometry.feature.update', {id: sel.id, feature: f});
    if (r.ok) { setRejected([]); } else { reject(r); }
  };
  const exportAs = async (kind: 2 | 3) => {
    if (!sel) { return; }
    const p = await pickExportFile(kind, `${sel.name}.${kind === 2 ? 'step' : 'stl'}`);
    refocus();
    if (!p.ok || !p.path) { return; }
    const job = startJob(`Export ${p.path.split(/[\\/]/).pop()}`);
    const r = await docCommand(kind === 2 ? 'geometry.exportStep' : 'geometry.exportStl', {id: sel.id, path: p.path, unit: 'mm'});
    endJob(job, r.ok, r.ok ? undefined : r.error?.message);
    push(r.ok ? `exported ${p.path}` : `export failed: ${r.error?.message}`);
  };
  /** Scene / robot export. kind 4 = choose the format in the dialog, 5 = URDF, 6 = USD. `selectionOnly` exports the selected node and everything below it. */
  const exportSceneTo = async (kind: 4 | 5 | 6, selectionOnly: boolean) => {
    if (selectionOnly && !sel) { return; }
    const base = (selectionOnly && sel ? sel.name : doc?.meta.name || 'Anishape').replace(/[^A-Za-z0-9_-]+/g, '_');
    const p = await pickExportFile(kind as any, `${base}.${kind === 5 ? 'urdf' : 'usda'}`);
    refocus();
    if (!p.ok || !p.path) { return; }
    const name = p.path.split(/[\\/]/).pop() ?? p.path;
    const job = startJob(`Export ${name}`);
    setBusy(`Exporting ${name}…`);
    try {
      const r = await exportScene(p.path, {id: selectionOnly && sel ? sel.id : undefined});
      endJob(job, r.ok, r.ok ? `${r.result.geometries} shapes, ${Number(r.result.triangles).toLocaleString()} triangles` : r.error?.message);
      if (r.ok) {
        push(`exported ${name} (${r.result.format.toUpperCase()}, ${r.result.files.length} file(s))`);
        (r.result.warnings as string[]).slice(0, 2).forEach(w => push(`warning: ${w}`));
      } else { push(`export failed: ${r.error?.message}`); }
    } finally { setBusy(''); }
  };
  const doNew = async () => { await projectNew(); refresh(); };
  const doOpen = async () => { const r = await projectOpen(''); refocus(); if (!r.ok && !r.cancelled) { push(`open failed: ${r.error}`); } refresh(); };

  const sel = doc?.nodes.find(n => n.id === doc.selection[0]) ?? null;
  const setGizmoMode = (m: typeof gizmo, l = local, s = snap) => {
    setGizmo(m);
    command(ID, {type: 'viewport.gizmo', mode: m, local: l, snapTranslate: SNAPS[s].t, snapAngle: SNAPS[s].a});
  };
  const frame = (selected: boolean) => command(ID, {type: 'viewport.frame', selected});
  const view = (preset: string) => command(ID, {type: 'camera.preset', preset});

  // ---------------------------------------------------------------- M1 + M2 self-test (no input injection)
  const nextEvent = (type: string, timeoutMs = 6000) =>
    new Promise<ViewportEvent | null>(resolve => {
      const timer = setTimeout(() => resolve(null), timeoutMs);
      const w = (e: ViewportEvent) => { if (e.type === type) { clearTimeout(timer); resolve(e); } else { waiters.current.push(w); } };
      waiters.current.push(w);
    });


  // ---------------------------------------------------------------- real-input test host (tools/test-input.ps1)
  // The app only publishes where things are on screen and what state it is in; the PowerShell harness injects real
  // mouse/keyboard input and decides pass/fail from this report. Nothing here simulates input.
  async function runInputTestHost(resume: boolean) {
    await sleep(800);
    if (!resume) {
      await projectNew();
      await docCommand('scene.node.create', {kind: 'box', name: 'A', translation: [0, 0, 0.5]});
      await docCommand('scene.node.create', {kind: 'cylinder', name: 'B', translation: [2.2, 0.6, 0.4], scale: [0.8, 0.8, 0.8]});
      await docCommand('scene.node.create', {kind: 'sphere', name: 'C', translation: [-1.8, -1.2, 0.75]});
      await docCommand('scene.select', {ids: []});
      command(ID, {type: 'viewport.frame'});
    }
    let seq = 0;
    if (!resume) {  // frame the scene once the layout has settled (the viewport size changes while the window appears)
      let last = -1, stable = 0;
      for (let i = 0; i < 40 && stable < 3; i++) { await sleep(250); const w = (await getTelemetry(ID))?.width ?? 0; stable = w === last && w > 0 ? stable + 1 : 0; last = w; }
      command(ID, {type: 'viewport.frame'});
    }
    for (;;) {
      try {
        const [d, tm, geo, pr, rec] = await Promise.all([docState(), getTelemetry(ID), windowGeometry(), viewportProbe(ID), recoveryList()]);
        const rect = await new Promise<any>(res => vpRef.current ? (vpRef.current as any).measureInWindow((x: number, y: number, w: number, h: number) => res({x, y, w, h})) : res(null));
        await writeReport(JSON.stringify({running: true, inputtest: true, seq: seq++, doc: d, tel: tm, geo, probe: pr, rect, recovery: rec, log: logRef.current}));
      } catch (e: any) { await writeReport(JSON.stringify({running: true, inputtest: true, seq: seq++, error: String(e?.message ?? e)})); }
      await sleep(200);
    }
  }

  async function runSelfTest() {
    try {
      await runSelfTestInner();
    } catch (e: any) {
      await writeReport(JSON.stringify({pass: false, error: String(e?.message ?? e), stack: String(e?.stack ?? '')}));
      quitApp();
    }
  }

  async function runSelfTestInner() {
    const checks: {name: string; pass: boolean; detail: string}[] = [];
    const ok = (name: string, pass: boolean, detail = '') => { checks.push({name, pass, detail}); writeReport(JSON.stringify({running: true, checks})); };
    const tel = async () => (await getTelemetry(ID)) as ViewportTelemetry;
    const near = (a: number, b: number, tol: number) => Math.abs(a - b) <= tol;
    const waitFor = async (pred: () => Promise<boolean>, ms = 4000) => { for (let i = 0; i < ms / 100; i++) { if (await pred()) { return true; } await sleep(100); } return false; };
    const node = async (id: string) => (await docState()).nodes.find(n => n.id === id)!;

    let docEvents = 0;
    const offCount = onDocumentEvent(() => { docEvents++; });
    await projectNew();
    await sleep(300);
    const a = (await docCommand('scene.node.create', {kind: 'box', name: 'A', translation: [0, 0, 0.5]})).result.id as string;
    const b = (await docCommand('scene.node.create', {kind: 'cylinder', name: 'B', translation: [2.2, 0.6, 0.4], scale: [0.8, 0.8, 0.8]})).result.id as string;
    const c = (await docCommand('scene.node.create', {kind: 'sphere', name: 'C', translation: [-1.8, -1.2, 0.75]})).result.id as string;

    // ---- M1 checks, now with a document-driven scene
    let tm = await tel();
    for (let i = 0; i < 40 && !(tm && tm.frames > 0 && tm.objects === 3); i++) { await sleep(250); tm = await tel(); }
    ok('native viewport renders its first frame', !!tm && tm.frames > 0, tm ? `frames=${tm.frames}` : 'no telemetry');
    ok('document edits reach the native renderer (3 nodes -> 3 render objects)', tm?.objects === 3, `objects=${tm?.objects}`);
    ok('document events reach JavaScript (change + selection)', docEvents >= 5, `events=${docEvents}`);
    offCount();
    ok('telemetry reports the real DXGI adapter', !!tm?.adapter && !/Basic Render/i.test(tm.adapter), tm?.adapter ?? '');
    const ad = await getAdapters();
    const selAd = ad.find(x => x.selected);
    ok('selected adapter is hardware D3D12', !!selAd && selAd.d3d12 && !selAd.software, selAd?.name ?? 'none');
    const width0 = tm?.width ?? 0;

    for (const [name, id] of [['A', a], ['B', b], ['C', c]] as const) {
      const p = nextEvent('selection');
      command(ID, {type: 'viewport.pickObject', nodeId: id});
      const e = (await p) as any;
      const st = await docState();
      ok(`ray pick through object ${name} selects it in the DOCUMENT`, !!e && e.id > 0 && st.selection.length === 1 && st.selection[0] === id, `selection=${st.selection.join(',')}`);
    }
    {
      const p = nextEvent('selection');
      command(ID, {type: 'viewport.pickObject', nodeId: ''});
      const e = (await p) as any;
      ok('ray pick on empty space clears the selection', e?.id === 0 && (await docState()).selection.length === 0);
    }

    await sleep(1600);
    const f1 = (await tel()).frames;
    await sleep(2200);
    const f2 = (await tel()).frames;
    ok('idle: no frames are rendered while nothing changes', f2 - f1 <= 1, `frames over 2.2 s idle: ${f2 - f1}`);

    command(ID, {type: 'camera.preset', preset: 'top'});
    command(ID, {type: 'viewport.frame'});
    await sleep(900);
    const f3 = (await tel()).frames;
    ok('commands wake the render thread (render on demand)', f3 > f2, `frames ${f2} -> ${f3}`);
    command(ID, {type: 'viewport.orthographic', on: true});
    await sleep(900);
    ok('orthographic toggle applied natively', (await tel()).ortho === true);
    command(ID, {type: 'viewport.orthographic', on: false});
    command(ID, {type: 'camera.preset', preset: 'iso'});
    command(ID, {type: 'viewport.frame'});
    setPanelW(120);
    await sleep(1500);
    const width1 = (await tel()).width;
    ok('RN layout change resizes the native render target', width1 > width0, `width ${width0} -> ${width1}`);
    const fBefore = (await tel()).frames;
    const mr = await testMinimizeRestore().catch(e => String(e?.message ?? e));
    ok('window can be minimised and restored (viewport survives)', mr === 'minimized-and-restored', mr);
    command(ID, {type: 'camera.preset', preset: 'front'});
    await sleep(900);
    const tAfterMin = await tel();
    ok('rendering resumes after minimise/restore', tAfterMin.frames > fBefore && tAfterMin.deviceRecreations === 0, `frames ${fBefore} -> ${tAfterMin.frames}`);
    command(ID, {type: 'camera.preset', preset: 'iso'});
    command(ID, {type: 'viewport.frame'});

    // ---- M2: native gizmos commit ONE document command per drag
    const pickA = nextEvent('selection');
    command(ID, {type: 'viewport.pickObject', nodeId: a});
    await pickA;
    const s0 = await docState();
    const undo0 = s0.undoDepth;
    command(ID, {type: 'debug.gizmoDrag', mode: 'translate', axis: 0, amount: 0.5});
    ok('translate gizmo drag commits to the document', await waitFor(async () => (await docState()).revision > s0.revision), 'no revision change');
    const s1 = await docState();
    const nA1 = await node(a);
    ok('gizmo translate moved X by +0.5 m and left Y/Z alone', near(nA1.translation[0], 0.5, 0.03) && near(nA1.translation[1], 0, 1e-3) && near(nA1.translation[2], 0.5, 1e-3), `t=${nA1.translation.map(v => v.toFixed(3)).join(',')}`);
    ok('the whole drag is ONE undo step', s1.undoDepth === undo0 + 1, `undoDepth ${undo0} -> ${s1.undoDepth}`);
    await docCommand('history.undo', {});
    ok('undo reverts the gizmo move exactly', near((await node(a)).translation[0], 0, 1e-9));
    await docCommand('history.redo', {});
    ok('redo re-applies it', near((await node(a)).translation[0], 0.5, 0.03));

    const rv = (await docState()).revision;
    command(ID, {type: 'debug.gizmoDrag', mode: 'rotate', axis: 2, amount: 90});
    await waitFor(async () => (await docState()).revision > rv);
    const q = (await node(a)).rotation;
    ok('rotate gizmo: 90 degree ring drag stores a 90 degree rotation about Z', near(q[2], 0.7071, 0.03) && near(q[3], 0.7071, 0.03), `q=${q.map(v => v.toFixed(3)).join(',')}`);
    const rv2 = (await docState()).revision;
    command(ID, {type: 'debug.gizmoDrag', mode: 'scale', axis: 0, amount: 1.5});
    await waitFor(async () => (await docState()).revision > rv2);
    const sc = (await node(a)).scale;
    ok('scale gizmo: X handle 1.5x scales X only', near(sc[0], 1.5, 0.05) && near(sc[1], 1, 1e-3), `scale=${sc.map(v => v.toFixed(3)).join(',')}`);
    command(ID, {type: 'viewport.gizmo', mode: 'none'});

    // ---- M2: command API behaviour
    const cur = await docState();
    const stale = await docCommand('scene.node.rename', {id: a, name: 'stale'}, cur.revision - 1);
    ok('stale expectedRevision is rejected (REVISION_CONFLICT)', !stale.ok && stale.error?.code === 'REVISION_CONFLICT', stale.error?.code ?? 'accepted');
    const child = (await docCommand('scene.node.create', {kind: 'box', name: 'child', parentId: a})).result.id as string;
    const del = await docCommand('scene.node.delete', {id: a});
    ok('deleting a node with dependents is refused with the dependent list', !del.ok && del.error?.code === 'HAS_DEPENDENTS' && del.error.details.dependentIds.length === 1, del.error?.code ?? '');
    const casc = await docCommand('scene.node.delete', {id: a, cascade: true});
    ok('cascade delete removes the subtree', casc.ok && (await docState()).nodes.length === 2, `nodes=${(await docState()).nodes.length}`);
    await waitFor(async () => (await tel()).objects === 2);
    ok('renderer drops deleted nodes', (await tel()).objects === 2);
    await docCommand('history.undo', {});
    const afterUndo = await docState();
    ok('undo restores the deleted subtree', afterUndo.nodes.length === 4 && !!afterUndo.nodes.find(n => n.id === child));
    await waitFor(async () => (await tel()).objects === 4);
    ok('renderer follows the undo', (await tel()).objects === 4);

    // ---- M2: save / open / recovery
    const dir = await tempDir();
    const file = `${dir}anishape-m2-selftest.anishape`;
    const before = await docState();
    const sv = await projectSave(file, false);
    ok('save writes a verified project file', sv.ok, sv.error ?? '');
    ok('project is clean right after saving', !(await docState()).dirty);
    await docCommand('scene.node.rename', {id: b, name: 'B-edited'});
    ok('an edit makes the project dirty', (await docState()).dirty);
    await projectNew();
    ok('new project is empty', (await docState()).nodes.length === 0);
    const op = await projectOpen(file);
    const reopened = await docState();
    ok('open restores the saved document', op.ok && reopened.nodes.length === before.nodes.length && reopened.meta.projectId === before.meta.projectId && !reopened.dirty, op.error ?? '');
    ok('restored node data is exact', JSON.stringify(reopened.nodes) === JSON.stringify(before.nodes));
    const bad = await projectOpen(`${dir}does-not-exist.anishape`);
    ok('opening a missing file reports an error and keeps the open document', !bad.ok && !bad.cancelled && (await docState()).nodes.length === before.nodes.length, bad.error ?? '');

    await docCommand('scene.node.create', {kind: 'sphere', name: 'unsaved work'});
    const as = await autosaveNow();
    const rl = await recoveryList();
    const mine = rl.find(r => r.projectId === before.meta.projectId);
    ok('autosave writes a recovery file that is listed for this project', as.ok && !!mine, as.error ?? '');
    ok('autosave did not modify the user file', JSON.stringify((await (async () => { await projectNew(); await projectOpen(file); return docState(); })()).nodes) === JSON.stringify(before.nodes));
    if (mine) {
      const rr = await recoveryRestore(mine.file);
      const restored = await docState();
      ok('recovery restores the unsaved work (marked dirty)', rr.ok && restored.nodes.some(n => n.name === 'unsaved work') && restored.dirty, rr.error ?? '');
      await recoveryDiscard(mine.file);
      ok('discarding removes the recovery entry', !(await recoveryList()).some(r => r.projectId === before.meta.projectId));
    }

    // ---- device loss last (scene is document-driven, must come back identical)
    const rec = nextEvent('deviceRecreated', 8000);
    command(ID, {type: 'debug.removeDevice'});
    const re = await rec;
    ok('device removal is detected and recovered', !!re);
    await sleep(800);
    command(ID, {type: 'camera.preset', preset: 'iso'});
    await sleep(900);
    const t5 = await tel();
    ok('rendering continues after device recovery with the document scene', t5.deviceRecreations === 1 && t5.objects === (await docState()).nodes.length, `recreations=${t5.deviceRecreations} objects=${t5.objects}`);

    const pass = checks.every(x => x.pass);
    await writeReport(JSON.stringify({pass, checks, telemetry: t5}, null, 2));
    quitApp();
  }

  // the self-test narrows the right dock to prove that an RN layout change resizes the native render target
  const setPanelW = (w: number) => setLayouts(ls => ({...ls, [ws]: {...ls[ws], right: {...ls[ws].right, w}}}));

  if (!nativeAvailable) {
    return <View style={{flex: 1, backgroundColor: '#080B14', padding: 24}}><Text style={{color: '#FF647C'}}>AnishapeEngine native module not found.</Text></View>;
  }

  // ---------------------------------------------------------------- UI: the workbench shell renders this context and dispatches back through `a`
  const deleteSel = async () => {
    if (!sel) { return; }
    const r = await docCommand('scene.node.delete', {id: sel.id});
    if (!r.ok && r.error?.code === 'HAS_DEPENDENTS') { setConfirm({kind: 'delete', id: sel.id, dependents: r.error.details.dependentIds.length}); }
  };
  const addPrim = (kind: string) => {  // new shapes land beside what is there instead of inside it
    const x = doc && doc.nodes.length ? Math.max(...doc.nodes.map(n => n.translation[0])) + 0.8 : 0;
    cmd('scene.node.create', {kind, translation: [x, 0, kind === 'frame' ? 0 : 0.5]});
  };
  focusViewport.fn = () => { command(ID, {type: 'viewport.focus'}); };
  const ctx: Ctx = {
    ID, doc, sel, t, adapters, logs, jobs, busy, pressN, update: upd, autoUpdate, report, contextEvent, cad, gizmo, local, snap, recovery, confirm, rejected, ws, setWs, layouts, setLayouts, vpRef,
    a: {
      checkUpdate: () => { checkUpdate(true); }, installUpdate: () => { installUpdate(); }, dismissUpdate: () => setUpd(u => ({...u, dismissed: true})),
      setAutoUpdate: on => { setAutoUpdateState(on); settingsSet({autoUpdateCheck: on}); },
      exportScene: exportSceneTo,
      about: () => push('Anishape 0.1.0-alpha (native workbench). Unsigned preview build; see the release notes for what is and is not implemented.'),
      shortcuts: () => push('Shortcuts: Q/W/E/R tools, X world/local, F frame, Shift+F frame all, 1/3/7/0 views, Ctrl+D duplicate, Del delete, Ctrl+Z/Y undo/redo, Ctrl+N/O/S/I file, right-click context menu.'),
      importUrdf: doImport, setJoint: (id, value) => { docCommand('robot.joint.set', {id, value}).then(r => { if (!r.ok) { push(`joint: ${r.error?.message}`); } }); },
      jointBegin: () => { docCommand('history.begin', {label: 'Move joint'}); }, jointEnd: () => { docCommand('history.commit', {}); },
      newProject: () => withDiscardCheck('new', doNew), openProject: () => withDiscardCheck('open', doOpen), save, importDialog: doImport, exportAs, addPrim, addPart, addCadPart, addStep, setFeature, exportDrawing,
      duplicate: () => { if (sel) { cmd('scene.node.duplicate', {id: sel.id}); } }, remove: deleteSel, deselect: () => { cmd('scene.select', {ids: []}); },
      undo: () => { cmd('history.undo'); }, redo: () => { cmd('history.redo'); }, select: id => { cmd('scene.select', {ids: [id]}); },
      toggleVisible: n => { cmd('scene.node.visibility', {id: n.id, visible: n.visible === false}); }, rename: (id, name) => { cmd('scene.node.rename', {id, name}); },
      transform: patch => { if (sel) { cmd('scene.node.transform', {id: sel.id, ...patch}); } }, material: patch => { if (sel) { cmd('scene.node.material', {id: sel.id, ...patch}); } },
      editFeature, setTool: m => setGizmoMode(m), setLocal: l => { setLocal(l); setGizmoMode(gizmo, l); }, setSnap: i => { setSnap(i); setGizmoMode(gizmo, local, i); },
      frame, view, ortho: on => command(ID, {type: 'viewport.orthographic', on}), grid: on => command(ID, {type: 'viewport.grid', on}),
      restore: async () => { const r = await recoveryRestore(recovery[0].file); if (r.ok) { setRecovery([]); refresh(); } else { push(`recovery failed: ${r.error}`); } },
      discardRecovery: async () => { await recoveryDiscard(recovery[0].file); setRecovery(await recoveryList()); },
      confirmYes: async () => {
        const c = confirm;
        setConfirm(null);
        if (!c) { return; }
        if (c.kind === 'delete') { await cmd('scene.node.delete', {id: c.id, cascade: true}); } else { await (c.next === 'new' ? doNew() : doOpen()); }
        refresh();
      },
      confirmNo: () => setConfirm(null), legacy: () => { launchLegacy().then(r => { if (!r.ok) { push(`could not start the legacy studio: ${r.error}`); } }); },
    },
  };
  return <Workbench c={ctx} />;
}
