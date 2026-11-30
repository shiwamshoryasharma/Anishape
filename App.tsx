import React, {useEffect, useRef, useState} from 'react';
import {Animated, Easing, Pressable, ScrollView, Text, TextInput, View} from 'react-native';
import {C} from './src/theme';
import {NodeT, connect, localJoint, send, setSim, useEngine} from './src/engine';
import {Btn, Chip, Icon, NumField, Pulse, Row, Section, Segmented, Slider} from './src/ui';

const TABS = ['Model', 'Assembly', 'Simulate', 'Textures', 'Files'] as const;
type Tab = (typeof TABS)[number];

const upd = (id: number, p: object) => send({t: 'update', id, ...p});
const swatches: [number, number, number][] = [
  [0.62, 0.7, 0.86], [0.3, 0.65, 0.95], [0.95, 0.55, 0.3], [0.35, 0.88, 0.62], [0.9, 0.35, 0.45],
  [0.75, 0.55, 0.95], [0.92, 0.92, 0.94], [0.18, 0.2, 0.26], [0.98, 0.82, 0.3], [0.2, 0.7, 0.72],
];
const hex = (c: number[]) => '#' + c.map(v => Math.round(Math.min(1, Math.max(0, v)) * 255).toString(16).padStart(2, '0')).join('');
const Sep = () => <View style={{width: 1, height: 24, backgroundColor: C.line2, marginHorizontal: 4}} />;

// ---------------- Splash (VFX) ----------------
function Splash({done}: {done: boolean}) {
  const spin = useRef(new Animated.Value(0)).current;
  const pulse = useRef(new Animated.Value(0)).current;
  const fade = useRef(new Animated.Value(1)).current;
  const bar = useRef(new Animated.Value(0)).current;
  const [gone, setGone] = useState(false);
  useEffect(() => {
    const loops = [
      Animated.loop(Animated.timing(spin, {toValue: 1, duration: 6000, easing: Easing.linear, useNativeDriver: true})),
      Animated.loop(Animated.timing(pulse, {toValue: 1, duration: 2200, easing: Easing.out(Easing.cubic), useNativeDriver: true})),
      Animated.loop(Animated.timing(bar, {toValue: 1, duration: 1400, easing: Easing.inOut(Easing.quad), useNativeDriver: true})),
    ];
    loops.forEach(l => l.start());
    return () => loops.forEach(l => l.stop());
  }, [spin, pulse, bar]);
  useEffect(() => {
    if (done) {
      Animated.timing(fade, {toValue: 0, duration: 650, easing: Easing.inOut(Easing.cubic), useNativeDriver: true}).start(() => setGone(true));
    }
  }, [done, fade]);
  if (gone) { return null; }
  const rot = (k: number) => spin.interpolate({inputRange: [0, 1], outputRange: [`${k}deg`, `${k + 360}deg`]});
  return (
    <Animated.View pointerEvents={done ? 'none' : 'auto'} style={{position: 'absolute', left: 0, right: 0, top: 0, bottom: 0, backgroundColor: C.bg, alignItems: 'center', justifyContent: 'center', opacity: fade}}>
      <View style={{width: 220, height: 220, alignItems: 'center', justifyContent: 'center'}}>
        <Animated.View style={{position: 'absolute', width: 200, height: 200, borderRadius: 100, borderWidth: 1.5, borderColor: C.accent,
          opacity: pulse.interpolate({inputRange: [0, 1], outputRange: [0.6, 0]}), transform: [{scale: pulse.interpolate({inputRange: [0, 1], outputRange: [0.4, 1.3]})}]}} />
        {[0, 30, 60].map((k, i) => (
          <Animated.View key={k} style={{position: 'absolute', width: 110 - i * 12, height: 110 - i * 12, borderRadius: 14, borderWidth: 2,
            borderColor: i === 0 ? C.accent : i === 1 ? C.accent2 : '#ffffff55', transform: [{rotate: rot(k * (i % 2 ? -1 : 1))}]}} />
        ))}
        <View style={{width: 18, height: 18, borderRadius: 9, backgroundColor: C.accent, boxShadow: `0 0 30px ${C.accent}`} as any} />
      </View>
      <Text style={{color: C.text, fontSize: 30, fontWeight: '200', letterSpacing: 14, marginTop: 6}}>ANISHAPE</Text>
      <Text style={{color: C.dim, fontSize: 12, letterSpacing: 3, marginTop: 8}}>FROM GEOMETRY TO SIMULATION</Text>
      <View style={{width: 220, height: 3, borderRadius: 2, backgroundColor: C.line, marginTop: 28, overflow: 'hidden'}}>
        <Animated.View style={{width: 90, height: 3, backgroundColor: C.accent, transform: [{translateX: bar.interpolate({inputRange: [0, 1], outputRange: [-90, 220]})}]}} />
      </View>
      <Text style={{color: C.faint, fontSize: 11, marginTop: 14}}>Initialising GPU pipeline…</Text>
    </Animated.View>
  );
}

