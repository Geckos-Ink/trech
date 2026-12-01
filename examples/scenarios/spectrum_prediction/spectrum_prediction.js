// Spectrum prediction: learned light spectra of atoms and molecules inside TRECH.
//
// The models and the dataset come from the JavaScript subproject projects/spectrum_prediction:
// measured NIST ASD neutral-atom lines (reached through PubChem element records) and PubChem UV/Vis
// absorption maxima train an atomic line-strength model and an atomic -> molecular envelope model,
// both exported as generic_surrogate_v1 so the engine evaluates them with its ordinary trust profile.
//
// What runs here:
//   atomic rung     ctx.cascade(element facts, ["spectrum_atomic"])  -> line-strength profile
//   molecular rung  ctx.cascade(graph descriptors + pooled atomic predictions, ["spectrum_molecular"])
// The same JS library computes the SMILES descriptors and pooling as the trainer did.
// Labels are measurements, the models are learned comparisons: nothing here is a Geant4 result.
// When the atomic model takes Geant4 inputs (g4_* names), the run probes G4_<symbol> for every
// element it needs and the atomic rung reads its mean excitation energy and photo-absorption
// cross sections from that live Geant4 probe, never from the committed catalogue. A single
// target also gets a composition-only material probe as context.
TRECH_INCLUDE("../../../projects/spectrum_prediction/lib/index.js");
const SP = globalThis.TRECH_SPECTRA;

const dataDir = TRECH_PARAMETER("data_dir").trim() || "../../../data/spectrum_prediction";
const dataPath = name => dataDir.replace(/\/+$/, "") + "/" + name;
globalThis.TRECH_SPECTRUM_DATA = {
  dataset: TRECH_READ_JSON(dataPath("dataset.json")),
  report: TRECH_READ_JSON(dataPath("report.json")),
  atomicModel: TRECH_READ_JSON(dataPath("models/spectrum_atomic.json")),
  molecularModel: TRECH_READ_JSON(dataPath("models/spectrum_molecular.json"))
};
const data = globalThis.TRECH_SPECTRUM_DATA;
if (data.dataset.schema !== "trech_spectrum_dataset_v1" || data.report.schema !== "trech_spectrum_report_v1")
  throw new Error("data_dir does not hold a spectrum-prediction dataset/report");
const selection = TRECH_PARAMETER("selection");
const targetKind = TRECH_PARAMETER("target_kind");
const moleculeName = TRECH_PARAMETER("molecule");
const elementSymbol = TRECH_PARAMETER("element");
const mode = TRECH_PARAMETER("mode");
const studioMode = TRECH_PARAMETER("studio_mode");
data.studioMode = studioMode;
const density = TRECH_PARAMETER("proxy_density_gcm3");

const testIds = {atom: new Set(data.atomicModel.trained_from.test_ids), molecule: new Set(data.molecularModel.trained_from.test_ids)};
const trainIds = {atom: new Set(data.atomicModel.trained_from.train_ids), molecule: new Set(data.molecularModel.trained_from.train_ids)};
function splitOf(kind, id) { return testIds[kind].has(id) ? "test" : trainIds[kind].has(id) ? "train" : "unused"; }

const targets = [];
if (selection === "single") {
  if (targetKind === "molecule") targets.push({kind: "molecule", record: data.dataset.molecules.find(m => m.name === moleculeName)});
  else targets.push({kind: "atom", record: data.dataset.atoms.find(a => a.symbol === elementSymbol)});
} else {
  if (selection !== "all_atoms") for (const m of data.dataset.molecules)
    if (selection === "all_molecules" || testIds.molecule.has(m.id)) targets.push({kind: "molecule", record: m});
  if (selection !== "all_molecules") for (const a of data.dataset.atoms)
    if (selection === "all_atoms" || testIds.atom.has(a.id)) targets.push({kind: "atom", record: a});
}
if (!targets.length || targets.some(t => !t.record)) throw new Error("No dataset record for the selected target");

