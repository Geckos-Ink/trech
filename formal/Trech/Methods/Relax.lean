module

public import Mathlib.Algebra.BigOperators.Ring.Finset
public import Mathlib.Algebra.Order.Field.Basic
public import Mathlib.Logic.Function.Iterate
public import Mathlib.Basic.Real.Basic
public import Trech.Methods.Lattice
import Mathlib.Tactic.Ring
import Mathlib.Tactic.Linarith
import Mathlib.Tactic.NormNum

/-!
# Relaxation source of the scalar lattice

Role: `method_property`. `advanceScalarLattice` and the coupled `advanceLattice` in
`src/core/LatticeKinetic.cpp` add to each cell, once per step, the source
`rate · (target − value) + constant`, computed from the cell's value at the start of the step;
`scalarStep` spreads it over the directions as `w_q · source`. The field methods built on the
scalar lattice (`lattice_conductive`, `lattice_dirichlet`, the scalar of `lattice_convective`)
set `rate`, `target` and `constant` from the engine's exchange and load inputs
(`src/ml/FieldMethods.cpp`). These theorems say what one step of that source does to a cell's
collision total; they name no material.

* `scalarSource_sum`: the collision with the source `w_q · a` gives the cell's total plus `a`
  when the weights sum to one, so the source is the step's only change of the cell's total.
* `relaxStep_sub_target`: without a constant, the distance to the target is multiplied by
  `1 − rate`.
* `relaxStep_iterate`: `n` steps of a fixed source leave `(1 − rate)^n` of the initial distance.
* `relaxStep_between`, `relaxStep_dist_le`: for `0 ≤ rate ≤ 1` the new value lies between the old
  value and the target and never moves away from the target.
* `relaxStep_overshoot_example`, `relaxStep_diverges`: for `rate > 1` the step passes the target,
  and for `rate > 2` it moves away from it, so the bounds of `relaxStep_between` are needed.
* `sum_relaxStep`: summed over cells, the totals change by the summed source.

Classic implementation (the running path): `src/core/LatticeKinetic.cpp` (`scalarStep` and the
source of `advanceScalarLattice` / `advanceLattice`).

Conformance: `tests/test_formal_laws.cpp` (`relaxPairs`) drives the classic kernel on D2Q5
cells with random rates, targets and constants and checks the step, the closed form over many
steps, the bounds and a periodic box's total.
-/

@[expose] public section

open Finset

namespace Trech.Methods.Relax

/-- The scalar collision with a source spread by the weights: `relaxTRT` plus `w_k · a`. -/
theorem scalarSource_sum {Q : Type*} [Fintype Q] (ωp ωm : ℝ) (opp : Q ≃ Q) (g q w : Q → ℝ)
    (a : ℝ) (h : ∑ k, q k = ∑ k, g k) (hw : ∑ k, w k = 1) :
    ∑ k, (Trech.Methods.Lattice.relaxTRT ωp ωm opp g q k + w k * a) = ∑ k, g k + a := by
  rw [Finset.sum_add_distrib, Trech.Methods.Lattice.relaxTRT_sum_eq ωp ωm opp g q h,
    ← Finset.sum_mul, hw, one_mul]

/-- One step of the source on a cell whose total is `v`. -/
def relaxStep (r t k v : ℝ) : ℝ := v + r * (t - v) + k

theorem relaxStep_sub_target (r t v : ℝ) : relaxStep r t 0 v - t = (1 - r) * (v - t) := by
  unfold relaxStep
  ring

theorem relaxStep_iterate (r t : ℝ) (n : ℕ) (v : ℝ) :
    (relaxStep r t 0)^[n] v - t = (1 - r) ^ n * (v - t) := by
  induction n with
  | zero => simp
  | succ n ih => rw [Function.iterate_succ_apply', relaxStep_sub_target, ih, pow_succ]; ring

theorem relaxStep_between (r t v : ℝ) (hr0 : 0 ≤ r) (hr1 : r ≤ 1) :
    min v t ≤ relaxStep r t 0 v ∧ relaxStep r t 0 v ≤ max v t := by
  unfold relaxStep
  constructor
  · nlinarith [mul_nonneg (sub_nonneg.2 hr1) (sub_nonneg.2 (min_le_left v t)),
      mul_nonneg hr0 (sub_nonneg.2 (min_le_right v t))]
  · nlinarith [mul_nonneg (sub_nonneg.2 hr1) (sub_nonneg.2 (le_max_left v t)),
      mul_nonneg hr0 (sub_nonneg.2 (le_max_right v t))]

theorem relaxStep_dist_le (r t v : ℝ) (hr0 : 0 ≤ r) (hr1 : r ≤ 1) :
    |relaxStep r t 0 v - t| ≤ |v - t| := by
  rw [relaxStep_sub_target, abs_mul, abs_of_nonneg (sub_nonneg.2 hr1)]
  exact mul_le_of_le_one_left (abs_nonneg _) (by linarith)

theorem relaxStep_overshoot_example : relaxStep (3 / 2) 1 0 0 > 1 := by
  norm_num [relaxStep]

theorem relaxStep_diverges (r t v : ℝ) (hr : 2 < r) (hv : v ≠ t) :
    |v - t| < |relaxStep r t 0 v - t| := by
  rw [relaxStep_sub_target, abs_mul]
  have h1 : 1 < |1 - r| := by
    rw [abs_of_neg (by linarith)]
    linarith
  have h2 : 0 < |v - t| := abs_pos.2 (sub_ne_zero.2 hv)
  nlinarith

theorem sum_relaxStep {C : Type*} [Fintype C] (r t k v : C → ℝ) :
    ∑ i, relaxStep (r i) (t i) (k i) (v i) = ∑ i, v i + ∑ i, (r i * (t i - v i) + k i) := by
  unfold relaxStep
  rw [← Finset.sum_add_distrib]
  exact Finset.sum_congr rfl (fun i _ => by ring)

end Trech.Methods.Relax
