'use strict';
// node --test tools/ml/test/  (CTest: trech_ml_models_js)
// Harvest descriptions (TRECH_ML.defineHarvest) and `trech-ml harvest`, run against a fake trech.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const test = require('node:test');
const { spawn, spawnSync } = require('node:child_process');

const { evaluate, summarize, library } = require('../lib/load');
const { ModelStore } = require('../lib/store');
const { Orchestrator, harvestArgs, HARVEST_RUN_FILE, HARVEST_MANIFEST_FILE } = require('../lib/orchestrate');

// VM-realm objects have foreign prototypes; compare the JSON form of both sides.
const eq = (actual, expected, message) => assert.deepEqual(JSON.parse(JSON.stringify(actual)), JSON.parse(JSON.stringify(expected)), message);
const FAKE_TRECH = [process.execPath, path.join(__dirname, 'fake_trech.cjs')];
const CLI = path.join(__dirname, '..', 'bin', 'trech-ml.cjs');

function tmp() {
  return fs.mkdtempSync(path.join(os.tmpdir(), 'trech-ml-harvest-'));
}
function write(dir, name, text) {
  const file = path.join(dir, name);
  fs.mkdirSync(path.dirname(file), { recursive: true });
  fs.writeFileSync(file, text);
  return file;
}
function project(harvestBody) {
  const root = tmp();
  write(root, 'scenarios/probe.js', '// a scenario stand-in\n');
  const file = write(root, 'ml/probe.harvest.js', 'const h = TRECH_ML.defineHarvest(' + harvestBody + ');\n');
  return { root, file };
}
function orchestrator(root, events = [], signal = null) {
  return new Orchestrator(new ModelStore(path.join(root, 'store')), { root, trech: FAKE_TRECH, emit: (e) => events.push(e), signal });
}
function calls(log) {
  return fs.existsSync(log) ? fs.readFileSync(log, 'utf8').trim().split('\n').filter(Boolean).map((l) => JSON.parse(l)) : [];
}
const GRID = '{name: "probe", scenario: "scenarios/probe.js", output: "runs/probe", params: {temperature_k: [300, 350], mode: "fast", piston: [0.5, 1]}, seeds: [7], events: 50}';

test('defineHarvest expands a grid of scenario values and seeds into named, hashed runs', () => {
  const ml = library();
  const h = ml.defineHarvest({ name: 'probe', scenario: 's.js', params: { b: [1, 2], a: 'x', c: [[1, 2]] }, seeds: [3, 4] });
  assert.equal(h.runs.length, 4);
  assert.equal(h.output, 'build/harvest/probe');
  eq(h.runs.map((r) => r.name), ['probe-000', 'probe-001', 'probe-002', 'probe-003']);
  eq(h.runs.map((r) => [r.params.b, r.seed]), [[1, 3], [1, 4], [2, 3], [2, 4]], 'sorted keys, seeds fastest');
  eq(h.runs[0].params, { a: 'x', b: 1, c: [1, 2] }, 'a one-point axis passes an array as one value');
  eq(h.dirs, h.runs.map((r) => r.dir));
  assert.equal(new Set(h.runs.map((r) => r.run_hash)).size, 4);
  ml.reset();
  const again = ml.defineHarvest({ seeds: [3, 4], params: { c: [[1, 2]], a: 'x', b: [1, 2] }, scenario: 's.js', name: 'probe' });
  assert.equal(again.harvest_hash, h.harvest_hash, 'key order does not change the harvest hash');
  eq(again.runs.map((r) => r.run_hash), h.runs.map((r) => r.run_hash));
  ml.reset();
  const moved = ml.defineHarvest({ name: 'probe', scenario: 's.js', params: { b: [2, 1], a: 'x', c: [[1, 2]] }, seeds: [3, 4] });
  assert.equal(moved.runs.find((r) => r.params.b === 1 && r.seed === 3).run_hash, h.runs[0].run_hash,
    'a run hash names the run, not its position in the grid');
  for (const [spec, pattern] of [
    [{ name: 'p', scenario: 's.js', params: { a: [] } }, /empty axis/],
    [{ name: 'p', scenario: 's.js', seeds: [1, 1] }, /seeds repeat/],
    [{ name: 'p', scenario: 's.js', seeds: [-1] }, /non-negative integers/],
    [{ name: 'p', scenario: 's.js', params: { 'bad name': 1 } }, /invalid scenario value name/],
    [{ name: 'p', scenario: 's.js', params: { a: [NaN] } }, /JSON cannot carry/],
    [{ name: 'p', scenario: 's.js', runs: 3 }, /unknown key 'runs'/],
    [{ name: 'p' }, /scenario must be/],
    [{ name: 'p', scenario: 's.js', params: { a: Array.from({ length: 70 }, (_, i) => i), b: Array.from({ length: 70 }, (_, i) => i) } }, /expands to 4900 runs/]
  ]) {
    ml.reset();
    assert.throws(() => ml.defineHarvest(spec), pattern);
  }
});

