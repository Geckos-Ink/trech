// Expected output contract, comparison references and the scenario's own verdict. Every reference
// here is validation-only: the exact partition-function thermodynamics of the declared levels
// (TRECH_MOLECULAR_LEVELS.reference), classical equipartition and NIST's measured heat capacities.
// The physics script calls checks0 once, after the run; nothing returned feeds back.
TRECH_VALIDATIONS["gas_compression_heat"] = {
  "schema": "trech_scenario_validation_v1",
  "scenario": "gas_compression_heat",
  "scope": "A piston compresses a declared gas (argon, nitrogen, carbon dioxide or normal hydrogen) 5x in 0.5 s, then holds for 120 s. Representative molecules carry rotational/vibrational quantum numbers; ctx.react relaxes them with engine-enforced detailed balance, booking every jump's energy against the translational energy. Graded: the emerged level populations and heat capacity against exact quantum statistics and NIST, the end-of-stroke temperature against the exact quantum isentrope (and away from classical equipartition), the first-law ledger, and heat dispersing into the steel head and piston.",
  "checks": [
    {"file": "trech_scores.jsonl", "phase": "run_end", "field": "n_events", "op": "gt", "expected": 0},
    {"file": "trech_scores.jsonl", "phase": "run_end", "field": "hook_emit_dropped_count", "op": "eq", "expected": 0, "missing": 0},
    {"tag": "gas_compression_summary", "field": "validation.quantum_heat_dispersion_validated", "op": "eq", "expected": true}
  ],
  "family_case": "gas_compression_quantum_heat",
  "family_summary": "Per gas: Boltzmann level populations and heat capacity at the start, end-of-stroke temperature within 1 % of the exact quantum isentrope, the classical limits rejected, an exact energy ledger, heat leaving through the walls and in-domain operators.",
  "family_checks": [
    {"id": "populations_follow_boltzmann", "tag": "gas_compression_summary", "field": "validation.populations_follow_boltzmann", "op": "eq", "expected": true},
    {"id": "heat_capacity_matches_quantum_reference", "tag": "gas_compression_summary", "field": "validation.heat_capacity_matches_quantum_reference", "op": "eq", "expected": true},
    {"id": "isentrope_matches_quantum", "tag": "gas_compression_summary", "field": "validation.isentrope_matches_quantum", "op": "eq", "expected": true},
    {"id": "energy_ledger_closed", "tag": "gas_compression_summary", "field": "validation.energy_ledger_closed", "op": "eq", "expected": true},
    {"id": "heat_dispersed_to_walls", "tag": "gas_compression_summary", "field": "validation.heat_dispersed_to_walls", "op": "eq", "expected": true},
    {"id": "engine_detailed_balance", "tag": "gas_compression_summary", "field": "validation.engine_detailed_balance", "op": "eq", "expected": true},
    {"id": "operators_in_domain", "tag": "gas_compression_summary", "field": "validation.operators_in_domain", "op": "eq", "expected": true},
    {"id": "quantum_heat_dispersion_validated", "tag": "gas_compression_summary", "field": "validation.quantum_heat_dispersion_validated", "op": "eq", "expected": true}
  ],
  "family_sweeps": [
    {
      "family_case": "gas_compression_quantum_heat_across_gases",
      "summary": "The same stroke for every declared gas, joined with the default carbon dioxide run (no --param): monatomic argon (no internal levels, the exact 5/3 isentrope), nitrogen (rotation classical, vibration frozen), carbon dioxide (bend partly excited) and normal hydrogen at 77 K (rotation mostly frozen, ortho/para held at 3:1). Every gas passes its own scenario verdict; every molecular gas rejects classical equipartition.",
      "runs": [
        {"id": "carbon_dioxide", "params": {}},
        {"id": "nitrogen", "params": {"gas": "\"nitrogen\""}},
        {"id": "argon", "params": {"gas": "\"argon\""}},
        {"id": "hydrogen_77k", "params": {"gas": "\"hydrogen\"", "initial_temperature_k": 77, "fill_amount_mol": 0.0622}}
      ],
      "checks": [
        {"id": "validated", "each_run": true, "tag": "gas_compression_summary", "field": "validation.quantum_heat_dispersion_validated", "op": "eq", "expected": true},
        {"id": "classical_rejected", "each_run": ["carbon_dioxide", "nitrogen", "hydrogen_77k"], "tag": "gas_compression_summary", "field": "validation.classical_equipartition_rejected", "op": "eq", "expected": true},
        {"id": "isentrope_within_1pct", "each_run": true, "tag": "gas_compression_summary", "field": "validation.end_of_stroke_relative_error", "op": "within", "expected": 0, "abs_tol": 0.01}
      ]
    }
  ],
  "physics_status": "experimental",
  "limitations": "Rigid-rotor + harmonic levels from declared structure (no anharmonicity, centrifugal distortion, rotation-vibration coupling or l-doubling; ~0.2-0.3 % low Cp for CO2/H2 at 300 K). Ideal gas: no intermolecular potential, so no virial (real-gas) correction. Spectroscopic fundamentals, collision numbers and hard-sphere diameters are declared literature inputs, not Geant4-derived. Translational piston work (with energy-conserving pressure equalisation between slabs), the hard-sphere collision rate and the finite-volume face flux are authored. One jump per mode and call: relaxation faster than a call is capped by the call count, and the lag across 4 substeps per event produces a little entropy (about +0.3 % on N2's end temperature). The end-of-stroke reference starts from the core's energy at release; its standard error covers only the frozen-time window, not the finite-ensemble draw before the stroke. Axial slabs only: the PTFE barrel is treated as insulating. The conductivity operator is distilled from hard-sphere Chapman-Enskog + Eucken (about 5 % below measured conductivities).",
  "reference": "tools/validation/trech_validation/cases.py"
};