// ---------------- Title bar ----------------
function TitleBar() {
  const s = useEngine();
  const sweep = useRef(new Animated.Value(0)).current;
  useEffect(() => {
    const a = Animated.loop(Animated.timing(sweep, {toValue: 1, duration: 4200, easing: Easing.inOut(Easing.quad), useNativeDriver: true}));
    a.start();
    return () => a.stop();
  }, [sweep]);
  const name = s.project ? s.project.split(/[\\/]/).pop() : 'Untitled';
  return (
    <View style={{height: 48, flexDirection: 'row', alignItems: 'center', paddingLeft: 16, paddingRight: 160, backgroundColor: C.bg, gap: 10}}>
      <View style={{width: 22, height: 22, alignItems: 'center', justifyContent: 'center'}}>
        <View style={{position: 'absolute', width: 16, height: 16, borderRadius: 4, borderWidth: 2, borderColor: C.accent, transform: [{rotate: '45deg'}]}} />
        <View style={{width: 6, height: 6, borderRadius: 3, backgroundColor: C.accent2}} />
      </View>
      <Text style={{color: C.text, fontSize: 13, fontWeight: '800', letterSpacing: 4}}>ANISHAPE</Text>
      <Chip text="ALPHA" color={C.accent2} />
      <View style={{flex: 1, alignItems: 'center'}}>
        <Text style={{color: C.dim, fontSize: 12}}>{name}</Text>
      </View>
      <Row gap={8}>
        {s.hello?.gpu ? <Chip text={String(s.hello.gpu.name).replace('NVIDIA GeForce ', '')} color={C.good} /> : null}
        <Chip text={s.stats.active ? `${Math.round(s.stats.fps)} FPS` : 'IDLE'} color={s.stats.fps >= 60 || !s.stats.active ? C.accent : C.warn} />
      </Row>
      <View pointerEvents="none" style={{position: 'absolute', left: 0, right: 0, bottom: 0, height: 1, backgroundColor: C.line, overflow: 'hidden'}}>
        <Animated.View style={{width: 260, height: 1, backgroundColor: C.accent, opacity: 0.9, transform: [{translateX: sweep.interpolate({inputRange: [0, 1], outputRange: [-260, 1600]})}]}} />
      </View>
    </View>
  );
}

