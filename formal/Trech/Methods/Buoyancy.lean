module

public import Mathlib.Algebra.BigOperators.Ring.Finset
public import Mathlib.Algebra.BigOperators.Field
public import Mathlib.Data.Fintype.Card
public import Mathlib.Basic.Real.Basic
import Mathlib.Tactic.Ring
import Mathlib.Tactic.FieldSimp

/-!
# Mean-reference buoyancy of the convective coupling

Role: `method_property`. `advanceLattice` in `src/core/LatticeKinetic.cpp` couples a scalar
lattice to the flow lattice by a body force per cell, `base + β (v_i − r)` along one axis, with
`v_i` the cell's scalar at the start of the step. With `meanReference` (set by
`lattice_convective` in `src/ml/FieldMethods.cpp`) the reference `r` is the instantaneous
cell-mean scalar of that step. These theorems say what that choice does to the box's body force;
they name no material.

* `buoyancy_sum`: summed over cells, the buoyancy is `β (Σ v − N r)`.
* `mean_buoyancy_sum_zero`: about the mean, the buoyancy sums to zero, so the box's total body
  force is `N · base` (`total_force`); with `Trech.Methods.Force.guo_step` and a periodic
  (momentum-keeping) streaming, the box's momentum grows by `steps · N · base`
  (`steps_total_force`), whatever the scalar does.
* `mean_buoyancy_shift`: adding the same `δ` to every cell leaves every cell's force unchanged,
  so a uniformly warming (or cooling) closed region gains no momentum from it.
* `fixed_buoyancy_shift`, `fixed_reference_gains_example`: with a fixed reference the same
  warming adds `β N δ` of force per step, so the mean reference is what removes it.

The kernel computes the mean in cell order in floating point, so `Σ (v_i − mean)` is zero only up
to rounding; the conformance test bounds that residual.

Classic implementation (the running path): `src/core/LatticeKinetic.cpp` (`advanceLattice`).

Conformance: `tests/test_formal_laws.cpp` (`buoyancyPairs`) drives the classic kernel on a
periodic D2Q9/D2Q5 box heated uniformly, with the mean and with a fixed reference.
-/

@[expose] public section

open Finset

namespace Trech.Methods.Buoyancy

variable {C : Type*} [Fintype C]

/-- The cell-mean scalar. -/
noncomputable def mean (v : C → ℝ) : ℝ := (∑ i, v i) / Fintype.card C

/-- The buoyancy part of a cell's body force about the reference `r`. -/
def buoyancy (β r : ℝ) (v : C → ℝ) (i : C) : ℝ := β * (v i - r)

theorem buoyancy_sum (β r : ℝ) (v : C → ℝ) :
    ∑ i, buoyancy β r v i = β * (∑ i, v i - Fintype.card C * r) := by
  unfold buoyancy
  rw [← Finset.mul_sum, Finset.sum_sub_distrib, Finset.sum_const, Finset.card_univ, nsmul_eq_mul]

theorem mean_buoyancy_sum_zero [Nonempty C] (β : ℝ) (v : C → ℝ) :
    ∑ i, buoyancy β (mean v) v i = 0 := by
  have hc : (Fintype.card C : ℝ) ≠ 0 := Nat.cast_ne_zero.2 Fintype.card_ne_zero
  rw [buoyancy_sum, mean, mul_div_cancel₀ _ hc, sub_self, mul_zero]

theorem total_force [Nonempty C] (b β : ℝ) (v : C → ℝ) :
    ∑ i, (b + buoyancy β (mean v) v i) = Fintype.card C * b := by
  rw [Finset.sum_add_distrib, mean_buoyancy_sum_zero, Finset.sum_const, Finset.card_univ,
    nsmul_eq_mul, add_zero]

theorem steps_total_force [Nonempty C] (b β : ℝ) (v : ℕ → C → ℝ) (n : ℕ) :
    ∑ s ∈ range n, ∑ i, (b + buoyancy β (mean (v s)) (v s) i) = n * (Fintype.card C * b) := by
  simp only [total_force, Finset.sum_const, Finset.card_range, nsmul_eq_mul]

theorem mean_shift [Nonempty C] (v : C → ℝ) (δ : ℝ) :
    mean (fun i => v i + δ) = mean v + δ := by
  have hc : (Fintype.card C : ℝ) ≠ 0 := Nat.cast_ne_zero.2 Fintype.card_ne_zero
  unfold mean
  rw [Finset.sum_add_distrib, Finset.sum_const, Finset.card_univ, nsmul_eq_mul, add_div,
    mul_div_cancel_left₀ _ hc]

theorem mean_buoyancy_shift [Nonempty C] (β : ℝ) (v : C → ℝ) (δ : ℝ) (i : C) :
    buoyancy β (mean (fun j => v j + δ)) (fun j => v j + δ) i = buoyancy β (mean v) v i := by
  rw [mean_shift]
  unfold buoyancy
  ring

theorem fixed_buoyancy_shift (β r : ℝ) (v : C → ℝ) (δ : ℝ) :
    ∑ i, buoyancy β r (fun j => v j + δ) i = ∑ i, buoyancy β r v i + β * Fintype.card C * δ := by
  rw [buoyancy_sum, buoyancy_sum, Finset.sum_add_distrib, Finset.sum_const, Finset.card_univ,
    nsmul_eq_mul]
  ring

theorem fixed_reference_gains_example :
    ∑ i : Unit, buoyancy 1 0 (fun _ => (1 : ℝ)) i ≠ 0 := by
  simp [buoyancy]

end Trech.Methods.Buoyancy
