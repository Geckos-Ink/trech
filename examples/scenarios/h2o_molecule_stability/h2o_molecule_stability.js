// Sputnik north-star item: simulate a single H2O molecule and show that its
// bonds are STABLE OVER TIME -- it oscillates around its equilibrium geometry
// without "exploding" (atoms flying apart).
//
// Honest framing: Geant4 transports elementary particles but does NOT form or
// evolve molecular bonds (a bound H2O molecule is a quantum/classical-MD
// object, not a particle-transport one). So the molecule here is evolved by a
// classical molecular-dynamics integrator in the deterministic hook layer (the
// same one-tick-per-Geant4-event pattern as testscenario_pascal/osmotic), with
// the three nuclei (O, H, H) as point masses bound by a flexible-water force
// field. The classical force field is the "physics for comparison"; the test is
// whether the integrated trajectory stays bound and energy-conserving.
//
// Model (anharmonic valence force field, since 2026-12-09):
//   - O-H bonds: Morse V = De (1 - exp(-a (r - r0)))^2, r0 = 0.9572 A. De = 5.447 eV is the
//     HO-H bond dissociation energy (D0 = 41146 cm^-1, Boyarkin et al. 2013, plus the zero-point
//     difference of H2O and OH), a thermochemical measurement independent of the spectra graded
//     below; a = sqrt(f_rr / 2 De) keeps the literature curvature f_rr.
//   - H-O-H angle: V = 1/2 f_tt (theta - theta0)^2, theta0 = 104.52 deg
//   - couplings: f_rr' (r1 - r0)(r2 - r0) + f_rt ((r1 - r0) + (r2 - r0)) (theta - theta0)
//   - quadratic constants f_rr, f_rr', f_rt, f_tt: the harmonic valence force field of Hoy,
//     Mills and Strey (Mol. Phys. 24, 1265, 1972)
//   - velocity-Verlet integration (NVE: total energy conserved)
//   - isotopic masses 16O = 15.994915, 1H = 1.007825, 2H = 2.014102 amu (spectroscopy refers to
//     H2(16)O and D2(16)O); length A, time fs, energy amu*A^2/fs^2
// Until 2026-12-09 the bonds and angle were uncoupled harmonic springs, whose spectrum sat 1.3 %,
// 9.5 % and 2.6 % below measured water (docs/scenarios/water_molecule_spectrum.md).
// Run:
//   trech run examples/scenarios/h2o_molecule_stability/h2o_molecule_stability.js \
//        --events 2000 --output build/dev/out_h2o_molecule
// Inspect: trech_hook_emits.jsonl carries per-window `molecule_snapshot` and a
// final `molecule_summary` with bond/angle/energy stability metrics.

TRECH_INCLUDE("../../../js/trech_helpers.js");
const helpers = globalThis.TRECH_HELPERS;
if (!helpers) {
  throw new Error("TRECH_HELPERS not available; include trech_helpers.js");
}
const units = helpers.units;
const geometry = helpers.geometry;

// ---- physical constants (real water, classical anharmonic valence force field) ----
const DEG = Math.PI / 180.0;
const AJ = 0.0602214076;        // attojoule -> amu*A^2/fs^2
const EV = 0.0096485332;        // electronvolt -> amu*A^2/fs^2
const R0 = 0.9572;              // O-H equilibrium length (A)
const THETA0 = 104.52 * DEG;    // H-O-H equilibrium angle (rad)
// Hoy, Mills & Strey (1972) harmonic valence force field of H2O (aJ, A, rad).
const FRR = 8.4537 * AJ;        // O-H stretch (amu/fs^2)
const FRR2 = -0.1013 * AJ;      // stretch-stretch coupling (amu/fs^2)
const FRT = 0.2588 * AJ;        // stretch-bend coupling (amu*A/fs^2 /rad)
const FTT = 0.6972 * AJ;        // bend (amu*A^2/fs^2 /rad^2)
const DE = 5.447 * EV;          // HO-H Morse well depth from the measured dissociation energy
const MORSE_A = Math.sqrt(FRR / (2 * DE));  // Morse range (1/A); curvature at r0 is FRR
const ISOTOPE = { O: 15.994915, H: 1.007825, D: 2.014102 };
const MASS = { O: ISOTOPE.O, H: ISOTOPE.H };
// Per-nucleus masses of an isotopologue (same Born-Oppenheimer surface, different nuclei).
const isotopologue = (h1, h2) => ({ O: ISOTOPE.O, H1: ISOTOPE[h1], H2: ISOTOPE[h2] });
const H2O = isotopologue("H", "H");
const D2O = isotopologue("D", "D");
const DT = 0.2;                 // integration timestep (fs)
const TOTAL_TICKS = 2000;
const WINDOW = 100;             // emit a snapshot every WINDOW ticks
const FRAME_EVERY = 2;          // emit a 3D material_frame every FRAME_EVERY ticks
const observer = helpers.observer;