test('a definition file can harvest and train on the harvested directories', () => {
  const dir = tmp();
  const file = write(dir, 'both.harvest.js', `const h = TRECH_ML.defineHarvest({name: "grid", scenario: "s.js", params: {x: [1, 2, 3, 4]}});
TRECH_ML.defineModel({name: "fit", inputs: ["x"], outputs: ["y"], structure: {family: "linear"},
  training: {runs: h.dirs.slice(0, 3), validationRuns: h.dirs.slice(3)}});`);
  const loaded = evaluate(file);
  assert.ok(loaded.ok, JSON.stringify(loaded.errors));
  eq(loaded.definitions[0].training.runs, ['build/harvest/grid/grid-000', 'build/harvest/grid/grid-001', 'build/harvest/grid/grid-002']);
  const summary = summarize(loaded);
  assert.equal(summary.harvests.length, 1);
  assert.equal(summary.harvests[0].runs.length, 4);
});

test('trech-ml harvest runs every grid point with provenance, then resumes instead of rerunning', async () => {
  const { root, file } = project(GRID);
  const log = path.join(root, 'trech.log');
  process.env.FAKE_TRECH_LOG = log;
  try {
    const loaded = evaluate(file);
    const h = loaded.harvests[0];
    const events = [];
    const manifest = await orchestrator(root, events).harvest(h, { sourceFile: 'ml/probe.harvest.js' });
    assert.equal(manifest.status, 'complete');
    assert.equal(manifest.ran, 4);
    assert.equal(calls(log).length, 4);
    const first = calls(log)[0];
    eq(first.slice(0, 2), ['run', path.join(root, 'scenarios/probe.js')]);
    assert.ok(first.includes('--param') && first.includes('mode="fast"') && first.includes('piston=0.5') && first.includes('temperature_k=300'));
    assert.equal(first[first.indexOf('--events') + 1], '50');
    for (const run of h.runs) {
      const marker = JSON.parse(fs.readFileSync(path.join(root, run.dir, HARVEST_RUN_FILE), 'utf8'));
      assert.equal(marker.run_hash, run.run_hash);
      assert.equal(marker.harvest, 'probe');
      assert.match(marker.config_hash, /^[0-9a-f]{16}$/);
      assert.match(marker.scenario_sha256, /^sha256:[0-9a-f]{64}$/);
      eq(JSON.parse(fs.readFileSync(path.join(root, run.dir, 'scores.json'), 'utf8')).params, run.params);
      assert.equal(marker.status, 'complete');
      assert.ok(marker.command.includes(path.join(root, run.dir)), 'trech wrote into the final directory');
    }
    const onDisk = JSON.parse(fs.readFileSync(path.join(root, 'runs/probe', HARVEST_MANIFEST_FILE), 'utf8'));
    assert.equal(onDisk.status, 'complete');
    assert.equal(onDisk.definition_file, 'ml/probe.harvest.js');
    assert.equal(new Set(onDisk.runs.map((r) => r.config_hash)).size, 4, 'each run records its own configuration');
    assert.ok(events.some((e) => e.event === 'harvested') && events.some((e) => e.event === 'harvest_done'));

    // Same description and scenario: every run is reused, nothing runs.
    const again = await orchestrator(root).harvest(h);
    assert.equal(again.reused, 4);
    assert.equal(again.ran, 0);
    assert.equal(calls(log).length, 4);

    // An edited grid (one more temperature) runs only the new points; a run moved to a new
    // index is still reused because its run hash names it.
    const ml = library();
    const wider = ml.defineHarvest({ name: 'probe', scenario: 'scenarios/probe.js', output: 'runs/probe',
      params: { temperature_k: [300, 325, 350], mode: 'fast', piston: [0.5, 1] }, seeds: [7], events: 50 });
    const grown = await orchestrator(root).harvest(wider);
    eq([grown.ran, grown.reused], [2, 4], 'only the two new points run');
    assert.equal(calls(log).length, 6);
    eq(grown.runs.filter((r) => r.relocated_from).map((r) => [r.relocated_from, r.name]),
      [['probe-001', 'probe-002'], ['probe-002', 'probe-003'], ['probe-003', 'probe-005']], 'renumbered runs move to their new names');
    for (const run of wider.runs) {
      const marker = JSON.parse(fs.readFileSync(path.join(root, run.dir, HARVEST_RUN_FILE), 'utf8'));
      assert.equal(marker.run_hash, run.run_hash, run.name + ' holds its own run');
      eq(JSON.parse(fs.readFileSync(path.join(root, run.dir, 'scores.json'), 'utf8')).params, run.params);
    }
    assert.ok(!fs.existsSync(path.join(root, 'runs/probe/.relocate')));
    eq(grown.stale, []);
    // Shrinking the grid back keeps the extra runs on disk and lists them as stale.
    const back = await orchestrator(root).harvest(h);
    eq([back.ran, back.reused], [0, 4]);
    // Wanted again: (piston 0.5, 350) moved back from probe-002 to probe-001, so the 325 K run
    // that held probe-001 moved to stale/ rather than being overwritten.
    eq(back.stale.map((d) => d.replace(/-[0-9a-f]{8}$/, '')), ['runs/probe/probe-004', 'runs/probe/stale/probe-001']);
    for (const d of back.stale) assert.equal(JSON.parse(fs.readFileSync(path.join(root, d, 'scores.json'), 'utf8')).params.temperature_k, 325);

    // A changed scenario reruns everything (its bytes are part of the identity).
    fs.appendFileSync(path.join(root, 'scenarios/probe.js'), '// edited\n');
    const rerun = await orchestrator(root).harvest(h);
    assert.equal(rerun.ran, 4);
  } finally {
    delete process.env.FAKE_TRECH_LOG;
  }
});

