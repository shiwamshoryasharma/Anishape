// Pure feature-history helpers (no React): lifting a bare extrude into a part and the starting values for new features.
import type {ExtrudeFeature, Feature, PartFeature, Step} from '../native/engine';

const clone = <X,>(x: X): X => JSON.parse(JSON.stringify(x));

/** A bare {type:'extrude'} is the one-feature special case of a part: lift it into a history so it can be extended. */
export function toPart(f: Feature): PartFeature {
  if (f.type === 'part') { return clone(f); }
  const e = f as ExtrudeFeature;
  return {type: 'part', features: [{type: 'sketch', id: 'sketch1', ...clone(e.sketch)}, {type: 'extrude', sketch: 'sketch1', depth: e.depth, symmetric: e.symmetric}]};
}

export type StepKind = 'sketch' | 'boss' | 'cut' | 'revolve' | 'fillet' | 'chamfer' | 'boolean';
export const STEP_LABEL: Record<StepKind, string> = {sketch: 'Sketch', boss: 'Boss', cut: 'Cut', revolve: 'Revolve', fillet: 'Fillet', chamfer: 'Chamfer', boolean: 'Boolean'};

const newId = (f: PartFeature) => { let n = 1; while (f.features.some(s => s.type === 'sketch' && s.id === 'sketch' + n)) { n++; } return 'sketch' + n; };

/** Starting values for a new step, placed from the part's real bounds (metres) so the first result is visible and valid; the user then edits the numbers. */
export function makeSteps(kind: StepKind, f: PartFeature, bmin: number[], bmax: number[]): Step[] {
  const cx = (bmin[0] + bmax[0]) / 2, cy = (bmin[1] + bmax[1]) / 2, w = bmax[0] - bmin[0], d = bmax[1] - bmin[1], h = bmax[2] - bmin[2];
  const id = newId(f);
  const small = Math.max(1e-3, Math.min(w, d) / 4);
  switch (kind) {
    case 'sketch': return [{type: 'sketch', id, plane: 'XY', offset: bmax[2], profiles: [{kind: 'circle', cx, cy, r: small}]}];
    case 'boss': return [{type: 'sketch', id, plane: 'XY', offset: bmax[2], profiles: [{kind: 'circle', cx, cy, r: small}]}, {type: 'extrude', sketch: id, depth: Math.max(1e-3, h / 2), mode: 'add'}];
    case 'cut': return [{type: 'sketch', id, plane: 'XY', offset: bmax[2], profiles: [{kind: 'circle', cx, cy, r: small}]}, {type: 'extrude', sketch: id, mode: 'cut', through: true}];
    case 'revolve': return [{type: 'sketch', id, plane: 'XZ', offset: cy, profiles: [{kind: 'rect', x: bmax[0], y: bmin[2], w: Math.max(1e-3, w / 8), h}]}, {type: 'revolve', sketch: id, angle: 360, axis: 'v', axisOffset: cx, mode: 'add'}];
    case 'fillet': return [{type: 'fillet', radius: Math.max(1e-4, Math.min(w, d, h) / 10), edges: 'vertical'}];
    case 'chamfer': return [{type: 'chamfer', distance: Math.max(1e-4, Math.min(w, d, h) / 20), edges: 'top'}];
    case 'boolean': return [{type: 'primitive', shape: 'cylinder', cx, cy, cz: bmin[2] - 1e-3, r: small, h: h + 2e-3, axis: 'Z', mode: 'cut'}];
  }
}
