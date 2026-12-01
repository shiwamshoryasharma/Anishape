// The workbench shell (V3): title bar, classic menu bar, workspace tabs, contextual toolbar, left / right / bottom docks with splitters,
// a flat edge-to-edge viewport, context menus and a status bar. State lives in ViewportLab (document + engine); this file renders
// and dispatches only. Every surface (menus, toolbar, context menus, command search) uses the same command registry below.
import React, {useEffect, useRef, useState} from 'react';
import {Pressable, ScrollView, Text, View} from 'react-native';
import AnishapeViewport from '../native/AnishapeViewportNativeComponent';
import {NodeEditorPanel} from './material';
import {AssetsPanel, ConsolePanel, DiagnosticsPanel, FeaturesPanel, HomePanel, Inspector, JobsPanel, JointPanel, MaterialPanel, SceneOutliner, TimelinePanel} from './panels';
import {Btn, Ico, MenuItem, MenuPopover, PanelBoundary, PanelTab, Pill, SearchField, ShapeIcon, Splitter, TBtn, Tip, VSep, focusViewport} from './kit';
import {G, T} from './tokens';
import {Ctx, Layout, REASON, SNAPS, WsId} from './types';

// eslint-disable-next-line @typescript-eslint/no-var-requires
const VERSION: string = require('../../package.json').version;

export const WORKSPACES: {id: WsId; title: string; icon: string}[] = [
  {id: 'home', title: 'Home', icon: G.home}, {id: 'model', title: 'Model', icon: G.cube}, {id: 'mesh', title: 'Mesh', icon: G.component}, {id: 'assembly', title: 'Assembly', icon: G.puzzle},
  {id: 'robot', title: 'Robot', icon: G.link}, {id: 'materials', title: 'Materials', icon: G.color}, {id: 'simulate', title: 'Simulate', icon: G.play}, {id: 'script', title: 'Script', icon: G.code},
];
const mk = (leftOpen: boolean, rightOpen: boolean, bottomOpen: boolean, h: number, tab: Layout['bottom']['tab'], rtab: Layout['right']['tab'] = 'inspector'): Layout => ({
  left: {w: 220, open: leftOpen, tab: 'scene'}, right: {w: 300, open: rightOpen, tab: rtab}, bottom: {h, open: bottomOpen, tab},
});
export const defaultLayouts = (): Record<WsId, Layout> => ({
  home: mk(false, false, false, 96, 'console'), model: mk(true, true, false, 150, 'console'), mesh: mk(true, true, false, 120, 'assets'), assembly: mk(true, true, true, 180, 'timeline'),
  robot: mk(true, true, true, 160, 'diagnostics', 'joint'), materials: mk(true, true, false, 120, 'assets', 'material'), simulate: mk(true, true, true, 180, 'timeline'), script: mk(true, true, true, 160, 'console'),
});
/** There is ONE studio: modelling, CAD, robots and surfacing share one viewport. The layout map keeps its shape but only this key is used. */
const WS: WsId = 'model';
const clamp = (v: number, lo: number, hi: number) => Math.min(hi, Math.max(lo, v));

type Cmd = {id: string; label: string; title: string; tip: string; icon?: string; shape?: string; hint?: string; run: (e?: any) => void; off?: string; active?: boolean; text?: string};