// ---------------- Ribbon ----------------
function Ribbon({tab, setTab}: {tab: Tab; setTab: (t: Tab) => void}) {
  const s = useEngine();
  const sel = s.nodes.find(n => n.id === s.selected);
  const slide = useRef(new Animated.Value(0)).current;
  useEffect(() => {
    slide.setValue(0);
    Animated.timing(slide, {toValue: 1, duration: 260, easing: Easing.out(Easing.cubic), useNativeDriver: true}).start();
  }, [tab, slide]);
  const joint = (k: string) => sel && upd(sel.id, {joint: {...sel.joint, kind: k}});
  return (
    <View style={{backgroundColor: C.panel, borderBottomWidth: 1, borderBottomColor: C.line}}>
      <View style={{flexDirection: 'row', paddingHorizontal: 12, paddingTop: 8, gap: 4}}>
        {TABS.map(t => (
          <Pressable key={t} onPress={() => setTab(t)} style={{paddingHorizontal: 16, height: 30, justifyContent: 'center'}}>
            <Text style={{color: t === tab ? C.text : C.dim, fontSize: 12.5, fontWeight: '700'}}>{t}</Text>
            {t === tab ? <View style={{position: 'absolute', left: 12, right: 12, bottom: 0, height: 2, borderRadius: 1, backgroundColor: C.accent, boxShadow: `0 0 10px ${C.accent}`} as any} /> : null}
          </Pressable>
        ))}
        <View style={{flex: 1}} />
        <Row>
          <Btn compact label="Iso" onPress={() => send({t: 'camera', preset: 'iso'})} />
          <Btn compact label="Front" onPress={() => send({t: 'camera', preset: 'front'})} />
          <Btn compact label="Top" onPress={() => send({t: 'camera', preset: 'top'})} />
          <Btn compact label="Right" onPress={() => send({t: 'camera', preset: 'right'})} />
          <Btn compact label="Frame" onPress={() => send({t: 'camera', preset: 'frame'})} />
        </Row>
      </View>
      <Animated.View style={{flexDirection: 'row', gap: 8, padding: 12, height: 58, alignItems: 'center', opacity: slide, transform: [{translateY: slide.interpolate({inputRange: [0, 1], outputRange: [6, 0]})}]}}>
        {tab === 'Model' && (<>
          <Btn icon={''} label="Box" onPress={() => send({t: 'add', kind: 'box'})} />
          <Btn icon={''} label="Cylinder" onPress={() => send({t: 'add', kind: 'cylinder'})} />
          <Btn icon={''} label="Sphere" onPress={() => send({t: 'add', kind: 'sphere'})} />
          <Btn icon={''} label="Frame" onPress={() => send({t: 'add', kind: 'empty'})} />
          <Sep />
          <Btn icon={''} label="Duplicate" disabled={!sel} onPress={() => send({t: 'duplicate'})} />
          <Btn icon={''} label="Delete" tone={C.bad} disabled={!sel} onPress={() => send({t: 'delete'})} />
        </>)}
        {tab === 'Assembly' && (<>
          <Btn icon={''} label="Add child link" disabled={!sel} onPress={() => send({t: 'add', kind: 'box', parent: sel?.id})} />
          <Sep />
          {['fixed', 'revolute', 'continuous', 'prismatic'].map(k => (
            <Btn key={k} label={k} disabled={!sel} active={sel?.joint.kind === k} onPress={() => joint(k)} />
          ))}
          <Sep />
          <Btn icon={''} label="Export URDF" onPress={() => send({t: 'export', fmt: 'urdf'})} />
        </>)}
        {tab === 'Simulate' && (<>
          <Btn icon={s.sim ? '' : ''} label={s.sim ? 'Pause' : 'Play joint demo'} active={s.sim} tone={C.good} onPress={() => setSim(!s.sim)} />
          <Btn icon={''} label="Reset pose" onPress={() => { setSim(false); s.nodes.forEach(n => n.joint.kind !== 'fixed' && localJoint(n.id, 0)); }} />
          <Text style={{color: C.faint, fontSize: 12, marginLeft: 8}}>Drive joints from scripts over the local API (see right panel)</Text>
        </>)}
        {tab === 'Textures' && (<>
          {swatches.map((c, i) => (
            <Pressable key={i} disabled={!sel} onPress={() => sel && upd(sel.id, {color: c})}
              style={{width: 28, height: 28, borderRadius: 8, backgroundColor: hex(c), borderWidth: 2, borderColor: sel && hex(sel.color) === hex(c) ? '#fff' : 'transparent', opacity: sel ? 1 : 0.4}} />
          ))}
        </>)}
        {tab === 'Files' && (<>
          <Btn icon={''} label="New" onPress={() => send({t: 'new'})} />
          <Btn icon={''} label="Open .anishape" onPress={() => send({t: 'open'})} />
          <Btn icon={''} label="Save" onPress={() => send({t: 'save'})} />
          <Btn icon={''} label="Save as" onPress={() => send({t: 'saveas'})} />
          <Sep />
          <Btn icon={''} label="Import…" tone={C.accent2} onPress={() => send({t: 'import'})} />
        </>)}
      </Animated.View>
    </View>
  );
}

