// Quantized internal levels of a declared molecule, and the features the engine's level-exchange
// operator reads. Importing this file draws no random values and runs no physics.
//
// A scenario declares a molecule's STRUCTURE: its atoms (element + mass number), their positions
// along the molecular axis, which nuclei are exchanged by a rotation (and their nuclear spin), and
// its measured vibrational fundamentals. The atomic masses come from Geant4's isotope tables
// (materialProbe.includeIsotopes), never from this file. From those, `ladder` builds the level
// ladder of each internal mode:
//
//   * rotation of a linear molecule: rigid-rotor levels E_J = B J(J+1), B = hbar^2 / (2 I), with
//     I the moment of inertia of the declared geometry and Geant4 masses. When a rotation
//     exchanges identical nuclei, nuclear-spin statistics split the levels into two classes
//     (even and odd J) that collisions do not interconvert, so each class climbs its own ladder in
//     steps of dJ = 2 (ortho/para hydrogen, ortho/para nitrogen; CO2 has only even J);
//   * each vibrational normal mode: a harmonic ladder E_v = v * theta with theta from the declared
//     fundamental, and level degeneracy C(v + d - 1, d - 1) for a d-fold degenerate mode (the CO2
//     bend is d = 2).
//
// What happens on those ladders is not decided here: the scenario hands each molecule's quantum
// numbers and the `transitionFeatures` below to ctx.react, whose learned operator gives the
// up/down odds and whose engine draws the jumps.
//
// `reference` is validation-only: exact partition-function thermodynamics of the same ladders and
// the classical equipartition limits. It is what the validation companion grades the engine's
// emerged state against; nothing on the scenario's decision path may call it.
//
// Limits (queued in AGENTS/scenarios/chemistry/ROADMAP.md): rigid rotor + harmonic oscillator
// (no centrifugal distortion, anharmonicity, rotation-vibration coupling or l-type doubling);
// linear molecules and atoms only; the electronic ground state only; the spectroscopic
// fundamentals are declared measured inputs, not predicted from Geant4.
globalThis.TRECH_MOLECULAR_LEVELS = (function () {
  "use strict";
  // Engine trace channel (docs/engine/engine_trace.md), silent unless tracing is on. trech and the
  // Node model loader provide TRECH_TRACE, plain Node loads js/trech_trace.js, any other host
  // gets a no-op. Logging never changes a result.
  const trace = (globalThis.TRECH_TRACE || (typeof require === "function" ? require("./trech_trace.js") : null) ||
    {channel: () => ({info() {}, log() {}, debug() {}, trace() {}, count() {}, enabled: () => false,
      span: (name, fn) => fn()})}).channel("molecular_levels");
  // The reference thermodynamics is an authored law (validation only): each public step is
  // reported so the run summary can count it (ctx.authored).
  const authored = (globalThis.TRECH_TRACE && globalThis.TRECH_TRACE.authored) || function () {};

  // CODATA 2018 exact/recommended values.
  const CONSTANTS = Object.freeze({
    hbarJs: 1.054571817e-34,          // J s
    kBJK: 1.380649e-23,               // J / K (exact)
    amuKg: 1.66053906660e-27,         // kg
    secondRadiationCmK: 1.438776877,  // h c / k in cm K (exact)
    angstromM: 1e-10
  });

  function finitePositive(value, what) {
    if (typeof value !== "number" || !Number.isFinite(value) || value <= 0) {
      throw new RangeError(what + " must be a finite positive number");
    }
    return value;
  }

  function lnChoose(n, k) {
    // ln C(n, k) for small integers, summed in a fixed order.
    let s = 0;
    for (let i = 1; i <= k; i++) s += Math.log((n - k + i) / i);
    return s;
  }

  // structure: { name, atoms: [{symbol, massNumber, positionA}], linear: bool,
  //              exchanged_nuclear_spin: number|null (spin of the nuclei a C2 rotation exchanges;
  //              null when no rotation exchanges identical nuclei),
  //              vibrations: [{name, wavenumber_cm1, degeneracy}] }
  // massesAmu: one Geant4 atomic mass per declared atom, in order.
  function ladder(structure, massesAmu) {
    if (!structure || !Array.isArray(structure.atoms) || structure.atoms.length === 0) {
      throw new Error("molecular ladder needs declared atoms");
    }
    if (!Array.isArray(massesAmu) || massesAmu.length !== structure.atoms.length) {
      throw new Error("molecular ladder needs one Geant4 mass per declared atom");
    }
    massesAmu.forEach((m, i) => finitePositive(m, "Geant4 mass of atom " + i));
    const massAmu = massesAmu.reduce((a, b) => a + b, 0);
    const modes = [];
    let classes = [{ name: "all", parity: 0, weight: 1, jStep: 1 }];
    if (structure.atoms.length > 1) {
      if (!structure.linear) throw new Error("only linear molecules are supported");
      let zcm = 0;
      structure.atoms.forEach((a, i) => { zcm += massesAmu[i] * a.positionA; });
      zcm /= massAmu;
      let inertia = 0;   // kg m^2
      structure.atoms.forEach((a, i) => {
        const dz = (a.positionA - zcm) * CONSTANTS.angstromM;
        inertia += massesAmu[i] * CONSTANTS.amuKg * dz * dz;
      });
      finitePositive(inertia, "moment of inertia");
      const bK = CONSTANTS.hbarJs * CONSTANTS.hbarJs / (2 * inertia) / CONSTANTS.kBJK;
      const spin = structure.exchanged_nuclear_spin;
      if (spin !== null && spin !== undefined) {
        // Nuclear-spin statistics of a C2 exchange: for bosons (integer spin) the symmetric spin
        // states pair with even J; for fermions with odd J.
        const twoI = Math.round(2 * spin);
        const total = (twoI + 1) * (twoI + 1);
        const sym = (twoI + 1) * (twoI + 2) / 2, anti = total - sym;
        const boson = twoI % 2 === 0;
        classes = [
          { name: "even_j", parity: 0, weight: boson ? sym : anti, jStep: 2 },
          { name: "odd_j", parity: 1, weight: boson ? anti : sym, jStep: 2 }
        ].filter((c) => c.weight > 0);
      }
      modes.push({ name: "rotation", kind: "rotor", rotationalConstantK: bK, momentOfInertiaKgM2: inertia });
      for (const v of structure.vibrations || []) {
        const theta = finitePositive(v.wavenumber_cm1, "vibrational wavenumber") * CONSTANTS.secondRadiationCmK;
        modes.push({ name: v.name, kind: "oscillator", thetaK: theta,
                     degeneracy: Math.max(1, Math.round(v.degeneracy || 1)) });
      }
    }
    const totalWeight = classes.reduce((a, c) => a + c.weight, 0);
    classes.forEach((c) => { c.normalFraction = c.weight / totalWeight; });
    return { name: structure.name, massAmu, modes, classes };
  }

  // Quantum number of mode `mode` for a molecule of class `cls` at ladder index q.
  function rotorJ(cls, q) { return cls.jStep === 2 ? cls.parity + 2 * q : q; }

  function levelEnergyK(mode, cls, q) {
    if (mode.kind === "rotor") {
      const j = rotorJ(cls, q);
      return mode.rotationalConstantK * j * (j + 1);
    }
    return mode.thetaK * q;
  }

  function lnDegeneracy(mode, cls, q) {
    if (mode.kind === "rotor") return Math.log(2 * rotorJ(cls, q) + 1);
    return mode.degeneracy === 1 ? 0 : lnChoose(q + mode.degeneracy - 1, mode.degeneracy - 1);
  }

  // Features of a jump of `step` ladder rungs up and down from index q at bath temperature T.
  // A jump down that would leave the ladder carries zero gap and zero degeneracy change: the engine
  // refuses it for availability, so it never happens.
  function transitionFeatures(mode, cls, q, step, temperatureK, out) {
    const e = levelEnergyK(mode, cls, q), g = lnDegeneracy(mode, cls, q);
    const o = out || {};
    o.gap_up_over_kt = (levelEnergyK(mode, cls, q + step) - e) / temperatureK;
    o.ln_degeneracy_up = lnDegeneracy(mode, cls, q + step) - g;
    if (q >= step) {
      o.gap_down_over_kt = (e - levelEnergyK(mode, cls, q - step)) / temperatureK;
      o.ln_degeneracy_down = lnDegeneracy(mode, cls, q - step) - g;
    } else {
      o.gap_down_over_kt = 0;
      o.ln_degeneracy_down = 0;
    }
    return o;
  }

  // ---- validation-only reference thermodynamics -------------------------------------------------
  // Per molecule, in units of k (energies in K). Classes of a symmetric rotor are separate species
  // (frozen spin isomers) mixed at `fractions` (default: their normal, high-temperature fractions).
  function modeSums(mode, cls, temperatureK) {
    // ln Z, U = <E>, Var(E) of one mode for one class.
    if (mode.kind === "oscillator") {
      const x = mode.thetaK / temperatureK, d = mode.degeneracy;
      const ex = Math.exp(-x);
      const lnZ = -d * Math.log1p(-ex);
      const u = d * mode.thetaK * ex / (1 - ex);
      const varE = d * mode.thetaK * mode.thetaK * ex / ((1 - ex) * (1 - ex));
      return { lnZ, u, varE };
    }
    // Rotor: direct sum (the ladder is summed until the terms are negligible).
    let z = 0, s1 = 0, s2 = 0;
    const e0 = levelEnergyK(mode, cls, 0);
    for (let q = 0; q < 100000; q++) {
      const e = levelEnergyK(mode, cls, q) - e0;
      const w = Math.exp(lnDegeneracy(mode, cls, q) - e / temperatureK);
      z += w; s1 += w * e; s2 += w * e * e;
      if (q > 4 && e / temperatureK > 60) break;
    }
    const u = s1 / z;
    return { lnZ: Math.log(z), u: u + e0, varE: s2 / z - u * u };
  }

  function internalThermo(lad, temperatureK, fractions) {
    authored("molecular_levels.reference_thermo");
    finitePositive(temperatureK, "temperature");
    let u = 0, cv = 0, s = 0;
    lad.classes.forEach((cls, ci) => {
      const x = fractions ? fractions[ci] : cls.normalFraction;
      if (!(x > 0)) return;
      let lnZ = 0, uc = 0, varE = 0;
      for (const mode of lad.modes) {
        const m = modeSums(mode, cls, temperatureK);
        lnZ += m.lnZ; uc += m.u; varE += m.varE;
      }
      // Energies are measured from each class's own ground level for the entropy (the class's
      // ground-level offset is a constant that a frozen isomer never crosses).
      const e0 = lad.modes.reduce((a, mode) => a + levelEnergyK(mode, cls, 0), 0);
      u += x * uc;
      cv += x * varE / (temperatureK * temperatureK);
      s += x * (lnZ + (uc - e0) / temperatureK);
    });
    return { uK: u, cv, s };
  }

  // Exact quantum isentrope of the ideal gas: the temperature at which the total entropy at volume
  // ratio (V0/V1) equals the initial one.
  function isentropeTemperature(lad, t0, volumeRatio, fractions) {
    authored("molecular_levels.reference_isentrope");
    const s0 = internalThermo(lad, t0, fractions).s;
    const target = (T) => 1.5 * Math.log(T / t0) - Math.log(volumeRatio) +
      internalThermo(lad, T, fractions).s - s0;
    let lo = t0, hi = t0 * Math.pow(volumeRatio, 2 / 3) * 1.000001;
    for (let i = 0; i < 200; i++) {
      const mid = 0.5 * (lo + hi);
      if (target(mid) > 0) hi = mid; else lo = mid;
    }
    return 0.5 * (lo + hi);
  }

  // Classical equipartition: every quadratic term holds kT/2. `includeVibration=false` is the rigid
  // classical molecule (vibrations frozen by hand).
  function classicalCv(lad, includeVibration) {
    let cv = 1.5;
    if (lad.modes.some((m) => m.kind === "rotor")) cv += 1.0;   // linear: two rotational axes
    if (includeVibration) {
      for (const m of lad.modes) if (m.kind === "oscillator") cv += m.degeneracy;
    }
    return cv;
  }

  function classicalIsentropeTemperature(lad, t0, volumeRatio, includeVibration) {
    authored("molecular_levels.reference_classical_isentrope");
    return t0 * Math.pow(volumeRatio, 1 / classicalCv(lad, includeVibration));
  }

  trace.debug("loaded");
  return {
    CONSTANTS, ladder, rotorJ, levelEnergyK, lnDegeneracy, transitionFeatures,
    reference: { internalThermo, isentropeTemperature, classicalCv, classicalIsentropeTemperature }
  };
})();
