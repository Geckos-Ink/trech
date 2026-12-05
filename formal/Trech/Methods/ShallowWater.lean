module

public import Mathlib.Algebra.BigOperators.Fin
public import Mathlib.Data.Fin.VecNotation
public import Mathlib.Basic.Real.Basic
public import Trech.Methods.VelocitySets
import Mathlib.Tactic.FinCases
import Mathlib.Tactic.NormNum
import Mathlib.Tactic.Ring
import Mathlib.Tactic.Positivity
import Mathlib.Tactic.Linarith

/-!
# The shallow-water lattice's equilibrium

Role: `method_property`. `lattice_shallow_water`, the free-surface field method, runs a D2Q9
lattice (the table `Trech.Methods.VelocitySets.d2q9c`, `d2q9w`, in the same direction order)
whose populations relax to Zhou's shallow-water equilibrium (2004), in lattice units (the
particle speed is 1, `g` stands for `g dt² / dx`):

  `f₀ = h - 5 g h² / 6 - 2 h |u|² / 3`
  `fₖ = g h² / 6 + h (eₖ·u) / 3 + h (eₖ·u)² / 2 - h |u|² / 6`      (axis directions)
  `fₖ = g h² / 24 + h (eₖ·u) / 12 + h (eₖ·u)² / 8 - h |u|² / 24`   (diagonals)

These theorems say why that lattice solves the depth-averaged shallow-water equations, and where
it does not; they name no liquid.

* `feq_depth`, `feq_momentum_x`, `feq_momentum_y`: the equilibrium carries the depth `h` and the
  momentum `h u`.
* `feq_flux_xx`, `feq_flux_yy`, `feq_flux_xy`: its momentum flux is `g h² / 2 δ + h u u`, the
  hydrostatic pressure of a free surface plus advection.
* `feq_third_xxx`, `feq_third_xxy`: its third moments are `h uₓ` and `h u_y / 3` whatever `g h`.
  In a Chapman–Enskog expansion the viscous stress comes from `∂ₜ` of the flux plus `∂` of these
  moments: the shear stress gives `ν = (τ - 1/2) / 3`, but a compressive wave of depth `H` sees
  `(τ - 1/2)(1 - g H)` (the time derivative of `g h² / 2` is `g H ∂ₜh`), which is `3 (1 - g H)` times
  `ν` rather than the shallow-water equations' 1. `test_shallow_water` measures that decay rate.
* `force_sum`, `force_moment_x`, `force_moment_y`: Zhou's body-force term `(eₖ·F) / 6` adds no
  depth and exactly `F` of momentum.
* `source_depth`, `source_momentum_x`, `source_momentum_y`: a source `wₖ δ` (D2Q9 weights) adds
  `δ` of depth and no momentum.
* `nudge_depth`, `nudge_momentum_x`: replacing `feq(h)` by `feq(h + δ)` at the same velocity
  (`ShallowWater::nudgeDepth`) adds exactly `δ` of depth and `δ u` of momentum: the velocity is
  kept.
* `rescale_depth`, `rescale_momentum_x`: the time-step change `f ↦ feq(g', h, r u) + r (f - feq(g, h, u))`
  (`ShallowWater::rescaleTime`) keeps the depth and scales the lattice momentum by `r`, which keeps
  the physical velocity.
* `rest_nonneg`: at rest every equilibrium population is non-negative when `g h ≤ 6/5`. With the
  field method's step, `g h` at the reference depth is the wave Courant number squared, so the
  option bound `wave_courant ≤ 1` keeps the starting state non-negative.
  `rest_negative`: above `6/5` the rest population is negative.

Classic implementation (the running path): `src/core/ShallowWater.cpp`
(`shallowWaterEquilibrium`, `advance`, `nudgeDepth`, `rescaleTime`) and the method's time step
in `src/ml/FieldMethods.cpp` (`ShallowWaterFieldMethod`).

Conformance: `tests/test_formal_laws.cpp` (`shallowWaterPairs`) requires the kernel's table to
equal `Trech.Methods.VelocitySets`' D2Q9 table, checks the engine's equilibrium moments on random
states, and drives the kernel: one step of a uniform state under a force, a source, a nudge and a
time rescale, and the rest populations at the Courant bound (with a negative control above
`6/5`).
-/

