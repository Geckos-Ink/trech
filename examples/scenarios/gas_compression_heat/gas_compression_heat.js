// A "simple" gas compressed by a piston: where does the work go, and how does the heat leave?
//
// This is a precision test of TRECH, not a demonstration. When a piston compresses a gas, the work
// first raises the molecules' translational energy; collisions then disperse part of it into the
// molecules' QUANTIZED internal levels (rotation and vibration). How much each mode takes is a
// quantum effect: a mode whose level spacing is far above kT is frozen and takes nothing, one far
// below kT takes kT (classical equipartition), and one in between takes a fraction. So the final
// temperature of an adiabatic compression measures the quantum level structure:
//
//   * argon (monatomic, no internal levels) heats as T ~ V^(-2/3);
//   * nitrogen rotates freely (B = 2.9 K) but its vibration (3352 K) is frozen: T ~ V^(-0.4);
//   * carbon dioxide's bend (960 K) is PARTLY excited at room temperature, so it lands between
//     the two classical limits (classical equipartition predicts 384 K, a rigid molecule 571 K,
//     quantum statistics 457 K for a 5x compression from 300 K);
//   * normal hydrogen at 77 K has its rotation frozen out by its 85 K rotational constant and by
//     nuclear-spin statistics (ortho/para do not interconvert), so it heats almost like a
//     monatomic gas (183 K quantum, 147 K classical rigid, for 5x).
//
// What the scenario declares (the system): the molecule's structure (atoms, mass numbers, their
// positions on the axis, which nuclei a rotation exchanges and their spin, the measured
// vibrational fundamentals and collision numbers, a hard-sphere collision diameter), the fill
// (amount, temperature), the cylinder (PTFE barrel, steel head and piston at room temperature),
// and the piston schedule. Geant4 builds the gas from explicit isotopes and supplies the atomic
// masses and the number density (materialProbe). js/trech_molecular_levels.js turns structure +
// Geant4 masses into level ladders.
//
// What the engine does: every representative molecule carries its quantum numbers. Each relaxation
// step, `ctx.react` (operator role internal_level_relaxation, a learned attempt model) proposes a
// jump up or down each ladder; each channel carries `log_balance` = ln(pi(target)/pi(current)) of
// the declared levels at the slab's translational temperature, and the engine accepts with the
// exact Metropolis factor (detailed balance). The energy of every accepted jump is taken from (or
// given to) the slab's translational energy, so the gas's temperature after compression EMERGES
// from the engine's quantum bookkeeping. Heat then disperses to the steel head and piston through
// the gas: `ctx.evolve` (role gas_transport_property, a learned conductivity operator) gives each
// face's conductivity from the molecule and the internal heat capacity measured on the engine's
// own level populations.
//
// Authored in this script (debt, queued in the scenario roadmaps): the first-law piston work on
// the translational energy of an ideal gas (dE_tr = -p_tr dV), the hard-sphere collision rate
// that sets how many relaxing collisions a step holds, and the finite-volume face flux
// q = lambda A dT / d. Each is reported with ctx.authored. The validation companion grades the
// result against the exact partition-function isentrope, classical equipartition and NIST heat
// capacities; nothing it computes feeds back.
//
// Run (about a minute per gas):
//   trech run examples/scenarios/gas_compression_heat/gas_compression_heat.js \
//        --output build/dev/out_gas_compression_heat
//   ... --param gas='"hydrogen"' --param initial_temperature_k=77 --param fill_amount_mol=0.0622

TRECH_INCLUDE("../../../js/trech_helpers.js");
const helpers = globalThis.TRECH_HELPERS;
if (!helpers) throw new Error("TRECH_HELPERS not available; include trech_helpers.js");
TRECH_INCLUDE("../../../js/trech_molecular_levels.js");
const LEVELS = globalThis.TRECH_MOLECULAR_LEVELS;
if (!LEVELS) throw new Error("TRECH_MOLECULAR_LEVELS not available; include trech_molecular_levels.js");
const units = helpers.units;
const geometry = helpers.geometry;
const SCENARIO = "gas_compression_heat";