// Composition-only Geant4 probe for a single target: context facts, never a model input.
function composition(target) {
  if (target.kind === "atom") return [{element: target.record.symbol, atoms: 1}];
  const counts = SP.smiles.analyze(SP.smiles.parse(target.record.smiles)).element_counts;
  return Object.keys(counts).filter(e => counts[e] > 0).sort().map(e => ({element: e, atoms: counts[e]}));
}
const probeMaterial = selection === "single" ?
  {name: "spectrum_probe", densityGcm3: density, components: composition(targets[0])} : null;

// Elements whose atomic prediction the selected targets need (atoms, and every element a
// molecule pools over), probed as G4_<symbol> when the atomic model reads Geant4 inputs.
const geant4Inputs = data.atomicModel.input_features.some(n => n.indexOf("g4_") === 0);
const neededElements = [];
for (const t of targets) {
  const symbols = t.kind === "atom" ? [t.record.symbol] : composition(t).map(c => c.element);
  for (const e of symbols) if (neededElements.indexOf(e) < 0) neededElements.push(e);
}
const G4P = SP.features.GEANT4_PROBE;
const probeNames = (probeMaterial ? ["spectrum_probe"] : []).concat(geant4Inputs ? neededElements.map(e => "G4_" + e) : []);
const materialProbe = probeNames.length ? {enable: true, materials: probeNames} : {enable: false};
if (geant4Inputs) materialProbe.interactions = {particle: "gamma", processes: [G4P.process], energiesMeV: G4P.energiesEv.map(e => e / 1e6)};

globalThis.TRECH_CONFIG = {
  environment: {worldSizeMm: 20, worldMaterial: probeMaterial ? "spectrum_probe" : "G4_Galactic"},
  beam: {particle: "e-", energyMeV: 0.1, direction: [0, 0, 1]},
  run: {nEvents: 1, seed: 20261107, threads: 1},
  determinism: {mode},
  materials: probeMaterial ? [probeMaterial] : [],
  materialProbe,
  models: [
    {name: "spectrum_atomic", scale: "atomic", path: dataPath("models/spectrum_atomic.json")},
    {name: "spectrum_molecular", scale: "nano", path: dataPath("models/spectrum_molecular.json")}
  ],
  viz: TRECH_VIEWS["spectrum_prediction"]["viz0"](),
  hooks: {maxEmitsPerCallback: 512, maxEmitPayloadBytes: 1048576,
    inputs: studioMode ? {schema: "trech_spectrum_inputs_v1", selection, target_kind: targetKind,
      molecule: moleculeName, element: elementSymbol, data_dir: dataDir,
      dataset_counts: data.dataset.counts, report_dataset_sha256: data.report.dataset_sha256} : undefined}
};
if (!studioMode) delete globalThis.TRECH_CONFIG.hooks.inputs;
// The Geant4 inputs were harvested under this physics list; cross sections depend on it.
if (geant4Inputs) globalThis.TRECH_CONFIG.physics = {list: G4P.physicsList};

const ATOMIC_OUT = data.atomicModel.output_features, MOLECULAR_OUT = data.molecularModel.output_features;
const GRIDS = {atom: data.dataset.grids.atomic, molecule: data.dataset.grids.molecular};