// ---- tiny 3-vector helpers ----
const v = (x, y, z) => ({ x, y, z });
const add = (a, b) => v(a.x + b.x, a.y + b.y, a.z + b.z);
const sub = (a, b) => v(a.x - b.x, a.y - b.y, a.z - b.z);
const scale = (a, s) => v(a.x * s, a.y * s, a.z * s);
const dot = (a, b) => a.x * b.x + a.y * b.y + a.z * b.z;
const norm = (a) => Math.sqrt(dot(a, a));
const unit = (a) => { const n = norm(a); return n > 0 ? scale(a, 1 / n) : v(0, 0, 0); };

// Equilibrium geometry: O at origin, H1/H2 symmetric in the xy-plane.
function equilibriumPositions() {
  const half = THETA0 / 2;
  return {
    O: v(0, 0, 0),
    H1: v(R0 * Math.cos(half), R0 * Math.sin(half), 0),
    H2: v(R0 * Math.cos(half), -R0 * Math.sin(half), 0)
  };
}

// Forces + potential energy + geometry observables for a configuration.
function computeForces(pos) {
  TRECH_TRACE.authored("h2o_molecule_stability.computeForces");  // residual authored law (migration ledger)
  const d1 = sub(pos.H1, pos.O), d2 = sub(pos.H2, pos.O);
  const r1 = norm(d1), r2 = norm(d2);
  const u1 = scale(d1, 1 / r1), u2 = scale(d2, 1 / r2);
  let cosT = Math.max(-1, Math.min(1, dot(u1, u2)));
  const theta = Math.acos(cosT);
  const sinT = Math.max(1e-8, Math.sqrt(1 - cosT * cosT));
  const s1 = r1 - R0, s2 = r2 - R0, dt = theta - THETA0;

  // Morse stretches, stretch-stretch and stretch-bend couplings, harmonic bend.
  const e1 = Math.exp(-MORSE_A * s1), e2 = Math.exp(-MORSE_A * s2);
  const pe = DE * ((1 - e1) * (1 - e1) + (1 - e2) * (1 - e2)) +
             FRR2 * s1 * s2 + FRT * (s1 + s2) * dt + 0.5 * FTT * dt * dt;
  const dVdr1 = 2 * DE * MORSE_A * e1 * (1 - e1) + FRR2 * s2 + FRT * dt;
  const dVdr2 = 2 * DE * MORSE_A * e2 * (1 - e2) + FRR2 * s1 + FRT * dt;
  const dVdt = FRT * (s1 + s2) + FTT * dt;

  // Radial forces (-dV/dr along each bond) and the standard angle force (-dV/dtheta).
  let fH1 = scale(u1, -dVdr1), fH2 = scale(u2, -dVdr2);
  const fa = scale(sub(u2, scale(u1, cosT)), dVdt / (sinT * r1));
  const fb = scale(sub(u1, scale(u2, cosT)), dVdt / (sinT * r2));
  fH1 = add(fH1, fa);
  fH2 = add(fH2, fb);
  const fO = scale(add(fH1, fH2), -1);
  return { fO, fH1, fH2, pe, bond1: r1, bond2: r2, angle: theta };
}

function kineticEnergy(vel, m = H2O) {
  return 0.5 * (m.O * dot(vel.O, vel.O) +
                m.H1 * dot(vel.H1, vel.H1) +
                m.H2 * dot(vel.H2, vel.H2));
}