function makeCommands(c: Ctx, openMenu: (id: string, e: any) => void): Record<string, Cmd> {
  const a = c.a, sel = c.sel;
  const noSel = sel ? undefined : REASON.select;
  const mkc = (id: string, label: string, title: string, tip: string, o: Partial<Cmd> & {run: Cmd['run']}): Cmd => ({id, label, title, tip, ...o});
  const list: Cmd[] = [
    mkc('file.new', 'New', 'New project', 'New project', {hint: 'Ctrl+N', icon: G.page, run: a.newProject}),
    mkc('file.open', 'Open…', 'Open…', 'Open a project', {hint: 'Ctrl+O', icon: G.open, run: a.openProject}),
    mkc('file.save', 'Save', 'Save', 'Save the project', {hint: 'Ctrl+S', icon: G.save, run: () => a.save(false), active: !!c.doc?.dirty}),
    mkc('file.saveAs', 'Save as…', 'Save As…', 'Save the project under a new name', {hint: 'Ctrl+Shift+S', icon: G.save, run: () => a.save(true)}),
    mkc('file.import', 'Import…', 'Mesh, STEP or URDF…', 'Import a mesh (STL, OBJ, glTF, DAE), STEP or URDF file', {hint: 'Ctrl+I', icon: G.import, run: a.importDialog}),
    mkc('robot.importUrdf', 'Import URDF…', 'Import URDF robot…', 'Import a robot from a URDF file (meshes are resolved next to it or through package roots)', {icon: G.link, run: a.importUrdf}),
    mkc('file.exportStep', 'Export STEP…', 'STEP…', 'Export the selected part as STEP', {icon: G.export, run: () => a.exportAs(2), off: c.sel?.kind === 'part' ? undefined : 'Select a parametric part first.'}),
    mkc('file.exportDrawing', 'Export drawing…', 'Drawing (SVG, DXF)…', 'Export a three-view drawing with hidden lines and overall dimensions', {icon: G.page, run: a.exportDrawing, off: c.sel?.kind === 'part' ? undefined : 'Select a parametric part first.'}),
    mkc('file.exportStl', 'Export STL…', 'STL…', 'Export the selected part as STL', {icon: G.export, run: () => a.exportAs(3), off: c.sel?.kind === 'part' ? undefined : 'Select a parametric part first.'}),
    mkc('edit.undo', 'Undo', 'Undo', 'Undo', {hint: 'Ctrl+Z', icon: G.undo, run: a.undo, off: c.doc && c.doc.undoDepth > 0 ? undefined : 'Nothing to undo.'}),
    mkc('edit.redo', 'Redo', 'Redo', 'Redo', {hint: 'Ctrl+Y', icon: G.redo, run: a.redo, off: c.doc && c.doc.redoDepth > 0 ? undefined : 'Nothing to redo.'}),
    mkc('edit.duplicate', 'Duplicate', 'Duplicate', 'Duplicate the selection', {hint: 'Ctrl+D', icon: G.copy, run: a.duplicate, off: noSel}),
    mkc('edit.delete', 'Delete', 'Delete', 'Delete the selection', {hint: 'Del', icon: G.del, run: a.remove, off: noSel}),
    mkc('edit.deselect', 'Deselect all', 'Select none', 'Clear the selection', {icon: G.close, run: a.deselect, off: noSel}),
    mkc('edit.hide', 'Hide', sel?.visible === false ? 'Show' : 'Hide', 'Hide or show the selection', {icon: sel?.visible === false ? G.eye : G.eyeOff, run: () => sel && a.toggleVisible(sel), off: noSel}),
    mkc('edit.resetTransform', 'Reset transform', 'Reset transform', 'Move the selection to its parent origin without rotation or scale', {run: () => a.transform({translation: [0, 0, 0], rotation: [0, 0, 0, 1], scale: [1, 1, 1]}), off: noSel}),
    mkc('tool.select', 'Q Select', 'Select', 'Select (no gizmo)', {hint: 'Q', icon: G.pointer, text: 'Select', run: () => a.setTool('none'), active: c.gizmo === 'none'}),
    mkc('tool.move', 'W Move', 'Move', 'Move gizmo', {hint: 'W', icon: G.move, text: 'Move', run: () => a.setTool('translate'), active: c.gizmo === 'translate'}),
    mkc('tool.rotate', 'E Rotate', 'Rotate', 'Rotate gizmo', {hint: 'E', icon: G.rotate, text: 'Rotate', run: () => a.setTool('rotate'), active: c.gizmo === 'rotate'}),
    mkc('tool.scale', 'R Scale', 'Scale', 'Scale gizmo', {hint: 'R', icon: G.scale, text: 'Scale', run: () => a.setTool('scale'), active: c.gizmo === 'scale'}),
    mkc('create.box', 'Box', 'Box', 'Add a box', {shape: 'box', run: () => a.addPrim('box')}),
    mkc('create.cylinder', 'Cylinder', 'Cylinder', 'Add a cylinder', {shape: 'cylinder', run: () => a.addPrim('cylinder')}),
    mkc('create.sphere', 'Sphere', 'Sphere', 'Add a sphere', {shape: 'sphere', run: () => a.addPrim('sphere')}),
    mkc('create.frame', 'Frame', 'Axes frame', 'Add an axes frame', {shape: 'frame', run: () => a.addPrim('frame')}),
    mkc('create.cadPart', 'Part+', 'Part with feature history', 'Add a parametric part you can extend with sketches, cuts, revolves, fillets and booleans', {shape: 'part', run: a.addCadPart, off: c.cad ? undefined : REASON.cad}),
    mkc('create.part', 'Plate', 'Parametric plate (sketch + extrude)', 'Add a parametric plate (sketch + extrude)', {shape: 'part', run: a.addPart, off: c.cad ? undefined : REASON.cad}),
    mkc('view.frameSel', 'Frame selected', 'Frame selection', 'Fit the selection in view', {hint: 'F', icon: G.fit, run: () => a.frame(true)}),
    mkc('view.frameAll', 'Frame all', 'Frame all', 'Fit everything in view', {hint: 'Shift+F', icon: G.fit, run: () => a.frame(false)}),
    mkc('view.persp', 'Perspective', 'Perspective', 'Perspective camera', {run: () => a.ortho(false), active: !c.t?.ortho}),
    mkc('view.ortho', 'Orthographic', 'Orthographic', 'Orthographic camera', {run: () => a.ortho(true), active: !!c.t?.ortho}),
    mkc('view.iso', 'Isometric view', 'Isometric', 'Isometric view', {hint: '0', run: () => a.view('iso')}),
    mkc('view.front', 'Front view', 'Front', 'Front view', {hint: '1', run: () => a.view('front')}),
    mkc('view.right', 'Right view', 'Right', 'Right view', {hint: '3', run: () => a.view('right')}),
    mkc('view.top', 'Top view', 'Top', 'Top view', {hint: '7', run: () => a.view('top')}),
    mkc('view.grid', 'Toggle grid', 'Show grid', 'Show or hide the ground grid', {icon: G.grid, run: () => a.grid(c.t?.grid === false), active: c.t?.grid !== false}),
    mkc('view.local', 'Gizmo space', 'Gizmo in local space', 'Switch the gizmo between world and local axes', {hint: 'X', run: () => a.setLocal(!c.local), active: c.local}),
    mkc('app.legacy', 'Open legacy studio', 'Open the legacy studio…', 'Start the alpha-1 URDF studio (separate engine)', {icon: G.link, run: a.legacy}),
    mkc('menu.features', 'Features', 'Features', 'Feature commands', {icon: G.repair, text: 'Features', run: e => openMenu('features', e)}),
    mkc('menu.snap', 'Snap', 'Snapping', 'Snapping step', {icon: G.ruler, text: SNAPS[c.snap].label === 'Off' ? 'Snap' : SNAPS[c.snap].label, run: e => openMenu('snap', e), active: c.snap > 0}),
    mkc('robot.joint.zero', 'Set joint to zero', 'Set joint to zero', 'Return the selected link\'s joint to position 0', {run: () => sel && a.setJoint(sel.id, 0), off: sel?.joint && sel.joint.type !== 'fixed' ? undefined : 'Select a robot link with a moving joint.'}),
    mkc('assembly.addLink', 'Add Link', 'Add link', 'Add a robot link', {icon: G.cube, run: () => {}, off: REASON.robot}),
    mkc('assembly.addJoint', 'Add Joint', 'Add joint', 'Add a joint between two links', {icon: G.link, run: () => {}, off: REASON.robot}),
    mkc('assembly.validate', 'Validate', 'Validate robot', 'Validate the robot', {icon: G.check, run: () => {}, off: 'Import already validates the graph; a standalone validator is not built yet.'}),
    mkc('file.exportScene', 'Export scene…', 'Scene (USD, glTF, URDF, OBJ, STL)…', 'Export the whole scene; the file type you pick decides the format', {icon: G.export, run: () => a.exportScene(4, false), off: c.doc && c.doc.nodes.length ? undefined : 'The scene is empty.'}),
    mkc('file.exportSelection', 'Export selection…', 'Selection (USD, glTF, URDF, OBJ, STL)…', 'Export the selected node and everything below it', {icon: G.export, run: () => a.exportScene(4, true), off: noSel}),
    mkc('robot.exportUrdf', 'Export URDF…', 'Export URDF…', 'Export the robot as URDF with STL meshes next to it', {icon: G.export, run: () => a.exportScene(5, !!c.sel), off: c.doc && c.doc.nodes.some(n => n.joint) ? undefined : 'Import or build a robot with joints first.'}),
    mkc('robot.exportUsd', 'Convert to USD…', 'Convert robot / scene to USD…', 'Write the robot or the scene as USD (.usda): hierarchy, transforms, meshes, materials, joint data', {icon: G.export, run: () => a.exportScene(6, !!c.sel && !!c.sel.joint), off: c.doc && c.doc.nodes.length ? undefined : 'The scene is empty.'}),
    mkc('sim.play', 'Run', 'Play', 'Run the simulation', {icon: G.play, run: () => {}, off: REASON.sim}),
    mkc('sim.pause', 'Pause', 'Pause', 'Pause', {icon: G.pause, run: () => {}, off: REASON.sim}),
    mkc('sim.step', 'Step', 'Step', 'Advance one step', {icon: G.step, run: () => {}, off: REASON.sim}),
    mkc('sim.reset', 'Reset', 'Reset', 'Restore the authored pose', {icon: G.refresh, run: () => {}, off: REASON.sim}),
    mkc('script.run', 'Run script', 'Run script', 'Run a script', {icon: G.play, run: () => {}, off: REASON.script}),
    mkc('mat.color', 'Material', 'Material and colour', 'Open the material editor: colour wheel and node graph', {icon: G.color, run: () => c.setLayouts(ls => ({...ls, [WS]: {...ls[WS], right: {...ls[WS].right, open: true, tab: 'material'}}})), off: noSel}),
    mkc('mat.texture', 'Texture', 'Image texture', 'Add an image texture node to the selected material', {icon: G.library, run: () => c.setLayouts(ls => ({...ls, [WS]: {...ls[WS], right: {...ls[WS].right, open: true, tab: 'material'}}})), off: noSel}),
    mkc('paint.brush', 'Paint', 'Paint on the surface', 'Draw colour directly on the model', {icon: G.paint, run: () => {}, off: REASON.paint}),
    ...(['sketch:Sketch:Add a sketch on a plane', 'boss:Boss:Extrude a sketch to add material', 'cut:Cut:Cut a hole through the part', 'revolve:Revolve:Revolve a profile about an axis', 'fillet:Fillet:Round edges', 'chamfer:Chamfer:Bevel edges', 'boolean:Boolean:Combine with a box, cylinder or sphere'] as const).map(x => {
      const [k, n, tip] = x.split(':');
      return mkc('model.' + k, n, n, tip, {icon: G.repair, run: () => a.addStep(k as any), off: sel?.kind === 'part' && c.cad ? undefined : c.cad ? REASON.featureSel : REASON.cad});
    }),
    ...['sweep:Sweep', 'loft:Loft'].map(x => {
      const [k, n] = x.split(':');
      return mkc('model.' + k, n, n, n, {run: () => {}, off: REASON.feature});
    }),
  ];
  return Object.fromEntries(list.map(x => [x.id, x]));
}