function stageTrust(result) {
  const trace = result && result.__cascade && result.__cascade.trace && result.__cascade.trace[0];
  if (!trace) return null;
  return {model: trace.model, scale: trace.scale, ran: trace.ran, inDomain: trace.inDomain, extrapolation: trace.extrapolation,
    outOfDomainInputs: trace.outOfDomainInputs, starvedInputs: trace.starvedInputs, jointStarved: trace.jointStarved,
    jointMeasured: trace.jointMeasured, holdoutR2: trace.holdoutR2, holdoutSamples: trace.holdoutSamples};
}
function vectorFrom(result, names) {
  if (!result) return null;
  const v = names.map(n => result[n]);
  return v.every(Number.isFinite) ? v : null;
}
// Calibrated per-bin interval as the ENGINE reports it (stage outputAccuracy, read from the
// model's prediction_interval block) next to the measured holdout rmse. Lower bounds clip at
// the targets' physical floor of 0. Null when inference is off or the model carries none.
// When the model carries a normalized interval, the engine evaluates its width at this
// prediction (interval_half_width_at_prediction = quantile * (offset + |prediction|)) and that
// input-conditional width is the interval; the constant marginal width stays beside it.
function intervalFrom(result, names, predicted) {
  const trace = result && result.__cascade && result.__cascade.trace && result.__cascade.trace[0];
  const acc = trace && trace.outputAccuracy;
  if (!predicted || !acc) return null;
  const marginal = names.map(n => acc[n] ? acc[n].interval_half_width : undefined);
  const conditional = names.map(n => acc[n] ? acc[n].interval_half_width_at_prediction : undefined);
  const normalized = conditional.every(Number.isFinite);
  if (!normalized && !marginal.every(Number.isFinite)) return null;
  const half = normalized ? conditional : marginal;
  const b = SP.uncertainty.bounds(predicted, half, 0);
  return {lower: b.lower, upper: b.upper, half_width: half, nominal_coverage: acc[names[0]].interval_coverage,
    method: normalized ? "normalized" : "marginal",
    marginal_half_width: marginal.every(Number.isFinite) ? marginal : null,
    holdout_rmse: names.map(n => Number.isFinite(acc[n].rmse) ? acc[n].rmse : null),
    marginal: "per bin", source: normalized
      ? "engine outputAccuracy from the model prediction_interval.normalized (split-conformal CV residuals scaled by offset + |prediction|)"
      : "engine outputAccuracy from the model prediction_interval (split-conformal CV residuals)"};
}
function intervalCoverage(measured, predicted, interval) {
  return interval ? SP.uncertainty.coverage([measured], [predicted], interval.half_width).cells : null;
}
// The live Geant4 atomic inputs for one element, and how far they sit from the catalogue the
// model was trained on (the same Geant4 build and physics list reproduce it exactly).
function liveGeant4(ctx, symbol, facts) {
  const probe = ctx.materials && ctx.materials["G4_" + symbol];
  if (!probe || !probe.available) throw new Error("Missing live Geant4 material probe G4_" + symbol);
  const row = SP.features.geant4AtomicRow(probe), trained = facts.geant4;
  let maxRel = null;
  if (trained) {
    const pairs = [[row.mean_excitation_energy_ev, trained.mean_excitation_energy_ev]].concat(row.photoabs_barn.map((v, i) => [v, trained.photoabs_barn[i]]));
    maxRel = pairs.reduce((m, [a, b]) => Math.max(m, Math.abs(a - b) / Math.max(Math.abs(b), 1e-300)), 0);
  }
  return {features: SP.features.geant4Features(row), check: {source: "live Geant4 material probe G4_" + symbol + " (" + G4P.physicsList + ")",
    mean_excitation_energy_ev: row.mean_excitation_energy_ev, photoabs_barn: row.photoabs_barn, energies_ev: G4P.energiesEv,
    max_rel_diff_vs_training_catalog: maxRel}};
}
function atomicPrediction(ctx, symbol, cache) {
  if (cache[symbol]) return cache[symbol];
  const facts = data.dataset.element_facts[symbol];
  if (!facts) throw new Error("No PubChem element facts for " + symbol);
  const live = geant4Inputs ? liveGeant4(ctx, symbol, facts) : null;
  const inputs = Object.assign({}, facts.features, live ? live.features : {});
  const result = ctx.cascade(inputs, ["spectrum_atomic"]);
  const profile = vectorFrom(result, ATOMIC_OUT);
  cache[symbol] = {profile, result, inputs, geant4: live ? live.check : null, interval: intervalFrom(result, ATOMIC_OUT, profile)};
  return cache[symbol];
}
function compare(measured, predicted, grid) {
  if (!predicted) return null;
  let se = 0;
  measured.forEach((v, i) => { se += (v - predicted[i]) * (v - predicted[i]); });
  const pm = SP.grid.peakWavelength(measured, grid), pp = SP.grid.peakWavelength(predicted, grid);
  return {rmse: Math.sqrt(se / measured.length), cosine: SP.validate.cosine(measured, predicted),
    measured_peak_nm: pm, predicted_peak_nm: pp, peak_error_nm: pm !== null && pp !== null ? Math.abs(pm - pp) : null};
}