// Velocity-Verlet step (NVE). Mutates pos/vel in state, returns observables.
function verletStep(state) {
  const { pos, vel } = state;
  const m = state.mass || H2O;
  const f0 = state.force;
  const accel = (f, m) => scale(f, 1 / m);
  // r(t+dt) = r + v dt + 1/2 a dt^2
  const aO = accel(f0.fO, m.O), aH1 = accel(f0.fH1, m.H1), aH2 = accel(f0.fH2, m.H2);
  pos.O = add(pos.O, add(scale(vel.O, DT), scale(aO, 0.5 * DT * DT)));
  pos.H1 = add(pos.H1, add(scale(vel.H1, DT), scale(aH1, 0.5 * DT * DT)));
  pos.H2 = add(pos.H2, add(scale(vel.H2, DT), scale(aH2, 0.5 * DT * DT)));
  const f1 = computeForces(pos);
  // v(t+dt) = v + 1/2 (a(t) + a(t+dt)) dt
  const aO1 = accel(f1.fO, m.O), aH11 = accel(f1.fH1, m.H1), aH21 = accel(f1.fH2, m.H2);
  vel.O = add(vel.O, scale(add(aO, aO1), 0.5 * DT));
  vel.H1 = add(vel.H1, scale(add(aH1, aH11), 0.5 * DT));
  vel.H2 = add(vel.H2, scale(add(aH2, aH21), 0.5 * DT));
  state.force = f1;
  const ke = kineticEnergy(vel, m);
  return { bond1: f1.bond1, bond2: f1.bond2, angle: f1.angle, pe: f1.pe, ke, etot: f1.pe + ke };
}

// ---- thermal ensemble and vibrational spectrum -------------------------------------------------
// After the stability run, the same force field is sampled as a thermal ensemble: REPLICAS copies
// start at the equilibrium geometry with Maxwell-Boltzmann velocities at ENSEMBLE_T (ctx.rng), lose
// their centre-of-mass and rigid-rotation parts, and are scaled to the canonical mean vibrational
// energy 3 kT (three near-harmonic modes at 300 K, potential energy zero at equilibrium), so equipartition gives a
// kinetic temperature of ENSEMBLE_T. Each replica runs SPECTRUM_STEPS velocity-Verlet steps; the
// power spectra of the symmetric-stretch, antisymmetric-stretch and bend coordinates, summed over
// replicas, locate the molecule's vibrational frequencies. These are this classical force field's
// frequencies (the physics for comparison); the validation companion grades them.
const KB_AMU = 8.31446262e-7;      // Boltzmann constant in amu*A^2/fs^2 per K
const C_CM_PER_FS = 2.99792458e-5; // speed of light, cm/fs (frequency in fs^-1 -> cm^-1)
const ENSEMBLE_T = 300.0;
const REPLICAS = 8;
const SPECTRUM_STEPS = 8192;       // per replica: 1.64 ps at 0.2 fs, 20.4 cm^-1 bins
const BANDS_CM1 = { bend: [1000, 2400], symmetric_stretch: [2800, 4800], antisymmetric_stretch: [2800, 4800] };

const cross = (a, b) => v(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);

// Remove centre-of-mass velocity and rigid rotation (omega = I^-1 L about the centre of mass).
function removeRigidMotion(pos, vel, mass = H2O) {
  const atoms = [["O", mass.O], ["H1", mass.H1], ["H2", mass.H2]];
  const total = mass.O + mass.H1 + mass.H2;
  let com = v(0, 0, 0), p = v(0, 0, 0);
  for (const [k, m] of atoms) { com = add(com, scale(pos[k], m / total)); p = add(p, scale(vel[k], m)); }
  for (const [k] of atoms) vel[k] = sub(vel[k], scale(p, 1 / total));
  let L = v(0, 0, 0);
  const I = [[0, 0, 0], [0, 0, 0], [0, 0, 0]];
  for (const [k, m] of atoms) {
    const r = sub(pos[k], com);
    L = add(L, scale(cross(r, vel[k]), m));
    const rr = dot(r, r), c = [r.x, r.y, r.z];
    for (let i = 0; i < 3; i += 1) {
      for (let j = 0; j < 3; j += 1) I[i][j] += m * ((i === j ? rr : 0) - c[i] * c[j]);
    }
  }
  const det = I[0][0] * (I[1][1] * I[2][2] - I[1][2] * I[2][1]) -
              I[0][1] * (I[1][0] * I[2][2] - I[1][2] * I[2][0]) +
              I[0][2] * (I[1][0] * I[2][1] - I[1][1] * I[2][0]);
  const solve = (col) => {  // Cramer: replace column `col` of I with L
    const M = I.map((row) => row.slice());
    const l = [L.x, L.y, L.z];
    for (let i = 0; i < 3; i += 1) M[i][col] = l[i];
    return (M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) -
            M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0]) +
            M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0])) / det;
  };
  const omega = v(solve(0), solve(1), solve(2));
  for (const [k] of atoms) vel[k] = sub(vel[k], cross(omega, sub(pos[k], com)));
}