globalThis.TRECH_CHECKS = globalThis.TRECH_CHECKS || {};
TRECH_CHECKS["gas_compression_heat"] = Object.assign(TRECH_CHECKS["gas_compression_heat"] || {}, {
// NIST Chemistry WebBook Shomate coefficients for the ideal-gas heat capacity Cp (J/mol/K),
// t = T/1000: Cp = A + B t + C t^2 + D t^3 + E / t^2. Measured reference, valid only inside `range`.
"nistShomate": {
  argon: { range: [298, 6000], A: 20.78600, B: 2.825911e-7, C: -1.464191e-7, D: 1.092131e-8, E: -3.661371e-8 },
  nitrogen: { range: [100, 500], A: 28.98641, B: 1.853978, C: -9.647459, D: 16.63537, E: 0.000117 },
  carbon_dioxide: { range: [298, 1200], A: 24.99735, B: 55.18696, C: -33.69137, D: 7.948387, E: -0.136638 },
  hydrogen: { range: [298, 1000], A: 33.066178, B: -11.363417, C: 11.432816, D: -2.772874, E: -0.158558 }
},
"nistCp": function(gas, temperatureK) {
  const s = this.nistShomate[gas];
  if (!s || temperatureK < s.range[0] - 2 || temperatureK > s.range[1]) return null;
  const t = temperatureK / 1000;
  return s.A + s.B * t + s.C * t * t + s.D * t * t * t + s.E / (t * t);
},
// Mean energy of one mode above each class's ground level, mixed over the assigned class
// fractions: the exact Boltzmann value the emerged populations are graded against.
"modeMeanEnergyK": function(lad, modeIndex, temperatureK, fractions) {
  const L = globalThis.TRECH_MOLECULAR_LEVELS;
  const mode = lad.modes[modeIndex];
  let u = 0;
  lad.classes.forEach((cls, ci) => {
    const x = fractions[ci];
    if (!(x > 0)) return;
    const e0 = L.levelEnergyK(mode, cls, 0);
    let z = 0, s1 = 0;
    for (let q = 0; q < 100000; q++) {
      const e = L.levelEnergyK(mode, cls, q) - e0;
      const w = Math.exp(L.lnDegeneracy(mode, cls, q) - e / temperatureK);
      z += w; s1 += w * e;
      if (q > 4 && e / temperatureK > 60) break;
    }
    u += x * s1 / z;
  });
  return u;
},
// Temperature of the equilibrium gas whose energy per molecule (translation plus every mode, each
// from its class's ground level, K) equals energyK.
"equilibriumTemperatureK": function(lad, fractions, energyK, guessK) {
  const f = (T) => 1.5 * T + lad.modes.reduce((a, _, mi) => a + this.modeMeanEnergyK(lad, mi, T, fractions), 0) - energyK;
  let lo = 0.5 * guessK, hi = 2 * guessK;
  for (let i = 0; i < 100; i++) {
    const mid = 0.5 * (lo + hi);
    if (f(mid) > 0) hi = mid; else lo = mid;
  }
  return 0.5 * (lo + hi);
},
"checks0": function(d, lad) {
  const L = globalThis.TRECH_MOLECULAR_LEVELS;
  const R = 8.314462618;
  const T0 = d.conditions.initial_temperature_k, r = d.conditions.compression_ratio;
  const fractions = d.ladder.classes.map((c) => c.assigned_fraction);
  const hasInternal = lad.modes.length > 0;

  // 1. Level populations at the start: every mode's mean energy against exact Boltzmann.
  const prep = d.preparation;
  const modeChecks = lad.modes.map((mode, mi) => {
    const exact = this.modeMeanEnergyK(lad, mi, T0, fractions);
    const emerged = prep.mode_energy_k[mi], se = prep.mode_energy_standard_error_k[mi];
    const tolerance = 4 * se + 0.005 * T0;
    return { mode: mode.name, exact_k: exact, emerged_k: emerged, standard_error_k: se,
             tolerance_k: tolerance, pass: Math.abs(emerged - exact) <= tolerance };
  });
  const thermo0 = L.reference.internalThermo(lad, T0, fractions);
  const cintTol = 4 * prep.internal_heat_capacity_standard_error_k + 0.03;
  const cintPass = !hasInternal || Math.abs(prep.internal_heat_capacity_k - thermo0.cv) <= cintTol;

  // 2. Heat capacity against measurement (NIST), where the Shomate fit covers T0.
  const cpNist = this.nistCp(d.gas, T0);
  const cpEmerged = (2.5 + (hasInternal ? prep.internal_heat_capacity_k : 0)) * R;
  const cpExact = (2.5 + thermo0.cv) * R;

  // 3. End of stroke against the exact quantum isentrope and the classical limits.
  // The core is graded on its own volume ratio (the walls' cooling leaves it a little short of r)
  // and from its own energy at release: the representative ensemble's internal energy when the hold
  // at T0 ends is one draw (a few kelvin per molecule off the canonical mean), and the stroke
  // conserves it. The start temperature is the equilibrium state holding that energy.
  const tEnd = d.end_of_stroke.core_temperature_k, seEnd = d.end_of_stroke.core_temperature_standard_error_k;
  const rCore = d.end_of_stroke.core_volume_ratio;
  const rel = prep.release;
  const tStart = hasInternal ? this.equilibriumTemperatureK(lad, fractions,
    1.5 * rel.core_translational_temperature_k + rel.core_internal_energy_k, T0) : T0;
  const tExact = L.reference.isentropeTemperature(lad, tStart, rCore, fractions);
  const tClassicalFull = L.reference.classicalIsentropeTemperature(lad, tStart, rCore, true);
  const tClassicalRigid = L.reference.classicalIsentropeTemperature(lad, tStart, rCore, false);
  const relErr = tEnd / tExact - 1;
  const isentropePass = Math.abs(relErr) <= 0.01;
  const classicalGap = Math.abs(tClassicalFull - tExact);
  const classicalRejected = hasInternal ? (classicalGap > 5 * Math.abs(tEnd - tExact)) : null;

  // 4. Energy ledger and heat dispersion.
  const ledgerPass = d.energy_ledger.relative_residual < 1e-9;
  const rise = tEnd - d.conditions.wall_temperature_k;
  const left = d.hold.core_temperature_k - d.conditions.wall_temperature_k;
  const dispersed = d.energy_ledger.heat_to_walls_j > 0 && left < 0.5 * rise;

  // 5. Engine paths.
  const relax = d.operators.level_relaxation, cond = d.operators.conductivity;
  const balancePass = !hasInternal ||
    (relax.detailed_balance_non_finite === 0 && relax.detailed_balance_mean_acceptance > 0 &&
     relax.detailed_balance_mean_acceptance <= 1);
  const inDomain = (!hasInternal || relax.out_of_domain <= 0.01 * relax.inferences) &&
                   cond.out_of_domain <= 0.01 * cond.inferences;

  const populations = modeChecks.every((m) => m.pass);
  const all = populations && cintPass && isentropePass && ledgerPass && dispersed && balancePass &&
              inDomain && classicalRejected !== false;
  return {
    references: {
      exact_isentrope_temperature_k: tExact,
      classical_equipartition_temperature_k: tClassicalFull,
      classical_rigid_molecule_temperature_k: tClassicalRigid,
      exact_internal_heat_capacity_k: thermo0.cv,
      exact_cp_j_mol_k: cpExact,
      nist_cp_j_mol_k: cpNist,
      nist_source: cpNist === null ? null : "NIST Chemistry WebBook, Shomate equation (ideal gas)"
    },
    mode_populations: modeChecks,
    emerged_cp_j_mol_k: cpEmerged,
    cp_relative_error_vs_nist: cpNist === null ? null : cpEmerged / cpNist - 1,
    cp_relative_error_vs_exact: cpEmerged / cpExact - 1,
    end_of_stroke_relative_error: relErr,
    end_of_stroke_z_score: seEnd > 1e-9 * tEnd ? (tEnd - tExact) / seEnd : null,
    core_volume_ratio: rCore,
    release_temperature_k: tStart,
    classical_equipartition_relative_error: tClassicalFull / tExact - 1,
    populations_follow_boltzmann: populations,
    heat_capacity_matches_quantum_reference: cintPass,
    // Reported, not gated: rigid-rotor + harmonic levels sit ~0.2-0.3 % below NIST for CO2/H2.
    heat_capacity_within_1pct_of_nist: cpNist === null ? null : Math.abs(cpEmerged / cpNist - 1) <= 0.01,
    isentrope_matches_quantum: isentropePass,
    classical_equipartition_rejected: classicalRejected,
    energy_ledger_closed: ledgerPass,
    heat_dispersed_to_walls: dispersed,
    engine_detailed_balance: balancePass,
    operators_in_domain: inDomain,
    quantum_heat_dispersion_validated: all
  };
}
});
