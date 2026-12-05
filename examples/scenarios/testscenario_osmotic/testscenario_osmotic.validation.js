// Expected output contract plus the exported suite family gate (family_checks).
TRECH_VALIDATIONS["testscenario_osmotic"] = {
  "schema": "trech_scenario_validation_v1",
  "scenario": "testscenario_osmotic",
  "scope": "Validation scenario: Osmotic Dehydration via Dimensional & Polarity Exclusion. See docs/scenarios/testscenario_osmotic-todo.md.",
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
  "family_case": "osmotic_shift_observed",
  "family_summary": "All nine selective-membrane, flux, thermostat, pressure and crenation flags.",
  "family_checks": [
    {"id": "dimensional_exclusion_holds", "tag": "final_summary", "field": "validation.dimensional_exclusion_holds", "op": "eq", "expected": true},
    {"id": "polarity_exclusion_holds", "tag": "final_summary", "field": "validation.polarity_exclusion_holds", "op": "eq", "expected": true},
    {"id": "osmotic_shift_observed", "tag": "final_summary", "field": "validation.osmotic_shift_observed", "op": "eq", "expected": true},
    {"id": "early_crossovers_observed", "tag": "final_summary", "field": "validation.early_crossovers_observed", "op": "eq", "expected": true},
    {"id": "macroscopic_flux_observed", "tag": "final_summary", "field": "validation.macroscopic_flux_observed", "op": "eq", "expected": true},
    {"id": "thermal_energy_bounded", "tag": "final_summary", "field": "validation.thermal_energy_bounded", "op": "eq", "expected": true},
    {"id": "pressure_response_observed", "tag": "final_summary", "field": "validation.pressure_response_observed", "op": "eq", "expected": true},
    {"id": "membrane_crenation_observed", "tag": "final_summary", "field": "validation.membrane_crenation_observed", "op": "eq", "expected": true},
    {"id": "membrane_stable", "tag": "final_summary", "field": "validation.membrane_stable", "op": "eq", "expected": true}
  ],
  "physics_status": "operator_backed",
  "limitations": "The pressure-driven, area-conserving membrane response is a distilled ctx.evolve operator (basis head, linear in the per-vertex gradients) graded against a shadow teacher membrane at the default constants over six seeds; its targets are the retired authored law, not measurements. Particle velocity response and channel passage are distilled operators (not measurements) and take no particle-derived (Geant4) input.",
  "reference": "tools/validation/trech_validation/cases.py"
};

