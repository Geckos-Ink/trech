// Validation scenario: Osmotic Dehydration via Dimensional & Polarity Exclusion.
// See docs/scenarios/testscenario_osmotic-todo.md.
//
// The TRECH C++ runtime (Geant4 transport + provenance) drives a deterministic
// event lifecycle. We piggyback a coarse-grained 3D molecular-dynamics tick
// inside the JS hook layer using ctx.state and ctx.rng so that:
//   - every onEventStart firing advances the membrane/particle system by one
//     simulation time unit (t);
//   - water / solute populations on both sides of the membrane are emitted
//     deterministically to trech_hook_emits.jsonl for inspection;
//   - osmotic shift, membrane crenation and pressure are observable as
//     emergent trends.
//
// This models a biological cell in a hypertonic bath. The cell is a closed,
// selectively permeable lipid membrane in three dimensions:
//
//   * H2O  (small, correctly polarized) passes the channel pores and is
//     expelled outward by the concentration gradient -> the cell dehydrates;
//   * glucose (large) is excluded by dimension and bounces off the wall;
//   * ions  (small, but WRONG polarity) fit the pore geometrically yet are
//     rejected by the channel's polarity gate -- the membrane expels these
//     "wrong polarized" molecules even though they would fit dimensionally.
//
// The membrane is a triangulated sphere whose vertices move radially and
// overdamped under (a) the MEASURED pressure difference across it -- the
// collision impulses the particles deliver per unit area on each side --,
// (b) near-conservation of the lipid AREA (bilayers barely stretch) and (c)
// bending. Nothing prescribes the volume: as water leaves through the pores,
// the impermeant glucose/ions outside out-hit those inside, the net inward
// pressure shrinks the cell until the two sides balance (van 't Hoff
// equilibrium, set by the impermeant solute ratio), and because the area
// cannot shrink with the volume, the excess membrane folds. The crenated shape
// EMERGES from those constraints and the seeded per-vertex irregularity -- no
// lobe count, pattern, depth or target volume is prescribed. Particles collide
// with, cross, and are swept by the ACTUAL deformed membrane.
//
// Physics source (`physics_source`, default `operator`): the particle motion
// response (the Langevin velocity refresh) is a learned micro `ctx.evolve` operator and
// channel passage is a learned micro `ctx.react` operator that decides, from the
// particle's size and polarity and the channel's declared width and polarity,
// whether a molecule at a pore crosses. JS keeps the declared structure (pore
// placement, channel width/polarity, species size/polarity), the bath walls,
// the membrane reflection and pressure scoring. The retired JS laws are
// `reference*` and run only with `physics_source=reference`. The membrane's
// pressure/area/bending response is a learned micro `ctx.evolve` operator
// (`membrane_source=operator`, the default since 2026-12-05; migration ledger
// row 6): one call per substep gives every vertex's radial rate from the
// engine-computed mesh geometry, the measured pressures and the membrane's
// declared constants. The retired law is `referenceIntegrateMembrane`, reachable
// with `membrane_source=reference` or `physics_source=reference`
// (docs/scenarios/testscenario_osmotic-todo.md).
//
// The scenario is reproducible because both Geant4 and the hook RNG are
// seeded; no wall-clock or external state is consulted.

TRECH_INCLUDE("../../../js/trech_helpers.js");
const helpers = globalThis.TRECH_HELPERS;
if (!helpers) {
  throw new Error("TRECH_HELPERS not available; include trech_helpers.js");
}

const units = helpers.units;
const geometry = helpers.geometry;

const physicsSource = TRECH_PARAMETER("physics_source");
const harvestMembraneTeacher = TRECH_PARAMETER("harvest_membrane_teacher");
// The reference path is strict (no inference), so it always runs the retired membrane law.
const membraneSource = physicsSource === "operator" ? TRECH_PARAMETER("membrane_source") : "reference";
// Validation only: advance a second membrane by the retired law under the same measured pressures
// and grade the operator's membrane against it (off the decision path; operator membrane only).
const shadowMembraneTeacher = membraneSource === "operator" && TRECH_PARAMETER("shadow_membrane_teacher");
const MEMBRANE_TRACE = TRECH_TRACE.channel("osmotic_membrane");
const THERMOSTAT_MODEL = "osmotic_thermostat_operator";
const CROSSING_MODEL = "osmotic_crossing_operator";
const THERMOSTAT_ROLE = "osmotic_particle_motion";
const CROSSING_ROLE = "osmotic_channel_passage";
const MEMBRANE_MODEL = "osmotic_membrane_operator";
const MEMBRANE_ROLE = "osmotic_membrane_response";
const OSMOTIC_ELEMENT_KIND = "osmotic_solute";

// --- Simulation parameters (relative units per docs/scenarios/testscenario_osmotic-todo.md) ---
// Velocity / time units are chosen so a "tick" corresponds to roughly the
// time for a water molecule to travel its own diameter (the scenario doc's
// coarse-grained convention).
const SCENARIO = {
  // Cubic bath; the half-size keeps the outside/inside volume ratio (~4.6) of
  // the historical planar bath (~4.8), so the hypertonic balance is unchanged.
  domainHalfSize: 40.0,
  cellRadius: 28.0,
  // Channel pores: caps on the sphere covering the same ~38% of the membrane as
  // the historical twelve 0.2 rad arcs covered of the planar ring.
  poreCount: 24,
  poreHalfAngle: 0.253,
  waterRadius: 0.5,
  glucoseRadius: 1.75,
  ionRadius: 0.45,
  waterMass: 1.0,
  glucoseMass: 10.0,
  ionMass: 1.2,
  temperatureK: 310.0,
  kB: 8.617333262e-5,
  dt: 1.0,
  waterMeanSpeed: 0.9,
  glucoseMeanSpeed: 0.28,
  thermostatCoupling: 0.04,
  thermalEnergyToleranceFactor: 2.5,
  initialInsideWater: 90,
  initialInsideGlucose: 10,
  initialOutsideWater: 12,
  initialOutsideGlucose: 88,
  // Wrong-polarized solute: small enough to fit the pore, but the channel
  // rejects them. Kept off the H2O/glucose tallies (a separate species) so the
  // osmosis statistics that the validation case asserts are untouched.
  initialInsideIon: 7,
  initialOutsideIon: 18,
  pressureWindowEvents: 25,
  emitParticleSnapshotEvery: 50,
  // Denser viz snapshots while the cell is actively dehydrating/crenating.
  denseSnapshotUntil: 1500,
  denseSnapshotEvery: 25,
  // --- Triangulated membrane (icosphere, radial degrees of freedom) ---
  membraneSubdivisions: 3,        // 642 vertices
  // Pressure seen by the membrane: an exponential average of the per-tick
  // collision impulse per unit area on each side (~200-tick memory: a few dozen
  // impermeant particles make single-tick pressures very noisy).
  pressureRelaxation: 0.005,
  // Overdamped radial mobility per unit net pressure (the membrane's drag).
  // The four membrane constants are declared material properties (typed parameters, defaults
  // 1000 / 3.0 / 0.004 / 6.0) so teacher runs can cover several membrane conditions.
  membranePressureMobility: TRECH_PARAMETER("membrane_pressure_mobility"),
  membraneAreaStiffness: TRECH_PARAMETER("membrane_area_stiffness"),  // energy weight of (A/A0 - 1)^2
  membraneBendStiffness: TRECH_PARAMETER("membrane_bend_stiffness"),  // weight of sum (rho_i - mean nbr rho)^2
  membraneMobility: TRECH_PARAMETER("membrane_mobility"),             // overdamped radial mobility
  membraneSubsteps: 6,
  membraneJitter: 0.004,          // seeded per-vertex irregularity (breaks symmetry)
  membraneRadiusMin: 0.45,        // hard clamp (fraction of R0) -> never inverts
  membraneRadiusMax: 1.25
};

// Number of Geant4 events == number of MD ticks. The four phase boundaries
// (50, 500, 5000, plateau) are explicit in the scenario doc; 6000 ticks let us
// observe thermalization, probing, macroscopic flux, and approach to
// equilibrium without exploding output volume.
const TOTAL_TICKS = 6000;

const containerHalfMm = units.cm(0.2);
const containerVolumeMm3 = Math.pow(containerHalfMm * 2.0, 3);
const waterMaterial = helpers.materialRegistry.fromPreset("water", {
  densityGcm3: 0.997
});