// ---- the declared molecules (structure, not behaviour) ------------------------------------------
// Positions are along the molecular axis (Å): the ground-state (r0) bond lengths whose rigid-rotor
// constant matches the measured B0. Vibrational fundamentals are measured band origins (cm^-1).
// Collision numbers are order-of-magnitude literature values (collisions per relaxing one); they
// only set how fast a mode relaxes, never its equilibrium. Collision diameters are hard-sphere
// viscosity diameters.
const GASES = {
  argon: {
    label: "argon (Ar)", formula: "Ar",
    atoms: [{ symbol: "Ar", massNumber: 40, positionA: 0.0 }],
    linear: false, exchanged_nuclear_spin: null, vibrations: [],
    rotation_collision_number: 1, collision_diameter_angstrom: 3.64
  },
  nitrogen: {
    label: "nitrogen (N2)", formula: "N2",
    atoms: [{ symbol: "N", massNumber: 14, positionA: -0.5500 },
            { symbol: "N", massNumber: 14, positionA: 0.5500 }],
    linear: true, exchanged_nuclear_spin: 1,           // 14N, I = 1 (boson)
    vibrations: [{ name: "stretch", wavenumber_cm1: 2329.92, degeneracy: 1, collision_number: 1e10 }],
    rotation_collision_number: 5, collision_diameter_angstrom: 3.75
  },
  carbon_dioxide: {
    label: "carbon dioxide (CO2)", formula: "CO2",
    atoms: [{ symbol: "O", massNumber: 16, positionA: -1.1621 },
            { symbol: "C", massNumber: 12, positionA: 0.0 },
            { symbol: "O", massNumber: 16, positionA: 1.1621 }],
    linear: true, exchanged_nuclear_spin: 0,           // 16O, I = 0: only even J exist
    vibrations: [
      { name: "symmetric_stretch", wavenumber_cm1: 1388.2, degeneracy: 1, collision_number: 5e4 },
      { name: "bend", wavenumber_cm1: 667.4, degeneracy: 2, collision_number: 5e4 },
      { name: "antisymmetric_stretch", wavenumber_cm1: 2349.1, degeneracy: 1, collision_number: 5e4 }
    ],
    rotation_collision_number: 2, collision_diameter_angstrom: 4.59
  },
  hydrogen: {
    label: "normal hydrogen (H2)", formula: "H2",
    atoms: [{ symbol: "H", massNumber: 1, positionA: -0.37548 },
            { symbol: "H", massNumber: 1, positionA: 0.37548 }],
    linear: true, exchanged_nuclear_spin: 0.5,         // protons, I = 1/2 (fermions): ortho/para
    vibrations: [{ name: "stretch", wavenumber_cm1: 4161.2, degeneracy: 1, collision_number: 1e12 }],
    rotation_collision_number: 300, collision_diameter_angstrom: 2.73
  }
};

// ---- typed controls ------------------------------------------------------------------------------
const gasName = TRECH_PARAMETER("gas");
const GAS = GASES[gasName];
if (!GAS) throw new Error("unknown gas " + gasName);
const T0 = TRECH_PARAMETER("initial_temperature_k");
const fillMol = TRECH_PARAMETER("fill_amount_mol");
const compressionRatio = TRECH_PARAMETER("compression_ratio");
const compressionTimeS = TRECH_PARAMETER("compression_time_s");
const holdTimeS = TRECH_PARAMETER("hold_time_s");
const M = Math.round(TRECH_PARAMETER("molecules_per_slab"));

// ---- apparatus -----------------------------------------------------------------------------------
const BORE_RADIUS_MM = 25.0, STROKE0_MM = 200.0, WALL_MM = 5.0, PLATE_MM = 10.0;
const FACE_AREA_M2 = Math.PI * Math.pow(BORE_RADIUS_MM * 1e-3, 2);
const L0_M = STROKE0_MM * 1e-3;
const V0_M3 = FACE_AREA_M2 * L0_M;
const K_SLABS = 16;
const CORE = { first: 3, last: K_SLABS - 4 };       // slabs the walls cannot reach during the stroke
const T_WALL = T0;                                    // the cylinder sat with the gas at T0

// ---- schedule (one Geant4 event per macro step) -------------------------------------------------
// Preparation takes no physical time: two events of 80 relaxation substeps each, so the stroke
// (and with it every authored law) starts at event 3.
const PREP_EVENTS = 2, COMP_EVENTS = 100, HOLD_EVENTS = 120;
const PREP_SUBSTEPS = 80, COMP_SUBSTEPS = 4, HOLD_SUBSTEPS = 2;
const WINDOW_SUBSTEPS = 40;      // frozen-time sampling at the end of the stroke (no time elapses)
const PREP_SAMPLES = 40;          // the last 40 preparation substeps are sampled
const TOTAL_EVENTS = PREP_EVENTS + COMP_EVENTS + HOLD_EVENTS;
// "No physical time": the fill rested at T0 long enough for every mode to relax. ln of a number of
// relaxing collisions large enough to saturate the attempt, inside the operator's trained range.
const LN_COLLISIONS_RESTED = 20.0;

const RELAX_ROLE = "internal_level_relaxation", RELAX_MODEL = "gas_level_relaxation_operator";
const COND_ROLE = "gas_transport_property", COND_MODEL = "gas_conductivity_operator";

// ---- the gas as Geant4 builds it: explicit isotopes, one molecule stoichiometry ------------------
const components = [];
for (const a of GAS.atoms) {
  const c = components.find((x) => x.element === a.symbol && x.massNumber === a.massNumber);
  if (c) c.atoms += 1; else components.push({ element: a.symbol, atoms: 1, massNumber: a.massNumber });
}
// Fill density from the declared amount and the nominal mass numbers; Geant4's own number density
// (from its isotope masses) is the record the hooks use.
const nominalMolarMassG = GAS.atoms.reduce((s, a) => s + a.massNumber, 0);
const fillDensityGcm3 = fillMol * nominalMolarMassG / (V0_M3 * 1e6);
const GAS_MATERIAL = "fill_gas_" + gasName;

