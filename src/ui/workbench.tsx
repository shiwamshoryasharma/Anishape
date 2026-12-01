// The workbench shell: title bar, workspace tabs, contextual toolbar, utility rail, left / right / bottom docks with splitters,
// viewport column and status bar. State lives in ViewportLab (document + engine); this file renders and dispatches only.
import React, {useRef, useState} from 'react';
import {Pressable, ScrollView, Text, View} from 'react-native';
import AnishapeViewport from '../native/AnishapeViewportNativeComponent';
import {AssetsPanel, ConsolePanel, DiagnosticsPanel, FeaturesPanel, HomePanel, Inspector, JobsPanel, MaterialPanel, SceneOutliner, TimelinePanel} from './panels';
import {Btn, EmptyState, Floating, Ico, MenuItem, MenuPopover, Pill, SearchField, Splitter, StatusPill, TBtn, VSep} from './kit';
import {G, T} from './tokens';
import {Ctx, Layout, REASON, SNAPS, WsId} from './types';

// eslint-disable-next-line @typescript-eslint/no-var-requires
const VERSION: string = require('../../package.json').version;

export const WORKSPACES: {id: WsId; title: string; icon: string}[] = [
  {id: 'home', title: 'Home', icon: G.home}, {id: 'model', title: 'Model', icon: G.cube}, {id: 'mesh', title: 'Mesh', icon: G.component}, {id: 'assembly', title: 'Assembly', icon: G.link},
  {id: 'materials', title: 'Materials', icon: G.color}, {id: 'simulate', title: 'Simulate', icon: G.play}, {id: 'script', title: 'Script', icon: G.code}, {id: 'files', title: 'Files', icon: G.folder},
];
const mk = (leftOpen: boolean, rightOpen: boolean, bottomOpen: boolean, h: number, tab: Layout['bottom']['tab'], rtab: Layout['right']['tab'] = 'inspector'): Layout => ({
  left: {w: 240, open: leftOpen, tab: 'scene'}, right: {w: 300, open: rightOpen, tab: rtab}, bottom: {h, open: bottomOpen, tab},
});
export const defaultLayouts = (): Record<WsId, Layout> => ({
  home: mk(false, false, false, 100, 'console'), model: mk(true, true, true, 130, 'console'), mesh: mk(true, true, false, 120, 'assets'), assembly: mk(true, true, true, 160, 'timeline'),
  materials: mk(true, true, false, 120, 'assets', 'material'), simulate: mk(true, true, true, 160, 'timeline'), script: mk(true, true, true, 160, 'console'), files: mk(true, true, true, 160, 'jobs'),
});
const clamp = (v: number, lo: number, hi: number) => Math.min(hi, Math.max(lo, v));

type Cmd = {id: string; label: string; tip: string; icon?: string; shape?: string; hint?: string; run: (e?: any) => void; off?: string; active?: boolean; text?: string};

