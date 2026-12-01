// Docked panels: scene outliner, features, inspector, material, bottom-dock panels and the Home page. All data is the real document / engine state.
import React, {useMemo, useState} from 'react';
import {FlatList, Pressable, ScrollView, Text, TextInput, View} from 'react-native';
import type {DocNode, ExtrudeFeature, Feature, PartFeature} from '../native/engine';
import {Badge, Btn, focusViewport, EmptyState, Ico, Num, RangeSlider, Row, SearchField, Section, ShapeIcon, StatusPill, TBtn} from './kit';
import {G, T} from './tokens';
import {PartDesigner} from './cad';
import {Ctx, REASON} from './types';

const rad2deg = (r: number) => (r * 180) / Math.PI;
const deg2rad = (d: number) => (d * Math.PI) / 180;
const hex = (c: number[]) => '#' + c.map(v => Math.round(Math.min(1, Math.max(0, v)) * 255).toString(16).padStart(2, '0')).join('');
const swatches: [number, number, number][] = [[0.62, 0.7, 0.86], [0.3, 0.65, 0.95], [0.95, 0.55, 0.3], [0.35, 0.88, 0.62], [0.9, 0.35, 0.45], [0.75, 0.55, 0.95], [0.92, 0.92, 0.94], [0.98, 0.82, 0.3]];
function quatToRpyDeg(q: number[]): [number, number, number] {
  const [x, y, z, w] = q;
  return [rad2deg(Math.atan2(2 * (w * x + y * z), 1 - 2 * (x * x + y * y))), rad2deg(Math.asin(Math.max(-1, Math.min(1, 2 * (w * y - z * x))))), rad2deg(Math.atan2(2 * (w * z + x * y), 1 - 2 * (y * y + z * z)))];
}
const input = {height: 30, borderRadius: 7, borderWidth: 1, borderColor: T.border, backgroundColor: T.raised, color: T.text, paddingHorizontal: 9, paddingVertical: 0, fontSize: 12.5} as const;
const kindLabel = (k: string) => (k === 'part' ? 'Part' : k === 'mesh' ? 'Mesh' : k === 'frame' ? 'Axes' : k[0].toUpperCase() + k.slice(1));