// ---------------- Outliner ----------------
function Outliner() {
  const s = useEngine();
  const depth = (n: NodeT) => { let d = 0; let p = n.parent; while (p != null && d < 20) { d++; p = s.nodes.find(x => x.id === p)?.parent ?? null; } return d; };
  const order: NodeT[] = [];
  const walk = (parent: number | null) => s.nodes.filter(n => n.parent === parent).forEach(n => { order.push(n); walk(n.id); });
  walk(null);
  const gl = (g: string) => (g === 'box' ? '' : g === 'sphere' ? '' : g === 'cylinder' ? '' : g === 'mesh' ? '' : '');
  return (
    <View style={{width: 250, backgroundColor: C.panel, borderRightWidth: 1, borderRightColor: C.line}}>
      <View style={{flexDirection: 'row', alignItems: 'center', padding: 14, paddingBottom: 8}}>
        <Text style={{color: C.dim, fontSize: 11, fontWeight: '700', letterSpacing: 1.4, flex: 1}}>OUTLINER</Text>
        <Chip text={`${s.nodes.length} links`} />
      </View>
      <ScrollView style={{flex: 1}} contentContainerStyle={{paddingHorizontal: 8, paddingBottom: 10}}>
        {order.length === 0 && <Text style={{color: C.faint, fontSize: 12, padding: 10}}>Empty scene. Add a shape from the Model tab or import a file.</Text>}
        {order.map(n => (
          <Pressable key={n.id} onPress={() => send({t: 'select', id: n.id})}
            style={{flexDirection: 'row', alignItems: 'center', height: 32, paddingLeft: 8 + depth(n) * 16, paddingRight: 8, borderRadius: 8, gap: 8,
              backgroundColor: s.selected === n.id ? C.accent + '1c' : 'transparent', borderWidth: 1, borderColor: s.selected === n.id ? C.accent + '66' : 'transparent'}}>
            <Icon g={gl(n.geom)} size={13} color={s.selected === n.id ? C.accent : C.dim} />
            <Text numberOfLines={1} style={{flex: 1, color: s.selected === n.id ? C.text : C.dim, fontSize: 12.5}}>{n.name}</Text>
            {n.joint.kind !== 'fixed' && n.parent != null ? <Chip text={n.joint.kind.slice(0, 3).toUpperCase()} color={C.accent2} /> : null}
            <View style={{width: 8, height: 8, borderRadius: 4, backgroundColor: hex(n.color)}} />
          </Pressable>
        ))}
      </ScrollView>
    </View>
  );
}

// ---------------- Viewport slot (the native GPU window is placed over this) ----------------
function ViewportSlot() {
  const ref = useRef<View>(null);
  const s = useEngine();
  const report = () => ref.current?.measureInWindow((x, y, w, h) => send({t: 'viewport', x, y, w, h}));
  useEffect(() => { const i = setInterval(report, 500); return () => clearInterval(i); }, []);
  return (
    <View ref={ref} onLayout={report} style={{flex: 1, margin: 10, borderRadius: 10, backgroundColor: '#05070c', borderWidth: 1, borderColor: C.line, alignItems: 'center', justifyContent: 'center'}}>
      <Text style={{color: C.faint, fontSize: 12}}>{s.connected ? 'Starting GPU viewport…' : 'Connecting to engine…'}</Text>
    </View>
  );
}