function makeCommands(c: Ctx, openMenu: (id: string, e: any) => void): Record<string, Cmd> {
  const a = c.a, sel = c.sel;
  const noSel = sel ? undefined : REASON.select;
  const list: Cmd[] = [
    {id: 'file.new', label: 'New', tip: 'New project', hint: 'Ctrl+N', icon: G.page, run: a.newProject},
    {id: 'file.open', label: 'Open…', tip: 'Open a project', hint: 'Ctrl+O', icon: G.open, run: a.openProject},
    {id: 'file.save', label: 'Save', tip: 'Save the project', hint: 'Ctrl+S', icon: G.save, run: () => a.save(false), active: !!c.doc?.dirty},
    {id: 'file.saveAs', label: 'Save as…', tip: 'Save the project under a new name', hint: 'Ctrl+Shift+S', icon: G.save, run: () => a.save(true)},
    {id: 'file.import', label: 'Import…', tip: 'Import a mesh (STL, OBJ, glTF, DAE) or STEP file', hint: 'Ctrl+I', icon: G.import, run: a.importDialog},
    {id: 'file.exportStep', label: 'Export STEP…', tip: 'Export the selected part as STEP', icon: G.export, run: () => a.exportAs(2), off: c.sel?.kind === 'part' ? undefined : 'Select a parametric part first.'},
    {id: 'file.exportStl', label: 'Export STL…', tip: 'Export the selected part as STL', icon: G.export, run: () => a.exportAs(3), off: c.sel?.kind === 'part' ? undefined : 'Select a parametric part first.'},
    {id: 'edit.undo', label: 'Undo', tip: 'Undo', hint: 'Ctrl+Z', icon: G.undo, run: a.undo, off: c.doc && c.doc.undoDepth > 0 ? undefined : 'Nothing to undo.'},
    {id: 'edit.redo', label: 'Redo', tip: 'Redo', hint: 'Ctrl+Y', icon: G.redo, run: a.redo, off: c.doc && c.doc.redoDepth > 0 ? undefined : 'Nothing to redo.'},
    {id: 'edit.duplicate', label: 'Duplicate', tip: 'Duplicate the selection', hint: 'Ctrl+D', icon: G.copy, run: a.duplicate, off: noSel},
    {id: 'edit.delete', label: 'Delete', tip: 'Delete the selection', hint: 'Del', icon: G.del, run: a.remove, off: noSel},
    {id: 'edit.deselect', label: 'Deselect all', tip: 'Clear the selection', icon: G.close, run: a.deselect, off: noSel},
    {id: 'tool.select', label: 'Q Select', tip: 'Select (no gizmo)', hint: 'Q', icon: G.pointer, text: 'Select', run: () => a.setTool('none'), active: c.gizmo === 'none'},
    {id: 'tool.move', label: 'W Move', tip: 'Move gizmo', hint: 'W', icon: G.move, text: 'Move', run: () => a.setTool('translate'), active: c.gizmo === 'translate'},
    {id: 'tool.rotate', label: 'E Rotate', tip: 'Rotate gizmo', hint: 'E', icon: G.rotate, text: 'Rotate', run: () => a.setTool('rotate'), active: c.gizmo === 'rotate'},
    {id: 'tool.scale', label: 'R Scale', tip: 'Scale gizmo', hint: 'R', icon: G.scale, text: 'Scale', run: () => a.setTool('scale'), active: c.gizmo === 'scale'},
    {id: 'create.box', label: 'Box', tip: 'Add a box', shape: 'box', run: () => a.addPrim('box')},
    {id: 'create.cylinder', label: 'Cylinder', tip: 'Add a cylinder', shape: 'cylinder', run: () => a.addPrim('cylinder')},
    {id: 'create.sphere', label: 'Sphere', tip: 'Add a sphere', shape: 'sphere', run: () => a.addPrim('sphere')},
    {id: 'create.frame', label: 'Frame', tip: 'Add an axes frame', shape: 'frame', run: () => a.addPrim('frame')},
    {id: 'create.part', label: 'Part', tip: 'Add a parametric plate (sketch + extrude)', shape: 'part', run: a.addPart, off: c.cad ? undefined : REASON.cad},
    {id: 'view.frameSel', label: 'Frame selected', tip: 'Fit the selection in view', hint: 'F', icon: G.fit, run: () => a.frame(true)},
    {id: 'view.frameAll', label: 'Frame all', tip: 'Fit everything in view', hint: 'Shift+F', icon: G.fit, run: () => a.frame(false)},
    {id: 'view.persp', label: 'Perspective', tip: 'Perspective camera', run: () => a.ortho(false), active: !c.t?.ortho},
    {id: 'view.ortho', label: 'Orthographic', tip: 'Orthographic camera', run: () => a.ortho(true), active: !!c.t?.ortho},
    {id: 'view.grid', label: 'Toggle grid', tip: 'Show or hide the ground grid', icon: G.grid, run: () => a.grid(c.t?.grid === false), active: c.t?.grid !== false},
    {id: 'view.local', label: 'Gizmo space', tip: 'Switch the gizmo between world and local axes', hint: 'X', run: () => a.setLocal(!c.local), active: c.local},
    {id: 'app.legacy', label: 'Open legacy studio', tip: 'Start the alpha-1 URDF studio (separate engine)', icon: G.link, run: a.legacy},
    {id: 'menu.features', label: 'Features', tip: 'Feature commands', icon: G.repair, text: 'Features', run: e => openMenu('features', e)},
    {id: 'menu.snap', label: 'Snap', tip: 'Snapping step', icon: G.ruler, text: SNAPS[c.snap].label === 'Off' ? 'Snap' : SNAPS[c.snap].label, run: e => openMenu('snap', e), active: c.snap > 0},
    {id: 'assembly.addLink', label: 'Add Link', tip: 'Add a robot link', icon: G.cube, run: () => {}, off: REASON.robot},
    {id: 'assembly.addJoint', label: 'Add Joint', tip: 'Add a joint between two links', icon: G.link, run: () => {}, off: REASON.robot},
    {id: 'assembly.validate', label: 'Validate', tip: 'Validate the robot', icon: G.check, run: () => {}, off: REASON.robot},
    {id: 'sim.play', label: 'Run', tip: 'Run the simulation', icon: G.play, run: () => {}, off: REASON.sim},
    {id: 'sim.pause', label: 'Pause', tip: 'Pause', icon: G.pause, run: () => {}, off: REASON.sim},
    {id: 'sim.step', label: 'Step', tip: 'Advance one step', icon: G.step, run: () => {}, off: REASON.sim},
    {id: 'sim.reset', label: 'Reset', tip: 'Restore the authored pose', icon: G.refresh, run: () => {}, off: REASON.sim},
    {id: 'script.run', label: 'Run script', tip: 'Run a script', icon: G.play, run: () => {}, off: REASON.script},
    {id: 'mat.texture', label: 'Import texture', tip: 'Assign an image texture', icon: G.import, run: () => {}, off: REASON.texture},
    {id: 'model.sketch', label: 'Sketch', tip: 'Sketch', run: () => {}, off: REASON.feature}, {id: 'model.revolve', label: 'Revolve', tip: 'Revolve', run: () => {}, off: REASON.feature},
    {id: 'model.sweep', label: 'Sweep', tip: 'Sweep', run: () => {}, off: REASON.feature}, {id: 'model.loft', label: 'Loft', tip: 'Loft', run: () => {}, off: REASON.feature},
    {id: 'model.fillet', label: 'Fillet', tip: 'Fillet', run: () => {}, off: REASON.feature}, {id: 'model.chamfer', label: 'Chamfer', tip: 'Chamfer', run: () => {}, off: REASON.feature},
    {id: 'model.boolean', label: 'Boolean', tip: 'Boolean union / cut / intersect', run: () => {}, off: REASON.feature},
  ];
  return Object.fromEntries(list.map(x => [x.id, x]));
}