globalThis.TRECH_CHECKS = globalThis.TRECH_CHECKS || {};
TRECH_CHECKS["testscenario_osmotic"] = Object.assign(TRECH_CHECKS["testscenario_osmotic"] || {}, {
  membraneTeacher(ctx, tick, particleSource, membraneSource, settings, area0, pressureInside, pressureOutside) {
    const tickStride = 20;
    if ((tick - 1) % tickStride !== 0) return null;
    const vertexStride = 23;
    const dt = 1 / settings.membraneSubsteps;
    const rows = [];
    return (substep, area, before, after, dV, dA, bend, radialSteps) => {
      // Rotate the vertex subset over time and substeps without consuming the run RNG.
      const offset = ((tick - 1) / tickStride + substep) % vertexStride;
      for (let i = offset; i < before.length; i += vertexStride) {
        rows.push({
          substep, vertex: i, membrane_area: area, rho: before[i], dvolume_drho: dV[i], darea_drho: dA[i],
          bend: bend[i], d_rho_dt: radialSteps[i] / dt, rho_after: after[i]
        });
      }
      if (substep + 1 === settings.membraneSubsteps) {
        ctx.emit("osmotic_membrane_teacher", {
          schema: "trech_osmotic_membrane_teacher_v2", reference_kind: "teacher",
          particle_source: particleSource, membrane_source: membraneSource, tick, dt, rows,
          membrane_area0: area0,
          pressure_inside: pressureInside, pressure_outside: pressureOutside,
          pressure_mobility: settings.membranePressureMobility, membrane_mobility: settings.membraneMobility,
          area_stiffness: settings.membraneAreaStiffness, bend_stiffness: settings.membraneBendStiffness,
          rho_min: settings.membraneRadiusMin, rho_max: settings.membraneRadiusMax
        });
      }
    };
  },
  // Shadow grading (shadow_membrane_teacher): the operator's membrane against a second membrane the
  // retired law advances under the same measured pressures, so particle chaos does not enter.
  shadowTracker() {
    return { ticks: 0, rmsSum: 0.0, rmsMax: 0.0, volumeGapMax: 0.0, series: [] };
  },
  compareShadowMembrane(tracker, tick, membrane, shadow, cellRadius) {
    let sq = 0.0;
    for (let i = 0; i < membrane.n; i += 1) {
      const d = membrane.rho[i] - shadow.rho[i];
      sq += d * d;
    }
    const rms = cellRadius * Math.sqrt(sq / membrane.n);
    const volumeGap = (membrane.volume - shadow.volume) / membrane.volume0;
    tracker.ticks += 1;
    tracker.rmsSum += rms;
    tracker.rmsMax = Math.max(tracker.rmsMax, rms);
    tracker.volumeGapMax = Math.max(tracker.volumeGapMax, Math.abs(volumeGap));
    if (tick % 500 === 0) {
      tracker.series.push({ tick, vertex_rms_radius_gap: rms, volume_fraction_gap: volumeGap,
                            operator_volume_fraction: membrane.volume / membrane.volume0,
                            teacher_volume_fraction: shadow.volume / shadow.volume0 });
    }
  },
  shadowSummary(tracker, membrane, shadow, cellRadius) {
    const spread = (m) => {
      let lo = Infinity, hi = -Infinity;
      for (let i = 0; i < m.n; i += 1) { lo = Math.min(lo, m.rho[i]); hi = Math.max(hi, m.rho[i]); }
      return cellRadius * (hi - lo);
    };
    return {
      schema: "trech_osmotic_membrane_shadow_v1", reference_kind: "teacher",
      ticks: tracker.ticks,
      vertex_rms_radius_gap_mean: tracker.ticks > 0 ? tracker.rmsSum / tracker.ticks : 0.0,
      vertex_rms_radius_gap_max: tracker.rmsMax,
      volume_fraction_gap_max: tracker.volumeGapMax,
      operator: { volume_shrink_fraction: 1.0 - membrane.volume / membrane.volume0,
                  area_drift_fraction: membrane.area / membrane.area0 - 1.0,
                  crenation_depth: spread(membrane), mean_radius: membrane.meanRadius,
                  clamp_hits: membrane.clampHits },
      teacher: { volume_shrink_fraction: 1.0 - shadow.volume / shadow.volume0,
                 area_drift_fraction: shadow.area / shadow.area0 - 1.0,
                 crenation_depth: spread(shadow), mean_radius: shadow.meanRadius,
                 clamp_hits: shadow.clampHits },
      series: tracker.series
    };
  },
"checks0": function(dimensionalExclusionHolds, earlyCrossoversObserved, macroscopicFluxObserved, membraneCrenationObserved, membraneStable, osmoticShiftObserved, polarityExclusionHolds, pressureResponseObserved, thermalEnergyBounded) { return {
        dimensional_exclusion_holds: dimensionalExclusionHolds,
        polarity_exclusion_holds: polarityExclusionHolds,
        osmotic_shift_observed: osmoticShiftObserved,
        early_crossovers_observed: earlyCrossoversObserved,
        macroscopic_flux_observed: macroscopicFluxObserved,
        thermal_energy_bounded: thermalEnergyBounded,
        pressure_response_observed: pressureResponseObserved,
        membrane_crenation_observed: membraneCrenationObserved,
        membrane_stable: membraneStable
      }; }
});
