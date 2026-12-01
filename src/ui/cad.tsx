// Feature-history editor for parametric parts (native/cad/Cad.h, schema 2): sketches, extrude / revolve, fillet / chamfer, booleans,
// rollback and suppression. Every edit sends the whole feature to the native kernel (`geometry.feature.update`), which rebuilds the
// solid as ONE undo step or rejects it with diagnostics that name the feature; nothing here simulates geometry.
import React, {useState} from 'react';
import {Pressable, ScrollView, Text, View} from 'react-native';
import type {DocNode, Feature, PartFeature, Profile, Sketch, Step} from '../native/engine';
import {makeSteps, STEP_LABEL, StepKind, toPart} from './cadSteps';
import {Badge, Btn, EmptyState, Ico, Num, Pill, Row, Section} from './kit';
import {G, T} from './tokens';
import type {Ctx} from './types';

const mm = (v: number) => Math.round(v * 1e5) / 100;
const m = (v: number) => v / 1000;
const clone = <X,>(x: X): X => JSON.parse(JSON.stringify(x));

function summary(s: Step): string {
  switch (s.type) {
    case 'sketch': return `Sketch ${s.id} · ${s.plane}${s.offset ? ` @ ${mm(s.offset)} mm` : ''} · ${s.profiles.length} profile(s)`;
    case 'extrude': return `${s.mode === 'cut' ? 'Cut' : s.mode === 'intersect' ? 'Intersect' : 'Extrude'} · ${s.through ? 'through all' : `${mm(s.depth ?? 0)} mm${s.symmetric ? ' symmetric' : ''}`}`;
    case 'revolve': return `${s.mode === 'cut' ? 'Revolve cut' : s.mode === 'intersect' ? 'Revolve intersect' : 'Revolve'} · ${s.angle ?? 360}°`;
    case 'fillet': return `Fillet · R ${mm(s.radius)} mm · ${Array.isArray(s.edges) ? s.edges.join('+') : s.edges ?? 'all'}`;
    case 'chamfer': return `Chamfer · ${mm(s.distance)} mm · ${Array.isArray(s.edges) ? s.edges.join('+') : s.edges ?? 'all'}`;
    case 'primitive': return `${s.mode === 'cut' ? 'Cut' : s.mode === 'intersect' ? 'Intersect' : 'Add'} ${s.shape}`;
  }
}

// ---------------------------------------------------------------- 2D sketch preview (real profile data, drawn as line segments)
const arc = (cx: number, cy: number, rx: number, ry: number, a0: number, a1: number, n: number, rot = 0): [number, number][] =>
  Array.from({length: n + 1}, (_u, i) => {
    const a = a0 + ((a1 - a0) * i) / n, x = rx * Math.cos(a), y = ry * Math.sin(a);
    return [cx + x * Math.cos(rot) - y * Math.sin(rot), cy + x * Math.sin(rot) + y * Math.cos(rot)] as [number, number];
  });

function outline(p: Profile): [number, number][] {
  switch (p.kind) {
    case 'rect': return [[p.x, p.y], [p.x + p.w, p.y], [p.x + p.w, p.y + p.h], [p.x, p.y + p.h]];
    case 'circle': return arc(p.cx, p.cy, p.r, p.r, 0, 2 * Math.PI, 48).slice(0, -1);
    case 'ellipse': return arc(p.cx, p.cy, p.rx, p.ry, 0, 2 * Math.PI, 48, ((p.rot ?? 0) * Math.PI) / 180).slice(0, -1);
    case 'polygon': return p.points;
    case 'ngon': return arc(p.cx, p.cy, p.r, p.r, ((p.rot ?? 0) * Math.PI) / 180, ((p.rot ?? 0) * Math.PI) / 180 + 2 * Math.PI, p.n).slice(0, -1);
    case 'slot': {
      const th = Math.atan2(p.y2 - p.y1, p.x2 - p.x1), r = p.w / 2;
      return [...arc(p.x2, p.y2, r, r, th - Math.PI / 2, th + Math.PI / 2, 14), ...arc(p.x1, p.y1, r, r, th + Math.PI / 2, th + (3 * Math.PI) / 2, 14)];
    }
  }
}