const cfg = {
  environment: {
    worldSizeMm: units.cm(1.0),
    worldMaterial: helpers.materialAliases.air,
    temperatureK: SCENARIO.temperatureK,
    pressureAtm: 1.0
  },
  beam: { particle: "geantino", energyMeV: 0.0, direction: [0, 0, 1] },
  // threads:1 -> serial event processing so the MD bath (one tick per event)
  // accumulates deterministically; MT event ordering otherwise varies the net
  // water flux run to run.
  run: { nEvents: TOTAL_TICKS, seed: 31073101, threads: 1 },
  // Operator inference needs predictive mode; the reference path stays byte-reproducible strict.
  determinism: { mode: physicsSource === "operator" ? "predictive" : "strict" },
  system: {
    enable: true,
    mode: "steady_state",
    frame: "point_agnostic",
    ensemble: "osmotic_dehydration_cell",
    volumeMm3: containerVolumeMm3
  },
  materials: [waterMaterial],
  geometry: {
    volumes: [
      geometry.containerBox({
        name: "osmotic_chamber",
        sizeMm: [containerHalfMm * 2, containerHalfMm * 2, containerHalfMm * 2],
        tags: ["chamber", "osmotic"]
      }),
      geometry.boxVolume({
        name: "cytoplasm_proxy",
        material: "water",
        sizeMm: [containerHalfMm, containerHalfMm, containerHalfMm],
        parent: "osmotic_chamber",
        scoreEdep: false,
        tags: ["intracellular", "proxy"]
      })
    ]
  },
  models: physicsSource === "operator" ? [
    {
      name: THERMOSTAT_MODEL,
      scale: "micro",
      operator_role: THERMOSTAT_ROLE,
      element_kind: OSMOTIC_ELEMENT_KIND,
      required_context_keys: ["water_mean_speed", "water_mass_u", "thermostat_coupling"],
      path: "data/discrete_operators/osmotic_thermostat_operator.json"
    },
    {
      name: CROSSING_MODEL,
      scale: "micro",
      operator_role: CROSSING_ROLE,
      element_kind: OSMOTIC_ELEMENT_KIND,
      required_context_keys: ["channel_radius", "channel_polarity"],
      path: "data/discrete_operators/osmotic_crossing_operator.json"
    },
    ...(membraneSource === "operator" ? [{
      name: MEMBRANE_MODEL,
      scale: "micro",
      operator_role: MEMBRANE_ROLE,
      required_context_keys: ["membrane_area", "membrane_area0", "pressure_inside", "pressure_outside",
                              "pressure_mobility", "membrane_mobility", "area_stiffness", "bend_stiffness"],
      path: "data/discrete_operators/osmotic_membrane_operator.json"
    }] : []),
  ] : [],
  hooks: {
    maxStepCallbacks: 1,
    maxEmitsPerCallback: 16,
    maxEmitPayloadBytes: 262144
  }
};
if (harvestMembraneTeacher || shadowMembraneTeacher) {
  cfg.hooks.inputs = Object.assign(harvestMembraneTeacher ? { harvest_membrane_teacher: true } : {},
                                   shadowMembraneTeacher ? { shadow_membrane_teacher: true } : {});
}

// --- Species table and channel structure ------------------------------------
// polarity: +1 == the channel's polarity; -1 == wrong polarity. Which species
// pass is not declared: on the operator path the channel-passage operator
// infers it from these sizes/polarities and the channel's declared width and
// polarity (water fits and matches; glucose is too wide; the ion fits but has
// the wrong polarity).
const SPECIES = {
  h2o: { mass: SCENARIO.waterMass, radius: SCENARIO.waterRadius, polarity: +1 },
  glucose: { mass: SCENARIO.glucoseMass, radius: SCENARIO.glucoseRadius, polarity: -1 },
  ion: { mass: SCENARIO.ionMass, radius: SCENARIO.ionRadius, polarity: -1 }
};
// Channel (aquaporin-like) structure: the widest molecule radius the pore
// admits and the polarity its gate accepts.
const CHANNEL = { radius: 0.6, polarity: +1 };

// --- Coarse-grained MD helpers (closures captured by the hooks) ---
function thermalSpeed(massU) {
  // Per-component velocity scale, rescaled into the scenario's coarse tick
  // units. Heavier particles move slower (1/sqrt(m) ratio preserved).
  return SCENARIO.waterMeanSpeed *
    Math.sqrt(SCENARIO.waterMass / Math.max(massU, 1e-9));
}

function targetMeanKineticEnergy() {
  // Three velocity components drawn from thermalSpeed(m): mean KE is
  // 0.5*m*3*sigma^2, independent of species under this scaling.
  return 1.5 * SCENARIO.waterMass * SCENARIO.waterMeanSpeed * SCENARIO.waterMeanSpeed;
}

const gaussian01 = helpers.random.gaussian;

// --- Triangulated membrane ---------------------------------------------------
// Icosphere: unit directions u_i + triangles + vertex adjacency, plus a
// direction -> nearest-vertex lookup so a particle finds the local membrane
// radius in O(1).
function buildIcosphere(subdivisions) {
  const t = (1.0 + Math.sqrt(5.0)) / 2.0;
  let verts = [[-1, t, 0], [1, t, 0], [-1, -t, 0], [1, -t, 0], [0, -1, t], [0, 1, t],
               [0, -1, -t], [0, 1, -t], [t, 0, -1], [t, 0, 1], [-t, 0, -1], [-t, 0, 1]];
  let faces = [[0, 11, 5], [0, 5, 1], [0, 1, 7], [0, 7, 10], [0, 10, 11], [1, 5, 9],
               [5, 11, 4], [11, 10, 2], [10, 7, 6], [7, 1, 8], [3, 9, 4], [3, 4, 2],
               [3, 2, 6], [3, 6, 8], [3, 8, 9], [4, 9, 5], [2, 4, 11], [6, 2, 10],
               [8, 6, 7], [9, 8, 1]];
  const norm = (v) => { const n = Math.hypot(v[0], v[1], v[2]); return [v[0] / n, v[1] / n, v[2] / n]; };
  verts = verts.map(norm);
  for (let s = 0; s < subdivisions; s += 1) {
    const cache = {};
    const mid = (a, b) => {
      const key = a < b ? a + "_" + b : b + "_" + a;
      if (cache[key] === undefined) {
        const va = verts[a], vb = verts[b];
        verts.push(norm([va[0] + vb[0], va[1] + vb[1], va[2] + vb[2]]));
        cache[key] = verts.length - 1;
      }
      return cache[key];
    };
    const next = [];
    for (const f of faces) {
      const ab = mid(f[0], f[1]), bc = mid(f[1], f[2]), ca = mid(f[2], f[0]);
      next.push([f[0], ab, ca], [f[1], bc, ab], [f[2], ca, bc], [ab, bc, ca]);
    }
    faces = next;
  }
  const neighbors = verts.map(() => []);
  for (const f of faces) {
    for (let k = 0; k < 3; k += 1) {
      const a = f[k], b = f[(k + 1) % 3];
      if (neighbors[a].indexOf(b) < 0) neighbors[a].push(b);
      if (neighbors[b].indexOf(a) < 0) neighbors[b].push(a);
    }
  }
  return { dirs: verts, faces, neighbors };
}

const LOOKUP_THETA = 48, LOOKUP_PHI = 96;
function buildDirectionLookup(dirs) {
  const table = new Int32Array(LOOKUP_THETA * LOOKUP_PHI);
  for (let it = 0; it < LOOKUP_THETA; it += 1) {
    const theta = Math.PI * (it + 0.5) / LOOKUP_THETA;
    for (let ip = 0; ip < LOOKUP_PHI; ip += 1) {
      const phi = 2.0 * Math.PI * (ip + 0.5) / LOOKUP_PHI;
      const d = [Math.sin(theta) * Math.cos(phi), Math.sin(theta) * Math.sin(phi), Math.cos(theta)];
      let best = 0, bestDot = -2.0;
      for (let i = 0; i < dirs.length; i += 1) {
        const dot = d[0] * dirs[i][0] + d[1] * dirs[i][1] + d[2] * dirs[i][2];
        if (dot > bestDot) { bestDot = dot; best = i; }
      }
      table[it * LOOKUP_PHI + ip] = best;
    }
  }
  return table;
}

function nearestVertex(membrane, x, y, z, r) {
  const theta = Math.acos(Math.max(-1.0, Math.min(1.0, z / Math.max(r, 1e-12))));
  let phi = Math.atan2(y, x);
  if (phi < 0) phi += 2.0 * Math.PI;
  const it = Math.min(LOOKUP_THETA - 1, Math.floor(theta / Math.PI * LOOKUP_THETA));
  const ip = Math.min(LOOKUP_PHI - 1, Math.floor(phi / (2.0 * Math.PI) * LOOKUP_PHI));
  return membrane.lookup[it * LOOKUP_PHI + ip];
}

