// M2 workbench lab: native D3D12 viewport + document-driven outliner/inspector, undo/redo, save/open/recovery.
// Launch:  AnishapeStudio.exe --viewport-lab               (interactive)
//          AnishapeStudio.exe --viewport-lab --selftest     (drives the real commands, writes %TEMP%\anishape-m1-selftest.json, exits)
import React, {useCallback, useEffect, useRef, useState} from 'react';
import {Pressable, ScrollView, Text, TextInput, View} from 'react-native';
import AnishapeViewport from './native/AnishapeViewportNativeComponent';
import {
  AdapterInfo, DocNode, DocState, DocumentEvent, RecoveryItem, ViewportEvent, ViewportTelemetry, autosaveNow, command, docCommand, docState, getAdapters,
  getTelemetry, launchArgs, nativeAvailable, onDocumentEvent, onViewportEvent, projectNew, projectOpen, projectSave, quitApp, recoveryDiscard, recoveryList,
  recoveryRestore, importMesh, pickMeshFile, pickExportFile, cadAvailable, Feature, tempDir, testMinimizeRestore, viewportProbe, windowGeometry, writeReport,
} from './native/engine';
import {C} from './theme';
import {Btn, Chip, NumField, Row, Section} from './ui';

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
  const [gizmo, setGizmo] = useState<'none' | 'translate' | 'rotate' | 'scale'>('none');
  const [local, setLocal] = useState(false);
  const [recovery, setRecovery] = useState<RecoveryItem[]>([]);
  const [busy, setBusy] = useState('');
  const [cad, setCad] = useState(false);
  const [rejected, setRejected] = useState<string[]>([]);
  const [confirm, setConfirm] = useState<null | {kind: 'delete'; id: string; dependents: number} | {kind: 'discard'; next: 'new' | 'open'}>(null);
  const waiters = useRef<((e: ViewportEvent) => void)[]>([]);
  const vpRef = useRef<View>(null);
  const logRef = useRef<string[]>([]);
  logRef.current = log;
  const push = (s: string) => setLog(l => [s, ...l].slice(0, 7));

  const refresh = useCallback(async () => { try { setDoc(await docState()); } catch {} }, []);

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
      else if (e.type === 'commandRejected') { push(`rejected: ${e.code} - ${e.message}`); refresh(); }
      else if (e.type === 'shortcut') { save(e.name === 'saveAs'); }
    });
    const i = setInterval(() => getTelemetry(ID).then(setT), 500);
    launchArgs().then(a => { if (a.includes('--selftest')) { runSelfTest(); } else if (a.includes('--inputtest')) { runInputTestHost(a.includes('--resume')); } });
    return () => { offV(); offD(); clearInterval(i); };
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, []);

  const cmd = async (type: string, payload: object = {}) => {
    const r = await docCommand(type, payload);
    if (!r.ok) { push(`${type}: ${r.error?.code} - ${r.error?.message}`); }
    return r;
  };
  const save = async (saveAs: boolean) => {
    const r = await projectSave('', saveAs);
    if (r.ok) { push(`saved ${r.path}`); } else if (!r.cancelled) { push(`save failed: ${r.error}`); }
    refresh();
  };
  const withDiscardCheck = (next: 'new' | 'open', action: () => Promise<unknown>) => (doc?.dirty ? setConfirm({kind: 'discard', next}) : action().then(refresh));
  const doImportPath = async (path: string) => {
    setBusy(`Importing ${path.split(/[\\/]/).pop()}…`);
    try {
      const r = await importMesh(path, {placement: 'beside'});  // never lands inside what is already in the scene
      if (r.ok) {
        const w = (r.diagnostics as {message: string}[]).length;
        push(`imported ${r.result.format.toUpperCase()}: ${r.result.triangles.toLocaleString()} triangles${w ? `, ${w} warning(s)` : ''}`);
        (r.diagnostics as {message: string}[]).slice(0, 3).forEach(d => push(`warning: ${d.message}`));
        command(ID, {type: 'viewport.frame'});
      } else { push(`import failed: ${r.error?.message}`); }
    } finally { setBusy(''); refresh(); }
  };
  const doImport = async () => { const p = await pickMeshFile(); if (p.ok && p.path) { await doImportPath(p.path); } };
  const defaultPlate: Feature = {
    type: 'extrude', depth: 0.01,
    sketch: {plane: 'XY', profiles: [{kind: 'rect', x: 0, y: 0, w: 0.04, h: 0.02}, {kind: 'circle', cx: 0.02, cy: 0.01, r: 0.004, hole: true}]},
  };
  const addPart = async () => {
    const r = await docCommand('geometry.extrude.create', {name: 'Plate', feature: defaultPlate, translation: [doc && doc.nodes.length ? Math.max(...doc.nodes.map(n => n.translation[0])) + 0.6 : 0, 0, 0]});  // beside what is already there
    if (r.ok) { setRejected([]); command(ID, {type: 'viewport.frame'}); } else { reject(r); }
  };
  const reject = (r: {error?: {message: string; details?: any}}) => {
    const diags: {message: string; entity: string}[] = r.error?.details?.diagnostics ?? [];
    setRejected(diags.length ? diags.map(d => `${d.entity}: ${d.message}`) : [r.error?.message ?? 'rejected']);
  };
  /** Edits one parameter of the selected part: the whole feature is rebuilt natively, or rejected with exact diagnostics. */
  const editFeature = async (mut: (f: Feature) => void) => {
    if (!sel?.feature) { return; }
    const f: Feature = JSON.parse(JSON.stringify(sel.feature));
    mut(f);
    const r = await docCommand('geometry.feature.update', {id: sel.id, feature: f});
    if (r.ok) { setRejected([]); } else { reject(r); }
  };
  const exportAs = async (kind: 2 | 3) => {
    if (!sel) { return; }
    const p = await pickExportFile(kind, `${sel.name}.${kind === 2 ? 'step' : 'stl'}`);
    if (!p.ok || !p.path) { return; }
    const r = await docCommand(kind === 2 ? 'geometry.exportStep' : 'geometry.exportStl', {id: sel.id, path: p.path, unit: 'mm'});
    push(r.ok ? `exported ${p.path}` : `export failed: ${r.error?.message}`);
  };
  const doNew = async () => { await projectNew(); refresh(); };
  const doOpen = async () => { const r = await projectOpen(''); if (!r.ok && !r.cancelled) { push(`open failed: ${r.error}`); } refresh(); };

  const sel = doc?.nodes.find(n => n.id === doc.selection[0]) ?? null;
  const setGizmoMode = (m: typeof gizmo, l = local) => { setGizmo(m); command(ID, {type: 'viewport.gizmo', mode: m, local: l}); };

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

  const [panelW, setPanelW] = useState(330);

  if (!nativeAvailable) {
    return <View style={{flex: 1, backgroundColor: C.bg, padding: 24}}><Text style={{color: C.bad}}>AnishapeEngine native module not found.</Text></View>;
  }

  // ---------------------------------------------------------------- UI
  const roots = doc?.nodes.filter(n => !n.parent) ?? [];
  const order: {n: DocNode; depth: number}[] = [];
  const walk = (n: DocNode, depth: number) => { order.push({n, depth}); doc?.nodes.filter(x => x.parent === n.id).forEach(x => walk(x, depth + 1)); };
  roots.forEach(r => walk(r, 0));
  const upd = (patch: object) => sel && cmd('scene.node.transform', {id: sel.id, ...patch});
  const rpy = sel ? quatToRpyDeg(sel.rotation) : [0, 0, 0];
  const add = (kind: string) => cmd('scene.node.create', {kind, translation: [0, 0, kind === 'frame' ? 0 : 0.5]});

  return (
    <View style={{flex: 1, backgroundColor: C.bg}}>
      <View style={{height: 44, paddingLeft: 16, paddingRight: 150, flexDirection: 'row', alignItems: 'center', gap: 12}}>
        <Text style={{color: C.text, fontSize: 13, fontWeight: '800', letterSpacing: 4}}>ANISHAPE</Text>
        <Chip text="M2" color={C.accent2} />
        <Text style={{color: C.dim, fontSize: 12}}>{doc?.meta.name ?? '...'}{doc?.dirty ? ' *' : ''}{doc?.path ? `  -  ${doc.path}` : ''}</Text>
        <View style={{flex: 1}} />
        {busy ? <Text style={{color: C.warn, fontSize: 12}}>{busy}</Text> : null}
        <Text style={{color: C.faint, fontSize: 11.5}}>rev {doc?.revision ?? 0} · undo {doc?.undoDepth ?? 0} · redo {doc?.redoDepth ?? 0}</Text>
      </View>
      <View style={{flexDirection: 'row', flexWrap: 'wrap', gap: 6, paddingHorizontal: 12, paddingBottom: 8, alignItems: 'center'}}>
        <Btn compact label="New" onPress={() => withDiscardCheck('new', doNew)} />
        <Btn compact label="Open…" onPress={() => withDiscardCheck('open', doOpen)} />
        <Btn compact label="Save" onPress={() => save(false)} />
        <Btn compact label="Save as…" onPress={() => save(true)} />
        <Btn compact label="Import…" onPress={doImport} />
        {cad ? <Btn compact label="Part" onPress={addPart} /> : null}
        <Btn compact label="Undo" disabled={!doc || doc.undoDepth === 0} onPress={() => cmd('history.undo')} />
        <Btn compact label="Redo" disabled={!doc || doc.redoDepth === 0} onPress={() => cmd('history.redo')} />
        <Btn compact label="Box" onPress={() => add('box')} />
        <Btn compact label="Cylinder" onPress={() => add('cylinder')} />
        <Btn compact label="Sphere" onPress={() => add('sphere')} />
        <Btn compact label="Frame" onPress={() => add('frame')} />
        <Btn compact label="Delete" tone={C.bad} disabled={!sel} onPress={async () => { if (sel) { const r = await docCommand('scene.node.delete', {id: sel.id}); if (!r.ok && r.error?.code === 'HAS_DEPENDENTS') { setConfirm({kind: 'delete', id: sel.id, dependents: r.error.details.dependentIds.length}); } } }} />
        <View style={{width: 1, height: 22, backgroundColor: C.line2, marginHorizontal: 4}} />
        <Btn compact label="Q Select" active={gizmo === 'none'} onPress={() => setGizmoMode('none')} />
        <Btn compact label="W Move" active={gizmo === 'translate'} onPress={() => setGizmoMode('translate')} />
        <Btn compact label="E Rotate" active={gizmo === 'rotate'} onPress={() => setGizmoMode('rotate')} />
        <Btn compact label="R Scale" active={gizmo === 'scale'} onPress={() => setGizmoMode('scale')} />
        <Btn compact label={local ? 'Local' : 'World'} onPress={() => { setLocal(!local); setGizmoMode(gizmo, !local); }} />
        <Btn compact label="Frame" onPress={() => command(ID, {type: 'viewport.frame'})} />
      </View>

      {recovery.length > 0 && (
        <View style={{marginHorizontal: 12, marginBottom: 6, padding: 10, borderRadius: 8, borderWidth: 1, borderColor: C.warn + '88', backgroundColor: C.warn + '14', flexDirection: 'row', alignItems: 'center', gap: 10}}>
          <Text style={{color: C.text, fontSize: 12.5, flex: 1}}>Unsaved work was recovered from "{recovery[0].name}". Restore it?</Text>
          <Btn compact label="Restore" tone={C.good} onPress={async () => { const r = await recoveryRestore(recovery[0].file); if (r.ok) { setRecovery([]); refresh(); } else { push(`recovery failed: ${r.error}`); } }} />
          <Btn compact label="Discard" tone={C.bad} onPress={async () => { await recoveryDiscard(recovery[0].file); setRecovery(await recoveryList()); }} />
        </View>
      )}
      {confirm && (
        <View style={{marginHorizontal: 12, marginBottom: 6, padding: 10, borderRadius: 8, borderWidth: 1, borderColor: C.bad + '88', backgroundColor: C.bad + '14', flexDirection: 'row', alignItems: 'center', gap: 10}}>
          <Text style={{color: C.text, fontSize: 12.5, flex: 1}}>
            {confirm.kind === 'delete' ? `This node has ${confirm.dependents} dependent node(s). Delete them too?` : 'You have unsaved changes. Discard them?'}
          </Text>
          <Btn compact label={confirm.kind === 'delete' ? 'Delete all' : 'Discard'} tone={C.bad} onPress={async () => {
            const c = confirm;
            setConfirm(null);
            if (c.kind === 'delete') { await cmd('scene.node.delete', {id: c.id, cascade: true}); } else { await (c.next === 'new' ? doNew() : doOpen()); }
            refresh();
          }} />
          <Btn compact label="Cancel" onPress={() => setConfirm(null)} />
        </View>
      )}

      <View style={{flex: 1, flexDirection: 'row'}}>
        <View style={{width: 230, backgroundColor: C.panel, borderRightWidth: 1, borderRightColor: C.line}}>
          <Text style={{color: C.dim, fontSize: 11, fontWeight: '700', letterSpacing: 1.4, padding: 12}}>OUTLINER · {doc?.nodes.length ?? 0}</Text>
          <ScrollView contentContainerStyle={{paddingHorizontal: 8}}>
            {order.length === 0 && <Text style={{color: C.faint, fontSize: 12, padding: 8}}>Empty project. Add a shape from the toolbar, open a file, or press New.</Text>}
            {order.map(({n, depth}) => (
              <Pressable key={n.id} accessibilityRole="button" accessibilityLabel={`Outliner ${n.name}`} onPress={() => cmd('scene.select', {ids: [n.id]})}
                style={{height: 30, justifyContent: 'center', paddingLeft: 8 + depth * 14, borderRadius: 7, borderWidth: 1,
                  backgroundColor: doc?.selection[0] === n.id ? C.accent + '1c' : 'transparent', borderColor: doc?.selection[0] === n.id ? C.accent + '66' : 'transparent'}}>
                <Text numberOfLines={1} style={{color: doc?.selection[0] === n.id ? C.text : C.dim, fontSize: 12.5}}>{n.kind === 'frame' ? '◇' : n.kind === 'part' ? '⬢' : n.kind === 'mesh' ? '▲' : n.kind === 'sphere' ? '●' : n.kind === 'cylinder' ? '▮' : '■'}  {n.name}</Text>
              </Pressable>
            ))}
          </ScrollView>
        </View>

        <View ref={vpRef} collapsable={false} style={{flex: 1, margin: 8, borderRadius: 8, overflow: 'hidden'}}>
          <AnishapeViewport testID={ID} focusable style={{flex: 1}} />
        </View>

        <ScrollView style={{width: panelW, flexGrow: 0, flexShrink: 0, backgroundColor: C.panel, borderLeftWidth: 1, borderLeftColor: C.line}} contentContainerStyle={{padding: 14, gap: 8}}>
          {sel ? (<>
            <Section title="Inspector">
              <TextInput accessibilityLabel="Node name" key={sel.id + sel.name} defaultValue={sel.name} onEndEditing={e => { const v = e.nativeEvent.text.trim(); if (v && v !== sel.name) { cmd('scene.node.rename', {id: sel.id, name: v}); } }}
                style={{height: 30, borderRadius: 8, borderWidth: 1, borderColor: C.line, backgroundColor: '#ffffff08', color: C.text, paddingHorizontal: 10, paddingVertical: 0, fontSize: 13}} />
              <Row><Chip text={sel.kind} color={C.accent} />{sel.parent ? <Chip text="child" color={C.accent2} /> : null}</Row>
            </Section>
            {sel.kind === 'part' && sel.feature && (() => {
              const f = sel.feature as Feature;
              const mm = (v: number) => Math.round(v * 1e5) / 100;  // metres -> millimetres, 0.01 mm resolution
              const rect = f.sketch.profiles.find(p => p.kind === 'rect' && !p.hole) as Extract<Feature['sketch']['profiles'][number], {kind: 'rect'}> | undefined;
              const hole = f.sketch.profiles.find(p => p.kind === 'circle' && p.hole) as Extract<Feature['sketch']['profiles'][number], {kind: 'circle'}> | undefined;
              return (<>
                <Section title="Feature tree">
                  <Text style={{color: C.text, fontSize: 12}}>▸ Sketch · plane {f.sketch.plane}</Text>
                  {f.sketch.profiles.map((p, i) => (
                    <Text key={i} style={{color: C.dim, fontSize: 11.5, paddingLeft: 14}}>
                      {p.kind === 'rect' ? `▭ Rectangle ${mm(p.w)} × ${mm(p.h)} mm` : p.kind === 'circle' ? `○ Circle Ø${mm(p.r * 2)} mm` : `⬡ Polygon, ${p.points.length} points`}{p.hole ? '  (hole)' : ''}
                    </Text>
                  ))}
                  <Text style={{color: C.text, fontSize: 12}}>▸ Extrude · {mm(f.depth)} mm{f.symmetric ? ' (symmetric)' : ''}</Text>
                </Section>
                <Section title="Dimensions (mm)">
                  {rect ? <Row>
                    <NumField group="Width" label="W" value={mm(rect.w)} onCommit={v => editFeature(g => { (g.sketch.profiles.find(p => p.kind === 'rect' && !p.hole) as any).w = v / 1000; })} />
                    <NumField group="Height" label="H" value={mm(rect.h)} onCommit={v => editFeature(g => { (g.sketch.profiles.find(p => p.kind === 'rect' && !p.hole) as any).h = v / 1000; })} />
                  </Row> : null}
                  <Row>
                    <NumField group="Depth" label="D" value={mm(f.depth)} onCommit={v => editFeature(g => { g.depth = v / 1000; })} />
                    {hole ? <NumField group="Hole diameter" label="Ø" value={mm(hole.r * 2)} onCommit={v => editFeature(g => { (g.sketch.profiles.find(p => p.kind === 'circle' && p.hole) as any).r = v / 2000; })} /> : null}
                  </Row>
                  {rejected.length > 0 && (
                    <View accessible accessibilityLabel="Rejected edit" accessibilityRole="alert" style={{padding: 8, borderRadius: 8, borderWidth: 1, borderColor: C.bad + '88', backgroundColor: C.bad + '14', gap: 2}}>
                      <Text style={{color: C.bad, fontSize: 11.5, fontWeight: '700'}}>Edit rejected - the part is unchanged</Text>
                      {rejected.map((m, i) => <Text key={i} style={{color: C.text, fontSize: 11.5}}>{m}</Text>)}
                    </View>
                  )}
                  <Row>
                    <Btn compact label="Export STEP…" onPress={() => exportAs(2)} />
                    <Btn compact label="Export STL…" onPress={() => exportAs(3)} />
                  </Row>
                </Section>
              </>);
            })()}
            {(sel.kind === 'mesh' || sel.kind === 'part') && (() => {
              const a = doc?.assets?.find(x => x.id === sel.asset);
              return a ? (
                <Section title="Mesh">
                  <Text style={{color: C.text, fontSize: 12}}>{a.file || a.name} · {a.format.toUpperCase()}</Text>
                  <Text style={{color: C.dim, fontSize: 11.5}}>{a.triangles.toLocaleString()} triangles · {a.vertices.toLocaleString()} vertices · {a.materials} material(s)</Text>
                  <Text style={{color: C.dim, fontSize: 11.5}}>size {(a.boundsMax[0] - a.boundsMin[0]).toFixed(3)} × {(a.boundsMax[1] - a.boundsMin[1]).toFixed(3)} × {(a.boundsMax[2] - a.boundsMin[2]).toFixed(3)} m</Text>
                </Section>
              ) : null;
            })()}
            <Section title="Position (m)">
              <Row>{['X', 'Y', 'Z'].map((ax, i) => (
                <NumField key={ax} group="Position" label={ax} color={[C.x, C.y, C.z][i]} value={sel.translation[i]} onCommit={v => { const tr = [...sel.translation]; tr[i] = v; upd({translation: tr}); }} />))}</Row>
            </Section>
            <Section title="Rotation (deg, roll/pitch/yaw)">
              <Row>{['X', 'Y', 'Z'].map((ax, i) => (
                <NumField key={ax} group="Rotation" label={ax} color={[C.x, C.y, C.z][i]} value={rpy[i]} onCommit={v => { const r = [...rpy]; r[i] = v; upd({rpy: r.map(deg2rad)}); }} />))}</Row>
            </Section>
            <Section title="Size / scale">
              <Row>{['X', 'Y', 'Z'].map((ax, i) => (
                <NumField key={ax} group="Scale" label={ax} color={[C.x, C.y, C.z][i]} value={sel.scale[i]} onCommit={v => { const s = [...sel.scale]; s[i] = Math.max(0.001, v); upd({scale: s}); }} />))}</Row>
            </Section>
            <Section title="Material">
              <Row gap={6}>{swatches.map((s, i) => (
                <Pressable key={i} onPress={() => cmd('scene.node.material', {id: sel.id, color: s})}
                  style={{width: 24, height: 24, borderRadius: 7, backgroundColor: hex(s), borderWidth: 2, borderColor: hex(sel.color) === hex(s) ? '#fff' : 'transparent'}} />))}</Row>
            </Section>
          </>) : (
            <Text style={{color: C.faint, fontSize: 12.5, lineHeight: 19}}>Select a node in the outliner or click it in the viewport.{'\n\n'}W/E/R move, rotate, scale · Q select · X world/local · Ctrl+Z / Ctrl+Y undo, redo · Del delete · Ctrl+S save · F frame · Esc cancels a drag.</Text>
          )}
          <Section title="Native telemetry">
            {t ? (<>
              <Text style={{color: C.text, fontSize: 12}}>{t.adapter}</Text>
              <Text style={{color: C.dim, fontSize: 11.5}}>{t.width}×{t.height} · {t.fps.toFixed(0)} fps (on demand) · CPU {t.cpuFrameMs.toFixed(2)} ms · GPU {t.gpuFrameMs.toFixed(3)} ms</Text>
              <Text style={{color: C.dim, fontSize: 11.5}}>VRAM {t.vramUsedMB}/{t.vramBudgetMB} MB · objects {t.objects} · frames {t.frames}</Text>
              <Text style={{color: C.dim, fontSize: 11.5}}>device recreations {t.deviceRecreations}</Text>
            </>) : <Text style={{color: C.faint, fontSize: 12}}>waiting for the native viewport…</Text>}
            {adapters.map(x => <Text key={x.luid} style={{color: x.selected ? C.good : C.faint, fontSize: 11}}>{x.selected ? '● ' : '○ '}{x.name}{x.software ? ' (software, unused)' : ''}</Text>)}
          </Section>
          <Section title="Messages">
            {log.map((l, i) => <Text key={i} style={{color: C.faint, fontSize: 11.5}}>{l}</Text>)}
          </Section>
        </ScrollView>
      </View>
    </View>
  );
}