export function SketchPreview({profiles, w = 250, h = 170}: {profiles: Profile[]; w?: number; h?: number}) {
  const shapes = profiles.map(p => ({hole: !!p.hole, pts: outline(p)}));
  const all = shapes.flatMap(s => s.pts).concat([[0, 0]]);
  const xs = all.map(p => p[0]), ys = all.map(p => p[1]);
  const x0 = Math.min(...xs), x1 = Math.max(...xs), y0 = Math.min(...ys), y1 = Math.max(...ys);
  const pad = 14, k = Math.min((w - 2 * pad) / Math.max(1e-9, x1 - x0), (h - 2 * pad) / Math.max(1e-9, y1 - y0));
  const px = (x: number) => pad + (x - x0) * k + (w - 2 * pad - (x1 - x0) * k) / 2, py = (y: number) => h - pad - (y - y0) * k - (h - 2 * pad - (y1 - y0) * k) / 2;
  const seg = (ax: number, ay: number, bx: number, by: number, color: string, key: string, t = 1.5) => {
    const len = Math.hypot(bx - ax, by - ay);
    if (len < 0.2) { return null; }
    return <View key={key} pointerEvents="none" style={{position: 'absolute', left: (ax + bx) / 2 - len / 2, top: (ay + by) / 2 - t / 2, width: len, height: t, backgroundColor: color, transform: [{rotate: `${Math.atan2(by - ay, bx - ax)}rad`}]}} />;
  };
  return (
    <View accessible accessibilityRole="image" accessibilityLabel={`Sketch preview, ${profiles.length} profile(s)`} style={{width: w, height: h, borderRadius: 7, backgroundColor: T.canvas, borderWidth: 1, borderColor: T.border, overflow: 'hidden'}}>
      {seg(px(x0) - 6, py(0), px(x1) + 6, py(0), T.x + '88', 'ax', 1)}
      {seg(px(0), py(y0) + 6, px(0), py(y1) - 6, T.y + '88', 'ay', 1)}
      {shapes.map((s, i) => s.pts.map((p, j) => { const q = s.pts[(j + 1) % s.pts.length]; return seg(px(p[0]), py(p[1]), px(q[0]), py(q[1]), s.hole ? T.orange : T.cyan, `${i}.${j}`); }))}
      <Text style={{position: 'absolute', right: 6, bottom: 3, color: T.muted, fontSize: 10}}>{mm(x1 - x0)} × {mm(y1 - y0)} mm</Text>
    </View>
  );
}

// ---------------------------------------------------------------- editors
type Set = (mut: (f: PartFeature) => void) => void;

const PLANES: Sketch['plane'][] = ['XY', 'XZ', 'YZ'];
const MODES: ('add' | 'cut' | 'intersect')[] = ['add', 'cut', 'intersect'];
const EDGE_SETS = ['all', 'vertical', 'top', 'bottom', 'circular', 'x', 'y', 'z'];