function initMembrane(rng) {
  const mesh = buildIcosphere(SCENARIO.membraneSubdivisions);
  const n = mesh.dirs.length;
  const rho = new Float64Array(n);
  for (let i = 0; i < n; i += 1) {
    // Small fixed per-vertex irregularity (drawn once from the seeded RNG):
    // the only symmetry breaking; the fold pattern is left to the energetics.
    rho[i] = 1.0 + (rng.uniform() * 2.0 - 1.0) * SCENARIO.membraneJitter;
  }
  const membrane = {
    n, dirs: mesh.dirs, faces: mesh.faces, neighbors: mesh.neighbors,
    meshId: TRECH_MESH_CREATE({ vertices: n, faces: mesh.faces, directions: mesh.dirs }),
    lookup: buildDirectionLookup(mesh.dirs), rho,
    volume0: 0, area0: 0, volume: 0, area: 0, meanRadius: SCENARIO.cellRadius,
    clampHits: 0
  };
  const geo = membraneGeometry(membrane, null, null);
  membrane.volume0 = (4.0 / 3.0) * Math.PI;   // reference unit sphere (R0 units)
  membrane.area0 = geo.area;                  // lipid area as built (~4 pi)
  membrane.volume = geo.volume;
  membrane.area = geo.area;
  return membrane;
}

// Enclosed volume and area (R0 units) of the radial mesh, optionally with
// their per-vertex radial derivatives dV/drho_i and dA/drho_i. The geometry is
// the engine's closed triangle-mesh method (TRECH_MESH_GEOMETRY, C++
// TriangleMesh): the mesh topology and vertex directions were registered once
// in initMembrane, and each call passes only the radii. It reproduces the
// former JavaScript face loop bit for bit (same order, no contraction,
// deterministic hypot) at a fraction of its cost.
function membraneGeometry(membrane, dV, dA) {
  return TRECH_MESH_GEOMETRY(membrane.meshId, membrane.rho, dV, dA);
}

// Retired authored membrane law (membrane_source=reference, and always on the strict
// reference path): the residual law of migration ledger row 6 and the teacher of
// osmotic_membrane_operator. One substep's radial step of every vertex, subtracted from
// its radius: overdamped descent of the pressure work, the lipid-area penalty and bending.
function referenceMembraneSteps(area, area0, dV, dA, bend, pressureInside, pressureOutside, steps) {
  const kA = SCENARIO.membraneAreaStiffness;
  const kB = SCENARIO.membraneBendStiffness, mobility = SCENARIO.membraneMobility;
  // Net outward pressure does work -(P_in - P_out) dV: its radial force on vertex
  // i is (P_in - P_out) * dV/dr_i (in R0 units: R0^2 * dV^/drho_i per R0).
  const pressureDrive = SCENARIO.membranePressureMobility * (pressureInside - pressureOutside);
  const cV = -pressureDrive / mobility;
  const cA = 2.0 * kA * (area / area0 - 1.0) / area0;
  for (let i = 0; i < steps.length; i += 1) {
    const grad = cV * dV[i] + cA * dA[i] + 2.0 * kB * bend[i];
    steps[i] = mobility * grad / SCENARIO.membraneSubsteps;
  }
}

function referenceIntegrateMembrane(membrane, pressureInside, pressureOutside, observeSubstep) {
  TRECH_TRACE.authored("testscenario_osmotic.referenceIntegrateMembrane");  // residual authored law (ledger row 6)
  const n = membrane.n;
  const dV = new Float64Array(n), dA = new Float64Array(n);
  const rhoMin = SCENARIO.membraneRadiusMin, rhoMax = SCENARIO.membraneRadiusMax;
  const rho = membrane.rho;
  const bend = new Float64Array(n);
  const steps = new Float64Array(n);
  const radialSteps = observeSubstep ? new Float64Array(n) : null;
  for (let s = 0; s < SCENARIO.membraneSubsteps; s += 1) {
    // Timed separately in a debug trace (osmotic_membrane): the mesh geometry an operator would
    // still need as its inputs, versus the update an operator would replace.
    const geo = MEMBRANE_TRACE.span("membraneGeometry", () => membraneGeometry(membrane, dV, dA));
    // The engine's umbrella Laplacian over the mesh's edge neighbours (TRECH_MESH_UMBRELLA, C++
    // TriangleMesh::umbrella): bend[i] = lap_i - sum_j lap_j / |N(j)|, half of d/drho_i of
    // sum_j lap_j^2 (own term + each neighbour's term). The engine's neighbour lists are the
    // ones buildIcosphere builds, in the same order, so it matches the former loop bit for bit.
    MEMBRANE_TRACE.span("membraneBending", () => TRECH_MESH_UMBRELLA(membrane.meshId, rho, null, bend));
    const before = observeSubstep ? rho.slice() : null;
    referenceMembraneSteps(geo.area, membrane.area0, dV, dA, bend, pressureInside, pressureOutside, steps);
    for (let i = 0; i < n; i += 1) {
      const step = steps[i];
      rho[i] -= step;
      if (rho[i] < rhoMin) { rho[i] = rhoMin; membrane.clampHits += 1; }
      else if (rho[i] > rhoMax) { rho[i] = rhoMax; membrane.clampHits += 1; }
      if (radialSteps) radialSteps[i] = -step;
    }
    if (observeSubstep) observeSubstep(s, geo.area, before, rho, dV, dA, bend, radialSteps);
  }
  const geo = membraneGeometry(membrane, null, null);
  membrane.volume = geo.volume;
  membrane.area = geo.area;
  let sum = 0.0;
  for (let i = 0; i < n; i += 1) sum += rho[i];
  membrane.meanRadius = SCENARIO.cellRadius * sum / n;
}

function observeTeacherOnOperatorState(membrane, substep, area, dV, dA, bend, pressureInside,
                                       pressureOutside, observeSubstep) {
  const n = membrane.n;
  const steps = new Float64Array(n), radialSteps = new Float64Array(n), after = new Float64Array(n);
  referenceMembraneSteps(area, membrane.area0, dV, dA, bend, pressureInside, pressureOutside, steps);
  for (let i = 0; i < n; i += 1) {
    radialSteps[i] = -steps[i];
    after[i] = Math.min(SCENARIO.membraneRadiusMax,
                        Math.max(SCENARIO.membraneRadiusMin, membrane.rho[i] - steps[i]));
  }
  observeSubstep(substep, area, membrane.rho.slice(), after, dV, dA, bend, radialSteps);
}

// The membrane's response with membrane_source=operator (the default since 2026-12-05): a
// learned micro ctx.evolve operator gives each vertex's radial rate
// d_rho_dt. JS keeps the declared structure and numerical machinery: the mesh geometry (the
// engine's TRECH_MESH_GEOMETRY / TRECH_MESH_UMBRELLA methods supply each vertex's volume and area
// derivatives and umbrella bending term), the six substeps, the measured pressures and the
// membrane's declared constants. How those combine into motion is the operator's; the engine
// integrates rho + rate*dt and holds it inside the declared radius bounds.
function integrateMembraneWithOperator(ctx, state, observeSubstep) {
  const membrane = state.membrane;
  const n = membrane.n;
  const dV = new Float64Array(n), dA = new Float64Array(n), bend = new Float64Array(n);
  const rhoMin = SCENARIO.membraneRadiusMin, rhoMax = SCENARIO.membraneRadiusMax;
  const dt = 1.0 / SCENARIO.membraneSubsteps;
  const rho = membrane.rho;
  const field = { rho: new Array(n) };
  const aux = { dvolume_drho: new Array(n), darea_drho: new Array(n), bend: new Array(n) };
  for (let s = 0; s < SCENARIO.membraneSubsteps; s += 1) {
    const geo = MEMBRANE_TRACE.span("membraneGeometry", () => membraneGeometry(membrane, dV, dA));
    MEMBRANE_TRACE.span("membraneBending", () => TRECH_MESH_UMBRELLA(membrane.meshId, rho, null, bend));
    for (let i = 0; i < n; i += 1) {
      field.rho[i] = rho[i];
      aux.dvolume_drho[i] = dV[i];
      aux.darea_drho[i] = dA[i];
      aux.bend[i] = bend[i];
    }
    if (observeSubstep) {
      // Harvest on the operator path: the retired law labels the states the operator visits
      // (teacher role, never applied), so a retrained operator covers its own rollouts.
      TRECH_TRACE.role("teacher", () => observeTeacherOnOperatorState(
        membrane, s, geo.area, dV, dA, bend, state.pressureInsideEMA, state.pressureOutsideEMA,
        observeSubstep));
    }
    const report = ctx.evolve({
      dt,
      fields: [{ name: "rho", min: rhoMin, max: rhoMax }],
      state: field,
      aux,
      context: {
        membrane_area: geo.area,
        membrane_area0: membrane.area0,
        pressure_inside: state.pressureInsideEMA,
        pressure_outside: state.pressureOutsideEMA,
        pressure_mobility: SCENARIO.membranePressureMobility,
        membrane_mobility: SCENARIO.membraneMobility,
        area_stiffness: SCENARIO.membraneAreaStiffness,
        bend_stiffness: SCENARIO.membraneBendStiffness
      },
      operator_role: MEMBRANE_ROLE,
      report_rates: true
    });
    if (!selectedModel(report, MEMBRANE_MODEL) || !report.rates || !report.rates.rho) {
      throw new Error("membrane_source=operator requires the osmotic membrane ctx.evolve model");
    }
    const rates = report.rates.rho;
    for (let i = 0; i < n; i += 1) {
      // A vertex whose unbounded step would leave the safety bounds touched them (as counted by
      // the retired law); the engine's bound already holds the value.
      const unbounded = rho[i] + rates[i] * dt;
      if (unbounded < rhoMin || unbounded > rhoMax) membrane.clampHits += 1;
      rho[i] = field.rho[i];
    }
    state.membraneInferences += Number(report.inferenceCount || 0);
    state.operatorOutOfDomain += Number(report.outOfDomainInferences || 0);
    state.membraneNonFiniteSteps += Number(report.nonFiniteSteps || 0);
    recordOperatorTrust(state, report);
    state.membraneReport = report;
  }
  const geo = membraneGeometry(membrane, null, null);
  membrane.volume = geo.volume;
  membrane.area = geo.area;
  let sum = 0.0;
  for (let i = 0; i < n; i += 1) sum += rho[i];
  membrane.meanRadius = SCENARIO.cellRadius * sum / n;
}