// ---------------------------------------------------------------- scene outliner (virtualised, expandable, stable native ids)
export function SceneOutliner({c}: {c: Ctx}) {
  const [q, setQ] = useState('');
  const [collapsed, setCollapsed] = useState<Record<string, boolean>>({});
  const nodes = c.doc?.nodes ?? [];
  const rows = useMemo(() => {
    const out: {n: DocNode; depth: number; kids: number}[] = [];
    const ql = q.trim().toLowerCase();
    if (ql) { nodes.filter(n => n.name.toLowerCase().includes(ql)).forEach(n => out.push({n, depth: 0, kids: 0})); return out; }
    const walk = (n: DocNode, depth: number) => {
      const kids = nodes.filter(x => x.parent === n.id);
      out.push({n, depth, kids: kids.length});
      if (!collapsed[n.id]) { kids.forEach(k => walk(k, depth + 1)); }
    };
    nodes.filter(n => !n.parent).forEach(n => walk(n, 0));
    return out;
  }, [nodes, q, collapsed]);
  const selId = c.doc?.selection[0];
  return (
    <View style={{flex: 1}}>
      <View style={{padding: 10, gap: 8}}>
        <SearchField value={q} onChange={setQ} placeholder="Search in scene…" a11y="Filter outliner" />
        <Text style={{color: T.muted, fontSize: 11}}>{nodes.length} node(s){c.doc && c.doc.nodes.some(n => n.visible === false) ? ' · some hidden' : ''}</Text>
      </View>
      {nodes.length === 0 ? (
        <EmptyState icon={G.cube} title="The scene is empty" body="Add a shape from the toolbar, import a model (Ctrl+I) or open a project.">
          <Btn label="Add a box" onPress={() => c.a.addPrim('box')} icon={G.add} />
        </EmptyState>
      ) : rows.length === 0 ? <Text style={{color: T.muted, fontSize: 12, padding: 12}}>No node matches “{q}”.</Text> : (
        <FlatList data={rows} keyExtractor={r => r.n.id} initialNumToRender={40} getItemLayout={(_d, i) => ({length: 28, offset: 28 * i, index: i})}
          renderItem={({item: {n, depth, kids}}) => {
            const on = selId === n.id, hid = n.visible === false;
            return (
              <View style={{flexDirection: 'row', alignItems: 'center', height: 28, marginHorizontal: 6, borderRadius: 6, backgroundColor: on ? T.cyan + '1c' : 'transparent', borderWidth: 1, borderColor: on ? T.cyan + '66' : 'transparent'}}>
                <View style={{flexDirection: 'row', width: 8 + depth * 14 + 18}}>
                  {Array.from({length: depth}).map((_u, i) => <View key={i} style={{position: 'absolute', left: 14 + i * 14, top: -1, bottom: -1, width: 1, backgroundColor: T.border}} />)}
                  <View style={{width: 8 + depth * 14}} />
                  {kids > 0 && !q ? (
                    <Pressable accessibilityRole="button" accessibilityLabel={`${collapsed[n.id] ? 'Expand' : 'Collapse'} ${n.name}`} onPress={() => setCollapsed(s => ({...s, [n.id]: !s[n.id]}))} style={{width: 18, height: 26, alignItems: 'center', justifyContent: 'center'}}>
                      <Ico g={collapsed[n.id] ? G.right : G.down} size={9} color={T.muted} />
                    </Pressable>
                  ) : <View style={{width: 18}} />}
                </View>
                <Pressable accessibilityRole="button" accessibilityLabel={`Outliner ${n.name}`} onPress={() => { c.a.select(n.id); focusViewport.fn(); }} style={{flex: 1, height: 26, flexDirection: 'row', alignItems: 'center', gap: 6}}>
                  <ShapeIcon kind={n.kind} size={14} color={on ? T.cyan : T.text2} />
                  <Text numberOfLines={1} style={{flex: 1, color: on ? T.text : T.text2, fontSize: 12.5, opacity: hid ? 0.45 : 1}}>{n.name}</Text>
                </Pressable>
                <Pressable accessibilityRole="button" accessibilityLabel={`${hid ? 'Show' : 'Hide'} ${n.name}`} onPress={() => { c.a.toggleVisible(n); focusViewport.fn(); }} style={{width: 26, height: 26, alignItems: 'center', justifyContent: 'center'}}>
                  <Ico g={hid ? G.eyeOff : G.eye} size={13} color={hid ? T.muted : T.text2} />
                </Pressable>
              </View>
            );
          }} />
      )}
    </View>
  );
}

// ---------------------------------------------------------------- features (parametric history of the selected part, see cad.tsx)
export function FeaturesPanel({c}: {c: Ctx}) { return <PartDesigner c={c} />; }

// ---------------------------------------------------------------- inspector
const reset = (label: string, onPress: () => void) => (
  <Pressable accessibilityRole="button" accessibilityLabel={label} onPress={onPress}><Text style={{color: T.muted, fontSize: 11}}>Reset</Text></Pressable>
);

