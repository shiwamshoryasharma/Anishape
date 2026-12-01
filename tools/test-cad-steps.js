// Headless check that the UI's feature generators (src/ui/cadSteps.ts) produce features the real CAD kernel accepts.
// Usage: node tools/test-cad-steps.js <cad_cli.exe> <compiled cadSteps.js> [work dir]
// Each step kind is applied on its own to the default part, then all kinds one after another, using the bounds the kernel reports.
const {execFileSync} = require('child_process');
const fs = require('fs');
const path = require('path');

const [cli, stepsJs, workArg] = process.argv.slice(2);
if (!cli || !stepsJs) { console.error('usage: node tools/test-cad-steps.js <cad_cli.exe> <cadSteps.js> [workdir]'); process.exit(2); }
const {makeSteps, toPart} = require(path.resolve(stepsJs));
const work = workArg || fs.mkdtempSync(path.join(require('os').tmpdir(), 'anishape-steps-'));
fs.mkdirSync(work, {recursive: true});

let failures = 0, checks = 0;
const check = (ok, msg) => { checks++; if (!ok) { failures++; } console.log(`  ${ok ? 'PASS' : 'FAIL'}  ${msg}`); };

function build(feature, name) {
  const file = path.join(work, name + '.json');
  fs.writeFileSync(file, JSON.stringify(feature));
  let out;
  try { out = execFileSync(cli, [file], {encoding: 'utf8'}); } catch (e) { out = e.stdout || '{"ok":false}'; }
  return JSON.parse(out.trim().split('\n').pop());
}

const blank = {type: 'part', features: [{type: 'sketch', id: 'sketch1', plane: 'XY', profiles: [{kind: 'rect', x: 0, y: 0, w: 0.04, h: 0.02}]}, {type: 'extrude', sketch: 'sketch1', depth: 0.01}]};
const plate = {type: 'extrude', depth: 0.01, sketch: {plane: 'XY', profiles: [{kind: 'rect', x: 0, y: 0, w: 0.04, h: 0.02}, {kind: 'circle', cx: 0.02, cy: 0.01, r: 0.004, hole: true}]}};
const kinds = ['sketch', 'boss', 'cut', 'revolve', 'fillet', 'chamfer', 'boolean'];

const base = build(blank, 'blank');
check(base.ok && Math.abs(base.volume - 8e-6) < 1e-12, 'the default part builds (40 x 20 x 10 mm = 8000 mm^3)');

const converted = build(toPart(plate), 'converted-plate');
const legacy = build(plate, 'legacy-plate');
check(converted.ok && legacy.ok && Math.abs(converted.volume - legacy.volume) < 1e-12, 'a legacy plate converted by toPart() has exactly the same volume');

for (const k of kinds) {
  const f = toPart(blank);
  f.features.push(...makeSteps(k, f, base.bmin, base.bmax));
  const r = build(f, 'single-' + k);
  const changes = k === 'sketch' ? Math.abs(r.volume - base.volume) < 1e-12 : k === 'boss' || k === 'revolve' ? r.volume > base.volume : r.volume < base.volume;
  check(r.ok && changes, `${k}: accepted by the kernel and changes the volume the right way${r.ok ? '' : ' - ' + JSON.stringify(r.diagnostics)}`);
}

const all = toPart(blank);
let bmin = base.bmin, bmax = base.bmax, last;
for (const k of kinds) {
  all.features.push(...makeSteps(k, all, bmin, bmax));
  last = build(all, 'cumulative-' + k);
  check(last.ok, `cumulative after ${k} (${all.features.length} features)${last.ok ? '' : ' - ' + JSON.stringify(last.diagnostics)}`);
  if (!last.ok) { break; }
  bmin = last.bmin; bmax = last.bmax;
}

// the same history from a converted plate (the migration path the Features panel takes)
const fromPlate = toPart(plate);
let pb = converted;
for (const k of ['boss', 'fillet', 'cut']) {
  fromPlate.features.push(...makeSteps(k, fromPlate, pb.bmin, pb.bmax));
  pb = build(fromPlate, 'plate-' + k);
  check(pb.ok, `converted plate + ${k}${pb.ok ? '' : ' - ' + JSON.stringify(pb.diagnostics)}`);
  if (!pb.ok) { break; }
}

console.log(`\n${checks} checks, ${failures} failed`);
process.exit(failures ? 1 : 0);