function localMembraneRadius(membrane, x, y, z, r) {
  return SCENARIO.cellRadius * membrane.rho[nearestVertex(membrane, x, y, z, r)];
}

// --- Particles ---------------------------------------------------------------
function seedPopulation(rng, count, kind, inside) {
  const particles = [];
  const radius = SCENARIO.cellRadius;
  const half = SCENARIO.domainHalfSize;
  const spec = SPECIES[kind];
  const massU = spec.mass;
  const partRadius = spec.radius;
  const speedScale = thermalSpeed(massU);
  let safety = 0;
  while (particles.length < count && safety < count * 60) {
    safety += 1;
    const x = (rng.uniform() * 2.0 - 1.0) * (half - partRadius - 0.5);
    const y = (rng.uniform() * 2.0 - 1.0) * (half - partRadius - 0.5);
    const z = (rng.uniform() * 2.0 - 1.0) * (half - partRadius - 0.5);
    const r = Math.sqrt(x * x + y * y + z * z);
    if (inside && r > radius - partRadius - 0.5) {
      continue;
    }
    if (!inside && r < radius + partRadius + 0.5) {
      continue;
    }
    particles.push({
      kind,
      inside: !!inside,
      x, y, z,
      vx: gaussian01(rng) * speedScale,
      vy: gaussian01(rng) * speedScale,
      vz: gaussian01(rng) * speedScale,
      mass: massU,
      radius: partRadius,
      polarity: spec.polarity
    });
  }
  return particles;
}

function poreDirections() {
  // Fibonacci lattice: near-uniform channel placement over the sphere.
  const dirs = [];
  const n = SCENARIO.poreCount;
  const golden = Math.PI * (3.0 - Math.sqrt(5.0));
  for (let i = 0; i < n; i += 1) {
    const z = 1.0 - 2.0 * (i + 0.5) / n;
    const s = Math.sqrt(Math.max(0.0, 1.0 - z * z));
    dirs.push([s * Math.cos(golden * i), s * Math.sin(golden * i), z]);
  }
  return dirs;
}

function alignsWithPore(ux, uy, uz, pores) {
  const cosHalf = Math.cos(SCENARIO.poreHalfAngle);
  for (let i = 0; i < pores.length; i += 1) {
    if (ux * pores[i][0] + uy * pores[i][1] + uz * pores[i][2] >= cosHalf) {
      return true;
    }
  }
  return false;
}

function reflectAtRadius(particle, localRadius, r) {
  const nx = particle.x / r, ny = particle.y / r, nz = particle.z / r;
  const dot = particle.vx * nx + particle.vy * ny + particle.vz * nz;
  // Reverse the radial (normal) component: elastic reflection off the wall.
  particle.vx -= 2.0 * dot * nx;
  particle.vy -= 2.0 * dot * ny;
  particle.vz -= 2.0 * dot * nz;
  // Snap back to just inside/outside the membrane so we don't re-trigger.
  const sign = particle.inside ? -1.0 : 1.0;
  const place = localRadius + sign * (particle.radius + 0.05);
  particle.x = nx * place;
  particle.y = ny * place;
  particle.z = nz * place;
  // Impulse magnitude transferred to the membrane (for pressure scoring).
  return 2.0 * Math.abs(dot) * particle.mass;
}

function clampDomain(particle, half) {
  const limit = half - particle.radius;
  for (const [pos, vel] of [["x", "vx"], ["y", "vy"], ["z", "vz"]]) {
    if (particle[pos] > limit) {
      particle[pos] = limit;
      particle[vel] = -Math.abs(particle[vel]);
    } else if (particle[pos] < -limit) {
      particle[pos] = -limit;
      particle[vel] = Math.abs(particle[vel]);
    }
  }
}

// --- Retired JS laws (physics_source=reference only) -------------------------
// The validation-only teacher that tools/torch/distill_discrete_scenario_operators.py
// distils into the osmotic operators. The normal path never calls them.
function referenceApplyLangevinThermostat(particle, rng) {
  // Ornstein-Uhlenbeck velocity refresh: Brownian randomness without
  // unbounded heating, centered on the scenario's 310 K kinetic scale.
  const gamma = Math.max(0.0, Math.min(0.999, 1.0 - SCENARIO.thermostatCoupling));
  const sigma = thermalSpeed(particle.mass);
  const noise = sigma * Math.sqrt(Math.max(0.0, 1.0 - gamma * gamma));
  particle.vx = gamma * particle.vx + gaussian01(rng) * noise;
  particle.vy = gamma * particle.vy + gaussian01(rng) * noise;
  particle.vz = gamma * particle.vz + gaussian01(rng) * noise;
}

// The retired passage rule: a molecule crosses at a pore when it fits the
// channel and carries the channel's polarity.
function referenceChannelPasses(particle, inPore) {
  return inPore && particle.radius <= CHANNEL.radius &&
    particle.polarity * CHANNEL.polarity > 0;
}

function referenceStepParticle(particle, dt, rng, pores, membrane) {
  referenceApplyLangevinThermostat(particle, rng);
  particle.x += particle.vx * dt;
  particle.y += particle.vy * dt;
  particle.z += particle.vz * dt;
  clampDomain(particle, SCENARIO.domainHalfSize);

  // Exclusion is resolved against the ACTUAL deformed membrane at the
  // particle's direction; channels are caps around the pore directions.
  const r = Math.sqrt(particle.x * particle.x + particle.y * particle.y + particle.z * particle.z);
  let impulse = 0.0;
  let crossed = false;
  let rejected = false;
  if (r < 1e-9) {
    return { impulse, crossed, rejected, side: particle.inside };
  }
  const radius = localMembraneRadius(membrane, particle.x, particle.y, particle.z, r);
  const canCross = referenceChannelPasses(particle,
    alignsWithPore(particle.x / r, particle.y / r, particle.z / r, pores));
  if (particle.inside && r >= radius - particle.radius) {
    if (canCross) {
      particle.inside = false;
      crossed = true;
    } else {
      impulse = reflectAtRadius(particle, radius, r);
      rejected = particle.kind !== "h2o";
    }
  } else if (!particle.inside && r <= radius + particle.radius) {
    if (canCross) {
      particle.inside = true;
      crossed = true;
    } else {
      impulse = reflectAtRadius(particle, radius, r);
      rejected = particle.kind !== "h2o";
    }
  }
  return { impulse, crossed, rejected, side: particle.inside };
}

// --- Operator path (physics_source=operator, the default) ---------------------
const MOTION_FIELDS = ["vx", "vy", "vz"];

function boundedGaussian01(rng) {
  // The operator learned the response to unit innovations within +-3.5.
  return Math.max(-3.5, Math.min(3.5, gaussian01(rng)));
}

function recordOperatorTrust(state, report) {
  if (!report || !Array.isArray(report.trace)) {
    return;
  }
  for (let i = 0; i < report.trace.length; i += 1) {
    const trace = report.trace[i];
    (trace.outOfDomainInputs || []).forEach((k) => { state.operatorOodInputs[k] = true; });
    (trace.starvedInputs || []).forEach((k) => { state.operatorStarvedInputs[k] = true; });
  }
}

function selectedModel(report, model) {
  return !!(report && report.ran && report.selection &&
    report.selection.status === "selected" &&
    report.selection.selectedModels.indexOf(model) >= 0);
}