function predictTarget(ctx, target, cache) {
  const r = target.record, grid = GRIDS[target.kind];
  const base = {kind: target.kind, id: r.id, split: splitOf(target.kind, r.id),
    grid: {unit: grid.unit, start: grid.start, stop: grid.stop, bins: grid.bins, centers: SP.grid.centers(grid), kind: grid.kind},
    measured: r.target, measured_label: "measured reference (representation of " +
      (target.kind === "atom" ? "NIST ASD g_k*A_ki line list" : "PubChem UV/Vis maxima") + ")"};
  if (target.kind === "atom") {
    const a = atomicPrediction(ctx, r.symbol, cache);
    return Object.assign(base, {label: r.symbol + " I", z: r.z, lines: r.lines, sources: r.sources,
      predicted: a.profile, interval: a.interval, interval_covered_fraction: intervalCoverage(r.target, a.profile, a.interval),
      metrics: compare(r.target, a.profile, grid), stages: [stageTrust(a.result)].filter(Boolean),
      model: "spectrum_atomic", model_inputs: a.inputs, geant4_atomic_inputs: a.geant4});
  }
  const elements = Object.keys(SP.smiles.analyze(SP.smiles.parse(r.smiles)).element_counts);
  const summaries = {}, atomicStages = [];
  let available = true;
  for (const e of elements) {
    const a = atomicPrediction(ctx, e, cache);
    if (!a.profile) { available = false; continue; }
    summaries[e] = SP.features.profileSummary(a.profile, GRIDS.atom);
    atomicStages.push(Object.assign({element: e}, stageTrust(a.result)));
  }
  const geant4Atomic = geant4Inputs ? elements.reduce((o, e) => ((o[e] = cache[e] ? cache[e].geant4 : null), o), {}) : null;
  let predicted = null, molecularStage = null, inputs = null, interval = null;
  if (available) {
    inputs = SP.features.moleculeInputs(r.smiles, r.solvent_class, summaries).x;
    const result = ctx.cascade(inputs, ["spectrum_molecular"]);
    predicted = vectorFrom(result, MOLECULAR_OUT);
    interval = intervalFrom(result, MOLECULAR_OUT, predicted);
    molecularStage = stageTrust(result);
  }
  return Object.assign(base, {label: r.name, cid: r.cid, formula: r.formula, smiles: r.smiles, family: r.family,
    solvent: r.solvent, solvent_class: r.solvent_class, measured_bands: r.bands, sources: {uv_text: r.sources.uv_text,
      uv_reference: r.sources.uv_reference, uv_url: r.sources.uv.url},
    predicted, interval, interval_covered_fraction: intervalCoverage(r.target, predicted, interval),
    metrics: compare(r.target, predicted, grid), model: "spectrum_molecular", model_inputs: inputs,
    atomic_pool: inputs ? SP.features.ATOMIC_POOL.reduce((o, k) => ((o[k] = inputs[k]), o), {}) : null,
    geant4_atomic_inputs: geant4Atomic,
    stages: atomicStages.concat(molecularStage ? [molecularStage] : [])});
}

const HONESTY = {geant4_trained: false, measured_labels: true, particle_derived_inputs: geant4Inputs,
  statement: "Learned prediction from measured spectra (comparison only); not a Geant4 result." +
    (geant4Inputs ? " The atomic rung reads the Geant4 atomic response (mean excitation energy, photo-absorption) from this run's live probe." : "") +
    " Strict mode disables it."};

// Trainer-reported split-noise checks (atomic only): repeated re-salted k-fold CV and
// leave-one-chemical-group-out CV on the training split. Copied for display; they
// are never used for ranking and Studio does not recompute them.
function splitNoise(a) {
  const rc = a.repeated_cv, gc = a.group_cv;
  if (!rc && !gc) return null;
  return {
    repeated_cv: rc ? {repeats: rc.repeats, folds: rc.folds, per_fold_rmse: rc.per_fold.rmse,
      pooled_r2: rc.pooled.r2 || null, pooled_cosine: rc.pooled.cosine || null} : null,
    group_cv: gc ? {groups: gc.per_group.length, rmse: gc.summary.rmse || null,
      pooled_r2: gc.pooled ? gc.pooled.r2 : null,
      per_group: gc.per_group.map(g => ({group: g.group, n: g.n, rmse: g.rmse}))} : null
  };
}