const DOC = ['file.new', 'file.open', 'file.save', 'file.import', '|', 'edit.undo', 'edit.redo'];
const TOOLS = ['tool.select', 'tool.move', 'tool.rotate', 'tool.scale'];
const TOOLBARS: Record<WsId, string[]> = {
  home: ['file.new', 'file.open', 'file.import'],
  model: [...DOC, '|', ...TOOLS, '|', 'create.box', 'create.cylinder', 'create.sphere', 'create.frame', 'create.part', '|', 'edit.duplicate', 'edit.delete', '|', 'menu.features', 'menu.snap'],
  mesh: [...DOC, '|', ...TOOLS, '|', 'edit.duplicate', 'edit.delete', '|', 'view.grid', 'view.frameSel', '|', 'menu.snap'],
  assembly: [...DOC, '|', ...TOOLS, '|', 'assembly.addLink', 'assembly.addJoint', 'assembly.validate', '|', 'view.local', 'menu.snap'],
  materials: [...DOC, '|', 'tool.select', '|', 'mat.texture'],
  simulate: [...DOC, '|', 'sim.play', 'sim.pause', 'sim.step', 'sim.reset'],
  script: [...DOC, '|', 'script.run'],
  files: ['file.new', 'file.open', 'file.save', 'file.saveAs', '|', 'file.import', 'file.exportStep', 'file.exportStl', '|', 'edit.undo', 'edit.redo'],
};

const Tab = ({label, on, onPress, disabled, reason}: {label: string; on: boolean; onPress: () => void; disabled?: boolean; reason?: string}) => (
  <Pill label={label} active={on} onPress={onPress} disabled={disabled} reason={reason} a11y={`${label} tab`} tone={T.cyan} />
);