// Every particle's velocity response for one tick, by the learned motion
// operator. JS supplies the velocity, mass and seeded unit innovations; the
// operator owns how they change the velocity. Free flight (x += v dt) and the
// bath walls are kinematics/numerical machinery, as on the reference path.
function evolveParticlesWithOperator(ctx, state) {
  const particles = state.particles;
  const fields = { vx: [], vy: [], vz: [] };
  const aux = { mass_u: [], noise_x: [], noise_y: [], noise_z: [] };
  for (let i = 0; i < particles.length; i += 1) {
    const p = particles[i];
    for (const k of MOTION_FIELDS) fields[k].push(p[k]);
    aux.mass_u.push(p.mass);
    aux.noise_x.push(boundedGaussian01(ctx.rng));
    aux.noise_y.push(boundedGaussian01(ctx.rng));
    aux.noise_z.push(boundedGaussian01(ctx.rng));
  }
  const report = ctx.evolve({
    dt: SCENARIO.dt,
    fields: MOTION_FIELDS,
    state: fields,
    aux,
    context: {
      water_mean_speed: SCENARIO.waterMeanSpeed,
      water_mass_u: SCENARIO.waterMass,
      thermostat_coupling: SCENARIO.thermostatCoupling
    },
    operator_role: THERMOSTAT_ROLE
  });
  if (!selectedModel(report, THERMOSTAT_MODEL)) {
    throw new Error("physics_source=operator requires the osmotic motion ctx.evolve model");
  }
  for (let i = 0; i < particles.length; i += 1) {
    const p = particles[i];
    for (const k of MOTION_FIELDS) p[k] = fields[k][i];
    p.x += p.vx * SCENARIO.dt;
    p.y += p.vy * SCENARIO.dt;
    p.z += p.vz * SCENARIO.dt;
    clampDomain(p, SCENARIO.domainHalfSize);
  }
  state.thermostatInferences += Number(report.inferenceCount || 0);
  state.operatorOutOfDomain += Number(report.outOfDomainInferences || 0);
  recordOperatorTrust(state, report);
  state.thermostatReport = report;
}

// Molecules that reached the deformed membrane this tick ask the channel-
// passage operator whether they cross. Pore placement, the particle's size and
// polarity and the channel's width and polarity are declared structure; which
// combinations pass is the operator's. A molecule that does not cross is
// reflected by the wall (numerical contact), which scores its impulse.
function crossMembraneWithOperator(ctx, state) {
  const candidates = [];
  const radii = [];
  const transition = { inside: [], outside: [] };
  const aux = { in_pore: [], particle_radius: [], polarity: [] };
  for (let i = 0; i < state.particles.length; i += 1) {
    const p = state.particles[i];
    const r = Math.sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
    if (r < 1e-9) continue;
    const wall = localMembraneRadius(state.membrane, p.x, p.y, p.z, r);
    const atWall = p.inside ? r >= wall - p.radius : r <= wall + p.radius;
    if (!atWall) continue;
    candidates.push(p);
    radii.push([r, wall]);
    transition.inside.push(p.inside ? 1 : 0);
    transition.outside.push(p.inside ? 0 : 1);
    aux.in_pore.push(alignsWithPore(p.x / r, p.y / r, p.z / r, state.pores) ? 1 : 0);
    aux.particle_radius.push(p.radius);
    aux.polarity.push(p.polarity);
  }
  const result = { candidates: candidates.length, crossedOut: 0, crossedIn: 0,
                   impulseInside: 0.0, impulseOutside: 0.0, rejected: [] };
  if (candidates.length === 0) {
    return result;
  }
  const report = ctx.react({
    dt: SCENARIO.dt,
    species: ["inside", "outside"],
    state: transition,
    aux,
    context: { channel_radius: CHANNEL.radius, channel_polarity: CHANNEL.polarity },
    channels: [
      { name: "cross_out", delta: { inside: -1, outside: 1 } },
      { name: "cross_in", delta: { inside: 1, outside: -1 } }
    ],
    conservation: [{ name: "molecule_identity", coefficients: { inside: 1, outside: 1 } }],
    operator_role: CROSSING_ROLE
  });
  if (!report || !report.transitionSchemaValid || !report.hazardSchemaValid ||
      !selectedModel(report, CROSSING_MODEL)) {
    throw new Error("physics_source=operator requires the osmotic channel ctx.react model");
  }
  for (let i = 0; i < candidates.length; i += 1) {
    const p = candidates[i];
    const nowInside = transition.inside[i] === 1;
    if (nowInside !== p.inside) {
      if (p.inside) result.crossedOut += 1; else result.crossedIn += 1;
      p.inside = nowInside;
      continue;
    }
    const impulse = reflectAtRadius(p, radii[i][1], radii[i][0]);
    if (p.inside) result.impulseInside += impulse; else result.impulseOutside += impulse;
    if (p.kind !== "h2o") result.rejected.push(p);
  }
  state.crossingInferences += Number(report.inferenceCount || 0);
  state.operatorOutOfDomain += Number(report.outOfDomainInferences || 0);
  state.crossingDraws += Number(report.drawCount || 0);
  state.crossingTransitions += Number(report.transitionsAccepted || 0);
  state.hazardsClamped += Number(report.hazardsClamped || 0);
  recordOperatorTrust(state, report);
  state.crossingReport = report;
  return result;
}

// The membrane is overdamped and moves every tick: a particle it sweeps past is
// carried with the wall (contact), never teleported across it.
function sweepParticlesWithMembrane(particles, membrane) {
  for (let i = 0; i < particles.length; i += 1) {
    const p = particles[i];
    const r = Math.sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
    if (r < 1e-9) continue;
    const wall = localMembraneRadius(membrane, p.x, p.y, p.z, r);
    let place = r;
    if (p.inside && r > wall - p.radius) place = Math.max(0.0, wall - p.radius - 0.05);
    else if (!p.inside && r < wall + p.radius) place = wall + p.radius + 0.05;
    if (place !== r) {
      p.x *= place / r; p.y *= place / r; p.z *= place / r;
      clampDomain(p, SCENARIO.domainHalfSize);
    }
  }
}

function tallyPopulations(particles) {
  const counts = {
    inside_h2o: 0,
    inside_glucose: 0,
    outside_h2o: 0,
    outside_glucose: 0,
    inside_ion: 0,
    outside_ion: 0
  };
  for (let i = 0; i < particles.length; i += 1) {
    const p = particles[i];
    if (p.kind === "h2o") {
      counts[p.inside ? "inside_h2o" : "outside_h2o"] += 1;
    } else if (p.kind === "glucose") {
      counts[p.inside ? "inside_glucose" : "outside_glucose"] += 1;
    } else {
      counts[p.inside ? "inside_ion" : "outside_ion"] += 1;
    }
  }
  return counts;
}

function meanKineticEnergy(particles) {
  if (particles.length === 0) {
    return 0.0;
  }
  let sum = 0.0;
  for (let i = 0; i < particles.length; i += 1) {
    const p = particles[i];
    sum += 0.5 * p.mass * (p.vx * p.vx + p.vy * p.vy + p.vz * p.vz);
  }
  return sum / particles.length;
}

const { round3 } = helpers.math;

function particleSnapshot(particles) {
  const out = [];
  for (let i = 0; i < particles.length; i += 1) {
    const p = particles[i];
    out.push({
      id: i,
      k: p.kind,
      i: p.inside,
      q: p.polarity,
      x: round3(p.x),
      y: round3(p.y),
      z: round3(p.z)
    });
  }
  return out;
}

function membraneSnapshot(membrane) {
  const out = new Array(membrane.n);
  for (let i = 0; i < membrane.n; i += 1) {
    out[i] = round3(SCENARIO.cellRadius * membrane.rho[i]);
  }
  return out;
}

function phaseLabel(tick) {
  if (tick <= 50) {
    return "thermalization";
  }
  if (tick <= 500) {
    return "local_diffusion";
  }
  if (tick <= 5000) {
    return "macroscopic_flux";
  }
  return "approaching_equilibrium";
}

// --- 3D observer frame (classic trech-viz / Studio) ---------------------------
// The membrane mesh, every particle, and the channel pores exactly as the solver
// holds them; colours and the pore glyphs are representation.
const OSMO_RGBA = {
  h2o: [0.35, 0.7, 1.0, 1.0], glucose: [1.0, 0.78, 0.25, 1.0], ion: [0.95, 0.3, 0.45, 1.0],
  membrane: [0.95, 0.55, 0.72, 0.42], pore: [0.3, 1.0, 0.75, 1.0]
};
function emitOsmoticFrame(ctx, state, tick, counts) {
  return TRECH_VIEWS["testscenario_osmotic"]["emitOsmoticFrame"](ctx, state, tick, counts, OSMO_CHARTS, OSMO_RGBA, SCENARIO, TOTAL_TICKS, TRECH_VIEWS, helpers, localMembraneRadius, phaseLabel);
}
const OSMO_CHARTS = { declared: false };