// In-place iterative radix-2 FFT (n a power of two).
function fft(re, im) {
  const n = re.length;
  for (let i = 1, j = 0; i < n; i += 1) {
    let bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) { let t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
  }
  for (let len = 2; len <= n; len <<= 1) {
    const ang = -2 * Math.PI / len, wr = Math.cos(ang), wi = Math.sin(ang);
    for (let i = 0; i < n; i += len) {
      let cr = 1, ci = 0;
      for (let k = 0; k < len / 2; k += 1) {
        const a = i + k, b = a + len / 2;
        const xr = re[b] * cr - im[b] * ci, xi = re[b] * ci + im[b] * cr;
        re[b] = re[a] - xr; im[b] = im[a] - xi; re[a] += xr; im[a] += xi;
        const nr = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = nr;
      }
    }
  }
}

// Adds the Hann-windowed power spectrum of `series` (mean removed) into `power`.
function accumulatePower(series, power) {
  const n = series.length;
  let mean = 0;
  for (let i = 0; i < n; i += 1) mean += series[i] / n;
  const re = new Float64Array(n), im = new Float64Array(n);
  for (let i = 0; i < n; i += 1) re[i] = (series[i] - mean) * 0.5 * (1 - Math.cos(2 * Math.PI * i / (n - 1)));
  fft(re, im);
  for (let k = 0; k <= n / 2; k += 1) power[k] += re[k] * re[k] + im[k] * im[k];
}

// Strongest bin inside a band, refined by a parabola through the log power of its neighbours.
function peakCm1(power, band, binCm1) {
  let best = -1;
  for (let k = Math.ceil(band[0] / binCm1); k <= Math.floor(band[1] / binCm1) && k < power.length - 1; k += 1) {
    if (best < 0 || power[k] > power[best]) best = k;
  }
  const l = Math.log(power[best - 1]), c = Math.log(power[best]), r = Math.log(power[best + 1]);
  const delta = (l - 2 * c + r) !== 0 ? 0.5 * (l - r) / (l - 2 * c + r) : 0;
  return (best + delta) * binCm1;
}

