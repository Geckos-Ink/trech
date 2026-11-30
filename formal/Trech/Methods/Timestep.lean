module

public import Mathlib.Basic.Real.Basic
public import Mathlib.Algebra.Order.Field.Basic
import Mathlib.Tactic.FieldSimp
import Mathlib.Tactic.Linarith
import Mathlib.Tactic.Positivity
import Mathlib.Tactic.Ring

/-!
# Timestep choice of the lattice field methods

Role: `method_property`. `buildLattice` in `src/ml/FieldMethods.cpp` maps the declared physical
system (cell size `dx`, kinematic viscosity `ν`, diffusivity `κ`, free-fall velocity `U`) onto a
lattice by choosing its timestep `dt`:

* convective: `dt = min(dx²/(2ν), M cs dx / U)` with the Mach target `M` and the D3Q19 sound
  speed `cs = √(1/3)`; then `τ = 1/2 + 3 ν dt/dx²` and the lattice diffusivity `D = κ dt/dx²`;
* conductive: `D = (τc − 1/2)/4` for the declared relaxation time `τc`, and `dt = D dx²/κ`.

These theorems state what that choice gives; they name no material.

* `flow_tau_viscous`: the viscous bound alone gives `τ = 2` exactly.
* `flow_tau_range`: any `0 < dt ≤ dx²/(2ν)` gives `1/2 < τ ≤ 2`, so (with
  `Trech.Methods.Rates.rate_of_tau`) the flow rate `1/τ` lies in `[1/2, 2)`.
* `mach_bound`: `dt ≤ M cs dx / U` keeps the free-fall velocity in lattice units, `U dt/dx`,
  at or below `M cs`, a lattice Mach number of at most `M`.
* `prandtl_kept`: the lattice diffusivity over the lattice viscosity `(τ − 1/2)/3` equals `κ/ν`,
  whatever `dt` the bounds chose: the Prandtl (Schmidt) number is the declared one.
* `conductive_tau`: on D3Q7 (`cs2 = 1/4`) the conductive lattice relaxes at `τ₋ = τc` exactly;
  `conductive_roundtrip`: `κ dt/dx²` returns `D`.

Classic implementation (the running path): `src/ml/FieldMethods.cpp` (`buildLattice`).

Conformance: `tests/test_formal_laws.cpp` (`timestepPairs`) builds the registered
`lattice_convective` and `lattice_conductive` methods on boxes over a grid of `ν`, `κ`, gravity
and `τc`, and checks the `dt_s`, `tau` and `scalar_diffusivity_lattice` they report.
-/

@[expose] public section

namespace Trech.Methods.Timestep

/-- The flow relaxation time a timestep gives. -/
noncomputable def flowTau (ν dt dx : ℝ) : ℝ := 1 / 2 + 3 * ν * dt / (dx * dx)

theorem flow_tau_viscous (ν dx : ℝ) (hν : ν ≠ 0) (hdx : dx ≠ 0) :
    flowTau ν (1 / 2 * dx * dx / ν) dx = 2 := by
  unfold flowTau
  field_simp
  ring

theorem flow_tau_range (ν dt dx : ℝ) (hν : 0 < ν) (hdx : 0 < dx) (hdt : 0 < dt)
    (hle : dt ≤ 1 / 2 * dx * dx / ν) : 1 / 2 < flowTau ν dt dx ∧ flowTau ν dt dx ≤ 2 := by
  unfold flowTau
  have hd2 : 0 < dx * dx := by positivity
  constructor
  · have : 0 < 3 * ν * dt / (dx * dx) := by positivity
    linarith
  · have h1 : ν * dt ≤ 1 / 2 * (dx * dx) := by
      rw [le_div_iff₀ hν] at hle
      linarith
    have : 3 * ν * dt / (dx * dx) ≤ 3 / 2 := by
      rw [div_le_iff₀ hd2]
      linarith
    linarith

theorem mach_bound (U dt dx M cs : ℝ) (hU : 0 < U) (hdx : 0 < dx)
    (hle : dt ≤ M * cs * dx / U) : U * dt / dx ≤ M * cs := by
  rw [le_div_iff₀ hU] at hle
  rw [div_le_iff₀ hdx]
  linarith

theorem prandtl_kept (ν κ dt dx : ℝ) (hν : ν ≠ 0) (hdt : dt ≠ 0) (hdx : dx ≠ 0) :
    (κ * dt / (dx * dx)) / ((flowTau ν dt dx - 1 / 2) / 3) = κ / ν := by
  unfold flowTau
  field_simp
  ring

theorem conductive_tau (τc : ℝ) : 1 / 2 + (1 / 4 * (τc - 1 / 2)) / (1 / 4) = τc := by
  ring

theorem conductive_roundtrip (D κ dx : ℝ) (hκ : κ ≠ 0) (hdx : dx ≠ 0) :
    κ * (D * (dx * dx) / κ) / (dx * dx) = D := by
  field_simp

end Trech.Methods.Timestep