// ---- molecular state ------------------------------------------------------------------------------
function buildState(ctx) {
  const probe = ctx.materials && ctx.materials[GAS_MATERIAL];
  if (!probe || !probe.available) throw new Error("missing the Geant4 material probe of " + GAS_MATERIAL);
  const masses = GAS.atoms.map((a) => {
    const row = probe.elements.find((e) => e.symbol === a.symbol && e.isotopes &&
      e.isotopes.length === 1 && e.isotopes[0].a === a.massNumber);
    if (!row) throw new Error("Geant4 probe lacks " + a.symbol + "-" + a.massNumber);
    return row.isotopes[0].atomic_mass_amu;
  });
  const lad = LEVELS.ladder({ name: GAS.formula, atoms: GAS.atoms, linear: GAS.linear,
    exchanged_nuclear_spin: GAS.exchanged_nuclear_spin, vibrations: GAS.vibrations }, masses);
  const first = GAS.atoms[0].symbol;
  const perMolecule = GAS.atoms.filter((a) => a.symbol === first).length;
  const moleculesPerM3 = probe.numberDensityPerCm3[first] / perMolecule * 1e6;
  const nReal = moleculesPerM3 * V0_M3;
  const N = K_SLABS * M;
  // Nuclear-spin classes are frozen spin isomers: the fill holds their normal (high-temperature)
  // mixture, assigned to fixed molecules in every slab. Every molecule starts in its ground level.
  const cls = new Int32Array(N);
  for (let s = 0; s < K_SLABS; s++) {
    let i = 0;
    lad.classes.forEach((c, ci) => {
      const count = ci === lad.classes.length - 1 ? M - i : Math.round(M * c.normalFraction);
      for (let j = 0; j < count; j++) cls[s * M + i + j] = ci;
      i += count;
    });
  }
  const modes = lad.modes.map((mode) => {
    const declared = mode.kind === "rotor" ? { collision_number: GAS.rotation_collision_number }
      : GAS.vibrations.find((v) => v.name === mode.name);
    // Jump sizes: powers of 3 up to the populated ladder width at T0, so wide rotational ladders
    // relax in a few calls. Each size is its own symmetric proposal; detailed balance holds for each.
    const width = mode.kind === "rotor"
      ? Math.sqrt(T0 / mode.rotationalConstantK) / (lad.classes[0].jStep || 1)
      : Math.max(1, T0 / mode.thetaK);
    const steps = [1];
    while (steps[steps.length - 1] * 3 <= width) steps.push(steps[steps.length - 1] * 3);
    return { mode, steps, collisionNumber: declared.collision_number,
             quanta: new Array(N).fill(0),
             tables: lad.classes.map(() => ({ e: [], g: [] })) };
  });
  return {
    initialized: true, lad, masses, nReal, nPerSlab: nReal / K_SLABS, N, cls, modes,
    moleculesPerM3,
    tTr: new Float64Array(K_SLABS).fill(T0),
    len: new Float64Array(K_SLABS).fill(L0_M / K_SLABS),
    lambda: new Float64Array(K_SLABS + 1).fill(0),
    event: 0, timeS: 0,
    workJ: 0, heatToWallsJ: 0, u0J: null,
    counts: { relaxInferences: 0, relaxOutOfDomain: 0, relaxDraws: 0, jumps: 0, rejectedAvailability: 0,
              hazardsClamped: 0, balanceNonFinite: 0, condInferences: 0, condOutOfDomain: 0,
              balanceAcceptanceSum: 0, balanceElements: 0, reactCalls: 0 },
    prepSamples: [], window: [], holdTrace: [], frames: 0, chartsDeclared: false
  };
}

function table(st, m, ci, q) {
  const t = m.tables[ci], cls = st.lad.classes[ci];
  while (t.e.length <= q) {
    const k = t.e.length;
    t.e.push(LEVELS.levelEnergyK(m.mode, cls, k));
    t.g.push(LEVELS.lnDegeneracy(m.mode, cls, k));
  }
  return t;
}

// Internal energy of one molecule (K).
function internalEnergyK(st, i) {
  let e = 0;
  for (const m of st.modes) e += table(st, m, st.cls[i], m.quanta[i]).e[m.quanta[i]];
  return e;
}

