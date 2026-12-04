module

public import Mathlib.Algebra.BigOperators.Ring.Finset
public import Mathlib.Basic.Real.Basic
import Mathlib.Algebra.BigOperators.Fin
import Mathlib.Tactic.NormNum
import Mathlib.Tactic.Ring

/-!
# Overlap projection and reference nudging

Role: `method_property`. The running implementation is `fieldOf` and `synchronise`
in `src/ml/FieldMethods.cpp`. Positive-volume cells use overlap weights divided by the
total covered volume. A lattice cell's correction uses the same overlaps normalised over
field cells with finite reference and projection. An empty correction row contributes zero.
The model below uses those already-normalised weights and works over the reals.

The projection shifts by the weighted mean correction. It reaches the reference when every
contributing lattice cell receives that field cell's residual, as with aligned grids. All
corrections vanish when all observed residuals are zero. Shared lattice cells can blend
different corrections and leave a residual. The proofs use Mathlib's
`Finset.sum_add_distrib`, `Finset.sum_mul` and `Fin.sum_univ_two`.
-/

@[expose] public section

namespace Trech.Methods.Projection

variable {C : Type*} [Fintype C]

noncomputable def weighted (w x : C → ℝ) : ℝ := ∑ i, w i * x i

noncomputable def project (offset : ℝ) (w x : C → ℝ) : ℝ := offset + weighted w x

theorem project_add (offset : ℝ) (w x δ : C → ℝ) :
    project offset w (fun i => x i + δ i) = project offset w x + weighted w δ := by
  simp only [project, weighted, mul_add, Finset.sum_add_distrib, add_assoc]

theorem correction_zero (w : C → ℝ) :
    weighted w (fun _ => 0) = 0 := by
  simp [weighted]

theorem nudgedMean_eq_reference (offset reference : ℝ) (w x δ : C → ℝ)
    (hnorm : ∑ i, w i = 1)
    (haligned : ∀ i, w i ≠ 0 → δ i = reference - project offset w x) :
    project offset w (fun i => x i + δ i) = reference := by
  rw [project_add]
  have h : weighted w δ = weighted w (fun _ => reference - project offset w x) := by
    unfold weighted
    apply Finset.sum_congr rfl
    intro i _
    by_cases hw : w i = 0
    · simp [hw]
    · rw [haligned i hw]
  rw [h, weighted, ← Finset.sum_mul, hnorm, one_mul]
  ring

theorem overlap_can_miss :
    weighted (fun i : Fin 2 => if i = 0 then (2 : ℝ) / 3 else 1 / 3)
      (fun i => if i = 0 then 2 else 1) ≠ 2 := by
  norm_num [weighted, Fin.sum_univ_two]

end Trech.Methods.Projection
