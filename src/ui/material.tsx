// Surface editing in the same environment as everything else: a colour wheel and the node graph that drives the selected object's material.
// The graph is validated and compiled by the native engine (native/core/Material.cpp); what it cannot show is refused with a message that
// names the node. Images are imported (PNG, JPEG, BMP, ...), stored inside the project and projected triplanar on the object.
import React, {useEffect, useState} from 'react';
import {Pressable, ScrollView, Text, TextInput, View} from 'react-native';
import {docCommand, pickImageFile} from '../native/engine';
import type {GraphNode, ImageInfo, MaterialGraph} from '../native/engine';
import {Btn, EmptyState, Ico, Num, Row, Section} from './kit';
import {G, T} from './tokens';
import type {Ctx} from './types';

// ---------------------------------------------------------------- colour maths
type RGB = [number, number, number];
const clamp01 = (v: number) => Math.min(1, Math.max(0, v));
export function hsv2rgb(h: number, s: number, v: number): RGB {
  const f = (n: number) => { const k = (n + h / 60) % 6; return v - v * s * Math.max(0, Math.min(k, 4 - k, 1)); };
  return [f(5), f(3), f(1)];
}
export function rgb2hsv([r, g, b]: RGB): [number, number, number] {
  const mx = Math.max(r, g, b), mn = Math.min(r, g, b), d = mx - mn;
  let h = 0;
  if (d > 1e-9) { h = mx === r ? ((g - b) / d) % 6 : mx === g ? (b - r) / d + 2 : (r - g) / d + 4; h *= 60; if (h < 0) { h += 360; } }
  return [h, mx <= 1e-9 ? 0 : d / mx, mx];
}
const hex = (c: number[]) => '#' + c.map(v => Math.round(clamp01(v) * 255).toString(16).padStart(2, '0')).join('');
const fromHex = (t: string): RGB | null => { const m = /^#?([0-9a-f]{6})$/i.exec(t.trim()); if (!m) { return null; } const v = parseInt(m[1], 16); return [(v >> 16 & 255) / 255, (v >> 8 & 255) / 255, (v & 255) / 255]; };

// ---------------------------------------------------------------- circular colour system
const RING_SEGMENTS = 90, GRID = 14;
export function ColorWheel({rgb, onChange, size = 188, label}: {rgb: RGB; onChange: (c: RGB) => void; size?: number; label: string}) {
  const [hsv, setHsv] = useState<[number, number, number]>(() => rgb2hsv(rgb));
  const [drag, setDrag] = useState(false);
  useEffect(() => {  // follow outside changes (hex field, undo) but keep the hue when the colour is grey or black
    const cur = hsv2rgb(hsv[0], hsv[1], hsv[2]);
    if (!drag && (Math.abs(cur[0] - rgb[0]) > 0.004 || Math.abs(cur[1] - rgb[1]) > 0.004 || Math.abs(cur[2] - rgb[2]) > 0.004)) {
      const n = rgb2hsv(rgb);
      setHsv([n[1] < 0.01 || n[2] < 0.01 ? hsv[0] : n[0], n[2] < 0.01 ? hsv[1] : n[1], n[2]]);
    }
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [rgb[0], rgb[1], rgb[2]]);
  const R = size / 2, thick = Math.round(size * 0.12), rMid = R - thick / 2, rIn = R - thick - 5, side = rIn * Math.SQRT2 * 0.96, half = side / 2, cell = side / GRID;
  const ring = Array.from({length: RING_SEGMENTS}, (_u, i) => {
    const a = (i / RING_SEGMENTS) * 2 * Math.PI, w = (2 * Math.PI * rMid) / RING_SEGMENTS + 1.5;
    return <View key={i} pointerEvents="none" style={{position: 'absolute', left: R + rMid * Math.cos(a) - w / 2, top: R + rMid * Math.sin(a) - thick / 2, width: w, height: thick, backgroundColor: hex(hsv2rgb((i / RING_SEGMENTS) * 360, 1, 1)), transform: [{rotate: `${a + Math.PI / 2}rad`}]}} />;
  });
  const grid = [];
  for (let y = 0; y < GRID; ++y) for (let x = 0; x < GRID; ++x) grid.push(<View key={`${x}.${y}`} pointerEvents="none" style={{position: 'absolute', left: R - half + x * cell, top: R - half + y * cell, width: cell + 0.7, height: cell + 0.7, backgroundColor: hex(hsv2rgb(hsv[0], x / (GRID - 1), 1 - y / (GRID - 1)))}} />);
  const ha = (hsv[0] / 360) * 2 * Math.PI;
  const apply = (mode: 'ring' | 'square', x: number, y: number, commit: boolean) => {
    const dx = x - R, dy = y - R;
    let n = hsv;
    if (mode === 'ring') { let d = (Math.atan2(dy, dx) * 180) / Math.PI; if (d < 0) { d += 360; } n = [d, hsv[1] === 0 && hsv[2] === 0 ? 1 : hsv[1], hsv[2] === 0 ? 1 : hsv[2]]; }
    else n = [hsv[0], clamp01((dx + half) / side), clamp01(1 - (dy + half) / side)];
    setHsv(n);
    if (commit) { onChange(hsv2rgb(n[0], n[1], n[2])); }
  };
  const modeRef = React.useRef<'ring' | 'square'>('ring');
  return (
    <View accessible accessibilityRole="adjustable" accessibilityLabel={label} style={{width: size, height: size}}>
      {ring}
      <View pointerEvents="none" style={{position: 'absolute', left: R - half - 2, top: R - half - 2, width: side + 4, height: side + 4, borderRadius: 4, backgroundColor: T.canvas}} />
      {grid}
      <View pointerEvents="none" style={{position: 'absolute', left: R + rMid * Math.cos(ha) - 7, top: R + rMid * Math.sin(ha) - 7, width: 14, height: 14, borderRadius: 7, borderWidth: 2, borderColor: '#fff', backgroundColor: hex(hsv2rgb(hsv[0], 1, 1))}} />
      <View pointerEvents="none" style={{position: 'absolute', left: R - half + hsv[1] * side - 6, top: R - half + (1 - hsv[2]) * side - 6, width: 12, height: 12, borderRadius: 6, borderWidth: 2, borderColor: hsv[2] > 0.55 && hsv[1] < 0.5 ? '#000' : '#fff', backgroundColor: hex(hsv2rgb(hsv[0], hsv[1], hsv[2]))}} />
      <View style={{position: 'absolute', left: 0, top: 0, width: size, height: size}}
        onStartShouldSetResponder={() => true} onMoveShouldSetResponder={() => true}
        onResponderGrant={e => { const {locationX: x, locationY: y} = e.nativeEvent; modeRef.current = Math.hypot(x - R, y - R) > rIn + 2 ? 'ring' : 'square'; setDrag(true); apply(modeRef.current, x, y, false); }}
        onResponderMove={e => apply(modeRef.current, e.nativeEvent.locationX, e.nativeEvent.locationY, false)}
        onResponderRelease={e => { apply(modeRef.current, e.nativeEvent.locationX, e.nativeEvent.locationY, true); setDrag(false); }}
        onResponderTerminate={() => setDrag(false)} />
    </View>
  );
}

// ---------------------------------------------------------------- shared graph state (right panel and bottom node editor edit the same graph)
type Store = {nodeId: string; docKey: string; graph: MaterialGraph | null; error: string; active: string | null; armed: string | null};
const S: Store = {nodeId: '', docKey: '', graph: null, error: '', active: null, armed: null};
const subs = new Set<() => void>();
const emit = () => subs.forEach(f => f());

function useStore(c: Ctx) {
  const [, bump] = useState(0);
  useEffect(() => { const f = () => bump(n => n + 1); subs.add(f); return () => { subs.delete(f); }; }, []);
  const sel = c.sel;
  const key = sel?.material ? JSON.stringify(sel.material) : '';
  useEffect(() => {  // a different object, or the document's graph changed (undo / redo / our own commit): adopt it
    if (!sel) { S.nodeId = ''; S.graph = null; S.docKey = ''; emit(); return; }
    if (S.nodeId !== sel.id || S.docKey !== key) {
      S.nodeId = sel.id; S.docKey = key; S.graph = sel.material ? JSON.parse(JSON.stringify(sel.material)) : null; S.error = ''; S.active = null; S.armed = null;
      emit();
    }
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [sel?.id, key]);
  return S;
}

async function commit(graph: MaterialGraph | null) {
  S.graph = graph;
  emit();
  if (!S.nodeId) { return; }
  const r = await docCommand('scene.node.material', {id: S.nodeId, graph});
  S.error = r.ok ? '' : r.error?.message ?? 'rejected';
  emit();
}
const openNodes = (c: Ctx) => c.setLayouts(ls => ({...ls, model: {...ls.model, bottom: {...ls.model.bottom, open: true, tab: 'nodes', h: Math.max(ls.model.bottom.h, 280)}}}));
const clone = (g: MaterialGraph): MaterialGraph => JSON.parse(JSON.stringify(g));
const nextId = (g: MaterialGraph, p: string) => { let n = 1; while (g.nodes.some(x => x.id === `${p}${n}`)) { n++; } return `${p}${n}`; };

function defaultGraph(c: Ctx): MaterialGraph {
  const sel = c.sel!;
  return {nodes: [
    {id: 'c1', type: 'color', rgb: [sel.color[0], sel.color[1], sel.color[2]], x: 24, y: 20},
    {id: 'out', type: 'output', baseColor: 'c1', roughness: sel.roughness, metallic: sel.metallic, x: 600, y: 20},
  ]};
}

async function importImageInto(c: Ctx, then?: (img: ImageInfo) => void) {
  const p = await pickImageFile();
  if (!p.ok || !p.path) { return; }
  const r = await docCommand('image.import', {path: p.path});
  if (!r.ok) { S.error = `image: ${r.error?.message}`; emit(); return; }
  S.error = '';
  const info: ImageInfo = {id: r.result.id, name: r.result.name, width: r.result.width, height: r.result.height};
  emit();
  then?.(info);
}

// ---------------------------------------------------------------- the right-hand Material tab: colour, surface numbers, pictures
export function MaterialPanel({c}: {c: Ctx}) {
  const st = useStore(c);
  const sel = c.sel;
  if (!sel) { return <EmptyState icon={G.color} title="No object selected" body="Select an object to give it a colour, a texture or a node-graph material." />; }
  const g = st.graph;
  const colorNode = g ? ((st.active && g.nodes.find(n => n.id === st.active && n.type === 'color')) || g.nodes.find(n => n.type === 'color')) as Extract<GraphNode, {type: 'color'}> | undefined : undefined;
  const rgb: RGB = colorNode ? colorNode.rgb : [sel.color[0], sel.color[1], sel.color[2]];
  const setColor = (col: RGB) => {
    if (g && colorNode) { const n = clone(g); const t = n.nodes.find(x => x.id === colorNode.id) as Extract<GraphNode, {type: 'color'}>; t.rgb = col; void commit(n); }
    else if (!g) { c.a.material({color: col}); }
  };
  const out = g?.nodes.find(n => n.type === 'output') as Extract<GraphNode, {type: 'output'}> | undefined;
  const scalar = (v: string | number | null | undefined, d: number) => (typeof v === 'number' ? v : d);
  const images = c.doc?.images ?? [];
  return (
    <ScrollView contentContainerStyle={{padding: 14, gap: 8}}>
      <Section title="Colour">
        <View style={{alignItems: 'center', gap: 8}}>
          <ColorWheel rgb={rgb} onChange={setColor} label="Colour wheel" />
          <Row>
            <View style={{width: 34, height: 28, borderRadius: 6, backgroundColor: hex(rgb), borderWidth: 1, borderColor: T.border}} />
            <TextInput accessibilityLabel="Colour hex" key={sel.id + hex(rgb)} defaultValue={hex(rgb)} maxLength={7} autoCapitalize="none"
              onEndEditing={e => { const v = fromHex(e.nativeEvent.text); if (v) { setColor(v); } }}
              style={{flex: 1, height: 30, borderRadius: 7, borderWidth: 1, borderColor: T.border, backgroundColor: T.raised, color: T.text, paddingHorizontal: 9, paddingVertical: 0, fontSize: 12.5}} />
          </Row>
          {g && !colorNode ? <Text style={{color: T.muted, fontSize: 11}}>This graph has no Colour node; add one in the node editor to use the wheel.</Text> : null}
          {g && colorNode ? <Text style={{color: T.muted, fontSize: 11}}>Editing the Colour node “{colorNode.id}”.</Text> : null}
        </View>
      </Section>
      <Section title="Surface">
        <Row>
          <Num group="Roughness" label="Ro" value={g && out ? scalar(out.roughness, sel.roughness) : sel.roughness} onCommit={v => {
            const val = clamp01(v);
            if (g && out) { const n = clone(g); (n.nodes.find(x => x.type === 'output') as typeof out).roughness = val; void commit(n); } else { c.a.material({roughness: val}); }
          }} />
          <Num group="Metallic" label="Me" value={g && out ? scalar(out.metallic, sel.metallic) : sel.metallic} onCommit={v => {
            const val = clamp01(v);
            if (g && out) { const n = clone(g); (n.nodes.find(x => x.type === 'output') as typeof out).metallic = val; void commit(n); } else { c.a.material({metallic: val}); }
          }} />
        </Row>
      </Section>
      <Section title="Node graph">
        {!g ? (
          <>
            <Text style={{color: T.text2, fontSize: 11.5}}>Plain colour. Build a node graph to mix colours and pictures (open the Nodes tab at the bottom).</Text>
            <Row><Btn label="Create node graph" icon={G.add} onPress={() => { void commit(defaultGraph(c)); openNodes(c); }} /></Row>
          </>
        ) : (
          <>
            <Text style={{color: T.text2, fontSize: 11.5}}>{g.nodes.length} node(s). The graph replaces the plain colour of this object.</Text>
            <Row>
              <Btn label="Open node editor" icon={G.component} onPress={() => openNodes(c)} />
              <Btn label="Remove graph" icon={G.del} tone={T.danger} onPress={() => { void commit(null); }} />
            </Row>
          </>
        )}
        {st.error ? <Text accessibilityRole="alert" style={{color: T.danger, fontSize: 11.5}}>{st.error}</Text> : null}
      </Section>
      <Section title="Pictures" right={<Text style={{color: T.muted, fontSize: 11}}>{images.length} in project</Text>}>
        <Row><Btn label="Import picture…" icon={G.import} onPress={() => importImageInto(c, img => {
          const base = S.graph ?? defaultGraph(c);
          const n = clone(base);
          const id = nextId(n, 'i');
          const k = n.nodes.filter(m => m.type !== 'output').length;
          n.nodes.push({id, type: 'image', image: img.id, tiling: [1, 1], x: 24 + (k % 3) * 176, y: 20 + Math.floor(k / 3) * 120});
          const o = n.nodes.find(x => x.type === 'output') as Extract<GraphNode, {type: 'output'}>;
          o.baseColor = id;  // the picture becomes the base colour straight away; rewire in the node editor to mix or tint it
          void commit(n);
          openNodes(c);
        })} /></Row>
        {images.map(im => <Text key={im.id} numberOfLines={1} style={{color: T.text2, fontSize: 11.5}}>{im.name} · {im.width}×{im.height}</Text>)}
        <Text style={{color: T.muted, fontSize: 11}}>PNG, JPEG, BMP. Projected on the object from its three axes (no UV needed); tiling is per metre.</Text>
      </Section>
    </ScrollView>
  );
}

// ---------------------------------------------------------------- node editor (bottom dock)
const NODE_W = 156, HEAD = 24, ROW = 26;
const TITLES: Record<GraphNode['type'], string> = {color: 'Colour', image: 'Image', value: 'Value', multiply: 'Multiply', mix: 'Mix', output: 'Output'};
const COLORS: Record<GraphNode['type'], string> = {color: T.orange, image: T.violet, value: T.text2, multiply: T.cyan, mix: T.cyan, output: T.success};
const INPUTS: Record<GraphNode['type'], string[]> = {color: [], image: [], value: [], multiply: ['a', 'b'], mix: ['a', 'b', 'factor'], output: ['baseColor', 'roughness', 'metallic']};
const LABELS: Record<string, string> = {a: 'A', b: 'B', factor: 'Factor', baseColor: 'Base colour', roughness: 'Roughness', metallic: 'Metallic'};
const bodyRows = (n: GraphNode) => (n.type === 'color' || n.type === 'value' ? 1 : n.type === 'image' ? 2 : INPUTS[n.type].length);
const nodeH = (n: GraphNode) => HEAD + ROW * bodyRows(n) + 4;
const outPos = (n: GraphNode) => ({x: n.x + NODE_W, y: n.y + HEAD / 2});
const inPos = (n: GraphNode, key: string) => ({x: n.x, y: n.y + HEAD + ROW * INPUTS[n.type].indexOf(key) + ROW / 2});

function Seg({a, b, color, t = 2}: {a: {x: number; y: number}; b: {x: number; y: number}; color: string; t?: number}) {
  const len = Math.hypot(b.x - a.x, b.y - a.y);
  if (len < 0.5) { return null; }
  return <View pointerEvents="none" style={{position: 'absolute', left: (a.x + b.x) / 2 - len / 2, top: (a.y + b.y) / 2 - t / 2, width: len, height: t, backgroundColor: color, transform: [{rotate: `${Math.atan2(b.y - a.y, b.x - a.x)}rad`}]}} />;
}
function Edge({from, to, color}: {from: {x: number; y: number}; to: {x: number; y: number}; color: string}) {
  const k = Math.max(30, Math.abs(to.x - from.x) * 0.5), pts: {x: number; y: number}[] = [];
  for (let i = 0; i <= 16; ++i) {
    const t = i / 16, u = 1 - t;
    pts.push({x: u * u * u * from.x + 3 * u * u * t * (from.x + k) + 3 * u * t * t * (to.x - k) + t * t * t * to.x, y: u * u * u * from.y + 3 * u * u * t * from.y + 3 * u * t * t * to.y + t * t * t * to.y});
  }
  return <>{pts.slice(1).map((p, i) => <Seg key={i} a={pts[i]} b={p} color={color} />)}</>;
}

function MiniNum({label, value, onCommit}: {label: string; value: number; onCommit: (v: number) => void}) {
  const [txt, setTxt] = useState(String(Math.round(value * 1000) / 1000));
  useEffect(() => { setTxt(String(Math.round(value * 1000) / 1000)); }, [value]);
  const done = () => { const n = parseFloat(txt.replace(',', '.')); if (Number.isFinite(n)) { if (n !== value) { onCommit(n); } } else { setTxt(String(value)); } };
  return (
    <View style={{flex: 1, flexDirection: 'row', alignItems: 'center', height: 20, borderRadius: 5, borderWidth: 1, borderColor: T.border, backgroundColor: T.canvas}}>
      <Text style={{color: T.muted, fontSize: 10, width: 16, textAlign: 'center'}}>{label}</Text>
      <TextInput accessibilityLabel={`Node value ${label}`} value={txt} onChangeText={setTxt} onBlur={done} onSubmitEditing={done} selectTextOnFocus style={{flex: 1, color: T.text, fontSize: 11, paddingVertical: 0, paddingHorizontal: 2, height: 18}} />
    </View>
  );
}

export function NodeEditorPanel({c}: {c: Ctx}) {
  const st = useStore(c);
  const sel = c.sel;
  const [drag, setDrag] = useState<{id: string; sx: number; sy: number; nx: number; ny: number} | null>(null);
  if (!sel) { return <Text style={{color: T.muted, fontSize: 12, padding: 14}}>Select an object to edit its material graph.</Text>; }
  const g = st.graph;
  if (!g) {
    return (
      <View style={{padding: 14, gap: 8, alignItems: 'flex-start'}}>
        <Text style={{color: T.text2, fontSize: 12}}>“{sel.name}” has a plain colour. A node graph mixes colours and pictures and is saved with the project.</Text>
        <Btn label="Create node graph" icon={G.add} onPress={() => { void commit(defaultGraph(c)); }} />
      </View>
    );
  }
  const images = c.doc?.images ?? [];
  const edit = (mut: (n: MaterialGraph) => void, save = true) => { const n = clone(g); mut(n); if (save) { void commit(n); } else { S.graph = n; emit(); } };
  const add = (type: GraphNode['type']) => edit(n => {
    const id = nextId(n, type === 'color' ? 'c' : type === 'image' ? 'i' : type === 'value' ? 'v' : type === 'multiply' ? 'm' : 'x');
    const k = n.nodes.filter(m => m.type !== 'output').length;  // a free grid slot left of the Output, three nodes per row
    const x = 24 + (k % 3) * 176, y = 20 + Math.floor(k / 3) * 120;
    const node: GraphNode = type === 'color' ? {id, type, rgb: [0.8, 0.8, 0.8], x, y} : type === 'image' ? {id, type, image: images[0]?.id ?? '', tiling: [1, 1], x, y} : type === 'value' ? {id, type, v: 0.5, x, y}
      : type === 'multiply' ? {id, type, a: null, b: null, x, y} : {id, type: 'mix', a: null, b: null, factor: 0.5, x, y};
    n.nodes.push(node);
  });
  const remove = (id: string) => edit(n => {
    n.nodes = n.nodes.filter(x => x.id !== id);
    for (const x of n.nodes) for (const k of INPUTS[x.type]) if ((x as any)[k] === id) { (x as any)[k] = null; }
  });
  const connect = (toId: string, key: string) => {
    if (!st.armed) { if ((g.nodes.find(x => x.id === toId) as any)?.[key] && typeof (g.nodes.find(x => x.id === toId) as any)[key] === 'string') { edit(n => { (n.nodes.find(x => x.id === toId) as any)[key] = null; }); } return; }
    const from = st.armed;
    S.armed = null;
    if (from === toId) { emit(); return; }
    edit(n => { (n.nodes.find(x => x.id === toId) as any)[key] = from; });
  };
  const width = Math.max(700, ...g.nodes.map(n => n.x + NODE_W + 40)), height = Math.max(200, ...g.nodes.map(n => n.y + nodeH(n) + 20));
  const byId = new Map(g.nodes.map(n => [n.id, n]));
  return (
    <View style={{flex: 1}}>
      <View style={{flexDirection: 'row', alignItems: 'center', gap: 6, paddingHorizontal: 8, paddingVertical: 5, borderBottomWidth: 1, borderBottomColor: T.border}}>
        <Text style={{color: T.muted, fontSize: 11}}>Add</Text>
        {(['color', 'image', 'value', 'multiply', 'mix'] as const).map(t => <Btn key={t} label={TITLES[t]} icon={G.add} onPress={() => add(t)} disabled={t === 'image' && images.length === 0} reason="Import a picture first." />)}
        <Btn label="Import picture…" icon={G.import} onPress={() => importImageInto(c)} />
        <View style={{flex: 1}} />
        {st.armed ? <Text style={{color: T.cyan, fontSize: 11.5}}>Pick an input socket for “{st.armed}” (Esc: click the socket again)</Text> : <Text style={{color: T.muted, fontSize: 11}}>Click an output ●, then an input ● to connect; click a connected input to cut it.</Text>}
      </View>
      {st.error ? <Text accessibilityRole="alert" style={{color: T.danger, fontSize: 11.5, paddingHorizontal: 10, paddingVertical: 3, backgroundColor: T.danger + '14'}}>{st.error}</Text> : null}
      <ScrollView horizontal style={{flex: 1}}>
        <ScrollView style={{flex: 1}}>
          <View style={{width, height, backgroundColor: T.canvas}}>
            {g.nodes.flatMap(n => INPUTS[n.type].map(k => {
              const v = (n as any)[k];
              const src = typeof v === 'string' ? byId.get(v) : undefined;
              return src ? <Edge key={`${n.id}.${k}`} from={outPos(src)} to={inPos(n, k)} color={COLORS[src.type] + 'cc'} /> : null;
            }))}
            {g.nodes.map(n => {
              const dx = drag && drag.id === n.id ? n : n;
              return (
                <View key={n.id} style={{position: 'absolute', left: dx.x, top: dx.y, width: NODE_W, height: nodeH(n), borderRadius: 8, backgroundColor: T.panel, borderWidth: 1, borderColor: st.active === n.id ? T.cyan : T.border}}>
                  <View accessible accessibilityLabel={`${TITLES[n.type]} node ${n.id}`} style={{height: HEAD, flexDirection: 'row', alignItems: 'center', paddingLeft: 8, borderTopLeftRadius: 7, borderTopRightRadius: 7, backgroundColor: COLORS[n.type] + '2a'}}
                    onStartShouldSetResponder={() => true}
                    onResponderGrant={e => { setDrag({id: n.id, sx: e.nativeEvent.pageX, sy: e.nativeEvent.pageY, nx: n.x, ny: n.y}); S.active = n.type === 'color' ? n.id : S.active; emit(); }}
                    onResponderMove={e => { if (drag) { edit(m => { const t = m.nodes.find(x => x.id === n.id)!; t.x = Math.max(0, drag.nx + e.nativeEvent.pageX - drag.sx); t.y = Math.max(0, drag.ny + e.nativeEvent.pageY - drag.sy); }, false); } }}
                    onResponderRelease={() => { setDrag(null); void commit(S.graph); }}>
                    <Text style={{flex: 1, color: T.text, fontSize: 11.5, fontWeight: '700'}}>{TITLES[n.type]} <Text style={{color: T.muted, fontWeight: '400'}}>{n.id}</Text></Text>
                    {n.type !== 'output' ? <Pressable accessibilityRole="button" accessibilityLabel={`Delete node ${n.id}`} onPress={() => remove(n.id)} style={{paddingHorizontal: 6}}><Ico g={G.close} size={10} color={T.muted} /></Pressable> : null}
                  </View>
                  {n.type !== 'output' ? (
                    <Pressable accessibilityRole="button" accessibilityLabel={`Output of ${n.id}`} onPress={() => { S.armed = st.armed === n.id ? null : n.id; emit(); }}
                      style={{position: 'absolute', right: -7, top: HEAD / 2 - 7, width: 14, height: 14, borderRadius: 7, borderWidth: 2, borderColor: COLORS[n.type], backgroundColor: st.armed === n.id ? COLORS[n.type] : T.panel}} />
                  ) : null}
                  {n.type === 'color' ? (
                    <Pressable accessibilityRole="button" accessibilityLabel={`Colour of ${n.id}`} onPress={() => { S.active = n.id; emit(); }} style={{height: ROW, paddingHorizontal: 8, justifyContent: 'center'}}>
                      <View style={{height: 18, borderRadius: 5, backgroundColor: hex(n.rgb), borderWidth: 1, borderColor: st.active === n.id ? T.cyan : T.border}} />
                    </Pressable>
                  ) : null}
                  {n.type === 'value' ? <View style={{height: ROW, paddingHorizontal: 6, justifyContent: 'center'}}><MiniNum label="v" value={n.v} onCommit={v => edit(m => { (m.nodes.find(x => x.id === n.id) as typeof n).v = v; })} /></View> : null}
                  {n.type === 'image' ? (
                    <>
                      <Pressable accessibilityRole="button" accessibilityLabel={`Picture of ${n.id}`} onPress={() => { if (images.length) { const i = images.findIndex(im => im.id === n.image); edit(m => { (m.nodes.find(x => x.id === n.id) as typeof n).image = images[(i + 1) % images.length].id; }); } }}
                        style={{height: ROW, paddingHorizontal: 8, justifyContent: 'center'}}>
                        <Text numberOfLines={1} style={{color: n.image ? T.text : T.orange, fontSize: 11}}>{images.find(im => im.id === n.image)?.name ?? 'no picture: import one'}</Text>
                      </Pressable>
                      <View style={{height: ROW, flexDirection: 'row', gap: 3, paddingHorizontal: 6, alignItems: 'center'}}>
                        <MiniNum label="U" value={n.tiling[0]} onCommit={v => edit(m => { (m.nodes.find(x => x.id === n.id) as typeof n).tiling[0] = v; })} />
                        <MiniNum label="V" value={n.tiling[1]} onCommit={v => edit(m => { (m.nodes.find(x => x.id === n.id) as typeof n).tiling[1] = v; })} />
                      </View>
                    </>
                  ) : null}
                  {INPUTS[n.type].map(k => {
                    const v = (n as any)[k];
                    const linked = typeof v === 'string';
                    const scalarKey = k === 'factor' || k === 'roughness' || k === 'metallic';
                    return (
                      <View key={k} style={{height: ROW, flexDirection: 'row', alignItems: 'center', paddingLeft: 12, paddingRight: 6, gap: 4}}>
                        <Pressable accessibilityRole="button" accessibilityLabel={`Input ${LABELS[k]} of ${n.id}`} onPress={() => connect(n.id, k)}
                          style={{position: 'absolute', left: -7, top: ROW / 2 - 7, width: 14, height: 14, borderRadius: 7, borderWidth: 2, borderColor: linked ? T.cyan : st.armed ? T.cyan + '99' : T.border, backgroundColor: linked ? T.cyan : T.panel}} />
                        <Text style={{color: T.text2, fontSize: 11, flex: scalarKey && !linked ? 0 : 1, width: scalarKey && !linked ? 58 : undefined}}>{LABELS[k]}{linked ? ` ← ${v}` : ''}</Text>
                        {scalarKey && !linked ? <MiniNum label="" value={typeof v === 'number' ? v : 0.5} onCommit={val => edit(m => { (m.nodes.find(x => x.id === n.id) as any)[k] = Math.min(1, Math.max(0, val)); })} /> : null}
                      </View>
                    );
                  })}
                </View>
              );
            })}
          </View>
        </ScrollView>
      </ScrollView>
    </View>
  );
}
