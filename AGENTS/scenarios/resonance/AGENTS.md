# Magnetic resonance and MRI — context and contracts

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../AGENTS.md) · [Roadmap](ROADMAP.md)

Read the root principles and the parent handbook first; then open only the subcategory relevant to the task. Source paths and shell commands in code spans/blocks are repository-relative unless stated otherwise; Markdown links resolve from this file.

### Magnetic resonance / MRI — Shipped (4 stages)

Stage 1 discovers the Larmor line (γ/2π 42.5768 vs CODATA 42.5775 MHz/T) from Geant4 proton
density; Stage 2 makes the output photons real Geant4 tallies (cortical bone 0.59× water); Stages
3–4 reconstruct a 1D line and a 2D brain image. Geant4 supplies proton density + transport; spin
dynamics/FFT are hook-layer.

Stage 4's driver (`scripts/run_magnetic_resonance_brain.py`) acquires k-space by spin-warp
encoding (2026-11-28): `PROTOCOL` declares the apparatus (bandwidth, phase-encode time, TE, one
uniform readout decay, noise, object oversampling, the control's gradient scale); `acquire` sums
the 2×-oversampled object under Gx and stepped Gy (3D: Gy, Gz) with γ̄ = 42.57747892 MHz/T;
`reconstruct` inverts on `scanner_axis` (pixel j at (j − n/2)·FOV/n). The emit's `acquisition`
block and the `geometry_from_gradients` / `miscalibration_detected` flags grade the encoding;
`tests/test_mr_brain_acquisition.py` checks it without Geant4. User guide:
[docs/scenarios/magnetic_resonance_imaging.md](../../../docs/scenarios/magnetic_resonance_imaging.md).

The Stage 4 driver also supports `--radial-size` (2026-12-04). It uses the Geant4-derived proton
densities in a second 2D acquisition made of full radial spokes. The density-compensated adjoint
uses the sampled coordinates directly. The optional `radial_comparison` reports what was acquired,
and `mr_brain_radial.npz` holds the complex data, coordinates, weights, phantom and reconstruction.
The acquisition test checks an off-axis spoke, point registration and replay from the archive.
`--radial-3d-size` (2026-12-08) acquires the volumetric phantom along full 3D radial spokes
(`radial_encoding_3d`: ⌈π n²/2⌉ golden-angle hemisphere directions, r² density compensation with
centre weight 1/12) and reconstructs with the direct 3D adjoint. `radial_comparison_3d` reports
its correlation beside the Cartesian 3D reconstruction of the same object and grid (24³:
0.958 vs 0.973), and `mr_brain_radial_3d.npz` archives samples, coordinates, weights, both
reconstructions and the phantom. Cost grows as n⁶ (48³: 14 s).