function ensureState(ctx) {
  if (!ctx.state || typeof ctx.state !== "object") {
    return null;
  }
  if (!ctx.state.initialized) {
    const rng = ctx.rng;
    const particles = [];
    seedPopulation(rng, SCENARIO.initialInsideWater, "h2o", true).forEach((p) => particles.push(p));
    seedPopulation(rng, SCENARIO.initialInsideGlucose, "glucose", true).forEach((p) => particles.push(p));
    seedPopulation(rng, SCENARIO.initialInsideIon, "ion", true).forEach((p) => particles.push(p));
    seedPopulation(rng, SCENARIO.initialOutsideWater, "h2o", false).forEach((p) => particles.push(p));
    seedPopulation(rng, SCENARIO.initialOutsideGlucose, "glucose", false).forEach((p) => particles.push(p));
    seedPopulation(rng, SCENARIO.initialOutsideIon, "ion", false).forEach((p) => particles.push(p));
    ctx.state.particles = particles;
    ctx.state.pores = poreDirections();
    ctx.state.membrane = initMembrane(rng);
    ctx.state.insideWaterCount = SCENARIO.initialInsideWater;
    // Membrane-side pressure estimates (impulse per area per tick), started at 0
    // on both sides so no bias is assumed before any collision is measured.
    ctx.state.pressureInsideEMA = 0.0;
    ctx.state.pressureOutsideEMA = 0.0;
    ctx.state.shrinkingPressureDeltaSum = 0.0;
    ctx.state.shrinkingPressureWindows = 0;
    ctx.state.windowStartVolume = ctx.state.membrane.volume;
    ctx.state.tick = 0;
    ctx.state.impulseAccumInternal = 0.0;
    ctx.state.impulseAccumExternal = 0.0;
    ctx.state.windowTicks = 0;
    ctx.state.crossingsOut = 0;
    ctx.state.crossingsIn = 0;
    ctx.state.rejectionsThisWindow = 0;
    ctx.state.totalRejections = 0;
    ctx.state.recentExpelled = [];
    ctx.state.lastEmittedCounts = null;
    ctx.state.firstCrossingTick = 0;
    ctx.state.milestones = {};
    ctx.state.maxObservedMeanKineticEnergy = 0.0;
    ctx.state.maxPressureDelta = 0.0;
    ctx.state.latePressureInternalSum = 0.0;
    ctx.state.latePressureExternalSum = 0.0;
    ctx.state.latePressureWindows = 0;
    ctx.state.lateMeanKineticEnergySum = 0.0;
    ctx.state.lateMeanKineticEnergyWindows = 0;
    ctx.state.thermostatInferences = 0;
    ctx.state.crossingInferences = 0;
    ctx.state.crossingDraws = 0;
    ctx.state.crossingTransitions = 0;
    ctx.state.hazardsClamped = 0;
    ctx.state.operatorOutOfDomain = 0;
    ctx.state.operatorOodInputs = {};
    ctx.state.operatorStarvedInputs = {};
    ctx.state.membraneInferences = 0;
    ctx.state.membraneNonFiniteSteps = 0;
    ctx.state.membraneReport = null;
    ctx.state.thermostatReport = null;
    ctx.state.crossingReport = null;
    if (shadowMembraneTeacher) {
      const m = ctx.state.membrane;
      ctx.state.shadowMembrane = {
        n: m.n, meshId: m.meshId, rho: m.rho.slice(), volume0: m.volume0, area0: m.area0,
        volume: m.volume, area: m.area, meanRadius: m.meanRadius, clampHits: 0
      };
      ctx.state.shadowTracker = TRECH_CHECKS.testscenario_osmotic.shadowTracker();
    }
    ctx.state.initialMembraneMeanRadius = ctx.state.membrane.meanRadius;
    ctx.state.minMembraneMeanRadius = ctx.state.membrane.meanRadius;
    ctx.state.initialized = true;
  }
  return ctx.state;
}

function membraneMetrics(membrane) {
  let min = Infinity;
  let max = -Infinity;
  for (let i = 0; i < membrane.n; i += 1) {
    const r = SCENARIO.cellRadius * membrane.rho[i];
    if (r < min) {
      min = r;
    }
    if (r > max) {
      max = r;
    }
  }
  return { min, max, mean: membrane.meanRadius, crenationDepth: max - min };
}

