// Representation of recorded state only; these functions never advance simulation state.
TRECH_VIEWS["gas_compression_heat"] = {
// Cold (wall temperature) -> hot colour ramp for a slab's translational temperature.
"heatColour": function(t, tCold, tHot) {
  const x = Math.max(0, Math.min(1, (t - tCold) / Math.max(1e-9, tHot - tCold)));
  return [0.15 + 0.85 * x, 0.35 + 0.45 * (1 - Math.abs(2 * x - 1)) - 0.2 * x, 0.95 - 0.85 * x, 1.0];
},
"glyphsPerSlab": 14,
"emitFrame": function(ctx, st, phase, k) {
  const V = TRECH_VIEWS["gas_compression_heat"];
  const helpers = k.helpers;
  const lengthMm = st.len.reduce((a, b) => a + b, 0) * 1000;
  const tHot = Math.max(k.T0 * 1.05, ...st.tTr);
  const positions = [], colors = [], radii = [];
  let z = 0;
  for (let s = 0; s < k.K_SLABS; s++) {
    const slabMm = st.len[s] * 1000;
    const colour = V.heatColour(st.tTr[s], k.T_WALL, tHot);
    for (let g = 0; g < V.glyphsPerSlab; g++) {
      const i = s * k.M + g;
      // Fixed pseudo-random placement inside the slab (display only).
      const h1 = ((i * 2654435761) >>> 0) / 4294967296, h2 = ((i * 2246822519 + 7) >>> 0) / 4294967296;
      const h3 = ((i * 3266489917 + 13) >>> 0) / 4294967296;
      const rr = k.BORE_RADIUS_MM * 0.85 * Math.sqrt(h1), phi = 2 * Math.PI * h2;
      positions.push([rr * Math.cos(phi), rr * Math.sin(phi), z + slabMm * h3]);
      colors.push(colour);
      // Glyph size grows with the molecule's internal excitation above its ground level (K).
      let e = 0;
      for (const m of st.modes) e += Math.max(0, m.quanta[i]) > 0 ? 1 : 0;
      radii.push(0.9 + 0.5 * e);
    }
    z += slabMm;
  }
  const core = k.coreMeanT(st);
  const r1 = (x) => Math.round(x * 10) / 10;
  const modeNames = st.modes.map((m) => m.mode.name);
  // Energy per molecule (K units) in translation and in each internal mode, over the whole gas.
  const perMode = st.modes.map(() => 0);
  for (let i = 0; i < st.N; i++) {
    st.modes.forEach((m, mi) => {
      const t = m.tables[st.cls[i]];
      perMode[mi] += (t.e[m.quanta[i]] || 0) - (t.e[0] || 0);
    });
  }
  const meanT = st.tTr.reduce((a, b) => a + b, 0) / k.K_SLABS;
  const samples = { core_temperature_k: r1(core), head_slab_temperature_k: r1(st.tTr[0]),
                    wall_temperature_k: k.T_WALL, translational_energy_k: r1(1.5 * meanT),
                    heat_to_walls_j: Math.round(st.heatToWallsJ * 1000) / 1000,
                    piston_work_j: Math.round(st.workJ * 1000) / 1000 };
  modeNames.forEach((n, mi) => { samples[n + "_energy_k"] = r1(perMode[mi] / st.N); });
  const palette = ["#ffd166", "#06d6a0", "#118ab2", "#ef476f", "#c77dff"];
  const charts = st.chartsDeclared ? [] : [
    { id: "temperature", title: "gas temperature: stroke, then heat leaving through the walls",
      x: "time", x_label: "physical time (s)", y_label: "K", cursor: true,
      series: [{ key: "core_temperature_k", label: "core slabs", color: "#ff8a5c" },
               { key: "head_slab_temperature_k", label: "slab touching the head", color: "#9ad0ff" },
               { key: "wall_temperature_k", label: "steel walls", color: "#888888", dashed: true }] },
    { id: "partition", title: "where the work went: energy per molecule by degree of freedom",
      x: "time", x_label: "physical time (s)", y_label: "energy / k (K)", cursor: true,
      series: [{ key: "translational_energy_k", label: "translation", color: "#f4a261" }]
        .concat(modeNames.map((n, mi) => ({ key: n + "_energy_k", label: n.replace(/_/g, " "),
                                             color: palette[mi % palette.length] }))) },
    { id: "ledger", title: "first law: piston work in, heat out to the walls",
      x: "time", x_label: "physical time (s)", y_label: "J", cursor: true,
      series: [{ key: "piston_work_j", label: "piston work", color: "#e9c46a" },
               { key: "heat_to_walls_j", label: "heat to the walls", color: "#2a9d8f" }] }
  ];
  st.chartsDeclared = true;
  const phaseText = phase === "preparation" ? "the fill relaxes into its levels at " + k.T0 + " K (no time elapses)"
    : phase === "compression" ? "piston stroke" : "piston holds: heat disperses into the steel head and piston";
  ctx.emit("material_frame", helpers.observer.frame({
    physicalTimeS: st.timeS, playbackTimeS: st.event * 0.05, timeScale: 1.0,
    clockText: "t = " + st.timeS.toFixed(3) + " s physical (playback is one frame per step)",
    phase: phaseText, lengthUnit: "mm", upAxis: "z", digits: 2,
    positions, colors, radii, bonds: [],
    apparatus: [
      { shape: "box", center: [0, 0, -5], size: [2 * k.BORE_RADIUS_MM, 2 * k.BORE_RADIUS_MM, 10],
        style: "solid", color_rgba: [0.6, 0.62, 0.66, 1.0], label: "steel head" },
      { shape: "box", center: [0, 0, lengthMm + 5], size: [2 * k.BORE_RADIUS_MM, 2 * k.BORE_RADIUS_MM, 10],
        style: "solid", color_rgba: [0.6, 0.62, 0.66, 1.0], label: "steel piston" },
      { shape: "box", center: [0, 0, lengthMm / 2], size: [2 * k.BORE_RADIUS_MM, 2 * k.BORE_RADIUS_MM, lengthMm],
        style: "wire", color_rgba: [0.9, 0.9, 0.95, 0.35], label: "PTFE barrel" }
    ],
    legend: helpers.observer.legend([["at the wall temperature", V.heatColour(k.T_WALL, k.T_WALL, tHot)],
                                     ["hottest slab", V.heatColour(tHot, k.T_WALL, tHot)]]),
    hud: [
      "core " + core.toFixed(1) + " K   walls " + k.T_WALL.toFixed(0) + " K   stroke " +
        (lengthMm).toFixed(1) + " mm",
      "per molecule: translation " + (1.5 * meanT).toFixed(0) + " K·k, " +
        modeNames.map((n, mi) => n.replace(/_/g, " ") + " " + (perMode[mi] / st.N).toFixed(0)).join(", "),
      "work in " + st.workJ.toFixed(3) + " J   heat to walls " + st.heatToWallsJ.toFixed(3) + " J"
    ],
    samples, charts,
    motionScope: "slab temperatures and quantum numbers are engine state; glyph placement is display-only " +
                 "(colour = slab translational temperature, size = number of excited internal modes)"
  }));
}
};