const RAIL: {title: string; items: string[]}[] = [
  {title: 'TRANSFORM', items: ['tool.select', 'tool.move', 'tool.rotate', 'tool.scale']},
  {title: 'CREATE', items: ['create.box', 'create.cylinder', 'create.sphere', 'create.frame']},
  {title: 'CAD', items: ['create.cadPart', 'model.sketch', 'model.boss', 'model.cut', 'model.revolve', 'model.fillet', 'model.chamfer', 'model.boolean']},
  {title: 'ROBOT', items: ['robot.importUrdf', 'robot.joint.zero', 'assembly.addLink', 'assembly.addJoint']},
  {title: 'SURFACE', items: ['mat.color', 'mat.texture', 'paint.brush']},
];
const RAIL_LABEL: Record<string, string> = {
  'tool.select': 'Select', 'tool.move': 'Move', 'tool.rotate': 'Rotate', 'tool.scale': 'Scale', 'create.box': 'Box', 'create.cylinder': 'Cylinder', 'create.sphere': 'Sphere', 'create.frame': 'Axes',
  'create.cadPart': 'New part', 'model.sketch': 'Sketch', 'model.boss': 'Boss', 'model.cut': 'Cut', 'model.revolve': 'Revolve', 'model.fillet': 'Fillet', 'model.chamfer': 'Chamfer', 'model.boolean': 'Boolean',
  'robot.importUrdf': 'Import', 'robot.joint.zero': 'Joint 0', 'assembly.addLink': 'Link', 'assembly.addJoint': 'Joint', 'mat.color': 'Colour', 'mat.texture': 'Texture', 'paint.brush': 'Paint',
};
const RAIL_ICON: Record<string, string> = {
  'model.sketch': G.page, 'model.boss': G.add, 'model.cut': G.del, 'model.revolve': G.refresh, 'model.fillet': G.fit, 'model.chamfer': G.ruler, 'model.boolean': G.puzzle, 'create.cadPart': G.repair,
  'robot.importUrdf': G.import, 'robot.joint.zero': G.history, 'assembly.addLink': G.cube, 'assembly.addJoint': G.link,
};
const QUICK = ['file.new', 'file.open', 'file.save', 'file.import', '|', 'edit.undo', 'edit.redo'];

function RailBtn({m, label}: {m: Cmd; label: string}) {
  const [hover, setHover] = useState(false);
  const fg = m.off ? T.muted : m.active ? T.cyan : T.text;
  return (
    <View style={{zIndex: hover ? 70 : 1}}>
      <Pressable accessibilityRole="button" accessibilityLabel={m.label} accessibilityState={{disabled: !!m.off, selected: !!m.active}} onPress={m.off ? undefined : () => { m.run(); focusViewport.fn(); }}
        onHoverIn={() => setHover(true)} onHoverOut={() => setHover(false)}
        style={{width: 54, height: 46, borderRadius: 6, alignItems: 'center', justifyContent: 'center', gap: 3, borderWidth: 1, opacity: m.off ? 0.5 : 1,
          backgroundColor: m.active ? T.cyan + '22' : hover && !m.off ? T.hover : 'transparent', borderColor: m.active ? T.cyan + '88' : 'transparent'}}>
        {m.shape ? <ShapeIcon kind={m.shape} size={17} color={fg} /> : m.icon ? <Ico g={m.icon} size={16} color={fg} /> : null}
        <Text numberOfLines={1} style={{color: fg, fontSize: 10, fontWeight: '600'}}>{label}</Text>
      </Pressable>
      {hover ? <Tip text={`${m.tip}${m.hint ? `  (${m.hint})` : ''}`} reason={m.off} below={false} /> : null}
    </View>
  );
}

function MenuBarItem({label, open, onPress, onHover, onX}: {label: string; open: boolean; onPress: () => void; onHover: () => void; onX: (x: number) => void}) {
  const [hover, setHover] = useState(false);
  return (
    <Pressable accessibilityRole="menuitem" accessibilityLabel={`${label} menu`} accessibilityState={{expanded: open}} onPress={onPress} onHoverIn={() => { setHover(true); onHover(); }} onHoverOut={() => setHover(false)} onLayout={e => onX(e.nativeEvent.layout.x)}
      style={{height: 24, paddingHorizontal: 9, borderRadius: 4, justifyContent: 'center', backgroundColor: open ? T.hover : hover ? T.raised : 'transparent'}}>
      <Text style={{color: T.text, fontSize: 12.5}}>{label}</Text>
    </Pressable>
  );
}