function ProfileEditor({p, i, apply, remove}: {p: Profile; i: number; apply: (mut: (p: any) => void) => void; remove: () => void}) {
  const n = (label: string, key: string) => <Num key={key} group={`Profile ${i + 1}`} label={label} unit="mm" value={mm((p as any)[key] ?? 0)} onCommit={v => apply(q => { q[key] = v / 1000; })} />;
  const raw = (label: string, key: string, step = 1) => <Num key={key} group={`Profile ${i + 1}`} label={label} step={step} value={(p as any)[key] ?? 0} onCommit={v => apply(q => { q[key] = v; })} />;
  return (
    <View style={{borderWidth: 1, borderColor: p.hole ? T.orange + '66' : T.border, borderRadius: 7, padding: 8, gap: 6}}>
      <Row>
        <Text style={{flex: 1, color: T.text, fontSize: 12, fontWeight: '700'}}>{i + 1}. {p.kind[0].toUpperCase() + p.kind.slice(1)}</Text>
        <Pill label="Hole" active={!!p.hole} tone={T.orange} a11y={`Profile ${i + 1} hole`} onPress={() => apply(q => { q.hole = !q.hole; })} />
        <Pressable accessibilityRole="button" accessibilityLabel={`Delete profile ${i + 1}`} onPress={remove} style={{padding: 4}}><Ico g={G.del} size={13} color={T.danger} /></Pressable>
      </Row>
      {p.kind === 'rect' ? <><Row>{n('X', 'x')}{n('Y', 'y')}</Row><Row>{n('W', 'w')}{n('H', 'h')}</Row></> : null}
      {p.kind === 'circle' ? <><Row>{n('X', 'cx')}{n('Y', 'cy')}</Row><Row>{n('R', 'r')}</Row></> : null}
      {p.kind === 'ellipse' ? <><Row>{n('X', 'cx')}{n('Y', 'cy')}</Row><Row>{n('Rx', 'rx')}{n('Ry', 'ry')}</Row><Row>{raw('°', 'rot', 5)}</Row></> : null}
      {p.kind === 'slot' ? <><Row>{n('X1', 'x1')}{n('Y1', 'y1')}</Row><Row>{n('X2', 'x2')}{n('Y2', 'y2')}</Row><Row>{n('W', 'w')}</Row></> : null}
      {p.kind === 'ngon' ? <><Row>{n('X', 'cx')}{n('Y', 'cy')}</Row><Row>{n('R', 'r')}{raw('N', 'n')}</Row><Row>{raw('°', 'rot', 5)}</Row></> : null}
      {p.kind === 'polygon' ? <Text style={{color: T.text2, fontSize: 11.5}}>{p.points.length} points: {p.points.slice(0, 4).map(q => `(${mm(q[0])}, ${mm(q[1])})`).join(' ')}{p.points.length > 4 ? ' …' : ''}</Text> : null}
    </View>
  );
}

const NEW_PROFILE: Record<string, (c: number[]) => Profile> = {
  rect: ([x, y]) => ({kind: 'rect', x: x - 0.005, y: y - 0.005, w: 0.01, h: 0.01}),
  circle: ([x, y]) => ({kind: 'circle', cx: x, cy: y, r: 0.004}),
  slot: ([x, y]) => ({kind: 'slot', x1: x - 0.006, y1: y, x2: x + 0.006, y2: y, w: 0.005}),
  ellipse: ([x, y]) => ({kind: 'ellipse', cx: x, cy: y, rx: 0.008, ry: 0.004, rot: 0}),
  ngon: ([x, y]) => ({kind: 'ngon', cx: x, cy: y, r: 0.006, n: 6, rot: 0}),
};

function SketchEditor({s, idx, set}: {s: Extract<Step, {type: 'sketch'}>; idx: number; set: Set}) {
  const upd = (mut: (st: any) => void) => set(f => mut(f.features[idx]));
  const first = s.profiles[0];
  const center = first && first.kind === 'rect' ? [first.x + first.w / 2, first.y + first.h / 2] : first && 'cx' in first ? [first.cx, first.cy] : [0.01, 0.01];
  return (
    <View style={{gap: 8}}>
      <SketchPreview profiles={s.profiles} />
      <Row>{PLANES.map(pl => <Pill key={pl} label={pl} active={s.plane === pl} a11y={`Sketch plane ${pl}`} onPress={() => upd(st => { st.plane = pl; })} />)}</Row>
      <Row><Num group="Sketch" label="Offset" unit="mm" value={mm(s.offset ?? 0)} onCommit={v => upd(st => { st.offset = m(v); })} /></Row>
      {s.profiles.map((p, i) => <ProfileEditor key={i} p={p} i={i} apply={mut => upd(st => mut(st.profiles[i]))} remove={() => upd(st => { st.profiles.splice(i, 1); })} />)}
      <Text style={{color: T.muted, fontSize: 11}}>Add a profile</Text>
      <View style={{flexDirection: 'row', flexWrap: 'wrap', gap: 6}}>
        {Object.keys(NEW_PROFILE).map(k => <Btn key={k} label={k[0].toUpperCase() + k.slice(1)} icon={G.add} onPress={() => upd(st => { st.profiles.push(NEW_PROFILE[k](center)); })} />)}
      </View>
    </View>
  );
}