export function Inspector({c}: {c: Ctx}) {
  const sel = c.sel, doc = c.doc;
  if (!sel) {
    const tris = (doc?.assets ?? []).reduce((a, x) => a + x.triangles, 0);
    return (
      <ScrollView contentContainerStyle={{padding: 14, gap: 8}}>
        <Section title="Scene">
          <Text style={{color: T.text, fontSize: 13}}>{doc?.nodes.length ?? 0} node(s){tris ? ` · ${tris.toLocaleString()} triangles` : ''}</Text>
          <Text style={{color: T.text2, fontSize: 12, lineHeight: 18}}>Nothing is selected. Click an object in the viewport or the outliner; the move gizmo appears on it.</Text>
        </Section>
        <Section title="Quick actions">
          <Row><Btn label="Add box" icon={G.add} onPress={() => c.a.addPrim('box')} /><Btn label="Add sphere" icon={G.add} onPress={() => c.a.addPrim('sphere')} /></Row>
          <Row><Btn label="Import model…" icon={G.import} onPress={c.a.importDialog} /></Row>
        </Section>
        <Section title="Shortcuts" collapsible>
          <Text style={{color: T.text2, fontSize: 12, lineHeight: 19}}>Q select · W move · E rotate · R scale · X world/local{'\n'}F frame selection · Shift+F frame all · 1/3/7/0 views{'\n'}Ctrl+D duplicate · Del delete · Ctrl+Z / Ctrl+Y undo, redo{'\n'}Ctrl+N / O / S / I new, open, save, import · Esc cancels a drag</Text>
        </Section>
      </ScrollView>
    );
  }
  const rpy = quatToRpyDeg(sel.rotation);
  const a = c.a;
  const asset = doc?.assets?.find(x => x.id === sel.asset);
  const f = sel.kind === 'part' && (sel.feature as Feature | undefined)?.type === 'extrude' ? (sel.feature as ExtrudeFeature) : undefined;
  const hist = sel.kind === 'part' && (sel.feature as Feature | undefined)?.type === 'part' ? (sel.feature as PartFeature) : undefined;
  const mm = (v: number) => Math.round(v * 1e5) / 100;
  const rect = f?.sketch.profiles.find(p => p.kind === 'rect' && !p.hole) as Extract<ExtrudeFeature['sketch']['profiles'][number], {kind: 'rect'}> | undefined;
  const hole = f?.sketch.profiles.find(p => p.kind === 'circle' && p.hole) as Extract<ExtrudeFeature['sketch']['profiles'][number], {kind: 'circle'}> | undefined;
  return (
    <ScrollView contentContainerStyle={{padding: 14, gap: 4}}>
      <Section title="Object">
        <Row>
          <ShapeIcon kind={sel.kind} size={18} color={T.cyan} />
          <TextInput accessibilityLabel="Node name" key={sel.id + sel.name} defaultValue={sel.name} onEndEditing={e => { const v = e.nativeEvent.text.trim(); if (v && v !== sel.name) { a.rename(sel.id, v); } }} style={[input, {flex: 1}]} />
        </Row>
        <Row><Badge text={kindLabel(sel.kind)} color={T.cyan} />{sel.parent ? <Badge text="child" color={T.violet} /> : null}{sel.visible === false ? <Badge text="hidden" color={T.orange} /> : null}</Row>
        <Row>
          <Btn label="Duplicate" icon={G.copy} onPress={a.duplicate} />
          <Btn label={sel.visible === false ? 'Show' : 'Hide'} icon={sel.visible === false ? G.eye : G.eyeOff} onPress={() => a.toggleVisible(sel)} />
          <Btn label="Delete" icon={G.del} tone={T.danger} onPress={a.remove} />
        </Row>
      </Section>
      {f ? (
        <Section title="Dimensions (mm)">
          {rect ? <Row>
            <Num group="Width" label="W" value={mm(rect.w)} onCommit={v => a.editFeature(g => { (g.sketch.profiles.find(p => p.kind === 'rect' && !p.hole) as any).w = v / 1000; })} />
            <Num group="Height" label="H" value={mm(rect.h)} onCommit={v => a.editFeature(g => { (g.sketch.profiles.find(p => p.kind === 'rect' && !p.hole) as any).h = v / 1000; })} />
          </Row> : null}
          <Row>
            <Num group="Depth" label="D" value={mm(f.depth)} onCommit={v => a.editFeature(g => { g.depth = v / 1000; })} />
            {hole ? <Num group="Hole diameter" label="Ø" value={mm(hole.r * 2)} onCommit={v => a.editFeature(g => { (g.sketch.profiles.find(p => p.kind === 'circle' && p.hole) as any).r = v / 2000; })} /> : null}
          </Row>
          {c.rejected.length > 0 && (
            <View accessible accessibilityLabel="Rejected edit" accessibilityRole="alert" style={{padding: 8, borderRadius: 7, borderWidth: 1, borderColor: T.danger + '88', backgroundColor: T.danger + '14', gap: 2}}>
              <Text style={{color: T.danger, fontSize: 11.5, fontWeight: '700'}}>Edit rejected - the part is unchanged</Text>
              {c.rejected.map((m, i) => <Text key={i} style={{color: T.text, fontSize: 11.5}}>{m}</Text>)}
            </View>
          )}
          <Row><Btn label={'Export STEP…'} icon={G.export} onPress={() => a.exportAs(2)} /><Btn label={'Export STL…'} icon={G.export} onPress={() => a.exportAs(3)} /><Btn label="Drawing…" icon={G.page} onPress={a.exportDrawing} /></Row>
        </Section>
      ) : null}
      {hist ? (
        <Section title="Feature history">
          <Text style={{color: T.text, fontSize: 12}}>{hist.features.length} feature(s){hist.rollback !== undefined ? ` · rolled back to ${hist.rollback}` : ''}{hist.features.some(x => x.suppressed) ? ` · ${hist.features.filter(x => x.suppressed).length} suppressed` : ''}</Text>
          <Row><Btn label="Edit features" icon={G.repair} onPress={() => c.setLayouts(ls => ({...ls, [c.ws]: {...ls[c.ws], left: {...ls[c.ws].left, open: true, tab: 'features'}}}))} /></Row>
          <Row><Btn label="STEP…" icon={G.export} onPress={() => a.exportAs(2)} /><Btn label="STL…" icon={G.export} onPress={() => a.exportAs(3)} /><Btn label="Drawing…" icon={G.page} onPress={a.exportDrawing} /></Row>
        </Section>
      ) : null}
      {asset ? (
        <Section title="Mesh" collapsible>
          <Text style={{color: T.text, fontSize: 12}}>{asset.file || asset.name} · {asset.format.toUpperCase()}</Text>
          <Text style={{color: T.text2, fontSize: 11.5}}>{asset.triangles.toLocaleString()} triangles · {asset.vertices.toLocaleString()} vertices · {asset.materials} material(s)</Text>
          <Text style={{color: T.text2, fontSize: 11.5}}>size {(asset.boundsMax[0] - asset.boundsMin[0]).toFixed(3)} × {(asset.boundsMax[1] - asset.boundsMin[1]).toFixed(3)} × {(asset.boundsMax[2] - asset.boundsMin[2]).toFixed(3)} m</Text>
        </Section>
      ) : null}
      <Section title="Position (m)" right={reset('Reset position', () => a.transform({translation: [0, 0, 0]}))}>
        <Row>{['X', 'Y', 'Z'].map((ax, i) => <Num key={ax} group="Position" label={ax} color={[T.x, T.y, T.z][i]} value={sel.translation[i]} onCommit={v => { const tr = [...sel.translation]; tr[i] = v; a.transform({translation: tr}); }} />)}</Row>
      </Section>
      <Section title="Rotation (deg)" right={reset('Reset rotation', () => a.transform({rotation: [0, 0, 0, 1]}))}>
        <Row>{['X', 'Y', 'Z'].map((ax, i) => <Num key={ax} group="Rotation" label={ax} color={[T.x, T.y, T.z][i]} value={rpy[i]} step={5} onCommit={v => { const r = [...rpy]; r[i] = v; a.transform({rpy: r.map(deg2rad)}); }} />)}</Row>
      </Section>
      <Section title="Size / scale" right={reset('Reset scale', () => a.transform({scale: [1, 1, 1]}))}>
        <Row>{['X', 'Y', 'Z'].map((ax, i) => <Num key={ax} group="Scale" label={ax} color={[T.x, T.y, T.z][i]} value={sel.scale[i]} onCommit={v => { const s = [...sel.scale]; s[i] = Math.max(0.001, v); a.transform({scale: s}); }} />)}</Row>
      </Section>
    </ScrollView>
  );
}