const MENU_NAMES = ['File', 'Edit', 'View', 'Create', 'Tools', 'Window', 'Help'];

export default function Workbench({c}: {c: Ctx}) {
  const [menu, setMenu] = useState<{id: string; x: number; y: number; right?: boolean} | null>(null);
  const [ctxMenu, setCtxMenu] = useState<{x: number; y: number; target: 'object' | 'background'} | null>(null);
  const [q, setQ] = useState('');
  const [size, setSize] = useState({w: 1200, h: 700});
  const [welcome, setWelcome] = useState(true);
  const menuX = useRef<Record<string, number>>({});
  const start = useRef(0);
  const sel = c.sel;
  const L = c.layouts[WS];
  const setL = (p: Partial<Layout>) => c.setLayouts(ls => ({...ls, [WS]: {...ls[WS], ...p}}));
  const openMenu = (id: string, e: any) => { const ne = e?.nativeEvent ?? {}; setMenu({id, x: Math.max(8, (ne.pageX ?? ne.clientX ?? 300) - 24), y: (ne.pageY ?? ne.clientY ?? 130) + 18}); };
  const cmds = makeCommands(c, openMenu);
  const rootW = size.w;
  const wide = rootW >= 1320, narrow = rootW < 1100, tiny = rootW < 900;
  const isHome = false;
  const leftOpen = L.left.open && !isHome && !tiny;
  const rightOpen = L.right.open && !isHome;
  const bottomOpen = L.bottom.open && !isHome;
  const adapterShort = c.t ? c.t.adapter.replace(/NVIDIA GeForce |AMD Radeon |Intel\(R\) /g, '') : 'starting';

  // right click in the viewport: native resolved the target and selection; place the menu at the pointer in window coordinates
  useEffect(() => {
    const e = c.contextEvent;
    if (!e) { return; }
    c.vpRef.current?.measureInWindow((vx: number, vy: number) => setCtxMenu({x: vx + e.x, y: vy + e.y, target: e.target}));
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [c.contextEvent?.n]);
  useEffect(() => { if (c.doc && c.doc.nodes.length > 0) { setWelcome(false); } }, [c.doc?.nodes.length]);
  // one environment: the panel that edits what you selected comes forward (a part -> its features, a robot link -> its joint)
  const selKey = sel ? `${sel.id}|${sel.kind}|${sel.joint ? 'j' : ''}` : '';
  useEffect(() => {
    if (!sel) { return; }
    const want: Layout['right']['tab'] | null = sel.kind === 'part' && sel.feature ? 'features' : sel.joint ? 'joint' : null;
    const cur = c.layouts[WS].right.tab;
    if (want && cur !== want) { c.setLayouts(ls => ({...ls, [WS]: {...ls[WS], right: {...ls[WS].right, open: true, tab: want}}})); }
    else if (!want && (cur === 'features' || cur === 'joint')) { c.setLayouts(ls => ({...ls, [WS]: {...ls[WS], right: {...ls[WS].right, tab: 'inspector'}}})); }
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [selKey]);
  useEffect(() => { setMenu(null); setCtxMenu(null); }, [c.pressN]);  // a click on the native viewport dismisses menus

  const ci = (id: string, over: Partial<MenuItem> = {}): MenuItem => { const m = cmds[id]; return {label: m.title, hint: m.hint, icon: m.icon, disabled: !!m.off, reason: m.off, check: m.active && !m.icon && !m.shape ? true : undefined, onPress: m.run, ...over}; };
  const SEP: MenuItem = {label: '', divider: true};
  const gated = (label: string, reason: string): MenuItem => ({label, disabled: true, reason});
  const togglePanel = (what: 'left' | 'right' | 'bottom', tab?: string): MenuItem => {
    const title = what === 'left' ? 'Scene / Features' : what === 'right' ? 'Inspector' : tab ? tab[0].toUpperCase() + tab.slice(1) : 'Bottom panel';
    const on = what === 'bottom' ? L.bottom.open && (!tab || L.bottom.tab === tab) : what === 'left' ? L.left.open : L.right.open;
    return {label: title, check: on, onPress: () => {
      if (what === 'bottom') { setL({bottom: {...L.bottom, open: tab ? !(L.bottom.open && L.bottom.tab === tab) : !L.bottom.open, tab: (tab as Layout['bottom']['tab']) ?? L.bottom.tab}}); }
      else if (what === 'left') { setL({left: {...L.left, open: !L.left.open}}); } else { setL({right: {...L.right, open: !L.right.open}}); }
    }};
  };
  const primitives = (): MenuItem[] => [ci('create.box', {icon: undefined}), ci('create.cylinder', {icon: undefined}), ci('create.sphere', {icon: undefined})];
  const views = (): MenuItem[] => [ci('view.persp'), ci('view.ortho'), SEP, ci('view.front'), ci('view.right'), ci('view.top'), ci('view.iso')];
  function menuItems(id: string): MenuItem[] {
    if (id === 'features') {
      const f = (k: string): MenuItem => ci(k, {icon: undefined});
      return [ci('create.cadPart', {icon: G.repair}), {label: 'Quick plate (sketch + extrude)', disabled: !!cmds['create.part'].off, reason: cmds['create.part'].off, onPress: c.a.addPart, icon: G.repair}, SEP, f('model.sketch'), f('model.boss'), f('model.cut'), f('model.revolve'), f('model.fillet'), f('model.chamfer'), f('model.boolean'), SEP, f('model.sweep'), f('model.loft'), SEP, ci('file.exportDrawing', {icon: undefined})];
    }
    if (id === 'snap') { return SNAPS.map((s, i) => ({label: i === 0 ? 'Snapping off' : `Snap ${s.label} / ${s.a}°`, check: c.snap === i, onPress: () => c.a.setSnap(i)})); }
    if (id === 'settings') { return [{label: 'Reset layout', icon: G.refresh, onPress: () => c.setLayouts(defaultLayouts())}, {label: 'Check for updates…', icon: G.refresh, onPress: () => c.a.checkUpdate()}, {label: 'Check for updates automatically', check: c.autoUpdate, onPress: () => c.a.setAutoUpdate(!c.autoUpdate)}, ci('app.legacy'), SEP, {label: `Anishape ${VERSION}`, disabled: true}]; }
    const menus_robot = (): MenuItem[] => [{label: 'Robot', children: [ci('robot.importUrdf'), ci('robot.exportUrdf'), ci('robot.exportUsd'), SEP, ci('robot.joint.zero'), SEP, ci('assembly.addLink'), ci('assembly.addJoint'), ci('assembly.validate')]}, {label: 'Simulation', children: [ci('sim.play'), ci('sim.pause'), ci('sim.step'), ci('sim.reset')]}];
    const menus: Record<string, MenuItem[]> = {
      File: [ci('file.new'), ci('file.open'), SEP, ci('file.save'), ci('file.saveAs'), SEP,
        {label: 'Import', children: [ci('file.import'), ci('robot.importUrdf')]}, {label: 'Export', children: [ci('file.exportScene'), ci('file.exportSelection'), SEP, ci('robot.exportUrdf'), ci('robot.exportUsd'), SEP, ci('file.exportStep'), ci('file.exportStl'), ci('file.exportDrawing')]}, SEP,
        gated('Recent projects', 'Recent projects are not tracked yet.'), gated('Package project…', 'Not implemented yet.')],
      Edit: [ci('edit.undo'), ci('edit.redo'), SEP, gated('Cut / Copy / Paste', 'Clipboard is not implemented; use Duplicate.'), ci('edit.duplicate'), ci('edit.delete'), SEP, gated('Preferences…', 'Not implemented yet.')],
      View: [...views(), SEP, ci('view.frameSel'), ci('view.frameAll'), SEP, ci('view.grid'), ci('view.local'), SEP, gated('Split view / maximize viewport', 'Multiple viewports and docking are under development.')],
      Create: [{label: 'Primitive', children: primitives()}, ci('create.frame'), ci('create.cadPart'), ci('create.part'), SEP, ci('assembly.addLink'), ci('assembly.addJoint'), gated('Light / camera / sensor / collision shape', 'Not implemented yet.')],
      Select: [ci('edit.deselect'), gated('All / Invert / By type', 'Multi-selection is not implemented yet.')],
      Object: [{label: 'Transform', children: [ci('tool.move'), ci('tool.rotate'), ci('tool.scale'), SEP, ci('edit.resetTransform')]}, ci('edit.hide'), ci('edit.duplicate'), ci('edit.delete'), SEP, gated('Group / Parent', 'Not implemented yet (reparenting exists in the API only).')],
      Tools: [...menus_robot(), SEP, {label: 'Snapping', children: SNAPS.map((s, i) => ({label: i === 0 ? 'Off' : `${s.label} / ${s.a}°`, check: c.snap === i, onPress: () => c.a.setSnap(i)}))}, {label: 'CAD features', children: menuItems('features')}, gated('Measure', 'Not implemented yet.')],
      Robot: [ci('robot.importUrdf'), ci('robot.exportUrdf'), ci('robot.exportUsd'), SEP, ci('robot.joint.zero'), SEP, ci('assembly.addLink'), ci('assembly.addJoint'), ci('assembly.validate')],
      Simulation: [ci('sim.play'), ci('sim.pause'), ci('sim.step'), ci('sim.reset')],
      Window: [{label: 'Panels', children: [togglePanel('left'), togglePanel('right'), SEP, togglePanel('bottom', 'console'), togglePanel('bottom', 'diagnostics'), togglePanel('bottom', 'jobs'), togglePanel('bottom', 'assets'), togglePanel('bottom', 'timeline')]},
        {label: 'Layouts', children: [{label: 'Reset layout', icon: G.refresh, onPress: () => c.setLayouts(defaultLayouts())}, gated('Save layout as…', 'Saved layouts are not implemented yet.')]},
        SEP, gated('New viewport', 'Multiple viewports are under development.'), gated('New floating window', 'Detached windows are under development.'), SEP, ci('app.legacy')],
      Help: [{label: 'Check for updates…', icon: G.refresh, onPress: () => c.a.checkUpdate()}, {label: 'Check for updates automatically', check: c.autoUpdate, onPress: () => c.a.setAutoUpdate(!c.autoUpdate)}, SEP, {label: `About Anishape ${VERSION}`, onPress: () => c.a.about()}, {label: 'Keyboard shortcuts', onPress: () => c.a.shortcuts()}],
    };
    return menus[id] ?? [];
  }
  const contextItems = (target: 'object' | 'background'): MenuItem[] => target === 'background'
    ? [{label: 'Add', children: [{label: 'Primitive', children: primitives()}, ci('create.frame'), ci('create.part')]}, ci('file.import'), ci('robot.importUrdf'), SEP, ci('view.frameAll'), {label: 'View', children: views()}, ci('view.grid'), SEP, gated('Paste', 'Clipboard is not implemented yet.')]
    : [{label: 'Transform', children: [ci('tool.move'), ci('tool.rotate'), ci('tool.scale'), SEP, ci('edit.resetTransform')]}, ci('edit.duplicate'), ci('edit.hide'), SEP,
      ...(sel?.joint ? [ci('robot.joint.zero'), SEP] : []), ci('view.frameSel'), {label: 'Properties', onPress: () => setL({right: {...L.right, open: true, tab: 'inspector'}})}, SEP, ci('edit.delete')];

  const toolbarBtn = (id: string, i: number) => {
    if (id === '|') { return <VSep key={`s${i}`} />; }
    const m = cmds[id];
    if (!m) { return null; }
    const showText = !!m.text && (wide || id.startsWith('menu.'));
    return <TBtn key={id} icon={m.icon} shape={m.shape} text={showText ? m.text : undefined} label={m.label} tip={`${m.tip}${m.hint ? `  (${m.hint})` : ''}`} onPress={m.run} active={m.active} disabled={!!m.off} reason={m.off} />;
  };
  const found = Object.values(cmds).filter(m => q.trim() && (m.title + ' ' + m.tip).toLowerCase().includes(q.trim().toLowerCase())).slice(0, 8);
  const openTab = (tab: Layout['bottom']['tab']) => setL({bottom: {...L.bottom, open: !(L.bottom.open && L.bottom.tab === tab), tab}});
  const status = c.busy || (c.logs[0] && Date.now() - c.logs[0].t < 9000 ? c.logs[0].text : '');
  const statusBad = /fail|rejected|error/i.test(status);
  const bottomTabs: [Layout['bottom']['tab'], string][] = [['nodes', 'Nodes'], ['console', 'Console'], ['diagnostics', 'Diagnostics'], ['jobs', 'Jobs'], ['assets', 'Assets']];
  const leftBody = <SceneOutliner c={c} />;
  const rightBody = L.right.tab === 'inspector' ? <Inspector c={c} /> : L.right.tab === 'joint' ? <JointPanel c={c} /> : L.right.tab === 'features' ? <FeaturesPanel c={c} /> : <MaterialPanel c={c} />;
  const bottomBody = L.bottom.tab === 'nodes' ? <NodeEditorPanel c={c} /> : L.bottom.tab === 'timeline' ? <TimelinePanel /> : L.bottom.tab === 'console' ? <ConsolePanel c={c} /> : L.bottom.tab === 'diagnostics' ? <DiagnosticsPanel c={c} /> : L.bottom.tab === 'jobs' ? <JobsPanel c={c} /> : <AssetsPanel c={c} />;
  const clampX = (x: number, w: number) => Math.max(4, Math.min(x, size.w - w - 4));
  const clampY = (y: number, h: number) => Math.max(4, Math.min(y, size.h - h - 4));

  return (
    <View onLayout={e => setSize({w: e.nativeEvent.layout.width, h: e.nativeEvent.layout.height})} style={{flex: 1, backgroundColor: T.canvas}}>
      {/* ---------------- title bar (32): drag region, no interactive controls */}
      <View style={{height: 32, paddingLeft: 12, paddingRight: 150, flexDirection: 'row', alignItems: 'center', gap: 10}}>
        <View style={{width: 20, height: 20, alignItems: 'center', justifyContent: 'center'}}>
          <View style={{position: 'absolute', width: 14, height: 14, borderRadius: 3, borderWidth: 2, borderColor: T.violet, transform: [{rotate: '45deg'}]}} />
          <View style={{width: 0, height: 0, borderLeftWidth: 4, borderRightWidth: 4, borderBottomWidth: 7, borderLeftColor: 'transparent', borderRightColor: 'transparent', borderBottomColor: T.cyan}} />
        </View>
        <Text style={{color: T.text, fontSize: 12, fontWeight: '800', letterSpacing: 2.5}}>ANISHAPE</Text>
        <Text style={{color: T.muted, fontSize: 11}}>{VERSION}</Text>
        <View style={{flex: 1}} />
        <Text numberOfLines={1} accessibilityLabel="Project title" style={{color: T.text, fontSize: 12.5, fontWeight: '600'}}>{c.doc?.meta.name ?? 'Untitled'}{c.doc?.dirty ? ' *' : ''}</Text>
        <View style={{flex: 1}} />
        {!narrow ? <View style={{flexDirection: 'row', alignItems: 'center', gap: 6}}><View style={{width: 6, height: 6, borderRadius: 3, backgroundColor: c.t ? T.success : T.orange}} /><Text style={{color: T.text2, fontSize: 11.5}}>{adapterShort}</Text></View> : null}
        {!narrow ? <Text style={{color: T.text2, fontSize: 11.5}}>{c.t && c.t.fps >= 0.5 ? `${c.t.fps.toFixed(0)} fps` : 'idle'}</Text> : null}
        {!narrow && c.t?.ramMB ? <Text style={{color: T.text2, fontSize: 11.5}}>{c.t.ramMB} MB</Text> : null}
      </View>

      {/* ---------------- menu bar (28) + command search */}
      <View style={{height: 28, flexDirection: 'row', alignItems: 'center', paddingHorizontal: 6, borderBottomWidth: 1, borderBottomColor: T.border, zIndex: 60}}>
        <ScrollView horizontal showsHorizontalScrollIndicator={false} contentContainerStyle={{alignItems: 'center'}} style={{flex: 1, overflow: 'visible'}}>
          {MENU_NAMES.map(n => (
            <MenuBarItem key={n} label={n} open={menu?.id === n} onX={x => { menuX.current[n] = x; }} onPress={() => setMenu(menu?.id === n ? null : {id: n, x: (menuX.current[n] ?? 0) + 6, y: 56})}
              onHover={() => { if (menu && menu.id !== n && MENU_NAMES.includes(menu.id)) { setMenu({id: n, x: (menuX.current[n] ?? 0) + 6, y: 56}); } }} />
          ))}
        </ScrollView>
        {!tiny ? <View style={{flexDirection: 'row', alignItems: 'center', gap: 1, paddingHorizontal: 6}}>{QUICK.map(toolbarBtn)}</View> : null}
        {!narrow ? (
          <View style={{width: 230, zIndex: 80}}>
            <SearchField value={q} onChange={setQ} placeholder="Find a command…" a11y="Command search" onSubmit={() => { const m = found.find(x => !x.off); if (m) { setQ(''); m.run(); } }} />
            {found.length > 0 ? (
              <View style={{position: 'absolute', top: 32, right: 0, width: 300, padding: 4, borderRadius: 6, backgroundColor: T.raised, borderWidth: 1, borderColor: T.border, zIndex: 95}}>
                {found.map(m => (
                  <Pressable key={m.id} accessibilityRole="button" accessibilityLabel={`Command ${m.title}`} disabled={!!m.off} onPress={() => { setQ(''); m.run(); focusViewport.fn(); }} style={{minHeight: 26, paddingHorizontal: 8, justifyContent: 'center', opacity: m.off ? 0.55 : 1}}>
                    <Text style={{color: T.text, fontSize: 12.5}}>{m.title}<Text style={{color: T.muted, fontSize: 11}}>  {m.hint ?? ''}</Text></Text>
                    {m.off ? <Text style={{color: T.orange, fontSize: 10.5}}>{m.off}</Text> : null}
                  </Pressable>
                ))}
              </View>
            ) : null}
          </View>
        ) : null}
      </View>

      {c.recovery.length > 0 && (
        <View style={{paddingHorizontal: 10, paddingVertical: 6, borderBottomWidth: 1, borderBottomColor: T.border, backgroundColor: T.orange + '14', flexDirection: 'row', alignItems: 'center', gap: 10, zIndex: 30}}>
          <Text style={{color: T.text, fontSize: 12.5, flex: 1}}>Unsaved work was recovered from "{c.recovery[0].name}". Restore it?</Text>
          <Btn label="Restore" tone={T.success} onPress={c.a.restore} /><Btn label="Discard" tone={T.danger} onPress={c.a.discardRecovery} />
        </View>
      )}
      {c.update.info && !c.update.dismissed && ['available', 'downloading', 'installing', 'error'].includes(c.update.state) && (
        <View style={{paddingHorizontal: 10, paddingVertical: 6, borderBottomWidth: 1, borderBottomColor: T.border, backgroundColor: (c.update.state === 'error' ? T.danger : T.cyan) + '14', flexDirection: 'row', alignItems: 'center', gap: 10, zIndex: 30}}>
          <Text style={{color: T.text, fontSize: 12.5, flex: 1}}>
            {c.update.state === 'available' ? `Version ${c.update.info.version} is available (you have ${VERSION}).` : c.update.state === 'downloading' ? `Downloading ${c.update.info.version} and verifying its SHA-256…`
              : c.update.state === 'installing' ? 'The installer is starting; Anishape will close.' : `Update failed: ${c.update.error}`}
          </Text>
          {c.update.state === 'available' ? <Btn label="Install and restart" tone={T.success} onPress={c.a.installUpdate} /> : null}
          {c.update.state === 'available' || c.update.state === 'error' ? <Btn label="Later" onPress={c.a.dismissUpdate} /> : null}
        </View>
      )}
      {c.confirm && (
        <View style={{paddingHorizontal: 10, paddingVertical: 6, borderBottomWidth: 1, borderBottomColor: T.border, backgroundColor: T.danger + '14', flexDirection: 'row', alignItems: 'center', gap: 10, zIndex: 30}}>
          <Text style={{color: T.text, fontSize: 12.5, flex: 1}}>{c.confirm.kind === 'delete' ? `This node has ${c.confirm.dependents} dependent node(s). Delete them too?` : 'You have unsaved changes. Discard them?'}</Text>
          <Btn label={c.confirm.kind === 'delete' ? 'Delete all' : 'Discard'} tone={T.danger} onPress={c.a.confirmYes} /><Btn label="Cancel" onPress={c.a.confirmNo} />
        </View>
      )}

      {/* ---------------- main area: docks + flat viewport */}
      <View style={{flex: 1}}>
        <View style={{flex: 1, flexDirection: 'row'}}>
          <View style={{width: 122, backgroundColor: T.panel, borderRightWidth: 1, borderRightColor: T.border}}>
            <ScrollView contentContainerStyle={{padding: 5, gap: 4}} showsVerticalScrollIndicator={false}>
              {RAIL.map(g => (
                <View key={g.title} style={{gap: 2}}>
                  <Text style={{color: T.muted, fontSize: 9.5, fontWeight: '700', letterSpacing: 1, paddingLeft: 3, paddingTop: 4}}>{g.title}</Text>
                  <View style={{flexDirection: 'row', flexWrap: 'wrap', gap: 2}}>
                    {g.items.map(id => cmds[id] ? <RailBtn key={id} m={{...cmds[id], icon: RAIL_ICON[id] ?? cmds[id].icon}} label={RAIL_LABEL[id] ?? cmds[id].label} /> : null)}
                  </View>
                </View>
              ))}
            </ScrollView>
          </View>
          {leftOpen ? (<>
            <View style={{width: L.left.w, backgroundColor: T.panel}}>
              <View style={{height: 28, paddingHorizontal: 10, justifyContent: 'center', borderBottomWidth: 1, borderBottomColor: T.border}}><Text style={{color: T.text2, fontSize: 11.5, fontWeight: '700', letterSpacing: 0.8}}>SCENE</Text></View>
              <PanelBoundary name="Scene" resetKey={`${L.left.tab}`}>{leftBody}</PanelBoundary>
            </View>
            <Splitter dir="v" onStart={() => { start.current = L.left.w; }} onResize={d => setL({left: {...L.left, w: clamp(start.current + d, 180, 400)}})} />
          </>) : null}

          <View style={{flex: 1, minWidth: 240}}>
            <View style={{height: isHome ? 0 : 28, overflow: 'hidden', flexDirection: 'row', alignItems: 'center', gap: 2, paddingHorizontal: 6, backgroundColor: T.panel, borderBottomWidth: isHome ? 0 : 1, borderBottomColor: T.border, zIndex: 45}}>
              <Pill label="Persp" a11y="Perspective" active={!c.t?.ortho} onPress={cmds['view.persp'].run} />
              <Pill label="Ortho" a11y="Orthographic" active={!!c.t?.ortho} onPress={cmds['view.ortho'].run} />
              <VSep />
              <Pill label="Solid" active tone={T.violet} />
              <Pill label="Wire" a11y="Wireframe" disabled reason={REASON.wire} />
              <View style={{flex: 1}} />
              <Pill label="Iso" a11y="Isometric view" onPress={cmds['view.iso'].run} />
              <Pill label="Front" a11y="Front view" onPress={cmds['view.front'].run} />
              <Pill label="Right" a11y="Right view" onPress={cmds['view.right'].run} />
              <Pill label="Top" a11y="Top view" onPress={cmds['view.top'].run} />
              <VSep />
              <Pill label="Grid" a11y="Toggle grid" active={c.t?.grid !== false} onPress={cmds['view.grid'].run} />
              <Pill label="Fit" a11y="Frame selected" onPress={() => c.a.frame(!!sel)} />
            </View>
            <View ref={c.vpRef} collapsable={false} style={{flex: 1, backgroundColor: T.viewport}}>
              <AnishapeViewport testID={c.ID} focusable style={{flex: 1}} />
              {!isHome ? <View pointerEvents="none" style={{position: 'absolute', left: 10, top: 8}}><Text style={{color: T.text2, fontSize: 11.5}}>{c.gizmo === 'none' ? 'Select' : c.gizmo === 'translate' ? 'Move' : c.gizmo === 'rotate' ? 'Rotate' : 'Scale'} · {c.t?.ortho ? 'Orthographic' : 'Perspective'} · Solid · {c.local ? 'Local' : 'World'}{c.snap > 0 ? ` · snap ${SNAPS[c.snap].label}` : ''}</Text></View> : null}
              {welcome && !isHome && c.doc && c.doc.nodes.length === 0 ? (
                <View style={{position: 'absolute', left: 0, right: 0, top: 0, bottom: 0, alignItems: 'center', justifyContent: 'center'}} pointerEvents="box-none">
                  <View style={{width: Math.min(640, size.w - 60), padding: 18, borderRadius: 8, backgroundColor: T.panel + 'f2', borderWidth: 1, borderColor: T.border, gap: 12}}>
                    <View style={{flexDirection: 'row', alignItems: 'center'}}>
                      <View style={{flex: 1}}><Text style={{color: T.text, fontSize: 16, fontWeight: '700'}}>Welcome to Anishape</Text><Text style={{color: T.text2, fontSize: 12}}>Design, assemble and inspect robots. Everything below does something real today.</Text></View>
                      <TBtn icon={G.close} label="Dismiss welcome" tip="Dismiss" onPress={() => setWelcome(false)} />
                    </View>
                    <View style={{flexDirection: 'row', gap: 20}}>
                      <View style={{flex: 1, gap: 6}}>
                        <Text style={{color: T.muted, fontSize: 10.5, fontWeight: '700', letterSpacing: 0.6}}>START</Text>
                        <Btn label="New part" icon={G.repair} onPress={() => { setWelcome(false); c.a.addPart(); }} disabled={!c.cad} reason={REASON.cad} />
                        <Btn label="Import robot (URDF)…" icon={G.link} onPress={() => { setWelcome(false); c.a.importUrdf(); }} />
                        <Btn label="Import a 3D model…" icon={G.import} onPress={() => { setWelcome(false); c.a.importDialog(); }} />
                        <Btn label="Open project…" icon={G.open} onPress={() => { setWelcome(false); c.a.openProject(); }} />
                        <Btn label="Empty project" onPress={() => setWelcome(false)} />
                      </View>
                      <View style={{flex: 1, gap: 6}}>
                        <Text style={{color: T.muted, fontSize: 10.5, fontWeight: '700', letterSpacing: 0.6}}>RECENT</Text>
                        <Text style={{color: T.text2, fontSize: 12}}>Recent projects are not tracked yet.</Text>
                        {c.recovery.length > 0 ? <Btn label="Recover session" tone={T.orange} onPress={c.a.restore} /> : null}
                        <Text style={{color: T.muted, fontSize: 11.5, marginTop: 8}}>Not built yet: assembly constraints, simulation, scripting, multi-window docking.</Text>
                      </View>
                    </View>
                  </View>
                </View>
              ) : null}
              {isHome ? <HomePanel c={c} /> : null}
            </View>
          </View>

          {rightOpen ? (<>
            <Splitter dir="v" onStart={() => { start.current = L.right.w; }} onResize={d => setL({right: {...L.right, w: clamp(start.current - d, 240, 480)}})} />
            <View style={{width: L.right.w, backgroundColor: T.panel}}>
              <View style={{flexDirection: 'row', borderBottomWidth: 1, borderBottomColor: T.border}}>
                <PanelTab label="Properties" on={L.right.tab === 'inspector'} onPress={() => setL({right: {...L.right, tab: 'inspector'}})} />
                <PanelTab label="Features" on={L.right.tab === 'features'} onPress={() => setL({right: {...L.right, tab: 'features'}})} />
                <PanelTab label="Material" on={L.right.tab === 'material'} onPress={() => setL({right: {...L.right, tab: 'material'}})} />
                <PanelTab label="Joint" on={L.right.tab === 'joint'} onPress={() => setL({right: {...L.right, tab: 'joint'}})} />
              </View>
              <PanelBoundary name="Inspector" resetKey={`${L.right.tab}|${sel?.id}`}>{rightBody}</PanelBoundary>
            </View>
          </>) : null}
        </View>

        {/* bottom dock */}
        {bottomOpen ? (<>
          <Splitter dir="h" onStart={() => { start.current = L.bottom.h; }} onResize={d => setL({bottom: {...L.bottom, h: clamp(start.current - d, 80, 400)}})} />
          <View style={{height: L.bottom.h, backgroundColor: T.panel, borderTopWidth: 1, borderTopColor: T.border}}>
            <View style={{height: 28, flexDirection: 'row', alignItems: 'center', paddingHorizontal: 4, borderBottomWidth: 1, borderBottomColor: T.border}}>
              {bottomTabs.map(([id, label]) => <PanelTab key={id} label={label} on={L.bottom.tab === id} onPress={() => setL({bottom: {...L.bottom, tab: id}})} />)}
              <View style={{flex: 1}} />
              <TBtn icon={G.down} label="Collapse bottom panel" tip="Collapse the bottom panel" onPress={() => setL({bottom: {...L.bottom, open: false}})} style={{height: 24}} />
            </View>
            <View style={{flex: 1}}><PanelBoundary name="bottom" resetKey={L.bottom.tab}>{bottomBody}</PanelBoundary></View>
          </View>
        </>) : !isHome ? (
          <View style={{height: 26, flexDirection: 'row', alignItems: 'center', paddingHorizontal: 4, backgroundColor: T.panel, borderTopWidth: 1, borderTopColor: T.border}}>
            {bottomTabs.map(([id, label]) => <PanelTab key={id} label={label} on={false} onPress={() => openTab(id)} />)}
          </View>
        ) : null}
      </View>

      {/* ---------------- status bar (22) */}
      <View style={{height: 22, flexDirection: 'row', alignItems: 'center', paddingHorizontal: 10, gap: 14, backgroundColor: T.canvas, borderTopWidth: 1, borderTopColor: T.border}}>
        <View style={{flexDirection: 'row', alignItems: 'center', gap: 6}}>
          <View style={{width: 6, height: 6, borderRadius: 3, backgroundColor: c.t ? T.success : T.orange}} />
          <Text style={{color: T.text2, fontSize: 11}}>{c.t ? 'Engine online' : 'Engine starting'}</Text>
        </View>
        <Text numberOfLines={1} style={{flex: 1, color: status ? (statusBad ? T.danger : T.orange) : T.muted, fontSize: 11}}>{status || (sel ? `${sel.name} · ${sel.translation.map(v => v.toFixed(3)).join(', ')} m` : 'Click an object to select it · drag to orbit · right-drag to pan · wheel to zoom · right-click for the context menu')}</Text>
        {!tiny ? <Text style={{color: T.muted, fontSize: 11}}>D3D12 · {c.t ? c.t.adapter : '-'}</Text> : null}
        {c.t && !narrow ? <Text style={{color: T.muted, fontSize: 11}}>VRAM {c.t.vramUsedMB}/{c.t.vramBudgetMB} MB · CPU {c.t.cpuFrameMs.toFixed(1)} ms{c.t.ramMB ? ` · ${c.t.ramMB} MB` : ''}</Text> : null}
        <Text style={{color: T.muted, fontSize: 11}}>units m · rev {c.doc?.revision ?? 0}</Text>
        <Text style={{color: T.muted, fontSize: 11}}>v{VERSION}</Text>
      </View>

      {menu || ctxMenu ? (<>
        <Pressable accessibilityElementsHidden onPress={() => { setMenu(null); setCtxMenu(null); }} style={{position: 'absolute', left: 0, right: 0, top: 0, bottom: 0, zIndex: 90, backgroundColor: '#00000001'}} />
        {menu ? <MenuPopover x={menu.right ? menu.x : clampX(menu.x, 250)} y={menu.y} right={menu.right} items={menuItems(menu.id)} onClose={() => setMenu(null)} /> : null}
        {ctxMenu ? <MenuPopover x={clampX(ctxMenu.x, 250)} y={clampY(ctxMenu.y, 260)} items={contextItems(ctxMenu.target)} onClose={() => setCtxMenu(null)} /> : null}
      </>) : null}
    </View>
  );
}