globalThis.TRECH_HOOKS = {
  onRunStart(ctx) {
    const cache = {}, records = [];
    for (const target of targets) {
      const record = predictTarget(ctx, target, cache);
      record.inference = mode === "strict" ? "disabled_strict" : record.predicted ? "predicted" : "unavailable";
      record.honesty = HONESTY;
      record.display = TRECH_VIEWS["spectrum_prediction"]["display1"](record);
      records.push(record);
      ctx.emit("spectrum_prediction", record);
    }
    const scored = {atom: records.filter(r => r.kind === "atom" && r.predicted), molecule: records.filter(r => r.kind === "molecule" && r.predicted)};
    const summary = {selection, mode, counts: {targets: records.length, predicted: records.filter(r => r.predicted).length},
      honesty: HONESTY, models: {}};
    for (const kind of ["atom", "molecule"]) {
      if (!scored[kind].length) continue;
      const m = SP.validate.metrics(scored[kind].map(r => r.measured), scored[kind].map(r => r.predicted), GRIDS[kind]);
      const withInterval = scored[kind].filter(r => r.interval);
      const cov = withInterval.length ? SP.uncertainty.coverage(withInterval.map(r => r.measured), withInterval.map(r => r.predicted),
        (i, j) => withInterval[i].interval.half_width[j]) : null;
      const withMarginal = withInterval.filter(r => r.interval.marginal_half_width);
      const marginalCov = withMarginal.length ? SP.uncertainty.coverage(withMarginal.map(r => r.measured), withMarginal.map(r => r.predicted),
        (i, j) => withMarginal[i].interval.marginal_half_width[j]) : null;
      summary.models[kind === "atom" ? "spectrum_atomic" : "spectrum_molecular"] = {n: m.n, rmse: m.rmse, cosine: m.cosine,
        peak_error_nm: m.peak_error_nm, r2: m.r2,
        interval_coverage: cov ? {nominal: withInterval[0].interval.nominal_coverage, cells: cov.cells, min_bin: cov.min_bin,
          samples_all_bins: cov.samples_all_bins, n: cov.n, method: withInterval[0].interval.method} : null,
        marginal_interval_coverage: marginalCov ? {cells: marginalCov.cells, min_bin: marginalCov.min_bin,
          samples_all_bins: marginalCov.samples_all_bins, n: marginalCov.n} : null, splits: scored[kind].reduce((o, r) => ((o[r.split] = (o[r.split] || 0) + 1), o), {})};
    }
    ctx.emit("spectrum_summary", summary);
    if (studioMode) {
      const rep = data.report;
      ctx.emit("spectrum_model_report", {dataset_sha256: rep.dataset_sha256, counts: rep.counts, protocol: rep.protocol,
        ranking: rep.ranking, ablation: rep.ablation, honesty: rep.honesty, exports: rep.exports,
        architectures: rep.architectures.map(a => ({name: a.name, task: a.task, family: a.family, note: a.note,
          exported: a.exported, cv_rmse: a.cv.rmse, cv_cosine: a.cv.cosine,
          family_cv_rmse: a.family_cv ? a.family_cv.summary.rmse : null, test: a.test, interval: a.interval || null,
          split_noise: splitNoise(a)}))});
    }
    if (probeMaterial) {
      const probe = ctx.materials && ctx.materials.spectrum_probe;
      ctx.emit("spectrum_geant4_context", {material: probeMaterial, available: !!(probe && probe.available),
        density_g_per_cm3: probe ? probe.density_g_per_cm3 : null,
        electron_density_per_cm3: probe ? probe.electron_density_per_cm3 : null,
        mean_excitation_energy_ev: probe ? probe.mean_excitation_energy_ev : null,
        note: "Geant4 facts for the same composition at a declared proxy density. Context only; the atomic rung's Geant4 inputs come from the per-element G4_<symbol> probes."});
    }
  }
};