// ---------------- Inspector ----------------
const V3Row = ({label, v, onSet}: {label: string; v: number[]; onSet: (v: number[]) => void}) => (
  <View style={{gap: 4}}>
    <Text style={{color: C.faint, fontSize: 11}}>{label}</Text>
    <Row>
      {['X', 'Y', 'Z'].map((ax, i) => (
        <NumField key={ax} label={ax} color={[C.x, C.y, C.z][i]} value={v[i]} onCommit={n => { const c = [...v]; c[i] = n; onSet(c); }} />
      ))}
    </Row>
  </View>
);

function NameInput({value, onCommit}: {value: string; onCommit: (v: string) => void}) {
  const [t, setT] = useState(value);
  useEffect(() => setT(value), [value]);
  return <TextInput value={t} onChangeText={setT} onBlur={() => onCommit(t)} onSubmitEditing={() => onCommit(t)}
    style={{height: 32, borderRadius: 8, borderWidth: 1, borderColor: C.line, backgroundColor: '#ffffff08', color: C.text, paddingHorizontal: 10, paddingVertical: 0, fontSize: 13}} />;
}

const Param = ({label, children}: {label: string; children: React.ReactNode}) => (
  <Row gap={8}><Text style={{width: 62, color: C.dim, fontSize: 11}}>{label}</Text><View style={{flex: 1}}>{children}</View></Row>
);

function Inspector({tab}: {tab: Tab}) {
  const s = useEngine();
  const n = s.nodes.find(x => x.id === s.selected);
  const body = () => {
    if (tab === 'Files') { return <FilesPanel />; }
    if (tab === 'Simulate') { return <SimPanel />; }
    if (!n) {
      return <Text style={{color: C.faint, fontSize: 12.5, lineHeight: 19}}>Select a link in the viewport or outliner to edit it.{'\n\n'}Viewport: drag = orbit, Shift/right/middle-drag = pan, wheel = zoom, F = frame, Del = delete.</Text>;
    }
    return (<>
      <Section title="Link">
        <NameInput value={n.name} onCommit={v => upd(n.id, {name: v})} />
        <Row><Chip text={n.geom} color={C.accent} />{n.tris ? <Chip text={`${n.tris.toLocaleString()} tris`} /> : null}</Row>
      </Section>
      {tab === 'Model' && (<>
        <Section title="Transform">
          <V3Row label="Position (m)" v={n.pos} onSet={v => upd(n.id, {pos: v})} />
          <V3Row label="Rotation (deg, roll / pitch / yaw)" v={n.rot} onSet={v => upd(n.id, {rot: v})} />
          <V3Row label={n.geom === 'box' ? 'Size (m)' : 'Scale'} v={n.scale} onSet={v => upd(n.id, {scale: v})} />
        </Section>
        <Section title="Material">
          <Row gap={10}><View style={{width: 22, height: 22, borderRadius: 6, backgroundColor: hex(n.color)}} /><Text style={{color: C.dim, fontSize: 12}}>{hex(n.color)}</Text></Row>
          {['R', 'G', 'B'].map((k, i) => (
            <Param key={k} label={k}><Slider value={n.color[i]} min={0} max={1} color={[C.x, C.y, C.z][i]} onChange={v => { const c = [...n.color]; c[i] = v; upd(n.id, {color: c}); }} /></Param>
          ))}
          <Param label="Roughness"><Slider value={n.rough} min={0} max={1} onChange={v => upd(n.id, {rough: v})} /></Param>
          <Param label="Metallic"><Slider value={n.metal} min={0} max={1} color={C.accent2} onChange={v => upd(n.id, {metal: v})} /></Param>
        </Section>
      </>)}
      {tab === 'Textures' && (
        <Section title="Material">
          <Param label="Roughness"><Slider value={n.rough} min={0} max={1} onChange={v => upd(n.id, {rough: v})} /></Param>
          <Param label="Metallic"><Slider value={n.metal} min={0} max={1} color={C.accent2} onChange={v => upd(n.id, {metal: v})} /></Param>
          <Text style={{color: C.faint, fontSize: 11.5, lineHeight: 17}}>Colour and PBR parameters work today. Image textures and a procedural texture graph are planned for a later alpha.</Text>
        </Section>
      )}
      {tab === 'Assembly' && <JointPanel n={n} />}
    </>);
  };
  return (
    <View style={{width: 320, backgroundColor: C.panel, borderLeftWidth: 1, borderLeftColor: C.line}}>
      <ScrollView contentContainerStyle={{padding: 14}}>{body()}</ScrollView>
    </View>
  );
}