// ---------------------------------------------------------------- joint (robot link selected)
export function JointPanel({c}: {c: Ctx}) {
  const sel = c.sel;
  const j = sel?.joint;
  if (!sel || !j) { return <EmptyState icon={G.link} title="No robot link selected" body="Import a URDF, then select one of its links in the Scene to move its joint." />; }
  const rot = j.type === 'revolute' || j.type === 'continuous';
  const moves = rot || j.type === 'prismatic';
  const toUi = (v: number) => (rot ? rad2deg(v) : v);
  const fromUi = (v: number) => (rot ? deg2rad(v) : v);
  const lo = j.limited ? j.lower : rot ? -Math.PI : -1, hi = j.limited ? j.upper : rot ? Math.PI : 1;
  return (
    <ScrollView contentContainerStyle={{padding: 14, gap: 4}}>
      <Section title={j.name || sel.name}>
        <Row><Badge text={j.type} color={T.orange} /><Text style={{color: T.text2, fontSize: 12}}>axis {j.axis.map(v => v.toFixed(2)).join(', ')}</Text></Row>
        {moves ? (<>
          <Num group="Joint position" label={rot ? '°' : 'm'} value={toUi(j.q)} step={rot ? 5 : 0.05}
            onCommit={v => c.a.setJoint(sel.id, j.limited ? Math.min(hi, Math.max(lo, fromUi(v))) : fromUi(v))} />
          <RangeSlider label="Joint position slider" value={j.q} min={lo} max={hi} onStart={c.a.jointBegin} onChange={v => c.a.setJoint(sel.id, v)} onEnd={c.a.jointEnd} />
          <Row><Btn label="Zero" onPress={() => c.a.setJoint(sel.id, 0)} /></Row>
          <Text style={{color: T.muted, fontSize: 11.5}}>{j.limited ? `limits ${toUi(j.lower).toFixed(1)} to ${toUi(j.upper).toFixed(1)} ${rot ? '°' : 'm'}` : 'no limits'} · effort {j.effort} · velocity {j.velocity}</Text>
        </>) : <Text style={{color: T.text2, fontSize: 12}}>This joint is fixed.</Text>}
        <Text style={{color: T.orange, fontSize: 11.5}}>This is a kinematic preview of the pose, not a physics simulation.</Text>
      </Section>
    </ScrollView>
  );
}