test('a harvest refuses foreign directories and keeps a failed run for inspection', async () => {
  const { root, file } = project(GRID);
  const h = evaluate(file).harvests[0];
  write(root, h.runs[0].dir + '/notes.txt', 'someone else\'s run');
  await assert.rejects(orchestrator(root).harvest(h), /exists and is not a run of this harvest/);
  assert.ok(fs.existsSync(path.join(root, h.runs[0].dir, 'notes.txt')), 'the foreign directory is untouched');
  fs.rmSync(path.join(root, h.runs[0].dir), { recursive: true });

  const ml = library();
  const seeds = ml.defineHarvest({ name: 'probe', scenario: 'scenarios/probe.js', output: 'runs/probe', params: { a: 1 }, seeds: [1, 2, 3] });
  process.env.FAKE_TRECH_FAIL_SEED = '2';
  try {
    await assert.rejects(orchestrator(root).harvest(seeds), /probe-001 failed \(trech exit 9\)/);
  } finally {
    delete process.env.FAKE_TRECH_FAIL_SEED;
  }
  assert.ok(fs.existsSync(path.join(root, seeds.runs[0].dir, HARVEST_RUN_FILE)), 'the finished run is kept');
  assert.ok(fs.existsSync(path.join(root, seeds.runs[1].dir + '.failed', 'progress.txt')), 'the failed run is kept as .failed');
  assert.equal(JSON.parse(fs.readFileSync(path.join(root, seeds.runs[1].dir + '.failed', HARVEST_RUN_FILE), 'utf8')).status, 'failed');
  assert.ok(!fs.existsSync(path.join(root, seeds.runs[1].dir)));
  assert.ok(!fs.existsSync(path.join(root, seeds.runs[2].dir)), 'the harvest stops at the failure');
  const manifest = JSON.parse(fs.readFileSync(path.join(root, 'runs/probe', HARVEST_MANIFEST_FILE), 'utf8'));
  assert.equal(manifest.status, 'failed');
  eq(manifest.runs.map((r) => r.status), ['ran', 'failed']);
});