globalThis.TRECH_HOOKS = {
  onInit(ctx) {
    ctx.emit("scenario", {
      name: "osmotic_dehydration",
      dimensions: 3,
      ticks: TOTAL_TICKS,
      pores: SCENARIO.poreCount,
      poreHalfAngle: SCENARIO.poreHalfAngle,
      cellRadius: SCENARIO.cellRadius,
      domainHalfSize: SCENARIO.domainHalfSize,
      waterRadius: SCENARIO.waterRadius,
      glucoseRadius: SCENARIO.glucoseRadius,
      ionRadius: SCENARIO.ionRadius,
      membraneSubdivisions: SCENARIO.membraneSubdivisions,
      particleSnapshotEvery: SCENARIO.emitParticleSnapshotEvery,
      ratioInside: {
        h2o: SCENARIO.initialInsideWater,
        glucose: SCENARIO.initialInsideGlucose,
        ion: SCENARIO.initialInsideIon
      },
      ratioOutside: {
        h2o: SCENARIO.initialOutsideWater,
        glucose: SCENARIO.initialOutsideGlucose,
        ion: SCENARIO.initialOutsideIon
      }
    });
    return {
      override: {
        system: { ensemble: "osmotic_dehydration_cell" }
      }
    };
  },
  onRunStart(ctx) {
    ensureState(ctx);
    const counts = tallyPopulations(ctx.state.particles);
    ctx.emit("initial_population", counts);
  },
  onEventStart(ctx) {
    const state = ensureState(ctx);
    if (!state || !ctx.event) {
      return;
    }
    const tick = state.tick + 1;
    state.tick = tick;

    // Move the membrane under the measured pressure difference (collision
    // impulses per area on each side, exponentially averaged) while its lipid
    // area is held, so shrinking folds the excess area (crenation). Particles
    // the moving wall sweeps past are carried with it.
    // The span only times the authored law in a debug trace (category osmotic_membrane); it never
    // changes the call or its result. It is the cost baseline for the queued membrane operator.
    const observeSubstep = harvestMembraneTeacher
      ? TRECH_CHECKS.testscenario_osmotic.membraneTeacher(
          ctx, tick, physicsSource, membraneSource, SCENARIO, state.membrane.area0,
          state.pressureInsideEMA, state.pressureOutsideEMA)
      : null;
    if (membraneSource === "operator") {
      // The shadow teacher sees the same measured pressures the operator's membrane does.
      if (state.shadowMembrane) {
        TRECH_TRACE.role("teacher", () => referenceIntegrateMembrane(
          state.shadowMembrane, state.pressureInsideEMA, state.pressureOutsideEMA, null));
      }
      MEMBRANE_TRACE.span("integrateMembrane", () =>
        integrateMembraneWithOperator(ctx, state, observeSubstep));
      if (state.shadowMembrane) {
        TRECH_CHECKS.testscenario_osmotic.compareShadowMembrane(
          state.shadowTracker, tick, state.membrane, state.shadowMembrane, SCENARIO.cellRadius);
      }
    } else {
      MEMBRANE_TRACE.span("integrateMembrane", () =>
        referenceIntegrateMembrane(state.membrane, state.pressureInsideEMA, state.pressureOutsideEMA,
                                   observeSubstep));
    }
    if (state.membrane.meanRadius < state.minMembraneMeanRadius) {
      state.minMembraneMeanRadius = state.membrane.meanRadius;
    }
    sweepParticlesWithMembrane(state.particles, state.membrane);

    let crossingsOut = 0;
    let crossingsIn = 0;
    let tickImpulseInside = 0.0;
    let tickImpulseOutside = 0.0;
    const particles = state.particles;
    const recordRejection = (p) => {
      state.rejectionsThisWindow += 1;
      state.totalRejections += 1;
      // Keep a small, deterministic sample of expulsion points (membrane
      // strikes by wrong-polarized / oversized molecules) for inspection.
      if (state.recentExpelled.length < 24 &&
          (state.totalRejections % 5 === 0)) {
        state.recentExpelled.push({
          x: round3(p.x),
          y: round3(p.y),
          z: round3(p.z),
          k: p.kind,
          i: p.inside
        });
      }
    };
    if (physicsSource === "operator") {
      evolveParticlesWithOperator(ctx, state);
      const crossing = crossMembraneWithOperator(ctx, state);
      crossingsOut = crossing.crossedOut;
      crossingsIn = crossing.crossedIn;
      tickImpulseInside = crossing.impulseInside;
      tickImpulseOutside = crossing.impulseOutside;
      state.impulseAccumInternal += crossing.impulseInside;
      state.impulseAccumExternal += crossing.impulseOutside;
      crossing.rejected.forEach(recordRejection);
    } else {
      for (let i = 0; i < particles.length; i += 1) {
        const p = particles[i];
        const wasInside = p.inside;
        const result = referenceStepParticle(p, SCENARIO.dt, ctx.rng, state.pores, state.membrane);
        if (result.impulse > 0.0) {
          if (wasInside) {
            state.impulseAccumInternal += result.impulse;
            tickImpulseInside += result.impulse;
          } else {
            state.impulseAccumExternal += result.impulse;
            tickImpulseOutside += result.impulse;
          }
        }
        if (result.rejected) {
          recordRejection(p);
        }
        if (result.crossed) {
          if (wasInside && !p.inside) {
            crossingsOut += 1;
          } else if (!wasInside && p.inside) {
            crossingsIn += 1;
          }
        }
      }
    }
    state.insideWaterCount += crossingsIn - crossingsOut;
    state.crossingsOut += crossingsOut;
    state.crossingsIn += crossingsIn;
    const areaPhysical = state.membrane.area * SCENARIO.cellRadius * SCENARIO.cellRadius;
    const alpha = SCENARIO.pressureRelaxation;
    state.pressureInsideEMA += alpha *
      (tickImpulseInside / (areaPhysical * SCENARIO.dt) - state.pressureInsideEMA);
    state.pressureOutsideEMA += alpha *
      (tickImpulseOutside / (areaPhysical * SCENARIO.dt) - state.pressureOutsideEMA);
    if (state.firstCrossingTick === 0 && crossingsOut + crossingsIn > 0) {
      state.firstCrossingTick = tick;
    }
    state.windowTicks += 1;

    const isMilestone = tick === 1 || tick === 50 || tick === 500 ||
                        tick === 1000 || tick === 2500 || tick === 5000 ||
                        tick === TOTAL_TICKS;
    const isWindowBoundary = state.windowTicks >= SCENARIO.pressureWindowEvents;
    if (isMilestone || isWindowBoundary) {
      const counts = tallyPopulations(particles);
      const meanKE = meanKineticEnergy(particles);
      // Pressure = impulse / (membrane area * window): the actual deformed area.
      const membraneArea = state.membrane.area * SCENARIO.cellRadius * SCENARIO.cellRadius;
      const dtWindow = Math.max(state.windowTicks * SCENARIO.dt, 1e-9);
      const internalPressure = state.impulseAccumInternal / (membraneArea * dtWindow);
      const externalPressure = state.impulseAccumExternal / (membraneArea * dtWindow);
      const memMetrics = membraneMetrics(state.membrane);
      state.maxObservedMeanKineticEnergy =
        Math.max(state.maxObservedMeanKineticEnergy, meanKE);
      state.maxPressureDelta =
        Math.max(state.maxPressureDelta, Math.abs(externalPressure - internalPressure));
      if (tick >= 500) {
        state.lateMeanKineticEnergySum += meanKE;
        state.lateMeanKineticEnergyWindows += 1;
        state.latePressureInternalSum += internalPressure;
        state.latePressureExternalSum += externalPressure;
        state.latePressureWindows += 1;
      }
      // The pressure bias that DRIVES dehydration: external minus internal over
      // the windows in which the cell actually lost volume.
      if (state.membrane.volume < state.windowStartVolume) {
        state.shrinkingPressureDeltaSum += externalPressure - internalPressure;
        state.shrinkingPressureWindows += 1;
      }
      state.windowStartVolume = state.membrane.volume;
      ctx.emit("osmotic_snapshot", {
        tick,
        phase: phaseLabel(tick),
        inside_h2o: counts.inside_h2o,
        outside_h2o: counts.outside_h2o,
        inside_glucose: counts.inside_glucose,
        outside_glucose: counts.outside_glucose,
        inside_ion: counts.inside_ion,
        outside_ion: counts.outside_ion,
        net_water_flux_out: state.crossingsOut - state.crossingsIn,
        wrong_polarized_rejections: state.totalRejections,
        membrane_pressure_internal: internalPressure,
        membrane_pressure_external: externalPressure,
        membrane_mean_radius: round3(memMetrics.mean),
        membrane_crenation_depth: round3(memMetrics.crenationDepth),
        membrane_volume_fraction: round3(state.membrane.volume / state.membrane.volume0),
        membrane_area_fraction: round3(state.membrane.area / state.membrane.area0),
        mean_kinetic_energy: meanKE,
        target_mean_kinetic_energy: targetMeanKineticEnergy()
      });
      if (isMilestone) {
        state.milestones[String(tick)] = {
          inside_h2o: counts.inside_h2o,
          outside_h2o: counts.outside_h2o,
          net_water_flux_out: state.crossingsOut - state.crossingsIn,
          mean_kinetic_energy: meanKE,
          membrane_mean_radius: round3(memMetrics.mean),
          membrane_pressure_internal: internalPressure,
          membrane_pressure_external: externalPressure
        };
      }
      state.impulseAccumInternal = 0.0;
      state.impulseAccumExternal = 0.0;
      state.windowTicks = 0;
      state.rejectionsThisWindow = 0;
      state.lastEmittedCounts = counts;
    }

    const denseSnapshot = tick <= SCENARIO.denseSnapshotUntil &&
      tick % SCENARIO.denseSnapshotEvery === 0;
    if (tick === 1 || denseSnapshot ||
        tick % SCENARIO.emitParticleSnapshotEvery === 0 ||
        tick === TOTAL_TICKS) {
      const counts = tallyPopulations(particles);
      ctx.emit("osmotic_particles", {
        tick,
        phase: phaseLabel(tick),
        inside_h2o: counts.inside_h2o,
        outside_h2o: counts.outside_h2o,
        inside_glucose: counts.inside_glucose,
        outside_glucose: counts.outside_glucose,
        inside_ion: counts.inside_ion,
        outside_ion: counts.outside_ion,
        net_water_flux_out: state.crossingsOut - state.crossingsIn,
        wrong_polarized_rejections: state.totalRejections,
        membrane_mean_radius: round3(state.membrane.meanRadius),
        membrane: membraneSnapshot(state.membrane),
        expelled: state.recentExpelled,
        particles: particleSnapshot(particles)
      });
      state.recentExpelled = [];
      emitOsmoticFrame(ctx, state, tick, counts);
    }
  },
  onRunEnd(ctx) {
    const state = ctx.state;
    if (!state || !state.initialized) {
      return;
    }
    const counts = tallyPopulations(state.particles);
    const initialWaterGradient =
      SCENARIO.initialInsideWater - SCENARIO.initialOutsideWater;
    const finalWaterGradient = counts.inside_h2o - counts.outside_h2o;
    const milestone50 = state.milestones["50"] || null;
    const milestone500 = state.milestones["500"] || null;
    const milestone5000 = state.milestones["5000"] || null;
    const latePressureInternal =
      state.latePressureWindows > 0 ?
        state.latePressureInternalSum / state.latePressureWindows : 0.0;
    const latePressureExternal =
      state.latePressureWindows > 0 ?
        state.latePressureExternalSum / state.latePressureWindows : 0.0;
    const targetKE = targetMeanKineticEnergy();
    const maxAllowedKE = targetKE * SCENARIO.thermalEnergyToleranceFactor;
    const membrane = state.membrane;
    const memMetrics = membraneMetrics(membrane);
    const initialMean = state.initialMembraneMeanRadius;
    const volumeShrinkFraction = 1.0 - membrane.volume / membrane.volume0;
    const areaDrift = membrane.area / membrane.area0 - 1.0;
    const dimensionalExclusionHolds =
      counts.inside_glucose === SCENARIO.initialInsideGlucose &&
      counts.outside_glucose === SCENARIO.initialOutsideGlucose;
    const polarityExclusionHolds =
      counts.inside_ion === SCENARIO.initialInsideIon &&
      counts.outside_ion === SCENARIO.initialOutsideIon &&
      state.totalRejections > 0;
    const osmoticShiftObserved =
      counts.outside_h2o > SCENARIO.initialOutsideWater &&
      counts.inside_h2o < SCENARIO.initialInsideWater &&
      (state.crossingsOut - state.crossingsIn) > 0 &&
      finalWaterGradient < initialWaterGradient;
    const earlyCrossoversObserved =
      state.firstCrossingTick > 0 && state.firstCrossingTick <= 500;
    const macroscopicFluxObserved =
      milestone50 !== null && milestone5000 !== null &&
      milestone5000.net_water_flux_out > milestone50.net_water_flux_out;
    const thermalEnergyBounded =
      state.maxObservedMeanKineticEnergy > 0.0 &&
      state.maxObservedMeanKineticEnergy <= maxAllowedKE;
    // With a mechanically coupled membrane the two sides approach balance at
    // osmotic equilibrium, so the physical signature is the sign of the bias
    // while the cell is shrinking: the hypertonic bath presses harder.
    const shrinkingPressureBias = state.shrinkingPressureWindows > 0
      ? state.shrinkingPressureDeltaSum / state.shrinkingPressureWindows : 0.0;
    const pressureResponseObserved =
      state.shrinkingPressureWindows > 0 && shrinkingPressureBias > 0.0;
    // The cell visibly dehydrates: its enclosed volume falls as water leaves
    // while the lipid area is held, so the excess membrane folds (crenation)
    // -- measured as the spread of vertex radii -- and the overdamped membrane
    // stays finite, inside its safety bounds, with the lipid area held (vertex
    // contacts with the radial safety bounds are reported as clamp_hits).
    const membraneCrenationObserved = volumeShrinkFraction > 0.05 &&
      memMetrics.crenationDepth > 0.05 * SCENARIO.cellRadius;
    const membraneStable =
      memMetrics.min >= SCENARIO.membraneRadiusMin * SCENARIO.cellRadius - 1e-6 &&
      memMetrics.max <= SCENARIO.membraneRadiusMax * SCENARIO.cellRadius + 1e-6 &&
      Math.abs(areaDrift) < 0.08 &&
      Number.isFinite(memMetrics.mean);
    const lateMeanKE = state.lateMeanKineticEnergyWindows > 0
      ? state.lateMeanKineticEnergySum / state.lateMeanKineticEnergyWindows : 0.0;
    const soluteCrossings =
      Math.abs(counts.inside_glucose - SCENARIO.initialInsideGlucose) +
      Math.abs(counts.inside_ion - SCENARIO.initialInsideIon);
    const motionStage = state.thermostatReport && state.thermostatReport.trace
      ? state.thermostatReport.trace[0] : null;
    const crossingStage = state.crossingReport && state.crossingReport.trace
      ? state.crossingReport.trace[0] : null;
    const membraneStage = state.membraneReport && state.membraneReport.trace
      ? state.membraneReport.trace[0] : null;
    // Every operator stage that ran: particle motion, channel passage and (by default) the membrane.
    const stages = [motionStage, crossingStage].concat(membraneSource === "operator" ? [membraneStage] : []);
    const inferenceCount = state.thermostatInferences + state.crossingInferences + state.membraneInferences;
    const operatorTrust = physicsSource === "operator" ? {
      // The particle state (motion and side) is advanced by operators only, and by default so is
      // the membrane's shape; membrane_source=reference restores the authored
      // referenceIntegrateMembrane law (named below).
      authored_state_law: false,
      remaining_authored_laws: membraneSource === "operator" ? [] : ["referenceIntegrateMembrane"],
      domain_measured: stages.every((stage) => !!(stage && stage.domainMeasured)),
      trained_scale: "micro",
      scale_mismatch: stages.some((stage) => !!(stage && stage.scaleMismatch)),
      holdout_r2: Math.min(...stages.map((stage) => stage ? stage.holdoutR2 : 0)),
      holdout_samples: Math.min(...stages.map((stage) => stage ? stage.holdoutSamples : 0)),
      missing_inputs: [],
      starved_inputs: Object.keys(state.operatorStarvedInputs).sort(),
      inference_count: inferenceCount,
      out_of_domain_count: state.operatorOutOfDomain,
      out_of_domain_fraction: inferenceCount > 0 ? state.operatorOutOfDomain / inferenceCount : 0,
      non_operator_inference_count: 0,
      non_operator_out_of_domain_count: 0,
      selection: {
        mode: "contextual",
        status: "selected",
        selectedModels: [THERMOSTAT_MODEL, CROSSING_MODEL].concat(
          membraneSource === "operator" ? [MEMBRANE_MODEL] : [])
      }
    } : {};
    ctx.emit("final_summary", {
      physics_source: physicsSource,
      operator_vs_reference: {
        schema: "trech_operator_reference_pair_v1",
        comparison_key: "osmotic_v3_sphere:seed=" +
          (ctx.runtime && ctx.runtime.seed !== undefined ? ctx.runtime.seed : cfg.run.seed) +
          ":ticks=" + state.tick +
          ":water=90/12:glucose=10/88:ion=7/18",
        source: physicsSource,
        teacher: "validation-only JS Langevin motion and channel size/polarity passage law",
        measured: false,
        observables: {
          final_inside_h2o: counts.inside_h2o,
          solute_crossings: soluteCrossings,
          volume_shrink_fraction: volumeShrinkFraction,
          late_mean_kinetic_energy: lateMeanKE
        },
        tolerances: {
          // One stochastic 102-molecule trajectory per side, so the water endpoint and the
          // shrink it drives are graded against trajectory noise, not as an exact replay. Over
          // seeds 31073101/101/202 the reference alone gave inside water 16/12/7 and shrink
          // 0.42/0.50/0.56; the operator-reference gaps were 6/2/7 and 0.02/0.18/0.01.
          // A seed-averaged comparison is queued (migration ledger row 6).
          final_inside_h2o_absolute: 10,
          solute_crossings_absolute: 0,
          volume_shrink_fraction_absolute: 0.20,
          late_mean_kinetic_energy_relative: 0.10
        },
        trust: operatorTrust
      },
      inference: {
        source: physicsSource,
        fidelity: physicsSource === "operator" ? "distilled" : "reference",
        motion_model: physicsSource === "operator" ? THERMOSTAT_MODEL : null,
        crossing_model: physicsSource === "operator" ? CROSSING_MODEL : null,
        membrane_model: membraneSource === "operator" ? MEMBRANE_MODEL : null,
        membrane_inferences: state.membraneInferences,
        membrane_non_finite_steps: state.membraneNonFiniteSteps,
        motion_inferences: state.thermostatInferences,
        crossing_inferences: state.crossingInferences,
        out_of_domain_inferences: state.operatorOutOfDomain,
        crossing_draws: state.crossingDraws,
        crossing_transitions: state.crossingTransitions,
        // Certain passage/blocking: predictions past the [0,1] hazard bound, clamped.
        hazards_clamped: state.hazardsClamped,
        out_of_domain_inputs: Object.keys(state.operatorOodInputs).sort(),
        starved_inputs: Object.keys(state.operatorStarvedInputs).sort(),
        membrane_law: membraneSource === "operator"
          ? "operator " + MEMBRANE_MODEL : "authored referenceIntegrateMembrane"
      },
      late_mean_kinetic_energy: lateMeanKE,
      tick: state.tick,
      phase: phaseLabel(state.tick),
      dimensions: 3,
      counts,
      total_crossings_out: state.crossingsOut,
      total_crossings_in: state.crossingsIn,
      net_water_flux_out: state.crossingsOut - state.crossingsIn,
      wrong_polarized_rejections: state.totalRejections,
      first_crossing_tick: state.firstCrossingTick,
      initial_water_gradient: initialWaterGradient,
      final_water_gradient: finalWaterGradient,
      target_mean_kinetic_energy: targetKE,
      max_observed_mean_kinetic_energy: state.maxObservedMeanKineticEnergy,
      max_pressure_delta: state.maxPressureDelta,
      membrane: {
        vertices: membrane.n,
        initial_mean_radius: round3(initialMean),
        final_mean_radius: round3(memMetrics.mean),
        min_node_radius: round3(memMetrics.min),
        max_node_radius: round3(memMetrics.max),
        final_crenation_depth: round3(memMetrics.crenationDepth),
        volume_shrink_fraction: round3(volumeShrinkFraction),
        area_drift_fraction: round3(areaDrift),
        clamp_hits: membrane.clampHits
      },
      late_pressure_average: {
        internal: latePressureInternal,
        external: latePressureExternal,
        windows: state.latePressureWindows
      },
      shrinking_pressure_bias: {
        external_minus_internal: shrinkingPressureBias,
        windows: state.shrinkingPressureWindows
      },
      milestones: {
        tick_50: milestone50,
        tick_500: milestone500,
        tick_5000: milestone5000
      },
      ...(state.shadowTracker ? {
        membrane_shadow: TRECH_CHECKS.testscenario_osmotic.shadowSummary(
          state.shadowTracker, state.membrane, state.shadowMembrane, SCENARIO.cellRadius)
      } : {}),
      validation: TRECH_CHECKS["testscenario_osmotic"]["checks0"](dimensionalExclusionHolds, earlyCrossoversObserved, macroscopicFluxObserved, membraneCrenationObserved, membraneStable, osmoticShiftObserved, polarityExclusionHolds, pressureResponseObserved, thermalEnergyBounded)
    });
  }
};

globalThis.TRECH_CONFIG = cfg;