function JointPanel({n}: {n: NodeT}) {
  const s = useEngine();
  const j = n.joint;
  const setJ = (p: object) => upd(n.id, {joint: {...j, ...p}});
  const moving = j.kind !== 'fixed' && n.parent != null;
  const cands = s.nodes.filter(x => x.id !== n.id);
  return (<>
    <Section title="Hierarchy">
      <Text style={{color: C.faint, fontSize: 11}}>Parent link</Text>
      <ScrollView horizontal showsHorizontalScrollIndicator={false} contentContainerStyle={{gap: 6}}>
        <Btn compact label="none (root)" active={n.parent == null} onPress={() => upd(n.id, {parent: null})} />
        {cands.map(c => <Btn key={c.id} compact label={c.name} active={n.parent === c.id} onPress={() => upd(n.id, {parent: c.id})} />)}
      </ScrollView>
    </Section>
    <Section title="Joint">
      <Segmented options={['fixed', 'revolute', 'continuous', 'prismatic']} value={j.kind} onChange={k => setJ({kind: k})} />
      {moving && (<>
        <V3Row label="Axis" v={j.axis} onSet={v => setJ({axis: v})} />
        {j.kind !== 'continuous' && (<Row><NumField label="min" value={j.lower} onCommit={v => setJ({lower: v})} /><NumField label="max" value={j.upper} onCommit={v => setJ({upper: v})} /></Row>)}
        <Text style={{color: C.faint, fontSize: 11}}>Pose · {j.value.toFixed(3)} {j.kind === 'prismatic' ? 'm' : 'rad'}</Text>
        <Slider value={j.value} min={j.kind === 'continuous' ? -6.283 : j.lower} max={j.kind === 'continuous' ? 6.283 : j.upper} color={C.accent2} onChange={v => localJoint(n.id, v)} />
      </>)}
      {!moving && <Text style={{color: C.faint, fontSize: 11.5}}>{n.parent == null ? 'Root links have no joint.' : 'Fixed joint: link is rigidly attached to its parent.'}</Text>}
    </Section>
    <Section title="Dynamics">
      <Row><NumField label="kg" value={n.mass} onCommit={v => upd(n.id, {mass: v})} /></Row>
      <Text style={{color: C.faint, fontSize: 11}}>Mass is exported as the URDF inertial; inertia is derived from the link bounds.</Text>
    </Section>
  </>);
}