function thermalSpectrum(rng) {
  const powers = { symmetric_stretch: new Float64Array(SPECTRUM_STEPS / 2 + 1),
                   antisymmetric_stretch: new Float64Array(SPECTRUM_STEPS / 2 + 1),
                   bend: new Float64Array(SPECTRUM_STEPS / 2 + 1) };
  let keSum = 0, keCount = 0, worstDrift = 0;
  for (let rep = 0; rep < REPLICAS; rep += 1) {
    const pos = equilibriumPositions();
    const draw = (m) => { const s = Math.sqrt(KB_AMU * ENSEMBLE_T / m); return v(rng.normal(0, s), rng.normal(0, s), rng.normal(0, s)); };
    const vel = { O: draw(H2O.O), H1: draw(H2O.H1), H2: draw(H2O.H2) };
    removeRigidMotion(pos, vel);
    const f = Math.sqrt(3 * KB_AMU * ENSEMBLE_T / kineticEnergy(vel));
    for (const k of ["O", "H1", "H2"]) vel[k] = scale(vel[k], f);
    const replica = { pos, vel, force: computeForces(pos) };
    const e0 = kineticEnergy(vel);
    const sym = new Float64Array(SPECTRUM_STEPS), asym = new Float64Array(SPECTRUM_STEPS);
    const bend = new Float64Array(SPECTRUM_STEPS);
    let eMin = Infinity, eMax = -Infinity;
    for (let i = 0; i < SPECTRUM_STEPS; i += 1) {
      const obs = verletStep(replica);
      sym[i] = 0.5 * (obs.bond1 + obs.bond2);
      asym[i] = 0.5 * (obs.bond1 - obs.bond2);
      bend[i] = obs.angle;
      keSum += obs.ke; keCount += 1;
      eMin = Math.min(eMin, obs.etot); eMax = Math.max(eMax, obs.etot);
    }
    worstDrift = Math.max(worstDrift, (eMax - eMin) / e0);
    accumulatePower(sym, powers.symmetric_stretch);
    accumulatePower(asym, powers.antisymmetric_stretch);
    accumulatePower(bend, powers.bend);
  }
  const binCm1 = 1 / (SPECTRUM_STEPS * DT * C_CM_PER_FS);
  const peaks = {};
  for (const mode of Object.keys(BANDS_CM1)) peaks[mode] = peakCm1(powers[mode], BANDS_CM1[mode], binCm1);
  return {
    temperature_target_k: ENSEMBLE_T,
    // Three vibrational degrees of freedom after removing translation and rotation.
    temperature_kinetic_k: 2 * (keSum / keCount) / (3 * KB_AMU),
    replicas: REPLICAS, steps_per_replica: SPECTRUM_STEPS, dt_fs: DT,
    duration_ps_per_replica: SPECTRUM_STEPS * DT / 1000,
    bin_cm1: binCm1,
    worst_energy_drift_fraction: worstDrift,
    peaks_cm1: peaks,
    method: "Hann-windowed FFT power of internal coordinates, summed over replicas; parabolic peak refinement"
  };
}

// ---- quasi-classical fundamentals ------------------------------------------------------------
// A classical trajectory at 300 K vibrates near the bottom of the well, so its frequencies are the
// surface's harmonic frequencies. A measured fundamental is the quantum v=0 -> 1 transition. By the
// correspondence principle that transition frequency equals the classical frequency of a trajectory
// with the mode's action halfway between the two levels: one quantum (J = hbar) in the excited mode
// and the zero-point half quantum in each other mode. For a Dunham-type energy expansion this is
// exact to second order: dE/dJ_k at J_k = 1, J_j = 1/2 gives omega_k + 2 x_kk + 1/2 sum_j x_kj, the
// fundamental. Each mode's actions are set in the harmonic normal coordinates of this surface (a
// numerical Hessian), with phases from ctx.rng, and the excited coordinate's spectrum is measured as
// above. The same surface with deuterium masses predicts D2O: the Born-Oppenheimer surface does not
// depend on the isotopes, so this tests the surface, not the masses it was built with.
const HBAR = 6.35077993e-3;         // reduced Planck constant in amu*A^2/fs
const QC_REPLICAS = 4;              // random phase sets per excited mode
const NUCLEI = ["O", "H1", "H2"];
const flatten = (p) => NUCLEI.flatMap((k) => [p[k].x, p[k].y, p[k].z]);
const unflatten = (x) => ({ O: v(x[0], x[1], x[2]), H1: v(x[3], x[4], x[5]), H2: v(x[6], x[7], x[8]) });

// Eigen-decomposition of a symmetric matrix by cyclic Jacobi rotations (deterministic order).
function jacobiEigen(A) {
  const n = A.length, a = A.map((row) => row.slice());
  const V = a.map((row, i) => row.map((_, j) => (i === j ? 1 : 0)));
  for (let sweep = 0; sweep < 100; sweep += 1) {
    let off = 0;
    for (let i = 0; i < n; i += 1) for (let j = i + 1; j < n; j += 1) off += a[i][j] * a[i][j];
    if (off < 1e-30) break;
    for (let p = 0; p < n; p += 1) {
      for (let q = p + 1; q < n; q += 1) {
        if (Math.abs(a[p][q]) < 1e-300) continue;
        const tau = (a[q][q] - a[p][p]) / (2 * a[p][q]);
        const t = Math.sign(tau || 1) / (Math.abs(tau) + Math.sqrt(1 + tau * tau));
        const c = 1 / Math.sqrt(1 + t * t), sn = t * c;
        for (let k = 0; k < n; k += 1) {
          const akp = a[k][p], akq = a[k][q];
          a[k][p] = c * akp - sn * akq; a[k][q] = sn * akp + c * akq;
        }
        for (let k = 0; k < n; k += 1) {
          const apk = a[p][k], aqk = a[q][k];
          a[p][k] = c * apk - sn * aqk; a[q][k] = sn * apk + c * aqk;
        }
        for (let k = 0; k < n; k += 1) {
          const vkp = V[k][p], vkq = V[k][q];
          V[k][p] = c * vkp - sn * vkq; V[k][q] = sn * vkp + c * vkq;
        }
      }
    }
  }
  return { values: a.map((row, i) => row[i]), vectors: V };
}