function StepEditor({s, idx, f, set}: {s: Step; idx: number; f: PartFeature; set: Set}) {
  const upd = (mut: (st: any) => void) => set(g => mut(g.features[idx]));
  const sketches = f.features.slice(0, idx).filter(x => x.type === 'sketch') as Extract<Step, {type: 'sketch'}>[];
  const sketchPick = (s as any).sketch !== undefined || s.type === 'extrude' || s.type === 'revolve' ? (
    <View style={{gap: 4}}>
      <Text style={{color: T.muted, fontSize: 11}}>Sketch</Text>
      <View style={{flexDirection: 'row', flexWrap: 'wrap', gap: 6}}>{sketches.map(k => <Pill key={k.id} label={k.id} active={(s as any).sketch === k.id} a11y={`Use sketch ${k.id}`} onPress={() => upd(st => { st.sketch = k.id; })} />)}</View>
    </View>
  ) : null;
  const modePick = (
    <Row>{MODES.map(md => <Pill key={md} label={md} active={((s as any).mode ?? 'add') === md} tone={md === 'cut' ? T.orange : T.cyan} a11y={`Mode ${md}`} onPress={() => upd(st => { st.mode = md; if (md === 'add') { delete st.through; } })} />)}</Row>
  );
  const edgePick = (
    <View style={{gap: 4}}>
      <Text style={{color: T.muted, fontSize: 11}}>Edges (combine several)</Text>
      <View style={{flexDirection: 'row', flexWrap: 'wrap', gap: 6}}>
        {EDGE_SETS.map(e => {
          const cur: string[] = Array.isArray((s as any).edges) ? (s as any).edges : [(s as any).edges ?? 'all'];
          return <Pill key={e} label={e} active={cur.includes(e)} a11y={`Edges ${e}`} onPress={() => upd(st => { const now: string[] = cur.includes(e) ? cur.filter(x => x !== e) : [...cur, e]; st.edges = now.length ? (now.length === 1 ? now[0] : now) : 'all'; })} />;
        })}
      </View>
    </View>
  );
  switch (s.type) {
    case 'sketch': return <SketchEditor s={s} idx={idx} set={set} />;
    case 'extrude': return (
      <View style={{gap: 8}}>
        {sketchPick}{modePick}
        {s.mode && s.mode !== 'add' ? <Row><Pill label="Through all" active={!!s.through} a11y="Through all" onPress={() => upd(st => { st.through = !st.through; if (!st.through && !st.depth) { st.depth = 0.005; } })} /></Row> : null}
        {!s.through ? <Row><Num group="Extrude" label="D" unit="mm" value={mm(s.depth ?? 0)} onCommit={v => upd(st => { st.depth = m(v); })} /><Pill label="Symmetric" active={!!s.symmetric} a11y="Symmetric" onPress={() => upd(st => { st.symmetric = !st.symmetric; })} /></Row> : null}
        <Text style={{color: T.muted, fontSize: 11}}>A negative depth goes the other way along the sketch normal.</Text>
      </View>
    );
    case 'revolve': return (
      <View style={{gap: 8}}>
        {sketchPick}{modePick}
        <Row><Num group="Revolve" label="°" step={15} value={s.angle ?? 360} onCommit={v => upd(st => { st.angle = Math.min(360, Math.max(1, v)); })} /></Row>
        <Row>{(['u', 'v'] as const).map(a => <Pill key={a} label={`Axis ${a}`} active={(s.axis ?? 'v') === a} a11y={`Axis ${a}`} onPress={() => upd(st => { st.axis = a; })} />)}</Row>
        <Row><Num group="Revolve axis" label="Off" unit="mm" value={mm(s.axisOffset ?? 0)} onCommit={v => upd(st => { st.axisOffset = m(v); })} /></Row>
        <Text style={{color: T.muted, fontSize: 11}}>The profile must stay on one side of the axis.</Text>
      </View>
    );
    case 'fillet': return <View style={{gap: 8}}><Row><Num group="Fillet" label="R" unit="mm" step={0.5} value={mm(s.radius)} onCommit={v => upd(st => { st.radius = m(v); })} /></Row>{edgePick}</View>;
    case 'chamfer': return <View style={{gap: 8}}><Row><Num group="Chamfer" label="D" unit="mm" step={0.5} value={mm(s.distance)} onCommit={v => upd(st => { st.distance = m(v); })} /></Row>{edgePick}</View>;
    case 'primitive': {
      const keys = s.shape === 'box' ? ['x', 'y', 'z', 'w', 'd', 'h'] : s.shape === 'cylinder' ? ['cx', 'cy', 'cz', 'r', 'h'] : ['cx', 'cy', 'cz', 'r'];
      return (
        <View style={{gap: 8}}>
          <Row>{(['box', 'cylinder', 'sphere'] as const).map(k => <Pill key={k} label={k} active={s.shape === k} a11y={`Shape ${k}`} onPress={() => upd(st => { st.shape = k; })} />)}</Row>
          {modePick}
          {keys.map(k => <Row key={k}><Num group={`${s.shape}`} label={k} unit="mm" value={mm((s as any)[k] ?? 0)} onCommit={v => upd(st => { st[k] = m(v); })} /></Row>)}
          {s.shape === 'cylinder' ? <Row>{(['X', 'Y', 'Z'] as const).map(a => <Pill key={a} label={`Axis ${a}`} active={(s.axis ?? 'Z') === a} a11y={`Cylinder axis ${a}`} onPress={() => upd(st => { st.axis = a; })} />)}</Row> : null}
        </View>
      );
    }
  }
}