export default function Workbench({c}: {c: Ctx}) {
  const [menu, setMenu] = useState<{id: string; x: number; y: number; right?: boolean} | null>(null);
  const [q, setQ] = useState('');
  const [rootW, setRootW] = useState(1200);
  const start = useRef(0);
  const L = c.layouts[c.ws];
  const setL = (p: Partial<Layout>) => c.setLayouts(ls => ({...ls, [c.ws]: {...ls[c.ws], ...p}}));
  const openMenu = (id: string, e: any) => { const ne = e?.nativeEvent ?? {}; setMenu({id, x: Math.max(8, (ne.pageX ?? ne.clientX ?? 300) - 24), y: (ne.pageY ?? ne.clientY ?? 130) + 18}); };
  const cmds = makeCommands(c, openMenu);
  const wide = rootW >= 1320, narrow = rootW < 1100, tiny = rootW < 900;
  const isHome = c.ws === 'home';
  const leftOpen = L.left.open && !isHome && !tiny;
  const rightOpen = L.right.open && !isHome;
  const bottomOpen = L.bottom.open && !isHome;
  const sel = c.sel;
  const adapterShort = c.t ? c.t.adapter.replace(/NVIDIA GeForce |AMD Radeon |Intel\(R\) /g, '') : 'starting';

  const toolbarBtn = (id: string, i: number) => {
    if (id === '|') { return <VSep key={`s${i}`} />; }
    const m = cmds[id];
    if (!m) { return null; }
    const showText = !!m.text && (wide || id.startsWith('menu.'));
    return <TBtn key={id} icon={m.icon} shape={m.shape} text={showText ? m.text : undefined} label={m.label} tip={`${m.tip}${m.hint ? `  (${m.hint})` : ''}`} onPress={m.run} active={m.active} disabled={!!m.off} reason={m.off} />;
  };
  const runnable = Object.values(cmds).filter(m => q.trim() && (m.label + ' ' + m.tip).toLowerCase().includes(q.trim().toLowerCase())).slice(0, 8);
  const menuItems = (id: string): MenuItem[] => {
    if (id === 'features') {
      const f = (k: string, label: string): MenuItem => ({label, disabled: !!cmds[k].off, reason: cmds[k].off, onPress: cmds[k].run});
      return [{label: 'Extrude a plate (sketch + extrude)', disabled: !!cmds['create.part'].off, reason: cmds['create.part'].off, onPress: c.a.addPart, icon: G.repair}, {label: '', divider: true},
        f('model.sketch', 'Sketch'), f('model.revolve', 'Revolve'), f('model.sweep', 'Sweep'), f('model.loft', 'Loft'), f('model.fillet', 'Fillet'), f('model.chamfer', 'Chamfer'), f('model.boolean', 'Boolean')];
    }
    if (id === 'snap') { return SNAPS.map((s, i) => ({label: i === 0 ? 'Snapping off' : `Snap ${s.label} / ${s.a}°`, check: c.snap === i, onPress: () => c.a.setSnap(i)})); }
    if (id === 'settings') {
      return [{label: 'Reset layout', icon: G.refresh, onPress: () => c.setLayouts(defaultLayouts())}, {label: 'Open legacy studio (URDF authoring)', icon: G.link, onPress: c.a.legacy}, {label: '', divider: true},
        {label: `Anishape ${VERSION}`, disabled: true}];
    }
    return [];
  };

  // ------------------------------------------------------------ dock content
  const leftBody = L.left.tab === 'scene' ? <SceneOutliner c={c} /> : <FeaturesPanel c={c} />;
  const rightBody = L.right.tab === 'inspector' ? <Inspector c={c} /> : <MaterialPanel c={c} />;
  const bottomTabs: [Layout['bottom']['tab'], string][] = [['timeline', 'Timeline'], ['console', 'Console'], ['diagnostics', 'Diagnostics'], ['jobs', 'Jobs'], ['assets', 'Assets']];
  const bottomBody = L.bottom.tab === 'timeline' ? <TimelinePanel /> : L.bottom.tab === 'console' ? <ConsolePanel c={c} /> : L.bottom.tab === 'diagnostics' ? <DiagnosticsPanel c={c} /> : L.bottom.tab === 'jobs' ? <JobsPanel c={c} /> : <AssetsPanel c={c} />;
  const railBtn = (icon: string, label: string, onPress: () => void, active?: boolean) => <TBtn key={label} icon={icon} label={label} tip={label} onPress={onPress} active={active} below={false} style={{width: 36, height: 36}} />;

  const openTab = (tab: Layout['bottom']['tab']) => setL({bottom: {...L.bottom, open: !(L.bottom.open && L.bottom.tab === tab), tab}});
  const status = c.busy || (c.logs[0] && Date.now() - c.logs[0].t < 9000 ? c.logs[0].text : '');
  const statusBad = /fail|rejected|error/i.test(status);

  return (
    <View onLayout={e => setRootW(e.nativeEvent.layout.width)} style={{flex: 1, backgroundColor: T.canvas}}>
      {/* ---------------- title bar (40) */}
      <View style={{height: 40, paddingLeft: 14, paddingRight: 150, flexDirection: 'row', alignItems: 'center', gap: 10, zIndex: 60}}>
        <View style={{width: 24, height: 24, alignItems: 'center', justifyContent: 'center'}}>
          <View style={{position: 'absolute', width: 17, height: 17, borderRadius: 5, borderWidth: 2, borderColor: T.violet, transform: [{rotate: '45deg'}]}} />
          <View style={{width: 0, height: 0, borderLeftWidth: 5, borderRightWidth: 5, borderBottomWidth: 9, borderLeftColor: 'transparent', borderRightColor: 'transparent', borderBottomColor: T.cyan}} />
        </View>
        <Text style={{color: T.text, fontSize: 13, fontWeight: '800', letterSpacing: 3}}>ANISHAPE</Text>
        <StatusPill text={`ALPHA ${VERSION}`} tone={T.violet} />
        <View style={{flex: 1}} />
        <Text numberOfLines={1} accessibilityLabel="Project title" style={{color: T.text, fontSize: 12.5, fontWeight: '600'}}>{c.doc?.meta.name ?? 'Untitled'}{c.doc?.dirty ? ' *' : ''}</Text>
        <View style={{flex: 1}} />
        {!narrow ? <StatusPill text={`GPU: ${adapterShort}`} tone={T.success} dot={c.t ? T.success : T.orange} /> : null}
        {!narrow ? <StatusPill text={c.t && c.t.fps >= 0.5 ? `FPS ${c.t.fps.toFixed(0)}` : 'FPS idle'} tone={T.text2} /> : null}
        {!narrow && c.t?.ramMB ? <StatusPill text={`RAM ${c.t.ramMB} MB`} tone={T.text2} /> : null}
      </View>

      {/* ---------------- workspace bar (46) */}
      <View style={{height: 46, flexDirection: 'row', alignItems: 'flex-end', borderBottomWidth: 1, borderBottomColor: T.border, zIndex: 50}}>
        <ScrollView horizontal showsHorizontalScrollIndicator={false} contentContainerStyle={{paddingHorizontal: 10, alignItems: 'flex-end'}}>
          {WORKSPACES.map(w => {
            const on = c.ws === w.id;
            return (
              <Pressable key={w.id} accessibilityRole="tab" accessibilityLabel={`${w.title} workspace`} accessibilityState={{selected: on}} onPress={() => c.setWs(w.id)}
                style={{height: 40, paddingHorizontal: narrow ? 10 : 16, flexDirection: 'row', alignItems: 'center', gap: 8, borderBottomWidth: 2, borderBottomColor: on ? T.violet : 'transparent', backgroundColor: on ? T.violet + '1c' : 'transparent', borderTopLeftRadius: 8, borderTopRightRadius: 8}}>
                <Ico g={w.icon} size={15} color={on ? T.violet : T.text2} />
                <Text style={{color: on ? T.text : T.text2, fontSize: 13, fontWeight: on ? '700' : '500'}}>{w.title}</Text>
              </Pressable>
            );
          })}
        </ScrollView>
        {/* not in the title bar: that band is the window's drag region and would swallow the click */}
        <View style={{height: 40, justifyContent: 'center', paddingRight: 10}}>
          <TBtn icon={G.settings} label="Settings" tip="Layout, legacy studio, version" onPress={() => setMenu({id: 'settings', x: 10, y: 84, right: true})} style={{width: 32}} />
        </View>
      </View>

      {/* ---------------- contextual toolbar (44) */}
      <View style={{height: 44, flexDirection: 'row', alignItems: 'center', paddingHorizontal: 10, gap: 2, backgroundColor: T.panel, borderBottomWidth: 1, borderBottomColor: T.border, zIndex: 40}}>
        <ScrollView horizontal showsHorizontalScrollIndicator={false} contentContainerStyle={{alignItems: 'center', gap: 2, paddingRight: 8}} style={{flex: 1, overflow: 'visible'}}>
          {TOOLBARS[c.ws].map(toolbarBtn)}
        </ScrollView>
        {!narrow ? (
          <View style={{width: 220, zIndex: 80}}>
            <SearchField value={q} onChange={setQ} placeholder="Find a command…" a11y="Command search" onSubmit={() => { const m = runnable.find(x => !x.off); if (m) { setQ(''); m.run(); } }} />
            {runnable.length > 0 ? (
              <View style={{position: 'absolute', top: 34, right: 0, width: 300, padding: 4, borderRadius: 9, backgroundColor: T.raised, borderWidth: 1, borderColor: T.border, zIndex: 95}}>
                {runnable.map(m => (
                  <Pressable key={m.id} accessibilityRole="button" accessibilityLabel={`Command ${m.label}`} disabled={!!m.off} onPress={() => { setQ(''); m.run(); }} style={{minHeight: 28, paddingHorizontal: 8, justifyContent: 'center', opacity: m.off ? 0.55 : 1}}>
                    <Text style={{color: T.text, fontSize: 12.5}}>{m.label}<Text style={{color: T.muted, fontSize: 11}}>  {m.hint ?? ''}</Text></Text>
                    {m.off ? <Text style={{color: T.orange, fontSize: 10.5}}>{m.off}</Text> : null}
                  </Pressable>
                ))}
              </View>
            ) : null}
          </View>
        ) : null}
      </View>

      {c.recovery.length > 0 && (
        <View style={{marginHorizontal: 10, marginTop: 6, padding: 9, borderRadius: 8, borderWidth: 1, borderColor: T.orange + '88', backgroundColor: T.orange + '14', flexDirection: 'row', alignItems: 'center', gap: 10, zIndex: 30}}>
          <Text style={{color: T.text, fontSize: 12.5, flex: 1}}>Unsaved work was recovered from "{c.recovery[0].name}". Restore it?</Text>
          <Btn label="Restore" tone={T.success} onPress={c.a.restore} /><Btn label="Discard" tone={T.danger} onPress={c.a.discardRecovery} />
        </View>
      )}
      {c.confirm && (
        <View style={{marginHorizontal: 10, marginTop: 6, padding: 9, borderRadius: 8, borderWidth: 1, borderColor: T.danger + '88', backgroundColor: T.danger + '14', flexDirection: 'row', alignItems: 'center', gap: 10, zIndex: 30}}>
          <Text style={{color: T.text, fontSize: 12.5, flex: 1}}>{c.confirm.kind === 'delete' ? `This node has ${c.confirm.dependents} dependent node(s). Delete them too?` : 'You have unsaved changes. Discard them?'}</Text>
          <Btn label={c.confirm.kind === 'delete' ? 'Delete all' : 'Discard'} tone={T.danger} onPress={c.a.confirmYes} /><Btn label="Cancel" onPress={c.a.confirmNo} />
        </View>
      )}

      {/* ---------------- main area */}
      <View style={{flex: 1, flexDirection: 'row'}}>
        {!narrow ? (
          <View style={{width: 44, backgroundColor: T.panel, borderRightWidth: 1, borderRightColor: T.border, alignItems: 'center', paddingTop: 6, gap: 2, zIndex: 35}}>
            {railBtn(G.library, 'Toggle scene panel', () => setL({left: {...L.left, open: !L.left.open}}), leftOpen)}
            {railBtn(G.info, 'Toggle inspector', () => setL({right: {...L.right, open: !L.right.open}}), rightOpen)}
            <View style={{width: 24, height: 1, backgroundColor: T.border, marginVertical: 4}} />
            {railBtn(G.code, 'Console', () => openTab('console'), bottomOpen && L.bottom.tab === 'console')}
            {railBtn(G.diag, 'Diagnostics', () => openTab('diagnostics'), bottomOpen && L.bottom.tab === 'diagnostics')}
            {railBtn(G.clock, 'Jobs', () => openTab('jobs'), bottomOpen && L.bottom.tab === 'jobs')}
            {railBtn(G.pkg, 'Assets', () => openTab('assets'), bottomOpen && L.bottom.tab === 'assets')}
            <View style={{flex: 1}} />
            {railBtn(G.refresh, 'Reset layout', () => c.setLayouts(defaultLayouts()))}
          </View>
        ) : null}

        <View style={{flex: 1}}>
          <View style={{flex: 1, flexDirection: 'row'}}>
            {/* left dock */}
            {leftOpen ? (<>
              <View style={{width: L.left.w, backgroundColor: T.panel}}>
                <View style={{flexDirection: 'row', gap: 4, padding: 8, borderBottomWidth: 1, borderBottomColor: T.border}}>
                  <Tab label="Scene" on={L.left.tab === 'scene'} onPress={() => setL({left: {...L.left, tab: 'scene'}})} />
                  <Tab label="Features" on={L.left.tab === 'features'} onPress={() => setL({left: {...L.left, tab: 'features'}})} />
                  <Tab label="Layers" on={false} onPress={() => {}} disabled reason={REASON.layers} />
                </View>
                {leftBody}
              </View>
              <Splitter dir="v" onStart={() => { start.current = L.left.w; }} onResize={d => setL({left: {...L.left, w: clamp(start.current + d, 180, 400)}})} />
            </>) : null}

            {/* center: viewport header + native viewport */}
            <View style={{flex: 1, minWidth: 200}}>
              <View style={{height: isHome ? 0 : 36, overflow: 'hidden', flexDirection: 'row', alignItems: 'center', gap: 4, paddingHorizontal: 8, zIndex: 45}}>
                <Pill label="Persp" a11y="Perspective" active={!c.t?.ortho} onPress={cmds['view.persp'].run} />
                <Pill label="Ortho" a11y="Orthographic" active={!!c.t?.ortho} onPress={cmds['view.ortho'].run} />
                <VSep />
                <Pill label="Solid" active tone={T.violet} />
                <Pill label="Wire" a11y="Wireframe" disabled reason={REASON.wire} />
                <View style={{flex: 1}} />
                <Pill label="Iso" a11y="Isometric view" onPress={() => c.a.view('iso')} />
                <Pill label="Front" a11y="Front view" onPress={() => c.a.view('front')} />
                <Pill label="Right" a11y="Right view" onPress={() => c.a.view('right')} />
                <Pill label="Top" a11y="Top view" onPress={() => c.a.view('top')} />
                <VSep />
                <Pill label="Grid" a11y="Toggle grid" active={c.t?.grid !== false} onPress={cmds['view.grid'].run} />
                <Pill label="Fit" a11y="Frame selected" onPress={() => c.a.frame(!!sel)} />
              </View>
              <View ref={c.vpRef} collapsable={false} style={{flex: 1, marginHorizontal: 6, marginBottom: 6, borderRadius: 8, overflow: 'hidden', borderWidth: 1, borderColor: T.border}}>
                <AnishapeViewport testID={c.ID} focusable style={{flex: 1}} />
                {!isHome ? <Floating style={{top: 10, left: 10, flexDirection: 'column'}}>
                  {[['tool.select', 'Viewport select tool'], ['tool.move', 'Viewport move tool'], ['tool.rotate', 'Viewport rotate tool'], ['tool.scale', 'Viewport scale tool']].map(([id, a11y]) => (
                    <TBtn key={id} icon={cmds[id].icon} label={a11y} tip={cmds[id].tip + `  (${cmds[id].hint})`} onPress={cmds[id].run} active={cmds[id].active} below={false} style={{width: 32}} />
                  ))}
                </Floating> : null}
                {!isHome ? <Floating style={{bottom: 10, left: 10}}>
                  <Pill label={c.local ? 'Local' : 'World'} a11y="Gizmo space" active={c.local} onPress={cmds['view.local'].run} />
                  <VSep />
                  <Text style={{color: T.muted, fontSize: 11, marginHorizontal: 4}}>Snap</Text>
                  {SNAPS.map((s, i) => <Pill key={s.label} label={s.label} a11y={`Snap ${s.label}`} active={c.snap === i} onPress={() => c.a.setSnap(i)} />)}
                </Floating> : null}
                {c.doc && c.doc.nodes.length === 0 && !isHome ? (
                  <View pointerEvents="none" style={{position: 'absolute', left: 0, right: 0, top: 0, bottom: 0, alignItems: 'center', justifyContent: 'center'}}>
                    <View style={{padding: 18, borderRadius: 12, backgroundColor: '#101521dd', borderWidth: 1, borderColor: T.border, alignItems: 'center', gap: 6}}>
                      <Text style={{color: T.text, fontSize: 15, fontWeight: '700'}}>Empty scene</Text>
                      <Text style={{color: T.text2, fontSize: 12.5}}>Add a shape from the toolbar · Ctrl+I imports a model</Text>
                    </View>
                  </View>
                ) : null}
                {isHome ? <HomePanel c={c} /> : null}
              </View>
            </View>

            {/* right dock */}
            {rightOpen ? (<>
              <Splitter dir="v" onStart={() => { start.current = L.right.w; }} onResize={d => setL({right: {...L.right, w: clamp(start.current - d, 240, 480)}})} />
              <View style={{width: L.right.w, backgroundColor: T.panel}}>
                <View style={{flexDirection: 'row', gap: 4, padding: 8, borderBottomWidth: 1, borderBottomColor: T.border}}>
                  <Tab label="Inspector" on={L.right.tab === 'inspector'} onPress={() => setL({right: {...L.right, tab: 'inspector'}})} />
                  <Tab label="Joint" on={false} onPress={() => {}} disabled reason={REASON.robot} />
                  <Tab label="Physics" on={false} onPress={() => {}} disabled reason={REASON.sim} />
                  <Tab label="Material" on={L.right.tab === 'material'} onPress={() => setL({right: {...L.right, tab: 'material'}})} />
                </View>
                {rightBody}
              </View>
            </>) : null}
          </View>

          {/* bottom dock */}
          {bottomOpen ? (<>
            <Splitter dir="h" onStart={() => { start.current = L.bottom.h; }} onResize={d => setL({bottom: {...L.bottom, h: clamp(start.current - d, 80, 400)}})} />
            <View style={{height: L.bottom.h, backgroundColor: T.panel, borderTopWidth: 1, borderTopColor: T.border}}>
              <View style={{height: 34, flexDirection: 'row', alignItems: 'center', gap: 4, paddingHorizontal: 8}}>
                {bottomTabs.map(([id, label]) => <Tab key={id} label={label} on={L.bottom.tab === id} onPress={() => setL({bottom: {...L.bottom, tab: id}})} />)}
                <View style={{flex: 1}} />
                <TBtn icon={G.down} label="Collapse bottom panel" tip="Collapse the bottom panel" onPress={() => setL({bottom: {...L.bottom, open: false}})} style={{height: 26}} />
              </View>
              <View style={{flex: 1}}>{bottomBody}</View>
            </View>
          </>) : !isHome ? (
            <View style={{height: 28, flexDirection: 'row', alignItems: 'center', gap: 4, paddingHorizontal: 8, backgroundColor: T.panel, borderTopWidth: 1, borderTopColor: T.border}}>
              {bottomTabs.map(([id, label]) => <Tab key={id} label={label} on={false} onPress={() => setL({bottom: {...L.bottom, open: true, tab: id}})} />)}
            </View>
          ) : null}
        </View>
      </View>

      {/* ---------------- status bar (24) */}
      <View style={{height: 24, flexDirection: 'row', alignItems: 'center', paddingHorizontal: 12, gap: 14, backgroundColor: T.panel, borderTopWidth: 1, borderTopColor: T.border}}>
        <View style={{flexDirection: 'row', alignItems: 'center', gap: 6}}>
          <View style={{width: 7, height: 7, borderRadius: 4, backgroundColor: c.t ? T.success : T.orange}} />
          <Text style={{color: T.text2, fontSize: 11.5}}>{c.t ? 'Engine online' : 'Engine starting'}</Text>
        </View>
        <Text numberOfLines={1} style={{flex: 1, color: status ? (statusBad ? T.danger : T.orange) : T.muted, fontSize: 11.5}}>{status || (sel ? `${sel.name} · ${sel.translation.map(v => v.toFixed(2)).join(', ')} m` : 'Click an object to select it · drag to orbit · middle/right drag to pan · wheel to zoom')}</Text>
        {!tiny ? <Text style={{color: T.muted, fontSize: 11.5}}>Renderer D3D12 · {c.t ? c.t.adapter : '-'}</Text> : null}
        {c.t && !narrow ? <Text style={{color: T.muted, fontSize: 11.5}}>VRAM {c.t.vramUsedMB}/{c.t.vramBudgetMB} MB · CPU {c.t.cpuFrameMs.toFixed(1)} ms{c.t.ramMB ? ` · RAM ${c.t.ramMB} MB` : ''}</Text> : null}
        <Text style={{color: T.muted, fontSize: 11.5}}>rev {c.doc?.revision ?? 0} · undo {c.doc?.undoDepth ?? 0}</Text>
        <Text style={{color: T.muted, fontSize: 11.5}}>v{VERSION}</Text>
      </View>

      {menu ? (<>
        <Pressable accessibilityElementsHidden onPress={() => setMenu(null)} style={{position: 'absolute', left: 0, right: 0, top: 0, bottom: 0, zIndex: 90}} />
        <MenuPopover x={menu.x} y={menu.y} right={menu.right} items={menuItems(menu.id)} onClose={() => setMenu(null)} />
      </>) : null}
    </View>
  );
}