function SimPanel() {
  const s = useEngine();
  const movers = s.nodes.filter(n => n.parent != null && n.joint.kind !== 'fixed');
  const [cap, setCap] = useState('120');
  const [msaa, setMsaa] = useState('4x');
  const [vfx, setVfx] = useState('On');
  return (<>
    <Section title="Joints">
      {movers.length === 0 && <Text style={{color: C.faint, fontSize: 12}}>No movable joints. Add child links in the Assembly tab.</Text>}
      {movers.map(n => (
        <View key={n.id} style={{gap: 2}}>
          <Row><Text style={{color: C.text, fontSize: 12, flex: 1}}>{n.name}</Text><Text style={{color: C.dim, fontSize: 11}}>{n.joint.value.toFixed(2)}</Text></Row>
          <Slider value={n.joint.value} min={n.joint.kind === 'continuous' ? -6.283 : n.joint.lower} max={n.joint.kind === 'continuous' ? 6.283 : n.joint.upper} onChange={v => localJoint(n.id, v)} color={C.accent2} />
        </View>
      ))}
    </Section>
    <Section title="Script / API">
      <Text style={{color: C.dim, fontSize: 11.5, lineHeight: 17}}>Drive the robot from any language over a local WebSocket:</Text>
      <View style={{backgroundColor: '#05070c', borderRadius: 8, padding: 10, borderWidth: 1, borderColor: C.line}}>
        <Text style={{color: C.accent, fontSize: 11.5}}>{s.hello?.api ?? 'ws://127.0.0.1:9477'}</Text>
        <Text style={{color: C.dim, fontSize: 11, marginTop: 6}}>{'{"t":"joints","values":{"link1":0.8,"link2":-0.4}}'}</Text>
      </View>
      <Text style={{color: C.faint, fontSize: 11}}>Physics solvers (rigid bodies, contacts, CUDA) arrive in the next parts; this alpha does forward kinematics.</Text>
    </Section>
    <Section title="Performance">
      <Text style={{color: C.faint, fontSize: 11}}>Frame cap (fps)</Text>
      <Segmented options={['60', '120', '240', 'Max']} value={cap} onChange={v => { setCap(v); send({t: 'settings', fps_cap: v === 'Max' ? 1000 : Number(v)}); }} />
      <Text style={{color: C.faint, fontSize: 11}}>Anti-aliasing (auto-lowered under load)</Text>
      <Segmented options={['1x', '2x', '4x']} value={msaa} onChange={v => { setMsaa(v); send({t: 'settings', msaa: parseInt(v, 10)}); }} />
      <Text style={{color: C.faint, fontSize: 11}}>Background VFX while idle (24 fps)</Text>
      <Segmented options={['On', 'Off']} value={vfx} onChange={v => { setVfx(v); send({t: 'settings', vfx: v === 'On'}); }} />
    </Section>
  </>);
}

const FORMATS: {ext: string; name: string; ok: boolean}[] = [
  {ext: 'anishape', name: 'Anishape project', ok: true},
  {ext: 'urdf', name: 'URDF robot', ok: true},
  {ext: 'stl', name: 'STL mesh', ok: true},
  {ext: 'obj', name: 'Wavefront OBJ', ok: true},
  {ext: 'glb', name: 'glTF / GLB', ok: true},
  {ext: 'dae', name: 'Collada DAE', ok: true},
  {ext: 'usda', name: 'USD (text .usda)', ok: true},
  {ext: 'step', name: 'STEP', ok: false},
  {ext: 'fbx', name: 'FBX', ok: false},
];
function FilesPanel() {
  return (
    <Section title="Formats">
      {FORMATS.map(f => (
        <View key={f.ext} style={{flexDirection: 'row', alignItems: 'center', gap: 8, padding: 8, borderRadius: 9, backgroundColor: '#ffffff06', borderWidth: 1, borderColor: C.line}}>
          <View style={{flex: 1}}>
            <Text style={{color: C.text, fontSize: 12.5, fontWeight: '600'}}>.{f.ext}</Text>
            <Text style={{color: C.faint, fontSize: 11}}>{f.name}</Text>
          </View>
          {f.ok ? <Chip text="IMPORT" color={C.good} /> : <Chip text="PLANNED" color={C.warn} />}
          {f.ok ? <Btn compact label="Export" onPress={() => send({t: 'export', fmt: f.ext})} /> : null}
        </View>
      ))}
      <Text style={{color: C.faint, fontSize: 11, lineHeight: 16}}>Binary USD (.usdc/.usdz), STEP and FBX need dedicated kernels and are on the roadmap.</Text>
    </Section>
  );
}

