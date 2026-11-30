// Client for the native engine (ws://127.0.0.1:9477). Holds the UI-side mirror of the scene.
import {useSyncExternalStore} from 'react';

export type V3 = [number, number, number];
export type Joint = {kind: string; axis: V3; lower: number; upper: number; value: number};
export type NodeT = {
  id: number; name: string; parent: number | null; geom: string;
  pos: V3; rot: V3; scale: V3; color: V3; rough: number; metal: number; mass: number; joint: Joint; tris: number;
};
export type State = {
  connected: boolean;
  ready: boolean;
  hello: any;
  nodes: NodeT[];
  selected: number | null;
  project: string | null;
  stats: {fps: number; msaa: number; ram_mb: number; active: boolean};
  toast: {id: number; ok: boolean; msg: string} | null;
  sim: boolean;
};

let state: State = {
  connected: false, ready: false, hello: null, nodes: [], selected: null, project: null,
  stats: {fps: 0, msaa: 4, ram_mb: 0, active: false}, toast: null, sim: false,
};
const subs = new Set<() => void>();
const set = (p: Partial<State>) => { state = {...state, ...p}; subs.forEach(f => f()); };
export const useEngine = (): State =>
  useSyncExternalStore(f => { subs.add(f); return () => { subs.delete(f); }; }, () => state);

let ws: WebSocket | null = null;
let toastId = 0;
export const send = (m: object) => { if (ws && ws.readyState === 1) { ws.send(JSON.stringify(m)); } };

export function setSim(on: boolean) { set({sim: on}); send({t: 'sim', on}); }
export function localJoint(id: number, value: number) {
  set({nodes: state.nodes.map(n => (n.id === id ? {...n, joint: {...n.joint, value}} : n))});
  send({t: 'joint', id, value});
}

export function connect() {
  const open = () => {
    ws = new WebSocket('ws://127.0.0.1:9477');
    ws.onopen = () => set({connected: true});
    ws.onclose = () => { set({connected: false}); setTimeout(open, 700); };
    ws.onerror = () => {};
    ws.onmessage = e => {
      let m: any;
      try { m = JSON.parse(String(e.data)); } catch { return; }
      switch (m.t) {
        case 'hello': set({hello: m}); break;
        case 'scene': set({nodes: m.nodes, selected: m.selected, project: m.project, ready: true}); break;
        case 'stats': set({stats: m}); break;
        case 'toast': set({toast: {id: ++toastId, ok: m.ok, msg: m.msg}}); break;
        case 'joint_values': {
          const map = new Map<number, number>(m.values);
          set({nodes: state.nodes.map(n => (map.has(n.id) ? {...n, joint: {...n.joint, value: map.get(n.id)!}} : n))});
          break;
        }
      }
    };
  };
  open();
}
