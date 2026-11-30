// M1 evidence screen: native D3D12 viewport inside React Native Windows, with RN overlays above it.
// Launch with:  AnishapeStudio.exe --viewport-lab            (interactive)
//               AnishapeStudio.exe --viewport-lab --selftest (drives native commands, writes %TEMP%\anishape-m1-selftest.json, exits)
import React, {useEffect, useRef, useState} from 'react';
import {Pressable, ScrollView, Text, View} from 'react-native';
import AnishapeViewport from './native/AnishapeViewportNativeComponent';
import {
  AdapterInfo, ViewportEvent, ViewportTelemetry, command, getAdapters, getTelemetry, launchArgs, nativeAvailable, onViewportEvent, quitApp, testMinimizeRestore, writeReport,
} from './native/engine';
import {C} from './theme';

const ID = 'main';
const names: Record<number, string> = {0: 'none', 1: 'Box A', 2: 'Box B', 3: 'Box C'};
const sleep = (ms: number) => new Promise<void>(r => setTimeout(r, ms));

const Btn = ({label, onPress, active}: {label: string; onPress: () => void; active?: boolean}) => (
  <Pressable onPress={onPress} style={{paddingHorizontal: 10, height: 28, borderRadius: 7, justifyContent: 'center', borderWidth: 1,
    borderColor: active ? C.accent : C.line2, backgroundColor: active ? C.accent + '22' : '#0d111bdd'}}>
    <Text style={{color: active ? C.accent : C.text, fontSize: 12, fontWeight: '600'}}>{label}</Text>
  </Pressable>
);