@[expose] public section

open Finset Trech.Methods.VelocitySets

namespace Trech.Methods.ShallowWater

/-- Velocity components of direction `k` (the D2Q9 table of `Trech.Methods.VelocitySets`). -/
def ex (k : Fin 9) : ℝ := d2q9c k 0
def ey (k : Fin 9) : ℝ := d2q9c k 1

/-- Per-direction coefficients of the equilibrium: `A` of `g h²`, `R` of `h`, `B` of `h (e·u)`,
`C` of `h (e·u)²` and `D` of `-h |u|²`. -/
noncomputable def cA : Fin 9 → ℝ := ![-5/6, 1/6, 1/6, 1/6, 1/6, 1/24, 1/24, 1/24, 1/24]
noncomputable def cR : Fin 9 → ℝ := ![1, 0, 0, 0, 0, 0, 0, 0, 0]
noncomputable def cB : Fin 9 → ℝ := ![0, 1/3, 1/3, 1/3, 1/3, 1/12, 1/12, 1/12, 1/12]
noncomputable def cC : Fin 9 → ℝ := ![0, 1/2, 1/2, 1/2, 1/2, 1/8, 1/8, 1/8, 1/8]
noncomputable def cD : Fin 9 → ℝ := ![2/3, 1/6, 1/6, 1/6, 1/6, 1/24, 1/24, 1/24, 1/24]

/-- Zhou's shallow-water equilibrium. -/
noncomputable def feq (g h ux uy : ℝ) (k : Fin 9) : ℝ :=
  cA k * g * h ^ 2 + h * (cR k + cB k * (ex k * ux + ey k * uy) +
    cC k * (ex k * ux + ey k * uy) ^ 2 - cD k * (ux ^ 2 + uy ^ 2))

/-- Zhou's body-force term for a force density `F`. -/
noncomputable def force (Fx Fy : ℝ) (k : Fin 9) : ℝ := (ex k * Fx + ey k * Fy) / 6

theorem feq_depth (g h ux uy : ℝ) : ∑ k, feq g h ux uy k = h := by
  simp [Fin.sum_univ_succ, feq, ex, ey, d2q9c, cA, cR, cB, cC, cD]; ring

theorem feq_momentum_x (g h ux uy : ℝ) : ∑ k, ex k * feq g h ux uy k = h * ux := by
  simp [Fin.sum_univ_succ, feq, ex, ey, d2q9c, cA, cR, cB, cC, cD]; ring

theorem feq_momentum_y (g h ux uy : ℝ) : ∑ k, ey k * feq g h ux uy k = h * uy := by
  simp [Fin.sum_univ_succ, feq, ex, ey, d2q9c, cA, cR, cB, cC, cD]; ring

theorem feq_flux_xx (g h ux uy : ℝ) :
    ∑ k, ex k * ex k * feq g h ux uy k = g * h ^ 2 / 2 + h * ux ^ 2 := by
  simp [Fin.sum_univ_succ, feq, ex, ey, d2q9c, cA, cR, cB, cC, cD]; ring

theorem feq_flux_yy (g h ux uy : ℝ) :
    ∑ k, ey k * ey k * feq g h ux uy k = g * h ^ 2 / 2 + h * uy ^ 2 := by
  simp [Fin.sum_univ_succ, feq, ex, ey, d2q9c, cA, cR, cB, cC, cD]; ring

theorem feq_flux_xy (g h ux uy : ℝ) : ∑ k, ex k * ey k * feq g h ux uy k = h * ux * uy := by
  simp [Fin.sum_univ_succ, feq, ex, ey, d2q9c, cA, cR, cB, cC, cD]; ring

theorem feq_third_xxx (g h ux uy : ℝ) : ∑ k, ex k ^ 3 * feq g h ux uy k = h * ux := by
  simp [Fin.sum_univ_succ, feq, ex, ey, d2q9c, cA, cR, cB, cC, cD]; ring

theorem feq_third_xxy (g h ux uy : ℝ) : ∑ k, ex k ^ 2 * ey k * feq g h ux uy k = h * uy / 3 := by
  simp [Fin.sum_univ_succ, feq, ex, ey, d2q9c, cA, cR, cB, cC, cD]; ring