export function MaterialPanel({c}: {c: Ctx}) {
  const sel = c.sel;
  if (!sel) { return <EmptyState icon={G.color} title="No object selected" body="Select an object to change its colour, roughness and metallic factor." />; }
  const setColor = (col: [number, number, number]) => c.a.material({color: col});
  return (
    <ScrollView contentContainerStyle={{padding: 14, gap: 8}}>
      <Section title="Colour">
        <Row gap={6}>{swatches.map((s, i) => (
          <Pressable key={i} accessibilityRole="button" accessibilityLabel={`Colour ${hex(s)}`} onPress={() => setColor(s)} style={{width: 24, height: 24, borderRadius: 6, backgroundColor: hex(s), borderWidth: 2, borderColor: hex(sel.color) === hex(s) ? '#fff' : 'transparent'}} />))}</Row>
        <Row>
          <Text style={{color: T.text2, fontSize: 11.5, width: 38}}>Hex</Text>
          <TextInput accessibilityLabel="Colour hex" key={sel.id + hex(sel.color)} defaultValue={hex(sel.color)} maxLength={7} autoCapitalize="none"
            onEndEditing={e => { const m = /^#?([0-9a-f]{6})$/i.exec(e.nativeEvent.text.trim()); if (m) { const v = parseInt(m[1], 16); setColor([(v >> 16 & 255) / 255, (v >> 8 & 255) / 255, (v & 255) / 255]); } }} style={[input, {flex: 1}]} />
        </Row>
      </Section>
      <Section title="Surface">
        <Row>
          <Num group="Roughness" label="Ro" value={sel.roughness} onCommit={v => c.a.material({roughness: Math.min(1, Math.max(0, v))})} />
          <Num group="Metallic" label="Me" value={sel.metallic} onCommit={v => c.a.material({metallic: Math.min(1, Math.max(0, v))})} />
        </Row>
      </Section>
      <Section title="Textures">
        <Text style={{color: T.orange, fontSize: 11.5}}>{REASON.texture}</Text>
      </Section>
    </ScrollView>
  );
}

// ---------------------------------------------------------------- bottom dock panels
const fmtTime = (t: number) => new Date(t).toTimeString().slice(0, 8);

export function ConsolePanel({c}: {c: Ctx}) {
  const [q, setQ] = useState('');
  const [lvl, setLvl] = useState<'all' | 'warn' | 'error'>('all');
  const rows = c.logs.filter(l => (lvl === 'all' || (lvl === 'warn' ? l.level !== 'info' : l.level === 'error')) && l.text.toLowerCase().includes(q.toLowerCase()));
  return (
    <View style={{flex: 1}}>
      <View style={{flexDirection: 'row', gap: 8, padding: 8, alignItems: 'center'}}>
        <SearchField value={q} onChange={setQ} placeholder="Filter messages…" a11y="Filter console" width={220} />
        {(['all', 'warn', 'error'] as const).map(l => <Btn key={l} label={l === 'all' ? 'All' : l === 'warn' ? 'Warnings+' : 'Errors'} active={lvl === l} onPress={() => setLvl(l)} />)}
        <Text style={{color: T.muted, fontSize: 11}}>{rows.length} of {c.logs.length} message(s) this session</Text>
      </View>
      <ScrollView contentContainerStyle={{paddingHorizontal: 12, paddingBottom: 8}}>
        {rows.length === 0 ? <Text style={{color: T.muted, fontSize: 12}}>No messages.</Text> : rows.map((l, i) => (
          <Text key={i} style={{color: l.level === 'error' ? T.danger : l.level === 'warn' ? T.orange : T.text2, fontSize: 11.5, lineHeight: 17}}>{fmtTime(l.t)}  {l.text}</Text>
        ))}
      </ScrollView>
    </View>
  );
}

export function ImportReportView({r}: {r: NonNullable<Ctx['report']>}) {
  const tone = r.status === 'ready' ? T.success : r.status === 'partial' ? T.orange : T.danger;
  const c = r.counts;
  return (
    <View style={{gap: 3}}>
      <Row><StatusPill text={`${r.robot || r.source}: ${r.status}`} tone={tone} dot={tone} />
        <Text style={{color: T.text2, fontSize: 11.5}}>{c.links} links · {c.joints} joints · {c.visuals} visuals · {c.collisions} collisions · meshes {c.decodedMeshes} decoded / {c.missingMeshes} missing · {r.triangles.toLocaleString()} triangles</Text></Row>
      <Text style={{color: r.graphValid && r.renderReady ? T.success : T.muted, fontSize: 11.5}}>{r.graphValid && r.renderReady ? 'Ready for kinematic preview (joint positions can be set).' : 'Not ready for kinematic preview.'}  Dynamics: not available in this build.</Text>
      {r.diagnostics.length === 0 ? <Text style={{color: T.muted, fontSize: 11.5}}>No diagnostics.</Text> : r.diagnostics.map((d, i) => (
        <Text key={i} style={{color: d.severity === 'error' ? T.danger : d.severity === 'warning' ? T.orange : T.text2, fontSize: 11.5, lineHeight: 17}}>
          {d.severity.toUpperCase()} {d.code} [{d.stage}]{d.entity ? ` ${d.entity}:` : ''} {d.message}{d.uri ? `  (${d.uri})` : ''}{d.remedy ? `  Fix: ${d.remedy}` : ''}
        </Text>
      ))}
    </View>
  );
}

export function DiagnosticsPanel({c}: {c: Ctx}) {
  const t = c.t;
  return (
    <ScrollView contentContainerStyle={{padding: 12, gap: 4}}>
      {c.report ? (<><Text style={{color: T.text, fontSize: 12.5, fontWeight: '700'}}>Last robot import</Text><ImportReportView r={c.report} /></>) : null}
      <Text style={{color: T.text, fontSize: 12.5, fontWeight: '700'}}>Renderer</Text>
      {t ? (<>
        <Text style={{color: T.text2, fontSize: 11.5}}>{t.adapter} · {t.width}×{t.height} · VRAM {t.vramUsedMB}/{t.vramBudgetMB} MB</Text>
        <Text style={{color: T.text2, fontSize: 11.5}}>CPU {t.cpuFrameMs.toFixed(2)} ms · GPU {t.gpuFrameMs.toFixed(3)} ms · frames {t.frames} · device recreations {t.deviceRecreations} · objects {t.objects}</Text>
      </>) : <Text style={{color: T.orange, fontSize: 11.5}}>The viewport has not reported yet.</Text>}
      {c.adapters.map(x => <Text key={x.luid} style={{color: x.selected ? T.success : T.muted, fontSize: 11}}>{x.selected ? '● ' : '○ '}{x.name}{x.software ? ' (software, unused)' : ''} · D3D12 {x.d3d12 ? 'yes' : 'no'}</Text>)}
      <Text style={{color: T.text, fontSize: 12.5, fontWeight: '700', marginTop: 8}}>Capabilities</Text>
      <Text style={{color: T.text2, fontSize: 11.5}}>CAD kernel (OpenCascade): {c.cad ? 'available' : 'not in this build'}</Text>
      <Text style={{color: T.text, fontSize: 12.5, fontWeight: '700', marginTop: 8}}>Edit diagnostics</Text>
      {c.rejected.length === 0 ? <Text style={{color: T.muted, fontSize: 11.5}}>No rejected edits.</Text> : (<>
        {c.rejected.map((m, i) => <Text key={i} style={{color: T.danger, fontSize: 11.5}}>{m}</Text>)}
        <Text style={{color: T.text2, fontSize: 11.5}}>Remediation: the part was left unchanged. Correct the value in the Inspector, or press Undo.</Text>
      </>)}
    </ScrollView>
  );
}

export function JobsPanel({c}: {c: Ctx}) {
  if (c.jobs.length === 0) { return <EmptyState icon={G.clock} title="No jobs yet" body="Imports and exports run as jobs and are listed here with their real duration. Cancelling is not supported yet." />; }
  return (
    <ScrollView contentContainerStyle={{padding: 12, gap: 6}}>
      {[...c.jobs].reverse().map(j => (
        <View key={j.id} style={{flexDirection: 'row', alignItems: 'center', gap: 10}}>
          <StatusPill text={j.state === 'running' ? 'running' : j.state} tone={j.state === 'failed' ? T.danger : j.state === 'running' ? T.orange : T.success} dot={j.state === 'failed' ? T.danger : j.state === 'running' ? T.orange : T.success} />
          <Text style={{color: T.text, fontSize: 12, flex: 1}} numberOfLines={1}>{j.name}</Text>
          <Text style={{color: T.muted, fontSize: 11.5}}>{j.state === 'running' ? 'in progress (indeterminate)' : `${(j.ms / 1000).toFixed(2)} s`}{j.detail ? ` · ${j.detail}` : ''}</Text>
        </View>
      ))}
    </ScrollView>
  );
}

export function AssetsPanel({c}: {c: Ctx}) {
  const assets = c.doc?.assets ?? [];
  if (assets.length === 0) { return <EmptyState icon={G.pkg} title="No mesh assets in this project" body="Imported meshes and parametric parts are stored here as content-addressed assets." />; }
  return (
    <ScrollView contentContainerStyle={{padding: 12, gap: 2}}>
      <View style={{flexDirection: 'row', gap: 8}}>
        {['Name', 'Format', 'Triangles', 'Vertices', 'Materials'].map((h, i) => <Text key={h} style={{color: T.muted, fontSize: 11, fontWeight: '700', flex: i === 0 ? 3 : 1}}>{h}</Text>)}
      </View>
      {assets.map(x => {
        const user = c.doc?.nodes.find(n => n.asset === x.id);
        return (
          <Pressable key={x.id} accessibilityRole="button" accessibilityLabel={`Asset ${x.file || x.name}`} onPress={() => user && c.a.select(user.id)} style={{flexDirection: 'row', gap: 8, height: 24, alignItems: 'center'}}>
            <Text numberOfLines={1} style={{color: T.text, fontSize: 12, flex: 3}}>{x.file || x.name}</Text>
            <Text style={{color: T.text2, fontSize: 12, flex: 1}}>{x.format.toUpperCase()}</Text>
            <Text style={{color: T.text2, fontSize: 12, flex: 1}}>{x.triangles.toLocaleString()}</Text>
            <Text style={{color: T.text2, fontSize: 12, flex: 1}}>{x.vertices.toLocaleString()}</Text>
            <Text style={{color: T.text2, fontSize: 12, flex: 1}}>{x.materials}</Text>
          </Pressable>
        );
      })}
    </ScrollView>
  );
}

export const TimelinePanel = () => (
  <EmptyState icon={G.clock} title="No authored motion or runtime samples" body="The timeline shows joint animation and simulation samples. Neither exists in this build (robot model: M4, simulation: M6), so nothing is drawn." />
);

// ---------------------------------------------------------------- Home page
export function HomePanel({c}: {c: Ctx}) {
  const t = c.t;
  const rows: [string, string, string][] = [
    ['Native DirectX 12 viewport', t ? `ready on ${t.adapter}` : 'starting', t ? T.success : T.orange],
    ['Mesh import (STL, OBJ, glTF/GLB, COLLADA)', 'available', T.success],
    ['CAD kernel: sketch + extrude, STEP/STL export, STEP import', c.cad ? 'available' : 'not in this build', c.cad ? T.success : T.orange],
    ['URDF robot import (primitives, STL, OBJ, glTF, COLLADA visuals) and joint preview', 'available', T.success],
    ['Creating new links and joints, collision and inertia editing', 'not available - milestone M4', T.muted],
    ['Physics simulation', 'not available - milestone M6', T.muted],
    ['Scripting', 'not available', T.muted],
    ['USD / FBX exchange, texture pixels', 'not available - milestone M5', T.muted],
  ];
  return (
    <ScrollView style={{position: 'absolute', left: 0, right: 0, top: 0, bottom: 0, backgroundColor: T.canvas}} contentContainerStyle={{padding: 28, gap: 18}}>
      <View>
        <Text style={{color: T.text, fontSize: 22, fontWeight: '700'}}>Welcome to Anishape</Text>
        <Text style={{color: T.text2, fontSize: 13, marginTop: 4}}>{c.doc?.meta.name ?? 'Untitled'}{c.doc?.dirty ? ' (unsaved changes)' : ''} · {c.doc?.nodes.length ?? 0} node(s)</Text>
      </View>
      <Row gap={10}>
        <Btn label="New" icon={G.page} onPress={c.a.newProject} /><Btn label={'Open…'} icon={G.open} onPress={c.a.openProject} /><Btn label={'Import…'} icon={G.import} onPress={c.a.importDialog} />
        <Btn label="Continue in Model" tone={T.violet} active onPress={() => c.setWs('model')} />
      </Row>
      {c.recovery.length > 0 ? <Text style={{color: T.orange, fontSize: 12.5}}>Recovered unsaved work from “{c.recovery[0].name}” is waiting: use Restore in the banner above.</Text> : null}
      <Section title="Recent projects"><Text style={{color: T.muted, fontSize: 12}}>Recent projects are not tracked yet. Use Open to browse.</Text></Section>
      <Section title="What this build can do">
        {rows.map(([name, state, tone]) => (
          <View key={name} style={{flexDirection: 'row', alignItems: 'center', gap: 10}}>
            <View style={{width: 8, height: 8, borderRadius: 4, backgroundColor: tone}} />
            <Text style={{color: T.text, fontSize: 12.5, flex: 1}}>{name}</Text>
            <Text style={{color: tone === T.muted ? T.muted : tone, fontSize: 12}}>{state}</Text>
          </View>
        ))}
      </Section>
      <Section title="Robot authoring today">
        <Text style={{color: T.text2, fontSize: 12.5, lineHeight: 19}}>URDF links, joints and simulation currently live in the earlier studio (alpha 1). It runs on its own engine and cannot open `.anishape` projects.</Text>
        <Row><Btn label="Open the legacy studio" icon={G.link} tone={T.orange} onPress={c.a.legacy} /></Row>
      </Section>
    </ScrollView>
  );
}