// ---- relaxation: one ctx.react call per mode and jump size ----------------------------------------
// Hard-sphere collision rate of one molecule (authored kinetic input, see the header).
function collisionRatePerS(st, s) {
  const m = st.lad.massAmu * LEVELS.CONSTANTS.amuKg;
  const sigma = GAS.collision_diameter_angstrom * 1e-10;
  const n = st.nPerSlab / (FACE_AREA_M2 * st.len[s]);
  const vbar = Math.sqrt(8 * LEVELS.CONSTANTS.kBJK * st.tTr[s] / (Math.PI * m));
  return Math.SQRT2 * n * Math.PI * sigma * sigma * vbar;
}
function relaxSubstep(ctx, st, dtS) {
  const N = st.N;
  const lnN = new Float64Array(N), up = new Float64Array(N), down = new Float64Array(N);
  if (dtS > 0) ctx.authored("gas_compression_heat.hard_sphere_collision_rate");
  const rates = dtS > 0 ? Array.from({ length: K_SLABS }, (_, s) => collisionRatePerS(st, s)) : null;
  for (const m of st.modes) {
    for (const k of m.steps) {
      const dtCall = dtS / m.steps.length;
      for (let i = 0; i < N; i++) {
        const s = (i / M) | 0, ci = st.cls[i], q = m.quanta[i];
        const t = table(st, m, ci, q + k), T = st.tTr[s];
        lnN[i] = rates ? Math.log(rates[s] * dtCall / m.collisionNumber) : LN_COLLISIONS_RESTED;
        up[i] = (t.g[q + k] - t.g[q]) - (t.e[q + k] - t.e[q]) / T;
        down[i] = q >= k ? (t.g[q - k] - t.g[q]) - (t.e[q - k] - t.e[q]) / T : 0;
      }
      const before = m.quanta.slice();
      const report = ctx.react({
        dt: dtCall,
        species: ["quanta"],
        state: { quanta: m.quanta },
        aux: { ln_relaxing_collisions: lnN, log_balance_up: up, log_balance_down: down },
        channels: [
          { name: "up", delta: { quanta: k }, log_balance: "log_balance_up" },
          { name: "down", delta: { quanta: -k }, log_balance: "log_balance_down" }
        ],
        conservation: [],
        operator_role: RELAX_ROLE
      });
      if (!report || !report.ran || !report.transitionSchemaValid || !report.hazardSchemaValid ||
          report.hazardMode !== "uniform") {
        throw new Error("gas_compression_heat needs the ctx.react level-relaxation operator " +
                        "(predictive mode, " + RELAX_MODEL + ")");
      }
      // Book every accepted jump's energy against its slab's translational energy (first law).
      for (let i = 0; i < N; i++) {
        if (m.quanta[i] === before[i]) continue;
        const t = table(st, m, st.cls[i], Math.max(m.quanta[i], before[i]));
        st.tTr[(i / M) | 0] -= (t.e[m.quanta[i]] - t.e[before[i]]) / (1.5 * M);
      }
      const c = st.counts;
      c.reactCalls += 1;
      c.relaxInferences += report.inferenceCount || 0;
      c.relaxOutOfDomain += report.outOfDomainInferences || 0;
      c.relaxDraws += report.drawCount || 0;
      c.jumps += report.transitionsAccepted || 0;
      c.rejectedAvailability += report.rejectedAvailability || 0;
      c.hazardsClamped += report.hazardsClamped || 0;
      for (const ch of report.channels || []) {
        if (!ch.detailedBalance) continue;
        c.balanceNonFinite += ch.detailedBalance.nonFinite || 0;
        c.balanceAcceptanceSum += (ch.detailedBalance.meanAcceptance || 0) * (ch.detailedBalance.elements || 0);
        c.balanceElements += ch.detailedBalance.elements || 0;
      }
    }
  }
}

// ---- measured state ---------------------------------------------------------------------------
// Per slab: mean internal energy per mode and the internal heat capacity from the fluctuation of
// the slab's own internal energies, c_int = Var(E_int) / T^2 (both measured on the populations the
// engine produced).
function slabStats(st, s) {
  const perMode = st.modes.map(() => 0);
  let sum = 0, sum2 = 0;
  for (let i = s * M; i < (s + 1) * M; i++) {
    let e = 0;
    st.modes.forEach((m, mi) => {
      const v = table(st, m, st.cls[i], m.quanta[i]).e[m.quanta[i]] - table(st, m, st.cls[i], 0).e[0];
      perMode[mi] += v; e += v;
    });
    sum += e; sum2 += e * e;
  }
  const mean = sum / M, varE = Math.max(0, sum2 / M - mean * mean);
  return { perMode: perMode.map((v) => v / M), meanInternalK: mean,
           internalHeatCapacityK: varE / (st.tTr[s] * st.tTr[s]) };
}

function gasEnergyJ(st) {
  let e = 0;
  for (let s = 0; s < K_SLABS; s++) e += 1.5 * st.tTr[s] * M;
  for (let i = 0; i < st.N; i++) e += internalEnergyK(st, i);
  return e * LEVELS.CONSTANTS.kBJK * st.nPerSlab / M;
}