// Harmonic normal modes of the surface at equilibrium for one isotopologue: a central-difference
// Hessian of computeForces, mass-weighted and diagonalised. Returns the three vibrations (the six
// translations and rotations have zero eigenvalues), each named by its internal-coordinate motion.
function normalModes(mass) {
  const x0 = flatten(equilibriumPositions());
  const m9 = NUCLEI.flatMap((k) => [mass[k], mass[k], mass[k]]);
  const h = 1e-4;
  const H = x0.map(() => new Array(9).fill(0));
  for (let j = 0; j < 9; j += 1) {
    const xp = x0.slice(), xm = x0.slice();
    xp[j] += h; xm[j] -= h;
    const fp = computeForces(unflatten(xp)), fm = computeForces(unflatten(xm));
    const gp = flatten({ O: fp.fO, H1: fp.fH1, H2: fp.fH2 }), gm = flatten({ O: fm.fO, H1: fm.fH1, H2: fm.fH2 });
    for (let i = 0; i < 9; i += 1) H[i][j] = -(gp[i] - gm[i]) / (2 * h);
  }
  const W = H.map((row, i) => row.map((_, j) => 0.5 * (H[i][j] + H[j][i]) / Math.sqrt(m9[i] * m9[j])));
  const eig = jacobiEigen(W);
  const order = eig.values.map((val, i) => i).sort((i, j) => eig.values[j] - eig.values[i]).slice(0, 3);
  const eq = equilibriumPositions();
  const u1 = unit(eq.H1), u2 = unit(eq.H2);
  const modes = order.map((col) => {
    const vector = eig.vectors.map((row) => row[col]);
    const d = unflatten(vector.map((e, i) => e / Math.sqrt(m9[i])));
    const dr1 = dot(sub(d.H1, d.O), u1), dr2 = dot(sub(d.H2, d.O), u2);
    return { omega: Math.sqrt(eig.values[col]), vector, dr1, dr2 };
  });
  modes.sort((p, q) => p.omega - q.omega);
  modes[0].name = "bend";
  for (const mode of modes.slice(1)) mode.name = mode.dr1 * mode.dr2 > 0 ? "symmetric_stretch" : "antisymmetric_stretch";
  return { modes, x0, m9 };
}

const COORDINATE = {
  symmetric_stretch: (obs) => 0.5 * (obs.bond1 + obs.bond2),
  antisymmetric_stretch: (obs) => 0.5 * (obs.bond1 - obs.bond2),
  bend: (obs) => obs.angle
};

