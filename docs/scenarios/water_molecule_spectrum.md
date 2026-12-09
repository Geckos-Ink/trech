# Single water molecule: force field, thermal ensemble and vibrational spectrum

[Scenario documentation](README.md) · [Documentation index](../README.md)

The [single-water scenario](../../examples/scenarios/h2o_molecule_stability/h2o_molecule_stability.js)
is the first step of the project's north-star "Sputnik" milestone: one H₂O molecule whose bonds
stay stable over time. Its three nuclei are point masses on a classical potential-energy surface,
integrated with velocity Verlet in the hook layer. Geant4 cannot form bound molecules, so the
surface is physics for comparison, and Geant4 only clocks the ticks.

The run measures the molecule's vibrations two ways and grades both against measured water:

- a **300 K thermal ensemble** (since 2026-11-28), whose spectrum gives the surface's harmonic
  frequencies;
- **quasi-classical trajectories** (since 2026-12-09), whose spectrum gives the fundamentals,
  the frequencies a spectrometer actually measures, for H₂O and for heavy water D₂O.

## The force field

Since 2026-12-09 the molecule moves on an anharmonic valence force field. Before that date the two
O–H bonds and the angle were independent harmonic springs, and the spectrum sat 1.3 %, 9.5 % and
2.6 % below measured water. Every constant now comes from a published measurement. None of them is
fitted to the frequencies graded below.

| Term | Form | Constant | Source |
| --- | --- | --- | --- |
| O–H stretch | Morse: D_e (1 − e^(−a Δr))² | D_e = 5.447 eV; a = √(f_rr / 2D_e) = 2.20 Å⁻¹ | D_e is the HO–H dissociation energy (D₀ = 41 146 cm⁻¹, Boyarkin et al. 2013, plus the zero-point difference of H₂O and OH). a keeps the curvature f_rr. |
| Bond curvature | f_rr | 8.4537 aJ Å⁻² | Hoy, Mills & Strey, Mol. Phys. 24, 1265 (1972) |
| Stretch–stretch coupling | f_rr′ Δr₁ Δr₂ | −0.1013 aJ Å⁻² | same |
| Stretch–bend coupling | f_rθ (Δr₁ + Δr₂) Δθ | 0.2588 aJ Å⁻¹ rad⁻¹ | same |
| Bend | ½ f_θθ Δθ² | 0.6972 aJ rad⁻² | same |
| Geometry | r₀, θ₀ | 0.9572 Å, 104.52° | measured equilibrium geometry |

The masses are isotopic (¹⁶O 15.994915, ¹H 1.007825, ²H 2.014102 amu), because measured spectra
refer to H₂¹⁶O and D₂¹⁶O. A **Morse potential** rises steeply when a bond is compressed and
flattens towards the dissociation energy when it is stretched, which is why a real bond's
vibration slows as it gains energy. The coupling terms let one bond's stretch change the other
bond's and the angle's restoring force.

The stability run starts from a kicked geometry (H₁ stretched 0.20 Å, H₂ bent 6°) and must stay
bound for 400 fs. Because the Morse well is asymmetric, the mean bond length is now 0.983 Å, longer
than r₀; the angle averages 103.5° and the energy drifts 0.74 %.

## The thermal ensemble

After the stability run, the scenario samples the surface at 300 K:

1. **Eight replicas** start at the equilibrium geometry. Each nucleus gets a velocity drawn from
   the Maxwell–Boltzmann distribution at 300 K, using the hook's seeded `ctx.rng`.
2. The scenario removes centre-of-mass motion and rigid rotation, which leaves only vibration,
   and scales the velocities to a vibrational energy of 3 kT, the canonical mean energy of three
   near-harmonic modes. The measured kinetic temperature is 299.5 K.
3. Each replica runs 8192 steps of 0.2 fs (1.64 ps). The scenario records three internal
   coordinates: the symmetric stretch (r₁ + r₂)/2, the antisymmetric stretch (r₁ − r₂)/2, and
   the bend angle.
4. The power spectrum of each coordinate (Hann window, FFT, summed over replicas) peaks at that
   mode's frequency. A bin is 20.4 cm⁻¹ wide, and a parabola through the peak's neighbours refines
   its position.

At 300 K the molecule holds about 200 cm⁻¹ of energy per mode, far less than one vibrational
quantum, so it stays near the bottom of the well. A classical trajectory there vibrates at the
surface's **harmonic** frequencies. That is why the thermal spectrum is graded against measured
harmonic constants and not against fundamentals.

## Quasi-classical fundamentals