function coreMeanT(st) {
  let t = 0;
  for (let s = CORE.first; s <= CORE.last; s++) t += st.tTr[s];
  return t / (CORE.last - CORE.first + 1);
}

// ---- compression: mechanical equilibrium + first-law piston work ---------------------------------
// The piston compresses every slab by the same fraction. A slab whose volume changes reversibly
// trades translational energy for work: T_tr V^(2/3) is conserved (dE_tr = -p_tr dV, the authored
// ideal-gas first law), and that is the only work the piston does. Then the slabs, whose pressures
// p = N k T_tr / V the walls and the relaxation have made unequal, settle to one pressure inside
// the fixed length: lengths follow temperatures, each slab moves along its own adiabat, and the
// energy the parcels' motion carries dissipates back into the gas as heat (shared in proportion to
// T_tr, which keeps the pressures equal). Equalisation exchanges no work with the piston.
function setTotalLength(ctx, st, lengthM) {
  ctx.authored("gas_compression_heat.translational_piston_work");
  const capacity = 1.5 * LEVELS.CONSTANTS.kBJK * st.nPerSlab;
  let lenSum = 0;
  for (let s = 0; s < K_SLABS; s++) lenSum += st.len[s];
  const f = lengthM / lenSum;
  if (f !== 1) {
    for (let s = 0; s < K_SLABS; s++) {
      const t1 = st.tTr[s] * Math.pow(f, -2 / 3);
      st.workJ += capacity * (t1 - st.tTr[s]);
      st.tTr[s] = t1;
      st.len[s] *= f;
    }
  }
  let before = 0;
  for (let s = 0; s < K_SLABS; s++) before += st.tTr[s];
  for (let iter = 0; iter < 6; iter++) {
    let tSum = 0;
    for (let s = 0; s < K_SLABS; s++) tSum += st.tTr[s];
    for (let s = 0; s < K_SLABS; s++) {
      const target = lengthM * st.tTr[s] / tSum;
      st.tTr[s] *= Math.pow(st.len[s] / target, 2 / 3);
      st.len[s] = target;
    }
  }
  let after = 0;
  for (let s = 0; s < K_SLABS; s++) after += st.tTr[s];
  for (let s = 0; s < K_SLABS; s++) st.tTr[s] *= before / after;
}

// ---- heat dispersion: learned face conductivity + finite-volume flux ------------------------------
function updateConductivity(ctx, st) {
  const faces = K_SLABS + 1;
  const stats = Array.from({ length: K_SLABS }, (_, s) => slabStats(st, s));
  const faceT = new Float64Array(faces), faceC = new Float64Array(faces);
  for (let f = 0; f < faces; f++) {
    const a = Math.max(0, f - 1), b = Math.min(K_SLABS - 1, f);
    const ta = f === 0 ? T_WALL : st.tTr[a], tb = f === K_SLABS ? T_WALL : st.tTr[b];
    faceT[f] = 0.5 * (ta + tb);
    faceC[f] = 0.5 * (stats[a].internalHeatCapacityK + stats[b].internalHeatCapacityK);
  }
  const lambda = Array.from(st.lambda);
  const report = ctx.evolve({
    dt: 0,
    fields: [{ name: "conductivity_w_mk", min: 0, max: 100 }],
    state: { conductivity_w_mk: lambda },
    aux: { face_temperature_k: faceT, internal_heat_capacity_k: faceC },
    context: { molecular_mass_u: st.lad.massAmu, collision_diameter_angstrom: GAS.collision_diameter_angstrom },
    operator_role: COND_ROLE
  });
  if (!report || !report.ran) {
    throw new Error("gas_compression_heat needs the ctx.evolve gas conductivity operator (" + COND_MODEL + ")");
  }
  st.counts.condInferences += report.inferenceCount || 0;
  st.counts.condOutOfDomain += report.outOfDomainInferences || 0;
  for (let f = 0; f < faces; f++) st.lambda[f] = lambda[f];
  return stats;
}

function conduct(ctx, st, dtS) {
  if (dtS <= 0) return;
  ctx.authored("gas_compression_heat.face_heat_flux");
  const kB = LEVELS.CONSTANTS.kBJK;
  const capacity = 1.5 * kB * st.nPerSlab;          // translational heat capacity of a slab (J/K)
  const conductance = new Float64Array(K_SLABS + 1);
  let gMax = 0;
  for (let f = 0; f <= K_SLABS; f++) {
    const d = f === 0 ? 0.5 * st.len[0] : f === K_SLABS ? 0.5 * st.len[K_SLABS - 1]
      : 0.5 * (st.len[f - 1] + st.len[f]);
    conductance[f] = st.lambda[f] * FACE_AREA_M2 / d;
    gMax = Math.max(gMax, conductance[f]);
  }
  // Explicit stability (numerical machinery): every substep moves less than a quarter of a slab's
  // translational energy difference.
  const n = Math.max(1, Math.ceil(dtS / (0.25 * capacity / (2 * gMax))));
  const h = dtS / n;
  for (let it = 0; it < n; it++) {
    // W carried across face f from its right side (slab f, or the piston) to its left side
    // (slab f-1, or the head).
    const flow = new Float64Array(K_SLABS + 1);
    for (let f = 0; f <= K_SLABS; f++) {
      const ta = f === 0 ? T_WALL : st.tTr[f - 1];
      const tb = f === K_SLABS ? T_WALL : st.tTr[f];
      flow[f] = conductance[f] * (tb - ta);
    }
    for (let s = 0; s < K_SLABS; s++) st.tTr[s] += h * (flow[s + 1] - flow[s]) / capacity;
    st.heatToWallsJ += h * (flow[0] - flow[K_SLABS]);   // into the head and the piston
  }
}