function quasiClassicalFundamentals(rng, mass) {
  const { modes, x0, m9 } = normalModes(mass);
  const harmonic = {}, fundamentals = {};
  let worstDrift = 0;
  const toCm1 = (omega) => omega / (2 * Math.PI * C_CM_PER_FS);
  for (const target of modes) {
    harmonic[target.name] = toCm1(target.omega);
    const power = new Float64Array(SPECTRUM_STEPS / 2 + 1);
    for (let rep = 0; rep < QC_REPLICAS; rep += 1) {
      const x = x0.slice(), xv = new Array(9).fill(0);
      let evib = 0;
      for (const mode of modes) {
        const energy = HBAR * mode.omega * (mode === target ? 1.0 : 0.5);
        const phase = 2 * Math.PI * rng.uniform();
        const amp = Math.sqrt(2 * energy) / mode.omega;
        for (let i = 0; i < 9; i += 1) {
          const e = mode.vector[i] / Math.sqrt(m9[i]);
          x[i] += amp * Math.cos(phase) * e;
          xv[i] -= amp * mode.omega * Math.sin(phase) * e;
        }
        evib += energy;
      }
      const pos = unflatten(x), vel = unflatten(xv);
      removeRigidMotion(pos, vel, mass);
      const replica = { pos, vel, mass, force: computeForces(pos) };
      const series = new Float64Array(SPECTRUM_STEPS);
      let eMin = Infinity, eMax = -Infinity;
      for (let i = 0; i < SPECTRUM_STEPS; i += 1) {
        const obs = verletStep(replica);
        series[i] = COORDINATE[target.name](obs);
        eMin = Math.min(eMin, obs.etot); eMax = Math.max(eMax, obs.etot);
      }
      worstDrift = Math.max(worstDrift, (eMax - eMin) / evib);
      accumulatePower(series, power);
    }
    const binCm1 = 1 / (SPECTRUM_STEPS * DT * C_CM_PER_FS);
    // Anharmonic shifts are a few percent; this band excludes the overtone 2 nu2 below nu1.
    fundamentals[target.name] = peakCm1(power, [0.9 * harmonic[target.name], 1.05 * harmonic[target.name]], binCm1);
  }
  return { harmonic_cm1: harmonic, fundamentals_cm1: fundamentals, worst_energy_drift_fraction: worstDrift };
}

function initState() {
  const pos = equilibriumPositions();
  // Deliberate kick: stretch the H1 bond +0.20 A and bend H2 by +6 deg so both
  // the stretch and bend modes are excited (a clean, reproducible perturbation;
  // no RNG, so the run is exactly reproducible).
  pos.H1 = scale(unit(pos.H1), R0 + 0.20);
  const bendBy = 6.0 * DEG;
  const half = THETA0 / 2 + bendBy;
  pos.H2 = v(R0 * Math.cos(-half), R0 * Math.sin(-half), 0);
  const vel = { O: v(0, 0, 0), H1: v(0, 0, 0), H2: v(0, 0, 0) };
  const force = computeForces(pos);
  return {
    pos, vel, force, tick: 0, initialized: true,
    e0: force.pe,                 // initial (all-potential) total energy
    maxBond: Math.max(force.bond1, force.bond2),
    minBond: Math.min(force.bond1, force.bond2),
    sumBond: 0, sumAngle: 0, nAcc: 0,
    etotMin: Infinity, etotMax: -Infinity
  };
}

function ensureState(ctx) {
  if (!ctx.state || typeof ctx.state !== "object") {
    throw new Error("hook ctx.state unavailable");
  }
  if (!ctx.state.initialized) {
    Object.assign(ctx.state, initState());
  }
  return ctx.state;
}