theorem force_sum (Fx Fy : ℝ) : ∑ k, force Fx Fy k = 0 := by
  simp [Fin.sum_univ_succ, force, ex, ey, d2q9c]; ring

theorem force_moment_x (Fx Fy : ℝ) : ∑ k, ex k * force Fx Fy k = Fx := by
  simp [Fin.sum_univ_succ, force, ex, ey, d2q9c]; ring

theorem force_moment_y (Fx Fy : ℝ) : ∑ k, ey k * force Fx Fy k = Fy := by
  simp [Fin.sum_univ_succ, force, ex, ey, d2q9c]; ring

theorem source_depth (δ : ℝ) : ∑ k, d2q9w k * δ = δ := by
  simp [Fin.sum_univ_succ, d2q9w]; ring

theorem source_momentum_x (δ : ℝ) : ∑ k, ex k * (d2q9w k * δ) = 0 := by
  simp [Fin.sum_univ_succ, ex, d2q9c, d2q9w]

theorem source_momentum_y (δ : ℝ) : ∑ k, ey k * (d2q9w k * δ) = 0 := by
  simp [Fin.sum_univ_succ, ey, d2q9c, d2q9w]

theorem nudge_depth (g h δ ux uy : ℝ) :
    ∑ k, (feq g (h + δ) ux uy k - feq g h ux uy k) = δ := by
  rw [Finset.sum_sub_distrib, feq_depth, feq_depth]; ring

theorem nudge_momentum_x (g h δ ux uy : ℝ) :
    ∑ k, ex k * (feq g (h + δ) ux uy k - feq g h ux uy k) = δ * ux := by
  simp only [mul_sub]
  rw [Finset.sum_sub_distrib, feq_momentum_x, feq_momentum_x]; ring

/-- `ShallowWater::rescaleTime`: the populations of a new step `r dt`. -/
noncomputable def rescaled (g g' h ux uy r : ℝ) (f : Fin 9 → ℝ) (k : Fin 9) : ℝ :=
  feq g' h (r * ux) (r * uy) k + r * (f k - feq g h ux uy k)

theorem rescale_depth (g g' h ux uy r : ℝ) (f : Fin 9 → ℝ) (hf : ∑ k, f k = h) :
    ∑ k, rescaled g g' h ux uy r f k = h := by
  simp only [rescaled, Finset.sum_add_distrib, ← Finset.mul_sum, Finset.sum_sub_distrib,
    feq_depth, hf]; ring

theorem rescale_momentum_x (g g' h ux uy r : ℝ) (f : Fin 9 → ℝ) (hm : ∑ k, ex k * f k = h * ux) :
    ∑ k, ex k * rescaled g g' h ux uy r f k = r * (h * ux) := by
  have e : ∀ k, ex k * rescaled g g' h ux uy r f k =
      ex k * feq g' h (r * ux) (r * uy) k + r * (ex k * f k - ex k * feq g h ux uy k) := by
    intro k; simp only [rescaled]; ring
  simp only [e, Finset.sum_add_distrib, ← Finset.mul_sum, Finset.sum_sub_distrib, feq_momentum_x, hm]
  ring

/-- At rest the populations are `h (1 - 5 g h / 6)`, `g h² / 6` and `g h² / 24`. -/
theorem rest_nonneg (g h : ℝ) (hh : 0 ≤ h) (hg : 0 ≤ g) (hc : g * h ≤ 6 / 5) (k : Fin 9) :
    0 ≤ feq g h 0 0 k := by
  have hrest : 0 ≤ h * (1 - 5 / 6 * (g * h)) := mul_nonneg hh (by linarith)
  fin_cases k <;> simp [feq, ex, ey, d2q9c, cA, cR, cB, cC, cD] <;> nlinarith [hrest, mul_nonneg hg (sq_nonneg h)]

theorem rest_negative (g h : ℝ) (hh : 0 < h) (hc : 6 / 5 < g * h) : feq g h 0 0 0 < 0 := by
  simp [feq, ex, ey, d2q9c, cA, cR, cB, cC, cD]
  nlinarith [mul_lt_mul_of_pos_left hc hh]

end Trech.Methods.ShallowWater