// ---- the event loop ----------------------------------------------------------------------------------
function lengthAt(event) {
  if (event <= PREP_EVENTS) return L0_M;
  const k = Math.min(1, (event - PREP_EVENTS) / COMP_EVENTS);
  return L0_M * (1 - (1 - 1 / compressionRatio) * k);
}

function snapshotModes(st) {
  const stats = Array.from({ length: K_SLABS }, (_, s) => slabStats(st, s));
  const core = stats.slice(CORE.first, CORE.last + 1);
  const mean = (f) => core.reduce((a, x) => a + f(x), 0) / core.length;
  return {
    core_temperature_k: coreMeanT(st),
    core_length_m: st.len.slice(CORE.first, CORE.last + 1).reduce((a, b) => a + b, 0),
    mode_energy_k: st.modes.map((m, mi) => mean((x) => x.perMode[mi])),
    internal_heat_capacity_k: mean((x) => x.internalHeatCapacityK)
  };
}

function batchMean(samples, key, batches) {
  const values = samples.map((x) => x[key]);
  const n = values.length, size = Math.floor(n / batches);
  const means = [];
  for (let b = 0; b < batches; b++) {
    let s = 0;
    for (let i = b * size; i < (b + 1) * size; i++) s += values[i];
    means.push(s / size);
  }
  const mean = means.reduce((a, v) => a + v, 0) / batches;
  const varB = means.reduce((a, v) => a + (v - mean) * (v - mean), 0) / (batches - 1);
  return { mean, standard_error: Math.sqrt(varB / batches) };
}

globalThis.TRECH_HOOKS = {
  onInit(ctx) {
    ctx.emit("scenario", {
      kind: SCENARIO, gas: gasName, label: GAS.label, structure: GAS,
      fill_amount_mol: fillMol, fill_density_g_cm3: fillDensityGcm3,
      initial_temperature_k: T0, wall_temperature_k: T_WALL, compression_ratio: compressionRatio,
      compression_time_s: compressionTimeS, hold_time_s: holdTimeS,
      slabs: K_SLABS, molecules_per_slab: M, core_slabs: CORE,
      bore_radius_mm: BORE_RADIUS_MM, initial_stroke_mm: STROKE0_MM,
      events: { preparation: PREP_EVENTS, compression: COMP_EVENTS, hold: HOLD_EVENTS },
      engine_paths: {
        level_relaxation: "ctx.react " + RELAX_ROLE + " (learned attempt odds) + log_balance (engine detailed balance)",
        heat_dispersion: "ctx.evolve " + COND_ROLE + " (learned face conductivity)"
      },
      authored_laws: ["translational piston work (ideal-gas first law)", "hard-sphere collision rate",
                      "finite-volume face heat flux"]
    });
  },
  onEventStart(ctx) {
    if (!ctx.event) return;
    if (!ctx.state.initialized) Object.assign(ctx.state, buildState(ctx));
    const st = ctx.state;
    st.event += 1;
    const ev = st.event;
    const phase = ev <= PREP_EVENTS ? "preparation" : ev <= PREP_EVENTS + COMP_EVENTS ? "compression" : "hold";

    if (phase === "preparation") {
      for (let k = 0; k < PREP_SUBSTEPS; k++) {
        relaxSubstep(ctx, st, 0);
        st.tTr.fill(T0);      // the fill rests against the walls at T0 (initial condition)
        if ((ev - 1) * PREP_SUBSTEPS + k >= PREP_EVENTS * PREP_SUBSTEPS - PREP_SAMPLES) {
          st.prepSamples.push(snapshotModes(st));
        }
      }
      if (ev === PREP_EVENTS) {
        updateConductivity(ctx, st);
        st.u0J = gasEnergyJ(st);
        // The core's energy per molecule when the hold at T0 is released: one finite-ensemble draw
        // of the internal populations (each mode measured from its class's ground level). The
        // stroke conserves this energy plus the work, so the reference isentrope starts from it.
        const release = snapshotModes(st);
        st.release = { core_internal_energy_k: release.mode_energy_k.reduce((a, b) => a + b, 0),
                       core_translational_temperature_k: release.core_temperature_k };
      }
    } else if (phase === "compression") {
      const dt = compressionTimeS / COMP_EVENTS;
      setTotalLength(ctx, st, lengthAt(ev));
      for (let k = 0; k < COMP_SUBSTEPS; k++) {
        conduct(ctx, st, dt / COMP_SUBSTEPS);
        relaxSubstep(ctx, st, dt / COMP_SUBSTEPS);
      }
      st.timeS += dt;
      updateConductivity(ctx, st);
      if (ev === PREP_EVENTS + COMP_EVENTS) {
        // Frozen-time sampling of the compressed state: relaxation steps with no elapsed time (the
        // internal modes relax in nanoseconds, the walls act over seconds).
        for (let k = 0; k < WINDOW_SUBSTEPS; k++) {
          relaxSubstep(ctx, st, 0);
          st.window.push(snapshotModes(st));
        }
        st.endOfStroke = {
          time_s: st.timeS, energy_j: gasEnergyJ(st), work_j: st.workJ, heat_to_walls_j: st.heatToWallsJ,
          wall_slab_temperature_k: [st.tTr[0], st.tTr[K_SLABS - 1]]
        };
      }
    } else {
      const dt = holdTimeS / HOLD_EVENTS;
      setTotalLength(ctx, st, lengthAt(ev));   // cooling slabs contract, the core expands
      for (let k = 0; k < HOLD_SUBSTEPS; k++) {
        conduct(ctx, st, dt / HOLD_SUBSTEPS);
        relaxSubstep(ctx, st, dt / HOLD_SUBSTEPS);
      }
      st.timeS += dt;
      updateConductivity(ctx, st);
      st.holdTrace.push({ time_s: st.timeS, core_temperature_k: coreMeanT(st),
                          heat_to_walls_j: st.heatToWallsJ });
    }

    TRECH_VIEWS[SCENARIO].emitFrame(ctx, st, phase, {
      helpers, K_SLABS, M, T0, T_WALL, BORE_RADIUS_MM, PREP_EVENTS, COMP_EVENTS, lengthAt, coreMeanT
    });

    if (ev === TOTAL_EVENTS) emitSummary(ctx, st);
  }
};