globalThis.TRECH_HOOKS = {
  onInit(ctx) {
    ctx.emit("scenario", {
      kind: "h2o_molecule_stability",
      model: "anharmonic valence water: Morse stretches, coupled harmonic bend (classical MD in hook layer)",
      r0_A: R0, theta0_deg: THETA0 / DEG, dt_fs: DT, ticks: TOTAL_TICKS
    });
  },

  onEventStart(ctx) {
    const state = ensureState(ctx);
    if (!ctx.event) return;
    state.tick += 1;
    const obs = verletStep(state);

    state.maxBond = Math.max(state.maxBond, obs.bond1, obs.bond2);
    state.minBond = Math.min(state.minBond, obs.bond1, obs.bond2);
    state.sumBond += 0.5 * (obs.bond1 + obs.bond2);
    state.sumAngle += obs.angle;
    state.nAcc += 1;
    state.etotMin = Math.min(state.etotMin, obs.etot);
    state.etotMax = Math.max(state.etotMax, obs.etot);

    // The integrated nuclei themselves, for the classic 3D viewer / Studio. Every 2 ticks
    // (0.4 fs) resolves the ~9 fs O-H stretch; positions are the Verlet state, unmodified.
    if (state.tick % FRAME_EVERY === 0) {
      const at = (el, p) => ({ el, pos: [p.x, p.y, p.z] });
      const molecule = observer.atoms([{
        atoms: [at("O", state.pos.O), at("H", state.pos.H1), at("H", state.pos.H2)],
        bonds: [[0, 1], [0, 2]]
      }]);
      ctx.emit("material_frame", TRECH_VIEWS["h2o_molecule_stability"]["frame0"](DEG, DT, FRAME_EVERY, R0, THETA0, TOTAL_TICKS, molecule, obs, observer, state));
    }

    if (state.tick % WINDOW === 0) {
      ctx.emit("molecule_snapshot", {
        tick: state.tick, time_fs: state.tick * DT,
        bond1_A: obs.bond1, bond2_A: obs.bond2, angle_deg: obs.angle / DEG,
        pe: obs.pe, ke: obs.ke, etot: obs.etot
      });
    }

    if (state.tick === TOTAL_TICKS) {
      const meanBond = state.sumBond / state.nAcc;
      const meanAngle = state.sumAngle / state.nAcc / DEG;
      // Energy drift relative to the initial energy (NVE => should be ~0).
      const energyDrift = Math.abs(state.etotMax - state.etotMin) / Math.abs(state.e0);
      // "Exploded" if any bond ever exceeded 1.6x its equilibrium length.
      const exploded = state.maxBond > 1.6 * R0;
      const bondsStable = !exploded &&
                          Math.abs(meanBond - R0) < 0.15 &&
                          Math.abs(meanAngle - THETA0 / DEG) < 8.0;
      const energyConserved = energyDrift < 0.02;   // <2% over the whole run
      ctx.emit("molecule_summary", {
        ticks: state.tick, time_fs: state.tick * DT,
        mean_bond_A: meanBond, max_bond_A: state.maxBond, min_bond_A: state.minBond,
        mean_angle_deg: meanAngle,
        energy_drift_fraction: energyDrift,
        validation: TRECH_CHECKS["h2o_molecule_stability"]["checks0"](bondsStable, energyConserved, exploded)
      });
      const forceField = { frr: FRR, frr2: FRR2, frt: FRT, ftt: FTT, r0: R0, theta0: THETA0,
                           isotope: ISOTOPE, cCmPerFs: C_CM_PER_FS };
      const spectrum = thermalSpectrum(ctx.rng);
      spectrum.validation = TRECH_CHECKS["h2o_molecule_stability"]["spectrum0"](spectrum, forceField);
      ctx.emit("molecule_spectrum", spectrum);
      const fundamentals = {
        method: "quasi-classical correspondence: one quantum of action in the excited normal mode, " +
                "zero-point half quanta in the others, random phases; Hann-windowed FFT peak of the excited coordinate",
        action_quanta: { excited: 1.0, other_modes: 0.5 },
        replicas_per_mode: QC_REPLICAS, steps_per_replica: SPECTRUM_STEPS, dt_fs: DT,
        isotopologues: { H2O: quasiClassicalFundamentals(ctx.rng, H2O),
                         D2O: quasiClassicalFundamentals(ctx.rng, D2O) }
      };
      fundamentals.validation = TRECH_CHECKS["h2o_molecule_stability"]["fundamentals0"](fundamentals, forceField);
      ctx.emit("molecule_fundamentals", fundamentals);
    }
  }
};

// The Geant4 side is just a deterministic per-event clock (geantino, no
// transport). threads:1 keeps the one-tick-per-event MD reproducible.
globalThis.TRECH_CONFIG = {
  environment: { worldSizeMm: units.nm(2.0), worldMaterial: "G4_Galactic" },
  beam: { particle: "geantino", energyMeV: 0.0, direction: [0, 0, 1] },
  run: { nEvents: TOTAL_TICKS, seed: 18181818, threads: 1 },
  determinism: { mode: "predictive" },
  system: { enable: true, mode: "steady_state", frame: "point_agnostic",
            ensemble: "h2o_molecule_stability" },
  geometry: {
    volumes: [
      geometry.boxVolume({
        name: "molecule_cell",
        material: "G4_Galactic",
        sizeMm: [units.nm(1.0), units.nm(1.0), units.nm(1.0)],
        positionMm: [0, 0, 0],
        tags: ["molecule", "h2o", "md"]
      })
    ]
  }
};
