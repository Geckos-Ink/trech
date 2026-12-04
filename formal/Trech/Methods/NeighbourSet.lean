module

public import Mathlib.Algebra.BigOperators.Ring.Finset
public import Mathlib.Basic.Real.Basic
import Mathlib.Algebra.BigOperators.Fin
import Mathlib.Algebra.Order.AbsoluteValue.Basic
import Mathlib.Tactic.FieldSimp
import Mathlib.Tactic.Linarith
import Mathlib.Tactic.NormNum
import Mathlib.Tactic.Ring

/-!
# The neighbour-set field operator keeps a closed field's total

Role: `method_property`. The running implementation is `NeighbourSetMethod` in
`src/ml/FieldMethods.cpp` (field method `neighbour_set_operator`). Each cell pools a fixed basis
of pair functions over its face neighbours, weighted by the face conductance `G i j`:
`pooled G a i = ∑ j, G i j * a i j`. One readout `w` is shared by every cell, and the cell's
increment is the weighted pooled sum divided by its volume `V i` (times the call interval,
which scales every term alike and is omitted here).

The engine's conductances are symmetric (shared face area over centre distance) and every
basis function is antisymmetric in the pair: `d`, `d * m`, `d * m^2` and `d * |d|` with
`d = u_j - u_i` and the pair mean `m = (u_i + u_j) / 2` (`basis_antisymm`, `absBasis_antisymm`).
Then whatever one cell receives from a neighbour that neighbour loses: the volume-weighted
increments sum to zero for any readout (`pooled_flux_total_zero`). A declared wall, an exchange
or a load is not a pair and may change the total. A cell that relaxes toward an exchange target
scales its own pooled terms by `phi`; with unequal scales on the two sides of a pair the total
is no longer kept (`scaled_can_change_total`). The proofs use Mathlib's `Finset.sum_comm`,
`Finset.mul_sum`, `Finset.sum_neg_distrib`, `abs_sub_comm` and `Fin.sum_univ_two`, over the reals.
-/

@[expose] public section

namespace Trech.Methods.NeighbourSet

variable {C : Type*} [Fintype C]

/-- Conductance-weighted sum of a pair function over the neighbour set of cell `i`. -/
noncomputable def pooled (G a : C → C → ℝ) (i : C) : ℝ := ∑ j, G i j * a i j

/-- Pair functions of the form `(y - x) * f ((x + y) / 2)` are antisymmetric. -/
theorem basis_antisymm (f : ℝ → ℝ) (x y : ℝ) :
    (y - x) * f ((x + y) / 2) = -((x - y) * f ((y + x) / 2)) := by
  rw [add_comm y x]
  ring

/-- `(y - x) * |y - x|` is antisymmetric. -/
theorem absBasis_antisymm (x y : ℝ) :
    (y - x) * |y - x| = -((x - y) * |x - y|) := by
  rw [abs_sub_comm y x]
  ring

/-- With symmetric conductances and an antisymmetric pair function, the pooled terms of all
cells sum to zero. -/
theorem pooled_total_zero (G a : C → C → ℝ) (hG : ∀ i j, G i j = G j i)
    (ha : ∀ i j, a i j = -a j i) : ∑ i, pooled G a i = 0 := by
  have h : ∑ i, pooled G a i = -∑ i, pooled G a i := by
    unfold pooled
    calc ∑ i, ∑ j, G i j * a i j = ∑ j, ∑ i, G i j * a i j := Finset.sum_comm
      _ = ∑ j, ∑ i, -(G j i * a j i) := by
          refine Finset.sum_congr rfl (fun j _ => Finset.sum_congr rfl (fun i _ => ?_))
          rw [hG i j, ha i j]
          ring
      _ = -∑ j, ∑ i, G j i * a j i := by simp only [Finset.sum_neg_distrib]
  linarith

/-- One readout `w` shared by every cell, over any family of antisymmetric pair functions:
the volume-weighted increments of a closed field sum to zero. -/
theorem pooled_flux_total_zero {K : Type*} [Fintype K] (G : C → C → ℝ) (a : K → C → C → ℝ)
    (w : K → ℝ) (V : C → ℝ) (hV : ∀ i, V i ≠ 0) (hG : ∀ i j, G i j = G j i)
    (ha : ∀ k i j, a k i j = -a k j i) :
    ∑ i, V i * ((∑ k, w k * pooled G (a k) i) / V i) = 0 := by
  have hcancel : ∀ i, V i * ((∑ k, w k * pooled G (a k) i) / V i) = ∑ k, w k * pooled G (a k) i := by
    intro i
    field_simp [hV i]
  simp only [hcancel]
  rw [Finset.sum_comm]
  have hk : ∀ k, ∑ i, w k * pooled G (a k) i = 0 := by
    intro k
    rw [← Finset.mul_sum, pooled_total_zero G (a k) hG (ha k), mul_zero]
  simp only [hk, Finset.sum_const_zero]

/-- Counterexample: two unit cells exchanging `d` at unit conductance, the second scaling its
pooled term by one half (a relaxing cell), no longer keep their total. -/
theorem scaled_can_change_total :
    (∑ i : Fin 2, (if i = 0 then (1 : ℝ) else 1 / 2) *
        pooled (fun i j : Fin 2 => if i = j then 0 else 1)
          (fun i j => (if j = 0 then (1 : ℝ) else 0) - (if i = 0 then 1 else 0)) i) ≠ 0 := by
  norm_num [pooled, Fin.sum_univ_two]

end Trech.Methods.NeighbourSet