function emitSummary(ctx, st) {
  const prepT = st.prepSamples;
  const modeNames = st.modes.map((m) => m.mode.name);
  const prepModes = modeNames.map((_, mi) => batchMean(prepT.map((x) => ({ v: x.mode_energy_k[mi] })), "v", 5));
  const prepCint = batchMean(prepT, "internal_heat_capacity_k", 5);
  const endT = batchMean(st.window, "core_temperature_k", 8);
  // The core slabs' own compression: heat leaving the wall slabs lowers the pressure, so the core
  // ends slightly less compressed than the cylinder. Preparation holds every slab at L0 / K.
  const coreLength0 = (CORE.last - CORE.first + 1) * L0_M / K_SLABS;
  const coreRatio = coreLength0 / batchMean(st.window, "core_length_m", 8).mean;
  const endModes = modeNames.map((_, mi) => batchMean(st.window.map((x) => ({ v: x.mode_energy_k[mi] })), "v", 8));
  const endCint = batchMean(st.window, "internal_heat_capacity_k", 8);
  const uEnd = gasEnergyJ(st);
  const ledgerResidual = uEnd - st.u0J - st.workJ + st.heatToWallsJ;
  const holdEnd = st.holdTrace[st.holdTrace.length - 1];
  const c = st.counts;
  const data = {
    gas: gasName, label: GAS.label, formula: GAS.formula,
    geant4: { material: GAS_MATERIAL, atomic_masses_amu: st.masses, molecular_mass_amu: st.lad.massAmu,
              molecules_per_m3: st.moleculesPerM3, molecules_in_cylinder: st.nReal },
    ladder: { classes: st.lad.classes.map((x, ci) => ({ name: x.name, normal_fraction: x.normalFraction,
                assigned_fraction: st.cls.filter((v) => v === ci).length / st.N, j_step: x.jStep })),
              modes: st.modes.map((m) => ({ name: m.mode.name, kind: m.mode.kind,
                rotational_constant_k: m.mode.rotationalConstantK || null, theta_k: m.mode.thetaK || null,
                degeneracy: m.mode.degeneracy || null, jump_sizes: m.steps })) },
    conditions: { initial_temperature_k: T0, wall_temperature_k: T_WALL, compression_ratio: compressionRatio,
                  compression_time_s: compressionTimeS, hold_time_s: holdTimeS,
                  slabs: K_SLABS, molecules_per_slab: M, core_slabs: [CORE.first, CORE.last] },
    preparation: { temperature_k: T0, mode_names: modeNames, release: st.release,
                   mode_energy_k: prepModes.map((x) => x.mean),
                   mode_energy_standard_error_k: prepModes.map((x) => x.standard_error),
                   internal_heat_capacity_k: prepCint.mean,
                   internal_heat_capacity_standard_error_k: prepCint.standard_error },
    end_of_stroke: Object.assign({
      core_temperature_k: endT.mean, core_temperature_standard_error_k: endT.standard_error,
      core_volume_ratio: coreRatio,
      effective_gamma: 1 + Math.log(endT.mean / T0) / Math.log(coreRatio),
      mode_energy_k: endModes.map((x) => x.mean),
      internal_heat_capacity_k: endCint.mean, internal_heat_capacity_standard_error_k: endCint.standard_error
    }, st.endOfStroke),
    hold: { core_temperature_k: holdEnd.core_temperature_k, heat_to_walls_j: holdEnd.heat_to_walls_j,
            trace: st.holdTrace.filter((_, i) => i % 6 === 5 || i === st.holdTrace.length - 1) },
    energy_ledger: { initial_gas_energy_j: st.u0J, final_gas_energy_j: uEnd, piston_work_j: st.workJ,
                     heat_to_walls_j: st.heatToWallsJ, residual_j: ledgerResidual,
                     relative_residual: Math.abs(ledgerResidual) / Math.max(1e-30, st.workJ) },
    operators: {
      level_relaxation: { model: RELAX_MODEL, calls: c.reactCalls, inferences: c.relaxInferences,
                          out_of_domain: c.relaxOutOfDomain, draws: c.relaxDraws, jumps: c.jumps,
                          rejected_availability: c.rejectedAvailability, hazards_clamped: c.hazardsClamped,
                          detailed_balance_mean_acceptance: c.balanceElements ? c.balanceAcceptanceSum / c.balanceElements : null,
                          detailed_balance_non_finite: c.balanceNonFinite },
      conductivity: { model: COND_MODEL, inferences: c.condInferences, out_of_domain: c.condOutOfDomain,
                      final_face_conductivity_w_mk: Array.from(st.lambda) }
    }
  };
  data.validation = TRECH_CHECKS[SCENARIO].checks0(data, st.lad);
  ctx.emit("gas_compression_summary", data);
}