test('a run left unfinished by a crash (marker still running) is run again, not refused', async () => {
  const { root, file } = project(GRID);
  const h = evaluate(file).harvests[0];
  write(root, h.runs[0].dir + '/' + HARVEST_RUN_FILE, JSON.stringify({ harvest: 'probe', status: 'running', run_hash: h.runs[0].run_hash }));
  write(root, h.runs[0].dir + '/half_written.jsonl', '{');
  const manifest = await orchestrator(root).harvest(h);
  eq([manifest.ran, manifest.reused], [4, 0]);
  assert.ok(!fs.existsSync(path.join(root, h.runs[0].dir, 'half_written.jsonl')), 'the unfinished run restarts clean');
});

test('trech-ml harvest --dry-run prints the trech commands and runs nothing', () => {
  const { root, file } = project(GRID);
  const result = spawnSync(process.execPath, [CLI, 'harvest', file, '--dry-run', '--json', '--root', root,
    '--store', path.join(root, 'store'), '--trech', JSON.stringify(FAKE_TRECH)], { encoding: 'utf8' });
  assert.equal(result.status, 0, result.stderr);
  const plan = JSON.parse(result.stdout.trim());
  assert.equal(plan[0].runs.length, 4);
  const h = evaluate(file).harvests[0];
  eq(plan[0].runs[0].command, FAKE_TRECH.concat(harvestArgs(h, h.runs[0], { scenario: path.join(root, 'scenarios/probe.js'),
    output: path.join(root, h.runs[0].dir) })));
  assert.ok(!fs.existsSync(path.join(root, 'runs')), 'a dry run creates nothing');
});

test('trech-ml harvest exits 130 on SIGTERM, stops trech, removes the unfinished run and keeps finished ones', async () => {
  const { root, file } = project('{name: "probe", scenario: "scenarios/probe.js", output: "runs/probe", params: {a: 1}, seeds: [1, 2, 3]}');
  const child = spawn(process.execPath, [CLI, 'harvest', file, '--json', '--root', root, '--store', path.join(root, 'store'),
    '--trech', JSON.stringify(FAKE_TRECH)], { env: Object.assign({}, process.env, { FAKE_TRECH_SLEEP_MS: '20000', FAKE_TRECH_SLEEP_SEED: '2' }) });
  let stdout = '';
  const started = Date.now();
  const code = await new Promise((resolve) => {
    child.stdout.on('data', (chunk) => {
      stdout += chunk;
      if (stdout.includes('fake trech started') && !child.killed) child.kill('SIGTERM');
    });
    child.on('close', resolve);
  });
  assert.equal(code, 130, stdout);
  assert.ok(Date.now() - started < 15000, 'the held trech was stopped, not waited for');
  const last = JSON.parse(stdout.trim().split('\n').pop());
  assert.equal(last.event, 'cancelled');
  assert.match(last.message, /cancelled during probe-001; 1 run\(s\) finished/);
  const h = evaluate(file).harvests[0];
  assert.ok(fs.existsSync(path.join(root, h.runs[0].dir, HARVEST_RUN_FILE)), 'the finished run is kept');
  assert.ok(!fs.existsSync(path.join(root, h.runs[1].dir)), 'the unfinished run is removed');
  const manifest = JSON.parse(fs.readFileSync(path.join(root, 'runs/probe', HARVEST_MANIFEST_FILE), 'utf8'));
  assert.equal(manifest.status, 'cancelled');
  eq(manifest.runs.map((r) => r.status), ['ran', 'cancelled']);
  // A cancelled harvest resumes: the finished run is reused, the rest run.
  const resumed = await orchestrator(root).harvest(h);
  eq([resumed.reused, resumed.ran, resumed.status], [1, 2, 'complete']);
});

test('an aborted signal before a run starts cancels the harvest without running trech', async () => {
  const { root, file } = project(GRID);
  const controller = new AbortController();
  controller.abort();
  const h = evaluate(file).harvests[0];
  await assert.rejects(orchestrator(root, [], controller.signal).harvest(h), (error) => error.code === 'cancelled');
  assert.ok(!fs.existsSync(path.join(root, h.runs[0].dir)));
});