export function PartDesigner({c}: {c: Ctx}) {
  const sel: DocNode | null = c.sel;
  const [selected, setSelected] = useState(0);
  if (!sel || sel.kind !== 'part' || !sel.feature) {
    return (
      <EmptyState icon={G.repair} title="No parametric part selected" body="Create a part with a feature history, or a quick plate, then select it to edit its sketches and features here.">
        <Btn label="New part" icon={G.add} onPress={c.a.addCadPart} disabled={!c.cad} reason={c.cad ? undefined : 'This build has no CAD kernel.'} />
      </EmptyState>
    );
  }
  const f = toPart(sel.feature as Feature);
  const legacy = (sel.feature as Feature).type !== 'part';
  const steps = f.features;
  const idx = Math.min(selected, steps.length - 1);
  const cur = steps[idx];
  const rollback = f.rollback ?? steps.length;
  const set: Set = mut => { const g = clone(f); mut(g); c.a.setFeature(g); };
  const addKind = (k: StepKind) => { c.a.addStep(k); setSelected(steps.length + (k === 'boss' || k === 'cut' || k === 'revolve' ? 1 : 0)); };
  return (
    <ScrollView contentContainerStyle={{padding: 12, gap: 10}}>
      <Row><Text style={{color: T.text, fontSize: 13, fontWeight: '700', flex: 1}} numberOfLines={1}>{sel.name}</Text>{legacy ? <Badge text="plate" color={T.violet} /> : <Badge text={`${steps.length} feature(s)`} />}</Row>
      <Section title="Add feature">
        <View style={{flexDirection: 'row', flexWrap: 'wrap', gap: 6}}>
          {(Object.keys(STEP_LABEL) as StepKind[]).map(k => <Btn key={k} label={STEP_LABEL[k]} icon={G.add} onPress={() => addKind(k)} />)}
        </View>
      </Section>
      {c.rejected.length > 0 ? (
        <View accessible accessibilityLabel="Rejected edit" accessibilityRole="alert" style={{padding: 8, borderRadius: 7, borderWidth: 1, borderColor: T.danger + '88', backgroundColor: T.danger + '14', gap: 2}}>
          <Text style={{color: T.danger, fontSize: 11.5, fontWeight: '700'}}>Edit rejected - the part is unchanged</Text>
          {c.rejected.map((t, i) => <Text key={i} style={{color: T.text, fontSize: 11.5}}>{t}</Text>)}
        </View>
      ) : null}
      <Section title="History" right={<Text style={{color: T.muted, fontSize: 11}}>rollback {Math.min(rollback, steps.length)} / {steps.length}</Text>}>
        {steps.map((s, i) => {
          const on = i === idx, out = i >= rollback, off = !!(s as any).suppressed;
          return (
            <View key={i} style={{flexDirection: 'row', alignItems: 'center', minHeight: 30, borderRadius: 6, borderWidth: 1, borderColor: on ? T.cyan + '66' : 'transparent', backgroundColor: on ? T.cyan + '1c' : 'transparent', opacity: out ? 0.4 : 1}}>
              <Pressable accessibilityRole="button" accessibilityLabel={`Feature ${i + 1} ${summary(s)}`} onPress={() => setSelected(i)} style={{flex: 1, paddingHorizontal: 8, paddingVertical: 5}}>
                <Text numberOfLines={2} style={{color: off ? T.muted : T.text, fontSize: 12, textDecorationLine: off ? 'line-through' : 'none'}}>{i + 1}. {summary(s)}</Text>
              </Pressable>
              <Pressable accessibilityRole="button" accessibilityLabel={`${off ? 'Unsuppress' : 'Suppress'} feature ${i + 1}`} onPress={() => set(g => { (g.features[i] as any).suppressed = !(g.features[i] as any).suppressed || undefined; })} style={{padding: 5}}><Ico g={off ? G.eyeOff : G.eye} size={12} color={off ? T.orange : T.text2} /></Pressable>
              <Pressable accessibilityRole="button" accessibilityLabel={`Move feature ${i + 1} up`} disabled={i === 0} onPress={() => { set(g => { [g.features[i - 1], g.features[i]] = [g.features[i], g.features[i - 1]]; }); setSelected(i - 1); }} style={{padding: 5, opacity: i === 0 ? 0.3 : 1}}><Ico g={G.up} size={11} color={T.text2} /></Pressable>
              <Pressable accessibilityRole="button" accessibilityLabel={`Move feature ${i + 1} down`} disabled={i === steps.length - 1} onPress={() => { set(g => { [g.features[i + 1], g.features[i]] = [g.features[i], g.features[i + 1]]; }); setSelected(i + 1); }} style={{padding: 5, opacity: i === steps.length - 1 ? 0.3 : 1}}><Ico g={G.down} size={11} color={T.text2} /></Pressable>
              <Pressable accessibilityRole="button" accessibilityLabel={`Delete feature ${i + 1}`} disabled={steps.length < 2} onPress={() => { set(g => { g.features.splice(i, 1); if (g.rollback !== undefined) { g.rollback = Math.min(g.rollback, g.features.length); } }); setSelected(Math.max(0, i - 1)); }} style={{padding: 5, opacity: steps.length < 2 ? 0.3 : 1}}><Ico g={G.del} size={12} color={T.danger} /></Pressable>
            </View>
          );
        })}
        <Row>
          <Btn label="Roll back one" disabled={rollback <= 0} onPress={() => set(g => { g.rollback = Math.max(0, Math.min(rollback, steps.length) - 1); })} />
          <Btn label="Roll forward" disabled={rollback >= steps.length} onPress={() => set(g => { const r = rollback + 1; if (r >= g.features.length) { delete g.rollback; } else { g.rollback = r; } })} />
          <Btn label="End" disabled={rollback >= steps.length} onPress={() => set(g => { delete g.rollback; })} />
        </Row>
        {legacy ? <Text style={{color: T.muted, fontSize: 11}}>This plate is stored as a single extrude. Editing it here converts it to a feature history with the same geometry.</Text> : null}
      </Section>
      {cur ? <Section title={`Edit · ${cur.type}`}><StepEditor key={`${idx}:${cur.type}`} s={cur} idx={idx} f={f} set={set} /></Section> : null}
      <Section title="Output">
        <Row><Btn label="STEP…" icon={G.export} onPress={() => c.a.exportAs(2)} /><Btn label="STL…" icon={G.export} onPress={() => c.a.exportAs(3)} /><Btn label="Drawing…" icon={G.page} onPress={c.a.exportDrawing} /></Row>
        <Text style={{color: T.muted, fontSize: 11}}>Drawing: three-view SVG or DXF with hidden lines and overall dimensions.</Text>
      </Section>
    </ScrollView>
  );
}