export default function ViewportLab() {
  const [adapters, setAdapters] = useState<AdapterInfo[]>([]);
  const [t, setT] = useState<ViewportTelemetry | null>(null);
  const [log, setLog] = useState<string[]>([]);
  const [menu, setMenu] = useState(false);
  const [ortho, setOrtho] = useState(false);
  const [panelW, setPanelW] = useState(330);
  const waiters = useRef<((e: ViewportEvent) => void)[]>([]);
  const push = (s: string) => setLog(l => [s, ...l].slice(0, 6));

  useEffect(() => {
    getAdapters().then(setAdapters);
    const off = onViewportEvent((e: ViewportEvent) => {
      if (e.type === 'selection') { push(`selection -> ${names[e.id] ?? e.id}`); }
      else if (e.type === 'ready') { push(`viewport ready on ${e.adapter}`); }
      else if (e.type === 'deviceRecreated') { push('device recreated (recovered from device loss)'); }
      else if (e.type === 'error') { push(`error: ${e.message}`); }
      const w = waiters.current;
      waiters.current = [];
      w.forEach(f => f(e));
    });
    const i = setInterval(() => getTelemetry(ID).then(setT), 500);
    launchArgs().then(a => { if (a.includes('--selftest')) { runSelfTest(); } });
    return () => { off(); clearInterval(i); };
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, []);

  const nextEvent = (type: string, timeoutMs = 6000) =>
    new Promise<ViewportEvent | null>(resolve => {
      const timer = setTimeout(() => resolve(null), timeoutMs);
      const w = (e: ViewportEvent) => {
        if (e.type === type) { clearTimeout(timer); resolve(e); } else { waiters.current.push(w); }
      };
      waiters.current.push(w);
    });

  async function runSelfTest() {
    const checks: {name: string; pass: boolean; detail: string}[] = [];
    const ok = (name: string, pass: boolean, detail = '') => checks.push({name, pass, detail});
    const tel = async () => (await getTelemetry(ID)) as ViewportTelemetry;
    let tm = await tel();
    for (let i = 0; i < 40 && !(tm && tm.frames > 0); i++) { await sleep(250); tm = await tel(); }
    ok('native viewport renders its first frame', !!tm && tm.frames > 0, tm ? `frames=${tm.frames}` : 'no telemetry');
    ok('telemetry reports the real DXGI adapter', !!tm?.adapter && !/Basic Render/i.test(tm.adapter), tm?.adapter ?? '');
    const ad = await getAdapters();
    const sel = ad.find(a => a.selected);
    ok('selected adapter is hardware D3D12', !!sel && sel.d3d12 && !sel.software, sel?.name ?? 'none');
    const width0 = tm?.width ?? 0;

    for (const id of [1, 2, 3, 0]) {
      const p = nextEvent('selection');
      command(ID, {type: 'viewport.pickObject', id});
      const e = (await p) as any;
      ok(id ? `ray pick through object ${id} centre selects it` : 'ray pick on empty space selects nothing', e?.id === id, `got ${e?.id}`);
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

    setPanelW(120);  // RN layout change => native swap of render-target size through the Fabric layout callback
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

    const rec = nextEvent('deviceRecreated', 8000);
    command(ID, {type: 'debug.removeDevice'});
    const re = await rec;
    ok('device removal is detected and recovered', !!re);
    await sleep(800);
    command(ID, {type: 'camera.preset', preset: 'iso'});
    await sleep(900);
    const t5 = await tel();
    ok('rendering continues after device recovery', t5.deviceRecreations === 1 && t5.frames > f3, `recreations=${t5.deviceRecreations} frames=${t5.frames}`);

    const pass = checks.every(c => c.pass);
    await writeReport(JSON.stringify({pass, checks, telemetry: t5}, null, 2));
    quitApp();
  }

  if (!nativeAvailable) {
    return <View style={{flex: 1, backgroundColor: C.bg, padding: 24}}><Text style={{color: C.bad}}>AnishapeEngine native module not found.</Text></View>;
  }
  const cmd = (c: object) => command(ID, c)?.catch(e => push(`command failed: ${e?.message ?? e}`));
  const sel = t ? names[t.selected] ?? String(t.selected) : '-';

  return (
    <View style={{flex: 1, backgroundColor: C.bg}}>
      <View style={{height: 48, paddingLeft: 16, justifyContent: 'center'}}>
        <Text style={{color: C.text, fontSize: 13, fontWeight: '800', letterSpacing: 4}}>ANISHAPE · NATIVE VIEWPORT LAB (M1)</Text>
      </View>
      <View style={{flex: 1, flexDirection: 'row'}}>
        <View style={{flex: 1, margin: 8, borderRadius: 8, overflow: 'hidden'}}>
          <AnishapeViewport testID={ID} focusable style={{flex: 1}} />
          {/* React Native overlays composited above the native viewport */}
          <View style={{position: 'absolute', left: 10, top: 10, flexDirection: 'row', gap: 6}}>
            <Btn label="Menu ▾" active={menu} onPress={() => setMenu(m => !m)} />
            <Btn label="Iso" onPress={() => cmd({type: 'camera.preset', preset: 'iso'})} />
            <Btn label="Front" onPress={() => cmd({type: 'camera.preset', preset: 'front'})} />
            <Btn label="Top" onPress={() => cmd({type: 'camera.preset', preset: 'top'})} />
            <Btn label="Frame" onPress={() => cmd({type: 'viewport.frame'})} />
            <Btn label="Ortho" active={ortho} onPress={() => { setOrtho(!ortho); cmd({type: 'viewport.orthographic', on: !ortho}); }} />
          </View>
          {menu && (
            <View style={{position: 'absolute', left: 10, top: 44, width: 230, backgroundColor: C.panel2, borderRadius: 10, borderWidth: 1, borderColor: C.line2, padding: 6}}>
              {[['Select Box A', {type: 'viewport.select', id: 1}], ['Select Box B', {type: 'viewport.select', id: 2}], ['Clear selection', {type: 'viewport.select', id: 0}],
                ['Simulate device loss (test)', {type: 'debug.removeDevice'}]].map(([l, c]) => (
                <Pressable key={l as string} onPress={() => { cmd(c as object); setMenu(false); }} style={{height: 30, justifyContent: 'center', paddingHorizontal: 10}}>
                  <Text style={{color: C.text, fontSize: 12.5}}>{l as string}</Text>
                </Pressable>
              ))}
            </View>
          )}
        </View>
        <ScrollView style={{width: panelW, backgroundColor: C.panel, borderLeftWidth: 1, borderLeftColor: C.line}} contentContainerStyle={{padding: 14, gap: 6}}>
          <Text style={{color: C.dim, fontSize: 11, fontWeight: '700', letterSpacing: 1.4}}>NATIVE TELEMETRY</Text>
          {t ? (<>
            <Text style={{color: C.text, fontSize: 12.5}}>Adapter: {t.adapter}</Text>
            <Text style={{color: C.text, fontSize: 12.5}}>Render target: {t.width}×{t.height}</Text>
            <Text style={{color: C.text, fontSize: 12.5}}>Rendering: {t.fps.toFixed(1)} fps (only when something changes)</Text>
            <Text style={{color: C.text, fontSize: 12.5}}>CPU frame {t.cpuFrameMs.toFixed(2)} ms · GPU frame {t.gpuFrameMs.toFixed(3)} ms</Text>
            <Text style={{color: C.text, fontSize: 12.5}}>VRAM {t.vramUsedMB} / {t.vramBudgetMB} MB (process budget)</Text>
            <Text style={{color: C.text, fontSize: 12.5}}>Frames {t.frames} · device recreations {t.deviceRecreations}</Text>
            <Text style={{color: C.accent, fontSize: 12.5}}>Selected: {sel}</Text>
          </>) : <Text style={{color: C.faint, fontSize: 12}}>waiting for the native viewport…</Text>}
          <Text style={{color: C.dim, fontSize: 11, fontWeight: '700', letterSpacing: 1.4, marginTop: 10}}>DXGI ADAPTERS</Text>
          {adapters.map(a => (
            <Text key={a.luid} style={{color: a.selected ? C.good : C.dim, fontSize: 12}}>
              {a.selected ? '● ' : '○ '}{a.name}{a.software ? ' (software, not used)' : ''} · {a.dedicatedVramMB} MB · SM {a.maxShaderModel} · drv {a.driver}
            </Text>
          ))}
          <Text style={{color: C.dim, fontSize: 11, fontWeight: '700', letterSpacing: 1.4, marginTop: 10}}>EVENTS</Text>
          {log.map((l, i) => <Text key={i} style={{color: C.faint, fontSize: 11.5}}>{l}</Text>)}
          <Text style={{color: C.faint, fontSize: 11, marginTop: 10}}>Left click select · middle-drag orbit · Shift+middle-drag pan · right-drag pan · wheel zoom · F frame</Text>
        </ScrollView>
      </View>
    </View>
  );
}
