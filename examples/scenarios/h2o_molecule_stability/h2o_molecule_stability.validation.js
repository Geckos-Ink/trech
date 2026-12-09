// Expected output contract plus the exported suite family gate (family_checks).
TRECH_VALIDATIONS["h2o_molecule_stability"] = {
  "schema": "trech_scenario_validation_v1",
  "scenario": "h2o_molecule_stability",
  "scope": "Sputnik north-star item: simulate a single H2O molecule and show that its bonds are STABLE OVER TIME -- it oscillates around its equilibrium geometry without \"exploding\" (atoms flying apart).",
  "checks": [
    {
      "file": "trech_scores.jsonl",
      "phase": "run_end",
      "field": "n_events",
      "op": "gt",
      "expected": 0
    },
    {
      "file": "trech_scores.jsonl",
      "phase": "run_end",
      "field": "hook_emit_dropped_count",
      "op": "eq",
      "expected": 0,
      "missing": 0
    }
  ],
  "family_case": "h2o_molecule_bonds_stable",
  "family_summary": "Scenario stability verdict (bounded bonds near r0, total-energy drift below 2%) plus the 300 K thermal ensemble: its MD spectrum matches the force field's harmonic modes and measured harmonic constants within 1%, keeps measured water's mode order, holds its temperature within 10% and conserves energy in every replica. Quasi-classical fundamentals of H2O and of D2O (same surface, deuterium masses) lie within 2% of measured gas-phase fundamentals, and the numerical-Hessian modes match the GF analysis within 0.1%.",
  "family_checks": [
    {"id": "stable_without_exploding", "tag": "molecule_summary", "field": "validation.stable_without_exploding", "op": "eq", "expected": true},
    {"id": "md_matches_force_field_modes", "tag": "molecule_spectrum", "field": "validation.md_matches_force_field_modes", "op": "eq", "expected": true},
    {"id": "mode_order_as_measured", "tag": "molecule_spectrum", "field": "validation.mode_order_as_measured", "op": "eq", "expected": true},
    {"id": "ensemble_temperature_ok", "tag": "molecule_spectrum", "field": "validation.ensemble_temperature_ok", "op": "eq", "expected": true},
    {"id": "replicas_energy_conserved", "tag": "molecule_spectrum", "field": "validation.replicas_energy_conserved", "op": "eq", "expected": true},
    {"id": "md_matches_measured_harmonic", "tag": "molecule_spectrum", "field": "validation.md_matches_measured_harmonic", "op": "eq", "expected": true},
    {"id": "fundamentals_within_2pct", "tag": "molecule_fundamentals", "field": "validation.fundamentals_within_2pct", "op": "eq", "expected": true},
    {"id": "fundamentals_mode_order_as_measured", "tag": "molecule_fundamentals", "field": "validation.mode_order_as_measured", "op": "eq", "expected": true},
    {"id": "hessian_matches_gf", "tag": "molecule_fundamentals", "field": "validation.hessian_matches_gf", "op": "eq", "expected": true},
    {"id": "fundamentals_replicas_energy_conserved", "tag": "molecule_fundamentals", "field": "validation.replicas_energy_conserved", "op": "eq", "expected": true}
  ],
  "physics_status": "reference_only",
  "limitations": "authored anharmonic valence force field (Morse stretches, coupled harmonic bend; literature constants), not a particle-derived operator; no cubic/quartic bend terms",
  "reference": "tools/validation/trech_validation/cases.py"
};