// ---------------- Status bar ----------------
function StatusBar() {
  const s = useEngine();
  const g = s.hello?.gpu;
  const cu = s.hello?.cuda;
  return (
    <View style={{height: 28, flexDirection: 'row', alignItems: 'center', paddingHorizontal: 14, gap: 14, backgroundColor: C.panel, borderTopWidth: 1, borderTopColor: C.line}}>
      <Row gap={7}><Pulse color={s.connected ? C.good : C.bad} /><Text style={{color: C.dim, fontSize: 11.5}}>{s.connected ? 'Engine online' : 'Engine offline'}</Text></Row>
      <Text style={{color: C.dim, fontSize: 11.5}}>GPU: <Text style={{color: C.text}}>{g ? `${g.name} · ${g.backend}` : '—'}</Text></Text>
      <Text style={{color: C.dim, fontSize: 11.5}}>CUDA: <Text style={{color: cu?.available ? C.good : C.faint}}>{cu?.available ? `sm_${String(cu.sm).replace('.', '')} · ${Math.round(cu.vram_mb / 1024)} GB` : 'n/a'}</Text></Text>
      <View style={{flex: 1}} />
      <Text style={{color: C.dim, fontSize: 11.5}}>MSAA {s.stats.msaa}x</Text>
      <Text style={{color: C.dim, fontSize: 11.5}}>Engine RAM {s.stats.ram_mb} MB</Text>
      <Text style={{color: C.dim, fontSize: 11.5}}>v{s.hello?.version ?? '0.1.0'}</Text>
    </View>
  );
}

function Toast() {
  const s = useEngine();
  const v = useRef(new Animated.Value(0)).current;
  const [shown, setShown] = useState<typeof s.toast>(null);
  useEffect(() => {
    if (!s.toast) { return; }
    setShown(s.toast);
    v.setValue(0);
    Animated.sequence([
      Animated.timing(v, {toValue: 1, duration: 260, easing: Easing.out(Easing.back(1.4)), useNativeDriver: true}),
      Animated.delay(3200),
      Animated.timing(v, {toValue: 0, duration: 300, useNativeDriver: true}),
    ]).start();
  }, [s.toast, v]);
  if (!shown) { return null; }
  const col = shown.ok ? C.good : C.bad;
  return (
    <Animated.View pointerEvents="none" style={{position: 'absolute', bottom: 44, alignSelf: 'center', maxWidth: 640, opacity: v, transform: [{translateY: v.interpolate({inputRange: [0, 1], outputRange: [20, 0]})}],
      backgroundColor: C.panel2, borderRadius: 12, borderWidth: 1, borderColor: col + '88', paddingHorizontal: 16, paddingVertical: 10, boxShadow: `0 8px 30px ${col}33`} as any}>
      <Text style={{color: C.text, fontSize: 12.5}}>{shown.msg}</Text>
    </Animated.View>
  );
}

export default function App() {
  const [tab, setTab] = useState<Tab>('Model');
  const s = useEngine();
  const [minDone, setMinDone] = useState(false);
  useEffect(() => { connect(); const t = setTimeout(() => setMinDone(true), 1800); return () => clearTimeout(t); }, []);
  return (
    <View style={{flex: 1, backgroundColor: C.bg}}>
      <TitleBar />
      <Ribbon tab={tab} setTab={setTab} />
      <View style={{flex: 1, flexDirection: 'row'}}>
        <Outliner />
        <ViewportSlot />
        <Inspector tab={tab} />
      </View>
      <StatusBar />
      <Toast />
      <Splash done={minDone && s.ready} />
    </View>
  );
}