globalThis.TRECH_CONFIG = {
  environment: { worldSizeMm: units.cm(40.0), worldMaterial: "G4_AIR", temperatureK: T0 },
  beam: { particle: "geantino", energyMeV: 0.0, direction: [0, 0, 1] },
  run: { nEvents: TOTAL_EVENTS, seed: 20261210, threads: 1 },
  determinism: { mode: "predictive" },
  system: { enable: true, mode: "steady_state", frame: "point_agnostic", ensemble: "gas_compression_heat" },
  materials: [{ name: GAS_MATERIAL, densityGcm3: fillDensityGcm3, components }],
  materialProbe: { enable: true, includeIsotopes: true, materials: [GAS_MATERIAL] },
  geometry: {
    volumes: [
      geometry.tubeVolume({ name: "gas_column", material: GAS_MATERIAL,
        innerRadiusMm: 0.0, outerRadiusMm: BORE_RADIUS_MM, lengthMm: STROKE0_MM,
        positionMm: [0, 0, 0], tags: ["gas", "compression", gasName] }),
      geometry.tubeVolume({ name: "ptfe_barrel", material: "G4_TEFLON",
        innerRadiusMm: BORE_RADIUS_MM, outerRadiusMm: BORE_RADIUS_MM + WALL_MM, lengthMm: STROKE0_MM + 2 * PLATE_MM,
        positionMm: [0, 0, 0], tags: ["apparatus", "insulating_barrel"] }),
      geometry.tubeVolume({ name: "steel_head", material: "G4_STAINLESS-STEEL",
        innerRadiusMm: 0.0, outerRadiusMm: BORE_RADIUS_MM, lengthMm: PLATE_MM,
        positionMm: [0, 0, -(STROKE0_MM + PLATE_MM) / 2], tags: ["apparatus", "wall"] }),
      geometry.tubeVolume({ name: "steel_piston", material: "G4_STAINLESS-STEEL",
        innerRadiusMm: 0.0, outerRadiusMm: BORE_RADIUS_MM, lengthMm: PLATE_MM,
        positionMm: [0, 0, (STROKE0_MM + PLATE_MM) / 2], tags: ["apparatus", "piston", "initial_position"] })
    ]
  },
  models: [
    { name: RELAX_MODEL, scale: "atomic", operator_role: RELAX_ROLE,
      path: "data/gas_compression/gas_level_relaxation_operator.json" },
    { name: COND_MODEL, scale: "nano", operator_role: COND_ROLE,
      required_context_keys: ["molecular_mass_u", "collision_diameter_angstrom"],
      path: "data/gas_compression/gas_conductivity_operator.json" }
  ],
  hooks: { maxStepCallbacks: 1, maxEmitsPerCallback: 8, maxEmitPayloadBytes: 1048576 }
};