A measured fundamental is the quantum transition from the ground state (v = 0) to the first
excited state (v = 1) of a mode. Anharmonicity puts it below the harmonic frequency. Bohr's
correspondence principle gives a classical route to it: the transition frequency equals the
classical frequency of a trajectory whose action lies halfway between the two levels. Here that
means one quantum of action (J = ħ) in the excited mode and the zero-point half quantum in each
other mode. For the usual expansion of vibrational energy in the quantum numbers this is exact to
second order: the classical frequency comes out as ω_k + 2x_kk + ½ Σ x_kj, which is the fundamental.

The scenario computes the surface's normal modes from a numerical Hessian (a central difference of
the forces, mass-weighted and diagonalised by Jacobi rotations). For each mode it runs four
trajectories with random phases from `ctx.rng`, puts each mode's energy ħω·J in its normal
coordinate, and measures the excited coordinate's spectrum as above. It then repeats all of this
with deuterium masses. The Born–Oppenheimer surface does not depend on the isotopes, so D₂O tests
the surface under a change it was not run for.

The result is emitted as `molecule_fundamentals`, with `isotopologues.H2O` and
`isotopologues.D2O`, each carrying `harmonic_cm1`, `fundamentals_cm1` and the worst energy drift.

## How it is graded

The validation companion grades both measurements. None of its references feeds back into the
simulation.

| Mode | 300 K MD (H₂O) | Measured harmonic | Quasi-classical H₂O | Measured fundamental | Quasi-classical D₂O | Measured D₂O |
| --- | --- | --- | --- | --- | --- | --- |
| Symmetric stretch (ν₁) | 3819 (−0.3 %) | 3832 | 3624 (−0.9 %) | 3657 | 2661 (−0.4 %) | 2672 |
| Bend (ν₂) | 1640 (−0.5 %) | 1648 | 1617 (+1.4 %) | 1595 | 1190 (+1.0 %) | 1178 |
| Antisymmetric stretch (ν₃) | 3930 (−0.3 %) | 3943 | 3782 (+0.7 %) | 3756 | 2777 (−0.4 %) | 2788 |

All frequencies are in cm⁻¹. Measured fundamentals are from Shimanouchi (NIST CCCBDB); measured
harmonic constants are from Benedict, Gailar & Plyler (1956).

The suite case `h2o_molecule_bonds_stable` gates ten checks:

- **Stability:** no bond exceeds 1.6 r₀, the mean geometry stays near equilibrium, and the energy
  drifts less than 2 %.
- **Integrator and analysis:** the 300 K spectrum lies within 1 % of the force field's own
  harmonic modes from a Wilson GF analysis, the textbook normal-mode calculation for a bent
  three-atom molecule, here with the coupled quadratic field. It lands within 0.34 %. The
  scenario's numerical-Hessian modes match the GF modes within 0.1 % for both isotopologues
  (within 10⁻⁷ in practice).
- **Against measured water:** the 300 K spectrum lies within 1 % of measured harmonic constants
  (worst 0.49 %), and the H₂O and D₂O fundamentals lie within 2 % of measured fundamentals (worst
  1.4 %, the H₂O bend). Both spectra keep measured water's mode order (ν₃ > ν₁ > ν₂).
- **Ensemble health:** the 300 K temperature is within 10 % and every replica, thermal and
  quasi-classical, conserves energy within 2 %.

The run is deterministic: two runs write byte-identical emits, and QuickJS and V8 write the same
outputs.

## What the remaining gap says

The anharmonic shifts the surface produces show where it still falls short:

| Shift from harmonic (cm⁻¹) | ν₁ | ν₂ | ν₃ |
| --- | --- | --- | --- |
| This surface, H₂O | −208 | −26 | −160 |
| Measured, H₂O | −175 | −54 | −187 |

- **The bend is half as anharmonic as real water.** The surface has no cubic or quartic bend
  terms, so the bend's shift comes only from the Cartesian kinetic coupling and the Morse
  stretches. This is the 1.4 % bend gap.
- **The stretch shifts are split the wrong way round.** Their sum is close to measured, but ν₁
  shifts too much and ν₃ too little. In water the two O–H stretches behave as nearly independent
  local bonds, and their anharmonic mixing (the Darling–Dennison coupling between ν₁ and ν₃)
  needs stretch–stretch cubic terms the field does not have.

Both are queued in the [north-star roadmap](../../AGENTS/project/north-star/ROADMAP.md#priority-queue),
together with more atoms and a water operator trained from Geant4 particle data. The surface is
still an authored literature force field, the scenario's purity grade stays E (authored forward
law), and the force loop remains a residual authored law in the
[migration ledger](../../AGENTS/scenarios/migrations/ROADMAP.md).

## Run it

```bash
trech run examples/scenarios/h2o_molecule_stability/h2o_molecule_stability.js --events 2000 --output build/dev/out_h2o_molecule
```

The run takes about ten seconds. `trech_hook_emits.jsonl` carries `molecule_summary`,
`molecule_spectrum` and `molecule_fundamentals`, each with its `validation` block.
