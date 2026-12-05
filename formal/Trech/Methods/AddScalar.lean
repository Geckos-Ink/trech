module

public import Mathlib.Algebra.BigOperators.Ring.Finset
public import Mathlib.Data.Matrix.Mul
public import Mathlib.Basic.Real.Basic
public import Trech.Methods.Advect
import Mathlib.Tactic.Ring

/-!
# Scalar increments of the lattice (`Lattice::addScalar`)

Role: `method_property`. `Lattice::addScalar` in `src/core/LatticeContinuum.cpp` re-synchronises
a scalar lattice to an observed field: `FieldMethods.cpp` nudges each lattice cell by its share of
the reference residual, and `addScalar` adds that increment `δ` to the cell's populations as
`g_q + w_q δ`, without rebuilding them from an equilibrium. These theorems say what that changes;
they name no material.

* `addScalar_value`: with `∑ w = 1` the cell's scalar (zeroth moment) rises by exactly `δ`.
* `addScalar_flux`: with `∑ w c_a = 0` its flux (first moment) along every axis is unchanged.
* `addScalar_second`: with `∑ w c_a c_b = cs2 δ_ab` its second moment gains `cs2 δ` on the
  diagonal only, the second moment of a resting equilibrium of `δ`.
* `addScalar_rest_equilibrium`: indeed the increment is the advected equilibrium of `δ` at zero
  velocity (`Trech.Methods.Advect.advEq`).
* `addScalar_flux_lag`: so at a nonzero flow velocity `u` the kept flux lags the equilibrium flux
  of the shifted value: its deviation from `(v + δ) u_a` is the old deviation minus `δ u_a`.
  Rebuilding the populations as the equilibrium of the new value would instead set the flux to
  `(v + δ) u_a` and discard the cell's non-equilibrium part.
* `next_flux_deviation`: one collision (`Trech.Methods.Advect.scalarTRT_flux`) then multiplies
  that deviation by `1 − ω₋`, so the lag `δ u_a` decays at the odd rate like any other.
* `addScalar_total`: over cells, the lattice's scalar total changes by `∑ δ`.
* `addScalar_compose`: two increments add, so split nudges compose into one.

Mathlib supplies the sums (`Finset.sum_add_distrib`, `Finset.mul_sum`); the moment hypotheses
are those of `Trech.Methods.Advect.advEq_moment`, whose velocity-set tables
`Trech.Methods.VelocitySets` proves.

Classic implementation (the running path): `src/core/LatticeContinuum.cpp`
(`Lattice::addScalar`).

Conformance: `tests/test_formal_laws.cpp` (`addScalarPairs`) nudges D2Q5 and D3Q7 lattices
advected at random velocities and compares their scalar, flux and total with these statements.
-/

@[expose] public section

open Finset

namespace Trech.Methods.AddScalar

variable {Q : Type*} [Fintype Q] {D : Type*} [Fintype D] [DecidableEq D]

/-- `Lattice::addScalar` on one cell: each population gains its weight times the increment. -/
def addScalar (w g : Q → ℝ) (δ : ℝ) (k : Q) : ℝ := g k + w k * δ

theorem addScalar_value (w g : Q → ℝ) (δ : ℝ) (hw : ∑ k, w k = 1) :
    ∑ k, addScalar w g δ k = (∑ k, g k) + δ := by
  unfold addScalar
  rw [Finset.sum_add_distrib, ← Finset.sum_mul, hw, one_mul]

omit [Fintype D] [DecidableEq D] in
theorem addScalar_flux (w g : Q → ℝ) (c : Q → D → ℝ) (δ : ℝ)
    (h1 : ∀ i, ∑ k, w k * c k i = 0) (a : D) :
    ∑ k, c k a * addScalar w g δ k = ∑ k, c k a * g k := by
  have e : ∀ k, c k a * addScalar w g δ k = c k a * g k + δ * (w k * c k a) := fun k => by
    unfold addScalar; ring
  rw [Finset.sum_congr rfl (fun k _ => e k), Finset.sum_add_distrib, ← Finset.mul_sum, h1 a,
    mul_zero, add_zero]

omit [Fintype D] in
theorem addScalar_second (w g : Q → ℝ) (c : Q → D → ℝ) (cs2 δ : ℝ)
    (h2 : ∀ i j, ∑ k, w k * c k i * c k j = cs2 * if i = j then 1 else 0) (a b : D) :
    ∑ k, c k a * c k b * addScalar w g δ k =
      (∑ k, c k a * c k b * g k) + cs2 * δ * (if a = b then 1 else 0) := by
  have e : ∀ k, c k a * c k b * addScalar w g δ k =
      c k a * c k b * g k + δ * (w k * c k a * c k b) := fun k => by
    unfold addScalar; ring
  rw [Finset.sum_congr rfl (fun k _ => e k), Finset.sum_add_distrib, ← Finset.mul_sum, h2 a b]
  ring

omit [Fintype Q] [DecidableEq D] in
theorem addScalar_rest_equilibrium (w : Q → ℝ) (c : Q → D → ℝ) (cs2 δ : ℝ) (k : Q) :
    w k * δ = Trech.Methods.Advect.advEq w c cs2 δ 0 k := by
  unfold Trech.Methods.Advect.advEq
  simp

omit [Fintype D] [DecidableEq D] in
theorem addScalar_flux_lag (w g : Q → ℝ) (c : Q → D → ℝ) (δ v : ℝ) (u : D → ℝ)
    (h1 : ∀ i, ∑ k, w k * c k i = 0) (a : D) :
    (∑ k, c k a * addScalar w g δ k) - (v + δ) * u a =
      ((∑ k, c k a * g k) - v * u a) - δ * u a := by
  rw [addScalar_flux w g c δ h1 a]
  ring

theorem next_flux_deviation (ωm J v δ ua : ℝ) :
    (J - ωm * (J - (v + δ) * ua)) - (v + δ) * ua = (1 - ωm) * ((J - v * ua) - δ * ua) := by
  ring

theorem addScalar_total {C : Type*} [Fintype C] (w : Q → ℝ) (g : C → Q → ℝ) (δ : C → ℝ)
    (hw : ∑ k, w k = 1) :
    ∑ i, ∑ k, addScalar w (g i) (δ i) k = (∑ i, ∑ k, g i k) + ∑ i, δ i := by
  rw [Finset.sum_congr rfl (fun i _ => addScalar_value w (g i) (δ i) hw), Finset.sum_add_distrib]

omit [Fintype Q] in
theorem addScalar_compose (w g : Q → ℝ) (δ₁ δ₂ : ℝ) :
    addScalar w (addScalar w g δ₁) δ₂ = addScalar w g (δ₁ + δ₂) := by
  funext k
  unfold addScalar
  ring

end Trech.Methods.AddScalar