globalThis.TRECH_CHECKS = globalThis.TRECH_CHECKS || {};
TRECH_CHECKS["h2o_molecule_stability"] = Object.assign(TRECH_CHECKS["h2o_molecule_stability"] || {}, {
"checks0": function(bondsStable, energyConserved, exploded) { return {
          stable_without_exploding: bondsStable && energyConserved,
          bonds_stable: bondsStable,
          energy_conserved: energyConserved,
          exploded: exploded
        }; },
// Validation only: the force field's harmonic normal modes from a Wilson GF analysis in symmetry
// coordinates (S1 = (r1 + r2)/sqrt2, S2 = theta, S3 = (r1 - r2)/sqrt2) for a bent XY2 molecule with
// the coupled quadratic field f_rr, f_rr', f_rt, f_tt. Independent of the integrator and of the
// scenario's numerical Hessian.
"gfModes": function(ff, mX, mY) {
  const muY = 1 / mY, muX = 1 / mX, a = ff.theta0, r = ff.r0;
  const g11 = muY + muX * (1 + Math.cos(a)), g12 = -Math.SQRT2 * muX * Math.sin(a) / r;
  const g22 = 2 / (r * r) * (muY + muX * (1 - Math.cos(a))), g33 = muY + muX * (1 - Math.cos(a));
  const f11 = ff.frr + ff.frr2, f12 = Math.SQRT2 * ff.frt, f22 = ff.ftt, f33 = ff.frr - ff.frr2;
  const tr = g11 * f11 + 2 * g12 * f12 + g22 * f22;
  const det = (g11 * g22 - g12 * g12) * (f11 * f22 - f12 * f12);
  const disc = Math.sqrt(tr * tr - 4 * det);
  const cm1 = (lambda) => Math.sqrt(lambda) / (2 * Math.PI * ff.cCmPerFs);
  return { symmetric_stretch: cm1((tr + disc) / 2), bend: cm1((tr - disc) / 2),
           antisymmetric_stretch: cm1(g33 * f33) };
},
// Measured gas-phase vibrations (cm^-1). Fundamentals: Shimanouchi, NIST CCCBDB. Harmonic
// constants (anharmonicity removed from the measured levels): Benedict, Gailar & Plyler,
// J. Chem. Phys. 24, 1139 (1956).
"measured": {
  H2O: { fundamental: { symmetric_stretch: 3657.05, bend: 1594.75, antisymmetric_stretch: 3755.93 },
         harmonic: { symmetric_stretch: 3832.17, bend: 1648.47, antisymmetric_stretch: 3942.53 } },
  D2O: { fundamental: { symmetric_stretch: 2671.65, bend: 1178.38, antisymmetric_stretch: 2787.72 },
         harmonic: { symmetric_stretch: 2763.80, bend: 1206.39, antisymmetric_stretch: 2888.78 } }
},
"relativeGaps": function(values, reference) {
  const gaps = {};
  for (const m of Object.keys(reference)) gaps[m] = (values[m] - reference[m]) / reference[m];
  return gaps;
},
"worstGap": function(gaps) { return Math.max(...Object.keys(gaps).map((m) => Math.abs(gaps[m]))); },
// Validation only: grades the 300 K thermal-ensemble spectrum. (1) Against this force field's own
// harmonic normal modes, which checks the integrator and the spectral analysis. (2) Against measured
// harmonic constants: a classical trajectory at 300 K samples the bottom of the well, so its
// frequencies are harmonic ones. (3) Against measured fundamentals, as before 2026-12-09. None
// feeds back.
"spectrum0": function(md, ff) {
  const self = TRECH_CHECKS["h2o_molecule_stability"];
  const harmonic = self.gfModes(ff, ff.isotope.O, ff.isotope.H);
  const gapForceField = self.relativeGaps(md.peaks_cm1, harmonic);
  const gapHarmonic = self.relativeGaps(md.peaks_cm1, self.measured.H2O.harmonic);
  const gapMeasured = self.relativeGaps(md.peaks_cm1, self.measured.H2O.fundamental);
  const p = md.peaks_cm1;
  return {
    harmonic_reference_cm1: harmonic,
    measured_harmonic_cm1: self.measured.H2O.harmonic,
    measured_reference_cm1: self.measured.H2O.fundamental,
    relative_gap_to_harmonic: gapForceField,
    relative_gap_to_measured_harmonic: gapHarmonic,
    relative_gap_to_measured: gapMeasured,
    max_abs_gap_to_harmonic: self.worstGap(gapForceField),
    max_abs_gap_to_measured_harmonic: self.worstGap(gapHarmonic),
    max_abs_gap_to_measured: self.worstGap(gapMeasured),
    // The MD spectrum reproduces the force field's normal modes (within one percent).
    md_matches_force_field_modes: self.worstGap(gapForceField) <= 0.01,
    // A classical 300 K trajectory measures harmonic frequencies: they match measured ones (1 %).
    md_matches_measured_harmonic: self.worstGap(gapHarmonic) <= 0.01,
    // Same mode order as measured water: antisymmetric stretch > symmetric stretch > bend.
    mode_order_as_measured: p.antisymmetric_stretch > p.symmetric_stretch && p.symmetric_stretch > p.bend,
    ensemble_temperature_ok: Math.abs(md.temperature_kinetic_k / md.temperature_target_k - 1) <= 0.1,
    replicas_energy_conserved: md.worst_energy_drift_fraction < 0.02
  };
},
// Validation only: grades the quasi-classical fundamentals of H2O and D2O against measured gas-phase
// fundamentals, and the numerical-Hessian harmonic modes against the GF analysis and against the
// measured harmonic constants. D2O uses the same surface with deuterium masses, so its gap tests
// the surface under an isotopic change it was not run for. None feeds back.
"fundamentals0": function(qc, ff) {
  const self = TRECH_CHECKS["h2o_molecule_stability"];
  const out = {};
  for (const [name, hydrogen] of [["H2O", ff.isotope.H], ["D2O", ff.isotope.D]]) {
    const run = qc.isotopologues[name], ref = self.measured[name];
    const gf = self.gfModes(ff, ff.isotope.O, hydrogen);
    const gapHessian = self.relativeGaps(run.harmonic_cm1, gf);
    const gapHarmonic = self.relativeGaps(run.harmonic_cm1, ref.harmonic);
    const gapFundamental = self.relativeGaps(run.fundamentals_cm1, ref.fundamental);
    const shift = {}, measuredShift = {};
    for (const m of Object.keys(ref.fundamental)) {
      shift[m] = run.fundamentals_cm1[m] - run.harmonic_cm1[m];
      measuredShift[m] = ref.fundamental[m] - ref.harmonic[m];
    }
    const f = run.fundamentals_cm1;
    out[name] = {
      gf_harmonic_cm1: gf,
      measured_harmonic_cm1: ref.harmonic,
      measured_fundamental_cm1: ref.fundamental,
      anharmonic_shift_cm1: shift,
      measured_anharmonic_shift_cm1: measuredShift,
      relative_gap_hessian_to_gf: gapHessian,
      relative_gap_harmonic_to_measured: gapHarmonic,
      relative_gap_to_measured: gapFundamental,
      max_abs_gap_hessian_to_gf: self.worstGap(gapHessian),
      max_abs_gap_harmonic_to_measured: self.worstGap(gapHarmonic),
      max_abs_gap_to_measured: self.worstGap(gapFundamental),
      mode_order_as_measured: f.antisymmetric_stretch > f.symmetric_stretch && f.symmetric_stretch > f.bend,
      // Every mode is shifted down by anharmonicity, as measured.
      anharmonic_shifts_negative: Object.keys(shift).every((m) => shift[m] < 0)
    };
  }
  return Object.assign(out, {
    // Quasi-classical fundamentals within two percent of measured, for H2O and for D2O.
    fundamentals_within_2pct: out.H2O.max_abs_gap_to_measured <= 0.02 && out.D2O.max_abs_gap_to_measured <= 0.02,
    mode_order_as_measured: out.H2O.mode_order_as_measured && out.D2O.mode_order_as_measured,
    // The scenario's numerical Hessian reproduces the analytic GF modes (0.1 %) for both isotopologues.
    hessian_matches_gf: out.H2O.max_abs_gap_hessian_to_gf <= 0.001 && out.D2O.max_abs_gap_hessian_to_gf <= 0.001,
    replicas_energy_conserved: qc.isotopologues.H2O.worst_energy_drift_fraction < 0.02 &&
                               qc.isotopologues.D2O.worst_energy_drift_fraction < 0.02
  });
}
});
